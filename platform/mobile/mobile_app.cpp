// Flat-screen Android Mobile application layer (AOSP / Phones).
// Replaces the OpenXR bootstrap with ANativeWindow + EGL surface rendering
// and standard monoscopic presentation.

#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include <android/input.h>
#include <android/keycodes.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android/sensor.h>
#include <android_native_app_glue.h>
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "gx/gl_renderer.h"
#include "mobile_ui.h"
#include "smg_ui_assets.h"
#include "mobile_haptics.h"
#include "mobile_perf.h"
#include "port/input.h"
#include "port/port.h"
#include "port/net.h"

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "PetariVR", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "PetariVR", __VA_ARGS__)

extern "C" void port_mem_set_reserved_window(uintptr_t base, size_t size);
extern "C" void port_skip_set_touch_held(int held);
extern "C" void port_boot(const char* dataRoot, const char* saveRoot);
extern std::atomic<uint64_t> gPresentedFrames;

namespace {

struct MobileApp {
    android_app* android = nullptr;
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    EGLConfig config = nullptr;

    bool windowReady = false;
    bool appPaused = false;
    bool eglReady = false;
    int screenWidth = 0;
    int screenHeight = 0;

    gpu::EfbTarget efbTarget;
    bool targetReady = false;

    bool gameBooted = false;
    std::string dataRoot;
    std::string saveRoot;

    // Viewport calculation for 16:9 pillarbox/letterbox
    int vpX = 0, vpY = 0, vpW = 0, vpH = 0;

    // Input state
    PortPadState pad{};
    PortPadState touchPad{};
    uint32_t gamepadKeyButtons = 0;
    uint32_t gamepadAxisButtons = 0;
    int32_t heldPadKeys[32] = {};
    int heldPadKeyCount = 0;
    uint32_t heldPadAxisBits = 0;
    uint32_t prevCaptureAxisBits = 0;
    bool prevPadRecenterHeld = false;
    bool prevPadSettingsHeld = false;
    float rawLeftStickX = 0.0f;
    float rawLeftStickY = 0.0f;
    float rawRightStickX = 0.0f;
    float rawRightStickY = 0.0f;
    float rawLTrigVal = 0.0f;
    float rawRTrigVal = 0.0f;
    float gamepadStickX = 0.0f;
    float gamepadStickY = 0.0f;
    float gamepadRightStickX = 0.0f;
    float gamepadRightStickY = 0.0f;
    uint32_t gamepadCameraPulsedButtons = 0;
    int camRepeatLeft = 0;
    int camRepeatRight = 0;
    int32_t lastGamepadDeviceId = -1;
    bool gamepadHasRxRy = false;
    bool gamepadZIsTrigger = false;
    bool gamepadSawCenterZ = false;
    int64_t lastPointerTickNs = 0;
    int fpsFrameCount = 0;
    int64_t fpsWindowStartNs = 0;
    int64_t nextRenderFrameNs = 0;
    int lastFpsLimit = 60;
    int64_t lastCamTickNs = 0;
    bool touchActive = false;
    float touchX = 0.0f, touchY = 0.0f;

    // Virtual touch controls state
    int stickPointerId = -1;
    float stickOriginX = 0.0f;
    float stickOriginY = 0.0f;

