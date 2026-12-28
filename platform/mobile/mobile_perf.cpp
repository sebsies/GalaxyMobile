#include "mobile_perf.h"

#include <android/log.h>
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

#define PERF_LOG(...) __android_log_print(ANDROID_LOG_INFO, "GalaxyPerf", __VA_ARGS__)

namespace mobile_perf {

namespace {

static JavaVM* sJavaVM = nullptr;
static jobject sActivityGlobalRef = nullptr;
static jclass sAppInstallerClass = nullptr;
static jmethodID sGetBattTempMethod = nullptr;
static jmethodID sGetBattInfoMethod = nullptr;
static jmethodID sGetCpuTempMethod = nullptr;
static bool sInitialized = false;

static std::mutex sMutex;
static PerfStats sStats;
static int64_t sLastPollNs = 0;
static unsigned int sLastMask = 0;

// CPU usage state
static bool sCpuStatBlocked = false;
static uint64_t sPrevTotal = 0;
static uint64_t sPrevIdle = 0;
static uint64_t sPrevProcTicks = 0;
static int64_t sPrevProcTimeNs = 0;
static long sClkTck = 0;
static long sNumCpus = 0;

// GPU usage state (probed once)
enum GpuNodeKind { GPU_NODE_NONE = 0, GPU_NODE_PCT, GPU_NODE_KGSL_PAIR, GPU_NODE_MALI_UTIL };
static bool sGpuProbed = false;
static GpuNodeKind sGpuKind = GPU_NODE_NONE;
static char sGpuPath[128] = {};
static uint64_t sPrevGpuBusy = 0;
static uint64_t sPrevGpuTotal = 0;

// Thermal zones (probed once)
static bool sThermalProbed = false;
static std::vector<std::string> sCpuThermalPaths;
static std::vector<std::string> sGpuThermalPaths;

static int64_t nowNs() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

static JNIEnv* getEnv(bool* outAttached) {
    if (outAttached) *outAttached = false;
    if (!sJavaVM) return nullptr;
    JNIEnv* env = nullptr;
    jint res = sJavaVM->GetEnv((void**)&env, JNI_VERSION_1_6);
    if (res == JNI_EDETACHED) {
        if (sJavaVM->AttachCurrentThread(&env, nullptr) != JNI_OK) {
            return nullptr;
        }
        if (outAttached) *outAttached = true;
    }
    return env;
}

static void toLowerCopy(const char* src, char* dst, size_t dstSz) {
    size_t i = 0;
    for (; src[i] && i + 1 < dstSz; i++) {
        dst[i] = (char)tolower((unsigned char)src[i]);
    }
    dst[i] = '\0';
}

static bool readLineFile(const char* path, char* buf, size_t bufSz) {
    FILE* f = fopen(path, "r");
    if (!f) return false;
    bool ok = (fgets(buf, (int)bufSz, f) != nullptr);
    fclose(f);
    if (!ok) return false;
    size_t n = strlen(buf);
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ' || buf[n - 1] == '\t')) {
        buf[--n] = '\0';
    }
    return n > 0;
}

static float normalizeTempC(long raw) {
    if (raw <= 0) return -1000.0f;
    float c = (float)raw;
    if (c > 200.0f) c *= 0.001f;       // millidegrees C (standard Linux thermal)
    else if (c > 120.0f) c *= 0.1f;    // decidegrees C (common for battery/older SoCs)
    if (c < 5.0f || c > 130.0f) return -1000.0f;
    return c;
}

static bool sampleSystemCpu(float& outPct) {
    if (sCpuStatBlocked) return false;
    FILE* f = fopen("/proc/stat", "r");
    if (!f) {
        sCpuStatBlocked = true;
        return false;
    }
    char line[256];
    bool ok = (fgets(line, sizeof(line), f) != nullptr);
    fclose(f);
    if (!ok) return false;

    unsigned long long user = 0, nice = 0, sys = 0, idle = 0, iowait = 0, irq = 0, softirq = 0, steal = 0;
    int n = sscanf(line, "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
                   &user, &nice, &sys, &idle, &iowait, &irq, &softirq, &steal);
    if (n < 4) return false;

    uint64_t idleAll = (uint64_t)idle + (uint64_t)iowait;
    uint64_t total = (uint64_t)user + (uint64_t)nice + (uint64_t)sys + idleAll +
                     (uint64_t)irq + (uint64_t)softirq + (uint64_t)steal;

    if (sPrevTotal == 0) {
        sPrevTotal = total;
        sPrevIdle = idleAll;
        return true; // need next delta
    }
    uint64_t dTotal = total - sPrevTotal;
    uint64_t dIdle = idleAll - sPrevIdle;
    sPrevTotal = total;
    sPrevIdle = idleAll;
    if (dTotal == 0) return true;

    float pct = (float)(dTotal - std::min(dIdle, dTotal)) * 100.0f / (float)dTotal;
    outPct = std::max(0.0f, std::min(100.0f, pct));
    return true;
}

static bool sampleProcessCpu(float& outPct) {
    if (sClkTck <= 0) {
        sClkTck = sysconf(_SC_CLK_TCK);
        if (sClkTck <= 0) sClkTck = 100;
    }
    if (sNumCpus <= 0) {
        sNumCpus = sysconf(_SC_NPROCESSORS_ONLN);
        if (sNumCpus <= 0) sNumCpus = 1;
    }
    FILE* f = fopen("/proc/self/stat", "r");
    if (!f) return false;
    char buf[512];
    size_t rd = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    if (rd == 0) return false;
    buf[rd] = '\0';

    // Process comm can contain spaces/parentheses; skip past the last ')'.
    char* p = strrchr(buf, ')');
    if (!p || p[1] != ' ') return false;
    p += 2;

    // Fields starting at index 3 (state) through 15 (stime).
    unsigned long long utime = 0, stime = 0;
    int field = 3;
    char* cur = p;
    while (*cur && field <= 15) {
        while (*cur == ' ') cur++;
        if (!*cur) break;
        if (field == 14) {
            utime = strtoull(cur, nullptr, 10);
        } else if (field == 15) {
            stime = strtoull(cur, nullptr, 10);
            break;
        }
        while (*cur && *cur != ' ') cur++;
        field++;
    }
    if (field < 15) return false;

    uint64_t procTicks = (uint64_t)utime + (uint64_t)stime;
    int64_t t = nowNs();
    if (sPrevProcTimeNs == 0) {
        sPrevProcTicks = procTicks;
        sPrevProcTimeNs = t;
        return true;
    }
    int64_t dtNs = t - sPrevProcTimeNs;
    uint64_t dTicks = (procTicks >= sPrevProcTicks) ? (procTicks - sPrevProcTicks) : 0;
    sPrevProcTicks = procTicks;
    sPrevProcTimeNs = t;
    if (dtNs <= 1000000LL) return true;

    double cpuSec = (double)dTicks / (double)sClkTck;
    double wallSec = (double)dtNs * 1e-9;
    float pct = (float)((cpuSec / (wallSec * (double)sNumCpus)) * 100.0);
    outPct = std::max(0.0f, std::min(100.0f, pct));
    return true;
}

static void probeGpuNode() {
    if (sGpuProbed) return;
    sGpuProbed = true;
    sGpuKind = GPU_NODE_NONE;
    sGpuPath[0] = '\0';

    struct Candidate {
        const char* path;
        GpuNodeKind kind;
    };
    static const Candidate kCandidates[] = {
        { "/sys/class/kgsl/kgsl-3d0/gpu_busy_percentage", GPU_NODE_PCT },
        { "/sys/class/kgsl/kgsl-3d0/gpubusy", GPU_NODE_KGSL_PAIR },
        { "/sys/kernel/gpu/gpu_busy", GPU_NODE_PCT },
        { "/sys/class/misc/mali0/device/utilization", GPU_NODE_MALI_UTIL },
        { "/sys/devices/platform/mali.0/utilization", GPU_NODE_MALI_UTIL },
        { "/sys/module/ged/parameters/gpu_loading", GPU_NODE_PCT },
        { "/proc/mali/utilization", GPU_NODE_MALI_UTIL },
    };

    char buf[128];
    for (const auto& c : kCandidates) {
        if (readLineFile(c.path, buf, sizeof(buf))) {
            sGpuKind = c.kind;
            snprintf(sGpuPath, sizeof(sGpuPath), "%s", c.path);
            PERF_LOG("GPU usage node: %s (kind=%d, sample='%s')", sGpuPath, (int)sGpuKind, buf);
            return;
        }
    }

    // Dynamic scan for vendor Mali platform directories (e.g., 13000000.mali)
    DIR* dir = opendir("/sys/devices/platform");
    if (dir) {
        struct dirent* ent;
        while ((ent = readdir(dir)) != nullptr) {
            if (strstr(ent->d_name, "mali") != nullptr || strstr(ent->d_name, "gpu") != nullptr) {
                char tryPath[192];
                snprintf(tryPath, sizeof(tryPath), "/sys/devices/platform/%s/utilization", ent->d_name);
                if (readLineFile(tryPath, buf, sizeof(buf))) {
                    sGpuKind = GPU_NODE_MALI_UTIL;
                    snprintf(sGpuPath, sizeof(sGpuPath), "%s", tryPath);
                    PERF_LOG("GPU usage node (scan): %s (sample='%s')", sGpuPath, buf);
                    closedir(dir);
                    return;
                }
            }
        }
        closedir(dir);
    }

    PERF_LOG("GPU usage node unavailable (restricted by kernel/SELinux)");
}

static float sampleGpuUsage() {
    probeGpuNode();
    if (sGpuKind == GPU_NODE_NONE || !sGpuPath[0]) return -1.0f;

    char buf[128];
    if (!readLineFile(sGpuPath, buf, sizeof(buf))) return -1.0f;

    if (sGpuKind == GPU_NODE_PCT) {
        // Formats like "42 %" or "42%" or "42"
        char* end = nullptr;
        long val = strtol(buf, &end, 10);
        if (end == buf) return -1.0f;
        return std::max(0.0f, std::min(100.0f, (float)val));
    }
    if (sGpuKind == GPU_NODE_MALI_UTIL) {
        // Some Mali nodes report 0..100, older ones 0..255
        char* end = nullptr;
        long val = strtol(buf, &end, 10);
        if (end == buf) return -1.0f;
        if (val > 100 && val <= 256) val = (val * 100) / 255;
        return std::max(0.0f, std::min(100.0f, (float)val));
    }
    if (sGpuKind == GPU_NODE_KGSL_PAIR) {
        unsigned long long busy = 0, total = 0;
        if (sscanf(buf, "%llu %llu", &busy, &total) != 2) return -1.0f;
        if (sPrevGpuTotal > 0 && total >= sPrevGpuTotal && busy >= sPrevGpuBusy) {
            uint64_t dTotal = total - sPrevGpuTotal;
            uint64_t dBusy = busy - sPrevGpuBusy;
            sPrevGpuBusy = busy;
            sPrevGpuTotal = total;
            if (dTotal > 0) {
                return std::max(0.0f, std::min(100.0f, (float)dBusy * 100.0f / (float)dTotal));
            }
        }
        sPrevGpuBusy = busy;
        sPrevGpuTotal = total;
        if (total > 0) {
            return std::max(0.0f, std::min(100.0f, (float)busy * 100.0f / (float)total));
        }
    }
    return -1.0f;
}

static void probeThermalZones() {
    if (sThermalProbed) return;
    sThermalProbed = true;

    DIR* dir = opendir("/sys/class/thermal");
    if (!dir) {
        PERF_LOG("Thermal sysfs unavailable");
        return;
    }
    struct dirent* ent;
    int scanned = 0;
    while ((ent = readdir(dir)) != nullptr && scanned < 160) {
        if (strncmp(ent->d_name, "thermal_zone", 12) != 0) continue;
        scanned++;

        char typePath[160], tempPath[160], typeBuf[96], lowType[96], tempBuf[64];
        snprintf(typePath, sizeof(typePath), "/sys/class/thermal/%s/type", ent->d_name);
        snprintf(tempPath, sizeof(tempPath), "/sys/class/thermal/%s/temp", ent->d_name);
        if (!readLineFile(typePath, typeBuf, sizeof(typeBuf))) continue;
        if (!readLineFile(tempPath, tempBuf, sizeof(tempBuf))) continue;

        long raw = strtol(tempBuf, nullptr, 10);
        if (normalizeTempC(raw) < 0.0f) continue;

        toLowerCopy(typeBuf, lowType, sizeof(lowType));

        // Skip non-compute sensors when matching CPU/GPU
        if (strstr(lowType, "batt") || strstr(lowType, "chg") || strstr(lowType, "usb") ||
            strstr(lowType, "skin") || strstr(lowType, "modem") || strstr(lowType, "wifi") ||
            strstr(lowType, "wlan") || strstr(lowType, "camera") || strstr(lowType, "quiet") ||
            strstr(lowType, "xo-therm") || strstr(lowType, "pa-therm")) {
            continue;
        }

        bool isGpu = (strstr(lowType, "gpu") || strstr(lowType, "gpuss") || strstr(lowType, "kgsl") ||
                      strstr(lowType, "mali") || strstr(lowType, "g3d") || strstr(lowType, "v3d") ||
                      strstr(lowType, "gfx"));
        if (isGpu) {
            if (sGpuThermalPaths.size() < 12) {
                sGpuThermalPaths.push_back(tempPath);
            }
            continue;
        }

        bool isCpu = (strstr(lowType, "cpu") || strstr(lowType, "cpuss") || strstr(lowType, "soc-thermal") ||
                      strstr(lowType, "soc_thermal") || strstr(lowType, "apc") || strstr(lowType, "ap_temp") ||
                      strstr(lowType, "mtktscpu") || strstr(lowType, "big") || strstr(lowType, "little") ||
                      strstr(lowType, "prime") || strstr(lowType, "cluster") || strstr(lowType, "tsens_tz_sensor") ||
                      strstr(lowType, "core"));
        if (isCpu && sCpuThermalPaths.size() < 20) {
            sCpuThermalPaths.push_back(tempPath);
        }
    }
    closedir(dir);
    PERF_LOG("Thermal zones found: cpu=%zu, gpu=%zu", sCpuThermalPaths.size(), sGpuThermalPaths.size());
}

static float readMaxThermal(const std::vector<std::string>& paths) {
    float best = -1000.0f;
    char buf[64];
    for (const auto& p : paths) {
        if (!readLineFile(p.c_str(), buf, sizeof(buf))) continue;
        float c = normalizeTempC(strtol(buf, nullptr, 10));
        if (c > best) best = c;
    }
    return best;
}

static void readBatteryInfo(float& outTempC, int& outPct, bool& outCharging) {
    outTempC = -1000.0f;
    outPct = -1;
    outCharging = false;
    // 1. Android sticky ACTION_BATTERY_CHANGED intent (single read for temp, %, charging)
    if (sInitialized && sActivityGlobalRef && sAppInstallerClass && sGetBattInfoMethod) {
        bool attached = false;
        JNIEnv* env = getEnv(&attached);
        if (env) {
            jintArray arr = (jintArray)env->CallStaticObjectMethod(sAppInstallerClass, sGetBattInfoMethod, sActivityGlobalRef);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                arr = nullptr;
            }
            if (arr) {
                if (env->GetArrayLength(arr) >= 3) {
                    jint vals[3] = { -99999, -1, 0 };
                    env->GetIntArrayRegion(arr, 0, 3, vals);
                    if (vals[0] > -1000 && vals[0] < 1500) {
                        float c = (float)vals[0] * 0.1f;
                        if (c >= -20.0f && c <= 100.0f) outTempC = c;
                    }
                    if (vals[1] >= 0 && vals[1] <= 100) {
                        outPct = (int)vals[1];
                    }
                    outCharging = (vals[2] != 0);
                }
                env->DeleteLocalRef(arr);
            }
            if (attached && sJavaVM) {
                sJavaVM->DetachCurrentThread();
            }
        }
    }
    // 2. Sysfs fallbacks
    char buf[64];
    if (outTempC < -100.0f && readLineFile("/sys/class/power_supply/battery/temp", buf, sizeof(buf))) {
        float c = normalizeTempC(strtol(buf, nullptr, 10));
        if (c > -20.0f && c < 100.0f) outTempC = c;
    }
    if (outPct < 0 && readLineFile("/sys/class/power_supply/battery/capacity", buf, sizeof(buf))) {
        long p = strtol(buf, nullptr, 10);
        if (p >= 0 && p <= 100) outPct = (int)p;
    }
}

