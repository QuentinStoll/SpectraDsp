set(PROFILER_TEST_SOURCES
    TestRunner.cpp
    AmpCaptureTests.cpp
    AudioProcessorTests.cpp
    ProfileProcessorIntegrationTests.cpp
    ProfileManagerTests.cpp
    PresetCatalogTests.cpp
    LoggingTests.cpp
    DiagnosticsTests.cpp
    NotificationBannerTests.cpp
    UiSettingsTests.cpp
    MarketplaceClientTests.cpp
    AppUpdateTests.cpp
    SpectraEngineTests.cpp
    RateAdapterTests.cpp
    FxQualityTests.cpp
    FxSmoothingTests.cpp
    FxTunerTests.cpp
    FxPedalTests.cpp
    FxEffectsTests.cpp
    FxNewEffectsTests.cpp
    StageControlTests.cpp
    AmpConditionTests.cpp
    AudioContractTests.cpp
    LocalisationTests.cpp
)

add_executable(ProfilerTests EXCLUDE_FROM_ALL
    ${PROFILER_TEST_SOURCES}
    ../Source/Src/Components/NotificationBanner.cpp
    ../Source/Src/Logging.cpp
    ../Source/Src/Diagnostics.cpp
    ../Source/Src/CrashReporter.cpp
    ../Source/Src/AmpCapture.cpp
    ../Source/Src/PluginProcessor.cpp
    ../Source/Src/ChainBlocks.cpp
    ../Source/Src/Fx/FxCatalog.cpp
    ../Source/Src/Fx/PedalDrive.cpp
    ../Source/Src/Fx/FxDsp.cpp
    ../Source/Src/Fx/FxRack.cpp
    ../Source/Src/Fx/FxExtra.cpp
    ../Source/Src/ProfileManager.cpp
    ../Source/Src/PresetManager.cpp
    ../Source/Src/StageControl.cpp
    ../Source/Src/FactoryContent.cpp
    ../Source/Src/ProfileCatalog.cpp
    ../Source/Src/KeyVault.cpp
    ../Source/Src/SoundGroups.cpp
    ../Source/Src/Localisation.cpp
    ../Source/Src/LocalisationFrench.cpp
    ../Source/Src/UiSettings.cpp
    ../Source/Src/MarketplaceClient.cpp
    ../Source/Src/AppUpdate.cpp
    ../Source/Src/SpectraEngine.cpp
    ../Source/Src/SpectraAmp.cpp
    ../Source/Src/AmpCondition.cpp
)

target_include_directories(ProfilerTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/Support
    ${CMAKE_SOURCE_DIR}/Source/Include
)

target_compile_definitions(ProfilerTests PRIVATE
    SPECTRA_SOURCE_DIR="${CMAKE_SOURCE_DIR}/Source"
    JUCE_UNIT_TESTS=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0
    PROFILER_HEADLESS_TESTS=1
    JucePlugin_IsSynth=0
    JucePlugin_WantsMidiInput=1
    JucePlugin_ProducesMidiOutput=0
    JucePlugin_IsMidiEffect=0
    JucePlugin_Name="Spectra"
    SPECTRA_RELEASE_TAG="v2026.11.06-100"
    PROFILER_TEST_TEMP_ROOT="${CMAKE_CURRENT_BINARY_DIR}/tmp"
    PROFILER_TEST_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Fixtures"
    # spectra_nam is optimised outside Debug. The A2-Full realtime check needs that.
    $<$<NOT:$<CONFIG:Debug>>:PROFILER_NAM_OPTIMIZED_BUILD=1>
)

target_link_libraries(ProfilerTests PRIVATE
    juce::juce_audio_basics
    juce::juce_audio_formats
    juce::juce_audio_processors
    juce::juce_core
    juce::juce_data_structures
    juce::juce_dsp
    juce::juce_cryptography
    juce::juce_events
    juce::juce_graphics
    juce::juce_gui_basics
    ProfilerAssets
    RTNeural
    simdjson
    TracyClient
)

if(UNIX AND NOT APPLE)
    target_link_libraries(ProfilerTests PRIVATE CURL::libcurl)
