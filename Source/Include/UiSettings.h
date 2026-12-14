#pragma once

#include <JuceHeader.h>

namespace UiSettings {
int loadBackgroundColourPreset();
void saveBackgroundColourPreset(int presetId);
int normaliseBackgroundColourPreset(int presetId);

int loadTroubleshootingSetting();
void saveTroubleshootingSetting(int settingId);

int loadHardwareInfoSetting();
void saveHardwareInfoSetting(int settingId);

// Neural amp quality: 1 Auto, 2 Full, 3 Light.
int loadNeuralQualitySetting();
void saveNeuralQualitySetting(int settingId);
int normaliseNeuralQualitySetting(int settingId);
}  // namespace UiSettings