static float readCpuTempFallbackJava() {
    if (!sInitialized || !sActivityGlobalRef || !sAppInstallerClass || !sGetCpuTempMethod) return -1000.0f;
    bool attached = false;
    JNIEnv* env = getEnv(&attached);
    if (!env) return -1000.0f;
    jfloat temp = env->CallStaticFloatMethod(sAppInstallerClass, sGetCpuTempMethod, sActivityGlobalRef);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        temp = -1000.0f;
    }
    if (attached && sJavaVM) {
        sJavaVM->DetachCurrentThread();
    }
    if (temp >= 5.0f && temp <= 130.0f) return (float)temp;
    return -1000.0f;
}

} // namespace

void init(JavaVM* vm, jobject activity) {
    std::lock_guard<std::mutex> lock(sMutex);
    sJavaVM = vm;
    if (!vm || !activity) return;

    bool attached = false;
    JNIEnv* env = getEnv(&attached);
    if (!env) return;

    if (sActivityGlobalRef) env->DeleteGlobalRef(sActivityGlobalRef);
    sActivityGlobalRef = env->NewGlobalRef(activity);

    jclass actClass = env->GetObjectClass(activity);
    jmethodID getClassLoader = env->GetMethodID(actClass, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jobject classLoader = env->CallObjectMethod(activity, getClassLoader);
    env->DeleteLocalRef(actClass);

    jclass cls = nullptr;
    if (classLoader) {
        jclass clClass = env->FindClass("java/lang/ClassLoader");
        jmethodID loadClass = env->GetMethodID(clClass, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
        jstring name = env->NewStringUTF("com.galaxy.installer.AppInstaller");
        cls = (jclass)env->CallObjectMethod(classLoader, loadClass, name);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            cls = nullptr;
        }
        env->DeleteLocalRef(name);
        env->DeleteLocalRef(clClass);
        env->DeleteLocalRef(classLoader);
    }
    if (!cls) {
        cls = env->FindClass("com/galaxy/installer/AppInstaller");
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            cls = nullptr;
        }
    }

    if (cls) {
        if (sAppInstallerClass) env->DeleteGlobalRef(sAppInstallerClass);
        sAppInstallerClass = (jclass)env->NewGlobalRef(cls);
        env->DeleteLocalRef(cls);

        sGetBattTempMethod = env->GetStaticMethodID(sAppInstallerClass, "getBatteryTempTenths", "(Landroid/app/Activity;)I");
        if (env->ExceptionCheck()) { env->ExceptionClear(); sGetBattTempMethod = nullptr; }

        sGetBattInfoMethod = env->GetStaticMethodID(sAppInstallerClass, "getBatteryInfo", "(Landroid/app/Activity;)[I");
        if (env->ExceptionCheck()) { env->ExceptionClear(); sGetBattInfoMethod = nullptr; }

        sGetCpuTempMethod = env->GetStaticMethodID(sAppInstallerClass, "getCpuTempFallback", "(Landroid/app/Activity;)F");
        if (env->ExceptionCheck()) { env->ExceptionClear(); sGetCpuTempMethod = nullptr; }
    }

    if (attached && sJavaVM) {
        sJavaVM->DetachCurrentThread();
    }
    sInitialized = (sAppInstallerClass != nullptr);
    PERF_LOG("Initialized mobile_perf (battInfo=%d, cpuTempFb=%d)", sGetBattInfoMethod != nullptr, sGetCpuTempMethod != nullptr);
}