endif()
if(WIN32)
    target_link_libraries(ProfilerTests PRIVATE crypt32)
endif()

apply_compiler_options(ProfilerTests)
profiler_link_nam_engine(ProfilerTests)
profiler_attach_spectra_dsp(ProfilerTests)

# Explicit paths keep the fixtures separate from the optional production runtime.
foreach(fixture IN ITEMS SpectraEngineFixture SpectraEngineWrongAbi)
    add_library(${fixture} MODULE EXCLUDE_FROM_ALL Support/SpectraEngineFixture.cpp)
    target_include_directories(${fixture} PRIVATE ../Source/Include)
    target_compile_definitions(${fixture} PRIVATE SPECTRA_DSP_BUILD)
    add_dependencies(ProfilerTests ${fixture})
    set_property(SOURCE SpectraEngineTests.cpp APPEND PROPERTY COMPILE_DEFINITIONS
        ${fixture}_PATH="$<TARGET_FILE:${fixture}>")
endforeach()
target_compile_definitions(SpectraEngineWrongAbi PRIVATE FIXTURE_WRONG_ABI)

if(PROFILER_ENABLE_COVERAGE)
    set(PROFILER_COVERAGE_DIR "${CMAKE_BINARY_DIR}/coverage")
    set(coverage_summary
        "${CMAKE_COMMAND}"
        "-DPROFILER_COVERAGE_MINIMUM=${PROFILER_COVERAGE_MINIMUM}"
        "-DPROFILER_COVERAGE_CONFIG=$<CONFIG>"
        "-DPROFILER_COVERAGE_SUMMARY=${PROFILER_COVERAGE_DIR}/summary.md"
    )

    target_compile_definitions(ProfilerTests PRIVATE
        PROFILER_ENABLE_COVERAGE=1
        JUCE_DISABLE_ASSERTIONS=1
        JUCE_LOG_ASSERTIONS=0
    )

    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
        target_compile_options(ProfilerTests PRIVATE -O0 -g --coverage)
        target_link_options(ProfilerTests PRIVATE --coverage)
    endif()

    if(MSVC)
        target_compile_options(ProfilerTests PRIVATE /Od /Zi /FS)
        target_link_options(ProfilerTests PRIVATE /DEBUG:FULL /INCREMENTAL:NO)
    endif()

    if(WIN32)
        # Include cases without individual CTest registrations in the same capture.
        add_test(NAME ProfilerTests.FullSuite COMMAND ProfilerTests --quiet)
        file(TO_NATIVE_PATH "${CMAKE_SOURCE_DIR}/Source" PROFILER_COVERAGE_SOURCE_DIR)
        file(TO_NATIVE_PATH "${PROFILER_COVERAGE_DIR}/html" PROFILER_COVERAGE_HTML_DIR)
        file(TO_NATIVE_PATH "${PROFILER_COVERAGE_DIR}/coverage.xml" PROFILER_COVERAGE_XML)

        add_custom_target(ProfilerCoverage
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${PROFILER_COVERAGE_DIR}"
            COMMAND "${PROFILER_OPENCPPCOVERAGE_EXE}"
                --quiet
                --cover_children
                --modules "*ProfilerTests.exe"
                --sources "${PROFILER_COVERAGE_SOURCE_DIR}"
                --export_type "html:${PROFILER_COVERAGE_HTML_DIR}"
                --export_type "cobertura:${PROFILER_COVERAGE_XML}"
                -- "${CMAKE_CTEST_COMMAND}" --test-dir "${CMAKE_BINARY_DIR}" -C "$<CONFIG>" --output-on-failure
            COMMAND ${coverage_summary} "-DPROFILER_COVERAGE_XML=${PROFILER_COVERAGE_DIR}/coverage.xml"
                -P "${CMAKE_SOURCE_DIR}/cmake/PrintCoverageSummary.cmake"
            COMMAND "${CMAKE_COMMAND}" -E echo "Coverage report: ${PROFILER_COVERAGE_DIR}/html/index.html"
            DEPENDS ProfilerTests
            WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
            USES_TERMINAL
            VERBATIM
        )
    else()
        add_custom_target(ProfilerCoverage
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${PROFILER_COVERAGE_DIR}"
            COMMAND "${PROFILER_LCOV_EXE}" --directory "${CMAKE_BINARY_DIR}" --zerocounters
            COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${CMAKE_BINARY_DIR}" --output-on-failure
            COMMAND "$<TARGET_FILE:ProfilerTests>" --quiet
            COMMAND "${PROFILER_LCOV_EXE}" --directory "${CMAKE_BINARY_DIR}" --capture --output-file "${PROFILER_COVERAGE_DIR}/coverage.info"
            COMMAND "${PROFILER_LCOV_EXE}" --extract "${PROFILER_COVERAGE_DIR}/coverage.info"
                "${CMAKE_SOURCE_DIR}/Source/*"
                --output-file "${PROFILER_COVERAGE_DIR}/coverage.filtered.info"
            COMMAND "${PROFILER_LCOV_EXE}" --summary "${PROFILER_COVERAGE_DIR}/coverage.filtered.info"
            COMMAND "${PROFILER_GENHTML_EXE}" "${PROFILER_COVERAGE_DIR}/coverage.filtered.info" --output-directory "${PROFILER_COVERAGE_DIR}/html"
            COMMAND ${coverage_summary} "-DPROFILER_COVERAGE_LCOV=${PROFILER_COVERAGE_DIR}/coverage.filtered.info"
                -P "${CMAKE_SOURCE_DIR}/cmake/PrintCoverageSummary.cmake"
            COMMAND "${CMAKE_COMMAND}" -E echo "Coverage report: ${PROFILER_COVERAGE_DIR}/html/index.html"
            DEPENDS ProfilerTests
            WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
            USES_TERMINAL
            VERBATIM
        )
    endif()
