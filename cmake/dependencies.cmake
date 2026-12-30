include(FetchContent)

set(FETCHCONTENT_QUIET OFF)
set(FETCHCONTENT_UPDATES_DISCONNECTED ON CACHE BOOL "Skip dependency update checks after the first download" FORCE)

# coverage tools ------------

if(PROFILER_ENABLE_COVERAGE AND WIN32)
    set(PROFILER_OPENCPPCOVERAGE_VERSION "0.9.9.0")
    set(PROFILER_OPENCPPCOVERAGE_DIR "${CMAKE_BINARY_DIR}/_deps/opencppcoverage")

    find_program(PROFILER_OPENCPPCOVERAGE_EXE
        NAMES OpenCppCoverage.exe OpenCppCoverage
        PATHS
            "${PROFILER_OPENCPPCOVERAGE_DIR}"
            "$ENV{ProgramFiles}/OpenCppCoverage"
            "C:/Program Files/OpenCppCoverage"
            "C:/Program Files (x86)/OpenCppCoverage"
    )

    if(NOT PROFILER_OPENCPPCOVERAGE_EXE)
        set(_opencppcoverage_setup_dir "${CMAKE_BINARY_DIR}/_deps/opencppcoverage-setup")
        set(_opencppcoverage_setup "${_opencppcoverage_setup_dir}/OpenCppCoverageSetup.exe")
        set(_opencppcoverage_url
            "https://github.com/OpenCppCoverage/OpenCppCoverage/releases/download/release-${PROFILER_OPENCPPCOVERAGE_VERSION}/OpenCppCoverageSetup-x64-${PROFILER_OPENCPPCOVERAGE_VERSION}.exe"
        )
        set(_opencppcoverage_setup_bytes 16864947)

        file(MAKE_DIRECTORY "${_opencppcoverage_setup_dir}")
        file(MAKE_DIRECTORY "${PROFILER_OPENCPPCOVERAGE_DIR}")
        file(TO_NATIVE_PATH "${PROFILER_OPENCPPCOVERAGE_DIR}" _opencppcoverage_dir)
        find_program(_opencppcoverage_7z NAMES 7z 7za PATHS "C:/Program Files/7-Zip")

        foreach(_opencppcoverage_attempt RANGE 1 3)
            message(STATUS "Coverage: downloading OpenCppCoverage (attempt ${_opencppcoverage_attempt})")
            file(DOWNLOAD "${_opencppcoverage_url}" "${_opencppcoverage_setup}"
                SHOW_PROGRESS
                TLS_VERIFY ON
                STATUS _opencppcoverage_download
            )
            list(GET _opencppcoverage_download 0 _opencppcoverage_download_code)
            if(NOT _opencppcoverage_download_code EQUAL 0)
                message(WARNING "Coverage: OpenCppCoverage download failed: ${_opencppcoverage_download}")
                continue()
            endif()

            file(SIZE "${_opencppcoverage_setup}" _opencppcoverage_size)
            if(NOT _opencppcoverage_size EQUAL _opencppcoverage_setup_bytes)
                message(WARNING "Coverage: unexpected OpenCppCoverage installer size ${_opencppcoverage_size}")
                continue()
            endif()

            message(STATUS "Coverage: installing OpenCppCoverage")
            execute_process(
                COMMAND "${_opencppcoverage_setup}" /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP- /CURRENTUSER "/DIR=${_opencppcoverage_dir}"
                RESULT_VARIABLE _opencppcoverage_result
                OUTPUT_VARIABLE _opencppcoverage_out
                ERROR_VARIABLE _opencppcoverage_err
                TIMEOUT 180
            )
            if(NOT _opencppcoverage_result EQUAL 0)
                message(WARNING "Coverage: silent install exited ${_opencppcoverage_result}: ${_opencppcoverage_out} ${_opencppcoverage_err}")
                if(_opencppcoverage_7z)
                    message(STATUS "Coverage: extracting OpenCppCoverage with 7-Zip")
                    execute_process(
                        COMMAND "${_opencppcoverage_7z}" x -y "-o${PROFILER_OPENCPPCOVERAGE_DIR}" "${_opencppcoverage_setup}"
                        RESULT_VARIABLE _opencppcoverage_extract
                        OUTPUT_VARIABLE _opencppcoverage_out
                        ERROR_VARIABLE _opencppcoverage_err
                    )
                    if(NOT _opencppcoverage_extract EQUAL 0)
                        message(WARNING "Coverage: 7-Zip extract failed: ${_opencppcoverage_out} ${_opencppcoverage_err}")
                    endif()
                endif()
            endif()

            unset(PROFILER_OPENCPPCOVERAGE_EXE CACHE)
            file(GLOB_RECURSE _opencppcoverage_found "${PROFILER_OPENCPPCOVERAGE_DIR}/OpenCppCoverage.exe")
            if(_opencppcoverage_found)
                list(GET _opencppcoverage_found 0 PROFILER_OPENCPPCOVERAGE_EXE)
                set(PROFILER_OPENCPPCOVERAGE_EXE "${PROFILER_OPENCPPCOVERAGE_EXE}" CACHE FILEPATH "OpenCppCoverage executable")
                break()
            endif()
        endforeach()
    endif()

    if(NOT PROFILER_OPENCPPCOVERAGE_EXE)
        message(FATAL_ERROR "OpenCppCoverage was not found")
    endif()

    message(STATUS "Coverage: using OpenCppCoverage at ${PROFILER_OPENCPPCOVERAGE_EXE}")
