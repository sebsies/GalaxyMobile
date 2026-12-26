#include "mobile_haptics.h"
#include "mobile_ui.h"

#include <android/log.h>
#include <stdio.h>
#include <string.h>
#include <atomic>
#include <chrono>
#include <mutex>

#define HAPTIC_LOG(...) __android_log_print(ANDROID_LOG_INFO, "GalaxyHaptics", __VA_ARGS__)

namespace mobile_haptics {

namespace {

static JavaVM* sJavaVM = nullptr;
static jobject sActivityGlobalRef = nullptr;
static jclass sAppInstallerClass = nullptr;
static jmethodID sListVibMethod = nullptr;
static jmethodID sVibrateTargetMethod = nullptr;
static jmethodID sCancelVibMethod = nullptr;
static bool sInitialized = false;

static std::mutex sHapticMutex;
static std::atomic<int> sLastGamepadId{-1};
static int sLastRumble = 0;
static std::chrono::steady_clock::time_point sLastRumbleTime;

static constexpr int kMaxVibDevices = 8;
static VibDevice sDevices[kMaxVibDevices] = {};
static int sDeviceCount = 0;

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

static bool isEnabled() {
    // Enabled on BOTH GalaxyMobile and GalaxyMobile+!
    return mobile_ui::UIOverlay::get().settings().modAdvancedHaptics;
}

static void vibrateTargetInternal(JNIEnv* env, int effectId, int durationMs, int amplitude) {
    if (!sActivityGlobalRef || !sAppInstallerClass || !sVibrateTargetMethod) return;
    const auto& s = mobile_ui::UIOverlay::get().settings();
    jstring jName = env->NewStringUTF(s.vibDeviceName);
    env->CallStaticVoidMethod(sAppInstallerClass, sVibrateTargetMethod,
                              sActivityGlobalRef,
                              (jint)s.vibDeviceId,
                              jName,
                              (jint)sLastGamepadId.load(std::memory_order_relaxed),
                              (jint)effectId,
                              (jint)durationMs,
                              (jint)amplitude);
    if (jName) env->DeleteLocalRef(jName);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
}

static void cancelInternal(JNIEnv* env) {
    if (!sActivityGlobalRef || !sAppInstallerClass || !sCancelVibMethod) return;
    env->CallStaticVoidMethod(sAppInstallerClass, sCancelVibMethod, sActivityGlobalRef);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
}

static void refreshDevicesLocked(JNIEnv* env) {
    if (!sActivityGlobalRef || !sAppInstallerClass || !sListVibMethod) return;
    jstring jList = (jstring)env->CallStaticObjectMethod(sAppInstallerClass, sListVibMethod, sActivityGlobalRef);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return;
    }
    sDeviceCount = 0;
    if (!jList) return;
    const char* utf = env->GetStringUTFChars(jList, nullptr);
    if (utf) {
        const char* p = utf;
        while (*p && sDeviceCount < kMaxVibDevices) {
            const char* nl = strchr(p, '\n');
            size_t len = nl ? (size_t)(nl - p) : strlen(p);
            if (len > 0) {
                char line[128];
                size_t cp = (len < sizeof(line) - 1) ? len : sizeof(line) - 1;
                memcpy(line, p, cp);
                line[cp] = '\0';
                char* tab = strchr(line, '\t');
                if (tab) {
                    *tab = '\0';
                    int id = atoi(line);
                    if (id > 0) {
                        sDevices[sDeviceCount].id = id;
                        snprintf(sDevices[sDeviceCount].name, sizeof(sDevices[sDeviceCount].name), "%s", tab + 1);
                        sDeviceCount++;
                    }
                }
            }
            if (!nl) break;
            p = nl + 1;
        }
        env->ReleaseStringUTFChars(jList, utf);
    }
    env->DeleteLocalRef(jList);
}

} // namespace