endif()

function(add_profiler_profile_manager_test test_name case_name)
    add_test(NAME ProfilerTests.ProfileManager.${test_name}
        COMMAND ProfilerTests --case "${case_name}")
endfunction()

add_profiler_profile_manager_test(CreateProfile "create profile")
add_profiler_profile_manager_test(ImportRecovery "profile recovery after invalid imports")
add_profiler_profile_manager_test(UpdateProfile "update profile")
add_profiler_profile_manager_test(DeleteProfile "delete profile")
add_profiler_profile_manager_test(ExportProfile "export profile")
add_profiler_profile_manager_test(ImportProfile "import profile")
add_profiler_profile_manager_test(RejectOutOfRangeNumericValue "reject out-of-range numeric value")
add_profiler_profile_manager_test(RejectNonStringPathValue "reject non-string path value")
add_profiler_profile_manager_test(RejectInvalidProfileJson "reject invalid profile JSON")
add_profiler_profile_manager_test(RejectUnsupportedProfileFormat "reject unsupported profile format")
add_profiler_profile_manager_test(ApplyParameterMapping "apply profile values to APVTS parameters")
add_profiler_profile_manager_test(SaveCurrentProfileSetting "save current profile setting")
add_profiler_profile_manager_test(ClearCurrentProfileSetting "clear current profile setting")
add_profiler_profile_manager_test(CaptureCurrentValues "capture current APVTS values with profile file paths")

function(add_profiler_preset_test test_name case_name)
    add_test(NAME ProfilerTests.Preset.${test_name}
        COMMAND ProfilerTests --case "${case_name}")
endfunction()

add_profiler_preset_test(RestoreChain "preset restores the chain")
add_profiler_preset_test(Lifecycle "preset lifecycle preserves the selected identity")
add_profiler_preset_test(EncryptedCatalog "catalog keeps profiles encrypted")
add_profiler_preset_test(PackSounds "catalog groups pack sounds")
add_profiler_preset_test(KeyVault "key vault seals a key for this computer")
add_profiler_preset_test(ForgetKeys "catalog forgets keys that left the account")
add_profiler_preset_test(AmpAfterRestart "downloaded amp opens again after a restart")
add_profiler_preset_test(SharedPresetFile "a shared preset travels as one file")
add_profiler_preset_test(FactoryPresets "factory presets stay read-only")
add_profiler_preset_test(FactoryCaptures "factory captures survive signing out")
add_profiler_preset_test(MissingCaptures "a preset names the captures it misses")

