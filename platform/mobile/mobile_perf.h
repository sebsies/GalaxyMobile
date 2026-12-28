#pragma once

#include <jni.h>

namespace mobile_perf {

struct PerfStats {
    float cpuUsage = -1.0f;         // 0..100, < 0 if unavailable
    bool cpuUsageIsProcess = false; // true if /proc/stat blocked and using /proc/self/stat
    float gpuUsage = -1.0f;         // 0..100, < 0 if unavailable
    float cpuTempC = -1000.0f;      // valid if > -100.0f
    float gpuTempC = -1000.0f;      // valid if > -100.0f
    float batteryTempC = -1000.0f;  // valid if > -100.0f
    int batteryPct = -1;            // 0..100, < 0 if unavailable
    bool batteryCharging = false;
    unsigned int version = 0;       // incremented whenever a sample refreshes
};

void init(JavaVM* vm, jobject activity);
void shutdown();

// Rate-limited to ~1 Hz. Returns true if stats were updated.
bool poll(bool wantCpuUsage, bool wantGpuUsage, bool wantCpuTemp, bool wantGpuTemp, bool wantBattTemp, bool wantBattPct);

PerfStats getStats();

} // namespace mobile_perf
