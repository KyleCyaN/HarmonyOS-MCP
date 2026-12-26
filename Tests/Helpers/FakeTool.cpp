// Stand-in for hdc, Emulator and node: answers from rules and records every call.

#include "Core/FileSystem.h"
#include "Core/Json.h"
#include "Core/Path.h"
#include "Core/String.h"
#include "Core/WideString.h"

#include <wchar.h>
#include <windows.h>

namespace HarmonyMcp {

namespace {

constexpr size_t rulesLimit = 4 * 1024 * 1024;
constexpr size_t callsLimit = 16 * 1024 * 1024;
constexpr DWORD directoryBufferSize = 2048;

void WriteStream(DWORD streamIdentifier, const String& text) {
    HANDLE stream = GetStdHandle(streamIdentifier);
    const char* bytes = text.Data();
    size_t remaining = text.Length();
    while (remaining > 0) {
        const DWORD chunk = remaining > static_cast<size_t>(0x7FFFFFFF) ? static_cast<DWORD>(0x7FFFFFFF) : static_cast<DWORD>(remaining);
        DWORD written = 0;
        if (!WriteFile(stream, bytes, chunk, &written, nullptr) || written == 0) {
            return;
        }
        bytes += written;
        remaining -= static_cast<size_t>(written);
    }
}

String OwnPath() {
    wchar_t buffer[1024];
    const DWORD length = GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(sizeof(buffer) / sizeof(buffer[0])));
    if (length == 0 || length >= static_cast<DWORD>(sizeof(buffer) / sizeof(buffer[0]))) {
        return String();
    }
    return WideToUtf8(buffer, static_cast<size_t>(length));
}

String EnvironmentText(const wchar_t* name) {
    wchar_t buffer[2048];
    const DWORD length = GetEnvironmentVariableW(name, buffer, static_cast<DWORD>(sizeof(buffer) / sizeof(buffer[0])));
    if (length == 0 || length >= static_cast<DWORD>(sizeof(buffer) / sizeof(buffer[0]))) {
        return String();
    }
    return WideToUtf8(buffer, static_cast<size_t>(length));
}

size_t CountUses(const String& calls, int64_t ruleIndex) {
    size_t uses = 0;
    const Array<String> lines = calls.SplitLines();
    for (const String& lineText : lines) {
        if (lineText.IsEmpty()) {
            continue;
        }
        JsonValue call;
        JsonParseError error;
        if (!ParseJson(lineText, call, error)) {
            continue;
        }
        if (call.GetInteger("rule", -1) == ruleIndex) {
            ++uses;
        }
    }
    return uses;
}

void AppendCall(const String& path, const String& line) {
    HANDLE callsFile = CreateFileW(
        WideString(path).Data(),
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (callsFile == INVALID_HANDLE_VALUE) {
        return;
    }
    String record = line;
    record.AppendCharacter('\n');
    DWORD written = 0;
    WriteFile(callsFile, record.Data(), static_cast<DWORD>(record.Length()), &written, nullptr);
    CloseHandle(callsFile);
}

String CurrentDirectoryText() {
    wchar_t buffer[directoryBufferSize];
    const DWORD length = GetCurrentDirectoryW(directoryBufferSize, buffer);
    if (length == 0 || length >= directoryBufferSize) {
        return String();
    }
    return WideToUtf8(buffer, static_cast<size_t>(length));
}

JsonValue ReadJsonArray(const String& path, size_t maximumBytes) {
    String text;
    uint32_t systemError = 0;
    if (!ReadWholeFile(path, maximumBytes, text, systemError)) {
        return JsonValue::NewArray();
    }
    JsonValue parsed;
    JsonParseError error;
    if (!ParseJson(text, parsed, error) || !parsed.IsArray()) {
        return JsonValue::NewArray();
    }
    return parsed;
}

}  // namespace

static int RunFakeTool(int argumentCount, wchar_t** arguments) {
    const String ownPath = OwnPath();
    const String rulesPath = ownPath + String(".rules.json");
    const String callsPath = ownPath + String(".calls");

    JsonValue argumentsArray = JsonValue::NewArray();
    String joined;
    for (int i = 1; i < argumentCount; ++i) {
        const String text = WideToUtf8(arguments[i], wcslen(arguments[i]));
        if (i > 1) {
            joined.AppendCharacter(' ');
        }
        joined.Append(text);
        argumentsArray.Push(JsonValue::FromText(text));
    }

    const JsonValue rules = ReadJsonArray(rulesPath, rulesLimit);
    String calls;
    uint32_t systemError = 0;
    if (!ReadWholeFile(callsPath, callsLimit, calls, systemError)) {
        calls.Clear();
    }

    int64_t selected = -1;
    for (size_t i = 0; i < rules.Count(); ++i) {
        const JsonValue& rule = rules.ItemAt(i);
        if (!joined.Contains(rule.GetText("match"))) {
            continue;
        }
        const JsonValue* uses = rule.Find(String("uses"));
        if (uses != nullptr && static_cast<int64_t>(CountUses(calls, static_cast<int64_t>(i))) >= uses->AsInteger(0)) {
            continue;
        }
        selected = static_cast<int64_t>(i);
        break;
    }

    JsonValue call = JsonValue::NewObject();
    call.Set("arguments", argumentsArray);
    call.SetText("line", joined);
    call.SetText("directory", CurrentDirectoryText());
    JsonValue environment = JsonValue::NewObject();
    environment.SetText("USERPROFILE", EnvironmentText(L"USERPROFILE"));
    environment.SetText("HVIGOR_USER_HOME", EnvironmentText(L"HVIGOR_USER_HOME"));
    environment.SetText("npm_config_cache", EnvironmentText(L"npm_config_cache"));
    environment.SetText("DEVECO_SDK_HOME", EnvironmentText(L"DEVECO_SDK_HOME"));
    environment.SetText("JAVA_HOME", EnvironmentText(L"JAVA_HOME"));
    environment.SetText("PATH", EnvironmentText(L"PATH"));
    call.Set("environment", environment);
    call.SetInteger("rule", selected);
    AppendCall(callsPath, call.Serialize());

    if (selected < 0) {
        WriteStream(STD_ERROR_HANDLE, String("no rule"));
        return 97;
    }

    const JsonValue& rule = rules.ItemAt(static_cast<size_t>(selected));
    // Rules with the same text in "alone" fail when they overlap. Windows frees the name when this process ends.
    const String aloneName = rule.GetText("alone");
    if (!aloneName.IsEmpty()) {
        const WideString wideAloneName(aloneName);
        const HANDLE aloneHandle = CreateMutexW(nullptr, FALSE, wideAloneName.Data());
        if (aloneHandle == nullptr || GetLastError() == ERROR_ALREADY_EXISTS) {
            WriteStream(STD_OUTPUT_HANDLE, rule.GetText("busyOutput"));
            return 0;
        }
    }
    if (rule.Find("receiveContent") != nullptr && argumentCount >= 4 && joined.Contains("file recv ")) {
        const String target = WideToUtf8(arguments[argumentCount - 1], wcslen(arguments[argumentCount - 1]));
        if (!target.StartsWith("harmonyMcp-") || FileNameOf(target) != target) {
            return 98;
        }
        String path = JoinPath(CurrentDirectoryText(), target);
        if (rule.GetBoolean("receiveDirectory", false)) {
            path = JoinPath(path, "nested\\data.txt");
            if (!CreateDirectories(ParentOf(path), systemError)) {
                return 98;
            }
        }
        if (!WriteWholeFile(path, rule.GetText("receiveContent"), systemError, false)) {
            return 98;
        }
    }
    if (rule.Find("lintReport") != nullptr && argumentCount == 7 && wcscmp(arguments[4], L"-o") == 0) {
        const String report = WideToUtf8(arguments[5], wcslen(arguments[5]));
        if (!WriteWholeFile(report, rule.GetText("lintReport"), systemError, false)) {
            return 98;
        }
        if (rule.GetBoolean("lintFlood", false)) {
            String block;
            block.Reserve(65536);
            for (size_t i = 0; i < 65536; ++i) {
                block.AppendCharacter('x');
            }
            for (int i = 0; i < 257; ++i) {
                WriteStream(STD_OUTPUT_HANDLE, block);
            }
        }
    }
    const JsonValue* writtenFile = rule.Find(String("writeFile"));
    if (writtenFile != nullptr && writtenFile->IsObject()) {
        uint32_t directoryError = 0;
        CreateDirectories(ParentOf(writtenFile->GetText("path")), directoryError);
        uint32_t fileError = 0;
        WriteWholeFile(writtenFile->GetText("path"), writtenFile->GetText("content"), fileError);
    }

    const int64_t delayMilliseconds = rule.GetInteger("delayMilliseconds", 0);
    if (delayMilliseconds > 0) {
        Sleep(static_cast<DWORD>(delayMilliseconds));
    }

    WriteStream(STD_OUTPUT_HANDLE, rule.GetText("output"));
    if (rule.Find("shellExitCode") != nullptr || ((joined.Contains(" shell head -c ") || joined.Contains("hilog -x -v year") ||
        joined.Contains(" shell ls -t ") || joined.Contains(" pidof ") || joined.Contains("bm install ") ||
        joined.Contains("bm uninstall ") || joined.Contains("aa force-stop ") || joined.Contains("aa start ")) && joined.Contains("harmonyMcpExit-")
        && !rule.GetBoolean("rawCrashOutput", false) && !rule.GetText("output").StartsWith("[Fail]"))) {
        const size_t marker = joined.IndexOf("harmonyMcpExit-");
        const size_t suffix = joined.IndexOf("=$?", marker);
        if (marker == String::notFound || suffix == String::notFound) {
            return 98;
        }
        WriteStream(STD_OUTPUT_HANDLE, joined.Substring(marker, suffix - marker + 1) +
                    String::FromInteger(rule.GetInteger("shellExitCode", 0)) + "\r\n");
    }
    // Existing window fixtures provide the two tables. Raw fixtures exercise missing or invalid markers.
    if (joined.Contains("hidumper -s WindowManagerService") && joined.Contains("&& echo harmonyMcpWindowsDone") &&
        !rule.GetBoolean("rawWindowOutput", false) && rule.GetInteger("exitCode", 0) == 0) {
        WriteStream(STD_OUTPUT_HANDLE, "\nharmonyMcpWindowsDone\n");
    }
    WriteStream(STD_ERROR_HANDLE, rule.GetText("errorOutput"));
    return static_cast<int>(rule.GetInteger("exitCode", 0));
}

}  // namespace HarmonyMcp

int wmain(int argumentCount, wchar_t** arguments) {
    return HarmonyMcp::RunFakeTool(argumentCount, arguments);
}