void init(JavaVM* vm, jobject activity) {
    std::lock_guard<std::mutex> lock(sHapticMutex);
    sJavaVM = vm;
    if (!sJavaVM || !activity) return;

    bool attached = false;
    JNIEnv* env = getEnv(&attached);
    if (!env) return;

    if (sActivityGlobalRef) {
        env->DeleteGlobalRef(sActivityGlobalRef);
        sActivityGlobalRef = nullptr;
    }
    sActivityGlobalRef = env->NewGlobalRef(activity);

    jclass actClass = env->GetObjectClass(activity);
    if (actClass) {
        jmethodID getClMethod = env->GetMethodID(actClass, "getClassLoader", "()Ljava/lang/ClassLoader;");
        jobject cl = getClMethod ? env->CallObjectMethod(activity, getClMethod) : nullptr;
        jclass clClass = env->FindClass("java/lang/ClassLoader");
        jmethodID loadClass = clClass ? env->GetMethodID(clClass, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") : nullptr;
        jstring clsName = env->NewStringUTF("com.galaxy.installer.AppInstaller");
        jclass cls = (cl && loadClass) ? (jclass)env->CallObjectMethod(cl, loadClass, clsName) : nullptr;

        if (!env->ExceptionCheck() && cls) {
            if (sAppInstallerClass) env->DeleteGlobalRef(sAppInstallerClass);
            sAppInstallerClass = (jclass)env->NewGlobalRef(cls);
            env->DeleteLocalRef(cls);

            sListVibMethod = env->GetStaticMethodID(sAppInstallerClass, "listVibrationDevices", "(Landroid/app/Activity;)Ljava/lang/String;");
            if (env->ExceptionCheck()) env->ExceptionClear();
            sVibrateTargetMethod = env->GetStaticMethodID(sAppInstallerClass, "vibrateTarget", "(Landroid/app/Activity;ILjava/lang/String;IIII)V");
            if (env->ExceptionCheck()) env->ExceptionClear();
            sCancelVibMethod = env->GetStaticMethodID(sAppInstallerClass, "cancelVibration", "(Landroid/app/Activity;)V");
            if (env->ExceptionCheck()) env->ExceptionClear();

            refreshDevicesLocked(env);
            sInitialized = (sVibrateTargetMethod != nullptr);
            HAPTIC_LOG("Haptics & controller rumble initialized (ok=%d, controllers=%d)", sInitialized ? 1 : 0, sDeviceCount);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }

        if (clsName) env->DeleteLocalRef(clsName);
        if (clClass) env->DeleteLocalRef(clClass);
        if (cl) env->DeleteLocalRef(cl);
        env->DeleteLocalRef(actClass);
    }

    if (attached && sJavaVM) {
        sJavaVM->DetachCurrentThread();
    }
}

void shutdown() {
    std::lock_guard<std::mutex> lock(sHapticMutex);
    bool attached = false;
    JNIEnv* env = getEnv(&attached);
    if (env) {
        cancelInternal(env);
        if (sAppInstallerClass) {
            env->DeleteGlobalRef(sAppInstallerClass);
            sAppInstallerClass = nullptr;
        }
        if (sActivityGlobalRef) {
            env->DeleteGlobalRef(sActivityGlobalRef);
            sActivityGlobalRef = nullptr;
        }
    }
    if (attached && sJavaVM) {
        sJavaVM->DetachCurrentThread();
    }
    sInitialized = false;
    sDeviceCount = 0;
}

void setLastGamepadDeviceId(int devId) {
    if (devId > 0) {
        sLastGamepadId.store(devId, std::memory_order_relaxed);
    }
}

void refreshDevices() {
    if (!sInitialized) return;
    std::lock_guard<std::mutex> lock(sHapticMutex);
    bool attached = false;
    JNIEnv* env = getEnv(&attached);
    if (!env) return;
    refreshDevicesLocked(env);
    if (attached && sJavaVM) {
        sJavaVM->DetachCurrentThread();
    }
}

int getDevices(VibDevice* out, int maxCount) {
    std::lock_guard<std::mutex> lock(sHapticMutex);
    int n = (sDeviceCount < maxCount) ? sDeviceCount : maxCount;
    if (out && n > 0) {
        memcpy(out, sDevices, (size_t)n * sizeof(VibDevice));
    }
    return n;
}

void getActiveDeviceLabel(int targetId, const char* targetName, char* out, int outSz) {
    if (!out || outSz <= 0) return;
    std::lock_guard<std::mutex> lock(sHapticMutex);
    auto findById = [&](int id) -> const char* {
        for (int i = 0; i < sDeviceCount; i++) {
            if (sDevices[i].id == id) return sDevices[i].name;
        }
        return nullptr;
    };
    auto findByName = [&](const char* nm) -> const char* {
        if (!nm || !nm[0]) return nullptr;
        for (int i = 0; i < sDeviceCount; i++) {
            if (strcmp(sDevices[i].name, nm) == 0) return sDevices[i].name;
        }
        return nullptr;
    };

    if (targetId == 0) {
        snprintf(out, (size_t)outSz, "Phone");
        return;
    }
    if (targetId > 0) {
        const char* nm = findById(targetId);
        if (!nm) nm = findByName(targetName);
        if (nm) {
            snprintf(out, (size_t)outSz, "%s", nm);
            return;
        }
    }
    // Auto (or saved controller currently disconnected)
    int lastId = sLastGamepadId.load(std::memory_order_relaxed);
    const char* autoName = (lastId > 0) ? findById(lastId) : nullptr;
    if (!autoName && sDeviceCount > 0) {
        autoName = sDevices[0].name;
    }
    if (autoName) {
        snprintf(out, (size_t)outSz, "Auto (%s)", autoName);
    } else {
        snprintf(out, (size_t)outSz, "Auto (Phone)");
    }
}

void cancel() {
    if (!sInitialized) return;
    std::lock_guard<std::mutex> lock(sHapticMutex);
    bool attached = false;
    JNIEnv* env = getEnv(&attached);
    if (!env) return;
    cancelInternal(env);
    sLastRumble = 0;
    if (attached && sJavaVM) {
        sJavaVM->DetachCurrentThread();
    }
}

void trigger(HapticType type) {
    if (!sInitialized || !isEnabled()) return;

    std::lock_guard<std::mutex> lock(sHapticMutex);
    bool attached = false;
    JNIEnv* env = getEnv(&attached);
    if (!env) return;

    switch (type) {
    case HapticType::Click:
        vibrateTargetInternal(env, 0, 26, 190); // EFFECT_CLICK = 0
        break;
    case HapticType::Tick:
        vibrateTargetInternal(env, 2, 16, 120); // EFFECT_TICK = 2
        break;
    case HapticType::Spin:
        vibrateTargetInternal(env, 5, 55, 255); // EFFECT_HEAVY_CLICK = 5
        break;
    case HapticType::RumblePulse:
        vibrateTargetInternal(env, -1, 120, 220);
        break;
    }

    if (attached && sJavaVM) {
        sJavaVM->DetachCurrentThread();
    }
}

void triggerTest() {
    if (!sInitialized) return;
    std::lock_guard<std::mutex> lock(sHapticMutex);
    bool attached = false;
    JNIEnv* env = getEnv(&attached);
    if (!env) return;
    vibrateTargetInternal(env, -1, 160, 240);
    if (attached && sJavaVM) {
        sJavaVM->DetachCurrentThread();
    }
}

void updateRumble(int rumbleActive) {
    if (!sInitialized || !isEnabled()) {
        if (sLastRumble) {
            cancel();
        }
        return;
    }

    std::lock_guard<std::mutex> lock(sHapticMutex);
    bool attached = false;
    JNIEnv* env = getEnv(&attached);
    if (!env) return;

    auto now = std::chrono::steady_clock::now();

    if (rumbleActive != sLastRumble) {
        if (rumbleActive) {
            vibrateTargetInternal(env, -1, 180, 235);
            sLastRumbleTime = now;
        } else {
            cancelInternal(env);
        }
        sLastRumble = rumbleActive;
    } else if (rumbleActive) {
        auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - sLastRumbleTime).count();
        if (elapsedMs >= 90) {
            vibrateTargetInternal(env, -1, 140, 235);
            sLastRumbleTime = now;
        }
    }

    if (attached && sJavaVM) {
        sJavaVM->DetachCurrentThread();
    }
}

} // namespace mobile_haptics