function(add_profiler_audio_processor_test test_name case_name)
    add_test(NAME ProfilerTests.AudioProcessor.${test_name}
        COMMAND ProfilerTests --case "${case_name}")
endfunction()

add_profiler_audio_processor_test(Metadata "audio processor metadata")
add_profiler_audio_processor_test(BusLayouts "audio processor bus layouts")
add_profiler_audio_processor_test(ParameterDefaults "audio processor parameter defaults")
add_profiler_audio_processor_test(StateRoundTrip "audio processor state round trip")
add_profiler_audio_processor_test(ChainLayoutRoundTrip "audio processor chain layout round trip")
add_profiler_audio_processor_test(ProcessBlockSmoke "audio processor process block smoke")
add_profiler_audio_processor_test(MuteClearsBuffer "audio processor mute clears buffer")
add_profiler_audio_processor_test(MasterZeroSilencesBuffer "audio processor master zero silences buffer")
add_profiler_audio_processor_test(NoiseGateZeroBypasses "audio processor noise gate zero bypasses")
add_profiler_audio_processor_test(NoiseGateDepthAndDecay "audio processor noise gate depth and decay")
add_profiler_audio_processor_test(GainChangesOutputLevel "audio processor gain changes output level")
add_profiler_audio_processor_test(SilentInputStaysSilent "audio processor silent input stays silent")
add_profiler_audio_processor_test(PrepareBlockSizes "audio processor handles prepare block sizes")
add_profiler_audio_processor_test(ReleaseAndReprepare "audio processor release and reprepare")
add_profiler_audio_processor_test(RejectMissingAssetFiles "audio processor rejects missing asset files")
add_profiler_audio_processor_test(AmpModelResidualAndBypass "audio processor amp model residual and bypass")
add_profiler_audio_processor_test(SpectraNeuralAmp "audio processor spectra neural amp")
add_profiler_audio_processor_test(InvalidInputs "reject invalid audio models and host parameters")
add_profiler_audio_processor_test(InvalidModelReplacement "invalid model replacement keeps the active amp")
add_profiler_audio_processor_test(PedalCloneLevel "audio processor pedal clone follows the level knob")
add_profiler_audio_processor_test(ChainBlocks "audio processor chain blocks stay independent")
add_profiler_audio_processor_test(AmpLevelMatch "audio processor amp level match")
add_profiler_audio_processor_test(OutputLimiter "audio processor output limiter")
add_profiler_audio_processor_test(NamA2Realtime "audio processor nam a2 realtime")
add_profiler_audio_processor_test(NamCloneQuality "audio processor nam clone quality")
add_profiler_audio_processor_test(CabinetIrReachesSignal "audio processor cabinet ir reaches the signal")
add_profiler_audio_processor_test(EffectChain "audio processor effect chain")
add_profiler_audio_processor_test(AmpCondition "audio processor condition stays on the amp")
add_profiler_audio_processor_test(ParallelRoute "audio processor parallel route")
add_profiler_audio_processor_test(ForkGraph "fork graph keeps bifurcations apart")
add_profiler_audio_processor_test(InvalidPayload "amp rejects empty and oversized model payloads")
add_profiler_audio_processor_test(LegacyModel "amp distinguishes legacy models from invalid neural models")
add_profiler_audio_processor_test(UnknownArchitecture "amp rejects unknown neural architectures")
add_profiler_audio_processor_test(LoadBeforePrepare "amp waits for preparation before rendering")
add_profiler_audio_processor_test(ReplaceModel "amp switches to a new valid model")
add_profiler_audio_processor_test(RecoverModel "amp recovers after a failed initial load")
add_profiler_audio_processor_test(Instances "amp renders independent instances and rejects invalid indices")
add_profiler_audio_processor_test(OversizedRender "amp renders a partial final block")
add_profiler_audio_processor_test(InvalidRender "amp rejects invalid render buffers")
add_profiler_audio_processor_test(ModelFile "audio processor loads and unloads a local nam file")

