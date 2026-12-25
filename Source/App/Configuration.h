#pragma once

#include "Core/Array.h"
#include "Core/Json.h"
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

    String SdkPath() const;             // <devecoHome>\sdk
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
};

// configurationFile may be empty. False only for an unreadable or invalid file or value; problem explains it.
bool LoadConfiguration(const String& configurationFile, const ConfigurationEnvironment& environment, Configuration& configuration, String& problem);

}  // namespace HarmonyMcp
