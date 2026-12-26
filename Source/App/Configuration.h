#pragma once

#include "Core/Array.h"
#include "Core/Json.h"
#include "Core/PortOwner.h"
#include "Core/String.h"

namespace HarmonyMcp {

// Source of outside information, replaced by a fake in tests.
class ConfigurationEnvironment {
public:
    virtual ~ConfigurationEnvironment() = default;
    virtual String Variable(const String& name) const = 0;      // empty when missing
    virtual String RegisteredDevecoHome() const = 0;            // install location from the registry, empty when missing
    virtual String CurrentDirectory() const = 0;
};

class SystemEnvironment : public ConfigurationEnvironment {
public:
    String Variable(const String& name) const override;
    String RegisteredDevecoHome() const override;
    String CurrentDirectory() const override;
};

struct Configuration {
    String devecoHome;                  // empty when DevEco Studio was not found
    String devecoHomeSource;            // "config", "environment", "registry" or empty
    Array<String> projectRoots;
    String emulatorImageRoot;           // empty: default of the emulator
    String emulatorInstancePath;        // empty: default of the emulator
    String cacheRoot;                   // empty: not set
    bool allowSystemDrive = false;
    bool allowDeviceShell = false;
    PortOwnerFunction deviceOwner = FindPortOwner; // Runtime dependency, never read from configuration files.

    String SdkPath() const;             // <devecoHome>\sdk
    JsonValue ReadSdkMetadata() const;  // data from default/sdk-pkg.json, null if unavailable
    String HdcPath() const;             // <devecoHome>\sdk\default\openharmony\toolchains\hdc.exe
    String EmulatorPath() const;        // <devecoHome>\tools\emulator\Emulator.exe
    String NodePath() const;            // <devecoHome>\tools\node\node.exe
    String HvigorScriptPath() const;    // <devecoHome>\tools\hvigor\bin\hvigorw.js
    String OhpmScriptPath() const;      // <devecoHome>\tools\ohpm\bin\pm-cli.js
    String CodeLinterScriptPath() const; // <devecoHome>\plugins\codelinter\run\index.js
    String JavaHomePath() const;        // <devecoHome>\jbr

    // Both return the real path in resolvedPath, or false and a message for the user in problem.
    bool CheckReadPath(const String& path, String& resolvedPath, String& problem) const;
    bool CheckWritePath(const String& path, String& resolvedPath, String& problem) const;
    bool PrepareCacheDirectory(const String& name, String& directory, String& problem) const;

    // Load-time destinations. Re-resolving a changed junction must not grant a new root.
    Array<String> boundProjectRoots;
    String boundCacheRoot;
};

// Keep each directory on the resolved path open without delete sharing until
// the last write. Pass the destination returned by the initial CheckWritePath.
class ProtectedOutputDirectory {
public:
    ProtectedOutputDirectory() = default;
    ProtectedOutputDirectory(const ProtectedOutputDirectory&) = delete;
    ProtectedOutputDirectory& operator=(const ProtectedOutputDirectory&) = delete;
    ~ProtectedOutputDirectory();
    bool Open(const Configuration& configuration, const String& directory, String& problem, bool newTree = false);
    bool Write(const String& file, const String& content, bool overwrite, String& problem);
    // In newTree mode, only newly created children may be used. Until Commit
    // their original handles allow a rollback without deleting a replacement.
    void Commit() noexcept;
    void Rollback(String& problem);
private:
    struct Entry {
        String path;
        void* handle = nullptr;
        bool created = false;
    };
    bool Pin(const String& directory, bool requireNew, String& problem);
    void Close(bool rollback, String* problem);
    const Configuration* settings = nullptr;
    String base;
    Array<Entry> entries;
    bool creating = false;
};

// configurationFile may be empty. False only for an unreadable or invalid file or value; problem explains it.
bool LoadConfiguration(const String& configurationFile, const ConfigurationEnvironment& environment, Configuration& configuration, String& problem);

}  // namespace HarmonyMcp
