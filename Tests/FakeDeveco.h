#pragma once

#include "App/Configuration.h"
#include "Core/Json.h"
#include "Core/String.h"

namespace HarmonyMcp {

// A directory that looks like DevEco Studio. Its programs answer from rules and record every call.
class FakeDeveco {
public:
    explicit FakeDeveco(const char* scratchName);   // one directory per name; old rules, calls, projects, images and caches are removed
    FakeDeveco(const FakeDeveco&) = delete;
    FakeDeveco& operator=(const FakeDeveco&) = delete;
    bool IsReady() const noexcept;                  // false when a file could not be created
    Configuration& Settings() noexcept;
    String ScratchDirectory() const;
    void SetHdcRules(const char* rulesJson);        // JSON array, see below
    void SetEmulatorRules(const char* rulesJson);
    void SetNodeRules(const char* rulesJson);
    JsonValue HdcCalls() const;                     // array of {"arguments":[...],"line":"a b c","directory":"...","environment":{...},"rule":0}
    JsonValue EmulatorCalls() const;
    JsonValue NodeCalls() const;
private:
    String scratchDirectory;
    Configuration settings;
    bool ready;
};

}  // namespace HarmonyMcp