function(add_profiler_rate_adapter_test test_name case_name)
    add_test(NAME ProfilerTests.RateAdapter.${test_name}
        COMMAND ProfilerTests --case "${case_name}")
endfunction()

add_profiler_rate_adapter_test(InvalidRates "rate adapter rejects invalid sample rates")
add_profiler_rate_adapter_test(InvalidSizes "rate adapter rejects overflowing block sizes")
add_profiler_rate_adapter_test(Silence "rate adapter preserves silence across rate changes")
add_profiler_rate_adapter_test(Impulse "rate adapter reports the impulse latency")
add_profiler_rate_adapter_test(Partitions "rate adapter preserves irregular block boundaries")
add_profiler_rate_adapter_test(Reprepare "rate adapter clears history when reconfigured")
add_profiler_rate_adapter_test(Callback "rate adapter bounds callbacks and applies model gain")
add_profiler_rate_adapter_test(InvalidBuffers "rate adapter ignores invalid buffers and empty blocks")

add_test(NAME ProfilerTests.SpectraEngine.Session
    COMMAND ProfilerTests --case "spectra engine decrypts only after unlock")
add_test(NAME ProfilerTests.SpectraEngine.ProtectedAssets
    COMMAND ProfilerTests --case "protected assets load from memory")

function(add_profiler_amp_condition_test test_name case_name)
    add_test(NAME ProfilerTests.AmpCondition.${test_name}
        COMMAND ProfilerTests --case "${case_name}")
endfunction()

add_profiler_amp_condition_test(Off "condition off stays transparent")
add_profiler_amp_condition_test(RawFloor "raw floor is hum plus hiss")
add_profiler_amp_condition_test(DeathSag "death sag yields on a loud note")
add_profiler_amp_condition_test(IndependentSeeds "condition copies do not share a seed")
add_profiler_amp_condition_test(Unprepared "condition stays transparent before preparation")
add_profiler_amp_condition_test(Repeatable "condition preparation resets the seeded signal")
add_profiler_amp_condition_test(Limits "condition clamps profile and amount")
add_profiler_amp_condition_test(NonFinite "condition recovers from nonfinite input")

function(add_profiler_fx_quality_test test_name case_name)
    add_test(NAME ProfilerTests.FxQuality.${test_name}
        COMMAND ProfilerTests --case "${case_name}")
endfunction()

add_profiler_fx_quality_test(Screamer "drive screamer harmonics and alias floor")
add_profiler_fx_quality_test(DriveLatency "drive latency stays live")
add_profiler_fx_quality_test(DelayDry "delay mix keeps dry unity")
add_profiler_fx_quality_test(PlateOnset "plate holds the onset")
add_profiler_fx_quality_test(ReverseLevel "reverse sine stays level")
add_profiler_fx_quality_test(Harmonizer "harmonizer octave accuracy")
add_profiler_fx_quality_test(DropChord "drop chord stays a chord")
add_profiler_fx_quality_test(PingPong "ping pong holds a whole note")
add_profiler_fx_quality_test(HallStereo "hall tail is stereo")
add_profiler_fx_quality_test(DynamicEq "dynamic eq leaves the highs")
add_profiler_fx_quality_test(DriveUnprepared "drive leaves audio untouched before preparation")
add_profiler_fx_quality_test(DriveReset "drive reset clears the previous signal")
add_profiler_fx_quality_test(DriveLimits "drive clamps controls at both ends")
add_profiler_fx_quality_test(DriveBlocks "drive handles oversized blocks without changing the sound")
add_profiler_fx_quality_test(DriveTone "drive tone attenuates high frequencies")
add_profiler_fx_quality_test(DriveLevel "drive level follows decibels")

function(add_profiler_audio_contract_test test_name case_name)
    add_test(NAME ProfilerTests.AudioContract.${test_name}
        COMMAND ProfilerTests --case "${case_name}")
