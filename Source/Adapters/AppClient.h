#pragma once

#include "Adapters/HdcClient.h"
#include "Core/Array.h"
#include "Core/Json.h"
#include "Core/PortOwner.h"
#include "Core/String.h"

namespace HarmonyMcp {

struct AppAbility {
    String name;
    String module;
    bool visible = false;               // other apps may start it
};

struct AppDetails {
    String bundleName;
    String versionName;
    int64_t versionCode = 0;
    String vendor;
    String entryModule;
    String mainAbility;                 // empty when the app has none
    int64_t compatibleApiVersion = 0;
    int64_t targetApiVersion = 0;
    int64_t installTime = 0;            // milliseconds since 1970
    int64_t updateTime = 0;
    bool isDebug = false;
    bool isSystemApp = false;
    Array<String> permissions;
    Array<String> modules;
    Array<AppAbility> abilities;
};

struct LaunchParameter {
    String name;
    JsonValue value;                    // text, integer or boolean
};

struct LaunchRequest {
    String bundleName;
    String abilityName;                 // empty: the main ability
    String moduleName;                  // empty: not given
    String uri;                         // empty: not given
    Array<LaunchParameter> parameters;
    bool restart = false;
};

struct LaunchReport {
    String abilityName;
    bool wasLocked = false;             // the screen lock had to be opened
    Array<int64_t> processIds;
};

bool IsValidBundleName(const String& name) noexcept;      // letter first, then letters, digits, '_' and '.', 1..128 bytes
bool IsValidComponentName(const String& name) noexcept;   // module, ability, parameter: letter or '_' first, then letters, digits, '_', '.', '-', 1..128 bytes
String DescribeDeviceError(const String& output);         // text of an "error: ..." answer of bm or aa; empty when it is not an error
bool IsScreenLockedError(const String& output);           // aa startup diagnostic, never a test report
bool ParseAppDetails(const String& output, AppDetails& details, String& problem);   // output of "bm dump -n"

// All functions return false and a text for the user on failure.
class AppClient {
public:
    // Both the HDC client and any supplied device identity must outlive this object.
    AppClient(const HdcClient& hdcClient, const String& deviceSerial, const LocalDeviceIdentity* deviceIdentity = nullptr);
    bool ListApps(Array<String>& bundleNames, String& problem) const;
    bool ReadDetails(const String& bundleName, AppDetails& details, String& problem) const;
    bool Install(const Array<String>& packagePaths, String& problem) const;          // .hap and .hsp files of one app; replaces an older version
    bool Uninstall(const String& bundleName, bool keepData, String& problem) const;
    bool Launch(const LaunchRequest& request, LaunchReport& report, String& problem) const;
    bool Stop(const String& bundleName, String& problem, uint32_t timeoutMilliseconds = 20000) const;
    bool FindProcesses(const String& bundleName, Array<int64_t>& processIds, String& problem) const;   // true and no ids: not running
private:
    bool CheckDevice(String& problem) const;
    const HdcClient& client;
    String serial;
    const LocalDeviceIdentity* identity;
};

}  // namespace HarmonyMcp
