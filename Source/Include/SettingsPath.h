#pragma once
#include <JuceHeader.h>

#if !JUCE_WINDOWS
#include <sys/stat.h>
#endif

/**
 * Restricts a file holding secrets to its owner. Windows user folders already are.
 */
inline void keepPrivate(const juce::File& file) {
#if JUCE_WINDOWS
    juce::ignoreUnused(file);
#else
    ::chmod(file.getFullPathName().toRawUTF8(), S_IRUSR | S_IWUSR);
#endif
}

/**
 * Returns the JUCE File object pointing to the application's data subfolder.
 * Path: [AppData]/[PluginName]
 */
static juce::File getSettingsFolder() {
#if defined(PROFILER_HEADLESS_TESTS) && PROFILER_HEADLESS_TESTS
    juce::File rootDir(PROFILER_TEST_TEMP_ROOT);
#else
    juce::File rootDir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory);
#endif
    juce::File subFolder = rootDir.getChildFile(ProjectInfo::projectName);
    if (!subFolder.exists())
        subFolder.createDirectory();
    return subFolder;
}

/**
 * Attempts to find a file by name within the settings folder.
 * Returns the File object. You can check .exists() on the result.
 */
static juce::File getFileInSettingsFolder(const juce::String& fileName) {
    return getSettingsFolder().getChildFile(fileName);
}