endfunction()

add_profiler_audio_contract_test(DryLatencyIsZero "audio contract dry latency is zero")
add_profiler_audio_contract_test(PedalLatencyMatchesTheDrive "audio contract pedal latency matches the drive")
add_profiler_audio_contract_test(HarmonizerLatencyMatchesTheParameter "audio contract harmonizer latency matches the parameter")
add_profiler_audio_contract_test(DropLatencyMatchesTheParameter "audio contract drop latency matches the parameter")
add_profiler_audio_contract_test(GateLookaheadMatchesTheParameter "audio contract gate lookahead matches the parameter")
add_profiler_audio_contract_test(BlockBoundariesStayContinuous "audio contract block boundaries stay continuous")
add_profiler_audio_contract_test(BypassSettlesWithoutAClick "audio contract bypass settles without a click")
add_profiler_audio_contract_test(OversizedBlockStaysFinite "audio contract oversized block stays finite")
add_profiler_audio_contract_test(SilenceStaysSilent "audio contract silence stays silent")
add_profiler_audio_contract_test(StagesStayRealtime "audio contract stages stay realtime")
add_profiler_audio_contract_test(HarmonizerOctaveStaysInTune "audio contract harmonizer octave stays in tune")
add_profiler_audio_contract_test(DropStaysInTune "audio contract drop stays in tune")

function(add_profiler_amp_capture_test test_name case_name)
    add_test(NAME ProfilerTests.AmpCapture.${test_name}
        COMMAND ProfilerTests --case "${case_name}")
endfunction()

add_profiler_amp_capture_test(FindsLatency "amp capture finds the blip latency")
add_profiler_amp_capture_test(LaterBurst "amp capture keeps the click when a later burst is louder")
add_profiler_amp_capture_test(RaggedEdge "amp capture follows the click peak past a ragged edge")
add_profiler_amp_capture_test(ClickPlateau "amp capture ignores a slightly louder sample later in the click")
add_profiler_amp_capture_test(SilentReturn "amp capture rejects a silent return")
add_profiler_amp_capture_test(CaptureLimits "amp capture handles length and clipping limits")
add_profiler_amp_capture_test(NoisyPedal "amp capture finds a click buried in pedal hiss")
add_profiler_amp_capture_test(ReplicateAndOutput "amp capture checks the replicate and writes a nam output")
add_profiler_amp_capture_test(EndDrift "amp capture separates a clock slip from a tone change")
add_profiler_amp_capture_test(BundledSignalHash "amp capture hashes the bundled signal")
add_profiler_amp_capture_test(HissResidual "amp capture accepts a hiss residual and rejects a tone change")
add_profiler_amp_capture_test(UnavailableDevice "amp capture retries after the audio device becomes available")
add_profiler_amp_capture_test(StandaloneLoopback "amp capture records a standalone loopback")
add_profiler_amp_capture_test(ZeroLatency "amp capture accepts zero latency")
add_profiler_amp_capture_test(MissingClick "amp capture rejects a missing second click")
add_profiler_amp_capture_test(AlignTail "amp capture pads a shifted recording with silence")
add_profiler_amp_capture_test(AlignNegative "amp capture clamps negative shifts")
add_profiler_amp_capture_test(AlignEmpty "amp capture handles empty and exhausted recordings")
add_profiler_amp_capture_test(Esr "amp capture measures relative squared error")
add_profiler_amp_capture_test(SilentEsr "amp capture handles zero reference energy")
add_profiler_amp_capture_test(Normalize "amp capture normalizes a negative peak without changing polarity")
add_profiler_amp_capture_test(PreserveExtremes "amp capture preserves clipped and nearly silent takes")
add_profiler_amp_capture_test(Unreadable "amp capture rejects unreadable wav files")
add_profiler_amp_capture_test(WrongRate "amp capture rejects an incorrect wav sample rate")
add_profiler_amp_capture_test(ShortWav "amp capture rejects a wav one frame too short")
add_profiler_amp_capture_test(MinimumWav "amp capture loads a minimum length wav")
add_profiler_amp_capture_test(WriteFailure "amp capture reports an unwritable destination")