void shutdown() {
    std::lock_guard<std::mutex> lock(sMutex);
    sInitialized = false;
    if (sJavaVM) {
        bool attached = false;
        JNIEnv* env = getEnv(&attached);
        if (env) {
            if (sActivityGlobalRef) { env->DeleteGlobalRef(sActivityGlobalRef); sActivityGlobalRef = nullptr; }
            if (sAppInstallerClass) { env->DeleteGlobalRef(sAppInstallerClass); sAppInstallerClass = nullptr; }
        }
        if (attached) sJavaVM->DetachCurrentThread();
    }
    sGetBattTempMethod = nullptr;
    sGetBattInfoMethod = nullptr;
    sGetCpuTempMethod = nullptr;
}

bool poll(bool wantCpuUsage, bool wantGpuUsage, bool wantCpuTemp, bool wantGpuTemp, bool wantBattTemp, bool wantBattPct) {
    unsigned int mask = (wantCpuUsage ? 1u : 0u) |
                        (wantGpuUsage ? 2u : 0u) |
                        (wantCpuTemp  ? 4u : 0u) |
                        (wantGpuTemp  ? 8u : 0u) |
                        (wantBattTemp ? 16u : 0u) |
                        (wantBattPct  ? 32u : 0u);
    if (mask == 0) return false;

    int64_t t = nowNs();
    {
        std::lock_guard<std::mutex> lock(sMutex);
        bool newlyEnabled = (mask & ~sLastMask) != 0;
        if (!newlyEnabled && sLastPollNs != 0 && (t - sLastPollNs) < 1000000000LL) {
            return false;
        }
        sLastPollNs = t;
        sLastMask = mask;
    }

    PerfStats next;
    {
        std::lock_guard<std::mutex> lock(sMutex);
        next = sStats;
    }

    if (wantCpuUsage) {
        float pct = next.cpuUsage;
        if (sampleSystemCpu(pct)) {
            next.cpuUsage = pct;
            next.cpuUsageIsProcess = false;
        } else if (sampleProcessCpu(pct)) {
            next.cpuUsage = pct;
            next.cpuUsageIsProcess = true;
        } else {
            next.cpuUsage = -1.0f;
            next.cpuUsageIsProcess = false;
        }
    }

    if (wantGpuUsage) {
        next.gpuUsage = sampleGpuUsage();
    }

    if (wantCpuTemp || wantGpuTemp) {
        probeThermalZones();
    }
    if (wantCpuTemp) {
        float c = sCpuThermalPaths.empty() ? -1000.0f : readMaxThermal(sCpuThermalPaths);
        if (c < -100.0f) {
            c = readCpuTempFallbackJava();
        }
        next.cpuTempC = c;
    }
    if (wantGpuTemp) {
        next.gpuTempC = sGpuThermalPaths.empty() ? -1000.0f : readMaxThermal(sGpuThermalPaths);
    }
    if (wantBattTemp || wantBattPct) {
        float bt = -1000.0f;
        int bp = -1;
        bool chg = false;
        readBatteryInfo(bt, bp, chg);
        if (wantBattTemp) next.batteryTempC = bt;
        if (wantBattPct) next.batteryPct = bp;
        next.batteryCharging = chg;
    }

    std::lock_guard<std::mutex> lock(sMutex);
    next.version = sStats.version + 1;
    sStats = next;
    return true;
}

PerfStats getStats() {
    std::lock_guard<std::mutex> lock(sMutex);
    return sStats;
}

} // namespace mobile_perf
