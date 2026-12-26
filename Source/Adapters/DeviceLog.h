#pragma once

#include "Adapters/HdcClient.h"
#include "Core/Array.h"
#include "Core/String.h"

namespace HarmonyMcp {

struct LogQuery {
    Array<int64_t> processIds;          // empty: every process
    String minimumLevel = "debug";      // "debug", "info", "warn", "error" or "fatal"
    String tag;                         // empty: every tag
    String containedText;               // empty: every line; ignores ASCII case
    int64_t sinceSeconds = 0;           // 0: no limit
    bool applicationOnly = false;       // only lines written by apps, not by the system
    size_t limit = 200;                 // the newest lines are kept
};

struct LogAnswer {
    Array<String> lines;                // oldest first
    size_t matchCount = 0;              // also counts lines that are not in lines
    bool linesCut = false;              // a matching entry exceeded the per-entry byte limit
};

struct CrashEntry {
    String fileName;
    String kind;                        // "jscrash", "cppcrash", "appfreeze", ...
    String processName;
    String time;                        // "2026-12-25 05:11:33", time of the device
};

struct CrashReport {
    String reason;
    String message;                     // error name and message of a script error
    Array<String> stack;
    String content;                     // start of the file
    bool isCut = false;
};

bool ParseCrashName(const String& fileName, CrashEntry& entry);          // false when it is not the name of a crash file
bool CrashMatchesApp(const CrashEntry& entry, const String& app);       // empty app accepts all processes
CrashReport ParseCrashText(const String& text, size_t maximumBytes);

// The functions return false and a text for the user on failure.
class DeviceLog {
public:
    DeviceLog(const HdcClient& hdcClient, const String& deviceSerial);   // the client must outlive this object
    bool Read(const LogQuery& query, LogAnswer& answer, String& problem) const;
    bool ListCrashes(const String& processName, Array<CrashEntry>& entries, String& problem) const;   // newest first; empty name: all
    bool ReadCrash(const String& fileName, size_t maximumBytes, CrashReport& report, String& problem) const;
private:
    bool ReadBatch(const LogQuery& query, size_t offset, String& startTime, LogAnswer& answer, String& problem) const;
    const HdcClient& client;
    String serial;
};

}  // namespace HarmonyMcp
