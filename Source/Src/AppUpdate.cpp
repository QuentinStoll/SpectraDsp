#include "AppUpdate.h"

#include "Localisation.h"
#include "SettingsPath.h"

#ifndef SPECTRA_RELEASE_TAG
#include "SpectraReleaseTag.h"
#define SPECTRA_RELEASE_TAG SPECTRA_RELEASE_TAG_VALUE
#endif

namespace AppUpdate {
namespace {
struct ReleaseId {
    bool valid = false;
    bool calendar = false;
    int part[4] = {};
};

ReleaseId parseReleaseId(const juce::String& tag) {
    ReleaseId id;
    auto body = tag.trim();
    if (body.startsWithIgnoreCase("v")) {
        body = body.substring(1);
    }

    if (body.isEmpty() || !body.containsOnly("0123456789.-")) {
        return id;
    }
    int count = 0;
    juce::String digits;
    const auto push = [&]() {
        if (digits.isEmpty() || digits.length() > 9 || count >= 4) {
            count = -1;
            return;
        }
        id.part[count++] = digits.getIntValue();
        digits.clear();
    };

    for (int index = 0; index < body.length(); ++index) {
        const auto character = body[index];
        if (juce::CharacterFunctions::isDigit(character)) {
            digits += character;
        } else {
            push();
            if (count < 0) {
                return id;
            }
        }
    }
    push();

    id.valid = count > 0 && id.part[0] > 0;
    id.calendar = id.part[0] >= 2000;
    return id;
}

juce::String jsonString(const juce::var& object, const juce::Identifier& key) {
    if (auto* dynamicObject = object.getDynamicObject()) {
        if (dynamicObject->hasProperty(key)) {
            const auto value = dynamicObject->getProperty(key);
            return value.isString() ? value.toString() : juce::String{};
        }
    }
    return {};
}

constexpr auto releaseBase = "https://github.com/QuentinStoll/SpectraDsp/releases/download/";

bool validInstallerUrl(const juce::String& url, const juce::String& name) {
    if (!url.startsWith(releaseBase)) {
        return false;
    }
    const auto path = url.substring(juce::String(releaseBase).length());
    const auto tag = path.upToFirstOccurrenceOf("/", false, false);
    return parseReleaseId(tag).valid && path == tag + "/" + name && name.isNotEmpty() &&
           !name.containsAnyOf("/\\?#");
}

juce::String displayTag(const juce::String& tag) {
    return tag.startsWithIgnoreCase("v") ? tag.substring(1) : tag;
}

juce::StringArray changeNotes(const juce::String& body) {
    juce::StringArray notes;
    const auto marker = body.indexOfIgnoreCase("## What's Changed");
    const auto section = marker >= 0 ? body.substring(marker) : juce::String();
    for (const auto& raw : juce::StringArray::fromLines(section)) {
        auto line = raw.trim();
        if (line.startsWithIgnoreCase("**Full Changelog")) {
            break;
        }
        if (!line.startsWith("* ") && !line.startsWith("- ")) {
            continue;
        }
        auto text = line.substring(2).trim();
        const auto attribution = text.indexOfIgnoreCase(" by @");
        if (attribution > 0) {
            text = text.substring(0, attribution).trim();
        }
        text = text.removeCharacters("`");
        if (text.isEmpty()) {
            continue;
        }
        notes.add(text);
        if (notes.size() >= 6) {
            break;
        }
    }
    return notes;
}

juce::File skippedTagFile() {
    return getSettingsFolder().getChildFile("skipped_update.txt");
}

juce::String httpGet(const juce::String& url, const juce::String& extraHeaders, int* statusCode) {
    juce::URL request(url);
    const auto options = juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inAddress)
                             .withConnectionTimeoutMs(20000)
                             .withExtraHeaders("User-Agent: Spectra\r\n" + extraHeaders)
                             .withHttpRequestCmd("GET")
                             .withStatusCode(statusCode);
    if (auto stream = request.createInputStream(options)) {
        constexpr int maxReleaseBytes = 2 * 1024 * 1024;
        juce::MemoryBlock body;
        const auto length = stream->getTotalLength();
        const auto received = stream->readIntoMemoryBlock(body, maxReleaseBytes + 1);
        if (received > maxReleaseBytes || (length >= 0 && length != static_cast<juce::int64>(received))) {
            return {};
        }
        return body.toString();
    }
    return {};
}

juce::String thisOs() {
#if JUCE_WINDOWS
    return "windows";
#elif JUCE_MAC
    return "macos";
#else
    return "linux";
#endif
}

juce::String thisArch() {
#if JUCE_ARM || defined(__aarch64__) || defined(_M_ARM64)
    return "arm64";
#else
    return "x64";
#endif
}
}  // namespace

