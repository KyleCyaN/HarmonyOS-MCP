#include "FakeDeveco.h"
#include "FakePortOwner.h"

#include "Core/FileSystem.h"
#include "Core/Path.h"
#include "Core/WideString.h"

#include <windows.h>

namespace HarmonyMcp {

namespace {

constexpr size_t callsLimit = 16 * 1024 * 1024;

bool InstallProgram(const String& target) {
    const String source = NormalizePath(String(FAKE_TOOL_PATH));
    uint32_t systemError = 0;
    CreateDirectories(ParentOf(target), systemError);
    RemoveFile(target + String(".rules.json"), systemError);
    RemoveFile(target + String(".calls"), systemError);
    const WideString sourcePath(source);
    const WideString targetPath(target);
    if (CopyFileW(sourcePath.Data(), targetPath.Data(), FALSE) != FALSE) {
        return true;
    }
    // The program of an earlier test may still be running.
    return FileExists(target);
}

bool WriteEmptyFile(const String& path) {
    uint32_t directoryError = 0;
    CreateDirectories(ParentOf(path), directoryError);
    uint32_t fileError = 0;
    return WriteWholeFile(path, String("// fake\n"), fileError);
}

JsonValue ReadCalls(const String& program) {
    JsonValue callList = JsonValue::NewArray();
    String content;
    uint32_t systemError = 0;
    if (!ReadWholeFile(program + String(".calls"), callsLimit, content, systemError)) {
        return callList;
    }
    const Array<String> lines = content.SplitLines();
    for (const String& lineText : lines) {
        if (lineText.IsEmpty()) {
            continue;
        }
        JsonValue call;
        JsonParseError error;
        if (ParseJson(lineText, call, error)) {
            callList.Push(call);
        }
    }
    return callList;
}

void WriteRules(const String& program, const char* rulesJson) {
    uint32_t systemError = 0;
    WriteWholeFile(program + String(".rules.json"), String(rulesJson), systemError);
}

bool MakeDirectory(const String& path) {
    uint32_t systemError = 0;
    return CreateDirectories(path, systemError);
}

// Removes the content of a directory of the fake environment. Links are removed, not followed. Files in use stay.
void RemoveContent(const String& directory) {
    Array<DirectoryEntry> entries;
    uint32_t systemError = 0;
    if (!ListDirectory(directory, entries, systemError)) {
        return;
    }
    for (const DirectoryEntry& entry : entries) {
        const String path = JoinPath(directory, entry.name);
        if (!entry.isDirectory) {
            (void)RemoveFile(path, systemError);
            continue;
        }
        if (!entry.isLink) {
            RemoveContent(path);
        }
        (void)RemoveEmptyDirectory(path, systemError);
    }
}

}  // namespace

FakeDeveco::FakeDeveco(const char* scratchName)
    : scratchDirectory(JoinPath(NormalizePath(String("FakeDevecoScratch")), String(scratchName))), settings(), ready(false) {
    settings.devecoHome = JoinPath(scratchDirectory, String("DevEco"));
    settings.devecoHomeSource = "config";
    settings.emulatorImageRoot = JoinPath(scratchDirectory, String("Images"));
    settings.emulatorInstancePath = JoinPath(scratchDirectory, String("Instances"));
    settings.cacheRoot = JoinPath(scratchDirectory, String("Cache"));
    settings.projectRoots.Push(JoinPath(scratchDirectory, String("Projects")));
    settings.allowSystemDrive = true;
    settings.deviceOwner = FakeLocalPortOwner;

    RemoveContent(settings.projectRoots[0]);
    RemoveContent(settings.emulatorImageRoot);
    RemoveContent(settings.emulatorInstancePath);
    RemoveContent(settings.cacheRoot);
    bool created = MakeDirectory(settings.devecoHome);
    if (created && !MakeDirectory(settings.emulatorImageRoot)) {
        created = false;
    }
    if (created && !MakeDirectory(settings.emulatorInstancePath)) {
        created = false;
    }
    if (created && !MakeDirectory(settings.cacheRoot)) {
        created = false;
    }
    if (created) {
        created = InstallProgram(settings.HdcPath());
    }
    if (created) {
        created = InstallProgram(settings.EmulatorPath());
    }
    if (created) {
        created = InstallProgram(settings.NodePath());
    }
    if (created) {
        created = WriteEmptyFile(settings.HvigorScriptPath());
    }
    if (created) {
        created = WriteEmptyFile(settings.OhpmScriptPath());
    }
    if (created) {
        created = WriteEmptyFile(settings.CodeLinterScriptPath());
    }
    if (created) {
        created = MakeDirectory(settings.JavaHomePath());
    }
    ready = created;
}

bool FakeDeveco::IsReady() const noexcept {
    return ready;
}

Configuration& FakeDeveco::Settings() noexcept {
    return settings;
}

String FakeDeveco::ScratchDirectory() const {
    return scratchDirectory;
}

void FakeDeveco::SetHdcRules(const char* rulesJson) {
    WriteRules(settings.HdcPath(), rulesJson);
}

void FakeDeveco::SetEmulatorRules(const char* rulesJson) {
    WriteRules(settings.EmulatorPath(), rulesJson);
}

void FakeDeveco::SetNodeRules(const char* rulesJson) {
    WriteRules(settings.NodePath(), rulesJson);
}

JsonValue FakeDeveco::HdcCalls() const {
    return ReadCalls(settings.HdcPath());
}

JsonValue FakeDeveco::EmulatorCalls() const {
    return ReadCalls(settings.EmulatorPath());
}

JsonValue FakeDeveco::NodeCalls() const {
    return ReadCalls(settings.NodePath());
}

}  // namespace HarmonyMcp
