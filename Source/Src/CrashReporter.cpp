#include "CrashReporter.h"

#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "AppUpdate.h"
#include "Diagnostics.h"

#if JUCE_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#include <execinfo.h>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace CrashReporter {
namespace {
constexpr const char* kArgument = "--crash-report=";
constexpr const char* kNewIssueUrl = "https://github.com/QuentinStoll/SpectraDsp/issues/new";
constexpr int kKeptReports = 10;
constexpr int kMaxFrames = 48;
// Windows cuts longer addresses when it hands them to the browser.
constexpr int kMaxUrlLength = 1900;

// Everything the handler needs is ready before the crash: the heap may be broken by then.
struct Prepared {
    char header[1024] = {};
#if JUCE_WINDOWS
    wchar_t reportPath[1024] = {};
    wchar_t commandLine[2200] = {};
#else
    char reportPath[1024] = {};
    char executable[1024] = {};
    char argument[1100] = {};
#endif
    bool ready = false;
};

Prepared prepared;
std::atomic_flag handling = ATOMIC_FLAG_INIT;

#if JUCE_WINDOWS
void writeText(HANDLE file, const char* text) {
    DWORD written = 0;
    WriteFile(file, text, static_cast<DWORD>(std::strlen(text)), &written, nullptr);
}

// Module name and offset only: a full path would hold the user's name.
void writeAddress(HANDLE file, const void* address) {
    char line[400] = {};
    HMODULE module = nullptr;
    wchar_t path[MAX_PATH] = {};
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           static_cast<LPCWSTR>(address), &module) != 0 &&
        GetModuleFileNameW(module, path, MAX_PATH) > 0) {
        const auto* slash = std::wcsrchr(path, L'\\');
        const auto offset = static_cast<unsigned long long>(static_cast<const char*>(address) - reinterpret_cast<const char*>(module));
        std::snprintf(line, sizeof(line), "%ls+0x%llx\r\n", slash != nullptr ? slash + 1 : path, offset);
    } else {
        std::snprintf(line, sizeof(line), "%p\r\n", address);
    }
    writeText(file, line);
}

void handleCrash(void* platformData) {
    if (!prepared.ready || handling.test_and_set()) {
        return;
    }

    const auto file = CreateFileW(prepared.reportPath, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        writeText(file, prepared.header);
        const auto* pointers = static_cast<EXCEPTION_POINTERS*>(platformData);
        if (pointers != nullptr && pointers->ExceptionRecord != nullptr) {
            char line[64] = {};
            std::snprintf(line, sizeof(line), "Reason: exception 0x%08lx at ", pointers->ExceptionRecord->ExceptionCode);
            writeText(file, line);
            writeAddress(file, pointers->ExceptionRecord->ExceptionAddress);
        } else {
            writeText(file, "Reason: the program was aborted\r\n");
        }
        writeText(file, "Stack:\r\n");
        void* frames[kMaxFrames] = {};
        const auto count = RtlCaptureStackBackTrace(0, kMaxFrames, frames, nullptr);
        for (USHORT index = 0; index < count; ++index) {
            writeAddress(file, frames[index]);
        }
        FlushFileBuffers(file);
        CloseHandle(file);
    }

    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process = {};
    if (CreateProcessW(nullptr, prepared.commandLine, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process) != 0) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
}

void prepare(const juce::File& report, const juce::File& executable) {
    report.getFullPathName().copyToUTF16(prepared.reportPath, sizeof(prepared.reportPath));
    const auto command = "\"" + executable.getFullPathName() + "\" \"" + kArgument + report.getFullPathName() + "\"";
    command.copyToUTF16(prepared.commandLine, sizeof(prepared.commandLine));
}
#else
void writeText(int file, const char* text) {
    const auto ignored = ::write(file, text, std::strlen(text));
    juce::ignoreUnused(ignored);
}

void writeAddress(int file, const void* address) {
    char line[400] = {};
    Dl_info module = {};
    if (dladdr(address, &module) != 0 && module.dli_fname != nullptr) {
        const auto* slash = std::strrchr(module.dli_fname, '/');
        const auto offset = static_cast<unsigned long long>(static_cast<const char*>(address) - static_cast<const char*>(module.dli_fbase));
        std::snprintf(line, sizeof(line), "%s+0x%llx\n", slash != nullptr ? slash + 1 : module.dli_fname, offset);
    } else {
        std::snprintf(line, sizeof(line), "%p\n", address);
    }
    writeText(file, line);
}

