#pragma once

#include <array>

namespace FxDsp {
enum class LooperCommand : int {
    RecordPlayDub = 1,  // the one footswitch: record, then play, then overdub, then play...
    Stop,
    Play,
    Undo,
    Clear
};

enum class LooperState : int {
    Empty = 0,
    Recording,
    Playing,
    Overdubbing,
    Stopped
};

struct LooperSettings {
    float level = 100.0f;
    float feedback = 100.0f;
    bool half = false;
    bool reverse = false;
};

struct LooperSnapshot {
    LooperState state = LooperState::Empty;
    float lengthSeconds = 0.0f;
    float position = 0.0f;
    float maxSeconds = 60.0f;
    bool canUndo = false;
    std::array<float, 128> overview{};
};
}  // namespace FxDsp