    // Tilt / gyro sensor state (only enabled in gyro-required Galaxies)
    ASensorManager* sensorManager = nullptr;
    const ASensor* tiltSensor = nullptr;
    ASensorEventQueue* sensorQueue = nullptr;
    bool tiltSensorUsingRawAccel = false;
    bool tiltSensorEnabled = false;
    int displayRotation = 1;  // Surface.ROTATION_90 default for landscape
    bool hasGravity = false;
    float filtDownX = 0.0f;
    float filtDownY = 0.0f;
    float filtDownZ = 0.0f;
    bool neutralCalibrated = false;
    int calSamples = 0;
    float calSumY = 0.0f;
    float calSumZ = 0.0f;
    float neutralCos = 1.0f;
    float neutralSin = 0.0f;
    float outDownX = 0.0f;
    float outDownY = -1.0f;
    float outDownZ = 0.0f;
};

MobileApp gMobile;

bool isDir(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool checkGameFolder(const std::string& dir, bool* ready) {
    struct stat st;
    if (stat((dir + "/sys/fst.bin").c_str(), &st) != 0 || !S_ISREG(st.st_mode) || !isDir(dir + "/files")) {
        return false;
    }
    char magic[4] = {};
    FILE* f = fopen((dir + "/files/ObjectData/Coin.arc").c_str(), "rb");
    bool converted = f && fread(magic, 1, 4, f) == 4 && memcmp(magic, "CRAR", 4) == 0;
    if (f) fclose(f);

    bool dolData = true;
    for (const char* name : {"ErrorMessageArchive.arc", "StoryEvent.bcsv", "GalaxyID.bcsv"}) {
        dolData = dolData && stat((dir + "/sys/" + name).c_str(), &st) == 0 && S_ISREG(st.st_mode);
    }
    bool known = port_dvd_identify(dir.c_str()) != nullptr;
    if (ready) *ready = converted && dolData && known;
    return true;
}

std::string findGameData(const std::string& extDir) {
    std::vector<std::string> candidates = {
        "/sdcard/GalaxyData",
        "/sdcard/GalaxyData/game",
        "/storage/emulated/0/GalaxyData",
        "/storage/emulated/0/GalaxyData/game",
        extDir + "/game",
        "/sdcard/Android/data/com.galaxy.mobile.plus/files/game",
        "/sdcard/Android/data/com.galaxy.mobile/files/game",
        "/sdcard/Android/data/com.galaxy.quest/files/game",
        "/sdcard/Galaxy/game",
        "/sdcard/GalaxyQuest",
        "/sdcard/GalaxyQuest/game",
        "/sdcard/Download/game",
        "/sdcard/Download/cooked",
        "/sdcard/Download/GalaxyQuest",
        "/sdcard/Documents/game",
        "/sdcard/Documents/cooked",
        "/sdcard/game",
        "/sdcard/cooked",
        "/data/local/tmp/petari/game"
    };

    if (const char* envRoot = getenv("PETARI_GAME_ROOT")) {
        candidates.insert(candidates.begin(), envRoot);
    }

    for (const auto& path : candidates) {
        bool ready = false;
        if (checkGameFolder(path, &ready) && ready) {
            LOGI("Found valid game data at: %s", path.c_str());
            return path;
        }
    }
    return "";
}

void promptStoragePermissionIfMissing(ANativeActivity* activity) {
    if (!activity || !activity->vm || !activity->clazz) return;
    JNIEnv* env = nullptr;
    bool attached = false;
    if (activity->vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK) {
        if (activity->vm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env) return;
        attached = true;
    }

    jclass versionClass = env->FindClass("android/os/Build$VERSION");
    jint sdkInt = 0;
    if (versionClass) {
        jfieldID sdkIntField = env->GetStaticFieldID(versionClass, "SDK_INT", "I");
        if (sdkIntField) {
            sdkInt = env->GetStaticIntField(versionClass, sdkIntField);
        }
        env->DeleteLocalRef(versionClass);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();

    if (sdkInt >= 30) {
        jclass envClass = env->FindClass("android/os/Environment");
        if (envClass) {
            jmethodID isManagerMethod = env->GetStaticMethodID(envClass, "isExternalStorageManager", "()Z");
            if (isManagerMethod) {
                jboolean isManager = env->CallStaticBooleanMethod(envClass, isManagerMethod);
                if (!isManager) {
                    LOGI("MANAGE_EXTERNAL_STORAGE permission missing, launching settings prompt...");
                    jclass intentClass = env->FindClass("android/content/Intent");
                    jclass uriClass = env->FindClass("android/net/Uri");
                    jclass actClass = env->GetObjectClass(activity->clazz);
                    if (intentClass && uriClass && actClass) {
                        jmethodID intentCtor = env->GetMethodID(intentClass, "<init>", "(Ljava/lang/String;Landroid/net/Uri;)V");
                        jmethodID parseMethod = env->GetStaticMethodID(uriClass, "parse", "(Ljava/lang/String;)Landroid/net/Uri;");
                        jmethodID getPackageNameMethod = env->GetMethodID(actClass, "getPackageName", "()Ljava/lang/String;");
                        jstring pkgName = getPackageNameMethod ? (jstring)env->CallObjectMethod(activity->clazz, getPackageNameMethod) : nullptr;

                        std::string uriStr = "package:";
                        if (pkgName) {
                            const char* pkgChars = env->GetStringUTFChars(pkgName, nullptr);
                            if (pkgChars) {
                                uriStr += pkgChars;
                                env->ReleaseStringUTFChars(pkgName, pkgChars);
                            }
                            env->DeleteLocalRef(pkgName);
                        }

                        jstring jUriStr = env->NewStringUTF(uriStr.c_str());
                        jobject jUri = (parseMethod && jUriStr) ? env->CallStaticObjectMethod(uriClass, parseMethod, jUriStr) : nullptr;
                        jstring actionStr = env->NewStringUTF("android.settings.MANAGE_APP_ALL_FILES_ACCESS_PERMISSION");
                        jobject intent = (intentCtor && actionStr && jUri) ? env->NewObject(intentClass, intentCtor, actionStr, jUri) : nullptr;
                        jmethodID startActivityMethod = env->GetMethodID(actClass, "startActivity", "(Landroid/content/Intent;)V");
                        if (startActivityMethod && intent) {
                            env->CallVoidMethod(activity->clazz, startActivityMethod, intent);
                        }
                        if (actionStr) env->DeleteLocalRef(actionStr);
                        if (jUriStr) env->DeleteLocalRef(jUriStr);
                        if (jUri) env->DeleteLocalRef(jUri);
                        if (intent) env->DeleteLocalRef(intent);
                    }
                    if (actClass) env->DeleteLocalRef(actClass);
                    if (uriClass) env->DeleteLocalRef(uriClass);
                    if (intentClass) env->DeleteLocalRef(intentClass);
                }
            }
            env->DeleteLocalRef(envClass);
        }
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (attached) {
        activity->vm->DetachCurrentThread();
    }
}

bool initEgl(MobileApp& a) {
    if (a.eglReady) return true;

    a.display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (a.display == EGL_NO_DISPLAY || !eglInitialize(a.display, nullptr, nullptr)) {
        LOGE("eglInitialize failed");
        return false;
    }

    const EGLint cfgAttr[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_DEPTH_SIZE, 24,
        EGL_STENCIL_SIZE, 8,
        EGL_NONE
    };

    EGLint count = 0;
    if (!eglChooseConfig(a.display, cfgAttr, &a.config, 1, &count) || count == 0) {
        LOGE("eglChooseConfig failed");
        return false;
    }

    const EGLint ctxAttr[] = {
        EGL_CONTEXT_MAJOR_VERSION, 3,
        EGL_CONTEXT_MINOR_VERSION, 2,
        EGL_NONE
    };

    a.context = eglCreateContext(a.display, a.config, EGL_NO_CONTEXT, ctxAttr);
    if (a.context == EGL_NO_CONTEXT) {
        LOGE("eglCreateContext failed (0x%x)", eglGetError());
        return false;
    }

    a.eglReady = true;
    return true;
}

int getDesiredTargetHeight(const MobileApp& a) {
    int preset = mobile_ui::UIOverlay::get().settings().graphicsPreset;
    switch (preset) {
        case 4: return 480;                                                   // 480p SD: Wii Native
        case 0: return 720;                                                   // Low: 720p HD
        case 1: return 900;                                                   // Medium: 900p HD+
        case 3: return std::max(1080, a.screenHeight);                        // Ultra: Native (QHD+/1440p+)
        case 2:                                                               // High: true 1080p (capped to avoid 1440p fillrate hit)
        default:
            return 1080;
    }
}

void updateViewport(MobileApp& a);

static void presentGameImage(MobileApp& a) {
    updateViewport(a);
    // Exact 1:1 native match can use GL_NEAREST to skip 4-tap bilinear filtering on mobile tilers
    GLenum filter = (a.efbTarget.width == a.vpW && a.efbTarget.height == a.vpH) ? GL_NEAREST : GL_LINEAR;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, a.efbTarget.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glBlitFramebuffer(0, 0, a.efbTarget.width, a.efbTarget.height,
                      a.vpX, a.vpY, a.vpX + a.vpW, a.vpY + a.vpH,
                      GL_COLOR_BUFFER_BIT, filter);
}

void updateViewport(MobileApp& a) {
    int mode = mobile_ui::get().settings().aspectMode;
    if (mode == 2) {
        a.vpX = 0;
        a.vpY = 0;
        a.vpW = a.screenWidth;
        a.vpH = a.screenHeight;
    } else {
        float targetAspect = (mode == 1) ? (4.0f / 3.0f) : (16.0f / 9.0f);
        float screenAspect = (float)a.screenWidth / (float)a.screenHeight;
        if (screenAspect > targetAspect) {
            a.vpH = a.screenHeight;
            a.vpW = (int)lroundf(a.screenHeight * targetAspect);
            a.vpX = (a.screenWidth - a.vpW) / 2;
            a.vpY = 0;
        } else {
            a.vpW = a.screenWidth;
            a.vpH = (int)lroundf(a.screenWidth / targetAspect);
            a.vpX = 0;
            a.vpY = (a.screenHeight - a.vpH) / 2;
        }
    }
}

static int getDesiredTargetWidth(MobileApp& a, int targetH) {
    int mode = mobile_ui::get().settings().aspectMode;
    if (mode == 2) {
        updateViewport(a);
        float nativeAspect = (a.vpH > 0) ? ((float)a.vpW / (float)a.vpH)
                                         : ((float)a.screenWidth / (float)a.screenHeight);
        return (int)lroundf(targetH * nativeAspect);
    }
    if (mode == 1) {
        return (int)lroundf((float)targetH * (4.0f / 3.0f));
    }
    return (targetH == 480) ? 854 : ((targetH * 16) / 9);
}

bool createSurface(MobileApp& a) {
    if (!a.android->window || !a.eglReady) return false;

    EGLint format = 0;
    eglGetConfigAttrib(a.display, a.config, EGL_NATIVE_VISUAL_ID, &format);
    ANativeWindow_setBuffersGeometry(a.android->window, 0, 0, format);

    a.surface = eglCreateWindowSurface(a.display, a.config, a.android->window, nullptr);
    if (a.surface == EGL_NO_SURFACE) {
        LOGE("eglCreateWindowSurface failed (0x%x)", eglGetError());
        return false;
    }

    if (!eglMakeCurrent(a.display, a.surface, a.surface, a.context)) {
        LOGE("eglMakeCurrent failed (0x%x)", eglGetError());
        return false;
    }

    eglQuerySurface(a.display, a.surface, EGL_WIDTH, &a.screenWidth);
    eglQuerySurface(a.display, a.surface, EGL_HEIGHT, &a.screenHeight);
    eglSwapInterval(a.display, 1);

    LOGI("Window surface ready: %dx%d (GL: %s)", a.screenWidth, a.screenHeight, (const char*)glGetString(GL_RENDERER));

    updateViewport(a);
    LOGI("Viewport: x=%d, y=%d, w=%d, h=%d (aspectMode=%d)", a.vpX, a.vpY, a.vpW, a.vpH, mobile_ui::get().settings().aspectMode);

    // Initialize renderer and render target
    gpu::Renderer& r = gpu::renderer();
    if (!r.init()) {
        LOGE("gpu::renderer().init() failed");
        return false;
    }

    // Allocate offscreen target matched to preset and aspect ratio mode
    int targetH = getDesiredTargetHeight(a);
    int targetW = getDesiredTargetWidth(a, targetH);
    if (!a.targetReady || a.efbTarget.width != targetW || a.efbTarget.height != targetH) {
        if (a.targetReady) {
            r.destroyTarget(a.efbTarget);
        }
        a.efbTarget = r.createTarget(targetW, targetH);
        a.targetReady = true;
        LOGI("Created offscreen EfbTarget: %dx%d (aspectMode=%d)", targetW, targetH, mobile_ui::get().settings().aspectMode);
    }

    a.windowReady = true;
    return true;
}

void destroySurface(MobileApp& a) {
    if (a.display != EGL_NO_DISPLAY) {
        eglMakeCurrent(a.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (a.surface != EGL_NO_SURFACE) {
            eglDestroySurface(a.display, a.surface);
            a.surface = EGL_NO_SURFACE;
        }
    }
    a.windowReady = false;
}

int queryDisplayRotation(android_app* app) {
    if (!app || !app->activity || !app->activity->vm || !app->activity->clazz) {
        return 1;
    }
    JNIEnv* env = nullptr;
    bool attached = false;
    if (app->activity->vm->GetEnv((void**)&env, JNI_VERSION_1_6) == JNI_EDETACHED) {
        if (app->activity->vm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env) {
            return 1;
        }
        attached = true;
    }
    int rot = 1;
    if (env) {
        jclass actCls = env->GetObjectClass(app->activity->clazz);
        if (actCls) {
            jmethodID getWm = env->GetMethodID(actCls, "getWindowManager", "()Landroid/view/WindowManager;");
            if (getWm) {
                jobject wm = env->CallObjectMethod(app->activity->clazz, getWm);
                if (wm) {
                    jclass wmCls = env->GetObjectClass(wm);
                    jmethodID getDisp = wmCls ? env->GetMethodID(wmCls, "getDefaultDisplay", "()Landroid/view/Display;") : nullptr;
                    if (getDisp) {
                        jobject disp = env->CallObjectMethod(wm, getDisp);
                        if (disp) {
                            jclass dispCls = env->GetObjectClass(disp);
                            jmethodID getRot = dispCls ? env->GetMethodID(dispCls, "getRotation", "()I") : nullptr;
                            if (getRot) {
                                rot = (int)env->CallIntMethod(disp, getRot);
                            }
                            if (dispCls) env->DeleteLocalRef(dispCls);
                            env->DeleteLocalRef(disp);
                        }
                    }
                    if (wmCls) env->DeleteLocalRef(wmCls);
                    env->DeleteLocalRef(wm);
                }
            }
            env->DeleteLocalRef(actCls);
        }
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
    }
    if (attached) {
        app->activity->vm->DetachCurrentThread();
    }
    return (rot >= 0 && rot <= 3) ? rot : 1;
}

void initTiltSensor(MobileApp& a) {
    if (a.sensorManager || !a.android || !a.android->looper) {
        return;
    }
    const char* pkg = mobile_ui::get().isPlusEdition() ? "com.galaxy.mobile.plus" : "com.galaxy.mobile";
    a.sensorManager = ASensorManager_getInstanceForPackage(pkg);
    if (!a.sensorManager) {
        return;
    }
    a.tiltSensor = ASensorManager_getDefaultSensor(a.sensorManager, ASENSOR_TYPE_GRAVITY);
    a.tiltSensorUsingRawAccel = false;
    if (!a.tiltSensor) {
        a.tiltSensor = ASensorManager_getDefaultSensor(a.sensorManager, ASENSOR_TYPE_ACCELEROMETER);
        a.tiltSensorUsingRawAccel = true;
    }
    if (!a.tiltSensor) {
        LOGI("Tilt sensor: no gravity or accelerometer sensor available");
        return;
    }
    a.sensorQueue = ASensorManager_createEventQueue(a.sensorManager, a.android->looper, LOOPER_ID_USER, nullptr, nullptr);
    if (!a.sensorQueue) {
        a.tiltSensor = nullptr;
        LOGE("Tilt sensor: failed to create ASensorEventQueue");
    } else {
        LOGI("Tilt sensor initialized (%s)", a.tiltSensorUsingRawAccel ? "accelerometer" : "fused gravity");
    }
}

void setTiltSensorEnabled(MobileApp& a, bool enable) {
    if (enable) {
        initTiltSensor(a);
        if (!a.sensorQueue || !a.tiltSensor || a.tiltSensorEnabled) {
            return;
        }
        a.displayRotation = queryDisplayRotation(a.android);
        if (ASensorEventQueue_enableSensor(a.sensorQueue, a.tiltSensor) == 0) {
            ASensorEventQueue_setEventRate(a.sensorQueue, a.tiltSensor, 16666);  // ~60 Hz
            a.tiltSensorEnabled = true;
            a.hasGravity = false;
            a.neutralCalibrated = false;
            a.calSamples = 0;
            a.calSumY = 0.0f;
            a.calSumZ = 0.0f;
            a.neutralCos = 1.0f;
            a.neutralSin = 0.0f;
            a.outDownX = 0.0f;
            a.outDownY = -1.0f;
            a.outDownZ = 0.0f;
            LOGI("Tilt sensor enabled (rotation=%d)", a.displayRotation);
        }
    } else if (a.tiltSensorEnabled) {
        if (a.sensorQueue && a.tiltSensor) {
            ASensorEventQueue_disableSensor(a.sensorQueue, a.tiltSensor);
        }
        a.tiltSensorEnabled = false;
        a.hasGravity = false;
        a.neutralCalibrated = false;
        LOGI("Tilt sensor disabled");
    }
}

void destroyTiltSensor(MobileApp& a) {
    setTiltSensorEnabled(a, false);
    if (a.sensorManager && a.sensorQueue) {
        ASensorManager_destroyEventQueue(a.sensorManager, a.sensorQueue);
    }
    a.sensorQueue = nullptr;
    a.tiltSensor = nullptr;
    a.sensorManager = nullptr;
}

void drainTiltSensorEvents(MobileApp& a) {
    if (!a.sensorQueue) {
        return;
    }
    ASensorEvent events[16];
    ssize_t count = 0;
    const float alpha = a.tiltSensorUsingRawAccel ? 0.22f : 0.45f;
    while ((count = ASensorEventQueue_getEvents(a.sensorQueue, events, 16)) > 0) {
        if (!a.tiltSensorEnabled) {
            continue;
        }
        for (ssize_t i = 0; i < count; i++) {
            // Android sensors measure upward reaction force (-gravity); negate for world down.
            float dx = -events[i].vector.x;
            float dy = -events[i].vector.y;
            float dz = -events[i].vector.z;
            float mag = sqrtf(dx * dx + dy * dy + dz * dz);
            if (mag < 0.5f) {
                continue;
            }
            dx /= mag;
            dy /= mag;
            dz /= mag;
            if (!a.hasGravity) {
                a.filtDownX = dx;
                a.filtDownY = dy;
                a.filtDownZ = dz;
                a.hasGravity = true;
            } else {
                a.filtDownX += alpha * (dx - a.filtDownX);
                a.filtDownY += alpha * (dy - a.filtDownY);
                a.filtDownZ += alpha * (dz - a.filtDownZ);
                float fmag = sqrtf(a.filtDownX * a.filtDownX + a.filtDownY * a.filtDownY + a.filtDownZ * a.filtDownZ);
                if (fmag > 0.001f) {
                    a.filtDownX /= fmag;
                    a.filtDownY /= fmag;
                    a.filtDownZ /= fmag;
                }
            }
        }
    }
}

void updateTiltSensor(MobileApp& a) {
    bool active = (port_input_is_tilt_active() != 0);
    bool useGyro = mobile_ui::get().settings().gyroTilt;
    bool needHardwareSensor = active && useGyro;
    port_input_set_joystick_tilt((active && !useGyro) ? 1 : 0);
    if (needHardwareSensor != a.tiltSensorEnabled) {
        setTiltSensorEnabled(a, needHardwareSensor);
    }
    if (needHardwareSensor) {
        drainTiltSensorEvents(a);
    }

    if (active && !useGyro) {
        // Virtual analog joystick tilt emulation for Rolling Ball & Manta Ray Surfing.
        float sx = a.pad.stickX;
        float sy = a.pad.stickY;
        float mag = sqrtf(sx * sx + sy * sy);
        if (mag < 0.05f) {
            sx = 0.0f;
            sy = 0.0f;
        } else {
            sx = std::max(-1.0f, std::min(1.0f, sx));
            sy = std::max(-1.0f, std::min(1.0f, sy));
        }

        float neutralPitch = port_input_tilt_neutral_pitch();
        float rDeg = 0.0f;
        float pDeg = 0.0f;
        if (neutralPitch > 10.0f) {
            // Star Ball / Tamakoro: compensate 5 deg game deadzone + linear 20 deg range.
            if (sx != 0.0f) rDeg = (sx > 0.0f ? 1.0f : -1.0f) * 5.0f + sx * 20.0f;
            if (sy != 0.0f) pDeg = -((sy > 0.0f ? 1.0f : -1.0f) * 5.0f + sy * 20.0f);
        } else {
            // Manta Ray Surfing / SurfRay: exceed 0.15x twist deadzone and reach >=0.65x turn check.
            if (sx != 0.0f) rDeg = (sx > 0.0f ? 1.0f : -1.0f) * (9.0f + fabsf(sx) * 41.0f);
            pDeg = -18.0f * sy;
        }

        float p = pDeg * (3.14159265f / 180.0f);
        float r = rDeg * (3.14159265f / 180.0f);
        a.pad.tilted = 1;
        a.pad.downX = cosf(p) * sinf(r);
        a.pad.downY = -cosf(p) * cosf(r);
        a.pad.downZ = -sinf(p);
        return;
    }

    if (!needHardwareSensor || !a.tiltSensorEnabled || !a.sensorQueue || !a.hasGravity) {
        a.pad.tilted = 0;
        a.pad.downX = 0.0f;
        a.pad.downY = -1.0f;
        a.pad.downZ = 0.0f;
        return;
    }

    // Remap device gravity vector to screen coordinates (Right, Up, Out toward face).
    float downR = 0.0f, downU = 0.0f, downO = a.filtDownZ;
    switch (a.displayRotation) {
    case 0:  // ROTATION_0
        downR = a.filtDownX;
        downU = a.filtDownY;
        break;
    case 2:  // ROTATION_180
        downR = -a.filtDownX;
        downU = -a.filtDownY;
        break;
    case 3:  // ROTATION_270 (reverse landscape)
        downR = a.filtDownY;
        downU = -a.filtDownX;
        break;
    case 1:  // ROTATION_90 (standard landscape)
    default:
        downR = -a.filtDownY;
        downU = a.filtDownX;
        break;
    }

    // Map screen (Right, Out, Up) to PortPadState controller down (right, up, forward).
    float cx = downR;
    float cy = downO;
    float cz = downU;

    // Capture the user's comfortable holding pitch on entry to the gyro Galaxy so
    // their resting hand angle becomes neutral (0, -1, 0) without affecting roll steering.
    if (!a.neutralCalibrated) {
        a.calSumY += cy;
        a.calSumZ += cz;
        a.calSamples++;
        if (a.calSamples >= 3) {
            float avgY = a.calSumY / (float)a.calSamples;
            float avgZ = a.calSumZ / (float)a.calSamples;
            float yzLen = sqrtf(avgY * avgY + avgZ * avgZ);
            if (yzLen > 0.25f && avgY <= 0.1f) {
                avgY /= yzLen;
                avgZ /= yzLen;
                a.neutralCos = -avgY;
                a.neutralSin = avgZ;
            } else {
                a.neutralCos = 1.0f;
                a.neutralSin = 0.0f;
            }
            a.neutralCalibrated = true;
        }
    }

    a.outDownX = cx;
    a.outDownY = cy * a.neutralCos - cz * a.neutralSin;
    a.outDownZ = cz * a.neutralCos + cy * a.neutralSin;

    a.pad.tilted = 1;
    a.pad.downX = a.outDownX;
    a.pad.downY = a.outDownY;
    a.pad.downZ = a.outDownZ;
}

void syncMergedPad(MobileApp& a) {
    a.pad.connected = 1;
    if (fabsf(a.gamepadStickX) > fabsf(a.touchPad.stickX) ||
        fabsf(a.gamepadStickY) > fabsf(a.touchPad.stickY)) {
        a.pad.stickX = a.gamepadStickX;
        a.pad.stickY = a.gamepadStickY;
    } else {
        a.pad.stickX = a.touchPad.stickX;
        a.pad.stickY = a.touchPad.stickY;
    }

    uint32_t rawButtons = a.touchPad.buttons | a.gamepadKeyButtons | a.gamepadAxisButtons;
    uint32_t nonCamButtons = rawButtons & ~(0x0001u | 0x0002u);

    // Right Stick Vertical: Up for First-Person, Down for Center Camera & Exit FP (Camera mode only)
    if (mobile_ui::get().settings().padRightStickMode == 1) {
        if (a.gamepadRightStickY < -0.45f) {
            nonCamButtons |= 0x0008; // WPAD_BUTTON_UP
        } else if (a.gamepadRightStickY > 0.45f) {
            nonCamButtons |= (0x4000 | 0x0004); // WPAD_BUTTON_C | WPAD_BUTTON_DOWN
        }
    }

    a.pad.buttons = nonCamButtons | a.gamepadCameraPulsedButtons;

    a.pad.pointerX = a.touchPad.pointerX;
    a.pad.pointerY = a.touchPad.pointerY;
    a.pad.pointerValid = a.touchPad.pointerValid;
    a.pad.pointerDist = a.touchPad.pointerDist;
}

void updateRightStickPointer(MobileApp& a, int64_t nowNs) {
    if (a.lastPointerTickNs == 0) {
        a.lastPointerTickNs = nowNs;
        return;
    }
    float dt = (float)(nowNs - a.lastPointerTickNs) * 1e-9f;
    a.lastPointerTickNs = nowNs;
    if (dt <= 0.0f) {
        return;
    }
    if (dt > 0.05f) {
        dt = 0.05f;
    }
    if (mobile_ui::get().settings().padRightStickMode != 0 || mobile_ui::get().isSettingsOpen()) {
        return;
    }

    float rx = a.gamepadRightStickX;
    float ry = a.gamepadRightStickY;
    float mag = sqrtf(rx * rx + ry * ry);
    // Deadzone is already applied by recomputeGamepadFromBindings() using s.padRightDeadzone.
    if (mag <= 0.001f) {
        return;
    }

    float clampedMag = std::min(1.0f, mag);
    float norm = clampedMag;
    float curved = norm * (0.45f + 0.55f * norm);
    float dirX = rx / mag;
    float dirY = ry / mag;

    // Scale vertical speed by the active HUD aspect ratio for uniform visual motion.
    float sens = std::max(0.5f, std::min(3.0f, mobile_ui::get().settings().rightStickSensitivity));
    float hudAspect = port_is_4x3_aspect() ? (4.0f / 3.0f) : (16.0f / 9.0f);
    constexpr float kBaseSpeedX = 3.40f;
    float speedX = kBaseSpeedX * sens;
    float speedY = kBaseSpeedX * hudAspect * sens;
    float maxPtrX = 1.0f;
    if (mobile_ui::get().settings().aspectMode == 2) {
        float dispAspect = port_get_display_aspect();
        if (dispAspect > hudAspect + 0.01f) {
            maxPtrX = dispAspect / hudAspect;
        }
    }
    a.touchPad.pointerX = std::max(-maxPtrX, std::min(maxPtrX, a.touchPad.pointerX + dirX * curved * speedX * dt));
    a.touchPad.pointerY = std::max(-1.0f, std::min(1.0f, a.touchPad.pointerY + dirY * curved * speedY * dt));
    a.touchPad.pointerValid = 1;
    a.touchPad.pointerDist = 2.0f;
    mobile_ui::get().setPointer(a.touchPad.pointerX, a.touchPad.pointerY, maxPtrX);
}

namespace {
uint32_t padAxisBit(int32_t bindCode) {
    if (bindCode >= -14 && bindCode <= -1) {
        return 1u << (uint32_t)(-bindCode - 1);
    }
    return 0u;
}

bool padHasHeldKey(const MobileApp& a, int32_t keyCode) {
    for (int i = 0; i < a.heldPadKeyCount; i++) {
        if (a.heldPadKeys[i] == keyCode) return true;
    }
    return false;
}

void padSetHeldKey(MobileApp& a, int32_t keyCode, bool down) {
    for (int i = 0; i < a.heldPadKeyCount; i++) {
        if (a.heldPadKeys[i] == keyCode) {
            if (!down) {
                a.heldPadKeys[i] = a.heldPadKeys[--a.heldPadKeyCount];
            }
            return;
        }
    }
    if (down && a.heldPadKeyCount < 32) {
        a.heldPadKeys[a.heldPadKeyCount++] = keyCode;
    }
}

bool padIsCodeExplicitlyBound(const mobile_ui::Settings& s, int32_t code) {
    for (int act = 0; act < mobile_ui::kPadActionCount; act++) {
        for (int sl = 0; sl < mobile_ui::kPadBindSlots; sl++) {
            if (s.padBindings[act][sl] == code) return true;
        }
    }
    return false;
}

bool padIsCodeActive(const MobileApp& a, const mobile_ui::Settings& s, int32_t code) {
    if (code == mobile_ui::PAD_BIND_NONE) return false;
    if (code > 0) {
        if (padHasHeldKey(a, code)) return true;
        // Seamless trigger & D-pad compatibility unless the counterpart is explicitly mapped elsewhere.
        if (code == AKEYCODE_BUTTON_L2 && (a.heldPadAxisBits & padAxisBit(mobile_ui::PAD_BIND_L2_ANALOG)) &&
            !padIsCodeExplicitlyBound(s, mobile_ui::PAD_BIND_L2_ANALOG)) return true;
        if (code == AKEYCODE_BUTTON_R2 && (a.heldPadAxisBits & padAxisBit(mobile_ui::PAD_BIND_R2_ANALOG)) &&
            !padIsCodeExplicitlyBound(s, mobile_ui::PAD_BIND_R2_ANALOG)) return true;
        return false;
    }
    if (a.heldPadAxisBits & padAxisBit(code)) return true;
    if (code == mobile_ui::PAD_BIND_L2_ANALOG && padHasHeldKey(a, AKEYCODE_BUTTON_L2) &&
        !padIsCodeExplicitlyBound(s, AKEYCODE_BUTTON_L2)) return true;
    if (code == mobile_ui::PAD_BIND_R2_ANALOG && padHasHeldKey(a, AKEYCODE_BUTTON_R2) &&
        !padIsCodeExplicitlyBound(s, AKEYCODE_BUTTON_R2)) return true;
    if (code == mobile_ui::PAD_BIND_HAT_DOWN && padHasHeldKey(a, AKEYCODE_DPAD_DOWN) &&
        !padIsCodeExplicitlyBound(s, AKEYCODE_DPAD_DOWN)) return true;
    if (code == mobile_ui::PAD_BIND_HAT_UP && padHasHeldKey(a, AKEYCODE_DPAD_UP) &&
        !padIsCodeExplicitlyBound(s, AKEYCODE_DPAD_UP)) return true;
    if (code == mobile_ui::PAD_BIND_HAT_LEFT && padHasHeldKey(a, AKEYCODE_DPAD_LEFT) &&
        !padIsCodeExplicitlyBound(s, AKEYCODE_DPAD_LEFT)) return true;
    if (code == mobile_ui::PAD_BIND_HAT_RIGHT && padHasHeldKey(a, AKEYCODE_DPAD_RIGHT) &&
        !padIsCodeExplicitlyBound(s, AKEYCODE_DPAD_RIGHT)) return true;
    return false;
}

void applyRadialDeadzone(float x, float y, float dz, float& ox, float& oy) {
    float mag = sqrtf(x * x + y * y);
    if (mag <= dz || mag < 1e-5f) {
        ox = 0.0f;
        oy = 0.0f;
        return;
    }
    float clamped = std::min(1.0f, mag);
    float scaled = (clamped - dz) / std::max(0.05f, 1.0f - dz);
    ox = (x / mag) * scaled;
    oy = (y / mag) * scaled;
}

void recomputeGamepadFromBindings(MobileApp& a) {
    const auto& s = mobile_ui::get().settings();

    // Sticks (with Swap L/R, per-stick radial deadzone, and right-stick inversion)
    float lx = s.padSwapSticks ? a.rawRightStickX : a.rawLeftStickX;
    float ly = s.padSwapSticks ? a.rawRightStickY : a.rawLeftStickY;
    float rx = s.padSwapSticks ? a.rawLeftStickX  : a.rawRightStickX;
    float ry = s.padSwapSticks ? a.rawLeftStickY  : a.rawRightStickY;

    float dlx = 0.0f, dly = 0.0f, drx = 0.0f, dry = 0.0f;
    applyRadialDeadzone(lx, ly, s.padLeftDeadzone, dlx, dly);
    applyRadialDeadzone(rx, ry, s.padRightDeadzone, drx, dry);
    if (s.padInvertRightX) drx = -drx;
    if (s.padInvertRightY) dry = -dry;

    if (mobile_ui::get().isControllerMappingOpen()) {
        a.gamepadStickX = 0.0f;
        a.gamepadStickY = 0.0f;
        a.gamepadRightStickX = 0.0f;
        a.gamepadRightStickY = 0.0f;
        a.gamepadKeyButtons = 0;
        a.gamepadAxisButtons = 0;
        a.gamepadCameraPulsedButtons = 0;
        a.camRepeatLeft = 0;
        a.camRepeatRight = 0;
        return;
    }

    a.gamepadStickX = dlx;
    a.gamepadStickY = -dly;
    a.gamepadRightStickX = drx;
    a.gamepadRightStickY = dry;

    auto isActionHeld = [&](int act) -> bool {
        for (int sl = 0; sl < mobile_ui::kPadBindSlots; sl++) {
            if (padIsCodeActive(a, s, s.padBindings[act][sl])) return true;
        }
        return false;
    };

    uint32_t btns = 0;
    if (isActionHeld(mobile_ui::PAD_ACT_JUMP))         btns |= 0x0800u;
    if (isActionHeld(mobile_ui::PAD_ACT_SHOOT))        btns |= 0x0400u;
    if (isActionHeld(mobile_ui::PAD_ACT_SPIN) ||
        isActionHeld(mobile_ui::PAD_ACT_SPIN_ALT))     btns |= 0x0020u;
    if (isActionHeld(mobile_ui::PAD_ACT_CROUCH))       btns |= 0x2000u;
    if (isActionHeld(mobile_ui::PAD_ACT_CENTER_CAM))   btns |= (0x4000u | 0x0004u);
    if (isActionHeld(mobile_ui::PAD_ACT_FIRST_PERSON)) btns |= 0x0008u;
    if (isActionHeld(mobile_ui::PAD_ACT_CAM_LEFT))     btns |= 0x0001u;
    if (isActionHeld(mobile_ui::PAD_ACT_CAM_RIGHT))    btns |= 0x0002u;
    if (isActionHeld(mobile_ui::PAD_ACT_PAUSE))        btns |= 0x0010u;
    if (isActionHeld(mobile_ui::PAD_ACT_MAP))          btns |= 0x1000u;

    bool recenterHeld = isActionHeld(mobile_ui::PAD_ACT_RECENTER_PTR);
    if (recenterHeld && !a.prevPadRecenterHeld) {
        a.touchPad.pointerX = 0.0f;
        a.touchPad.pointerY = 0.0f;
        a.touchPad.pointerValid = 1;
        mobile_ui::get().setPointer(0.0f, 0.0f);
    }
    a.prevPadRecenterHeld = recenterHeld;

    bool settingsHeld = isActionHeld(mobile_ui::PAD_ACT_OPEN_SETTINGS);
    if (settingsHeld && !a.prevPadSettingsHeld) {
        if (mobile_ui::get().isSettingsOpen()) mobile_ui::get().closeSettings(true);
        else mobile_ui::get().openSettings();
        mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
    }
    a.prevPadSettingsHeld = settingsHeld;

    a.gamepadKeyButtons = btns;
    a.gamepadAxisButtons = 0;

    uint32_t rawCam = a.touchPad.buttons | a.gamepadKeyButtons;
    bool rightStickCam = (s.padRightStickMode == 1);
    bool wantLeft = (rawCam & 0x0001u) != 0 || (rightStickCam && a.gamepadRightStickX < -0.35f);
    bool wantRight = (rawCam & 0x0002u) != 0 || (rightStickCam && a.gamepadRightStickX > 0.35f);
    if (wantLeft && a.camRepeatLeft == 0) a.gamepadCameraPulsedButtons |= 0x0001;
    else if (!wantLeft) { a.gamepadCameraPulsedButtons &= ~0x0001; a.camRepeatLeft = 0; }
    if (wantRight && a.camRepeatRight == 0) a.gamepadCameraPulsedButtons |= 0x0002;
    else if (!wantRight) { a.gamepadCameraPulsedButtons &= ~0x0002; a.camRepeatRight = 0; }
}
}  // namespace

static std::atomic<int> sHasController{0};
static std::atomic<int> sWindowLeftPx{0};
static std::atomic<int> sWindowWidthPx{0};
static std::atomic<int64_t> sLastDevicePollNs{0};

int32_t onInput(android_app* app, AInputEvent* event) {
    MobileApp* a = (MobileApp*)app->userData;
    if (!a) return 0;

    int32_t eventType = AInputEvent_getType(event);
    if (eventType == AINPUT_EVENT_TYPE_MOTION) {
        int32_t source = AInputEvent_getSource(event);
        bool isPointer = (source & AINPUT_SOURCE_CLASS_POINTER) != 0;

        // Physical gamepad analog sticks, D-Pad hat axes, and analog triggers
        if (!isPointer) {
            int32_t devId = AInputEvent_getDeviceId(event);
            if ((source & AINPUT_SOURCE_GAMEPAD) == AINPUT_SOURCE_GAMEPAD ||
                (source & AINPUT_SOURCE_JOYSTICK) == AINPUT_SOURCE_JOYSTICK) {
                sHasController.store(1, std::memory_order_relaxed);
                mobile_haptics::setLastGamepadDeviceId(devId);
            }
            float stickX = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_X, 0);
            float stickY = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_Y, 0);
            a->rawLeftStickX = stickX;
            a->rawLeftStickY = stickY;

            if (devId != a->lastGamepadDeviceId) {
                a->lastGamepadDeviceId = devId;
                a->gamepadHasRxRy = false;
                a->gamepadZIsTrigger = false;
                a->gamepadSawCenterZ = false;
            }

            // Right Stick Control (Star Pointer, Camera, or Off)
            float valZ  = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_Z, 0);
            float valRz = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_RZ, 0);
            float valRx = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_RX, 0);
            float valRy = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_RY, 0);
            float rawLTrig = std::max(
                AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_LTRIGGER, 0),
                AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_BRAKE, 0));
            float rawRTrig = std::max(
                AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_RTRIGGER, 0),
                AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_GAS, 0));

            bool rxMirrorsTrigger = (rawLTrig > 0.05f && fabsf(valRx - rawLTrig) < 0.02f) ||
                                    (rawRTrig > 0.05f && fabsf(valRy - rawRTrig) < 0.02f);
            if (!rxMirrorsTrigger && (fabsf(valRx) > 0.12f || fabsf(valRy) > 0.12f)) {
                a->gamepadHasRxRy = true;
            }
            if (rawLTrig > 0.02f || rawRTrig > 0.02f || (fabsf(valZ) < 0.35f && fabsf(valRz) < 0.35f)) {
                a->gamepadSawCenterZ = true;
            }
            if (!a->gamepadSawCenterZ && (valZ <= -0.90f && valRz <= -0.90f)) {
                a->gamepadZIsTrigger = true;
            }

            // Legacy HID controllers map Right Stick to RX/RY and rest L2/R2 on Z/RZ at -1.0f.
            bool zIsTrigger = a->gamepadZIsTrigger || (a->gamepadHasRxRy && (valZ < -0.5f || valRz < -0.5f));

            float rightX = 0.0f;
            float rightY = 0.0f;
            if (!zIsTrigger && (fabsf(valZ) > 0.03f || fabsf(valRz) > 0.03f)) {
                rightX = valZ;
                rightY = valRz;
            } else if (!rxMirrorsTrigger && (fabsf(valRx) > 0.03f || fabsf(valRy) > 0.03f)) {
                rightX = valRx;
                rightY = valRy;
            }
            a->rawRightStickX = rightX;
            a->rawRightStickY = rightY;

            // Analog Triggers
            float lTrig = std::max(
                rawLTrig,
                (zIsTrigger && valZ > -0.9f) ? ((valZ + 1.0f) * 0.5f) : 0.0f
            );
            float rTrig = std::max(
                rawRTrig,
                (zIsTrigger && valRz > -0.9f) ? ((valRz + 1.0f) * 0.5f) : 0.0f
            );
            a->rawLTrigVal = lTrig;
            a->rawRTrigVal = rTrig;

            const auto& s = mobile_ui::get().settings();
            float trigThr = s.padTriggerThreshold;
            float hatX = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_HAT_X, 0);
            float hatY = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_HAT_Y, 0);

            uint32_t axisBits = 0;
            if (hatX < -0.45f) axisBits |= padAxisBit(mobile_ui::PAD_BIND_HAT_LEFT);
            if (hatX >  0.45f) axisBits |= padAxisBit(mobile_ui::PAD_BIND_HAT_RIGHT);
            if (hatY < -0.45f) axisBits |= padAxisBit(mobile_ui::PAD_BIND_HAT_UP);
            if (hatY >  0.45f) axisBits |= padAxisBit(mobile_ui::PAD_BIND_HAT_DOWN);
            if (lTrig > trigThr) axisBits |= padAxisBit(mobile_ui::PAD_BIND_L2_ANALOG);
            if (rTrig > trigThr) axisBits |= padAxisBit(mobile_ui::PAD_BIND_R2_ANALOG);
            if (stickX < -0.55f) axisBits |= padAxisBit(mobile_ui::PAD_BIND_LS_LEFT);
            if (stickX >  0.55f) axisBits |= padAxisBit(mobile_ui::PAD_BIND_LS_RIGHT);
            if (stickY < -0.55f) axisBits |= padAxisBit(mobile_ui::PAD_BIND_LS_UP);
            if (stickY >  0.55f) axisBits |= padAxisBit(mobile_ui::PAD_BIND_LS_DOWN);
            if (rightX < -0.55f) axisBits |= padAxisBit(mobile_ui::PAD_BIND_RS_LEFT);
            if (rightX >  0.55f) axisBits |= padAxisBit(mobile_ui::PAD_BIND_RS_RIGHT);
            if (rightY < -0.55f) axisBits |= padAxisBit(mobile_ui::PAD_BIND_RS_UP);
            if (rightY >  0.55f) axisBits |= padAxisBit(mobile_ui::PAD_BIND_RS_DOWN);
            a->heldPadAxisBits = axisBits;

            // Axis bind capture (edge-triggered so resting axes don't immediately capture)
            uint32_t capBits = 0;
            if (hatX < -0.50f) capBits |= padAxisBit(mobile_ui::PAD_BIND_HAT_LEFT);
            if (hatX >  0.50f) capBits |= padAxisBit(mobile_ui::PAD_BIND_HAT_RIGHT);
            if (hatY < -0.50f) capBits |= padAxisBit(mobile_ui::PAD_BIND_HAT_UP);
            if (hatY >  0.50f) capBits |= padAxisBit(mobile_ui::PAD_BIND_HAT_DOWN);
            if (lTrig > 0.50f) capBits |= padAxisBit(mobile_ui::PAD_BIND_L2_ANALOG);
            if (rTrig > 0.50f) capBits |= padAxisBit(mobile_ui::PAD_BIND_R2_ANALOG);
            if (stickX < -0.70f) capBits |= padAxisBit(mobile_ui::PAD_BIND_LS_LEFT);
            if (stickX >  0.70f) capBits |= padAxisBit(mobile_ui::PAD_BIND_LS_RIGHT);
            if (stickY < -0.70f) capBits |= padAxisBit(mobile_ui::PAD_BIND_LS_UP);
            if (stickY >  0.70f) capBits |= padAxisBit(mobile_ui::PAD_BIND_LS_DOWN);
            if (rightX < -0.70f) capBits |= padAxisBit(mobile_ui::PAD_BIND_RS_LEFT);
            if (rightX >  0.70f) capBits |= padAxisBit(mobile_ui::PAD_BIND_RS_RIGHT);
            if (rightY < -0.70f) capBits |= padAxisBit(mobile_ui::PAD_BIND_RS_UP);
            if (rightY >  0.70f) capBits |= padAxisBit(mobile_ui::PAD_BIND_RS_DOWN);
            uint32_t newlyAxis = capBits & ~a->prevCaptureAxisBits;
            a->prevCaptureAxisBits = capBits;

            if (mobile_ui::get().isListeningForBind()) {
                if (newlyAxis != 0) {
                    for (int32_t code = -1; code >= -14; code--) {
                        if (newlyAxis & padAxisBit(code)) {
                            mobile_ui::get().handleBindCaptureAxis(code);
                            break;
                        }
                    }
                }
                return 1;
            }
            if (mobile_ui::get().isControllerMappingOpen() && newlyAxis != 0) {
                for (int32_t code = -1; code >= -14; code--) {
                    if (newlyAxis & padAxisBit(code)) {
                        char lbl[32];
                        mobile_ui::padBindName(code, lbl, sizeof(lbl));
                        mobile_ui::get().notifyGamepadInputLabel(lbl);
                        break;
                    }
                }
            }

            recomputeGamepadFromBindings(*a);
            syncMergedPad(*a);
            port_input_set(0, &a->pad);
            return 1;
        }

        updateViewport(*a);
        int ptrX = a->vpX, ptrY = a->vpY, ptrW = a->vpW, ptrH = a->vpH;
        if (mobile_ui::get().settings().aspectMode == 2) {
            float hudAspect = port_is_4x3_aspect() ? (4.0f / 3.0f) : (16.0f / 9.0f);
            float effAspect = (a->targetReady && a->efbTarget.height > 0)
                                  ? ((float)a->efbTarget.width / (float)a->efbTarget.height)
                                  : ((a->screenHeight > 0) ? ((float)a->screenWidth / (float)a->screenHeight) : hudAspect);
            if (effAspect > hudAspect + 0.01f) {
                ptrW = (int)lroundf((float)a->vpW * (hudAspect / effAspect));
                ptrX = a->vpX + (a->vpW - ptrW) / 2;
            }
        }
        if (mobile_ui::get().handleInput(event, a->touchPad,
                                         a->screenWidth, a->screenHeight,
                                         ptrX, ptrY, ptrW, ptrH)) {
            syncMergedPad(*a);
            port_input_set(0, &a->pad);
            return 1;
        }
        return 0;
    } else if (eventType == AINPUT_EVENT_TYPE_KEY) {
        int32_t keyCode = AKeyEvent_getKeyCode(event);
        // Do not intercept system volume keys: let Android OS adjust system volume normally
        if (keyCode == AKEYCODE_VOLUME_UP || keyCode == AKEYCODE_VOLUME_DOWN || keyCode == AKEYCODE_VOLUME_MUTE) {
            return 0;
        }

        int32_t keyAction = AKeyEvent_getAction(event);
        int32_t keySource = AInputEvent_getSource(event);
        if ((keySource & AINPUT_SOURCE_GAMEPAD) == AINPUT_SOURCE_GAMEPAD ||
            (keyCode >= AKEYCODE_BUTTON_A && keyCode <= AKEYCODE_BUTTON_MODE)) {
            sHasController.store(1, std::memory_order_relaxed);
            mobile_haptics::setLastGamepadDeviceId(AInputEvent_getDeviceId(event));
        }
        bool down = (keyAction == AKEY_EVENT_ACTION_DOWN);
        int32_t repeat = AKeyEvent_getRepeatCount(event);

        // Live bind capture intercepts any button/key before normal mapping runs.
        if (mobile_ui::get().isListeningForBind()) {
            if (down && repeat == 0) {
                mobile_ui::get().handleBindCaptureKey(keyCode);
            }
            return 1;
        }

        if (keyCode == AKEYCODE_BACK) {
            // Never let the Android Back button or edge gesture finish/exit the game activity.
            if (down && repeat == 0) {
                if (mobile_ui::get().handleBackButton()) {
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                }
            }
            return 1;
        }

        padSetHeldKey(*a, keyCode, down);
        if (mobile_ui::get().isControllerMappingOpen()) {
            if (down && repeat == 0) {
                char lbl[32];
                mobile_ui::padBindName(keyCode, lbl, sizeof(lbl));
                mobile_ui::get().notifyGamepadInputLabel(lbl);
            }
            recomputeGamepadFromBindings(*a);
            syncMergedPad(*a);
            port_input_set(0, &a->pad);
            return 1;
        }

        bool isBound = padIsCodeExplicitlyBound(mobile_ui::get().settings(), keyCode) ||
                       keyCode == AKEYCODE_BUTTON_L2 || keyCode == AKEYCODE_BUTTON_R2 ||
                       keyCode == AKEYCODE_DPAD_UP || keyCode == AKEYCODE_DPAD_DOWN ||
                       keyCode == AKEYCODE_DPAD_LEFT || keyCode == AKEYCODE_DPAD_RIGHT;
        if (!isBound) {
            return 0;
        }

        recomputeGamepadFromBindings(*a);
        syncMergedPad(*a);
        port_input_set(0, &a->pad);
        return 1;
    }

    return 0;
}

