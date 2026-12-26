#include "Adapters/PerformanceReport.h"

namespace HarmonyMcp {

namespace {

void AssignIntegerValue(const String& valueText, int64_t& value) {
    int64_t parsed = 0;
    if (valueText.ParseInteger(parsed)) {
        value = parsed;
    }
}

double RoundToHundredths(double value) {
    return static_cast<double>(static_cast<int64_t>(value * 100.0 + 0.5)) / 100.0;
}

bool HasMeasurement(const PerformanceSample& sample) {
    return sample.cpuPercent >= 0.0 || sample.framesPerSecond >= 0 || sample.memoryKilobytes >= 0;
}

void ApplyMember(const String& name, const String& valueText, PerformanceSample& sample) {
    if (name == String("ProcCpuUsage")) {
        double parsed = 0.0;
        if (ParseDecimal(valueText, parsed)) {
            sample.cpuPercent = parsed;
        }
        return;
    }
    if (name == String("fps")) {
        AssignIntegerValue(valueText, sample.framesPerSecond);
        return;
    }
    if (name == String("refreshrate")) {
        AssignIntegerValue(valueText, sample.refreshRate);
        return;
    }
    if (name == String("ProcId")) {
        // Reserve -1 for a missing PID. A present but invalid or conflicting PID is not trustworthy.
        int64_t pid = 0;
        if (!valueText.ParseInteger(pid) || pid <= 0 || (sample.processId != -1 && sample.processId != pid)) {
            sample.processId = 0;
        } else {
            sample.processId = pid;
        }
        return;
    }
    if (name == String("pss")) {
        AssignIntegerValue(valueText, sample.memoryKilobytes);
        return;
    }
    if (name == String("arktsHeapPss")) {
        AssignIntegerValue(valueText, sample.arktsHeapKilobytes);
        return;
    }
    if (name == String("nativeHeapPss")) {
        AssignIntegerValue(valueText, sample.nativeHeapKilobytes);
        return;
    }
    if (name == String("so")) {
        AssignIntegerValue(valueText, sample.codeKilobytes);
        return;
    }
    if (name == String("graphicPss") || name == String("gpuPss")) {
        int64_t parsed = 0;
        if (valueText.ParseInteger(parsed)) {
            sample.graphicKilobytes = (sample.graphicKilobytes < 0 ? 0 : sample.graphicKilobytes) + parsed;
        }
        return;
    }
    if (name == String("memTotal")) {
        AssignIntegerValue(valueText, sample.deviceTotalKilobytes);
        return;
    }
    if (name == String("memAvailable")) {
        AssignIntegerValue(valueText, sample.deviceAvailableKilobytes);
    }
}

}  // namespace

bool ParseDecimal(const String& text, double& value) noexcept {
    const size_t length = text.Length();
    if (length == 0) {
        return false;
    }
    size_t index = 0;
    bool negative = false;
    if (text[0] == '-') {
        negative = true;
        index = 1;
    }
    size_t digitCount = 0;
    double whole = 0.0;
    while (index < length && text[index] >= '0' && text[index] <= '9') {
        whole = whole * 10.0 + static_cast<double>(text[index] - '0');
        ++digitCount;
        ++index;
    }
    double fraction = 0.0;
    if (index < length && text[index] == '.') {
        ++index;
        double place = 1.0;
        while (index < length && text[index] >= '0' && text[index] <= '9') {
            place *= 10.0;
            fraction = fraction * 10.0 + static_cast<double>(text[index] - '0');
            ++digitCount;
            ++index;
        }
        fraction /= place;
    }
    if (digitCount == 0 || index != length) {
        return false;
    }
    double result = whole + fraction;
    if (negative) {
        result = -result;
    }
    value = result;
    return true;
}

Array<PerformanceSample> ParsePerformanceOutput(const String& output) {
    Array<PerformanceSample> samples;
    PerformanceSample current;
    bool hasSample = false;
    const String prefix("order:");
    const Array<String> lines = output.SplitLines();
    for (size_t i = 0; i < lines.Count(); ++i) {
        const String line = lines[i].Trim();
        if (!line.StartsWith(prefix)) {
            continue;
        }
        const size_t spaceIndex = line.IndexOf(String(" "));
        if (spaceIndex == String::notFound || spaceIndex < prefix.Length()) {
            continue;
        }
        int64_t order = 0;
        if (!line.Substring(prefix.Length(), spaceIndex - prefix.Length()).ParseInteger(order)) {
            continue;
        }
        if (order == 0 || !hasSample) {
            if (hasSample && HasMeasurement(current)) {
                samples.Push(current);
            }
            current = PerformanceSample();
            hasSample = true;
        }
        const String remainder = line.Substring(spaceIndex + 1);
        const size_t equalsIndex = remainder.IndexOf(String("="));
        if (equalsIndex == String::notFound) {
            continue;
        }
        ApplyMember(remainder.Substring(0, equalsIndex), remainder.Substring(equalsIndex + 1), current);
    }
    if (hasSample && HasMeasurement(current)) {
        samples.Push(current);
    }
    return samples;
}

JsonValue PerformanceToJson(const Array<PerformanceSample>& samples) {
    JsonValue report = JsonValue::NewObject();
    const size_t sampleCount = samples.Count();
    report.SetInteger(String("sampleCount"), static_cast<int64_t>(sampleCount));

    // The first sample has no measuring time before it when other samples exist.
    const size_t firstIndex = sampleCount >= 2 ? 1 : 0;

    double cpuTotal = 0.0;
    double cpuMaximum = -1.0;
    int64_t cpuCount = 0;
    double frameTotal = 0.0;
    int64_t frameMinimum = -1;
    int64_t frameMaximum = -1;
    int64_t frameCount = 0;
    int64_t knownTotalCount = 0;
    int64_t firstKnownTotal = -1;
    int64_t lastMemory = -1;
    size_t lastMemoryIndex = 0;
    int64_t lastRefreshRate = -1;
    bool singleProcess = sampleCount > 0 && samples[0].processId > 0;
    for (size_t i = firstIndex; i < sampleCount; ++i) {
        const PerformanceSample& sample = samples[i];
        if (sample.cpuPercent >= 0.0) {
            cpuTotal += sample.cpuPercent;
            if (cpuMaximum < 0.0 || sample.cpuPercent > cpuMaximum) {
                cpuMaximum = sample.cpuPercent;
            }
            ++cpuCount;
        }
        if (sample.framesPerSecond >= 0) {
            frameTotal += static_cast<double>(sample.framesPerSecond);
            if (frameMinimum < 0 || sample.framesPerSecond < frameMinimum) {
                frameMinimum = sample.framesPerSecond;
            }
            if (frameMaximum < 0 || sample.framesPerSecond > frameMaximum) {
                frameMaximum = sample.framesPerSecond;
            }
            ++frameCount;
        }
    }
    for (size_t i = 0; i < sampleCount; ++i) {
        const PerformanceSample& sample = samples[i];
        singleProcess = singleProcess && sample.processId == samples[0].processId;
        if (sample.memoryKilobytes >= 0) {
            if (knownTotalCount == 0) {
                firstKnownTotal = sample.memoryKilobytes;
            }
            ++knownTotalCount;
            lastMemory = sample.memoryKilobytes;
            lastMemoryIndex = i;
        }
    }
    for (size_t i = sampleCount; i > 0; --i) {
        if (samples[i - 1].refreshRate >= 0) {
            lastRefreshRate = samples[i - 1].refreshRate;
            break;
        }
    }
    if (cpuCount > 0) {
        JsonValue cpu = JsonValue::NewObject();
        cpu.Set(String("average"), JsonValue::FromDouble(RoundToHundredths(cpuTotal / static_cast<double>(cpuCount))));
        cpu.Set(String("maximum"), JsonValue::FromDouble(RoundToHundredths(cpuMaximum)));
        report.Set(String("cpuPercent"), Move(cpu));
    }
    if (frameCount > 0) {
        JsonValue frames = JsonValue::NewObject();
        frames.SetInteger(String("average"), static_cast<int64_t>(frameTotal / static_cast<double>(frameCount) + 0.5));
        frames.SetInteger(String("minimum"), frameMinimum);
        frames.SetInteger(String("maximum"), frameMaximum);
        report.Set(String("framesPerSecond"), Move(frames));
    }
    if (lastRefreshRate >= 0) {
        report.SetInteger(String("refreshRate"), lastRefreshRate);
    }
    if (lastMemory >= 0) {
        JsonValue memory = JsonValue::NewObject();
        memory.SetInteger(String("totalKilobytes"), lastMemory);
        const PerformanceSample& lastKnown = samples[lastMemoryIndex];
        if (lastKnown.arktsHeapKilobytes >= 0) {
            memory.SetInteger(String("arktsHeapKilobytes"), lastKnown.arktsHeapKilobytes);
        }
        if (lastKnown.nativeHeapKilobytes >= 0) {
            memory.SetInteger(String("nativeHeapKilobytes"), lastKnown.nativeHeapKilobytes);
        }
        if (lastKnown.graphicKilobytes >= 0) {
            memory.SetInteger(String("graphicKilobytes"), lastKnown.graphicKilobytes);
        }
        if (lastKnown.codeKilobytes >= 0) {
            memory.SetInteger(String("codeKilobytes"), lastKnown.codeKilobytes);
        }
        if (knownTotalCount >= 2 && singleProcess) {
            memory.SetInteger(String("growthKilobytes"), lastMemory - firstKnownTotal);
        }
        report.Set(String("memory"), Move(memory));
    }
    for (size_t i = sampleCount; i > 0; --i) {
        const PerformanceSample& sample = samples[i - 1];
        if (sample.deviceTotalKilobytes >= 0 || sample.deviceAvailableKilobytes >= 0) {
            JsonValue device = JsonValue::NewObject();
            if (sample.deviceTotalKilobytes >= 0) {
                device.SetInteger(String("totalKilobytes"), sample.deviceTotalKilobytes);
            }
            if (sample.deviceAvailableKilobytes >= 0) {
                device.SetInteger(String("availableKilobytes"), sample.deviceAvailableKilobytes);
            }
            report.Set(String("device"), Move(device));
            break;
        }
    }
    return report;
}

}  // namespace HarmonyMcp