juce::String currentTag() {
    // This revision does not change Spectra. Shipping it only publishes a newer release tag.
    return SPECTRA_RELEASE_TAG;
}

juce::String installerFileName(const juce::String& os, const juce::String& arch) {
    const auto extension = os == "windows" ? "exe" : (os == "macos" ? "pkg" : "run");
    return "Spectra-" + os + "-" + arch + "." + extension;
}

juce::String expectedInstallerName() {
    return installerFileName(thisOs(), thisArch());
}

int runNumberFromTag(const juce::String& tag) {
    const auto trimmed = tag.trim();
    const auto dash = trimmed.lastIndexOfChar('-');
    const auto numberText = dash >= 0 ? trimmed.substring(dash + 1) : trimmed;
    if (!numberText.containsOnly("0123456789") || numberText.isEmpty()) {
        return 0;
    }
    return numberText.getIntValue();
}

bool isNewer(const juce::String& latestTag, const juce::String& currentTag) {
    const auto latest = parseReleaseId(latestTag);
    const auto current = parseReleaseId(currentTag);
    if (!latest.valid) {
        return false;
    }
    if (!current.valid || latest.calendar != current.calendar) {
        return current.valid ? latest.calendar != current.calendar : true;
    }

    for (int index = 0; index < 4; ++index) {
        if (latest.part[index] != current.part[index]) {
            return latest.part[index] > current.part[index];
        }
    }
    return false;
}

bool isInstalledRelease() {
    return parseReleaseId(currentTag()).valid;
}

Offer parseLatestJson(const juce::String& json,
                      const juce::String& installerName,
                      const juce::String& installedTag) {
    Offer offer;
    offer.currentTag = installedTag;
    offer.installerName = installerName;

    const auto parsed = juce::JSON::parse(json);
    if (!parsed.isObject()) {
        offer.message = tr("Could not read the GitHub release.");
        return offer;
    }

    offer.latestTag = jsonString(parsed, "tag_name");
    offer.changes = changeNotes(jsonString(parsed, "body"));
    if (auto* assets = parsed.getProperty("assets", {}).getArray()) {
        for (const auto& asset : *assets) {
            if (jsonString(asset, "name") == installerName) {
                const auto url = jsonString(asset, "browser_download_url");
                if (validInstallerUrl(url, installerName) && url == releaseBase + offer.latestTag + "/" + installerName) {
                    offer.installerUrl = url;
                }
                break;
            }
        }
    }

    if (offer.latestTag.isEmpty()) {
        offer.message = tr("The latest GitHub release has no version tag.");
        return offer;
    }
    if (offer.installerUrl.isEmpty()) {
        offer.message = tr("No installer for this computer in {0}.", {displayTag(offer.latestTag)});
        return offer;
    }
    if (!isNewer(offer.latestTag, installedTag)) {
        offer.message = tr("Spectra is up to date.");
        return offer;
    }

    offer.available = true;
    offer.message = tr("Spectra {0} is ready.", {displayTag(offer.latestTag)});
    return offer;
}