elseif(PROFILER_ENABLE_COVERAGE)
    find_program(PROFILER_LCOV_EXE NAMES lcov)
    find_program(PROFILER_GENHTML_EXE NAMES genhtml)

    if(NOT PROFILER_LCOV_EXE OR NOT PROFILER_GENHTML_EXE)
        message(STATUS "Coverage: fetching lcov")
        FetchContent_Declare(
            lcov
            GIT_REPOSITORY https://github.com/linux-test-project/lcov.git
            GIT_TAG v2.5
            GIT_SHALLOW TRUE
            GIT_PROGRESS TRUE
        )
        FetchContent_Populate(lcov)

        find_program(PROFILER_LCOV_EXE NAMES lcov PATHS "${lcov_SOURCE_DIR}/bin" NO_DEFAULT_PATH)
        find_program(PROFILER_GENHTML_EXE NAMES genhtml PATHS "${lcov_SOURCE_DIR}/bin" NO_DEFAULT_PATH)
    endif()

    if(NOT PROFILER_LCOV_EXE OR NOT PROFILER_GENHTML_EXE)
        message(FATAL_ERROR "lcov/genhtml was not found")
    endif()

    message(STATUS "Coverage: using lcov at ${PROFILER_LCOV_EXE}")
    message(STATUS "Coverage: using genhtml at ${PROFILER_GENHTML_EXE}")
endif()



# JUCE ----------------------

# no option for use of local JUCE (to many breaking changes)
if(NOT TARGET juce::juce_core)
    message(STATUS "Fetching JUCE from repository")
    FetchContent_Declare(
        juce
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.12
        GIT_SHALLOW TRUE
        GIT_PROGRESS TRUE
    )
    FetchContent_MakeAvailable(juce)
endif()


# spdlog --------------------

option(USE_SYSTEM_SPDLOG "Use system-installed spdlog via find_package" OFF) # only for local builds
if (TARGET spdlog::spdlog)
    message(STATUS "spdlog: using existing target")
elseif (PROFILER_USE_SYSTEM_SPDLOG)
    message(STATUS "spdlog: using system package")
    find_package(spdlog CONFIG REQUIRED)
else()
    FetchContent_Declare(
    spdlog
    GIT_REPOSITORY https://github.com/gabime/spdlog.git
    GIT_TAG v1.16.0
    )

    set(SPDLOG_FMT_EXTERNAL OFF CACHE BOOL "" FORCE)
    set(SPDLOG_BUILD_SHARED OFF CACHE BOOL "" FORCE)

    FetchContent_MakeAvailable(spdlog)
endif()


# simdjson ------------------