function(add_profiler_profile_processor_integration_test test_name case_name)
    add_test(NAME ProfilerTests.ProfileProcessorIntegration.${test_name}
        COMMAND ProfilerTests --case "${case_name}")
endfunction()

add_profiler_profile_processor_integration_test(ApplyMapsProfileValues "profile processor apply maps profile values")
add_profiler_profile_processor_integration_test(TracksProfileAssetPaths "profile processor tracks profile asset paths")
add_profiler_profile_processor_integration_test(AppliedProfileAffectsAudio "profile processor applied profile affects audio")
add_profiler_profile_processor_integration_test(SyncsCurrentProfileSelection "profile processor syncs current profile selection")

function(add_profiler_logging_test test_name case_name)
    add_test(NAME ProfilerTests.Logging.${test_name}
        COMMAND ProfilerTests --case "${case_name}")
endfunction()

add_profiler_logging_test(CreateAndFind "create and find logger")
add_profiler_logging_test(DuplicateCreateThrows "duplicate create throws")
add_profiler_logging_test(GetMissingThrows "get non-existent throws")
add_profiler_logging_test(FormatLabels "format log labels")
add_profiler_logging_test(ConfigAndFileOutput "parse config and write log file")
add_profiler_logging_test(Application "application logging and audio isolation")
add_profiler_logging_test(Actions "application actions and parameter gestures")
set_tests_properties(ProfilerTests.Logging.Application ProfilerTests.Logging.Actions PROPERTIES RUN_SERIAL TRUE)

function(add_profiler_ui_settings_test test_name case_name)
    add_test(NAME ProfilerTests.UiSettings.${test_name}
        COMMAND ProfilerTests --case "${case_name}")
    # These cases temporarily change the settings read by every processor.
    set_tests_properties(ProfilerTests.UiSettings.${test_name} PROPERTIES RUN_SERIAL TRUE)
endfunction()

add_profiler_ui_settings_test(DefaultsAndNormalisation "ui settings defaults and normalisation")
add_profiler_ui_settings_test(Persistence "ui settings persistence")
add_profiler_ui_settings_test(InvalidJson "ui settings invalid JSON")

function(add_profiler_diagnostics_test test_name case_name)
    add_test(NAME ProfilerTests.Diagnostics.${test_name}
        COMMAND ProfilerTests --case "${case_name}")
endfunction()

add_profiler_diagnostics_test(LogFollowsSettings "diagnostics log follows the settings")
add_profiler_diagnostics_test(PruneFiles "diagnostics keeps the newest files")
add_profiler_diagnostics_test(CrashCommandLine "crash report opens only our own files")
add_profiler_diagnostics_test(CrashIssue "crash issue is filled in and fits an address")

# Processors read these preferences at startup, so the settings tests need exclusive access.
set_tests_properties(ProfilerTests.Diagnostics.LogFollowsSettings PROPERTIES RUN_SERIAL TRUE)

function(add_profiler_notification_banner_test test_name case_name)
    add_test(NAME ProfilerTests.NotificationBanner.${test_name}
        COMMAND ProfilerTests --case "${case_name}")
endfunction()

add_profiler_notification_banner_test(Lifecycle "notification banner lifecycle")
add_profiler_notification_banner_test(Painting "notification banner painting")

function(add_profiler_marketplace_test test_name case_name)
    add_test(NAME ProfilerTests.Marketplace.${test_name}
        COMMAND ProfilerTests --case "${case_name}")
endfunction()

add_profiler_marketplace_test(InvalidResponses "marketplace rejects malformed responses")
add_profiler_marketplace_test(Login "marketplace login")
add_profiler_marketplace_test(Mfa "marketplace mfa")
add_profiler_marketplace_test(Library "marketplace library")
add_profiler_marketplace_test(SessionRecovery "marketplace session recovery")
add_profiler_marketplace_test(InvalidPayloads "marketplace invalid responses")
add_profiler_marketplace_test(Session "marketplace session file")
add_profiler_marketplace_test(IrCapture "marketplace ir capture")
add_profiler_marketplace_test(AmpTraining "marketplace amp training")
add_profiler_marketplace_test(Factory "marketplace factory content")
add_profiler_marketplace_test(SharedPresets "marketplace shared presets")
add_profiler_marketplace_test(FactoryDownload "marketplace factory download")
add_profiler_marketplace_test(TrainingCredits "marketplace training credits")