static std::atomic<int> sPendingOpenFromPause{-1};
static std::atomic<int> sSettingsOpenAtomic{0};

extern "C" void port_open_settings_from_pause(int openWarp) {
    sPendingOpenFromPause.store(openWarp ? 1 : 0, std::memory_order_release);
}

extern "C" int port_is_settings_open(void) {
    return sSettingsOpenAtomic.load(std::memory_order_relaxed);
}

extern "C" int port_has_controller(void) {
    return sHasController.load(std::memory_order_relaxed);
}

extern "C" int port_get_window_left_px(void) {
    return sWindowLeftPx.load(std::memory_order_relaxed);
}

extern "C" int port_get_window_width_px(void) {
    return sWindowWidthPx.load(std::memory_order_relaxed);
}

static void pollPlatformDevices(ANativeActivity* activity) {
    if (!activity || !activity->vm || !activity->clazz) return;
    JNIEnv* env = nullptr;
    bool attached = false;
    if (activity->vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK) {
        if (activity->vm->AttachCurrentThread(&env, nullptr) == JNI_OK) {
            attached = true;
        }
    }
    if (!env) return;

    jclass actClass = env->GetObjectClass(activity->clazz);
    jmethodID getClassLoaderMethod = env->GetMethodID(actClass, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jobject classLoader = env->CallObjectMethod(activity->clazz, getClassLoaderMethod);

    jclass clClass = env->FindClass("java/lang/ClassLoader");
    jmethodID loadClassMethod = env->GetMethodID(clClass, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    jstring clsName = env->NewStringUTF("com.galaxy.installer.AppInstaller");
    jclass appInstallerClass = (jclass)env->CallObjectMethod(classLoader, loadClassMethod, clsName);

    if (env->ExceptionCheck() || !appInstallerClass) {
        env->ExceptionClear();
    } else {
        jmethodID hasPadMethod = env->GetStaticMethodID(appInstallerClass, "hasGamepadConnected", "(Landroid/app/Activity;)Z");
        if (hasPadMethod) {
            jboolean connected = env->CallStaticBooleanMethod(appInstallerClass, hasPadMethod, activity->clazz);
            if (!env->ExceptionCheck()) {
                sHasController.store(connected ? 1 : 0, std::memory_order_relaxed);
            } else {
                env->ExceptionClear();
            }
        } else {
            env->ExceptionClear();
        }

        jmethodID leftMethod = env->GetStaticMethodID(appInstallerClass, "getContentLeftOffset", "(Landroid/app/Activity;)I");
        if (leftMethod) {
            jint leftPx = env->CallStaticIntMethod(appInstallerClass, leftMethod, activity->clazz);
            if (!env->ExceptionCheck()) {
                sWindowLeftPx.store((int)leftPx, std::memory_order_relaxed);
            } else {
                env->ExceptionClear();
            }
        } else {
            env->ExceptionClear();
        }

        jmethodID widthMethod = env->GetStaticMethodID(appInstallerClass, "getContentWidthPx", "(Landroid/app/Activity;)I");
        if (widthMethod) {
            jint widthPx = env->CallStaticIntMethod(appInstallerClass, widthMethod, activity->clazz);
            if (!env->ExceptionCheck()) {
                sWindowWidthPx.store((int)widthPx, std::memory_order_relaxed);
            } else {
                env->ExceptionClear();
            }
        } else {
            env->ExceptionClear();
        }
        env->DeleteLocalRef(appInstallerClass);
    }

    env->DeleteLocalRef(clsName);
    env->DeleteLocalRef(clClass);
    env->DeleteLocalRef(classLoader);
    env->DeleteLocalRef(actClass);

    if (attached) {
        activity->vm->DetachCurrentThread();
    }

    mobile_haptics::refreshDevices();
}

void syncPausedState(MobileApp& a) {
    bool shouldPause = a.appPaused || !a.windowReady;
    port_set_paused(shouldPause ? 1 : 0);
    port_audio_set_paused(shouldPause ? 1 : 0);
}

void clearHeldInputs(MobileApp& a) {
    a.touchPad.buttons = 0;
    a.touchPad.stickX = 0.0f;
    a.touchPad.stickY = 0.0f;
    a.gamepadKeyButtons = 0;
    a.gamepadAxisButtons = 0;
    a.heldPadKeyCount = 0;
    a.heldPadAxisBits = 0;
    a.prevCaptureAxisBits = 0;
    a.prevPadRecenterHeld = false;
    a.prevPadSettingsHeld = false;
    a.rawLeftStickX = 0.0f;
    a.rawLeftStickY = 0.0f;
    a.rawRightStickX = 0.0f;
    a.rawRightStickY = 0.0f;
    a.rawLTrigVal = 0.0f;
    a.rawRTrigVal = 0.0f;
    a.gamepadCameraPulsedButtons = 0;
    a.gamepadStickX = 0.0f;
    a.gamepadStickY = 0.0f;
    a.gamepadRightStickX = 0.0f;
    a.gamepadRightStickY = 0.0f;
    a.camRepeatLeft = 0;
    a.camRepeatRight = 0;
    syncMergedPad(a);
    port_input_set(0, &a.pad);
}

void onAppCmd(android_app* app, int32_t cmd) {
    MobileApp* a = (MobileApp*)app->userData;
    if (!a) return;

    switch (cmd) {
    case APP_CMD_INIT_WINDOW:
        LOGI("APP_CMD_INIT_WINDOW");
        if (a->surface != EGL_NO_SURFACE) {
            destroySurface(*a);
        }
        port_set_camera_cutout(mobile_ui::get().settings().showCameraCutout ? 1 : 0);
        if (a->android && a->android->activity) {
            pollPlatformDevices(a->android->activity);
            sLastDevicePollNs.store(port_host_time_ns(), std::memory_order_relaxed);
        }
        initEgl(*a);
        createSurface(*a);
        syncPausedState(*a);
        break;
    case APP_CMD_TERM_WINDOW:
        LOGI("APP_CMD_TERM_WINDOW");
        setTiltSensorEnabled(*a, false);
        port_skip_set_touch_held(0);
        mobile_haptics::updateRumble(0.0f);
        destroySurface(*a);
        syncPausedState(*a);
        break;
    case APP_CMD_WINDOW_RESIZED:
    case APP_CMD_CONFIG_CHANGED:
        LOGI("APP_CMD_WINDOW_RESIZED / CONFIG_CHANGED");
        if (a->tiltSensorEnabled) {
            a->displayRotation = queryDisplayRotation(a->android);
        }
        if (a->android && a->android->activity) {
            pollPlatformDevices(a->android->activity);
            sLastDevicePollNs.store(port_host_time_ns(), std::memory_order_relaxed);
        }
        if (a->surface != EGL_NO_SURFACE && a->android && a->android->window) {
            int winW = ANativeWindow_getWidth(a->android->window);
            int winH = ANativeWindow_getHeight(a->android->window);
            if (winW > 0 && winH > 0 && (winW != a->screenWidth || winH != a->screenHeight)) {
                destroySurface(*a);
                createSurface(*a);
                syncPausedState(*a);
            }
        }
        break;
    case APP_CMD_RESUME:
        LOGI("APP_CMD_RESUME");
        a->appPaused = false;
        mobile_ui::get().invalidateStatusCache();
        if (!a->dataRoot.empty()) {
            port_mods_set_root(a->dataRoot.c_str());
        } else {
            port_mods_set_root("/sdcard/GalaxyData");
        }
        if (a->tiltSensorEnabled) {
            a->displayRotation = queryDisplayRotation(a->android);
        }
        port_set_camera_cutout(mobile_ui::get().settings().showCameraCutout ? 1 : 0);
        if (a->android && a->android->activity) {
            pollPlatformDevices(a->android->activity);
            sLastDevicePollNs.store(port_host_time_ns(), std::memory_order_relaxed);
        }
        if (!a->gameBooted && a->dataRoot.empty()) {
            std::string ext = (a->android && a->android->activity && a->android->activity->externalDataPath) ? a->android->activity->externalDataPath : "/sdcard/Android/data/com.galaxy.mobile/files";
            a->dataRoot = findGameData(ext);
        }
        syncPausedState(*a);
        break;
    case APP_CMD_PAUSE:
    case APP_CMD_STOP:
        LOGI("%s", (cmd == APP_CMD_STOP) ? "APP_CMD_STOP" : "APP_CMD_PAUSE");
        a->appPaused = true;
        setTiltSensorEnabled(*a, false);
        mobile_haptics::updateRumble(0.0f);
        clearHeldInputs(*a);
        syncPausedState(*a);
        break;
    case APP_CMD_LOW_MEMORY:
        LOGI("APP_CMD_LOW_MEMORY");
        break;
    case APP_CMD_DESTROY:
        LOGI("APP_CMD_DESTROY");
        a->appPaused = true;
        port_set_paused(1);
        port_audio_set_paused(1);
        mobile_haptics::updateRumble(0.0f);
        destroyTiltSensor(*a);
        destroySurface(*a);
        break;
    default:
        break;
    }
}

}  // namespace

extern "C" void port_updater_init(void);

extern "C" __attribute__((visibility("default"))) void port_android_main(struct android_app* app, uintptr_t windowBase, size_t windowSize) {
    LOGI("==================================================");
    LOGI("GalaxyMobile: Native flat-screen mobile initialized");
    LOGI("==================================================");

    MobileApp& a = gMobile;
    a.android = app;
    app->userData = &a;
    app->onAppCmd = onAppCmd;
    app->onInputEvent = onInput;

    port_mem_set_reserved_window(windowBase, windowSize);

    a.touchPad.connected = 1;
    a.touchPad.pointerValid = 1;
    a.touchPad.pointerDist = 2.0f;
    a.pad.connected = 1;
    a.pad.pointerValid = 1;
    a.pad.pointerDist = 2.0f;
    port_input_set(0, &a.pad);

    std::string internalPath = (app && app->activity && app->activity->internalDataPath) ? app->activity->internalDataPath : "";
    std::string externalPath = (app && app->activity && app->activity->externalDataPath) ? app->activity->externalDataPath : "";
    bool isPlus = (internalPath.find("plus") != std::string::npos) || (externalPath.find("plus") != std::string::npos);

    if (!isPlus && app && app->activity && app->activity->vm && app->activity->clazz) {
        JNIEnv* env = nullptr;
        if (app->activity->vm->AttachCurrentThread(&env, nullptr) == JNI_OK && env) {
            jclass actClass = env->GetObjectClass(app->activity->clazz);
            if (actClass) {
                jmethodID getPkgName = env->GetMethodID(actClass, "getPackageName", "()Ljava/lang/String;");
                if (getPkgName) {
                    jstring pkgName = (jstring)env->CallObjectMethod(app->activity->clazz, getPkgName);
                    if (pkgName) {
                        const char* str = env->GetStringUTFChars(pkgName, nullptr);
                        if (str) {
                            if (strstr(str, "plus") != nullptr) {
                                isPlus = true;
                            }
                            env->ReleaseStringUTFChars(pkgName, str);
                        }
                        env->DeleteLocalRef(pkgName);
                    }
                }
                env->DeleteLocalRef(actClass);
            }
        }
    }

    mobile_ui::get().setPlusEdition(isPlus);
    mobile_haptics::init(app->activity->vm, app->activity->clazz);
    mobile_perf::init(app->activity->vm, app->activity->clazz);
    port_updater_init();
    port_net_init();
    port_skip_set_hold_seconds(3.0f);
    LOGI("GalaxyMobile edition detected: %s (internalDataPath: %s, externalPath: %s)", isPlus ? "GalaxyMobile+" : "GalaxyMobile (Standard)", internalPath.c_str(), externalPath.c_str());

    std::string ext = app->activity->externalDataPath ? app->activity->externalDataPath : (isPlus ? "/sdcard/Android/data/com.galaxy.mobile.plus/files" : "/sdcard/Android/data/com.galaxy.mobile/files");
    a.saveRoot = internalPath + "/nand";
    mkdir(a.saveRoot.c_str(), 0770);
    mobile_ui::get().setSavePath(a.saveRoot + (isPlus ? "/touch_settings_plus.ini" : "/touch_settings.ini"));
    port_set_game_language(mobile_ui::get().settings().languageIndex);
    port_set_camera_cutout(mobile_ui::get().settings().showCameraCutout ? 1 : 0);
    if (isPlus) {
        port_set_player_character(mobile_ui::get().settings().playerCharacter);
    }

    mkdir(ext.c_str(), 0770);
    std::string logPath = ext + "/petari_mobile_log.txt";
    FILE* testLogF = fopen(logPath.c_str(), "a");
    if (testLogF) {
        fclose(testLogF);
        port_log_file(logPath.c_str());
    } else {
        port_log_file((internalPath + "/petari_mobile_log.txt").c_str());
    }
    gpu::setShaderCachePath((std::string(app->activity->internalDataPath) + "/shaders.bin").c_str());

    // Search for game data files
    a.dataRoot = findGameData(ext);
    if (!a.dataRoot.empty()) {
        port_mods_set_root(a.dataRoot.c_str());
        smg_ui::AssetPack::get().setDataRoot(a.dataRoot);
    } else {
        port_mods_set_root("/sdcard/GalaxyData");
    }
    if (!mobile_ui::get().settings().setupCompleted) {
        mobile_ui::get().openSetupWizard();
    } else if (a.dataRoot.empty()) {
        promptStoragePermissionIfMissing(app->activity);
        mobile_ui::get().openInstallerView(1);
        port_cooker_scan("game");
    }

    bool running = true;
    int nextPollTimeoutMs = 0;
    while (running && !app->destroyRequested) {
        int ident;
        int events;
        int sensorDrains = 0;
        android_poll_source* source = nullptr;
        int timeout = (a.windowReady && !a.appPaused) ? nextPollTimeoutMs : 50;
        nextPollTimeoutMs = 0;

        while ((ident = ALooper_pollOnce(timeout, nullptr, &events, (void**)&source)) >= 0) {
            if (source) {
                source->process(app, source);
            } else if (ident == LOOPER_ID_USER) {
                drainTiltSensorEvents(a);
                if (++sensorDrains >= 8) {
                    break;
                }
            }
            if (app->destroyRequested) {
                running = false;
                break;
            }
            timeout = 0;
        }

        if (!a.windowReady || a.appPaused) {
            continue;
        }

        if (a.android && a.android->window && a.surface != EGL_NO_SURFACE) {
            int winW = ANativeWindow_getWidth(a.android->window);
            int winH = ANativeWindow_getHeight(a.android->window);
            if (winW > 0 && winH > 0 && (winW != a.screenWidth || winH != a.screenHeight)) {
                LOGI("Window dimensions changed (%dx%d -> %dx%d), recreating EGL surface", a.screenWidth, a.screenHeight, winW, winH);
                destroySurface(a);
                createSurface(a);
                if (!a.windowReady) continue;
            }
        }

        // Boot game once window, data, and first-time setup wizard are ready (wait if cooker is actively writing files)
        if (!a.gameBooted && !port_cooker_is_running() && !mobile_ui::get().isSetupOpen()) {
            if (a.dataRoot.empty()) {
                a.dataRoot = findGameData(ext);
            }
            if (!a.dataRoot.empty()) {
                LOGI("Booting game from: %s", a.dataRoot.c_str());
                smg_ui::AssetPack::get().setDataRoot(a.dataRoot);
                a.gameBooted = true;
                mobile_ui::get().closeSettings();
                port_boot(a.dataRoot.c_str(), a.saveRoot.c_str());
            } else {
                static int64_t lastLog = 0;
                int64_t now = port_host_time_ns();
                if (now - lastLog > 3000000000ll) {  // Every 3 seconds
                    lastLog = now;
                    LOGI("Waiting for game files in /sdcard/GalaxyData or %s/game", ext.c_str());
                    // Re-scan in case player pushed files
                    a.dataRoot = findGameData(ext);
                }
            }
        }

        // Camera Auto-Repeat Manager (Fixed 60 Hz cadence regardless of FPS limiter)
        int64_t nowLoopNs = port_host_time_ns();
        int64_t lastPoll = sLastDevicePollNs.load(std::memory_order_relaxed);
        if (lastPoll == 0 || (nowLoopNs - lastPoll) >= 1000000000ll) {
            sLastDevicePollNs.store(nowLoopNs, std::memory_order_relaxed);
            if (app->activity) {
                pollPlatformDevices(app->activity);
            }
        }
        if (a.lastCamTickNs == 0 || (nowLoopNs - a.lastCamTickNs) >= 16666667ll) {
            if (a.lastCamTickNs == 0 || (nowLoopNs - a.lastCamTickNs) > 100000000ll) {
                a.lastCamTickNs = nowLoopNs;
            } else {
                a.lastCamTickNs += 16666667ll;
            }
            uint32_t rawButtons = a.touchPad.buttons | a.gamepadKeyButtons | a.gamepadAxisButtons;
            bool rightStickCam = (mobile_ui::get().settings().padRightStickMode == 1);
            bool wantCamLeft = (rawButtons & 0x0001u) != 0 || (rightStickCam && a.gamepadRightStickX < -0.35f);
            bool wantCamRight = (rawButtons & 0x0002u) != 0 || (rightStickCam && a.gamepadRightStickX > 0.35f);

            uint32_t pulsed = 0;
            if (wantCamLeft) {
                int interval = (fabsf(a.gamepadRightStickX) > 0.70f) ? 9 : 12;
                if (a.camRepeatLeft == 0) {
                    pulsed |= 0x0001;
                } else if (a.camRepeatLeft >= 14) {
                    int cycle = (a.camRepeatLeft - 14) % interval;
                    if (cycle != 0) {
                        pulsed |= 0x0001;
                    }
                } else {
                    pulsed |= 0x0001;
                }
                a.camRepeatLeft++;
            } else {
                a.camRepeatLeft = 0;
            }

            if (wantCamRight) {
                int interval = (fabsf(a.gamepadRightStickX) > 0.70f) ? 9 : 12;
                if (a.camRepeatRight == 0) {
                    pulsed |= 0x0002;
                } else if (a.camRepeatRight >= 14) {
                    int cycle = (a.camRepeatRight - 14) % interval;
                    if (cycle != 0) {
                        pulsed |= 0x0002;
                    }
                } else {
                    pulsed |= 0x0002;
                }
                a.camRepeatRight++;
            } else {
                a.camRepeatRight = 0;
            }
            a.gamepadCameraPulsedButtons = pulsed;
        }

        // Advance direct-tap menu clicks (hover dwell -> A/B pulse -> release)
        {
            int pauseReq = sPendingOpenFromPause.exchange(-1, std::memory_order_acq_rel);
            if (pauseReq == 1) {
                mobile_ui::get().openWarpView();
            } else if (pauseReq == 0) {
                mobile_ui::get().openSettings();
            }
            sSettingsOpenAtomic.store(mobile_ui::get().isSettingsOpen() ? 1 : 0, std::memory_order_relaxed);
        }
        mobile_ui::get().tickMenuTouch(a.touchPad, a.screenWidth, a.screenHeight);

        // Move Star Pointer smoothly from Right Joystick when enabled
        updateRightStickPointer(a, nowLoopNs);

        // Merge touch, gamepad, and tilt/gyro inputs
        syncMergedPad(a);
        updateTiltSensor(a);
        a.pad.accX = 0.0f;
        a.pad.accY = 0.0f;
        port_input_set(0, &a.pad);
        if (port_is_plus_edition() && port_net_is_connected() &&
            port_net_get_mode() == PORT_NET_MODE_COSTAR &&
            port_net_get_role() == PORT_NET_ROLE_CLIENT) {
            port_net_send_costar_state(&a.pad);
        }
        port_net_update();
        mobile_haptics::updateRumble(port_input_rumble(0));
        {
            const auto& ms = mobile_ui::get().settings();
            if (ms.showFpsCounter && (ms.fpsShowCpuUsage || ms.fpsShowGpuUsage || ms.fpsShowCpuTemp || ms.fpsShowGpuTemp || ms.fpsShowBattTemp || ms.fpsShowBattPct)) {
                if (mobile_perf::poll(ms.fpsShowCpuUsage, ms.fpsShowGpuUsage, ms.fpsShowCpuTemp, ms.fpsShowGpuTemp, ms.fpsShowBattTemp, ms.fpsShowBattPct)) {
                    mobile_ui::get().invalidatePerf();
                }
            }
        }


        // Presentation & Render Loop
        gpu::Renderer& r = gpu::renderer();
        int fpsLimit = std::max(30, std::min(60, mobile_ui::get().settings().fpsLimit));
        int64_t nowRenderNs = port_host_time_ns();
        if (fpsLimit != a.lastFpsLimit) {
            a.lastFpsLimit = fpsLimit;
            a.nextRenderFrameNs = nowRenderNs;
            a.fpsWindowStartNs = 0;
            a.fpsFrameCount = 0;
        }
        int64_t targetPeriodNs = (fpsLimit < 60) ? (1000000000ll / fpsLimit) : 0;
        bool frameDue = (fpsLimit >= 60) || !r.hasFrame() || (nowRenderNs >= a.nextRenderFrameNs);
        bool newFrame = frameDue ? r.update() : false;

        if (newFrame) {
            if (fpsLimit < 60) {
                if (a.nextRenderFrameNs == 0 || (nowRenderNs - a.nextRenderFrameNs) > targetPeriodNs * 2) {
                    a.nextRenderFrameNs = nowRenderNs + targetPeriodNs;
                } else {
                    a.nextRenderFrameNs += targetPeriodNs;
                }
            }
            gPresentedFrames.store(r.frameNumber());

            // Check if offscreen target dimensions need to change (e.g. aspect mode or graphics preset)
            int desiredTargetH = getDesiredTargetHeight(a);
            int desiredTargetW = getDesiredTargetWidth(a, desiredTargetH);
            if (a.targetReady && (a.efbTarget.width != desiredTargetW || a.efbTarget.height != desiredTargetH)) {
                r.destroyTarget(a.efbTarget);
                a.efbTarget = r.createTarget(desiredTargetW, desiredTargetH);
                updateViewport(a);
                LOGI("Resized offscreen EfbTarget: %dx%d (aspectMode=%d, preset=%d)", desiredTargetW, desiredTargetH, mobile_ui::get().settings().aspectMode, mobile_ui::get().settings().graphicsPreset);
            }

            // Monoscopic rendering into offscreen target
            r.render(a.efbTarget, nullptr, nullptr, gpu::HudMode::Inline);

            // Clean GL states before clearing backbuffer and blitting
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glViewport(0, 0, a.screenWidth, a.screenHeight);
            glDisable(GL_SCISSOR_TEST);
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_CULL_FACE);
            glDisable(GL_BLEND);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glDepthMask(GL_TRUE);

            // Update viewport first so Fullscreen Hor+ skips redundant full-screen backbuffer clear
            updateViewport(a);
            if (a.vpX > 0 || a.vpY > 0 || a.vpW < a.screenWidth || a.vpH < a.screenHeight) {
                glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
                glClear(GL_COLOR_BUFFER_BIT);
            }

            // Present game image to viewport (exact 1:1 blit or scaled linear blit)
            presentGameImage(a);

            // Track rolling game frame rate every 0.5s
            int64_t nowFpsNs = port_host_time_ns();
            if (a.fpsWindowStartNs == 0 || (nowFpsNs - a.fpsWindowStartNs) > 2000000000ll) {
                a.fpsWindowStartNs = nowFpsNs;
                a.fpsFrameCount = 1;
            } else {
                a.fpsFrameCount++;
                int64_t elapsedFpsNs = nowFpsNs - a.fpsWindowStartNs;
                if (elapsedFpsNs >= 500000000ll) {
                    float measuredFps = (float)a.fpsFrameCount / ((float)elapsedFpsNs * 1e-9f);
                    mobile_ui::get().setFps(measuredFps);
                    a.fpsWindowStartNs = nowFpsNs;
                    a.fpsFrameCount = 0;
                }
            }

            // Ensure viewport is full window for mobile UI overlay
            mobile_ui::get().setLoadingState(false);
            glViewport(0, 0, a.screenWidth, a.screenHeight);
            mobile_ui::get().render(a.screenWidth, a.screenHeight, a.vpX, a.vpY, a.vpW, a.vpH);

            eglSwapBuffers(a.display, a.surface);
        } else {
            if (!r.hasFrame()) {
                // Animated loading screen while waiting for the game to boot or submit frames
                mobile_ui::get().setLoadingState(true);
                (void)mobile_ui::get().needsRedraw();
                glBindFramebuffer(GL_FRAMEBUFFER, 0);
                glViewport(0, 0, a.screenWidth, a.screenHeight);
                glDisable(GL_SCISSOR_TEST);
                glDisable(GL_DEPTH_TEST);
                glDisable(GL_CULL_FACE);
                glDisable(GL_BLEND);
                glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
                glDepthMask(GL_TRUE);
                glClearColor(0.0f, 0.0f, 0.0f, 1.0f);  // Minimal black loading screen
                glClear(GL_COLOR_BUFFER_BIT);
                mobile_ui::get().render(a.screenWidth, a.screenHeight, a.vpX, a.vpY, a.vpW, a.vpH);
                eglSwapBuffers(a.display, a.surface);
                nextPollTimeoutMs = 16;
            } else if (mobile_ui::get().isSettingsOpen() || mobile_ui::get().isSetupOpen() || mobile_ui::get().needsRedraw()) {
                mobile_ui::get().setLoadingState(false);
                glBindFramebuffer(GL_FRAMEBUFFER, 0);
                glViewport(0, 0, a.screenWidth, a.screenHeight);
                glDisable(GL_SCISSOR_TEST);
                glDisable(GL_DEPTH_TEST);
                glDisable(GL_CULL_FACE);
                glDisable(GL_BLEND);
                glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
                glDepthMask(GL_TRUE);

                glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
                glClear(GL_COLOR_BUFFER_BIT);

                if (a.targetReady) {
                    presentGameImage(a);
                }
                glViewport(0, 0, a.screenWidth, a.screenHeight);
                mobile_ui::get().render(a.screenWidth, a.screenHeight, a.vpX, a.vpY, a.vpW, a.vpH);
                eglSwapBuffers(a.display, a.surface);
            } else {
                if (fpsLimit < 60 && !frameDue && a.nextRenderFrameNs > nowRenderNs) {
                    int64_t waitMs = (a.nextRenderFrameNs - nowRenderNs) / 1000000ll;
                    nextPollTimeoutMs = (int)std::max<int64_t>(1, std::min<int64_t>(4, waitMs));
                } else {
                    nextPollTimeoutMs = 4;
                }
            }
        }
    }

    LOGI("GalaxyMobile exiting cleanly");
    port_net_shutdown();
    mobile_perf::shutdown();
    mobile_haptics::shutdown();
    destroySurface(a);
    fflush(nullptr);
    _exit(0);
}

