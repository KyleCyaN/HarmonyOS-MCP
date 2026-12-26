#pragma once

#include "App/Configuration.h"
#include "Core/Array.h"
#include "Core/Json.h"
#include "Core/Process.h"
#include "Core/String.h"
#include "Core/Thread.h"

namespace HarmonyMcp {

struct BuildProblem {
    String severity;                    // "error", "warning" or "suggestion"
    String code;                        // error code of hvigor or rule of codelinter, may be empty
    String message;
    String file;                        // may be empty
    int64_t line = 0;                   // 0: unknown
    int64_t column = 0;
};

struct BuildReport {
    bool succeeded = false;
    bool explicitFailure = false;       // distinguishes an error from an absent summary
    String duration;                    // "20 s 87 ms", may be empty
    Array<BuildProblem> problems;       // errors first, otherwise in the order of the output
    size_t errorCount = 0;
    size_t warningCount = 0;
};

struct InstalledDependency {
    String name;
    String version;
};

// Fills program, arguments, working directory and environment. scriptPath is one of the script paths of the configuration.
ProcessRequest MakeNodeRequest(const Configuration& configuration, const String& scriptPath, const Array<String>& arguments,
                               const String& workingDirectory, const Event* cancellation, uint32_t timeoutMilliseconds);
ProcessResult RunNode(const Configuration& configuration, const String& scriptPath, const Array<String>& arguments,
                      const String& workingDirectory, const Event* cancellation, uint32_t timeoutMilliseconds, bool writable = true);
String StripTerminalCodes(const String& text);                       // removes ESC [ ... letter
// "F:/a/b.ets:9:47" or "F:\a\b.json" -> parts; line and column stay 0 when missing.
void SplitLocation(const String& text, String& file, int64_t& line, int64_t& column);
BuildReport ParseBuildOutput(const String& output, const String& errorOutput, bool exitedWithZero);
bool ParseLintReport(const String& reportText, Array<BuildProblem>& problems);
Array<InstalledDependency> ParseDependencyList(const String& output); // output of "ohpm list"
String ParseOhpmError(const String& output, const String& errorOutput); // short reason, empty when none was found
JsonValue ProblemsToJson(const Array<BuildProblem>& problems, size_t limit);

}  // namespace HarmonyMcp
