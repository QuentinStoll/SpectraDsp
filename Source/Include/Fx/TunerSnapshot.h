#pragma once

namespace Fx {
struct TunerSnapshot {
    int count = 0;
    int midi[6]{};
    float cents[6]{};
    float frequency[6]{};
    float confidence = 0.0f;
    float strobe = 0.0f;
    float reference = 440.0f;
    // Input level in dBFS, so the display can say when the signal is too low.
    float levelDb = -120.0f;
    int mode = 0;
    // True while the last note is held on screen after the string stopped.
    bool held = false;
    bool muted = false;
};
}  // namespace Fx