extern "C" {
float port_get_hud_spread(void) {
    return mobile_ui::UIOverlay::get().settings().hudSpread;
}

float port_get_display_aspect(void) {
    if (gMobile.vpH > 0 && gMobile.vpW > 0) {
        return (float)gMobile.vpW / (float)gMobile.vpH;
    }
    if (gMobile.screenHeight > 0) {
        return (float)gMobile.screenWidth / (float)gMobile.screenHeight;
    }
    return 16.0f / 9.0f;
}

int port_is_fullscreen_aspect(void) {
    return (mobile_ui::UIOverlay::get().settings().aspectMode == 2) ? 1 : 0;
}

int port_is_4x3_aspect(void) {
    const auto& s = mobile_ui::UIOverlay::get().settings();
    if (s.aspectMode == 1) {
        return 1;
    }
    if (s.aspectMode == 2 && gMobile.screenHeight > 0) {
        float dispAspect = (float)gMobile.screenWidth / (float)gMobile.screenHeight;
        if (dispAspect < 1.55f) {
            return 1;
        }
    }
    return 0;
}

int port_is_plus_edition(void) {
    return mobile_ui::UIOverlay::get().isPlusEdition() ? 1 : 0;
}

int port_is_early_luigi_unlocked(void) {
    return mobile_ui::UIOverlay::get().isPlusEdition() ? 1 : 0;
}

int port_is_modern_boo_flight(void) {
    return mobile_ui::UIOverlay::get().isPlusEdition() ? 1 : 0;
}

int port_is_skip_cutscenes(void) {
    if (!mobile_ui::UIOverlay::get().isPlusEdition()) return 0;
    return mobile_ui::UIOverlay::get().settings().modSkipCutscenes ? 1 : 0;
}

int port_is_infinite_health(void) {
    if (!mobile_ui::UIOverlay::get().isPlusEdition()) return 0;
    return mobile_ui::UIOverlay::get().settings().modInfiniteHealth ? 1 : 0;
}

static std::mutex sWarpMutex;
static std::string sPendingWarpStage;
static int sPendingWarpScenario = 1;
static bool sHasPendingWarp = false;

void port_request_warp_ex(const char* stage, int scenario, int broadcast) {
    if (!mobile_ui::UIOverlay::get().isPlusEdition()) return;
    {
        std::lock_guard<std::mutex> lk(sWarpMutex);
        sPendingWarpStage = stage ? stage : "";
        sPendingWarpScenario = scenario;
        sHasPendingWarp = true;
    }
    LOGI("Queued warp request to stage=%s scenario=%d (broadcast=%d)", sPendingWarpStage.c_str(), scenario, broadcast);
    if (broadcast && port_net_is_connected()) {
        port_net_send_warp_event(stage ? stage : "", scenario);
    }
}

void port_request_warp(const char* stage, int scenario) {
    port_request_warp_ex(stage, scenario, 1);
}

int port_take_warp_request(char* outStage, size_t maxLen, int* outScenario) {
    if (!mobile_ui::UIOverlay::get().isPlusEdition()) return 0;
    std::lock_guard<std::mutex> lk(sWarpMutex);
    if (!sHasPendingWarp) return 0;
    sHasPendingWarp = false;
    if (outStage && maxLen > 0) {
        snprintf(outStage, maxLen, "%s", sPendingWarpStage.c_str());
    }
    if (outScenario) {
        *outScenario = sPendingWarpScenario;
    }
    return 1;
}

int port_is_infinite_powerup(void) {
    if (!mobile_ui::UIOverlay::get().isPlusEdition()) return 0;
    return mobile_ui::UIOverlay::get().settings().modInfinitePowerup ? 1 : 0;
}

int port_is_flight_everywhere(void) {
    if (!mobile_ui::UIOverlay::get().isPlusEdition()) return 0;
    return mobile_ui::UIOverlay::get().settings().modFlightEverywhere ? 1 : 0;
}

int port_is_hd_ui_enabled(void) {
    return mobile_ui::UIOverlay::get().settings().hdUiTextures ? 1 : 0;
}

int port_show_wii_strap_screen(void) {
    return mobile_ui::UIOverlay::get().settings().showWiiStrapSplash ? 1 : 0;
}

static std::mutex sPowerupMutex;
static int sPendingPowerup = -1;
static bool sHasPendingPowerup = false;
static std::atomic<int> sCurrentPowerup{0};

void port_request_powerup(int type) {
    if (!mobile_ui::UIOverlay::get().isPlusEdition()) return;
    std::lock_guard<std::mutex> lk(sPowerupMutex);
    sPendingPowerup = type;
    sHasPendingPowerup = true;
    LOGI("Queued power-up request type=%d", type);
}

int port_take_powerup_request(void) {
    if (!mobile_ui::UIOverlay::get().isPlusEdition()) return -1;
    std::lock_guard<std::mutex> lk(sPowerupMutex);
    if (!sHasPendingPowerup) return -1;
    sHasPendingPowerup = false;
    return sPendingPowerup;
}

void port_set_current_powerup(int mode) {
    sCurrentPowerup.store(mode, std::memory_order_relaxed);
}

int port_get_current_powerup(void) {
    return sCurrentPowerup.load(std::memory_order_relaxed);
}

static std::atomic<bool> sPendingUnlockSpin{false};
static std::atomic<int> sSpinUnlocked{0};

void port_request_unlock_spin(void) {
    if (!mobile_ui::UIOverlay::get().isPlusEdition()) return;
    int nextState = (sSpinUnlocked.load(std::memory_order_relaxed) != 0) ? 0 : 1;
    sSpinUnlocked.store(nextState, std::memory_order_relaxed);
    sPendingUnlockSpin.store(true, std::memory_order_relaxed);
    LOGI("Queued early spin unlock request (state=%d)", nextState);
}

int port_take_unlock_spin_request(void) {
    if (!mobile_ui::UIOverlay::get().isPlusEdition()) return 0;
    return sPendingUnlockSpin.exchange(false, std::memory_order_relaxed) ? 1 : 0;
}

void port_set_spin_unlocked(int unlocked) {
    sSpinUnlocked.store(unlocked, std::memory_order_relaxed);
}

int port_is_spin_unlocked(void) {
    if (!mobile_ui::UIOverlay::get().isPlusEdition()) return 0;
    return sSpinUnlocked.load(std::memory_order_relaxed);
}

int port_has_game_data(void) {
    if (!gMobile.dataRoot.empty()) {
        return 1;
    }
    std::string ext = "";
    if (gMobile.android && gMobile.android->activity && gMobile.android->activity->externalDataPath) {
        ext = gMobile.android->activity->externalDataPath;
    }
    std::string found = findGameData(ext);
    if (!found.empty()) {
        gMobile.dataRoot = found;
        return 1;
    }
    return 0;
}

namespace {
std::string cookerDirPath() {
    if (gMobile.android && gMobile.android->activity && gMobile.android->activity->internalDataPath) {
        return std::string(gMobile.android->activity->internalDataPath) + "/cooker";
    }
    return "";
}

std::string trimCookerLine(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == '\r' || s[a] == '\n' || s[a] == ' ' || s[a] == '\t')) a++;
    size_t b = s.size();
    while (b > a && (s[b - 1] == '\r' || s[b - 1] == '\n' || s[b - 1] == ' ' || s[b - 1] == '\t')) b--;
    return s.substr(a, b - a);
}