add_test(NAME ProfilerTests.SpectraEngine.Runtime COMMAND ProfilerTests --case "spectra engine runtime contract")
add_test(NAME ProfilerTests.SpectraEngine.IrCapture COMMAND ProfilerTests --case "spectra engine IR capture")
add_test(NAME ProfilerTests.SpectraEngine.Unavailable COMMAND ProfilerTests --case "spectra engine clears stale output")

function(add_profiler_app_update_test test_name case_name)
    add_test(NAME ProfilerTests.AppUpdate.${test_name}
        COMMAND ProfilerTests --case "${case_name}")
endfunction()

add_profiler_app_update_test(TagOrder "app update tag order")
add_profiler_app_update_test(ParseLatest "app update parse latest")

function(add_profiler_localisation_test test_name case_name)
    add_test(NAME ProfilerTests.Localisation.${test_name}
        COMMAND ProfilerTests --case "${case_name}")
endfunction()

add_profiler_localisation_test(FrenchCoverage "every interface text has a French version")
add_profiler_localisation_test(Switch "language switch keeps accents and values")

function(add_profiler_live_test test_name case_name)
    add_test(NAME ProfilerTests.Live.${test_name}
        COMMAND ProfilerTests --case "${case_name}")
endfunction()

add_profiler_live_test(Expression "an expression pedal drives a knob across its calibrated travel")
add_profiler_live_test(Footswitch "footswitches toggle on press or follow a latching switch")
add_profiler_live_test(Learn "learning maps the next control moved")
add_profiler_live_test(Actions "looper, tap tempo, scenes and setlist from the controller")
add_profiler_live_test(MapSaved "the MIDI map survives a restart")
add_profiler_live_test(Scenes "scenes recall values and on/off states and travel with the preset")
add_profiler_live_test(Setlist "the setlist and program changes step through presets")
add_profiler_live_test(MonoDi "mono plus DI puts the dry guitar on the right")
add_profiler_live_test(TapAverage "tap tempo averages the last taps")
add_profiler_live_test(ProcessorMidi "the processor obeys the foot controller")
add_profiler_live_test(DirectBus "the direct output carries the dry guitar")
add_profiler_live_test(MapEditing "editing the MIDI map")
add_profiler_live_test(TapButton "the tap button and the tempo")
add_profiler_live_test(FxLoopJacks "the FX loop reaches the interface's jacks")

function(add_profiler_new_fx_test test_name case_name)
    add_test(NAME ProfilerTests.NewEffects.${test_name}
        COMMAND ProfilerTests --case "${case_name}")
endfunction()

add_profiler_new_fx_test(Tremolo "tremolo modes keep the level and modulate by the depth")
add_profiler_new_fx_test(Wah "wah sweeps its peak and keeps its level at any sample rate")
add_profiler_new_fx_test(Vibe "vibe notches move with the lamp")
add_profiler_new_fx_test(PhaserNotches "phaser notches sit around the centre frequency")
add_profiler_new_fx_test(AnalogDelay "analog delay echoes on time and darkens with length")
add_profiler_new_fx_test(VolumeUtility "volume pedal and utility gains")
add_profiler_new_fx_test(Metronome "metronome clicks on the tempo with an accent")
add_profiler_new_fx_test(Looper "looper records, plays without a seam, overdubs and undoes")
add_profiler_new_fx_test(Layout "layouts with the new blocks survive a save")
add_profiler_new_fx_test(EveryMode "every mode of the new blocks plays clean")
add_profiler_new_fx_test(FxLoop "the FX loop sends, returns and blends")

add_test(NAME ProfilerTests.FxPedal.ModelBounds COMMAND ProfilerTests --case "drive model indices stay in range")