Offer checkLatest() {
    int status = 0;
    const auto body = httpGet(githubLatestUrl, "Accept: application/vnd.github+json\r\n", &status);
    if (status != 200 || body.isEmpty()) {
        Offer offer;
        offer.currentTag = currentTag();
        offer.installerName = expectedInstallerName();
        offer.message = tr("Could not reach GitHub. Check your connection and try again.");
        return offer;
    }
    return parseLatestJson(body, expectedInstallerName(), currentTag());
}

juce::String skippedTag() {
    const auto file = skippedTagFile();
    if (!file.existsAsFile()) {
        return {};
    }
    return file.loadFileAsString().trim();
}

void rememberSkippedTag(const juce::String& tag) {
    auto file = skippedTagFile();
    file.getParentDirectory().createDirectory();
    file.replaceWithText(tag.trim());
}

bool downloadInstaller(const juce::String& url,
                       const juce::File& destination,
                       juce::String* error,
                       const std::function<void(float)>& onProgress) {
    const auto fail = [error](const juce::String& message) {
        if (error != nullptr) {
            *error = message;
        }
        return false;
    };
    if (!validInstallerUrl(url, expectedInstallerName())) {
        return fail(tr("Invalid installer link. Check for updates again."));
    }
    int status = 0;
    juce::URL request(url);
    const auto options = juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inAddress)
                             .withConnectionTimeoutMs(120000)
                             .withExtraHeaders("User-Agent: Spectra\r\nAccept: application/octet-stream\r\n")
                             .withHttpRequestCmd("GET")
                             .withStatusCode(&status);
    auto stream = request.createInputStream(options);
    if (stream == nullptr || status != 200) {
        return fail(tr("Could not download the installer. Check your connection and try again."));
    }

    const auto diskError = tr("Could not save the installer. Check disk space and write permissions.");
    if (!destination.getParentDirectory().createDirectory().wasOk()) {
        return fail(diskError);
    }
    juce::TemporaryFile temporary(destination);
    auto out = temporary.getFile().createOutputStream();
    if (out == nullptr) {
        return fail(diskError);
    }

    const auto total = stream->getTotalLength();
    juce::int64 written = 0;
    char buffer[64 * 1024];
    for (;;) {
        const auto read = stream->read(buffer, static_cast<int>(sizeof(buffer)));
        if (read <= 0) {
            break;
        }
        if (written + read > 512 * 1024 * 1024) {
            return fail(tr("The installer is too large. Check for updates again."));
        }
        if (!out->write(buffer, static_cast<size_t>(read))) {
            return fail(diskError);
        }
        written += read;
        if (onProgress != nullptr && total > 0) {
            onProgress(static_cast<float>(written) / static_cast<float>(total));
        }
    }
    out->flush();
    const bool success = out->getStatus().wasOk();
    out.reset();
    if (!success) {
        return fail(diskError);
    }
    if (written <= 0 || (total >= 0 && written != total)) {
        return fail(tr("The installer download was incomplete. Try again."));
    }
    if (!temporary.overwriteTargetFileWithTemporary()) {
        return fail(diskError);
    }
    if (onProgress != nullptr) {
        onProgress(1.0f);
    }
    return true;
}

bool launchInstaller(const juce::File& installer, juce::String* error) {
    if (!installer.existsAsFile()) {
        if (error != nullptr) {
            *error = tr("The installer file is missing. Download it again.");
        }
        return false;
    }

#if JUCE_MAC
    juce::ChildProcess quarantine;
    quarantine.start("xattr -d com.apple.quarantine \"" + installer.getFullPathName() + "\"");
    quarantine.waitForProcessToFinish(2000);
#elif JUCE_LINUX
    installer.setExecutePermission(true);
#endif

    if (!installer.startAsProcess()) {
        installer.revealToUser();
        if (error != nullptr) {
            *error = tr("Could not open the installer. Check your permissions and try again.");
        }
        return false;
    }
    return true;
}
}  // namespace AppUpdate