void callJavaInstallerService(const char* action, const char* arg1, const char* arg2,
                              bool flag, const char* packId, const char* optionsJson) {
    if (!gMobile.android || !gMobile.android->activity) return;
    ANativeActivity* activity = gMobile.android->activity;
    if (!activity->vm || !activity->clazz) return;
    JNIEnv* env = nullptr;
    bool attached = false;
    if (activity->vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK) {
        if (activity->vm->AttachCurrentThread(&env, nullptr) == JNI_OK) attached = true;
    }
    if (!env) return;

    jclass actClass = env->GetObjectClass(activity->clazz);
    jmethodID getCl = env->GetMethodID(actClass, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jobject cl = env->CallObjectMethod(activity->clazz, getCl);
    jclass clClass = env->FindClass("java/lang/ClassLoader");
    jmethodID loadCls = env->GetMethodID(clClass, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    jstring clsName = env->NewStringUTF("com.galaxy.installer.AppInstaller");
    jclass appCls = (jclass)env->CallObjectMethod(cl, loadCls, clsName);
    if (!env->ExceptionCheck() && appCls) {
        jmethodID m = env->GetStaticMethodID(
            appCls, "triggerInstallerService",
            "(Landroid/app/Activity;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;ZLjava/lang/String;Ljava/lang/String;)V");
        if (m) {
            jstring jAct = env->NewStringUTF(action ? action : "scan");
            jstring jA1 = env->NewStringUTF(arg1 ? arg1 : "");
            jstring jA2 = env->NewStringUTF(arg2 ? arg2 : "");
            jstring jPack = env->NewStringUTF(packId ? packId : "");
            jstring jOpts = env->NewStringUTF(optionsJson ? optionsJson : "");
            env->CallStaticVoidMethod(appCls, m, activity->clazz, jAct, jA1, jA2,
                                      flag ? JNI_TRUE : JNI_FALSE, jPack, jOpts);
            env->DeleteLocalRef(jAct);
            env->DeleteLocalRef(jA1);
            env->DeleteLocalRef(jA2);
            env->DeleteLocalRef(jPack);
            env->DeleteLocalRef(jOpts);
        }
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(appCls);
    } else {
        env->ExceptionClear();
    }
    env->DeleteLocalRef(clsName);
    env->DeleteLocalRef(clClass);
    env->DeleteLocalRef(cl);
    env->DeleteLocalRef(actClass);
    if (attached) activity->vm->DetachCurrentThread();
}

void callJavaSystemPicker(const char* pickerAction) {
    if (!gMobile.android || !gMobile.android->activity) return;
    ANativeActivity* activity = gMobile.android->activity;
    if (!activity->vm || !activity->clazz) return;
    JNIEnv* env = nullptr;
    bool attached = false;
    if (activity->vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK) {
        if (activity->vm->AttachCurrentThread(&env, nullptr) == JNI_OK) attached = true;
    }
    if (!env) return;

    jclass actClass = env->GetObjectClass(activity->clazz);
    jmethodID getCl = env->GetMethodID(actClass, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jobject cl = env->CallObjectMethod(activity->clazz, getCl);
    jclass clClass = env->FindClass("java/lang/ClassLoader");
    jmethodID loadCls = env->GetMethodID(clClass, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    jstring clsName = env->NewStringUTF("com.galaxy.installer.AppInstaller");
    jclass appCls = (jclass)env->CallObjectMethod(cl, loadCls, clsName);
    if (!env->ExceptionCheck() && appCls) {
        jmethodID m = env->GetStaticMethodID(
            appCls, "openSystemPicker", "(Landroid/app/Activity;Ljava/lang/String;)V");
        if (m) {
            jstring jAct = env->NewStringUTF(pickerAction ? pickerAction : "pick_disc_file");
            env->CallStaticVoidMethod(appCls, m, activity->clazz, jAct);
            env->DeleteLocalRef(jAct);
        }
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(appCls);
    } else {
        env->ExceptionClear();
    }
    env->DeleteLocalRef(clsName);
    env->DeleteLocalRef(clClass);
    env->DeleteLocalRef(cl);
    env->DeleteLocalRef(actClass);
    if (attached) activity->vm->DetachCurrentThread();
}
}  // namespace

void port_open_installer(void) {
    mobile_ui::get().openInstallerView(1);
    port_cooker_scan("game");
}

void port_open_mod_installer(void) {
    mobile_ui::get().openInstallerView(2);
    port_cooker_scan("mod");
}

void port_cooker_scan(const char* mode) {
    callJavaInstallerService("scan", "", mode ? mode : "game", false, "", "");
}

void port_cooker_pick(const char* pickerAction) {
    callJavaSystemPicker(pickerAction);
}

void port_cooker_select_source(const char* path, const char* label, const char* mode) {
    callJavaInstallerService("select_source", path ? path : "", mode ? mode : "game", false, "", "");
    (void)label;
}

void port_cooker_start_game(const char* sourcePath, int withMovies) {
    callJavaInstallerService("start_game_cook", sourcePath ? sourcePath : "", "game", withMovies != 0, "", "");
}

void port_cooker_inspect_mod(const char* sourcePath, const char* label) {
    callJavaInstallerService("inspect_mod", sourcePath ? sourcePath : "", label ? label : "", false, "", "");
}

void port_cooker_start_mod(const char* packId, const char* optionsJson) {
    callJavaInstallerService("start_mod_cook", "", "mod", false, packId ? packId : "", optionsJson ? optionsJson : "{}");
}

void port_cooker_cancel_mod(void) {
    callJavaInstallerService("cancel_mod", "", "mod", false, "", "");
}

void port_cooker_delete_mod(const char* modId) {
    callJavaInstallerService("delete_mod", modId ? modId : "", "mod", false, "", "");
}

int port_cooker_get_status(PortCookerStatus* outStatus) {
    if (!outStatus) return 0;
    memset(outStatus, 0, sizeof(*outStatus));
    snprintf(outStatus->state, sizeof(outStatus->state), "idle");
    snprintf(outStatus->mode, sizeof(outStatus->mode), "game");
    snprintf(outStatus->status, sizeof(outStatus->status), "Ready to prepare game data.");
    outStatus->storageGranted = 1;

    std::string dir = cookerDirPath();
    if (dir.empty()) return 0;
    FILE* f = fopen((dir + "/status.ini").c_str(), "rb");
    if (!f) return 0;

    char buf[1024];
    while (fgets(buf, sizeof(buf), f)) {
        std::string line = trimCookerLine(buf);
        size_t eq = line.find('=');
        if (eq == std::string::npos || eq == 0) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        if (k == "state") snprintf(outStatus->state, sizeof(outStatus->state), "%s", v.c_str());
        else if (k == "mode") snprintf(outStatus->mode, sizeof(outStatus->mode), "%s", v.c_str());
        else if (k == "percent") outStatus->percent = atoi(v.c_str());
        else if (k == "storage_granted") outStatus->storageGranted = atoi(v.c_str());
        else if (k == "status") snprintf(outStatus->status, sizeof(outStatus->status), "%s", v.c_str());
        else if (k == "source_path") snprintf(outStatus->sourcePath, sizeof(outStatus->sourcePath), "%s", v.c_str());
        else if (k == "source_label") snprintf(outStatus->sourceLabel, sizeof(outStatus->sourceLabel), "%s", v.c_str());
        else if (k == "pack_id") snprintf(outStatus->packId, sizeof(outStatus->packId), "%s", v.c_str());
        else if (k == "pack_name") snprintf(outStatus->packName, sizeof(outStatus->packName), "%s", v.c_str());
        else if (k == "ppc_patches") outStatus->ppcPatches = atoi(v.c_str());
        else if (k == "error") snprintf(outStatus->error, sizeof(outStatus->error), "%s", v.c_str());
    }
    fclose(f);
    return 1;
}

int port_cooker_is_running(void) {
    PortCookerStatus st{};
    if (!port_cooker_get_status(&st)) return 0;
    return (strcmp(st.state, "running") == 0 || strcmp(st.state, "inspecting") == 0) ? 1 : 0;
}

int port_cooker_get_candidates(PortCookerCandidate* outItems, int maxItems) {
    if (!outItems || maxItems <= 0) return 0;
    std::string dir = cookerDirPath();
    if (dir.empty()) return 0;
    FILE* f = fopen((dir + "/detected.ini").c_str(), "rb");
    if (!f) return 0;

    int count = 0;
    char buf[1024];
    while (count < maxItems && fgets(buf, sizeof(buf), f)) {
        std::string line = trimCookerLine(buf);
        size_t p1 = line.find('|');
        if (p1 == std::string::npos) continue;
        size_t p2 = line.find('|', p1 + 1);
        if (p2 == std::string::npos) continue;
        std::string kind = line.substr(0, p1);
        std::string path = line.substr(p1 + 1, p2 - p1 - 1);
        std::string lbl = line.substr(p2 + 1);
        memset(&outItems[count], 0, sizeof(outItems[count]));
        outItems[count].isMod = (kind == "mod") ? 1 : 0;
        snprintf(outItems[count].path, sizeof(outItems[count].path), "%s", path.c_str());
        snprintf(outItems[count].label, sizeof(outItems[count].label), "%s", lbl.c_str());
        count++;
    }
    fclose(f);
    return count;
}

int port_cooker_get_log_lines(char outLines[][160], int maxLines) {
    if (!outLines || maxLines <= 0) return 0;
    std::string dir = cookerDirPath();
    if (dir.empty()) return 0;
    FILE* f = fopen((dir + "/log.txt").c_str(), "rb");
    if (!f) return 0;

    std::vector<std::string> all;
    char buf[512];
    while (fgets(buf, sizeof(buf), f)) {
        std::string s = trimCookerLine(buf);
        if (!s.empty()) all.push_back(std::move(s));
    }
    fclose(f);

    int start = (int)all.size() > maxLines ? ((int)all.size() - maxLines) : 0;
    int count = 0;
    for (int i = start; i < (int)all.size() && count < maxLines; i++) {
        snprintf(outLines[count], 160, "%s", all[i].c_str());
        count++;
    }
    return count;
}

int port_cooker_get_riiv_packs(PortRiivPack* outPacks, int maxPacks) {
    if (!outPacks || maxPacks <= 0) return 0;
    std::string dir = cookerDirPath();
    if (dir.empty()) return 0;
    FILE* f = fopen((dir + "/mod_options.ini").c_str(), "rb");
    if (!f) return 0;

    int count = 0;
    char buf[1024];
    while (count < maxPacks && fgets(buf, sizeof(buf), f)) {
        std::string line = trimCookerLine(buf);
        if (line.rfind("pack|", 0) != 0) continue;
        // pack|idx|id|name|compat|mem
        std::vector<std::string> parts;
        size_t pos = 0;
        while (pos <= line.size()) {
            size_t nxt = line.find('|', pos);
            if (nxt == std::string::npos) {
                parts.push_back(line.substr(pos));
                break;
            }
            parts.push_back(line.substr(pos, nxt - pos));
            pos = nxt + 1;
        }
        if (parts.size() >= 6) {
            memset(&outPacks[count], 0, sizeof(outPacks[count]));
            snprintf(outPacks[count].id, sizeof(outPacks[count].id), "%s", parts[2].c_str());
            snprintf(outPacks[count].name, sizeof(outPacks[count].name), "%s", parts[3].c_str());
            outPacks[count].compatible = atoi(parts[4].c_str());
            outPacks[count].ppcPatches = atoi(parts[5].c_str());
            count++;
        }
    }
    fclose(f);
    return count;
}

int port_cooker_get_riiv_opts(int packIdx, PortRiivOpt* outOpts, int maxOpts) {
    if (!outOpts || maxOpts <= 0) return 0;
    std::string dir = cookerDirPath();
    if (dir.empty()) return 0;
    FILE* f = fopen((dir + "/mod_options.ini").c_str(), "rb");
    if (!f) return 0;

    int count = 0;
    char buf[2048];
    while (count < maxOpts && fgets(buf, sizeof(buf), f)) {
        std::string line = trimCookerLine(buf);
        if (line.rfind("opt|", 0) != 0) continue;
        // opt|packIdx|key|name|defaultIdx|c0;;c1;;...
        std::vector<std::string> parts;
        size_t pos = 0;
        while (pos <= line.size()) {
            size_t nxt = line.find('|', pos);
            if (nxt == std::string::npos) {
                parts.push_back(line.substr(pos));
                break;
            }
            parts.push_back(line.substr(pos, nxt - pos));
            pos = nxt + 1;
        }
        if (parts.size() >= 6 && atoi(parts[1].c_str()) == packIdx) {
            PortRiivOpt& o = outOpts[count];
            memset(&o, 0, sizeof(o));
            o.packIdx = packIdx;
            snprintf(o.key, sizeof(o.key), "%s", parts[2].c_str());
            snprintf(o.name, sizeof(o.name), "%s", parts[3].c_str());
            o.defaultIdx = atoi(parts[4].c_str());
            const std::string& chStr = parts[5];
            size_t cpos = 0;
            while (o.choiceCount < 12 && cpos <= chStr.size()) {
                size_t nxt = chStr.find(";;", cpos);
                std::string tok = (nxt == std::string::npos) ? chStr.substr(cpos) : chStr.substr(cpos, nxt - cpos);
                if (!tok.empty()) {
                    snprintf(o.choices[o.choiceCount], 64, "%s", tok.c_str());
                    o.choiceCount++;
                }
                if (nxt == std::string::npos) break;
                cpos = nxt + 2;
            }
            count++;
        }
    }
    fclose(f);
    return count;
}

void port_open_url(const char* url) {
    if (!url || !gMobile.android || !gMobile.android->activity) return;
    ANativeActivity* activity = gMobile.android->activity;
    if (!activity->vm || !activity->clazz) return;
    JNIEnv* env = nullptr;
    bool attached = false;
    if (activity->vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK) {
        if (activity->vm->AttachCurrentThread(&env, nullptr) == JNI_OK) {
            attached = true;
        }
    }
    if (!env) return;

    jclass actClass = env->GetObjectClass(activity->clazz);
    jmethodID getClassLoaderMethod = env->GetMethodID(actClass, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jobject classLoader = env->CallObjectMethod(activity->clazz, getClassLoaderMethod);

    jclass clClass = env->FindClass("java/lang/ClassLoader");
    jmethodID loadClassMethod = env->GetMethodID(clClass, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    jstring clsName = env->NewStringUTF("com.galaxy.installer.AppInstaller");
    jclass appInstallerClass = (jclass)env->CallObjectMethod(classLoader, loadClassMethod, clsName);

    if (env->ExceptionCheck() || !appInstallerClass) {
        env->ExceptionClear();
        jclass intentClass = env->FindClass("android/content/Intent");
        jclass uriClass = env->FindClass("android/net/Uri");
        if (intentClass && uriClass) {
            jstring actionStr = env->NewStringUTF("android.intent.action.VIEW");
            jstring urlStr = env->NewStringUTF(url);
            jmethodID parseMethod = env->GetStaticMethodID(uriClass, "parse", "(Ljava/lang/String;)Landroid/net/Uri;");
            jobject uriObj = env->CallStaticObjectMethod(uriClass, parseMethod, urlStr);
            jmethodID intentCtor = env->GetMethodID(intentClass, "<init>", "(Ljava/lang/String;Landroid/net/Uri;)V");
            jobject intentObj = env->NewObject(intentClass, intentCtor, actionStr, uriObj);
            jmethodID addFlagsMethod = env->GetMethodID(intentClass, "addFlags", "(I)Landroid/content/Intent;");
            env->CallObjectMethod(intentObj, addFlagsMethod, 0x10000000);
            jmethodID startActivityMethod = env->GetMethodID(actClass, "startActivity", "(Landroid/content/Intent;)V");
            env->CallVoidMethod(activity->clazz, startActivityMethod, intentObj);
            if (env->ExceptionCheck()) env->ExceptionClear();
            env->DeleteLocalRef(intentObj);
            env->DeleteLocalRef(uriObj);
            env->DeleteLocalRef(urlStr);
            env->DeleteLocalRef(actionStr);
            env->DeleteLocalRef(uriClass);
            env->DeleteLocalRef(intentClass);
        }
    } else {
        jmethodID openUrlMethod = env->GetStaticMethodID(appInstallerClass, "openUrl", "(Landroid/app/Activity;Ljava/lang/String;)V");
        if (openUrlMethod) {
            jstring jUrl = env->NewStringUTF(url);
            env->CallStaticVoidMethod(appInstallerClass, openUrlMethod, activity->clazz, jUrl);
            env->DeleteLocalRef(jUrl);
        }
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        env->DeleteLocalRef(appInstallerClass);
    }

    env->DeleteLocalRef(clsName);
    env->DeleteLocalRef(clClass);
    env->DeleteLocalRef(classLoader);
    env->DeleteLocalRef(actClass);

    if (attached) {
        activity->vm->DetachCurrentThread();
    }
}

static void callUpdaterMethod(const char* methodName) {
    if (!gMobile.android || !gMobile.android->activity) return;
    ANativeActivity* activity = gMobile.android->activity;
    if (!activity->vm || !activity->clazz) return;
    JNIEnv* env = nullptr;
    bool attached = false;
    if (activity->vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK) {
        if (activity->vm->AttachCurrentThread(&env, nullptr) == JNI_OK) {
            attached = true;
        }
    }
    if (!env) return;

    jclass actClass = env->GetObjectClass(activity->clazz);
    jmethodID getCL = env->GetMethodID(actClass, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jobject cl = env->CallObjectMethod(activity->clazz, getCL);
    jclass clClass = env->FindClass("java/lang/ClassLoader");
    jmethodID loadClass = env->GetMethodID(clClass, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    jstring clsName = env->NewStringUTF("com.galaxy.installer.AppUpdater");
    jclass updaterClass = (jclass)env->CallObjectMethod(cl, loadClass, clsName);
    if (env->ExceptionCheck() || !updaterClass) {
        env->ExceptionClear();
    } else {
        jmethodID m = env->GetStaticMethodID(updaterClass, methodName, "(Landroid/app/Activity;)V");
        if (m) {
            env->CallStaticVoidMethod(updaterClass, m, activity->clazz);
        }
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(updaterClass);
    }
    env->DeleteLocalRef(clsName);
    env->DeleteLocalRef(clClass);
    env->DeleteLocalRef(cl);
    env->DeleteLocalRef(actClass);
    if (attached) {
        activity->vm->DetachCurrentThread();
    }
}

extern "C" void port_updater_init(void) { callUpdaterMethod("init"); }
extern "C" void port_updater_check(void) { callUpdaterMethod("checkForUpdate"); }
extern "C" void port_updater_download(void) { callUpdaterMethod("startDownload"); }
extern "C" void port_updater_cancel(void) { callUpdaterMethod("cancelDownload"); }
extern "C" void port_updater_install(void) { callUpdaterMethod("installUpdate"); }

extern "C" void port_updater_get_status(int* outState, int* outPercent, int* outRemoteCode,
                                        char* outVer, int verSz,
                                        long long* outDone, long long* outTotal,
                                        char* outMsg, int msgSz,
                                        char* outChangelog, int logSz) {
    if (outState) *outState = 0;
    if (outPercent) *outPercent = 0;
    if (outRemoteCode) *outRemoteCode = 0;
    if (outVer && verSz > 0) outVer[0] = '\0';
    if (outDone) *outDone = 0;
    if (outTotal) *outTotal = 0;
    if (outMsg && msgSz > 0) outMsg[0] = '\0';
    if (outChangelog && logSz > 0) outChangelog[0] = '\0';

    if (!gMobile.android || !gMobile.android->activity) return;
    ANativeActivity* activity = gMobile.android->activity;
    if (!activity->vm || !activity->clazz) return;
    JNIEnv* env = nullptr;
    bool attached = false;
    if (activity->vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK) {
        if (activity->vm->AttachCurrentThread(&env, nullptr) == JNI_OK) {
            attached = true;
        }
    }
    if (!env) return;

    jclass actClass = env->GetObjectClass(activity->clazz);
    jmethodID getCL = env->GetMethodID(actClass, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jobject cl = env->CallObjectMethod(activity->clazz, getCL);
    jclass clClass = env->FindClass("java/lang/ClassLoader");
    jmethodID loadClass = env->GetMethodID(clClass, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    jstring clsName = env->NewStringUTF("com.galaxy.installer.AppUpdater");
    jclass updaterClass = (jclass)env->CallObjectMethod(cl, loadClass, clsName);
    if (env->ExceptionCheck() || !updaterClass) {
        env->ExceptionClear();
    } else {
        jmethodID m = env->GetStaticMethodID(updaterClass, "getStatus", "(Landroid/app/Activity;)Ljava/lang/String;");
        if (m) {
            jstring js = (jstring)env->CallStaticObjectMethod(updaterClass, m, activity->clazz);
            if (js && !env->ExceptionCheck()) {
                const char* utf = env->GetStringUTFChars(js, nullptr);
                if (utf) {
                    // Format: state\tpercent\tremoteCode\tverName\tbytesDone\tbytesTotal\tmsg\tchangelog
                    const char* p = utf;
                    auto nextField = [&](char* dst, int maxLen) {
                        const char* tab = strchr(p, '\t');
                        size_t len = tab ? (size_t)(tab - p) : strlen(p);
                        if (dst && maxLen > 0) {
                            size_t cp = (len < (size_t)(maxLen - 1)) ? len : (size_t)(maxLen - 1);
                            memcpy(dst, p, cp);
                            dst[cp] = '\0';
                        }
                        p = tab ? (tab + 1) : (p + len);
                    };
                    char tmp[64];
                    nextField(tmp, sizeof(tmp)); if (outState) *outState = atoi(tmp);
                    nextField(tmp, sizeof(tmp)); if (outPercent) *outPercent = atoi(tmp);
                    nextField(tmp, sizeof(tmp)); if (outRemoteCode) *outRemoteCode = atoi(tmp);
                    nextField(outVer, verSz);
                    nextField(tmp, sizeof(tmp)); if (outDone) *outDone = strtoll(tmp, nullptr, 10);
                    nextField(tmp, sizeof(tmp)); if (outTotal) *outTotal = strtoll(tmp, nullptr, 10);
                    nextField(outMsg, msgSz);
                    nextField(outChangelog, logSz);
                    env->ReleaseStringUTFChars(js, utf);
                }
                env->DeleteLocalRef(js);
            } else if (env->ExceptionCheck()) {
                env->ExceptionClear();
            }
        }
        env->DeleteLocalRef(updaterClass);
    }
    env->DeleteLocalRef(clsName);
    env->DeleteLocalRef(clClass);
    env->DeleteLocalRef(cl);
    env->DeleteLocalRef(actClass);
    if (attached) {
        activity->vm->DetachCurrentThread();
    }
}

int port_is_plus_installed(void) {
    if (!gMobile.android || !gMobile.android->activity) return 0;
    ANativeActivity* activity = gMobile.android->activity;
    if (!activity->vm || !activity->clazz) return 0;
    JNIEnv* env = nullptr;
    bool attached = false;
    if (activity->vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK) {
        if (activity->vm->AttachCurrentThread(&env, nullptr) == JNI_OK) {
            attached = true;
        }
    }
    if (!env) return 0;

    jclass actClass = env->GetObjectClass(activity->clazz);
    jmethodID getPackageManagerMethod = env->GetMethodID(actClass, "getPackageManager", "()Landroid/content/pm/PackageManager;");
    jobject pm = env->CallObjectMethod(activity->clazz, getPackageManagerMethod);

    jclass pmClass = env->GetObjectClass(pm);
    jmethodID getPackageInfoMethod = env->GetMethodID(pmClass, "getPackageInfo", "(Ljava/lang/String;I)Landroid/content/pm/PackageInfo;");
    jstring pkgName = env->NewStringUTF("com.galaxy.mobile.plus");

    jobject pkgInfo = env->CallObjectMethod(pm, getPackageInfoMethod, pkgName, 0);
    int installed = 0;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        installed = 0;
    } else if (pkgInfo != nullptr) {
        installed = 1;
        env->DeleteLocalRef(pkgInfo);
    }

    env->DeleteLocalRef(pkgName);
    env->DeleteLocalRef(pmClass);
    env->DeleteLocalRef(pm);
    env->DeleteLocalRef(actClass);

    if (attached) {
        activity->vm->DetachCurrentThread();
    }
    return installed;
}

void port_install_plus(void) {
    if (!gMobile.android || !gMobile.android->activity) return;
    ANativeActivity* activity = gMobile.android->activity;
    if (!activity->vm || !activity->clazz) return;
    JNIEnv* env = nullptr;
    bool attached = false;
    if (activity->vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK) {
        if (activity->vm->AttachCurrentThread(&env, nullptr) == JNI_OK) {
            attached = true;
        }
    }
    if (!env) return;

    jclass actClass = env->GetObjectClass(activity->clazz);
    jmethodID getClassLoaderMethod = env->GetMethodID(actClass, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jobject classLoader = env->CallObjectMethod(activity->clazz, getClassLoaderMethod);

    jclass clClass = env->FindClass("java/lang/ClassLoader");
    jmethodID loadClassMethod = env->GetMethodID(clClass, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    jstring clsName = env->NewStringUTF("com.galaxy.installer.AppInstaller");
    jclass appInstallerClass = (jclass)env->CallObjectMethod(classLoader, loadClassMethod, clsName);

    if (env->ExceptionCheck() || !appInstallerClass) {
        LOGE("port_install_plus: failed to load AppInstaller class");
        env->ExceptionClear();
    } else {
        jmethodID installMethod = env->GetStaticMethodID(appInstallerClass, "installOrOpenPlus", "(Landroid/app/Activity;)V");
        if (installMethod) {
            env->CallStaticVoidMethod(appInstallerClass, installMethod, activity->clazz);
            LOGI("port_install_plus: called AppInstaller.installOrOpenPlus");
        }
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        env->DeleteLocalRef(appInstallerClass);
    }

    env->DeleteLocalRef(clsName);
    env->DeleteLocalRef(clClass);
    env->DeleteLocalRef(classLoader);
    env->DeleteLocalRef(actClass);

    if (attached) {
        activity->vm->DetachCurrentThread();
    }
}

extern "C" void port_share_log(void) {
    if (!gMobile.android || !gMobile.android->activity) return;
    ANativeActivity* activity = gMobile.android->activity;
    if (!activity->vm || !activity->clazz) return;
    JNIEnv* env = nullptr;
    bool attached = false;
    if (activity->vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK) {
        if (activity->vm->AttachCurrentThread(&env, nullptr) == JNI_OK) {
            attached = true;
        }
    }
    if (!env) return;

    jclass actClass = env->GetObjectClass(activity->clazz);
    jmethodID getClassLoaderMethod = env->GetMethodID(actClass, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jobject classLoader = env->CallObjectMethod(activity->clazz, getClassLoaderMethod);

    jclass clClass = env->FindClass("java/lang/ClassLoader");
    jmethodID loadClassMethod = env->GetMethodID(clClass, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    jstring clsName = env->NewStringUTF("com.galaxy.installer.AppInstaller");
    jclass appInstallerClass = (jclass)env->CallObjectMethod(classLoader, loadClassMethod, clsName);

    if (env->ExceptionCheck() || !appInstallerClass) {
        LOGE("port_share_log: failed to load AppInstaller class");
        env->ExceptionClear();
    } else {
        jmethodID shareMethod = env->GetStaticMethodID(appInstallerClass, "shareLogFile", "(Landroid/app/Activity;)V");
        if (shareMethod) {
            env->CallStaticVoidMethod(appInstallerClass, shareMethod, activity->clazz);
            LOGI("port_share_log: called AppInstaller.shareLogFile");
        }
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        env->DeleteLocalRef(appInstallerClass);
    }

    env->DeleteLocalRef(clsName);
    env->DeleteLocalRef(clClass);
    env->DeleteLocalRef(classLoader);
    env->DeleteLocalRef(actClass);

    if (attached) {
        activity->vm->DetachCurrentThread();
    }
}

namespace {
void launchSaveTransfer(const char* mode) {
    if (!gMobile.android || !gMobile.android->activity) return;
    ANativeActivity* activity = gMobile.android->activity;
    if (!activity->vm || !activity->clazz) return;
    JNIEnv* env = nullptr;
    bool attached = false;
    if (activity->vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK) {
        if (activity->vm->AttachCurrentThread(&env, nullptr) == JNI_OK) {
            attached = true;
        }
    }
    if (!env) return;

    jclass actClass = env->GetObjectClass(activity->clazz);
    jmethodID getClassLoaderMethod = env->GetMethodID(actClass, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jobject classLoader = env->CallObjectMethod(activity->clazz, getClassLoaderMethod);

    jclass clClass = env->FindClass("java/lang/ClassLoader");
    jmethodID loadClassMethod = env->GetMethodID(clClass, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    jstring clsName = env->NewStringUTF("com.galaxy.installer.AppInstaller");
    jclass appInstallerClass = (jclass)env->CallObjectMethod(classLoader, loadClassMethod, clsName);

    if (env->ExceptionCheck() || !appInstallerClass) {
        LOGE("launchSaveTransfer: failed to load AppInstaller class");
        env->ExceptionClear();
    } else {
        jmethodID openMethod = env->GetStaticMethodID(
            appInstallerClass, "openSaveTransfer",
            "(Landroid/app/Activity;Ljava/lang/String;Ljava/lang/String;ZZI)V");
        if (openMethod) {
            jstring jMode = env->NewStringUTF(mode ? mode : "export");
            jstring jSaveRoot = env->NewStringUTF(gMobile.saveRoot.c_str());
            jboolean jBooted = gMobile.gameBooted ? JNI_TRUE : JNI_FALSE;
            jboolean jIsPlus = mobile_ui::get().isPlusEdition() ? JNI_TRUE : JNI_FALSE;
            jint jPid = (jint)getpid();
            env->CallStaticVoidMethod(appInstallerClass, openMethod, activity->clazz,
                                      jMode, jSaveRoot, jBooted, jIsPlus, jPid);
            env->DeleteLocalRef(jMode);
            env->DeleteLocalRef(jSaveRoot);
        }
        if (env->ExceptionCheck()) {
            env->ExceptionDescribe();
            env->ExceptionClear();
        }
        env->DeleteLocalRef(appInstallerClass);
    }

    env->DeleteLocalRef(clsName);
    env->DeleteLocalRef(clClass);
    env->DeleteLocalRef(classLoader);
    env->DeleteLocalRef(actClass);

    if (attached) {
        activity->vm->DetachCurrentThread();
    }
}
}  // namespace

extern "C" int port_has_save_data(void) {
    if (gMobile.saveRoot.empty()) return 0;
    const std::string base = gMobile.saveRoot + "/title/00010000/524d4750/data/GameData.bin";
    struct stat st;
    if (stat(base.c_str(), &st) == 0 && st.st_size >= 0x140) return 1;
    const std::string bak = base + ".bak";
    if (stat(bak.c_str(), &st) == 0 && st.st_size >= 0x140) return 1;
    return 0;
}

extern "C" void port_export_save(void) {
    launchSaveTransfer("export");
}

extern "C" void port_import_save(void) {
    launchSaveTransfer("import");
}

static std::atomic<int> sShowCameraCutout{1};
void port_set_camera_cutout(int show) {
    sShowCameraCutout.store(show ? 1 : 0, std::memory_order_relaxed);
    if (!gMobile.android || !gMobile.android->activity) return;
    ANativeActivity* activity = gMobile.android->activity;
    if (!activity->vm || !activity->clazz) return;
    JNIEnv* env = nullptr;
    bool attached = false;
    if (activity->vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK) {
        if (activity->vm->AttachCurrentThread(&env, nullptr) == JNI_OK) {
            attached = true;
        }
    }
    if (!env) return;

    jclass actClass = env->GetObjectClass(activity->clazz);
    jmethodID getClassLoaderMethod = env->GetMethodID(actClass, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jobject classLoader = env->CallObjectMethod(activity->clazz, getClassLoaderMethod);

    jclass clClass = env->FindClass("java/lang/ClassLoader");
    jmethodID loadClassMethod = env->GetMethodID(clClass, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    jstring clsName = env->NewStringUTF("com.galaxy.installer.AppInstaller");
    jclass appInstallerClass = (jclass)env->CallObjectMethod(classLoader, loadClassMethod, clsName);

    if (env->ExceptionCheck() || !appInstallerClass) {
        env->ExceptionClear();
    } else {
        jmethodID cutoutMethod = env->GetStaticMethodID(appInstallerClass, "setDisplayCutoutMode", "(Landroid/app/Activity;Z)V");
        if (cutoutMethod) {
            env->CallStaticVoidMethod(appInstallerClass, cutoutMethod, activity->clazz, show ? JNI_TRUE : JNI_FALSE);
        }
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        env->DeleteLocalRef(appInstallerClass);
    }

    env->DeleteLocalRef(clsName);
    env->DeleteLocalRef(clClass);
    env->DeleteLocalRef(classLoader);
    env->DeleteLocalRef(actClass);

    if (attached) {
        activity->vm->DetachCurrentThread();
    }
}
int port_get_camera_cutout(void) {
    return sShowCameraCutout.load(std::memory_order_relaxed);
}

static std::atomic<int> sPlayerCharacter{0};
static std::atomic<bool> sPendingCharacterChange{false};
void port_set_player_character(int isLuigi) {
    sPlayerCharacter.store(isLuigi ? 1 : 0, std::memory_order_relaxed);
}
int port_get_player_character(void) {
    if (!mobile_ui::UIOverlay::get().isPlusEdition()) return 0;
    return sPlayerCharacter.load(std::memory_order_relaxed);
}
void port_request_character_change(int isLuigi) {
    if (!mobile_ui::UIOverlay::get().isPlusEdition()) return;
    sPlayerCharacter.store(isLuigi ? 1 : 0, std::memory_order_relaxed);
    sPendingCharacterChange.store(true, std::memory_order_relaxed);
    LOGI("Queued character change request: isLuigi=%d", isLuigi ? 1 : 0);
}
int port_take_character_change_request(void) {
    if (!mobile_ui::UIOverlay::get().isPlusEdition()) return 0;
    return sPendingCharacterChange.exchange(false, std::memory_order_relaxed) ? 1 : 0;
}
}


