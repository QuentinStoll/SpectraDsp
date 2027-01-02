#pragma once

#include <JuceHeader.h>

namespace UiSettings {

// Langue de l'interface : 0 suit le système, 1 anglais, 2 français.
int loadLanguageSetting();
void saveLanguageSetting(int settingId);

int loadTroubleshootingSetting();
void saveTroubleshootingSetting(int settingId);

int loadHardwareInfoSetting();
void saveHardwareInfoSetting(int settingId);
unsigned loggingRevision() noexcept;

// Neural amp quality: 1 Auto, 2 Full, 3 Light.
int loadNeuralQualitySetting();
void saveNeuralQualitySetting(int settingId);
int normaliseNeuralQualitySetting(int settingId);
}  // namespace UiSettings