option(USE_SYSTEM_SIMDJSON "Use system-installed simdjson via find_package" OFF) # local builds only
if (TARGET simdjson::simdjson)
    message(STATUS "simdjson: using existing target")
elseif (USE_SYSTEM_SIMDJSON)
    message(STATUS "simdjson: using system package")
    find_package(simdjson CONFIG REQUIRED)
else()
    FetchContent_Declare(
        simdjson
        GIT_REPOSITORY https://github.com/simdjson/simdjson.git
        GIT_TAG v4.2.4
    )

    set(SIMDJSON_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(SIMDJSON_BUILD_BENCHMARKS OFF CACHE BOOL "" FORCE)
    set(SIMDJSON_BUILD_STATIC ON CACHE BOOL "" FORCE)
    set(SIMDJSON_ENABLE_THREADS ON CACHE BOOL "" FORCE)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)

    FetchContent_MakeAvailable(simdjson)
endif()


# RTNeural ------------------

if(NOT TARGET RTNeural)
    message(STATUS "Fetching RTNeural")
    FetchContent_Declare(
        rtneural
        GIT_REPOSITORY https://github.com/jatinchowdhury18/RTNeural.git
        GIT_TAG main
    )

    set(RTNEURAL_BACKEND "STL" CACHE STRING "" FORCE)
    set(RTNEURAL_XSIMD OFF CACHE BOOL "" FORCE)
    set(RTNEURAL_USE_JSON ON CACHE BOOL "" FORCE)

    FetchContent_MakeAvailable(rtneural)
endif()


# tracy ---------------------

option(USE_SYSTEM_TRACY "Use system-installed Tracy via find_package" OFF) # local builds only
if (TARGET Tracy::TracyClient)
    message(STATUS "Tracy: using existing target")
elseif (USE_SYSTEM_TRACY)
    message(STATUS "Tracy: using system package")
    find_package(Tracy CONFIG REQUIRED)
else()
    include(FetchContent)
    FetchContent_Declare(
        tracy
        GIT_REPOSITORY https://github.com/wolfpld/tracy.git
        GIT_TAG 460c346d4ffae20469ce628e102ba13aace947e7 # v0.15.1. Pin a release only: the profiler must speak the same protocol
    )

    # Written both ways: the cache would otherwise keep profiling on after leaving the debug preset.
    if(ENABLE_TRACY_CLIENT)
        set(TRACY_ENABLE ON CACHE BOOL "" FORCE)
    else()
        set(TRACY_ENABLE OFF CACHE BOOL "" FORCE)
    endif()
    # CrashReporter handles crashes.
    set(TRACY_NO_CRASH_HANDLER ON CACHE BOOL "" FORCE)
    set(TRACY_ON_DEMAND ON CACHE BOOL "" FORCE)
    set(TRACY_ONLY_LOCALHOST OFF CACHE BOOL "" FORCE)
    set(TRACY_NO_EXIT OFF CACHE BOOL "" FORCE)
    set(TRACY_NO_CONTEXT_SWITCH OFF CACHE BOOL "" FORCE)
    set(TRACY_NO_SAMPLING OFF CACHE BOOL "" FORCE)
    set(TRACY_NO_SYSTEM_TRACING OFF CACHE BOOL "" FORCE)

    # Build folders and CI caches made before a pin change do not hold the new commit.
    # The commit is a full hash, so nothing is fetched once it is there.
    set(FETCHCONTENT_UPDATES_DISCONNECTED OFF)
    FetchContent_MakeAvailable(tracy)
    unset(FETCHCONTENT_UPDATES_DISCONNECTED)
endif()


# JUCE on Linux needs GTK, WebKitGTK, and libcurl. macOS uses system frameworks.

if(UNIX AND NOT APPLE)
    find_package(CURL REQUIRED)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GTK3 REQUIRED gtk+-3.0>=3.0)
    pkg_check_modules(WEBKIT2GTK REQUIRED webkit2gtk-4.1)
    include_directories(${GTK3_INCLUDE_DIRS} ${WEBKIT2GTK_INCLUDE_DIRS})
endif()

