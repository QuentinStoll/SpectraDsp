#include "AmpCapture.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "Localisation.h"

namespace AmpCapture {
namespace {

void setError(juce::String* errorMessage, const juce::String& message) {
    if (errorMessage != nullptr) {
        *errorMessage = message;
    }
}

// A high-gain pedal's click starts with a ragged edge. The two edges can miss
// each other by a few milliseconds. The peak of the click itself does not.
constexpr int kClickBody = 480;

// Onset of one click, in samples after `blip`. A louder chirp after the click
// must not set the threshold: a high-gain pedal makes that chirp the window peak.
int clickOnset(const std::vector<float>& recorded, int blip, float noisePeak) {
    const auto begin = blip - kLookahead;
    const auto count = kLookahead + kLookback;
    if (begin < 0 || static_cast<std::size_t>(begin) + count > recorded.size()) {
        return -1 - kLookahead;
    }
    const auto* samples = recorded.data() + begin;
    float peak = 0.0f;
    for (int offset = 0; offset < count; ++offset) {
        peak = std::max(peak, std::abs(samples[offset]));
    }
    if (peak < 1.0e-5f || peak < noisePeak * 3.0f) {
        return -1 - kLookahead;
    }
    const auto floor = std::max(noisePeak * 3.0f, 1.0e-5f);
    for (int offset = 0; offset < count; ++offset) {
        if (std::abs(samples[offset]) < floor) {
            continue;
        }
        const auto body = std::min(kClickBody, count - offset);
        auto peakMag = 0.0f;
        for (int index = 0; index < body; ++index) {
            peakMag = std::max(peakMag, std::abs(samples[offset + index]));
        }
        // The first sample of the loud part. The single loudest sample of a
        // clipped click hops around from one test to the next.
        const auto mark = peakMag * 0.5f;
        for (int index = 0; index < body; ++index) {
            if (std::abs(samples[offset + index]) >= mark) {
                return offset + index - kLookahead;
            }
        }
        return offset - kLookahead;
    }
    return -1 - kLookahead;
}

// Loudest 1 ms chunk. Hiss peaks are tall but short; a click fills the whole chunk.
double maxWindowEnergy(const std::vector<float>& recorded, int begin, int count, int window) {
    if (window <= 0 || count <= window || begin < 0 ||
        static_cast<std::size_t>(begin) + static_cast<std::size_t>(count) > recorded.size()) {
        return 0.0;
    }
    const auto* samples = recorded.data() + begin;
    double energy = 0.0;
    for (int index = 0; index < window; ++index) {
        const double sample = samples[index];
        energy += sample * sample;
    }
    double best = energy;
    for (int offset = 1; offset <= count - window; ++offset) {
        const double leave = samples[offset - 1];
        const double enter = samples[offset + window - 1];
        energy += enter * enter - leave * leave;
        if (energy < 0.0) {
            energy = 0.0;
        }
        best = std::max(best, energy);
    }
    return best;
}

// Used only when the peak test misses. A Death Metal-style hiss can match the
// click's tallest sample, but the click still fills a millisecond and the hiss does not.
int clickOnsetEnergy(const std::vector<float>& recorded, int blip, double noiseWindowEnergy) {
    constexpr int window = 48;
    const auto begin = blip - kLookahead;
    const auto count = kLookahead + kLookback;
    if (begin < 0 || static_cast<std::size_t>(begin) + count > recorded.size()) {
        return -1 - kLookahead;
    }
    const auto* samples = recorded.data() + begin;

    double energy = 0.0;
    for (int index = 0; index < window; ++index) {
        const double sample = samples[index];
        energy += sample * sample;
    }
    int best = 0;
    double bestEnergy = energy;
    for (int offset = 1; offset <= count - window; ++offset) {
        const double leave = samples[offset - 1];
        const double enter = samples[offset + window - 1];
        energy += enter * enter - leave * leave;
        if (energy < 0.0) {
            energy = 0.0;
        }
        if (energy > bestEnergy) {
            bestEnergy = energy;
            best = offset;
        }
    }

    if (bestEnergy < std::max(noiseWindowEnergy * 2.0, 1.0e-8)) {
        return -1 - kLookahead;
    }

    int peak = best;
    float peakAbs = 0.0f;
    for (int index = 0; index < window; ++index) {
        const auto sample = std::abs(samples[best + index]);
        if (sample > peakAbs) {
            peakAbs = sample;
            peak = best + index;
        }
    }
    return peak - kLookahead;
}

// Two passes of the same pedal differ by their hiss. The silent gap measures
// that hiss. While the pedal plays, the hiss can sit a little higher than in
// the gap. The allowance is that rise, and it stays close to the prediction so
// a real change still fails when the return is noisy.
bool residualIsHiss(double gainMatchedEsr, double startEnergy, int overlap, float noiseRms) {
    if (overlap <= 0 || startEnergy <= 0.0 || !(gainMatchedEsr < 1.0)) {
        return false;
    }
    const auto noisePower = static_cast<double>(noiseRms) * static_cast<double>(noiseRms);
    const auto predicted = 2.0 * noisePower * static_cast<double>(overlap) / startEnergy;
    constexpr double kHissMargin = 5.0;
    constexpr double kExtra = 0.03;
    const auto allowance = std::min(predicted * kHissMargin, predicted + kExtra);
    return gainMatchedEsr <= allowance;
}

}  // namespace

bool loadReamp(const juce::File& file, std::vector<float>& samples, juce::String* errorMessage) {
    samples.clear();
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (reader == nullptr) {
        setError(errorMessage, tr("Could not read {0}.", {file.getFileName()}));
        return false;
    }
    if (!std::isfinite(reader->sampleRate) || std::abs(reader->sampleRate - kSampleRate) > 0.5) {
        setError(errorMessage, tr("The reamp file must be 48 kHz."));
        return false;
    }
    constexpr auto maxFrames = static_cast<juce::int64>(kStandardFrames) * 2;
    if (reader->lengthInSamples < kRoundTripFrames || reader->lengthInSamples > maxFrames) {
        setError(errorMessage, tr("This is not NAM's standard input.wav."));
        return false;
    }

    const auto frames = static_cast<int>(reader->lengthInSamples);
    juce::AudioBuffer<float> buffer(1, frames);
    if (reader->numChannels == 0 || !reader->read(&buffer, 0, frames, 0, true, false) ||
        !std::all_of(buffer.getReadPointer(0), buffer.getReadPointer(0) + frames, [](float sample) {
            return std::isfinite(sample);
        })) {
        setError(errorMessage, tr("Could not decode {0}.", {file.getFileName()}));
        return false;
    }
    samples.assign(buffer.getReadPointer(0), buffer.getReadPointer(0) + frames);
    return true;
}

double windowEsr(const float* start, const float* end, int frames) {
    double error = 0.0;
    double energy = 0.0;
    for (int sample = 0; sample < frames; ++sample) {
        const double difference = static_cast<double>(start[sample]) - end[sample];
        error += difference * difference;
        energy += static_cast<double>(start[sample]) * start[sample];
    }
    return energy > 0.0 ? error / energy : 1.0;
}

double esr(const float* prediction, const float* target, int frames) {
    return windowEsr(prediction, target, frames);
}

Analysis analyse(const std::vector<float>& sent, const std::vector<float>& recorded) {
    Analysis analysis;
    const auto lastBlip = kBlips.back() + kLookback;
    if (sent.size() < static_cast<std::size_t>(kRoundTripFrames) || recorded.size() < static_cast<std::size_t>(lastBlip)) {
        return analysis;
    }

    for (const auto sample : recorded) {
        const auto magnitude = std::abs(sample);
        analysis.returnPeak = std::max(analysis.returnPeak, magnitude);
    }
    analysis.clipped = analysis.returnPeak >= 0.999f;

    float background = 0.0f;
    double noiseEnergy = 0.0;
    for (int sample = kNoiseStart; sample < kNoiseEnd; ++sample) {
        const auto value = recorded[static_cast<std::size_t>(sample)];
        background = std::max(background, std::abs(value));
        noiseEnergy += static_cast<double>(value) * value;
    }
    analysis.noiseRms = static_cast<float>(std::sqrt(noiseEnergy / (kNoiseEnd - kNoiseStart)));

    const auto noiseWindowEnergy = maxWindowEnergy(recorded, kNoiseStart, kNoiseEnd - kNoiseStart, 48);
    for (std::size_t blip = 0; blip < kBlips.size(); ++blip) {
        auto onset = clickOnset(recorded, kBlips[blip], background);
        if (onset < 0) {
            onset = clickOnsetEnergy(recorded, kBlips[blip], noiseWindowEnergy);
        }
        analysis.blipLatency[blip] = onset < 0 ? -1 : onset;
    }
    if (analysis.blipLatency[0] < 0 || analysis.blipLatency[1] < 0) {
        return analysis;
    }

    analysis.detected = true;
    // A few milliseconds of edge noise is still the same click. Keep the earlier
    // peak so the attack is not trimmed. A chirp locked by mistake is much further away.
    constexpr int kSameClick = 384;
    const auto clickGap = std::abs(analysis.blipLatency[0] - analysis.blipLatency[1]);
    const auto peakDb = juce::Decibels::gainToDecibels(analysis.returnPeak, -120.0f);
    if (clickGap > 0 && clickGap <= kSameClick && peakDb >= -24.0f && analysis.returnPeak >= analysis.noiseRms * 8.0f) {
        const auto earlier = std::min(analysis.blipLatency[0], analysis.blipLatency[1]);
        analysis.blipLatency[0] = earlier;
        analysis.blipLatency[1] = earlier;
    }
    analysis.latency = (analysis.blipLatency[0] + analysis.blipLatency[1]) / 2;
    // NAM keeps one sample of margin before the response so the model never needs the future.
    analysis.shift = std::max(0, analysis.latency - 1);

    if (sent.size() == static_cast<std::size_t>(kStandardFrames)) {
        const auto aligned = align(recorded, analysis.shift, kStandardFrames);
        analysis.replicateChecked = true;
        const auto* start = aligned.data();
        const auto* end = aligned.data() + (kStandardFrames - kValidationFrames);
        constexpr int kMatchFrames = 48'000;
        constexpr int kMaxDrift = 2'000;
        analysis.replicateEsr = windowEsr(start, end, kValidationFrames);
        // One-sample steps. A distorted waveform only matches at the exact lag,
        // so a coarse step would miss a clock slip and call it a tone change.
        // The search uses one second. NAM's own check uses the whole validation,
        // so the lag is scored again on the full window before it can be accepted.
        double best = 1.0e9;
        analysis.endDrift = 0;
        for (int drift = -kMaxDrift; drift <= kMaxDrift; ++drift) {
            const auto score = windowEsr(start, end + drift, kMatchFrames);
            if (score < best) {
                best = score;
                analysis.endDrift = drift;
            }
        }
        const auto overlap = kValidationFrames - std::abs(analysis.endDrift);
        const auto* overlapStart = start + (analysis.endDrift < 0 ? -analysis.endDrift : 0);
        const auto* overlapEnd = end + (analysis.endDrift > 0 ? analysis.endDrift : 0);
        analysis.alignedEsr = overlap > 0 ? windowEsr(overlapStart, overlapEnd, overlap) : 1.0;

        double startEnergy = 0.0;
        double endEnergy = 0.0;
        for (int sample = 0; sample < overlap; ++sample) {
            const auto value = overlapStart[sample];
            const auto other = overlapEnd[sample];
            startEnergy += static_cast<double>(value) * value;
            endEnergy += static_cast<double>(other) * other;
        }
        const auto matchScale = endEnergy > 0.0 ? std::sqrt(startEnergy / endEnergy) : 1.0;
        double matchedError = 0.0;
        for (int sample = 0; sample < overlap; ++sample) {
            const auto difference = static_cast<double>(overlapStart[sample]) - matchScale * overlapEnd[sample];
            matchedError += difference * difference;
        }
        analysis.gainMatchedEsr = startEnergy > 0.0 ? matchedError / startEnergy : 1.0;

        const auto startRms = overlap > 0 ? std::sqrt(startEnergy / overlap) : 0.0;
        if (analysis.replicateEsr < kReplicateEsrLimit) {
            analysis.issue = TakeIssue::None;
        } else if (analysis.alignedEsr < kReplicateEsrLimit) {
            analysis.issue = TakeIssue::Latency;
        } else if (analysis.gainMatchedEsr < kReplicateEsrLimit) {
            analysis.issue = TakeIssue::Level;
        } else if (startRms < static_cast<double>(analysis.noiseRms) * 4.0) {
            analysis.issue = TakeIssue::Hiss;
        } else {
            analysis.issue = TakeIssue::Changed;
        }

        // A one-second match with a drifted end is a clock slip. It is refused.
        // The take is not resampled to hide it.
        if (analysis.issue == TakeIssue::Changed &&
            residualIsHiss(analysis.gainMatchedEsr, startEnergy, overlap, analysis.noiseRms)) {
            analysis.issue = TakeIssue::None;
            analysis.hissWarning = true;
        }
    }
    return analysis;
}

void normalizePeak(std::vector<float>& aligned) {
    float peak = 0.0f;
    for (const auto sample : aligned) {
        peak = std::max(peak, std::abs(sample));
    }
    if (peak < 1.0e-8f || peak >= 0.999f) {
        return;
    }
    const auto gain = juce::Decibels::decibelsToGain(kTrainingPeakDb) / peak;
    for (auto& sample : aligned) {
        sample *= gain;
    }
}

void finishTake(std::vector<float>& aligned, const Analysis&) {
    normalizePeak(aligned);
}

std::vector<float> align(const std::vector<float>& recorded, int shift, int frames) {
    std::vector<float> aligned(static_cast<std::size_t>(std::max(0, frames)), 0.0f);
    const auto start = static_cast<std::size_t>(std::max(0, shift));
    if (start < recorded.size()) {
        const auto count = std::min(aligned.size(), recorded.size() - start);
        std::copy_n(recorded.begin() + static_cast<std::ptrdiff_t>(start), count, aligned.begin());
    }
    return aligned;
}

bool writeWav(const juce::File& file, const std::vector<float>& samples, juce::String* errorMessage) {
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
    if (stream == nullptr) {
        setError(errorMessage, tr("Could not create {0}.", {file.getFullPathName()}));
        return false;
    }

    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor(stream,
                                      juce::AudioFormatWriterOptions{}
                                          .withSampleRate(kSampleRate)
                                          .withNumChannels(1)
                                          .withBitsPerSample(24));
    if (writer == nullptr) {
        setError(errorMessage, tr("Could not write {0}.", {file.getFileName()}));
        return false;
    }

    const float* channels[] = {samples.data()};
    if (!writer->writeFromFloatArrays(channels, 1, static_cast<int>(samples.size()))) {
        setError(errorMessage, tr("Could not write {0}.", {file.getFileName()}));
        return false;
    }
    return true;
}

void md5Block(std::uint32_t state[4], const std::uint8_t block[64]) {
    static constexpr std::uint32_t kK[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
        0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
        0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
    static constexpr std::uint32_t kS[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
                                             5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
                                             4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                                             6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};

    std::uint32_t words[16];
    for (int index = 0; index < 16; ++index) {
        const auto* byte = block + index * 4;
        words[index] = static_cast<std::uint32_t>(byte[0]) | (static_cast<std::uint32_t>(byte[1]) << 8) |
                       (static_cast<std::uint32_t>(byte[2]) << 16) | (static_cast<std::uint32_t>(byte[3]) << 24);
    }

    auto a = state[0];
    auto b = state[1];
    auto c = state[2];
    auto d = state[3];
    for (int index = 0; index < 64; ++index) {
        std::uint32_t f = 0;
        int g = 0;
        if (index < 16) {
            f = (b & c) | (~b & d);
            g = index;
        } else if (index < 32) {
            f = (d & b) | (~d & c);
            g = (5 * index + 1) % 16;
        } else if (index < 48) {
            f = b ^ c ^ d;
            g = (3 * index + 5) % 16;
        } else {
            f = c ^ (b | ~d);
            g = (7 * index) % 16;
        }
        const auto sum = a + f + kK[index] + words[g];
        const auto rotated = (sum << kS[index]) | (sum >> (32 - kS[index]));
        a = d;
        d = c;
        c = b;
        b += rotated;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
}

juce::String md5Hex(const juce::File& file) {
    juce::FileInputStream stream(file);
    if (!stream.openedOk()) {
        return {};
    }

    std::uint32_t state[4] = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u};
    std::uint8_t block[64] = {};
    int filled = 0;
    std::uint64_t total = 0;
    for (;;) {
        const auto read = stream.read(block + filled, 64 - filled);
        if (read <= 0) {
            break;
        }
        filled += read;
        total += static_cast<std::uint64_t>(read);
        if (filled < 64) {
            break;
        }
        md5Block(state, block);
        filled = 0;
    }

    std::uint8_t padded[128] = {};
    if (filled > 0) {
        std::memcpy(padded, block, static_cast<size_t>(filled));
    }
    padded[filled] = 0x80;
    const auto lengthBytes = filled + 1;
    const auto lengthAt = lengthBytes <= 56 ? 56 : 120;
    const auto bits = total * 8;
    for (int index = 0; index < 8; ++index) {
        padded[lengthAt + index] = static_cast<std::uint8_t>((bits >> (8 * index)) & 0xffu);
    }
    md5Block(state, padded);
    if (lengthAt == 120) {
        md5Block(state, padded + 64);
    }

    juce::String hex;
    for (const auto word : state) {
        for (int byte = 0; byte < 4; ++byte) {
            hex << juce::String::toHexString(static_cast<int>((word >> (8 * byte)) & 0xffu)).paddedLeft('0', 2);
        }
    }
    return hex.toLowerCase();
}

}  // namespace AmpCapture