void handleCrash(void* platformData) {
    if (!prepared.ready || handling.test_and_set()) {
        return;
    }

    const auto file = ::open(prepared.reportPath, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (file >= 0) {
        writeText(file, prepared.header);
        char line[64] = {};
        std::snprintf(line, sizeof(line), "Reason: signal %d\n", static_cast<int>(reinterpret_cast<std::intptr_t>(platformData)));
        writeText(file, line);
        writeText(file, "Stack:\n");
        void* frames[kMaxFrames] = {};
        const auto count = ::backtrace(frames, kMaxFrames);
        for (int index = 0; index < count; ++index) {
            writeAddress(file, frames[index]);
        }
        ::close(file);
    }

    if (::fork() == 0) {
        // sigemptyset is a macro on macOS, hence no "::". Blocked signals survive exec, so clear them.
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, nullptr);
        ::execl(prepared.executable, prepared.executable, prepared.argument, static_cast<char*>(nullptr));
        ::_exit(1);
    }
}

void prepare(const juce::File& report, const juce::File& executable) {
    report.getFullPathName().copyToUTF8(prepared.reportPath, sizeof(prepared.reportPath));
    executable.getFullPathName().copyToUTF8(prepared.executable, sizeof(prepared.executable));
    (kArgument + report.getFullPathName()).copyToUTF8(prepared.argument, sizeof(prepared.argument));
    // The first call loads a library, which must not happen inside the handler.
    void* frame = nullptr;
    ::backtrace(&frame, 1);
}
#endif
}  // namespace

juce::String reportHeader() {
    juce::String header;
    header << "Spectra crash report" << juce::newLine
           << "Version: " << AppUpdate::currentTag() << juce::newLine
           << "Format: Standalone" << juce::newLine
           << "System: " << juce::SystemStats::getOperatingSystemName() << juce::newLine;
    return header;
}

void install() {
    const auto directory = Diagnostics::logDirectory();
    Diagnostics::pruneFiles(directory, "crash-*.txt", kKeptReports - 1);
    const auto report = directory.getNonexistentChildFile(
        "crash-" + juce::Time::getCurrentTime().formatted("%Y%m%d-%H%M%S"), ".txt", false);

    reportHeader().copyToUTF8(prepared.header, sizeof(prepared.header));
    prepare(report, juce::File::getSpecialLocation(juce::File::currentExecutableFile));
    prepared.ready = true;

    juce::SystemStats::setApplicationCrashHandler(handleCrash);
#if JUCE_WINDOWS
    // std::terminate and abort end the process without an exception the handler above would see.
    std::signal(SIGABRT, [](int) {
        handleCrash(nullptr);
        std::_Exit(3);
    });
#endif
}

juce::File reportFromCommandLine(const juce::String& commandLine) {
    for (const auto& token : juce::StringArray::fromTokens(commandLine, true)) {
        const auto argument = token.unquoted();
        if (!argument.startsWith(kArgument)) {
            continue;
        }
        const auto path = argument.fromFirstOccurrenceOf(kArgument, false, false).unquoted();
        if (!juce::File::isAbsolutePath(path)) {
            return {};
        }
        // Only our own reports: the window shows and links the file.
        const juce::File report(path);
        const auto ours = report.getParentDirectory() == Diagnostics::logDirectory() &&
                          report.getFileName().startsWith("crash-") && report.hasFileExtension(".txt");
        return ours ? report : juce::File();
    }
    return {};
}

juce::URL issueUrl(const juce::String& report) {
    const auto valueOf = [&report](const juce::String& label) {
        for (const auto& line : juce::StringArray::fromLines(report)) {
            if (line.startsWith(label)) {
                return line.fromFirstOccurrenceOf(label, false, false).trim();
            }
        }
        return juce::String();
    };
    const auto environment = valueOf("Version:") + ", " + valueOf("System:") + ", " + valueOf("Format:");
    const auto base = juce::URL(kNewIssueUrl)
                          .withParameter("template", "bug.yml")
                          .withParameter("title", "fix: Spectra closes unexpectedly")
                          .withParameter("environment", environment)
                          .withParameter("actual", "Spectra closed unexpectedly. " + valueOf("Reason:"));

    // Whole lines only, as many as the address can hold.
    juce::String evidence;
    auto best = base;
    for (const auto& line : juce::StringArray::fromLines(report.fromFirstOccurrenceOf("Stack:", false, false).trim())) {
        evidence << line << "\n";
        const auto longer = base.withParameter("evidence", evidence);
        if (longer.toString(true).length() > kMaxUrlLength) {
            break;
        }
        best = longer;
    }
    return best;
}

void crashNow() {
    // Both the Windows handler and JUCE's signal handler handle SIGABRT.
    std::abort();
}

}  // namespace CrashReporter