# Clear-model amp engine. Neural Amp Modeler Core v0.6.0 (MIT) is fetched as source
# and compiled into spectra_nam. Eigen is the commit pinned by that tag's submodule.
# The archive does not vendor submodules, so Eigen is fetched beside it.
if(POLICY CMP0169)
    cmake_policy(SET CMP0169 OLD)
endif()

set(SPECTRA_NAM_VERSION "0.6.0")
set(SPECTRA_NAM_EIGEN_COMMIT "bc3b39870ecb690a623a3f49149a358b95c5781d")

FetchContent_Declare(
    spectra_nam_src
    URL https://github.com/sdatkinson/NeuralAmpModelerCore/archive/refs/tags/v${SPECTRA_NAM_VERSION}.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_Declare(
    spectra_nam_eigen
    URL https://gitlab.com/libeigen/eigen/-/archive/${SPECTRA_NAM_EIGEN_COMMIT}/eigen-${SPECTRA_NAM_EIGEN_COMMIT}.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)

FetchContent_GetProperties(spectra_nam_src)
if(NOT spectra_nam_src_POPULATED)
    FetchContent_Populate(spectra_nam_src)
endif()
FetchContent_GetProperties(spectra_nam_eigen)
if(NOT spectra_nam_eigen_POPULATED)
    FetchContent_Populate(spectra_nam_eigen)
endif()

file(GLOB SPECTRA_NAM_SOURCES CONFIGURE_DEPENDS
    "${spectra_nam_src_SOURCE_DIR}/NAM/*.cpp"
    "${spectra_nam_src_SOURCE_DIR}/NAM/*/*.cpp"
)

add_library(spectra_nam STATIC ${SPECTRA_NAM_SOURCES}
    "${CMAKE_CURRENT_SOURCE_DIR}/Source/Src/SpectraNeuralModel.cpp"
)
target_compile_features(spectra_nam PUBLIC cxx_std_20)
set_target_properties(spectra_nam PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(spectra_nam PUBLIC
    "${spectra_nam_src_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/Source/Include"
)
target_include_directories(spectra_nam SYSTEM PUBLIC
    "${spectra_nam_eigen_SOURCE_DIR}"
    "${spectra_nam_src_SOURCE_DIR}/Dependencies/nlohmann"
)
target_compile_definitions(spectra_nam PUBLIC NAM_SAMPLE_FLOAT=1 NAM_ENABLE_A2_FAST=1)
if(WIN32)
    target_compile_definitions(spectra_nam PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
# juce_disable_default_flags() empties CMAKE_<LANG>_FLAGS_<CONFIG>, and this
# library does not go through apply_compiler_options(). It has to ask for its
# own optimisation. Without it the 8-channel network runs slower than real time.
# No fast-math: the output must stay bit-identical to the reference trainer.
if(MSVC)
    target_compile_options(spectra_nam PRIVATE /W1 /bigobj $<$<NOT:$<CONFIG:Debug>>:/O2>)
else()
    target_compile_options(spectra_nam PRIVATE -w $<$<NOT:$<CONFIG:Debug>>:-O3>)
endif()
target_compile_definitions(spectra_nam PRIVATE $<$<NOT:$<CONFIG:Debug>>:NDEBUG>)

# Static registration of model architectures lives in this library. Without a
# whole-archive link, the executable drops those objects and every model fails to load.
function(profiler_link_nam_engine target)
    if(MSVC)
        target_link_libraries(${target} PRIVATE spectra_nam)
        target_link_options(${target} PRIVATE "/WHOLEARCHIVE:$<TARGET_FILE:spectra_nam>")
    elseif(APPLE)
        # A comma inside one link item is parsed as $<LINK_ONLY>, so the flag and
        # the library path are two linker arguments.
        target_link_libraries(${target} PRIVATE spectra_nam)
        target_link_options(${target} PRIVATE
            "LINKER:-force_load"
            "LINKER:$<TARGET_FILE:spectra_nam>")
    else()
        target_link_libraries(${target} PRIVATE "-Wl,--whole-archive" spectra_nam "-Wl,--no-whole-archive")
    endif()
endfunction()


