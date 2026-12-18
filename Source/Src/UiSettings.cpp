#include "UiSettings.h"

#include "SettingsPath.h"

namespace {
const juce::String uiSettingsFileName{"ui_settings.json"};
const juce::Identifier troubleshootingSettingId{"troubleshootingSetting"};
const juce::Identifier hardwareInfoSettingId{"hardwareInfoSetting"};
const juce::Identifier neuralQualitySettingId{"neuralQualitySetting"};
const juce::Identifier languageSettingId{"languageSetting"};

constexpr int defaultToggleSetting = 1;
constexpr int firstToggleSetting = 1;
constexpr int lastToggleSetting = 2;
constexpr int defaultNeuralQualitySetting = 1;
constexpr int firstNeuralQualitySetting = 1;
constexpr int lastNeuralQualitySetting = 3;

juce::File getUiSettingsFile() {
    return getFileInSettingsFolder(uiSettingsFileName);
}

juce::DynamicObject loadUiSettingsObject() {
    juce::DynamicObject settingsObject;
    const auto settingsFile = getUiSettingsFile();

    if (!settingsFile.existsAsFile()) {
        return settingsObject;
    }

    const auto parsed = juce::JSON::parse(settingsFile.loadFileAsString());
    if (auto* loadedSettings = parsed.getDynamicObject()) {
        settingsObject = *loadedSettings;
    }

    return settingsObject;
}

void saveUiSettingsObject(const juce::DynamicObject& settingsObject) {
    juce::String json = "{";
    bool firstProperty = true;

    const auto appendProperty = [&](const juce::Identifier& propertyId) {
        if (!settingsObject.hasProperty(propertyId)) {
            return;
        }

        if (!firstProperty) {
            json << ",";
        }

        firstProperty = false;
        json << "\"" << propertyId.toString() << "\":"
             << settingsObject.getProperty(propertyId).toString();
    };

    appendProperty(troubleshootingSettingId);
    appendProperty(hardwareInfoSettingId);
    appendProperty(neuralQualitySettingId);
    appendProperty(languageSettingId);

    json << "}";
    getUiSettingsFile().replaceWithText(json);
}

int normaliseToggleSetting(int settingId) {
    if (settingId < firstToggleSetting || settingId > lastToggleSetting) {
        return defaultToggleSetting;
    }

    return settingId;
}

int loadIntSetting(const juce::DynamicObject& settingsObject,
                   const juce::Identifier& propertyId,
                   int defaultValue) {
    if (settingsObject.hasProperty(propertyId)) {
        return static_cast<int>(settingsObject.getProperty(propertyId));
    }

    return defaultValue;
}
}  // namespace

namespace UiSettings {
int loadLanguageSetting() {
    const auto value = loadIntSetting(loadUiSettingsObject(), languageSettingId, 0);
    return value == 1 || value == 2 ? value : 0;
}

void saveLanguageSetting(int settingId) {
    auto settingsObject = loadUiSettingsObject();
    settingsObject.setProperty(languageSettingId, settingId == 1 || settingId == 2 ? settingId : 0);
    saveUiSettingsObject(settingsObject);
}

int loadTroubleshootingSetting() {
    const auto settingsObject = loadUiSettingsObject();
    return normaliseToggleSetting(
        loadIntSetting(settingsObject, troubleshootingSettingId, defaultToggleSetting));
}

void saveTroubleshootingSetting(int settingId) {
    auto settingsObject = loadUiSettingsObject();
    settingsObject.setProperty(troubleshootingSettingId,
                               normaliseToggleSetting(settingId));
    saveUiSettingsObject(settingsObject);
}

int loadHardwareInfoSetting() {
    const auto settingsObject = loadUiSettingsObject();
    return normaliseToggleSetting(
        loadIntSetting(settingsObject, hardwareInfoSettingId, defaultToggleSetting));
}

void saveHardwareInfoSetting(int settingId) {
    auto settingsObject = loadUiSettingsObject();
    settingsObject.setProperty(hardwareInfoSettingId,
                               normaliseToggleSetting(settingId));
    saveUiSettingsObject(settingsObject);
}

int normaliseNeuralQualitySetting(int settingId) {
    if (settingId < firstNeuralQualitySetting || settingId > lastNeuralQualitySetting) {
        return defaultNeuralQualitySetting;
    }

    return settingId;
}

int loadNeuralQualitySetting() {
    const auto settingsObject = loadUiSettingsObject();
    return normaliseNeuralQualitySetting(
        loadIntSetting(settingsObject, neuralQualitySettingId, defaultNeuralQualitySetting));
}

void saveNeuralQualitySetting(int settingId) {
    auto settingsObject = loadUiSettingsObject();
    settingsObject.setProperty(neuralQualitySettingId,
                               normaliseNeuralQualitySetting(settingId));
    saveUiSettingsObject(settingsObject);
}
}  // namespace UiSettings
