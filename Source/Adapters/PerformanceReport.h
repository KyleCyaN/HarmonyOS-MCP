#pragma once

#include "Core/Array.h"
#include "Core/Json.h"
#include "Core/String.h"

namespace HarmonyMcp {

struct PerformanceSample {
    double cpuPercent = -1.0;           // -1: unknown, also below
    int64_t framesPerSecond = -1;
    int64_t refreshRate = -1;
    int64_t processId = -1;             // -1: absent, 0: invalid or conflicting
    int64_t memoryKilobytes = -1;       // PSS
    int64_t arktsHeapKilobytes = -1;
    int64_t nativeHeapKilobytes = -1;
    int64_t graphicKilobytes = -1;      // graphicPss + gpuPss
    int64_t codeKilobytes = -1;         // so
    int64_t deviceTotalKilobytes = -1;
    int64_t deviceAvailableKilobytes = -1;
};

Array<PerformanceSample> ParsePerformanceOutput(const String& output);
bool ParseDecimal(const String& text, double& value) noexcept;      // digits with an optional '-', '.' and more digits, whole string
JsonValue PerformanceToJson(const Array<PerformanceSample>& samples);

}  // namespace HarmonyMcp
