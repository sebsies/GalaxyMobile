#include "mobile_ui.h"

#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include <android/input.h>
#include <android/keycodes.h>
#include <android/log.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <string>
#include <vector>

#include "xr/ui_font.h"
#include "smg_ui_assets.h"
#include "port/port.h"
#include "mobile_haptics.h"

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "MobileUI", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "MobileUI", __VA_ARGS__)

namespace mobile_ui {

namespace {

int64_t monotonicNowNs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

// Galaxy Database for Galaxy & Scenario Warp Menu (Plus Edition)
struct GalaxyDef {
    const char* displayName;
    const char* stageName;
    int maxScenarios;
    int category; // 1=Terrace, 2=Fountain, 3=Kitchen, 4=Bedroom, 5=Engine, 6=Garden, 7=Special
};

static const GalaxyDef kGalaxies[] = {
    // Terrace (category 1)
    {"Good Egg Galaxy", "EggStarGalaxy", 6, 1},
    {"Honeyhive Galaxy", "HoneyBeeKingdomGalaxy", 6, 1},
    {"Flipswitch Galaxy", "FlipPanelExGalaxy", 1, 1},
    {"Loopdeeloop Galaxy", "SurfingLv1Galaxy", 1, 1},
    {"Sweet Sweet Galaxy", "BeltConveyerExGalaxy", 1, 1},
    {"Bowser Jr. Robot", "TriLegLv1Galaxy", 1, 1},

    // Fountain (category 2)
    {"Space Junk Galaxy", "StarDustGalaxy", 6, 2},
    {"Battlerock Galaxy", "BattleShipGalaxy", 6, 2},
    {"Rolling Green Galaxy", "TamakoroExLv1Galaxy", 1, 2},
    {"Hurry-Scurry Galaxy", "BreakDownPlanetGalaxy", 1, 2},
    {"Sling Pod Galaxy", "CocoonExGalaxy", 1, 2},
    {"Bowser Star Reactor", "KoopaBattleVs1Galaxy", 1, 2},

    // Kitchen (category 3)
    {"Beach Bowl Galaxy", "HeavenlyBeachGalaxy", 6, 3},
    {"Ghostly Galaxy", "PhantomGalaxy", 6, 3},
    {"Bubble Breeze Galaxy", "CubeBubbleExLv1Galaxy", 1, 3},
    {"Buoy Base Galaxy", "OceanFloaterLandGalaxy", 2, 3},
    {"Drip Drop Galaxy", "TearDropGalaxy", 1, 3},
    {"Bowser Jr. Airship", "KoopaJrShipLv1Galaxy", 1, 3},

    // Bedroom (category 4)
    {"Gusty Garden Galaxy", "CosmosGardenGalaxy", 6, 4},
    {"Freezeflame Galaxy", "IceVolcanoGalaxy", 6, 4},
    {"Dusty Dune Galaxy", "SandClockGalaxy", 6, 4},
    {"Honeyclimb Galaxy", "HoneyBeeExGalaxy", 1, 4},
    {"Bowser Dark Matter", "KoopaBattleVs2Galaxy", 1, 4},

    // Engine (category 5)
    {"Gold Leaf Galaxy", "ReverseKingdomGalaxy", 6, 5},
    {"Sea Slide Galaxy", "OceanRingGalaxy", 6, 5},
    {"Toy Time Galaxy", "FactoryGalaxy", 6, 5},
    {"Bonefin Galaxy", "SkullSharkGalaxy", 1, 5},
    {"Bowser Jr. Lava Dome", "FloaterOtaKingGalaxy", 1, 5},

    // Garden (category 6)
    {"Deep Dark Galaxy", "OceanPhantomCaveGalaxy", 6, 6},
    {"Dreadnought Galaxy", "CannonFleetGalaxy", 6, 6},
    {"Melty Molten Galaxy", "HellProminenceGalaxy", 6, 6},
    {"Matter Splatter Galaxy", "DarkRoomGalaxy", 1, 6},
    {"Bowser Galaxy Reactor", "KoopaBattleVs3Galaxy", 1, 6},

    // Special / Trials / Secret (category 7)
    {"Comet Observatory", "AstroGalaxy", 1, 7},
    {"Gateway Galaxy", "HeavensDoorGalaxy", 2, 7},
    {"Grand Finale Galaxy", "PeachCastleGardenGalaxy", 1, 7},
    {"Rolling Gizmo Galaxy", "TamakoroExLv2Galaxy", 1, 7},
    {"Loopdeeswoop Galaxy", "SurfingLv2Galaxy", 1, 7},
    {"Bubble Blast Galaxy", "CubeBubbleExLv2Galaxy", 1, 7},
    {"Boo's Boneyard Galaxy", "TeresaMario2DGalaxy", 1, 7},
    {"Snow Cap Galaxy", "SnowCapsuleGalaxy", 1, 7},
    {"Bigmouth Galaxy", "FishTunnelGalaxy", 1, 7},
};
static const int kNumGalaxies = (int)(sizeof(kGalaxies) / sizeof(kGalaxies[0]));

static const char* lookupGalaxyName(const char* stageName) {
    if (!stageName || !stageName[0]) return "";
    if (strcmp(stageName, "AstroDome") == 0) return "Observatory Dome";
    for (int i = 0; i < kNumGalaxies; i++) {
        if (strcmp(kGalaxies[i].stageName, stageName) == 0) {
            return kGalaxies[i].displayName;
        }
    }
    return stageName;
}

static const char* kCategoryNames[8] = {
    "All", "Terrace", "Fountain", "Kitchen", "Bedroom", "Engine", "Garden", "Special"
};

enum UiHitKind {
    HIT_NONE = 0,
    HIT_CLOSE,
    HIT_DONATE,
    HIT_TAB,
    HIT_WARP_BACK,
    HIT_WARP_CAT,
    HIT_WARP_SCENARIO,
    HIT_WARP_QUICK,
    HIT_WARP_CARD,
    HIT_WARP_LAUNCH,
    HIT_TOGGLE_SHOW_CONTROLS,
    HIT_TOGGLE_SHOW_DPAD,
    HIT_SEG_DPAD_SIDE,
    HIT_SEG_STICK_MODE,
    HIT_SEG_OPACITY,
    HIT_SEG_BTN_SIZE,
    HIT_LAYOUT_EDIT,
    HIT_LAYOUT_RESET,
    HIT_SEG_RIGHT_STICK_MODE,
    HIT_SEG_TILT_MODE,
    HIT_SLIDER_SENSITIVITY,
    HIT_SEG_ASPECT_MODE,
    HIT_TOGGLE_CAMERA_CUTOUT,
    HIT_SEG_RESOLUTION,
    HIT_TOGGLE_HD_UI,
    HIT_TOGGLE_FPS_COUNTER,
    HIT_STEP_FPS_SCALE,
    HIT_FPS_EDIT,
    HIT_FPS_RESET,
    HIT_SLIDER_FPS_LIMIT,
    HIT_TOGGLE_SKIP_CUTSCENES,
    HIT_TOGGLE_INF_HP,
    HIT_TOGGLE_INF_POWERUP,
    HIT_TOGGLE_FLIGHT,
    HIT_POWERUP_MORPH,
    HIT_OPEN_WARP,
    HIT_UNLOCK_SPIN,
    HIT_SEG_CHARACTER,
    HIT_TOGGLE_HAPTICS,
    HIT_SLIDER_LANGUAGE,
    HIT_OPEN_INSTALLER,
    HIT_OPEN_MOD_INSTALLER,
    HIT_TOGGLE_MOD,
    HIT_CHECK_UPDATES,
    HIT_INSTALL_PLUS,
    HIT_SHARE_LOG,
    HIT_EXPORT_SAVE,
    HIT_IMPORT_SAVE,
    HIT_NET_DISCONNECT,
    HIT_SEG_NET_MODE,
    HIT_NET_HOST_TOGGLE,
    HIT_NET_REFRESH,
    HIT_NET_JOIN_HOST,
    HIT_NET_DIRECT_CONNECT,
    HIT_INST_BACK,
    HIT_INST_MODE,
    HIT_INST_GRANT_STORAGE,
    HIT_INST_PICK_FILE,
    HIT_INST_PICK_FOLDER,
    HIT_INST_SCAN,
    HIT_INST_SELECT_CANDIDATE,
    HIT_INST_TOGGLE_MOVIES,
    HIT_INST_START_GAME,
    HIT_INST_SELECT_PACK,
    HIT_INST_CYCLE_OPT,
    HIT_INST_START_MOD,
    HIT_INST_CANCEL_MOD,
    HIT_INST_DELETE_MOD,
    HIT_GAME_RETURN_ASTRO
};

struct Color {
    float r, g, b, a;
};

inline Color rgba(float r, float g, float b, float a) {
    return {r, g, b, a};
}

inline Color hexColor(uint32_t hex, float a) {
    float r = ((hex >> 16) & 0xFF) / 255.0f;
    float g = ((hex >> 8) & 0xFF) / 255.0f;
    float b = (hex & 0xFF) / 255.0f;
    return {r, g, b, a};
}

int base64Val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

const char* kVS = R"(#version 300 es
precision mediump float;
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aColor;
layout(location = 3) in vec4 aParams;

uniform mat4 uProj;

out vec2 vUv;
out vec4 vColor;
out vec4 vParams;

void main() {
    gl_Position = uProj * vec4(aPos, 0.0, 1.0);
    vUv = aUv;
    vColor = aColor;
    vParams = aParams;
}
)";

const char* kFS = R"(#version 300 es
precision mediump float;

in vec2 vUv;
in vec4 vColor;
in vec4 vParams;

uniform sampler2D uFontTex;
uniform vec3 uTevBlack;

out vec4 FragColor;

void main() {
    float mode = vParams.x;
    float param = vParams.y;
    float alpha = 1.0;

    if (mode > 0.5 && mode < 1.5) {
        // Mode 1: Circle or Ring (vUv in -1..1)
        float d = length(vUv);
        float fw = fwidth(d);
        if (fw < 0.001) fw = 0.005;
        float outer = smoothstep(1.0, 1.0 - fw, d);
        if (param > 0.0) {
            float inner = smoothstep(param - fw, param, d);
            alpha = outer * inner;
        } else {
            alpha = outer;
        }
    } else if (mode > 1.5 && mode < 2.5) {
        // Mode 2: Font glyph texture: sample red channel
        alpha = texture(uFontTex, vUv).r;
    } else if (mode > 2.5 && mode < 3.5) {
        // Mode 3: Iconic Material 3 Settings Cogwheel (⚙)
        float d = length(vUv);
        float fw = fwidth(d);
        if (fw < 0.001) fw = 0.005;
        float angle = atan(vUv.y, vUv.x) + param;
        float teeth = cos(8.0 * angle);
        float rMax = 0.74 + 0.22 * smoothstep(-0.25, 0.25, teeth);
        float outer = smoothstep(rMax, rMax - fw * 1.5, d);
        float inner = smoothstep(0.33 - fw * 1.5, 0.33, d);
        alpha = outer * inner;
    } else if (mode > 3.5 && mode < 4.5) {
        // Mode 4: Material 3 Close 'X' icon
        vec2 p = abs(vUv);
        float lineDist = abs(p.x - p.y) * 0.7071;
        float capDist = max(p.x, p.y);
        float fw = fwidth(lineDist);
        if (fw < 0.001) fw = 0.005;
        float line = smoothstep(0.16, 0.16 - fw, lineDist);
        float box = smoothstep(0.65, 0.65 - fw, capDist);
        alpha = line * box;
    } else if (mode > 4.5 && mode < 5.5) {
        // Mode 5: Spin Cyclone / Galaxy Swirl Glyph (🌀)
        float d = length(vUv);
        float a = atan(vUv.y, vUv.x) + param;
        float aFold = mod(a, 3.14159265);
        float normAngle = clamp((aFold - 0.25) / 2.35, 0.0, 1.0);
        float arcR = mix(0.42, 0.78, normAngle);
        float dArc = abs(d - arcR);
        float thick = mix(0.06, 0.16, normAngle);
        float fw = fwidth(dArc);
        if (fw < 0.001) fw = 0.005;
        float arcAlpha = smoothstep(thick, thick - fw * 1.5, dArc);
        float angleMask = smoothstep(0.12, 0.30, aFold) * smoothstep(2.80, 2.60, aFold);
        alpha = arcAlpha * angleMask;
    } else if (mode > 5.5 && mode < 6.5) {
        // Mode 6: Modern Precision Chevron Arrow (rot in param)
        float ca = cos(param);
        float sa = sin(param);
        vec2 p = vec2(ca * vUv.x - sa * vUv.y, sa * vUv.x + ca * vUv.y);
        vec2 tip = vec2(0.30, 0.0);
        vec2 wing = vec2(-0.30, 0.52);
        vec2 seg = wing - tip;
        vec2 pt = vec2(p.x, abs(p.y)) - tip;
        float t = clamp(dot(pt, seg) / dot(seg, seg), 0.0, 1.0);
        float dLine = length(pt - seg * t);
        float fw = fwidth(dLine);
        if (fw < 0.001) fw = 0.005;
        float strokeW = 0.16;
        alpha = smoothstep(strokeW, strokeW - fw * 1.5, dLine);
    } else if (mode > 6.5 && mode < 7.5) {
        // Mode 7: Modern Minimalist Camera Glyph (📷)
        vec2 p = vUv;
        vec2 bBody = vec2(0.48, 0.32);
        vec2 pBody = p - vec2(0.0, 0.06);
        vec2 dBody = abs(pBody) - bBody;
        float distBody = length(max(dBody, 0.0)) + min(max(dBody.x, dBody.y), 0.0) - 0.10;

        vec2 bTop = vec2(0.18, 0.08);
        vec2 pTop = p - vec2(-0.16, -0.32);
        vec2 dTop = abs(pTop) - bTop;
        float distTop = length(max(dTop, 0.0)) + min(max(dTop.x, dTop.y), 0.0) - 0.05;

        float bodyUnion = min(distBody, distTop);
        float fw = fwidth(length(p));
        if (fw < 0.001) fw = 0.005;
        float fillBody = smoothstep(0.0, -fw * 1.5, bodyUnion);

        float dLens = length(p - vec2(0.0, 0.08));
        float lensHole = smoothstep(0.24 - fw, 0.24, dLens);
        float lensRing = smoothstep(0.24, 0.24 - fw, dLens) * smoothstep(0.15 - fw, 0.15, dLens);
        float lensDot = smoothstep(0.07, 0.07 - fw, dLens);

        float dFlash = length(p - vec2(0.34, -0.12));
        float flashDot = smoothstep(0.05, 0.05 - fw, dFlash);

        alpha = max(fillBody * lensHole * (1.0 - flashDot), max(lensRing, lensDot));
    } else if (mode > 7.5 && mode < 8.5) {
        // Mode 8: 5-Point Super Mario Galaxy Power Star SDF
        float ca = cos(param);
        float sa = sin(param);
        vec2 p = vec2(ca * vUv.x - sa * vUv.y, -(sa * vUv.x + ca * vUv.y));
        const vec2 k1 = vec2(0.809016994375, -0.587785252292);
        const vec2 k2 = vec2(-k1.x, k1.y);
        p.x = abs(p.x);
        p -= 2.0 * max(dot(k1, p), 0.0) * k1;
        p -= 2.0 * max(dot(k2, p), 0.0) * k2;
        p.x = abs(p.x);
        p.y -= 0.84;
        vec2 ba = 0.48 * vec2(-k1.y, k1.x) - vec2(0.0, 0.84);
        float h = clamp(dot(p, ba) / dot(ba, ba), 0.0, 1.0);
        float d = length(p - ba * h) * sign(p.y * ba.x - p.x * ba.y) - 0.04;
        float fw = fwidth(d);
        if (fw < 0.001) fw = 0.005;
        alpha = smoothstep(0.0, -fw, d);
    } else if (mode > 8.5 && mode < 9.5) {
        // Mode 9: 4-Point Cosmic Sparkle / Luma Starburst
        float ca = cos(param);
        float sa = sin(param);
        vec2 p = abs(vec2(ca * vUv.x - sa * vUv.y, sa * vUv.x + ca * vUv.y));
        float crossD = min(p.x, p.y) + 0.16 * (p.x + p.y) - 0.18;
        float d = max(crossD, length(p) - 0.90);
        float fw = fwidth(d);
        if (fw < 0.001) fw = 0.005;
        alpha = smoothstep(0.0, -fw, d);
    } else if (mode > 9.5 && mode < 10.5) {
        // Mode 10: Real SMG RGBA texture (RGB5A3 icons, NumberFont, TitleLogo, B-type buttons)
        vec4 tex = texture(uFontTex, vUv) * vColor;
        if (tex.a <= 0.002) discard;
        FragColor = tex;
        return;
    } else if (mode > 10.5 && mode < 11.5) {
        // Mode 11: Real SMG GX TEV dual-tint IA/I texture (mix(tevBlack, vColor.rgb, t.r), t.a * vColor.a)
        vec4 t = texture(uFontTex, vUv);
        float a = t.a * vColor.a;
        if (a <= 0.002) discard;
        FragColor = vec4(mix(uTevBlack, vColor.rgb, t.r), a);
        return;
    } else if (mode > 11.5 && mode < 12.5) {
        // Mode 12: Real SMG alpha-only tinted texture (MessageFont26 I4, BackArrow I4)
        float a = texture(uFontTex, vUv).a * vColor.a;
        if (a <= 0.002) discard;
        FragColor = vec4(vColor.rgb, a);
        return;
    } else {
        // Mode 0: Rounded rectangle with exact aspect ratio
        if (param > 0.0) {
            vec2 p = abs(vUv);
            float aspect = vParams.z;
            vec2 b = (vParams.w > 0.5) ? vec2(1.0 - param, aspect - param) : vec2(aspect - param, 1.0 - param);
            vec2 d = p - b;
            float dist = length(max(d, 0.0)) - param;
            float fw = fwidth(dist);
            if (fw < 0.001) fw = 0.005;
            alpha = smoothstep(0.0, -fw, dist);
        }
    }

    if (alpha <= 0.002) discard;
    FragColor = vec4(vColor.rgb, vColor.a * alpha);
}
)";

GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        LOGE("Shader compile error: %s", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

}  // namespace

void Settings::load(const std::string& path) {
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return;
    bool sawAspectMode = false;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char key[64];
        float val = 0.0f;
        if (sscanf(line, "%63[^=]=%f", key, &val) == 2) {
            if (!strcmp(key, "show_controls")) showControls = (val > 0.5f);
            else if (!strcmp(key, "fullscreen")) fullscreen = (val > 0.5f);
            else if (!strcmp(key, "aspect_mode")) { aspectMode = std::max(0, std::min(2, (int)(val + 0.5f))); sawAspectMode = true; }
            else if (!strcmp(key, "opacity")) opacity = std::max(0.1f, std::min(1.0f, val));
            else if (!strcmp(key, "scale")) scale = std::max(0.6f, std::min(1.6f, val));
            else if (!strcmp(key, "dynamic_stick")) dynamicStick = (val > 0.5f);
            else if (!strcmp(key, "stick_offset_x")) stickOffsetX = val;
            else if (!strcmp(key, "stick_offset_y")) stickOffsetY = val;
            else if (!strcmp(key, "button_offset_x")) buttonOffsetX = val;
            else if (!strcmp(key, "button_offset_y")) buttonOffsetY = val;
            else if (!strcmp(key, "show_dpad")) showDpad = (val > 0.5f);
            else if (!strcmp(key, "dpad_on_right")) dpadOnRight = (val > 0.5f);
            else if (!strcmp(key, "dpad_offset_x")) dpadOffsetX = val;
            else if (!strcmp(key, "dpad_offset_y")) dpadOffsetY = val;
            else if (!strcmp(key, "right_stick_pointer")) rightStickPointer = (val > 0.5f);
            else if (!strcmp(key, "right_stick_sensitivity")) rightStickSensitivity = std::max(0.50f, std::min(3.00f, val));
            else if (!strcmp(key, "gyro_tilt")) gyroTilt = (val > 0.5f);
            else if (!strcmp(key, "show_fps_counter")) showFpsCounter = (val > 0.5f);
            else if (!strcmp(key, "fps_offset_x")) fpsOffsetX = val;
            else if (!strcmp(key, "fps_offset_y")) fpsOffsetY = val;
            else if (!strcmp(key, "fps_scale")) fpsScale = std::max(0.60f, std::min(2.20f, val));
            else if (!strcmp(key, "fps_limit")) fpsLimit = std::max(30, std::min(60, (int)(val + 0.5f)));
            else if (!strcmp(key, "mod_skip_cutscenes")) modSkipCutscenes = (val > 0.5f);
            else if (!strcmp(key, "mod_infinite_health")) modInfiniteHealth = (val > 0.5f);
            else if (!strcmp(key, "mod_infinite_powerup")) modInfinitePowerup = (val > 0.5f);
            else if (!strcmp(key, "graphics_preset")) graphicsPreset = std::max(0, std::min(4, (int)(val + 0.5f)));
            else if (!strcmp(key, "hd_ui_textures")) hdUiTextures = (val > 0.5f);
            else if (!strcmp(key, "mod_advanced_haptics")) modAdvancedHaptics = (val > 0.5f);
            else if (!strcmp(key, "mod_flight_everywhere")) modFlightEverywhere = (val > 0.5f);
            else if (!strcmp(key, "show_camera_cutout")) showCameraCutout = (val > 0.5f);
            else if (!strcmp(key, "language_index")) languageIndex = std::max(0, std::min(6, (int)(val + 0.5f)));
            else if (!strcmp(key, "player_character")) playerCharacter = (val > 0.5f) ? 1 : 0;
        }
    }
    fclose(f);
    if (!sawAspectMode) {
        aspectMode = fullscreen ? 2 : 0;
    } else {
        fullscreen = (aspectMode == 2);
    }
    LOGI("Loaded settings: show=%d, aspect=%d, op=%.2f, scale=%.2f, dpad=%d, skip=%d, infHp=%d, infPow=%d, hdUi=%d",
         showControls, aspectMode, opacity, scale, showDpad, modSkipCutscenes, modInfiniteHealth, modInfinitePowerup, hdUiTextures);
}

void Settings::save(const std::string& path) const {
    FILE* f = fopen(path.c_str(), "w");
    if (!f) return;
    fprintf(f, "show_controls=%d\n", showControls ? 1 : 0);
    fprintf(f, "fullscreen=%d\n", (aspectMode == 2) ? 1 : 0);
    fprintf(f, "aspect_mode=%d\n", aspectMode);
    fprintf(f, "opacity=%.2f\n", opacity);
    fprintf(f, "scale=%.2f\n", scale);
    fprintf(f, "dynamic_stick=%d\n", dynamicStick ? 1 : 0);
    fprintf(f, "stick_offset_x=%.1f\n", stickOffsetX);
    fprintf(f, "stick_offset_y=%.1f\n", stickOffsetY);
    fprintf(f, "button_offset_x=%.1f\n", buttonOffsetX);
    fprintf(f, "button_offset_y=%.1f\n", buttonOffsetY);
    fprintf(f, "show_dpad=%d\n", showDpad ? 1 : 0);
    fprintf(f, "dpad_on_right=%d\n", dpadOnRight ? 1 : 0);
    fprintf(f, "dpad_offset_x=%.1f\n", dpadOffsetX);
    fprintf(f, "dpad_offset_y=%.1f\n", dpadOffsetY);
    fprintf(f, "right_stick_pointer=%d\n", rightStickPointer ? 1 : 0);
    fprintf(f, "right_stick_sensitivity=%.2f\n", rightStickSensitivity);
    fprintf(f, "gyro_tilt=%d\n", gyroTilt ? 1 : 0);
    fprintf(f, "show_fps_counter=%d\n", showFpsCounter ? 1 : 0);
    fprintf(f, "fps_offset_x=%.1f\n", fpsOffsetX);
    fprintf(f, "fps_offset_y=%.1f\n", fpsOffsetY);
    fprintf(f, "fps_scale=%.2f\n", fpsScale);
    fprintf(f, "fps_limit=%d\n", fpsLimit);
    fprintf(f, "mod_skip_cutscenes=%d\n", modSkipCutscenes ? 1 : 0);
    fprintf(f, "mod_infinite_health=%d\n", modInfiniteHealth ? 1 : 0);
    fprintf(f, "mod_infinite_powerup=%d\n", modInfinitePowerup ? 1 : 0);
    fprintf(f, "graphics_preset=%d\n", graphicsPreset);
    fprintf(f, "hd_ui_textures=%d\n", hdUiTextures ? 1 : 0);
    fprintf(f, "mod_advanced_haptics=%d\n", modAdvancedHaptics ? 1 : 0);
    fprintf(f, "mod_flight_everywhere=%d\n", modFlightEverywhere ? 1 : 0);
    fprintf(f, "show_camera_cutout=%d\n", showCameraCutout ? 1 : 0);
    fprintf(f, "language_index=%d\n", languageIndex);
    fprintf(f, "player_character=%d\n", playerCharacter);
    fclose(f);
    LOGI("Saved settings to %s", path.c_str());
}

UIOverlay::UIOverlay() {
    mPointerX = 0.0f; // Screen center
    mPointerY = 0.0f; // Screen center
    mTabIndicatorY = 0.0f;
    mTabIndicatorH = 0.0f;
    mTabTargetY = 0.0f;
    mTabTargetH = 0.0f;
    mSwAnimShowControls = 1.0f;
    mSwAnimShowDpad = 1.0f;
    mSwAnimCameraCutout = 1.0f;
    mSwAnimHdUi = 1.0f;
    mSwAnimSkipCutscenes = 0.0f;
    mSwAnimInfiniteHp = 0.0f;
    mSwAnimInfinitePowerup = 0.0f;
    mSwAnimHaptics = 0.0f;
    mSwAnimFlightEverywhere = 0.0f;
    mSwAnimFpsCounter = 0.0f;
}

UIOverlay& UIOverlay::get() {
    static UIOverlay sInstance;
    return sInstance;
}

void UIOverlay::setSavePath(const std::string& path) {
    mSavePath = path;
    mSettings.load(path);
    if (!mPlusEdition) {
        mSettings.modSkipCutscenes = false;
        mSettings.modInfiniteHealth = false;
        mSettings.modInfinitePowerup = false;
        mSettings.modFlightEverywhere = false;
        mWarpMenuOpen = false;
    }
    mSwAnimShowControls = mSettings.showControls ? 1.0f : 0.0f;
    mSwAnimShowDpad = mSettings.showDpad ? 1.0f : 0.0f;
    mSwAnimCameraCutout = mSettings.showCameraCutout ? 1.0f : 0.0f;
    port_set_camera_cutout(mSettings.showCameraCutout ? 1 : 0);
    port_set_game_language(mSettings.languageIndex);
    if (mPlusEdition) {
        port_set_player_character(mSettings.playerCharacter);
    }
    mSwAnimHdUi = mSettings.hdUiTextures ? 1.0f : 0.0f;
    mSwAnimSkipCutscenes = mSettings.modSkipCutscenes ? 1.0f : 0.0f;
    mSwAnimInfiniteHp = mSettings.modInfiniteHealth ? 1.0f : 0.0f;
    mSwAnimInfinitePowerup = mSettings.modInfinitePowerup ? 1.0f : 0.0f;
    mSwAnimHaptics = mSettings.modAdvancedHaptics ? 1.0f : 0.0f;
    mSwAnimFlightEverywhere = mSettings.modFlightEverywhere ? 1.0f : 0.0f;
    mSwAnimFpsCounter = mSettings.showFpsCounter ? 1.0f : 0.0f;
}

bool UIOverlay::needsRedraw() {
    float target = mSettingsOpen ? 1.0f : 0.0f;
    if (fabsf(mDrawerAnim - target) > 0.01f) {
        return true;
    }
    if (fabsf(mDrawerScrollY - mDrawerScrollTarget) > 0.5f) {
        return true;
    }
    if (mWarpMenuOpen && fabsf(mWarpScrollY - mWarpScrollTarget) > 0.5f) {
        return true;
    }
    if (mSettingsOpen && mInstallerMode != 0) {
        return true;
    }
    if (mMenuClickEndNs != 0) {
        return true;
    }
    {
        PortGameHudInfo hud{};
        port_game_get_hud_info(&hud);
        int curState = (hud.pauseMenuSelecting ? 4 : 0) | (hud.onTitleScreen ? 2 : 0) | (hud.inMenuMode ? 1 : 0);
        if (curState != mLastMenuMode) {
            mLastMenuMode = curState;
            return true;
        }
        if (hud.pauseMenuSelecting != 0 || hud.onTitleScreen != 0) {
            return true;
        }
    }
    if (fabsf(mTabIndicatorY - mTabTargetY) > 0.5f || fabsf(mTabIndicatorH - mTabTargetH) > 0.5f) {
        return true;
    }
    auto switchActive = [](float cur, bool target) {
        float tgt = target ? 1.0f : 0.0f;
        return fabsf(cur - tgt) > 0.005f;
    };
    if (switchActive(mSwAnimShowControls, mSettings.showControls) ||
        switchActive(mSwAnimShowDpad, mSettings.showDpad) ||
        switchActive(mSwAnimCameraCutout, mSettings.showCameraCutout) ||
        switchActive(mSwAnimHdUi, mSettings.hdUiTextures) ||
        switchActive(mSwAnimSkipCutscenes, mSettings.modSkipCutscenes) ||
        switchActive(mSwAnimInfiniteHp, mSettings.modInfiniteHealth) ||
        switchActive(mSwAnimInfinitePowerup, mSettings.modInfinitePowerup) ||
        switchActive(mSwAnimHaptics, mSettings.modAdvancedHaptics) ||
        switchActive(mSwAnimFlightEverywhere, mSettings.modFlightEverywhere) ||
        switchActive(mSwAnimFpsCounter, mSettings.showFpsCounter)) {
        return true;
    }
    bool d = mDirty;
    mDirty = false;
    return d;
}

void UIOverlay::closeSettings(bool playCloseSe) {
    bool wasRequestedPause = mRequestedPauseOnOpen;
    if (mSettingsOpen) {
        if (playCloseSe && !wasRequestedPause) {
            port_play_ui_se(PORT_UI_SE_CLOSE);
        }
        // Guard the top-right + (Pause) button briefly after exiting settings so
        // Resume button taps or quick double-taps cannot accidentally trigger pause.
        mPauseGuardUntilNs = monotonicNowNs() + 400000000LL; // 400 ms
    }
    if (wasRequestedPause) {
        port_input_request_unpause();
    }
    mOpenedFromPauseMenu = false;
    mRequestedPauseOnOpen = false;
    mSettingsOpen = false;
    mWarpMenuOpen = false;
    mInstallerMode = 0;
    mActiveSliderKind = 0;
    mDirty = true;
    if (!mSavePath.empty()) {
        mSettings.save(mSavePath);
    }
}

void UIOverlay::openSettings() {
    PortGameHudInfo hud{};
    port_game_get_hud_info(&hud);
    if (!mSettingsOpen) {
        if (hud.pauseMenuSelecting) {
            mOpenedFromPauseMenu = true;
            mRequestedPauseOnOpen = false;
            port_play_ui_se(PORT_UI_SE_WINDOW_OPEN);
        } else if (hud.onTitleScreen || hud.inMenuMode) {
            mOpenedFromPauseMenu = false;
            mRequestedPauseOnOpen = false;
            port_play_ui_se(PORT_UI_SE_OPEN);
        } else if (hud.inGame) {
            mOpenedFromPauseMenu = false;
            mRequestedPauseOnOpen = true;
            port_input_request_pause();
        } else {
            mOpenedFromPauseMenu = false;
            mRequestedPauseOnOpen = false;
            port_play_ui_se(PORT_UI_SE_OPEN);
        }
    }
    mSettingsOpen = true;
    mLastStatusProbeNs = 0;
    mDirty = true;
}

bool UIOverlay::isInDirectMenuMode() const {
    PortGameHudInfo hud{};
    port_game_get_hud_info(&hud);
    return (hud.inMenuMode != 0 || hud.onTitleScreen != 0 || hud.pauseMenuSelecting != 0);
}

void UIOverlay::tickMenuTouch(PortPadState& pad, int screenW, int screenH) {
    (void)screenW;
    (void)screenH;
    int64_t now = monotonicNowNs();
    if (mSettingsOpen || mDrawerAnim > 0.05f) {
        mMenuTouchActive = false;
        mMenuPendingClick = false;
        mMenuTouchPointerId = -1;
        mMenuClickStartNs = 0;
        mMenuClickEndNs = 0;
        mMenuClickMask = 0;
        mBtnBackPressed = false;
        mBtnWarpPressed = false;
        return;
    }

    PortGameHudInfo hud{};
    port_game_get_hud_info(&hud);
    bool inMenu = (hud.inMenuMode != 0 || hud.onTitleScreen != 0 || hud.pauseMenuSelecting != 0);
    if (!inMenu) {
        if (mMenuClickEndNs != 0 || mMenuTouchActive) {
            mMenuTouchActive = false;
            mMenuPendingClick = false;
            mMenuTouchPointerId = -1;
            mMenuClickStartNs = 0;
            mMenuClickEndNs = 0;
            mMenuClickMask = 0;
            mBtnBackPressed = false;
            mBtnWarpPressed = false;
            pad.buttons &= ~(0x0800u | 0x0400u);
        }
        return;
    }

    // Keep pointer anchored cleanly at the last tapped menu coordinate and pulse A/B automatically
    pad.connected = 1;
    pad.stickX = 0.0f;
    pad.stickY = 0.0f;
    pad.pointerValid = 1;
    pad.pointerX = mPointerX;
    pad.pointerY = mPointerY;
    pad.pointerDist = 2.0f;

    if (mMenuClickEndNs != 0) {
        if (now >= mMenuClickEndNs) {
            pad.buttons &= ~mMenuClickMask;
            mMenuClickStartNs = 0;
            mMenuClickEndNs = 0;
            mMenuClickMask = 0;
            mBtnBackPressed = false;
        } else if (now >= mMenuClickStartNs) {
            pad.buttons |= mMenuClickMask;
        } else {
            // Hover dwell window: let ButtonPaneController enter Pointing state first!
            pad.buttons &= ~mMenuClickMask;
        }
        mDirty = true;
    }
}

void UIOverlay::openInstallerView(int mode) {
    if (!mSettingsOpen) {
        port_play_ui_se(PORT_UI_SE_OPEN);
    }
    mSettingsOpen = true;
    mWarpMenuOpen = false;
    mInstallerMode = (mode == 2) ? 2 : 1;
    mDrawerScrollY = 0.0f;
    mDrawerScrollTarget = 0.0f;
    mLastStatusProbeNs = 0;
    mLastCookerPollNs = 0;
    mDirty = true;
}

void UIOverlay::setPointer(float x, float y) {
    mPointerX = std::max(-1.0f, std::min(1.0f, x));
    mPointerY = std::max(-1.0f, std::min(1.0f, y));
}

void UIOverlay::setFps(float fps) {
    mCurrentFps = std::max(0.0f, fps);
    int rounded = (int)lroundf(mCurrentFps);
    if (rounded != mDisplayedFps) {
        mDisplayedFps = rounded;
        if (mSettings.showFpsCounter) {
            mDirty = true;
        }
    }
}

void UIOverlay::computeFpsRect(int screenW, int screenH, float& outX, float& outY, float& outW, float& outH, float& outBaseW) const {
    float w = (float)screenW;
    float h = (float)screenH;
    float uiScale = h / 650.0f;
    float fpsScale = std::max(0.60f, std::min(2.20f, mSettings.fpsScale));
    float fs = uiScale * fpsScale;

    const ui_font::Face& face = ui_font::kFaces[0];
    float refW = 0.0f;
    for (const char* p = "888 FPS"; *p; p++) {
        char ch = *p;
        if (ch >= 32 && ch < 127) {
            refW += (face.glyphs[ch - 32].advance * 0.25f) * (0.34f * uiScale);
        }
    }
    outBaseW = std::max(84.0f * uiScale, refW + 33.0f * uiScale);
    outW = outBaseW * fpsScale;
    outH = 28.0f * fs;

    float cutoutInset = mSettings.showCameraCutout ? 0.0f : (42.0f * uiScale);
    float baseX = 70.0f * uiScale + cutoutInset;
    float baseY = 26.0f * uiScale;
    float minX = 6.0f * uiScale;
    float minY = 6.0f * uiScale;
    float maxX = std::max(minX, w - outW - 6.0f * uiScale);
    float maxY = std::max(minY, h - outH - 6.0f * uiScale);
    outX = std::max(minX, std::min(maxX, baseX + mSettings.fpsOffsetX));
    outY = std::max(minY, std::min(maxY, baseY + mSettings.fpsOffsetY));
}

bool UIOverlay::init() {
    if (mInitialized) return true;

    GLuint vs = compileShader(GL_VERTEX_SHADER, kVS);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, kFS);
    if (!vs || !fs) return false;

    mProg = glCreateProgram();
    glAttachShader(mProg, vs);
    glAttachShader(mProg, fs);
    glLinkProgram(mProg);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint ok = 0;
    glGetProgramiv(mProg, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetProgramInfoLog(mProg, sizeof(log), nullptr, log);
        LOGE("UI program link error: %s", log);
        return false;
    }

    mProjLoc = glGetUniformLocation(mProg, "uProj");
    mTevBlackLoc = glGetUniformLocation(mProg, "uTevBlack");
    GLint fontLoc = glGetUniformLocation(mProg, "uFontTex");
    if (fontLoc >= 0) {
        glUseProgram(mProg);
        glUniform1i(fontLoc, 0);
    }

    glGenVertexArrays(kNumVbos, mVaos);
    glGenBuffers(kNumVbos, mVbos);
    for (int i = 0; i < kNumVbos; i++) {
        mVboCaps[i] = 0;
        glBindVertexArray(mVaos[i]);
        glBindBuffer(GL_ARRAY_BUFFER, mVbos[i]);

        // layout 0: pos (vec2)
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(UIVertex), (void*)offsetof(UIVertex, x));

        // layout 1: uv (vec2)
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(UIVertex), (void*)offsetof(UIVertex, u));

        // layout 2: color (vec4)
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(UIVertex), (void*)offsetof(UIVertex, r));

        // layout 3: params (vec4)
        glEnableVertexAttribArray(3);
        glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(UIVertex), (void*)offsetof(UIVertex, mode));
    }

    glBindVertexArray(0);

    // Decode font atlas into GL_R8 texture
    const ui_font::Face& face = ui_font::kFaces[0]; // size 40 Inter Bold
    mAtlasW = face.width;
    mAtlasH = face.height;

    std::vector<uint8_t> packed;
    uint32_t bits = 0;
    int nbits = 0;
    for (const char* p = face.atlas; *p; p++) {
        int v = base64Val(*p);
        if (v < 0) continue;
        bits = (bits << 6) | (uint32_t)v;
        nbits += 6;
        if (nbits >= 8) {
            nbits -= 8;
            packed.push_back((uint8_t)(bits >> nbits));
        }
    }

    std::vector<uint8_t> coverage((size_t)face.width * face.height, 0);
    for (size_t i = 0; i < coverage.size(); i++) {
        uint8_t b = (i / 2 < packed.size()) ? packed[i / 2] : 0;
        coverage[i] = (uint8_t)(((i & 1) ? (b & 15) : (b >> 4)) * 17);
    }

    glGenTextures(1, &mFontTex);
    glBindTexture(GL_TEXTURE_2D, mFontTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, face.width, face.height, 0, GL_RED, GL_UNSIGNED_BYTE, coverage.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    mInitialized = true;
    LOGI("Mobile UI initialized successfully (Atlas %dx%d)", mAtlasW, mAtlasH);
    return true;
}

bool UIOverlay::handleInput(const AInputEvent* event, PortPadState& pad,
                            int screenW, int screenH, int vpX, int vpY, int vpW, int vpH) {
    int32_t eventType = AInputEvent_getType(event);
    if (eventType != AINPUT_EVENT_TYPE_MOTION) {
        return false;
    }

    int32_t actionWithIndex = AMotionEvent_getAction(event);
    int32_t action = actionWithIndex & AMOTION_EVENT_ACTION_MASK;
    int32_t pointerIndex = (actionWithIndex & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;
    size_t pointerCount = AMotionEvent_getPointerCount(event);

    auto resetLiveTouchState = [&]() {
        mStickPointerId = -1;
        mStickKnobX = mStickBaseX;
        mStickKnobY = mStickBaseY;
        pad.stickX = 0.0f;
        pad.stickY = 0.0f;
        pad.buttons = 0;
        mBtnAPressed = mBtnBPressed = mBtnZPressed = mBtnSpinPressed = mBtnPlusPressed = false;
        mBtnDpadLeft = mBtnDpadRight = mBtnDpadUp = mBtnDpadDown = false;
    };

    // A fresh primary touch down begins a new gesture, clearing prior modal-exit suppression.
    if (action == AMOTION_EVENT_ACTION_DOWN) {
        mSuppressTouchUntilUp = false;
    }
    if (mSuppressTouchUntilUp) {
        if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
            mSuppressTouchUntilUp = false;
        }
        resetLiveTouchState();
        mDirty = true;
        return true;
    }

    // Responsive scaling based on screen height (clamped cleanly for narrower panels)
    float baseDpi = (float)screenH / 650.0f;
    float uiScale = std::min(baseDpi, (float)screenW / 1060.0f);
    float scale = baseDpi * mSettings.scale;
    float w = (float)screenW;
    float h = (float)screenH;

    // Settings Trigger Cogwheel (Top-Left Edge)
    float tabW = 56.0f * baseDpi;
    float tabH = 48.0f * baseDpi;
    float tabY = 22.0f * baseDpi;

    // Settings buttons belong strictly on Title Screen & Pause Menu (NEVER floating during active gameplay!)
    if (!mSettingsOpen && mDrawerAnim < 0.15f) {
        PortGameHudInfo hud{};
        port_game_get_hud_info(&hud);
        int64_t now = monotonicNowNs();
        float px = AMotionEvent_getX(event, pointerIndex);
        float py = AMotionEvent_getY(event, pointerIndex);
        int32_t pid = AMotionEvent_getPointerId(event, pointerIndex);

        auto mapToPointer = [&](float tx, float ty) {
            if (vpW > 0 && vpH > 0) {
                mPointerX = std::max(-1.0f, std::min(1.0f, ((tx - vpX) / (float)vpW) * 2.0f - 1.0f));
                mPointerY = std::max(-1.0f, std::min(1.0f, ((ty - vpY) / (float)vpH) * 2.0f - 1.0f));
            }
        };

        auto scheduleMenuPulse = [&](uint32_t mask, int64_t dwellNs, int64_t holdNs) {
            mMenuClickMask = mask;
            mMenuClickStartNs = now + dwellNs;
            mMenuClickEndNs = mMenuClickStartNs + holdNs;
            mDirty = true;
        };

        // 1. Title Screen: Settings button (top-right) + tap anywhere else to start!
        if (hud.onTitleScreen) {
            resetLiveTouchState();
            float btnW = 166.0f * uiScale;
            float btnH = 48.0f * uiScale;
            float bx1 = w - 24.0f * uiScale;
            float bx0 = bx1 - btnW;
            float by0 = 22.0f * uiScale;
            float by1 = by0 + btnH;

            if (action == AMOTION_EVENT_ACTION_DOWN || action == AMOTION_EVENT_ACTION_POINTER_DOWN) {
                if (px >= bx0 - 8.0f * uiScale && px <= bx1 + 8.0f * uiScale &&
                    py >= by0 - 8.0f * uiScale && py <= by1 + 8.0f * uiScale) {
                    mBtnCfgPressed = true;
                    openSettings();
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                    return true;
                }
                // Tap anywhere on Title Screen to start (Plus: A; Vanilla: A + B!)
                uint32_t startMask = mPlusEdition ? 0x0800u : (0x0800u | 0x0400u);
                scheduleMenuPulse(startMask, 0, 160000000LL);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                return true;
            } else if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
                mBtnCfgPressed = false;
            }
            return true;
        }

        // 2. Real Pause Menu: Settings (+ Galaxy Warp in Plus) at bottom + direct tap on SMG PauseMenu buttons!
        if (hud.pauseMenuSelecting) {
            resetLiveTouchState();
            float pH = 48.0f * uiScale;
            float pY0 = h - pH - 20.0f * uiScale;
            float pY1 = pY0 + pH;
            if (action == AMOTION_EVENT_ACTION_DOWN || action == AMOTION_EVENT_ACTION_POINTER_DOWN) {
                if (py >= pY0 - 8.0f * uiScale && py <= pY1 + 8.0f * uiScale) {
                    if (mPlusEdition) {
                        float btnW = 174.0f * uiScale;
                        float gap = 16.0f * uiScale;
                        float x0 = w * 0.5f - btnW - gap * 0.5f;
                        float wx0 = w * 0.5f + gap * 0.5f;
                        if (px >= x0 && px <= x0 + btnW) {
                            mBtnCfgPressed = true;
                            openSettings();
                            mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                            return true;
                        }
                        if (px >= wx0 && px <= wx0 + btnW) {
                            mBtnWarpPressed = true;
                            openSettings();
                            mWarpMenuOpen = true;
                            mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                            return true;
                        }
                    } else {
                        float btnW = 192.0f * uiScale;
                        float x0 = (w - btnW) * 0.5f;
                        if (px >= x0 && px <= x0 + btnW) {
                            mBtnCfgPressed = true;
                            openSettings();
                            mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                            return true;
                        }
                    }
                }
                mapToPointer(px, py);
                mMenuTouchActive = true;
                mMenuPendingClick = true;
                mMenuTouchPointerId = pid;
                mMenuTouchStartX = px;
                mMenuTouchStartY = py;
                mMenuTouchDownNs = now;
                pad.pointerValid = 1;
                pad.pointerX = mPointerX;
                pad.pointerY = mPointerY;
                pad.pointerDist = 2.0f;
                return true;
            }
            if (action == AMOTION_EVENT_ACTION_MOVE && mMenuTouchActive) {
                mapToPointer(px, py);
                float dx = px - mMenuTouchStartX, dy = py - mMenuTouchStartY;
                if (dx * dx + dy * dy > (26.0f * baseDpi) * (26.0f * baseDpi)) {
                    mMenuPendingClick = false;
                }
                pad.pointerValid = 1;
                pad.pointerX = mPointerX;
                pad.pointerY = mPointerY;
                return true;
            }
            if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
                mBtnCfgPressed = false;
                mBtnWarpPressed = false;
                if (action == AMOTION_EVENT_ACTION_UP && mMenuTouchActive && mMenuPendingClick &&
                    (now - mMenuTouchDownNs) < 700000000LL) {
                    int64_t elapsed = now - mMenuTouchDownNs;
                    int64_t dwell = std::max<int64_t>(0, 50000000LL - elapsed);
                    scheduleMenuPulse(0x0800u, dwell, 100000000LL);
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                }
                mMenuTouchActive = false;
                mMenuPendingClick = false;
                mMenuTouchPointerId = -1;
                pad.pointerValid = 1;
                pad.pointerX = mPointerX;
                pad.pointerY = mPointerY;
                return true;
            }
            return true;
        }

        // 3. All other SMG interactive UI menus (File Select, Scenario Select, Yes/No, Galaxy Map, Picture Book, etc.):
        // Hide virtual controls and tap directly on buttons like a native mobile game!
        if (hud.inMenuMode) {
            resetLiveTouchState();
            float backW = 132.0f * uiScale;
            float backH = 46.0f * uiScale;
            float backX0 = 20.0f * uiScale;
            float backY0 = h - backH - 20.0f * uiScale;
            if (action == AMOTION_EVENT_ACTION_DOWN || action == AMOTION_EVENT_ACTION_POINTER_DOWN) {
                if (px >= backX0 - 6.0f * uiScale && px <= backX0 + backW + 6.0f * uiScale &&
                    py >= backY0 - 6.0f * uiScale && py <= backY0 + backH + 6.0f * uiScale) {
                    mBtnBackPressed = true;
                    scheduleMenuPulse(0x0400u, 0, 110000000LL); // WPAD_BUTTON_B (Back / Cancel)
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                    return true;
                }
                mapToPointer(px, py);
                mMenuTouchActive = true;
                mMenuPendingClick = true;
                mMenuTouchPointerId = pid;
                mMenuTouchStartX = px;
                mMenuTouchStartY = py;
                mMenuTouchDownNs = now;
                pad.pointerValid = 1;
                pad.pointerX = mPointerX;
                pad.pointerY = mPointerY;
                pad.pointerDist = 2.0f;
                return true;
            }
            if (action == AMOTION_EVENT_ACTION_MOVE && mMenuTouchActive) {
                mapToPointer(px, py);
                float dx = px - mMenuTouchStartX, dy = py - mMenuTouchStartY;
                if (dx * dx + dy * dy > (26.0f * baseDpi) * (26.0f * baseDpi)) {
                    mMenuPendingClick = false;
                }
                pad.pointerValid = 1;
                pad.pointerX = mPointerX;
                pad.pointerY = mPointerY;
                return true;
            }
            if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
                if (action == AMOTION_EVENT_ACTION_UP && mMenuTouchActive && mMenuPendingClick &&
                    (now - mMenuTouchDownNs) < 700000000LL) {
                    int64_t elapsed = now - mMenuTouchDownNs;
                    int64_t dwell = std::max<int64_t>(0, 50000000LL - elapsed);
                    scheduleMenuPulse(0x0800u, dwell, 100000000LL);
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                }
                mMenuTouchActive = false;
                mMenuPendingClick = false;
                mMenuTouchPointerId = -1;
                pad.pointerValid = 1;
                pad.pointerX = mPointerX;
                pad.pointerY = mPointerY;
                return true;
            }
            return true;
        }
        (void)tabW;
        (void)tabH;
        (void)tabY;
    } else if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
        mBtnCfgPressed = false;
        mBtnBackPressed = false;
        mBtnWarpPressed = false;
    }

    // Handle Edit Layout Mode
    if (mEditLayoutMode) {
        if (action == AMOTION_EVENT_ACTION_DOWN || action == AMOTION_EVENT_ACTION_POINTER_DOWN) {
            float px = AMotionEvent_getX(event, pointerIndex);
            float py = AMotionEvent_getY(event, pointerIndex);

            // Check Top buttons: Save or Reset
            float saveBtnX = w * 0.5f - 110.0f, saveBtnY = 50.0f;
            if (px >= saveBtnX && px <= saveBtnX + 100.0f && py >= saveBtnY && py <= saveBtnY + 50.0f) {
                mEditLayoutMode = false;
                mSuppressTouchUntilUp = true;
                resetLiveTouchState();
                if (!mSavePath.empty()) mSettings.save(mSavePath);
                mDirty = true;
                return true;
            }
            float rstBtnX = w * 0.5f + 10.0f, rstBtnY = 50.0f;
            if (px >= rstBtnX && px <= rstBtnX + 100.0f && py >= rstBtnY && py <= rstBtnY + 50.0f) {
                mSettings.stickOffsetX = 0.0f;
                mSettings.stickOffsetY = 0.0f;
                mSettings.buttonOffsetX = 0.0f;
                mSettings.buttonOffsetY = 0.0f;
                mSettings.dpadOffsetX = 0.0f;
                mSettings.dpadOffsetY = 0.0f;
                mSettings.fpsOffsetX = 0.0f;
                mSettings.fpsOffsetY = 0.0f;
                mSettings.fpsScale = 1.0f;
                if (!mSavePath.empty()) mSettings.save(mSavePath);
                mDirty = true;
                return true;
            }

            if (mSettings.showFpsCounter) {
                float fpsX, fpsY, fpsW, fpsH, fpsBaseW;
                computeFpsRect(screenW, screenH, fpsX, fpsY, fpsW, fpsH, fpsBaseW);
                float handleX = fpsX + fpsW + 2.0f * uiScale;
                float handleY = fpsY + fpsH + 2.0f * uiScale;
                float dHandle2 = (px - handleX) * (px - handleX) + (py - handleY) * (py - handleY);
                if (dHandle2 <= (28.0f * uiScale) * (28.0f * uiScale)) {
                    mDraggingCluster = 5; // FPS resize handle
                    mDragStartX = px;
                    mDragStartY = py;
                    mInitialFpsScale = mSettings.fpsScale;
                    mFpsBasePillW = fpsBaseW;
                    mDirty = true;
                    return true;
                }
                if (px >= fpsX - 14.0f * uiScale && px <= fpsX + fpsW + 14.0f * uiScale &&
                    py >= fpsY - 14.0f * uiScale && py <= fpsY + fpsH + 14.0f * uiScale) {
                    float cutoutInset = mSettings.showCameraCutout ? 0.0f : (42.0f * uiScale);
                    float baseX = 70.0f * uiScale + cutoutInset;
                    float baseY = 26.0f * uiScale;
                    mDraggingCluster = 4; // FPS position
                    mDragStartX = px;
                    mDragStartY = py;
                    mInitialFpsOfsX = fpsX - baseX;
                    mInitialFpsOfsY = fpsY - baseY;
                    mDirty = true;
                    return true;
                }
            }

            // Start dragging stick cluster, button cluster, or D-Pad cluster
            if (mSettings.showControls) {
                float cutoutInset = mSettings.showCameraCutout ? 0.0f : (42.0f * uiScale);
                float baseDpadX = mSettings.dpadOnRight ? (w - 380.0f * scale - cutoutInset) : (140.0f * scale + cutoutInset);
                float baseDpadY = mSettings.dpadOnRight ? (h - 220.0f * scale) : (h - 390.0f * scale);
                float curDpadX = baseDpadX + mSettings.dpadOffsetX;
                float curDpadY = baseDpadY + mSettings.dpadOffsetY;

                float curStickX = 175.0f * scale + cutoutInset + mSettings.stickOffsetX;
                float curStickY = h - 175.0f * scale + mSettings.stickOffsetY;

                float dDpad2 = (px - curDpadX) * (px - curDpadX) + (py - curDpadY) * (py - curDpadY);
                float dStick2 = (px - curStickX) * (px - curStickX) + (py - curStickY) * (py - curStickY);

                if (mSettings.showDpad && dDpad2 <= (95.0f * scale) * (95.0f * scale)) {
                    mDraggingCluster = 3; // D-Pad
                    mDragStartX = px;
                    mDragStartY = py;
                    mInitialDpadOfsX = mSettings.dpadOffsetX;
                    mInitialDpadOfsY = mSettings.dpadOffsetY;
                } else if (dStick2 <= (140.0f * scale) * (140.0f * scale) || px < w * 0.40f) {
                    mDraggingCluster = 1; // stick
                    mDragStartX = px;
                    mDragStartY = py;
                    mInitialStickOfsX = mSettings.stickOffsetX;
                    mInitialStickOfsY = mSettings.stickOffsetY;
                } else {
                    mDraggingCluster = 2; // button cluster
                    mDragStartX = px;
                    mDragStartY = py;
                    mInitialBtnOfsX = mSettings.buttonOffsetX;
                    mInitialBtnOfsY = mSettings.buttonOffsetY;
                }
            }
            mDirty = true;
            return true;
        } else if (action == AMOTION_EVENT_ACTION_MOVE) {
            float px = AMotionEvent_getX(event, 0);
            float py = AMotionEvent_getY(event, 0);
            if (mDraggingCluster == 1) {
                mSettings.stickOffsetX = mInitialStickOfsX + (px - mDragStartX);
                mSettings.stickOffsetY = mInitialStickOfsY + (py - mDragStartY);
            } else if (mDraggingCluster == 2) {
                mSettings.buttonOffsetX = mInitialBtnOfsX + (px - mDragStartX);
                mSettings.buttonOffsetY = mInitialBtnOfsY + (py - mDragStartY);
            } else if (mDraggingCluster == 3) {
                mSettings.dpadOffsetX = mInitialDpadOfsX + (px - mDragStartX);
                mSettings.dpadOffsetY = mInitialDpadOfsY + (py - mDragStartY);
            } else if (mDraggingCluster == 4) {
                float cutoutInset = mSettings.showCameraCutout ? 0.0f : (42.0f * uiScale);
                float baseX = 70.0f * uiScale + cutoutInset;
                float baseY = 26.0f * uiScale;
                float fpsX, fpsY, fpsW, fpsH, fpsBaseW;
                computeFpsRect(screenW, screenH, fpsX, fpsY, fpsW, fpsH, fpsBaseW);
                float minX = 6.0f * uiScale;
                float minY = 6.0f * uiScale;
                float maxX = std::max(minX, w - fpsW - 6.0f * uiScale);
                float maxY = std::max(minY, h - fpsH - 6.0f * uiScale);
                mSettings.fpsOffsetX = std::max(minX - baseX, std::min(maxX - baseX, mInitialFpsOfsX + (px - mDragStartX)));
                mSettings.fpsOffsetY = std::max(minY - baseY, std::min(maxY - baseY, mInitialFpsOfsY + (py - mDragStartY)));
            } else if (mDraggingCluster == 5) {
                float dx = px - mDragStartX;
                float dy = py - mDragStartY;
                float newScale = mInitialFpsScale + (dx + dy * 0.5f) / std::max(40.0f, mFpsBasePillW);
                mSettings.fpsScale = std::max(0.60f, std::min(2.20f, newScale));
            }
            mDirty = true;
            return true;
        } else if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
            mDraggingCluster = 0;
            if (!mSavePath.empty()) mSettings.save(mSavePath);
            mDirty = true;
            return true;
        }
        return true;
    }

    // Handle Full-Screen Observatory Settings Touches (Hitbox-driven)
    if (mSettingsOpen) {
        auto applySliderAtX = [&](int sliderKind, float x, float trackX0, float trackX1) {
            float t = std::max(0.0f, std::min(1.0f, (x - trackX0) / std::max(1.0f, trackX1 - trackX0)));
            if (sliderKind == HIT_SLIDER_SENSITIVITY) {
                float rawSens = 0.50f + t * 2.50f;
                float newSens = std::max(0.50f, std::min(3.00f, roundf(rawSens * 20.0f) * 0.05f));
                if (fabsf(newSens - mSettings.rightStickSensitivity) > 0.001f) {
                    if ((int)lroundf(newSens * 10.0f) != (int)lroundf(mSettings.rightStickSensitivity * 10.0f)) {
                        mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                        port_play_ui_se(PORT_UI_SE_TICK);
                    }
                    mSettings.rightStickSensitivity = newSens;
                }
            } else if (sliderKind == HIT_SLIDER_FPS_LIMIT) {
                int newLimit = std::max(30, std::min(60, (int)lroundf(30.0f + t * 30.0f)));
                if (newLimit != mSettings.fpsLimit) {
                    mSettings.fpsLimit = newLimit;
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                    port_play_ui_se(PORT_UI_SE_TICK);
                }
            } else if (sliderKind == HIT_SLIDER_LANGUAGE) {
                int newLang = std::max(0, std::min(6, (int)(t * 6.0f + 0.5f)));
                if (newLang != mSettings.languageIndex) {
                    mSettings.languageIndex = newLang;
                    port_set_game_language(newLang);
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                    port_play_ui_se(PORT_UI_SE_TICK);
                }
            }
            mDirty = true;
        };

        auto dismissSettings = [&](bool playCloseSe) {
            closeSettings(playCloseSe);
            mSuppressTouchUntilUp = (action != AMOTION_EVENT_ACTION_UP && action != AMOTION_EVENT_ACTION_CANCEL);
            resetLiveTouchState();
        };

        auto executeHit = [&](const UiHitbox& hb) {
            bool saveNow = false;
            switch (hb.kind) {
            case HIT_CLOSE:
                dismissSettings(true);
                return;
            case HIT_DONATE:
                port_open_url("https://ko-fi.com/sebsies");
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                return;
            case HIT_CHECK_UPDATES:
                port_open_url("https://github.com/sebsies/GalaxyMobile/releases/latest");
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                return;
            case HIT_TAB:
                if (hb.arg0 != mSettingsTab) {
                    mSettingsTab = hb.arg0;
                    mDrawerScrollY = 0.0f;
                    mDrawerScrollTarget = 0.0f;
                    mLastStatusProbeNs = 0;
                    port_play_ui_se(PORT_UI_SE_TAB);
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                }
                break;
            case HIT_WARP_BACK:
                mWarpMenuOpen = false;
                port_play_ui_se(PORT_UI_SE_CANCEL);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_WARP_CAT: {
                int newCat = hb.arg0;
                if (newCat >= 0 && newCat < 8) {
                    mWarpCategoryIndex = newCat;
                    mWarpScrollY = 0.0f;
                    mWarpScrollTarget = 0.0f;
                    if (newCat != 0 && kGalaxies[mWarpSelectedGalaxy].category != newCat) {
                        for (int i = 0; i < kNumGalaxies; i++) {
                            if (kGalaxies[i].category == newCat) {
                                mWarpSelectedGalaxy = i;
                                mWarpSelectedScenario = 1;
                                break;
                            }
                        }
                    }
                    port_play_ui_se(PORT_UI_SE_TAB);
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                }
                break;
            }
            case HIT_WARP_SCENARIO:
                mWarpSelectedGalaxy = hb.arg0;
                mWarpSelectedScenario = hb.arg1;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_WARP_QUICK: {
                mWarpSelectedGalaxy = hb.arg0;
                int clampedSc = std::max(1, std::min(mWarpSelectedScenario, kGalaxies[hb.arg0].maxScenarios));
                port_request_warp(kGalaxies[hb.arg0].stageName, clampedSc);
                port_play_ui_se(PORT_UI_SE_WARP);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                dismissSettings(false);
                return;
            }
            case HIT_WARP_CARD:
                mWarpSelectedGalaxy = hb.arg0;
                if (mWarpSelectedScenario > kGalaxies[hb.arg0].maxScenarios) {
                    mWarpSelectedScenario = 1;
                }
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_WARP_LAUNCH:
                if (mWarpSelectedGalaxy >= 0 && mWarpSelectedGalaxy < kNumGalaxies) {
                    int clampedSc = std::max(1, std::min(mWarpSelectedScenario, kGalaxies[mWarpSelectedGalaxy].maxScenarios));
                    port_request_warp(kGalaxies[mWarpSelectedGalaxy].stageName, clampedSc);
                }
                port_play_ui_se(PORT_UI_SE_WARP);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                dismissSettings(false);
                return;
            case HIT_TOGGLE_SHOW_CONTROLS:
                mSettings.showControls = !mSettings.showControls;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_TOGGLE_SHOW_DPAD:
                mSettings.showDpad = !mSettings.showDpad;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_SEG_DPAD_SIDE:
                mSettings.dpadOnRight = (hb.arg0 != 0);
                mSettings.dpadOffsetX = 0.0f;
                mSettings.dpadOffsetY = 0.0f;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_SEG_STICK_MODE:
                mSettings.dynamicStick = (hb.arg0 == 0);
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_SEG_OPACITY: {
                static const float kOps[4] = {0.25f, 0.50f, 0.75f, 1.00f};
                int idx = std::max(0, std::min(3, hb.arg0));
                mSettings.opacity = kOps[idx];
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            }
            case HIT_SEG_BTN_SIZE: {
                static const float kSizes[3] = {0.85f, 1.00f, 1.25f};
                int idx = std::max(0, std::min(2, hb.arg0));
                mSettings.scale = kSizes[idx];
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            }
            case HIT_LAYOUT_EDIT:
                mSettingsOpen = false;
                mEditLayoutMode = true;
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_LAYOUT_RESET:
                mSettings.stickOffsetX = 0.0f;
                mSettings.stickOffsetY = 0.0f;
                mSettings.buttonOffsetX = 0.0f;
                mSettings.buttonOffsetY = 0.0f;
                mSettings.dpadOffsetX = 0.0f;
                mSettings.dpadOffsetY = 0.0f;
                port_play_ui_se(PORT_UI_SE_CANCEL);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_SEG_RIGHT_STICK_MODE:
                mSettings.rightStickPointer = (hb.arg0 == 0);
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_SEG_TILT_MODE:
                mSettings.gyroTilt = (hb.arg0 == 0);
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_SEG_ASPECT_MODE:
                mSettings.aspectMode = std::max(0, std::min(2, hb.arg0));
                mSettings.fullscreen = (mSettings.aspectMode == 2);
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_TOGGLE_CAMERA_CUTOUT:
                mSettings.showCameraCutout = !mSettings.showCameraCutout;
                port_set_camera_cutout(mSettings.showCameraCutout ? 1 : 0);
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_SEG_RESOLUTION:
                mSettings.graphicsPreset = std::max(0, std::min(4, hb.arg0));
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_TOGGLE_HD_UI:
                mSettings.hdUiTextures = !mSettings.hdUiTextures;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_TOGGLE_FPS_COUNTER:
                mSettings.showFpsCounter = !mSettings.showFpsCounter;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_STEP_FPS_SCALE:
                if (hb.arg0 < 0) {
                    mSettings.fpsScale = std::max(0.60f, mSettings.fpsScale - 0.10f);
                } else if (hb.arg0 > 0) {
                    mSettings.fpsScale = std::min(2.20f, mSettings.fpsScale + 0.10f);
                } else {
                    mSettings.fpsScale = 1.00f;
                }
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_FPS_EDIT:
                mSettings.showFpsCounter = true;
                mSwAnimFpsCounter = 1.0f;
                mSettingsOpen = false;
                mEditLayoutMode = true;
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_FPS_RESET:
                mSettings.fpsOffsetX = 0.0f;
                mSettings.fpsOffsetY = 0.0f;
                mSettings.fpsScale = 1.0f;
                port_play_ui_se(PORT_UI_SE_CANCEL);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_TOGGLE_SKIP_CUTSCENES:
                mSettings.modSkipCutscenes = !mSettings.modSkipCutscenes;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_TOGGLE_INF_HP:
                mSettings.modInfiniteHealth = !mSettings.modInfiniteHealth;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_TOGGLE_INF_POWERUP:
                mSettings.modInfinitePowerup = !mSettings.modInfinitePowerup;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_TOGGLE_FLIGHT:
                mSettings.modFlightEverywhere = !mSettings.modFlightEverywhere;
                if (mSettings.modFlightEverywhere) {
                    port_request_powerup(6);
                } else if (port_get_current_powerup() == 7) {
                    port_request_powerup(0);
                }
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_POWERUP_MORPH:
                port_request_powerup(hb.arg0);
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_OPEN_WARP:
                mWarpMenuOpen = true;
                mWarpScrollY = 0.0f;
                mWarpScrollTarget = 0.0f;
                port_play_ui_se(PORT_UI_SE_WINDOW_OPEN);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_UNLOCK_SPIN:
                port_request_unlock_spin();
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_SEG_CHARACTER:
                if (hb.arg0 != mSettings.playerCharacter) {
                    mSettings.playerCharacter = hb.arg0;
                    port_request_character_change(hb.arg0);
                }
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_TOGGLE_HAPTICS:
                mSettings.modAdvancedHaptics = !mSettings.modAdvancedHaptics;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_OPEN_INSTALLER:
                mLastStatusProbeNs = 0;
                port_open_installer();
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_OPEN_MOD_INSTALLER:
                mLastStatusProbeNs = 0;
                port_open_mod_installer();
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_TOGGLE_MOD: {
                PortModInfo info{};
                if (port_mods_get(hb.arg0, &info)) {
                    port_mods_set_enabled(info.id, info.enabled ? 0 : 1);
                    mLastStatusProbeNs = 0;
                    port_play_ui_se(PORT_UI_SE_TICK);
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                }
                break;
            }
            case HIT_INSTALL_PLUS:
                mLastStatusProbeNs = 0;
                port_install_plus();
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_SHARE_LOG:
                port_share_log();
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_EXPORT_SAVE:
                mLastStatusProbeNs = 0;
                port_export_save();
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_IMPORT_SAVE:
                mLastStatusProbeNs = 0;
                port_import_save();
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_NET_DISCONNECT:
                port_net_disconnect();
                port_play_ui_se(PORT_UI_SE_CANCEL);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_SEG_NET_MODE:
                port_net_set_mode(hb.arg0);
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_NET_HOST_TOGGLE:
                if (port_net_get_role() == 1) {
                    port_net_disconnect();
                    port_play_ui_se(PORT_UI_SE_CANCEL);
                } else {
                    if (mSettings.playerCharacter != 0) {
                        mSettings.playerCharacter = 0;
                        port_request_character_change(0);
                    } else {
                        port_set_player_character(0);
                    }
                    port_net_start_host(24601, port_net_get_mode(), "Galaxy Room");
                    port_play_ui_se(PORT_UI_SE_DECIDE);
                }
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_NET_REFRESH:
                port_net_refresh_discovery();
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_NET_JOIN_HOST: {
                PortLanHostInfo hosts[3];
                int n = port_net_get_lan_hosts(hosts, 3);
                if (hb.arg0 >= 0 && hb.arg0 < n) {
                    if (mSettings.playerCharacter != 1) {
                        mSettings.playerCharacter = 1;
                        port_request_character_change(1);
                    } else {
                        port_set_player_character(1);
                    }
                    port_net_connect(hosts[hb.arg0].ip, hosts[hb.arg0].port);
                    port_play_ui_se(PORT_UI_SE_DECIDE);
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                    saveNow = true;
                }
                break;
            }
            case HIT_NET_DIRECT_CONNECT:
                if (mSettings.playerCharacter != 1) {
                    mSettings.playerCharacter = 1;
                    port_request_character_change(1);
                } else {
                    port_set_player_character(1);
                }
                port_net_connect("192.168.43.1", 24601);
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_INST_BACK:
                mInstallerMode = 0;
                mDrawerScrollY = 0.0f;
                mDrawerScrollTarget = 0.0f;
                mLastStatusProbeNs = 0;
                port_play_ui_se(PORT_UI_SE_CANCEL);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_INST_MODE:
                mInstallerMode = (hb.arg0 == 2) ? 2 : 1;
                mDrawerScrollY = 0.0f;
                mDrawerScrollTarget = 0.0f;
                mLastCookerPollNs = 0;
                port_cooker_scan(mInstallerMode == 2 ? "mod" : "game");
                port_play_ui_se(PORT_UI_SE_TAB);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_INST_GRANT_STORAGE:
                port_cooker_pick("grant_storage");
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_INST_PICK_FILE:
                port_cooker_pick(mInstallerMode == 2 ? "pick_mod_file" : "pick_disc_file");
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_INST_PICK_FOLDER:
                port_cooker_pick(mInstallerMode == 2 ? "pick_mod_folder" : "pick_disc_folder");
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_INST_SCAN:
                port_cooker_scan(mInstallerMode == 2 ? "mod" : "game");
                mLastCookerPollNs = 0;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_INST_SELECT_CANDIDATE: {
                PortCookerCandidate items[16];
                int n = port_cooker_get_candidates(items, 16);
                if (hb.arg0 >= 0 && hb.arg0 < n) {
                    if (mInstallerMode == 2 || items[hb.arg0].isMod) {
                        mInstallerMode = 2;
                        port_cooker_inspect_mod(items[hb.arg0].path, items[hb.arg0].label);
                    } else {
                        port_cooker_select_source(items[hb.arg0].path, items[hb.arg0].label, "game");
                    }
                    mLastCookerPollNs = 0;
                    port_play_ui_se(PORT_UI_SE_DECIDE);
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                }
                break;
            }
            case HIT_INST_TOGGLE_MOVIES:
                mCookIncludeMovies = !mCookIncludeMovies;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_INST_START_GAME: {
                PortCookerStatus st{};
                port_cooker_get_status(&st);
                if (st.sourcePath[0] && strcmp(st.state, "running") != 0) {
                    port_cooker_start_game(st.sourcePath, mCookIncludeMovies ? 1 : 0);
                    mLastCookerPollNs = 0;
                    port_play_ui_se(PORT_UI_SE_DECIDE);
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                }
                break;
            }
            case HIT_INST_SELECT_PACK: {
                mCookSelectedPackIdx = hb.arg0;
                PortRiivOpt opts[24];
                int on = port_cooker_get_riiv_opts(mCookSelectedPackIdx, opts, 24);
                for (int oi = 0; oi < on && oi < 24; oi++) {
                    mCookOptionChoices[oi] = opts[oi].defaultIdx;
                }
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            }
            case HIT_INST_CYCLE_OPT: {
                PortRiivOpt opts[24];
                int on = port_cooker_get_riiv_opts(mCookSelectedPackIdx, opts, 24);
                if (hb.arg0 >= 0 && hb.arg0 < on && opts[hb.arg0].choiceCount > 0) {
                    mCookOptionChoices[hb.arg0] = (mCookOptionChoices[hb.arg0] + 1) % opts[hb.arg0].choiceCount;
                    port_play_ui_se(PORT_UI_SE_TICK);
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                }
                break;
            }
            case HIT_INST_START_MOD: {
                PortRiivPack packs[8];
                int pn = port_cooker_get_riiv_packs(packs, 8);
                int pidx = (mCookSelectedPackIdx >= 0 && mCookSelectedPackIdx < pn) ? mCookSelectedPackIdx : 0;
                const char* packId = (pn > 0) ? packs[pidx].id : "";
                PortRiivOpt opts[24];
                int on = port_cooker_get_riiv_opts(pidx, opts, 24);
                std::string json = "{";
                if (packId[0]) {
                    json += "\"";
                    json += packId;
                    json += "\":{";
                    for (int oi = 0; oi < on; oi++) {
                        if (oi > 0) json += ",";
                        char entryBuf[128];
                        snprintf(entryBuf, sizeof(entryBuf), "\"%s\":%d", opts[oi].key, mCookOptionChoices[oi]);
                        json += entryBuf;
                    }
                    json += "}";
                }
                json += "}";
                port_cooker_start_mod(packId, json.c_str());
                mLastCookerPollNs = 0;
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            }
            case HIT_INST_CANCEL_MOD:
                port_cooker_cancel_mod();
                mLastCookerPollNs = 0;
                port_play_ui_se(PORT_UI_SE_CANCEL);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_INST_DELETE_MOD: {
                PortModInfo info{};
                if (port_mods_get(hb.arg0, &info)) {
                    port_cooker_delete_mod(info.id);
                    port_mods_reload();
                    mLastStatusProbeNs = 0;
                    port_play_ui_se(PORT_UI_SE_CANCEL);
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                }
                break;
            }
            case HIT_GAME_RETURN_ASTRO:
                port_game_request_return_action(1);
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                dismissSettings(false);
                return;
            default:
                break;
            }
            if (saveNow && !mSavePath.empty()) {
                mSettings.save(mSavePath);
            }
            mDirty = true;
        };

        auto findHit = [&](float px, float py, bool wantFixed) -> const UiHitbox* {
            for (int i = (int)mSettingsHits.size() - 1; i >= 0; i--) {
                const UiHitbox& hb = mSettingsHits[i];
                if (hb.fixed != wantFixed) continue;
                if (px >= hb.x0 && px <= hb.x1 && py >= hb.y0 && py <= hb.y1) {
                    return &hb;
                }
            }
            return nullptr;
        };

        // 1. Move Gesture: Slider Dragging or Smooth Vertical Deck Scrolling
        if (action == AMOTION_EVENT_ACTION_MOVE) {
            if (mWarpMenuOpen && mWarpScrollPointerId >= 0) {
                for (size_t i = 0; i < pointerCount; i++) {
                    if (AMotionEvent_getPointerId(event, i) == mWarpScrollPointerId) {
                        float py = AMotionEvent_getY(event, i);
                        float deltaY = py - mWarpTouchStartY;
                        if (fabsf(deltaY) > 6.0f * uiScale || mWarpIsScrolling) {
                            mWarpIsScrolling = true;
                            mWarpScrollTarget = std::max(0.0f, std::min(mWarpScrollStartOffset - deltaY, mWarpMaxScroll));
                            mDirty = true;
                        }
                        return true;
                    }
                }
            } else if (!mWarpMenuOpen && mDrawerScrollPointerId >= 0) {
                for (size_t i = 0; i < pointerCount; i++) {
                    if (AMotionEvent_getPointerId(event, i) == mDrawerScrollPointerId) {
                        float px = AMotionEvent_getX(event, i);
                        float py = AMotionEvent_getY(event, i);
                        if (mActiveSliderKind != 0) {
                            applySliderAtX(mActiveSliderKind, px, mActiveSliderX0, mActiveSliderX1);
                            return true;
                        }
                        float deltaY = py - mDrawerTouchStartY;
                        if (fabsf(deltaY) > 6.0f * uiScale || mDrawerIsScrolling) {
                            mDrawerIsScrolling = true;
                            mDrawerScrollTarget = std::max(0.0f, std::min(mDrawerScrollStartOffset - deltaY, mSettingsMaxScroll));
                            mDirty = true;
                        }
                        return true;
                    }
                }
            }
            return true;
        }

        // 2. Up / Pointer Up / Cancel: Finish Drag or Execute Deck Hit
        if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_POINTER_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
            int32_t liftedPid = AMotionEvent_getPointerId(event, pointerIndex);
            if (mWarpMenuOpen && liftedPid == mWarpScrollPointerId) {
                if (!mWarpIsScrolling && action != AMOTION_EVENT_ACTION_CANCEL) {
                    float px = AMotionEvent_getX(event, pointerIndex);
                    float py = AMotionEvent_getY(event, pointerIndex);
                    if (const UiHitbox* hb = findHit(px, py, false)) {
                        executeHit(*hb);
                    }
                }
                mWarpScrollPointerId = -1;
                mWarpIsScrolling = false;
                mDirty = true;
                return true;
            } else if (!mWarpMenuOpen && liftedPid == mDrawerScrollPointerId) {
                if (mActiveSliderKind != 0) {
                    if (!mSavePath.empty()) mSettings.save(mSavePath);
                } else if (!mDrawerIsScrolling && action != AMOTION_EVENT_ACTION_CANCEL) {
                    float px = AMotionEvent_getX(event, pointerIndex);
                    float py = AMotionEvent_getY(event, pointerIndex);
                    if (const UiHitbox* hb = findHit(px, py, false)) {
                        executeHit(*hb);
                    }
                }
                mDrawerScrollPointerId = -1;
                mDrawerIsScrolling = false;
                mActiveSliderKind = 0;
                mDirty = true;
                return true;
            }
            return true;
        }

        // 3. Down / Pointer Down: Instant Fixed Chrome Controls, Slider Grab, or Scroll Acquisition
        if (action == AMOTION_EVENT_ACTION_DOWN || action == AMOTION_EVENT_ACTION_POINTER_DOWN) {
            float px = AMotionEvent_getX(event, pointerIndex);
            float py = AMotionEvent_getY(event, pointerIndex);
            int32_t pid = AMotionEvent_getPointerId(event, pointerIndex);

            if (const UiHitbox* fixedHit = findHit(px, py, true)) {
                executeHit(*fixedHit);
                return true;
            }

            if (px >= mDeckLeftX && py >= mDeckTopY && py < mDeckBottomY) {
                if (mWarpMenuOpen) {
                    mWarpScrollPointerId = pid;
                    mWarpTouchStartY = py;
                    mWarpTouchStartX = px;
                    mWarpScrollStartOffset = mWarpScrollY;
                    mWarpIsScrolling = false;
                } else {
                    mDrawerScrollPointerId = pid;
                    mDrawerTouchStartY = py;
                    mDrawerTouchStartX = px;
                    mDrawerScrollStartOffset = mDrawerScrollY;
                    mDrawerIsScrolling = false;
                    mActiveSliderKind = 0;
                    for (int i = (int)mSettingsHits.size() - 1; i >= 0; i--) {
                        const UiHitbox& hb = mSettingsHits[i];
                        if (!hb.fixed &&
                            (hb.kind == HIT_SLIDER_SENSITIVITY || hb.kind == HIT_SLIDER_FPS_LIMIT || hb.kind == HIT_SLIDER_LANGUAGE) &&
                            px >= hb.x0 && px <= hb.x1 && py >= hb.y0 && py <= hb.y1) {
                            mActiveSliderKind = hb.kind;
                            mActiveSliderX0 = hb.p0;
                            mActiveSliderX1 = hb.p1;
                            applySliderAtX(hb.kind, px, hb.p0, hb.p1);
                            break;
                        }
                    }
                }
            }
            return true;
        }
        return true;
    }

    // -------------------------------------------------------------
    // Live Virtual Controls Handling
    // -------------------------------------------------------------
    pad.connected = 1;
    uint32_t touchButtons = 0;

    // Reset button press highlights
    mBtnAPressed = false;
    mBtnBPressed = false;
    mBtnZPressed = false;
    mBtnSpinPressed = false;
    mBtnPlusPressed = false;
    mBtnDpadLeft = false;
    mBtnDpadRight = false;
    mBtnDpadUp = false;
    mBtnDpadDown = false;

    // Button layout positions
    float cutoutInset = mSettings.showCameraCutout ? 0.0f : (42.0f * uiScale);
    float btnBaseX = w - 160.0f * scale - cutoutInset + mSettings.buttonOffsetX;
    float btnBaseY = h - 160.0f * scale + mSettings.buttonOffsetY;

    // A (Jump) - Primary action
    float aX = btnBaseX, aY = btnBaseY, aR = 54.0f * scale;
    // B (Shoot Star Bit) - Lower left of A
    float bX = btnBaseX - 120.0f * scale, bY = btnBaseY + 25.0f * scale, bR = 45.0f * scale;
    // SPIN - Top right of A
    float spinX = btnBaseX + 35.0f * scale, spinY = btnBaseY - 130.0f * scale, spinR = 48.0f * scale;
    // Z (Crouch) - Top left of A
    float zX = btnBaseX - 90.0f * scale, zY = btnBaseY - 105.0f * scale, zR = 44.0f * scale;
    // Plus (+) - Top right
    float plusX = w - 70.0f * scale - cutoutInset, plusY = 70.0f * scale, plusR = 34.0f * scale;

    // Camera D-Pad position
    float baseDpadX = mSettings.dpadOnRight ? (w - 380.0f * scale - cutoutInset) : (140.0f * scale + cutoutInset);
    float baseDpadY = mSettings.dpadOnRight ? (h - 220.0f * scale) : (h - 390.0f * scale);
    float dpadX = baseDpadX + mSettings.dpadOffsetX;
    float dpadY = baseDpadY + mSettings.dpadOffsetY;
    float dpadArmDist = 38.0f * scale;
    float dpadArmR = 24.0f * scale;
    float dpadTotalR = (dpadArmDist + dpadArmR) * 1.15f;

    // Stick default position - Bottom left thumb area
    float defaultStickX = 175.0f * scale + cutoutInset + mSettings.stickOffsetX;
    float defaultStickY = h - 175.0f * scale + mSettings.stickOffsetY;
    float stickBaseR = 95.0f * scale;
    float stickMaxR = 100.0f * scale;

    // Complete release: when all fingers are lifted or gesture canceled
    if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
        mStickPointerId = -1;
        mStickKnobX = mStickBaseX;
        mStickKnobY = mStickBaseY;
        pad.stickX = 0.0f;
        pad.stickY = 0.0f;
        touchButtons = 0;
        pad.buttons = 0;
        mBtnAPressed = mBtnBPressed = mBtnZPressed = mBtnSpinPressed = mBtnPlusPressed = false;
        mBtnDpadLeft = mBtnDpadRight = mBtnDpadUp = mBtnDpadDown = false;
        mDirty = true;
        pad.pointerValid = 1;
        pad.pointerX = mPointerX;
        pad.pointerY = mPointerY;
        pad.pointerDist = 2.0f;
        return true;
    }

    // Single finger release during multi-touch
    if (action == AMOTION_EVENT_ACTION_POINTER_UP) {
        int32_t liftedPid = AMotionEvent_getPointerId(event, pointerIndex);
        if (liftedPid == mStickPointerId) {
            mStickPointerId = -1;
            mStickKnobX = mStickBaseX;
            mStickKnobY = mStickBaseY;
            pad.stickX = 0.0f;
            pad.stickY = 0.0f;
            mDirty = true;
        }
    }

    // 1. Virtual Stick Acquisition:
    // Only captures fresh touches in the designated bottom-left thumb zone!
    if (mSettings.showControls && (action == AMOTION_EVENT_ACTION_DOWN || action == AMOTION_EVENT_ACTION_POINTER_DOWN)) {
        float px = AMotionEvent_getX(event, pointerIndex);
        float py = AMotionEvent_getY(event, pointerIndex);
        int32_t pid = AMotionEvent_getPointerId(event, pointerIndex);

        bool stickEligible = false;
        if (mSettings.dynamicStick) {
            // Strictly bottom-left quadrant: left 36% of screen AND bottom 50% of screen
            stickEligible = (px <= w * 0.36f && py >= h * 0.50f);
        } else {
            // Fixed mode: within 1.6x of stick center
            float d2 = (px - defaultStickX) * (px - defaultStickX) + (py - defaultStickY) * (py - defaultStickY);
            stickEligible = (d2 <= (stickBaseR * 1.6f) * (stickBaseR * 1.6f));
        }

        if (stickEligible && mStickPointerId < 0) {
            mStickPointerId = pid;
            if (mSettings.dynamicStick) {
                mStickBaseX = px;
                mStickBaseY = py;
            } else {
                mStickBaseX = defaultStickX;
                mStickBaseY = defaultStickY;
            }
            mStickKnobX = px;
            mStickKnobY = py;
            mDirty = true;
        }
    }

    // 2. Iterate Active Pointers
    bool stickFound = false;
    for (size_t i = 0; i < pointerCount; i++) {
        // Skip pointer that is releasing right now
        if (action == AMOTION_EVENT_ACTION_POINTER_UP && (int32_t)i == pointerIndex) {
            continue;
        }

        int32_t pid = AMotionEvent_getPointerId(event, i);
        float px = AMotionEvent_getX(event, i);
        float py = AMotionEvent_getY(event, i);

        if (pid == mStickPointerId) {
            stickFound = true;
            float dx = px - mStickBaseX;
            float dy = py - mStickBaseY;
            float dist = sqrtf(dx * dx + dy * dy);
            float deadzone = 8.0f * scale;

            if (dist > stickMaxR && dist > 0.001f) {
                mStickKnobX = mStickBaseX + (dx / dist) * stickMaxR;
                mStickKnobY = mStickBaseY + (dy / dist) * stickMaxR;
                pad.stickX = dx / dist;
                pad.stickY = -dy / dist;
            } else if (dist > deadzone) {
                mStickKnobX = px;
                mStickKnobY = py;
                float norm = (dist - deadzone) / (stickMaxR - deadzone);
                pad.stickX = (dx / dist) * norm;
                pad.stickY = -(dy / dist) * norm;
            } else {
                mStickKnobX = px;
                mStickKnobY = py;
                pad.stickX = 0.0f;
                pad.stickY = 0.0f;
            }
            pad.stickX = std::max(-1.0f, std::min(1.0f, pad.stickX));
            pad.stickY = std::max(-1.0f, std::min(1.0f, pad.stickY));
        } else {
            // Button hit testing
            auto inRadius = [](float tx, float ty, float cx, float cy, float r) {
                float d2 = (tx - cx) * (tx - cx) + (ty - cy) * (ty - cy);
                return d2 <= (r * 1.30f) * (r * 1.30f);
            };

            bool hitButton = false;
            if (mSettings.showControls) {
                if (inRadius(px, py, aX, aY, aR)) {
                    touchButtons |= 0x0800; // WPAD_BUTTON_A
                    mBtnAPressed = true;
                    hitButton = true;
                }
                if (inRadius(px, py, bX, bY, bR)) {
                    touchButtons |= 0x0400; // WPAD_BUTTON_B
                    mBtnBPressed = true;
                    hitButton = true;
                }
                if (inRadius(px, py, spinX, spinY, spinR)) {
                    touchButtons |= 0x0020; // WPAD_BUTTON_SPIN
                    mBtnSpinPressed = true;
                    hitButton = true;
                }
                if (inRadius(px, py, zX, zY, zR)) {
                    touchButtons |= 0x2000; // WPAD_BUTTON_Z
                    mBtnZPressed = true;
                    hitButton = true;
                }
                if (inRadius(px, py, plusX, plusY, plusR)) {
                    if (mDrawerAnim <= 0.02f && monotonicNowNs() >= mPauseGuardUntilNs) {
                        touchButtons |= 0x0010; // WPAD_BUTTON_PLUS
                        mBtnPlusPressed = true;
                    }
                    hitButton = true;
                }
                if (mSettings.showDpad) {
                    float dDpadX = px - dpadX;
                    float dDpadY = py - dpadY;
                    float distDpad = sqrtf(dDpadX * dDpadX + dDpadY * dDpadY);
                    if (distDpad <= dpadTotalR) {
                        hitButton = true;
                        float deadzone = 8.0f * scale;
                        if (distDpad > deadzone) {
                            if (dDpadX < -deadzone && fabsf(dDpadX) > fabsf(dDpadY) * 0.40f) {
                                touchButtons |= 0x0001; // WPAD_BUTTON_LEFT (rotate cam left)
                                mBtnDpadLeft = true;
                            } else if (dDpadX > deadzone && fabsf(dDpadX) > fabsf(dDpadY) * 0.40f) {
                                touchButtons |= 0x0002; // WPAD_BUTTON_RIGHT (rotate cam right)
                                mBtnDpadRight = true;
                            }
                            if (dDpadY < -deadzone && fabsf(dDpadY) > fabsf(dDpadX) * 0.40f) {
                                touchButtons |= 0x0008; // WPAD_BUTTON_UP (first-person view / zoom)
                                mBtnDpadUp = true;
                            } else if (dDpadY > deadzone && fabsf(dDpadY) > fabsf(dDpadX) * 0.40f) {
                                touchButtons |= (0x4000 | 0x0004); // WPAD_BUTTON_C | WPAD_BUTTON_DOWN (recenter camera & exit FP)
                                mBtnDpadDown = true;
                            }
                        }
                    }
                }
            }

            // Direct screen touch: exclusively moves the in-game Star Pointer!
            // No phantom buttons behind the HUD: button A is exclusively pressed via the on-screen [A] button!
            if (!hitButton && vpW > 0 && vpH > 0) {
                mPointerX = ((px - vpX) / (float)vpW) * 2.0f - 1.0f;
                mPointerY = ((py - vpY) / (float)vpH) * 2.0f - 1.0f;
                mPointerX = std::max(-1.0f, std::min(1.0f, mPointerX));
                mPointerY = std::max(-1.0f, std::min(1.0f, mPointerY));
            }
        }
    }

    if (!stickFound && mStickPointerId >= 0) {
        mStickPointerId = -1;
        mStickKnobX = mStickBaseX;
        mStickKnobY = mStickBaseY;
        pad.stickX = 0.0f;
        pad.stickY = 0.0f;
        mDirty = true;
    }

    pad.buttons = touchButtons;
    pad.pointerValid = 1;
    pad.pointerX = mPointerX;
    pad.pointerY = mPointerY;
    pad.pointerDist = 2.0f;

    return true;
}

void UIOverlay::render(int screenW, int screenH) {
    mSettingsHits.clear();
    if (!init()) return;

    // Ensure OpenGL viewport always matches physical display window for UI overlay
    glViewport(0, 0, screenW, screenH);

    mVerts.clear();
    if (mVerts.capacity() < 2048) {
        mVerts.reserve(2048);
    }
    std::vector<UIVertex>& verts = mVerts;

    float baseDpi = (float)screenH / 650.0f;
    float uiScale = std::min(baseDpi, (float)screenW / 1060.0f);
    float scale = baseDpi * mSettings.scale;
    float op = mSettings.opacity;
    float w = (float)screenW;
    float h = (float)screenH;

    // Animation progress calculation
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    int64_t now = (int64_t)ts.tv_sec * 1000000000ll + ts.tv_nsec;
    if (mLastAnimTime == 0) mLastAnimTime = now;
    float dt = (float)(now - mLastAnimTime) / 1e9f;
    mLastAnimTime = now;
    if (dt < 0.0001f) dt = 0.016f;
    if (dt > 0.1f) dt = 0.1f;
    float animPhase = (float)((double)(now % 60000000000ll) / 1e9);

    float target = mSettingsOpen ? 1.0f : 0.0f;
    if (fabsf(mDrawerAnim - target) > 0.01f) {
        float speed = mSettingsOpen ? 16.0f : 34.0f;
        mDrawerAnim += (target - mDrawerAnim) * (1.0f - expf(-speed * dt));
        if (fabsf(mDrawerAnim - target) < 0.02f) {
            mDrawerAnim = target;
        }
        mDirty = true;
    } else if (mDrawerAnim != target) {
        mDrawerAnim = target;
    }
    if (mSettingsOpen || mDrawerAnim > 0.02f) {
        mDirty = true;
    }

    float cogRot = mDrawerAnim * 1.5707963f;

    // Fluid Switch Knob Animations
    auto updateSwAnim = [&](float& anim, bool state) {
        float tgt = state ? 1.0f : 0.0f;
        if (fabsf(anim - tgt) > 0.001f) {
            anim += (tgt - anim) * (1.0f - expf(-26.0f * dt));
            mDirty = true;
        } else {
            anim = tgt;
        }
    };
    updateSwAnim(mSwAnimShowControls, mSettings.showControls);
    updateSwAnim(mSwAnimShowDpad, mSettings.showDpad);
    updateSwAnim(mSwAnimCameraCutout, mSettings.showCameraCutout);
    updateSwAnim(mSwAnimHdUi, mSettings.hdUiTextures);
    updateSwAnim(mSwAnimSkipCutscenes, mSettings.modSkipCutscenes);
    updateSwAnim(mSwAnimInfiniteHp, mSettings.modInfiniteHealth);
    updateSwAnim(mSwAnimInfinitePowerup, mSettings.modInfinitePowerup);
    updateSwAnim(mSwAnimHaptics, mSettings.modAdvancedHaptics);
    updateSwAnim(mSwAnimFlightEverywhere, mSettings.modFlightEverywhere);
    updateSwAnim(mSwAnimFpsCounter, mSettings.showFpsCounter);

    int numTabs = mPlusEdition ? 5 : 3;
    if (mSettingsTab < 0 || mSettingsTab >= numTabs) mSettingsTab = 0;

    if (mSettingsOpen && (mInstallerMode != 0 || mSettingsTab == (numTabs - 1) || (mPlusEdition && mSettingsTab == 2))) {
        if (mLastStatusProbeNs == 0 || (now - mLastStatusProbeNs) >= 2000000000LL) {
            mCachedHasSave = (port_has_save_data() != 0);
            port_mods_reload();
            mCachedHasData = (port_has_game_data() != 0);
            if (!mPlusEdition) {
                mCachedPlusInstalled = (port_is_plus_installed() != 0);
            }
            mLastStatusProbeNs = now;
        }
    }

    PortCookerStatus cookSt{};
    bool hasCookerStatus = false;
    if (mSettingsOpen && mInstallerMode != 0) {
        hasCookerStatus = (port_cooker_get_status(&cookSt) != 0);
        if (strcmp(cookSt.state, "running") == 0 || strcmp(cookSt.state, "inspecting") == 0) {
            mDirty = true;
            if ((now - mLastCookerPollNs) >= 250000000LL) {
                mLastCookerPollNs = now;
            }
        }
        if (strcmp(cookSt.state, "options") == 0) {
            std::string inspectKey = std::string(cookSt.sourcePath) + "|" + cookSt.packId;
            if (inspectKey != mCookLastInspectKey) {
                mCookLastInspectKey = inspectKey;
                mCookSelectedPackIdx = 0;
                PortRiivOpt opts[24];
                int on = port_cooker_get_riiv_opts(0, opts, 24);
                for (int oi = 0; oi < on && oi < 24; oi++) {
                    mCookOptionChoices[oi] = opts[oi].defaultIdx;
                }
            }
        } else {
            mCookLastInspectKey.clear();
        }
    }

    // Fluid Vertical Observatory Sidebar Indicator Animation
    float headerH = 68.0f * uiScale;
    float sideTopY = headerH + 14.0f * uiScale;
    if (mWarpMenuOpen) {
        float domeStep = 34.0f * uiScale;
        mTabTargetY = sideTopY + 14.0f * uiScale + mWarpCategoryIndex * domeStep;
        mTabTargetH = 30.0f * uiScale;
    } else if (mInstallerMode != 0) {
        float tabStep = 53.0f * uiScale;
        int idx = (mInstallerMode == 2) ? 1 : 0;
        mTabTargetY = sideTopY + 14.0f * uiScale + idx * tabStep;
        mTabTargetH = 46.0f * uiScale;
    } else {
        float tabStep = 53.0f * uiScale;
        mTabTargetY = sideTopY + 14.0f * uiScale + mSettingsTab * tabStep;
        mTabTargetH = 46.0f * uiScale;
    }
    if (mTabIndicatorH < 1.0f) {
        mTabIndicatorY = mTabTargetY;
        mTabIndicatorH = mTabTargetH;
    } else if (fabsf(mTabIndicatorY - mTabTargetY) > 0.2f || fabsf(mTabIndicatorH - mTabTargetH) > 0.2f) {
        mTabIndicatorY += (mTabTargetY - mTabIndicatorY) * (1.0f - expf(-22.0f * dt));
        mTabIndicatorH += (mTabTargetH - mTabIndicatorH) * (1.0f - expf(-22.0f * dt));
        mDirty = true;
    }

    // Load real Super Mario Galaxy UI textures & fonts from cooked LayoutData/*.arc (lazy, GL thread)
    smg_ui::AssetPack& smg = smg_ui::AssetPack::get();
    bool hasSmgAssets = smg.ensureLoaded();
    mBatches.clear();
    mCurBatchTex = mFontTex;
    mCurTevBR = 0.0f;
    mCurTevBG = 0.0f;
    mCurTevBB = 0.0f;

    auto setBatch = [&](unsigned int tex, float br, float bg, float bb) {
        if (mBatches.empty() || mCurBatchTex != tex ||
            fabsf(mCurTevBR - br) > 0.002f || fabsf(mCurTevBG - bg) > 0.002f || fabsf(mCurTevBB - bb) > 0.002f) {
            mBatches.push_back({tex, br, bg, bb, verts.size(), 0});
            mCurBatchTex = tex;
            mCurTevBR = br;
            mCurTevBG = bg;
            mCurTevBB = bb;
        }
    };

    auto pushBatchVerts = [&](float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1,
                              const Color& c, float mode, float param, float aspect = 1.0f, float extra = 0.0f) {
        verts.push_back({x0, y0, u0, v0, c.r, c.g, c.b, c.a, mode, param, aspect, extra});
        verts.push_back({x1, y0, u1, v0, c.r, c.g, c.b, c.a, mode, param, aspect, extra});
        verts.push_back({x1, y1, u1, v1, c.r, c.g, c.b, c.a, mode, param, aspect, extra});

        verts.push_back({x0, y0, u0, v0, c.r, c.g, c.b, c.a, mode, param, aspect, extra});
        verts.push_back({x1, y1, u1, v1, c.r, c.g, c.b, c.a, mode, param, aspect, extra});
        verts.push_back({x0, y1, u0, v1, c.r, c.g, c.b, c.a, mode, param, aspect, extra});
        mBatches.back().vertCount += 6;
    };

    auto addQuad = [&](float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1,
                       const Color& c, float mode, float param, float aspect = 1.0f, float extra = 0.0f) {
        setBatch(mFontTex, 0.0f, 0.0f, 0.0f);
        pushBatchVerts(x0, y0, x1, y1, u0, v0, u1, v1, c, mode, param, aspect, extra);
    };

    auto drawSmgTexQuad = [&](unsigned int tex, float x0, float y0, float x1, float y1,
                              float u0, float v0, float u1, float v1,
                              const Color& c, float mode, const Color& tevBlack) {
        if (!tex || x1 <= x0 || y1 <= y0) return;
        setBatch(tex, tevBlack.r, tevBlack.g, tevBlack.b);
        pushBatchVerts(x0, y0, x1, y1, u0, v0, u1, v1, c, mode, 0.0f);
    };

    auto drawSmgIcon = [&](smg_ui::TexId id, float cx, float cy, float sz, float alpha = 1.0f,
                           const Color& tevBlack = rgba(0.0f, 0.0f, 0.0f, 1.0f),
                           const Color& tint = rgba(1.0f, 1.0f, 1.0f, 1.0f)) -> bool {
        if (!hasSmgAssets || !smg.hasTex(id)) return false;
        const auto& ti = smg.tex(id);
        float maxDim = (float)std::max(ti.width, ti.height);
        float drawW = sz * ((float)ti.width / maxDim);
        float drawH = sz * ((float)ti.height / maxDim);
        float mode = (ti.gxFmt == 0 || ti.gxFmt == 1) ? 12.0f : (ti.isIntensity ? 11.0f : 10.0f);
        // Full-color RGB5A3 Nintendo textures always keep their real original colors.
        Color c = ti.isIntensity ? Color{tint.r, tint.g, tint.b, tint.a * alpha} : Color{1.0f, 1.0f, 1.0f, alpha};
        drawSmgTexQuad(ti.glTex, cx - drawW * 0.5f, cy - drawH * 0.5f, cx + drawW * 0.5f, cy + drawH * 0.5f,
                       0.0f, 0.0f, 1.0f, 1.0f, c, mode, tevBlack);
        return true;
    };

    // Authentic 6-quad mirrored SMG capsule button (exact geometry of PicLButton/PicCButton/PicRButton in pausemenu.brlyt!)
    auto drawSmgCapsule = [&](float x0, float y0, float x1, float y1, smg_ui::TexId texId,
                              const Color& rimTev, const Color& fillTev, float alpha, bool shadow) -> bool {
        if (!hasSmgAssets || !smg.hasTex(texId)) return false;
        const auto& ti = smg.tex(texId);
        float bw = x1 - x0;
        float bh = y1 - y0;
        if (bw <= 2.0f || bh <= 2.0f) return false;
        float capW = std::min(bh * 0.5f, bw * 0.5f);
        float midY = y0 + bh * 0.5f;
        float mode = ti.isIntensity ? 11.0f : 10.0f;
        auto emit6 = [&](float ox, float oy, const Color& tb, const Color& col) {
            float lx0 = x0 + ox, lx1 = lx0 + capW;
            float rx1 = x1 + ox, rx0 = rx1 - capW;
            float ty0 = y0 + oy, ty1 = midY + oy, by1 = y1 + oy;
            // Top row: left cap, center stretch (rightmost column u=0.96..1.0), right cap mirrored
            drawSmgTexQuad(ti.glTex, lx0, ty0, lx1, ty1, 0.0f, 0.0f, 1.0f, 1.0f, col, mode, tb);
            if (rx0 > lx1) {
                drawSmgTexQuad(ti.glTex, lx1, ty0, rx0, ty1, 0.96f, 0.0f, 1.0f, 1.0f, col, mode, tb);
            }
            drawSmgTexQuad(ti.glTex, rx0, ty0, rx1, ty1, 1.0f, 0.0f, 0.0f, 1.0f, col, mode, tb);
            // Bottom row: vertically mirrored
            drawSmgTexQuad(ti.glTex, lx0, ty1, lx1, by1, 0.0f, 1.0f, 1.0f, 0.0f, col, mode, tb);
            if (rx0 > lx1) {
                drawSmgTexQuad(ti.glTex, lx1, ty1, rx0, by1, 0.96f, 1.0f, 1.0f, 0.0f, col, mode, tb);
            }
            drawSmgTexQuad(ti.glTex, rx0, ty1, rx1, by1, 1.0f, 1.0f, 0.0f, 0.0f, col, mode, tb);
        };
        if (shadow) {
            Color sh = rgba(0.0f, 0.0f, 0.0f, 0.28f * alpha);
            emit6(0.0f, 3.0f * uiScale, sh, sh);
        }
        Color fc = {fillTev.r, fillTev.g, fillTev.b, fillTev.a * alpha};
        emit6(0.0f, 0.0f, rimTev, fc);
        return true;
    };

    // Authentic 9-slice 4-corner mirrored SMG dialog/card frame (SysInfoWindow.arc / FileSelect.arc!)
    auto drawSmgWindow = [&](float x0, float y0, float x1, float y1, smg_ui::TexId texId,
                             const Color& rimTev, const Color& fillTev, float alpha, bool shadow, float maxCornerPx) -> bool {
        if (!hasSmgAssets || !smg.hasTex(texId)) return false;
        const auto& ti = smg.tex(texId);
        float bw = x1 - x0;
        float bh = y1 - y0;
        if (bw <= 4.0f || bh <= 4.0f) return false;
        float cs = std::min(maxCornerPx, std::min(bw * 0.5f, bh * 0.5f));
        float mode = (ti.gxFmt == 0 || ti.gxFmt == 1) ? 11.0f : (ti.isIntensity ? 11.0f : 10.0f);
        auto emit9 = [&](float ox, float oy, const Color& tb, const Color& col) {
            float ax0 = x0 + ox, ax1 = ax0 + cs, ax3 = x1 + ox, ax2 = ax3 - cs;
            float ay0 = y0 + oy, ay1 = ay0 + cs, ay3 = y1 + oy, ay2 = ay3 - cs;
            // Corners (mirrored from top-left quadrant texture)
            drawSmgTexQuad(ti.glTex, ax0, ay0, ax1, ay1, 0.0f, 0.0f, 1.0f, 1.0f, col, mode, tb);
            drawSmgTexQuad(ti.glTex, ax2, ay0, ax3, ay1, 1.0f, 0.0f, 0.0f, 1.0f, col, mode, tb);
            drawSmgTexQuad(ti.glTex, ax0, ay2, ax1, ay3, 0.0f, 1.0f, 1.0f, 0.0f, col, mode, tb);
            drawSmgTexQuad(ti.glTex, ax2, ay2, ax3, ay3, 1.0f, 1.0f, 0.0f, 0.0f, col, mode, tb);
            // Edges
            if (ax2 > ax1) {
                drawSmgTexQuad(ti.glTex, ax1, ay0, ax2, ay1, 0.96f, 0.0f, 1.0f, 1.0f, col, mode, tb);
                drawSmgTexQuad(ti.glTex, ax1, ay2, ax2, ay3, 0.96f, 1.0f, 1.0f, 0.0f, col, mode, tb);
            }
            if (ay2 > ay1) {
                drawSmgTexQuad(ti.glTex, ax0, ay1, ax1, ay2, 0.0f, 0.96f, 1.0f, 1.0f, col, mode, tb);
                drawSmgTexQuad(ti.glTex, ax2, ay1, ax3, ay2, 1.0f, 0.96f, 0.0f, 1.0f, col, mode, tb);
            }
            // Center fill
            if (ax2 > ax1 && ay2 > ay1) {
                drawSmgTexQuad(ti.glTex, ax1, ay1, ax2, ay2, 0.96f, 0.96f, 1.0f, 1.0f, col, mode, tb);
            }
        };
        if (shadow) {
            Color sh = rgba(0.0f, 0.0f, 0.0f, 0.28f * alpha * fillTev.a);
            emit9(0.0f, 3.5f * uiScale, sh, sh);
        }
        Color fc = {fillTev.r, fillTev.g, fillTev.b, fillTev.a * alpha};
        emit9(0.0f, 0.0f, rimTev, fc);
        return true;
    };

    auto drawCircle = [&](float cx, float cy, float r, const Color& c) {
        addQuad(cx - r, cy - r, cx + r, cy + r, -1.0f, -1.0f, 1.0f, 1.0f, c, 1.0f, 0.0f);
    };

    auto drawRing = [&](float cx, float cy, float r, float innerRatio, const Color& c) {
        addQuad(cx - r, cy - r, cx + r, cy + r, -1.0f, -1.0f, 1.0f, 1.0f, c, 1.0f, innerRatio);
    };

    auto drawRoundRect = [&](float x0, float y0, float x1, float y1, float radius, const Color& c) {
        float rw = x1 - x0;
        float rh = y1 - y0;
        if (rw <= 0.0f || rh <= 0.0f) return;
        if (rw >= rh) {
            float aspect = rw / rh;
            float rNorm = std::min(1.0f, radius / (rh * 0.5f));
            addQuad(x0, y0, x1, y1, -aspect, -1.0f, aspect, 1.0f, c, 0.0f, rNorm, aspect, 0.0f);
        } else {
            float aspect = rh / rw;
            float rNorm = std::min(1.0f, radius / (rw * 0.5f));
            addQuad(x0, y0, x1, y1, -1.0f, -aspect, 1.0f, aspect, c, 0.0f, rNorm, aspect, 1.0f);
        }
    };

    auto addGradRect = [&](float x0, float y0, float x1, float y1, const Color& topCol, const Color& botCol) {
        setBatch(mFontTex, 0.0f, 0.0f, 0.0f);
        verts.push_back({x0, y0, 0.0f, 0.0f, topCol.r, topCol.g, topCol.b, topCol.a, 0.0f, 0.0f, 1.0f, 0.0f});
        verts.push_back({x1, y0, 0.0f, 0.0f, topCol.r, topCol.g, topCol.b, topCol.a, 0.0f, 0.0f, 1.0f, 0.0f});
        verts.push_back({x1, y1, 0.0f, 0.0f, botCol.r, botCol.g, botCol.b, botCol.a, 0.0f, 0.0f, 1.0f, 0.0f});

        verts.push_back({x0, y0, 0.0f, 0.0f, topCol.r, topCol.g, topCol.b, topCol.a, 0.0f, 0.0f, 1.0f, 0.0f});
        verts.push_back({x1, y1, 0.0f, 0.0f, botCol.r, botCol.g, botCol.b, botCol.a, 0.0f, 0.0f, 1.0f, 0.0f});
        verts.push_back({x0, y1, 0.0f, 0.0f, botCol.r, botCol.g, botCol.b, botCol.a, 0.0f, 0.0f, 1.0f, 0.0f});
        mBatches.back().vertCount += 6;
    };

    float uiFade = std::max(0.0f, std::min(1.0f, mDrawerAnim));

    auto drawCard = [&](float x0, float y0, float x1, float y1, float radius, const Color& bg, const Color& border) {
        // Real SMG 9-slice window frame (SysInfoWindow.arc/mysysinfowindow.tpl) when game data is loaded!
        if (hasSmgAssets && drawSmgWindow(x0, y0, x1, y1, smg_ui::TEX_SYS_WINDOW, border, bg, 1.0f, true, 16.0f * uiScale)) {
            // Subtle inner bevel highlight echoing pausemenu.brlyt PicStagebase sheen
            if (x1 - x0 > 24.0f * uiScale && y1 - y0 > 22.0f * uiScale) {
                drawRoundRect(x0 + 10.0f * uiScale, y0 + 2.5f * uiScale, x1 - 10.0f * uiScale, y0 + 11.0f * uiScale, 4.0f * uiScale, rgba(1.0f, 1.0f, 1.0f, 0.07f * bg.a));
            }
            return;
        }
        drawRoundRect(x0 + 1.0f * uiScale, y0 + 3.5f * uiScale, x1 + 1.0f * uiScale, y1 + 3.5f * uiScale, radius, rgba(0.0f, 0.0f, 0.0f, 0.28f * uiFade));
        drawRoundRect(x0, y0, x1, y1, radius, border);
        float bw = 1.6f * uiScale;
        drawRoundRect(x0 + bw, y0 + bw, x1 - bw, y1 - bw, std::max(0.0f, radius - bw), bg);
    };

    auto drawCogwheel = [&](float cx, float cy, float r, const Color& c, float rot = 0.0f) {
        addQuad(cx - r, cy - r, cx + r, cy + r, -1.0f, -1.0f, 1.0f, 1.0f, c, 3.0f, rot);
    };

    auto drawCloseIcon = [&](float cx, float cy, float r, const Color& c) {
        addQuad(cx - r, cy - r, cx + r, cy + r, -1.0f, -1.0f, 1.0f, 1.0f, c, 4.0f, 0.0f);
    };

    auto drawCyclone = [&](float cx, float cy, float r, const Color& c, float rot = 0.0f) {
        addQuad(cx - r, cy - r, cx + r, cy + r, -1.0f, -1.0f, 1.0f, 1.0f, c, 5.0f, rot);
    };

    auto drawChevron = [&](float cx, float cy, float r, const Color& c, float rotAngle = 0.0f) {
        addQuad(cx - r, cy - r, cx + r, cy + r, -1.0f, -1.0f, 1.0f, 1.0f, c, 6.0f, rotAngle);
    };

    auto drawCameraIcon = [&](float cx, float cy, float r, const Color& c) {
        addQuad(cx - r, cy - r, cx + r, cy + r, -1.0f, -1.0f, 1.0f, 1.0f, c, 7.0f, 0.0f);
    };

    auto drawStar = [&](float cx, float cy, float r, const Color& c, float rot = 0.0f) {
        addQuad(cx - r, cy - r, cx + r, cy + r, -1.0f, -1.0f, 1.0f, 1.0f, c, 8.0f, rot);
    };

    auto drawSparkle = [&](float cx, float cy, float r, const Color& c, float rot = 0.0f) {
        addQuad(cx - r, cy - r, cx + r, cy + r, -1.0f, -1.0f, 1.0f, 1.0f, c, 9.0f, rot);
    };

    auto drawLine = [&](float x0, float y0, float x1, float y1, float thickness, const Color& c) {
        setBatch(mFontTex, 0.0f, 0.0f, 0.0f);
        float dx = x1 - x0;
        float dy = y1 - y0;
        float len = sqrtf(dx * dx + dy * dy);
        if (len < 0.001f) return;
        float hThick = thickness * 0.5f;
        float nx = -dy / len * hThick;
        float ny = dx / len * hThick;

        verts.push_back({x0 + nx, y0 + ny, 0.0f, 0.0f, c.r, c.g, c.b, c.a, 0.0f, 0.0f, 1.0f, 0.0f});
        verts.push_back({x1 + nx, y1 + ny, 0.0f, 0.0f, c.r, c.g, c.b, c.a, 0.0f, 0.0f, 1.0f, 0.0f});
        verts.push_back({x1 - nx, y1 - ny, 0.0f, 0.0f, c.r, c.g, c.b, c.a, 0.0f, 0.0f, 1.0f, 0.0f});

        verts.push_back({x0 + nx, y0 + ny, 0.0f, 0.0f, c.r, c.g, c.b, c.a, 0.0f, 0.0f, 1.0f, 0.0f});
        verts.push_back({x1 - nx, y1 - ny, 0.0f, 0.0f, c.r, c.g, c.b, c.a, 0.0f, 0.0f, 1.0f, 0.0f});
        verts.push_back({x0 - nx, y0 - ny, 0.0f, 0.0f, c.r, c.g, c.b, c.a, 0.0f, 0.0f, 1.0f, 0.0f});
        mBatches.back().vertCount += 6;
    };

    auto drawTriangle = [&](float x0, float y0, float x1, float y1, float x2, float y2, const Color& c) {
        setBatch(mFontTex, 0.0f, 0.0f, 0.0f);
        verts.push_back({x0, y0, 0.0f, 0.0f, c.r, c.g, c.b, c.a, 0.0f, 0.0f, 1.0f, 0.0f});
        verts.push_back({x1, y1, 0.0f, 0.0f, c.r, c.g, c.b, c.a, 0.0f, 0.0f, 1.0f, 0.0f});
        verts.push_back({x2, y2, 0.0f, 0.0f, c.r, c.g, c.b, c.a, 0.0f, 0.0f, 1.0f, 0.0f});
        mBatches.back().vertCount += 3;
    };

    const ui_font::Face& face = ui_font::kFaces[0];
    auto measureUiText = [&](const char* text, float sizeScale) -> float {
        if (!text || !*text) return 0.0f;
        if (hasSmgAssets) {
            bool big = (sizeScale >= 0.41f * uiScale);
            smg_ui::FontId fid = (big && smg.hasFont(smg_ui::FONT_MENU)) ? smg_ui::FONT_MENU : smg_ui::FONT_MSG;
            if (smg.hasFont(fid)) {
                return smg.font(fid).measureText(text, sizeScale * 44.0f);
            }
        }
        float strW = 0.0f;
        for (const char* p = text; *p; p++) {
            char ch = *p;
            if (ch >= 32 && ch < 127) {
                strW += (face.glyphs[ch - 32].advance * 0.25f) * sizeScale;
            }
        }
        return strW;
    };

    auto drawText = [&](const char* text, float x, float baseline, float sizeScale, const Color& c, int align = 0) {
        if (!text || !*text) return;
        if (hasSmgAssets) {
            bool big = (sizeScale >= 0.41f * uiScale);
            smg_ui::FontId fid = (big && smg.hasFont(smg_ui::FONT_MENU)) ? smg_ui::FONT_MENU : smg_ui::FONT_MSG;
            if (smg.hasFont(fid)) {
                const auto& f = smg.font(fid);
                float pxH = sizeScale * 44.0f;
                float s = (f.lineHeight > 0.0f) ? (pxH / f.lineHeight) : 1.0f;
                float strW = f.measureText(text, pxH);
                float curX = x;
                if (align == 1) curX -= strW * 0.5f;
                else if (align == 2) curX -= strW;
                // MessageFont26 is I4 (mode 12 alpha-tint); MenuFont64 is IA4 (mode 11 dual-tint GX TEV)
                float mode = (f.gxFmt == 0 || f.gxFmt == 1) ? 12.0f : (f.isIntensity ? 11.0f : 10.0f);
                Color tb = (mode == 11.0f) ? rgba(c.r * 0.45f, c.g * 0.45f, c.b * 0.45f, c.a) : rgba(0.0f, 0.0f, 0.0f, 1.0f);
                const char* p = text;
                while (uint32_t cp = smg_ui::parser::nextUtf8(p)) {
                    smg_ui::GlyphInfo g;
                    if (!f.lookupGlyph(cp, g)) {
                        curX += f.defaultGlyph.advance * s;
                        continue;
                    }
                    if (g.sheet < f.sheetTex.size() && f.sheetTex[g.sheet] != 0 && cp != ' ') {
                        float gx = curX + g.left * s;
                        float gy = baseline - f.baselinePos * s;
                        float gw = f.cellWidth * s;
                        float gh = f.cellHeight * s;
                        drawSmgTexQuad(f.sheetTex[g.sheet], gx, gy, gx + gw, gy + gh,
                                       g.u0, g.v0, g.u1, g.v1, c, mode, tb);
                    }
                    curX += g.advance * s;
                }
                return;
            }
        }
        float strW = measureUiText(text, sizeScale);
        float curX = x;
        if (align == 1) curX -= strW * 0.5f;      // Center
        else if (align == 2) curX -= strW;        // Right

        for (const char* p = text; *p; p++) {
            char ch = *p;
            if (ch < 32 || ch >= 127) continue;
            const ui_font::Glyph& g = face.glyphs[ch - 32];
            float gx = curX + g.left * sizeScale;
            float gy = baseline - g.top * sizeScale;
            float gw = g.w * sizeScale;
            float gh = g.h * sizeScale;
            float u0 = (float)g.x / (float)face.width;
            float v0 = (float)g.y / (float)face.height;
            float u1 = (float)(g.x + g.w) / (float)face.width;
            float v1 = (float)(g.y + g.h) / (float)face.height;

            addQuad(gx, gy, gx + gw, gy + gh, u0, v0, u1, v1, c, 2.0f, 0.0f);
            curX += (g.advance * 0.25f) * sizeScale;
        }
    };

    // Real SMG NumberFont (Font.arc/numberfont.brfnt) for glossy outlined numeric HUD counters
    auto drawSmgDigits = [&](const char* digits, float x, float baseline, float pxHeight, const Color& c, int align = 0) -> bool {
        if (!hasSmgAssets || !smg.hasFont(smg_ui::FONT_NUM) || !digits || !*digits) return false;
        const auto& f = smg.font(smg_ui::FONT_NUM);
        float s = (f.lineHeight > 0.0f) ? (pxHeight / f.lineHeight) : 1.0f;
        float strW = f.measureText(digits, pxHeight);
        float curX = x;
        if (align == 1) curX -= strW * 0.5f;
        else if (align == 2) curX -= strW;
        for (const char* p = digits; *p; p++) {
            if (*p < '0' || *p > '9') return false;
        }
        const char* p = digits;
        while (uint32_t cp = smg_ui::parser::nextUtf8(p)) {
            smg_ui::GlyphInfo g;
            if (!f.lookupGlyph(cp, g)) continue;
            if (g.sheet < f.sheetTex.size() && f.sheetTex[g.sheet] != 0) {
                float gx = curX + g.left * s;
                float gy = baseline - f.baselinePos * s;
                drawSmgTexQuad(f.sheetTex[g.sheet], gx, gy, gx + f.cellWidth * s, gy + f.cellHeight * s,
                               g.u0, g.v0, g.u1, g.v1, c, 10.0f, rgba(0, 0, 0, 1));
            }
            curX += g.advance * s;
        }
        return true;
    };

    auto drawStatusChip = [&](float x, float y, const char* label, const Color& chipBg, const Color& textCol, const Color& dotCol) {
        float strW = measureUiText(label, 0.28f * uiScale);
        float chipW = strW + 28.0f * uiScale;
        float chipH = 22.0f * uiScale;
        if (!drawSmgCapsule(x, y, x + chipW, y + chipH, smg_ui::TEX_BTN_A, dotCol, chipBg, 1.0f, false)) {
            drawRoundRect(x, y, x + chipW, y + chipH, 11.0f * uiScale, chipBg);
        }
        drawCircle(x + 9.5f * uiScale, y + chipH * 0.5f, 3.2f * uiScale, dotCol);
        drawText(label, x + 16.5f * uiScale, y + 15.0f * uiScale, 0.28f * uiScale, textCol, 0);
    };

    auto drawM3Switch = [&](float x, float y, float swW, float swH, float anim) {
        float r = swH * 0.5f;
        float t = std::max(0.0f, std::min(1.0f, anim));
        // Real SMG button capsule track + pearl orb
        Color trackOffBg = rgba(0.18f, 0.24f, 0.34f, 0.90f * uiFade);
        Color trackOffBorder = rgba(0.76f, 0.86f, 0.98f, 0.80f * uiFade);
        Color trackOnBg = rgba(0.06f, 0.56f, 0.98f, 0.98f * uiFade);
        Color trackOnBorder = rgba(0.92f, 0.98f, 1.00f, 1.00f * uiFade);

        Color curTrackBg = {
            trackOffBg.r + (trackOnBg.r - trackOffBg.r) * t,
            trackOffBg.g + (trackOnBg.g - trackOffBg.g) * t,
            trackOffBg.b + (trackOnBg.b - trackOffBg.b) * t,
            trackOffBg.a + (trackOnBg.a - trackOffBg.a) * t
        };
        Color curTrackBorder = {
            trackOffBorder.r + (trackOnBorder.r - trackOffBorder.r) * t,
            trackOffBorder.g + (trackOnBorder.g - trackOffBorder.g) * t,
            trackOffBorder.b + (trackOnBorder.b - trackOffBorder.b) * t,
            trackOffBorder.a + (trackOnBorder.a - trackOffBorder.a) * t
        };

        if (!drawSmgCapsule(x, y, x + swW, y + swH, smg_ui::TEX_BTN_A, curTrackBorder, curTrackBg, uiFade, true)) {
            drawRoundRect(x, y, x + swW, y + swH, r, curTrackBorder);
            drawRoundRect(x + 1.5f * uiScale, y + 1.5f * uiScale, x + swW - 1.5f * uiScale, y + swH - 1.5f * uiScale, r - 1.5f * uiScale, curTrackBg);
        }

        float curThumbR = r * (0.72f + 0.08f * t);
        float thumbMinX = x + r;
        float thumbMaxX = x + swW - r;
        float curThumbX = thumbMinX + (thumbMaxX - thumbMinX) * t;
        drawCircle(curThumbX, y + r + 1.0f * uiScale, curThumbR, rgba(0.0f, 0.0f, 0.0f, 0.24f * uiFade));
        Color curThumbCol = {
            0.90f + 0.10f * t,
            0.94f + 0.04f * t,
            0.98f - 0.14f * t,
            uiFade
        };
        drawCircle(curThumbX, y + r, curThumbR, rgba(1.0f, 1.0f, 1.0f, uiFade));
        drawCircle(curThumbX, y + r, curThumbR * 0.84f, curThumbCol);
        drawCircle(curThumbX - curThumbR * 0.22f, y + r - curThumbR * 0.26f, curThumbR * 0.28f, rgba(1.0f, 1.0f, 1.0f, 0.65f * uiFade));
    };

    auto drawSegmentedGroup = [&](float x, float y, float grpW, float grpH, const char** labels, int count, int activeIdx) {
        if (!drawSmgCapsule(x, y, x + grpW, y + grpH, smg_ui::TEX_BTN_C,
                            rgba(0.55f, 0.82f, 1.00f, 0.85f), rgba(0.06f, 0.16f, 0.28f, 0.88f), uiFade, true)) {
            float r = grpH * 0.5f;
            drawRoundRect(x, y, x + grpW, y + grpH, r, rgba(0.88f, 0.92f, 0.98f, 0.52f * uiFade));
            drawRoundRect(x + 1.4f * uiScale, y + 1.4f * uiScale, x + grpW - 1.4f * uiScale, y + grpH - 1.4f * uiScale, std::max(1.0f, r - 1.4f * uiScale), rgba(0.08f, 0.10f, 0.15f, 0.82f * uiFade));
        }

        float segW = (grpW - 4.0f * uiScale) / (float)count;
        for (int i = 0; i < count; i++) {
            float sx0 = x + 2.0f * uiScale + i * segW;
            float sx1 = sx0 + segW;
            bool active = (i == activeIdx);
            if (active) {
                if (!drawSmgCapsule(sx0, y + 2.0f * uiScale, sx1, y + grpH - 2.0f * uiScale, smg_ui::TEX_BTN_A,
                                    rgba(0.0f, 0.63f, 1.00f, 1.0f), rgba(1.00f, 1.00f, 1.00f, 1.0f), uiFade, false)) {
                    float ar = std::max(1.0f, grpH * 0.5f - 2.0f * uiScale);
                    drawRoundRect(sx0, y + 2.0f * uiScale, sx1, y + grpH - 2.0f * uiScale, ar, rgba(0.95f, 0.98f, 1.00f, 0.98f * uiFade));
                    drawRoundRect(sx0 + 1.2f * uiScale, y + 3.2f * uiScale, sx1 - 1.2f * uiScale, y + grpH - 3.2f * uiScale, std::max(1.0f, ar - 1.2f * uiScale), rgba(0.14f, 0.56f, 0.96f, 0.98f * uiFade));
                }
                Color actTxt = hasSmgAssets ? rgba(0.16f, 0.20f, 0.26f, uiFade) : rgba(1.0f, 1.0f, 1.0f, uiFade);
                drawText(labels[i], (sx0 + sx1) * 0.5f, y + grpH * 0.65f, 0.31f * uiScale, actTxt, 1);
            } else {
                drawText(labels[i], (sx0 + sx1) * 0.5f, y + grpH * 0.65f, 0.31f * uiScale, rgba(0.90f, 0.94f, 1.00f, 0.90f * uiFade), 1);
                if (i > 0 && (i - 1) != activeIdx) {
                    drawRoundRect(sx0 - 0.5f, y + 7.0f * uiScale, sx0 + 0.5f, y + grpH - 7.0f * uiScale, 0.0f, rgba(1.0f, 1.0f, 1.0f, 0.18f * uiFade));
                }
            }
        }
    };

    PortGameHudInfo liveHud{};
    port_game_get_hud_info(&liveHud);

    // -------------------------------------------------------------
    // Draw On-Screen Controls (HUD) - HIDDEN on ALL real SMG UI menus!
    // (Title Screen, File Select, Pause Menu, Yes/No, Galaxy Select, Galaxy Map, Picture Book)
    // -------------------------------------------------------------
    if (mSettings.showControls && mDrawerAnim < 0.98f && !liveHud.inMenuMode && !liveHud.onTitleScreen && !liveHud.pauseMenuSelecting) {
        float hudOp = op * (1.0f - mDrawerAnim * 0.75f);
        float cutoutInset = mSettings.showCameraCutout ? 0.0f : (42.0f * baseDpi);

        // ---------------------------------------------------------
        // 1. Virtual Joystick - Precision Minimalist Reticle & Laser Tether
        // ---------------------------------------------------------
        float defaultStickX = 175.0f * scale + cutoutInset + mSettings.stickOffsetX;
        float defaultStickY = h - 175.0f * scale + mSettings.stickOffsetY;
        float baseX = (mStickPointerId >= 0) ? mStickBaseX : defaultStickX;
        float baseY = (mStickPointerId >= 0) ? mStickBaseY : defaultStickY;
        float knobX = (mStickPointerId >= 0) ? mStickKnobX : baseX;
        float knobY = (mStickPointerId >= 0) ? mStickKnobY : baseY;
        float baseR = 95.0f * scale;
        float knobR = 38.0f * scale;
        bool stickActive = (mStickPointerId >= 0);

        // Base Plate: Translucent dark glass disc
        drawCircle(baseX, baseY, baseR, rgba(0.05f, 0.07f, 0.11f, hudOp * 0.28f));

        // Outer Reticle: Razor-thin anti-aliased ring
        drawRing(baseX, baseY, baseR, 0.96f, rgba(0.60f, 0.80f, 1.0f, hudOp * 0.45f));

        // Cardinal Precision Orientation Ticks (N, S, E, W)
        float tickIn = baseR * 0.84f;
        float tickOut = baseR * 0.95f;
        float tickW = 2.0f * scale;
        Color tickCol = rgba(0.75f, 0.88f, 1.0f, hudOp * 0.50f);
        drawLine(baseX, baseY - tickOut, baseX, baseY - tickIn, tickW, tickCol); // N
        drawLine(baseX, baseY + tickIn, baseX, baseY + tickOut, tickW, tickCol); // S
        drawLine(baseX - tickOut, baseY, baseX - tickIn, baseY, tickW, tickCol); // W
        drawLine(baseX + tickIn, baseY, baseX + tickOut, baseY, tickW, tickCol); // E

        // Deadzone Center Target: Minimalist ring & center micro-dot
        drawRing(baseX, baseY, 13.0f * scale, 0.86f, rgba(0.50f, 0.70f, 1.0f, hudOp * 0.35f));
        drawCircle(baseX, baseY, 2.5f * scale, rgba(1.0f, 1.0f, 1.0f, hudOp * 0.60f));

        // Dynamic Luminous Laser Tether (Center to Knob deflection vector)
        float sDx = knobX - baseX;
        float sDy = knobY - baseY;
        float sDist = sqrtf(sDx * sDx + sDy * sDy);
        if (sDist > 5.0f * scale) {
            // Soft cyan outer glow tether
            drawLine(baseX, baseY, knobX, knobY, 3.2f * scale, rgba(0.22f, 0.74f, 0.97f, hudOp * 0.65f));
            // Crisp white core laser beam
            drawLine(baseX, baseY, knobX, knobY, 1.4f * scale, rgba(1.0f, 1.0f, 1.0f, hudOp * 0.85f));
        }

        // Floating Frosted Thumb Puck
        float kpR = stickActive ? (knobR * 1.04f) : knobR;
        // Knob base disc
        drawCircle(knobX, knobY, kpR, rgba(0.09f, 0.13f, 0.22f, hudOp * (stickActive ? 0.85f : 0.65f)));
        // Outer glowing rim
        Color knobRim = stickActive ? rgba(0.22f, 0.74f, 0.97f, hudOp * 0.95f) : rgba(0.60f, 0.80f, 1.0f, hudOp * 0.65f);
        drawRing(knobX, knobY, kpR, 0.90f, knobRim);
        // Inner concentric thumb groove ring
        drawRing(knobX, knobY, kpR * 0.68f, 0.93f, rgba(1.0f, 1.0f, 1.0f, hudOp * 0.35f));
        // Center tactile micro-dot
        drawCircle(knobX, knobY, 3.0f * scale, stickActive ? rgba(0.22f, 0.74f, 0.97f, hudOp * 0.95f) : rgba(1.0f, 1.0f, 1.0f, hudOp * 0.50f));

        // ---------------------------------------------------------
        // 2. Action Buttons - Frosted Glass with Signature Micro-Accents
        // ---------------------------------------------------------
        float btnBaseX = w - 160.0f * scale - cutoutInset + mSettings.buttonOffsetX;
        float btnBaseY = h - 160.0f * scale + mSettings.buttonOffsetY;

        auto drawModernButton = [&](float cx, float cy, float r, const char* label, uint32_t accentHex, bool pressed, int specialGlyph = 0) {
            float pr = pressed ? (r * 0.93f) : r;
            float baseAlpha = pressed ? (hudOp * 0.88f) : (hudOp * 0.36f);
            float borderAlpha = pressed ? (hudOp * 0.98f) : (hudOp * 0.65f);
            float ringAlpha = pressed ? (hudOp * 0.85f) : (hudOp * 0.25f);

            // Frosted dark glass base plate
            Color baseBg = pressed ? hexColor(accentHex, baseAlpha) : rgba(0.06f, 0.08f, 0.13f, baseAlpha);
            drawCircle(cx, cy, pr, baseBg);

            // Thin luminous perimeter ring (1.5px)
            Color outerRing = pressed ? rgba(1.0f, 1.0f, 1.0f, borderAlpha) : hexColor(accentHex, borderAlpha);
            drawRing(cx, cy, pr, 0.92f, outerRing);

            // Inner concentric frosted micro-ring
            drawRing(cx, cy, pr * 0.80f, 0.95f, rgba(1.0f, 1.0f, 1.0f, ringAlpha));

            // High-contrast clean glyph / typography
            Color glyphCol = pressed ? rgba(1.0f, 1.0f, 1.0f, hudOp * 1.0f) : rgba(0.92f, 0.95f, 1.0f, hudOp * 0.92f);

            if (specialGlyph == 1) { // SPIN: Procedural Cyclone glyph + clean micro-label
                float iconR = pr * 0.44f;
                drawCyclone(cx, cy - 5.0f * scale, iconR, glyphCol, 0.0f);
                drawText("SPIN", cx, cy + pr * 0.58f, 0.26f * scale, glyphCol, 1);
            } else if (specialGlyph == 2) { // PLUS (+): Modern precision cross
                float armLen = pr * 0.38f;
                float thick = 2.4f * scale;
                drawLine(cx - armLen, cy, cx + armLen, cy, thick, glyphCol);
                drawLine(cx, cy - armLen, cx, cy + armLen, thick, glyphCol);
            } else { // Standard typography (A, B, Z)
                float textSize = (r > 48.0f * scale) ? (0.64f * scale) : (0.54f * scale);
                drawText(label, cx, cy + 11.0f * scale, textSize, glyphCol, 1);
            }
        };

        // Button A (Jump) - Luminous Electric Cyan (#38BDF8)
        drawModernButton(btnBaseX, btnBaseY, 54.0f * scale, "A", 0x38BDF8, mBtnAPressed);

        // Button B (Star Bit Shoot) - Luminous Star Amber (#FBBF24)
        drawModernButton(btnBaseX - 120.0f * scale, btnBaseY + 25.0f * scale, 45.0f * scale, "B", 0xFBBF24, mBtnBPressed);

        // Button SPIN - Luminous Emerald Mint (#34D399) with Cyclone Glyph
        drawModernButton(btnBaseX + 35.0f * scale, btnBaseY - 130.0f * scale, 48.0f * scale, "SPIN", 0x34D399, mBtnSpinPressed, 1);

        // Button Z (Crouch) - Luminous Lavender Violet (#A78BFA)
        drawModernButton(btnBaseX - 90.0f * scale, btnBaseY - 105.0f * scale, 44.0f * scale, "Z", 0xA78BFA, mBtnZPressed);

        // Button + (Pause) - Minimalist Pearl Slate (#E2E8F0) with Vector Cross
        drawModernButton(w - 70.0f * scale - cutoutInset, 70.0f * scale, 34.0f * scale, "+", 0x94A3B8, mBtnPlusPressed, 2);

        // ---------------------------------------------------------
        // 3. Camera D-Pad - Directional Precision Disc with Chevrons & Camera Icon
        // ---------------------------------------------------------
        if (mSettings.showDpad) {
            float baseDpadX = mSettings.dpadOnRight ? (w - 380.0f * scale - cutoutInset) : (140.0f * scale + cutoutInset);
            float baseDpadY = mSettings.dpadOnRight ? (h - 220.0f * scale) : (h - 390.0f * scale);
            float dpadX = baseDpadX + mSettings.dpadOffsetX;
            float dpadY = baseDpadY + mSettings.dpadOffsetY;
            float dialR = 56.0f * scale;
            float armDist = 36.0f * scale;
            float chevronR = 14.0f * scale;

            // Frosted circular dial plate
            drawCircle(dpadX, dpadY, dialR, rgba(0.06f, 0.08f, 0.13f, hudOp * 0.32f));

            // Outer razor-thin precision ring
            drawRing(dpadX, dpadY, dialR, 0.95f, rgba(0.55f, 0.75f, 1.0f, hudOp * 0.42f));

            // Quadrant division hairlines (45 deg diagonals)
            float divInner = 20.0f * scale;
            float divOuter = dialR * 0.88f;
            float diag = 0.7071f;
            Color divCol = rgba(1.0f, 1.0f, 1.0f, hudOp * 0.16f);
            drawLine(dpadX + divInner * diag, dpadY + divInner * diag, dpadX + divOuter * diag, dpadY + divOuter * diag, 1.4f * scale, divCol);
            drawLine(dpadX - divInner * diag, dpadY + divInner * diag, dpadX - divOuter * diag, dpadY + divOuter * diag, 1.4f * scale, divCol);
            drawLine(dpadX + divInner * diag, dpadY - divInner * diag, dpadX + divOuter * diag, dpadY - divOuter * diag, 1.4f * scale, divCol);
            drawLine(dpadX - divInner * diag, dpadY - divInner * diag, dpadX - divOuter * diag, dpadY - divOuter * diag, 1.4f * scale, divCol);

            // 4 Directional Chevron Sectors (◀ ▶ ▲ ▼)
            auto drawDpadSector = [&](float cx, float cy, float rotAngle, bool pressed) {
                if (pressed) {
                    drawCircle(cx, cy, 20.0f * scale, rgba(0.22f, 0.74f, 0.97f, hudOp * 0.80f));
                    drawRing(cx, cy, 20.0f * scale, 0.88f, rgba(1.0f, 1.0f, 1.0f, hudOp * 0.95f));
                }
                Color chevCol = pressed ? rgba(1.0f, 1.0f, 1.0f, hudOp * 1.0f) : rgba(0.85f, 0.92f, 1.0f, hudOp * 0.75f);
                float chevSize = pressed ? (chevronR * 1.15f) : chevronR;
                drawChevron(cx, cy, chevSize, chevCol, rotAngle);
            };

            // Left (rot = PI)
            drawDpadSector(dpadX - armDist, dpadY, 3.14159265f, mBtnDpadLeft);
            // Right (rot = 0)
            drawDpadSector(dpadX + armDist, dpadY, 0.0f, mBtnDpadRight);
            // Up (rot = -PI/2)
            drawDpadSector(dpadX, dpadY - armDist, -1.5707963f, mBtnDpadUp);
            // Down (rot = PI/2)
            drawDpadSector(dpadX, dpadY + armDist, 1.5707963f, mBtnDpadDown);

            // Center Concave Hub with Modern Camera Icon (📷)
            float hubR = 18.0f * scale;
            drawCircle(dpadX, dpadY, hubR, rgba(0.09f, 0.13f, 0.22f, hudOp * 0.80f));
            drawRing(dpadX, dpadY, hubR, 0.88f, rgba(0.55f, 0.75f, 1.0f, hudOp * 0.55f));
            drawCameraIcon(dpadX, dpadY, 11.0f * scale, rgba(0.85f, 0.93f, 1.0f, hudOp * 0.90f));
        }
    }

    auto drawFpsPill = [&]() {
        float fpsX, fpsY, fpsW, fpsH, fpsBaseW;
        computeFpsRect(screenW, screenH, fpsX, fpsY, fpsW, fpsH, fpsBaseW);
        (void)fpsBaseW;
        float fpsScale = std::max(0.60f, std::min(2.20f, mSettings.fpsScale));
        float fs = baseDpi * fpsScale;

        char fpsTxt[32];
        if (mDisplayedFps >= 0) {
            snprintf(fpsTxt, sizeof(fpsTxt), "%d FPS", mDisplayedFps);
        } else {
            snprintf(fpsTxt, sizeof(fpsTxt), "-- FPS");
        }

        Color dotCol = rgba(0.45f, 0.65f, 0.85f, 0.90f);
        if (mDisplayedFps >= 55) {
            dotCol = rgba(0.290f, 0.871f, 0.502f, 1.0f); // Emerald green
        } else if (mDisplayedFps >= 35) {
            dotCol = rgba(0.984f, 0.749f, 0.141f, 1.0f); // Amber
        } else if (mDisplayedFps >= 0) {
            dotCol = rgba(0.960f, 0.360f, 0.360f, 1.0f); // Coral red
        }

        float pillR = fpsH * 0.5f;
        if (!drawSmgCapsule(fpsX, fpsY, fpsX + fpsW, fpsY + fpsH, smg_ui::TEX_BTN_C,
                            rgba(0.32f, 0.72f, 0.96f, 0.85f), rgba(0.03f, 0.14f, 0.24f, 0.84f), 1.0f, true)) {
            drawRoundRect(fpsX, fpsY, fpsX + fpsW, fpsY + fpsH, pillR, rgba(0.32f, 0.42f, 0.58f, 0.58f));
            float inset = 1.2f * baseDpi;
            drawRoundRect(fpsX + inset, fpsY + inset, fpsX + fpsW - inset, fpsY + fpsH - inset, std::max(1.0f, pillR - inset), rgba(0.06f, 0.08f, 0.12f, 0.84f));
        }
        drawCircle(fpsX + 12.0f * fs, fpsY + fpsH * 0.5f, 4.0f * fs, dotCol);
        char numOnly[16];
        if (mDisplayedFps >= 0 && snprintf(numOnly, sizeof(numOnly), "%d", mDisplayedFps) > 0 &&
            drawSmgDigits(numOnly, fpsX + 22.0f * fs, fpsY + 21.0f * fs, 18.0f * fs, rgba(1, 1, 1, 1), 0)) {
            drawText("FPS", fpsX + fpsW - 8.0f * fs, fpsY + 19.2f * fs, 0.26f * fs, rgba(0.88f, 0.94f, 1.0f, 0.96f), 2);
        } else {
            drawText(fpsTxt, fpsX + 22.0f * fs, fpsY + 19.2f * fs, 0.34f * fs, rgba(0.96f, 0.97f, 1.0f, 0.98f), 0);
        }
    };

    // -------------------------------------------------------------
    // Performance Overlay (FPS Counter)
    // -------------------------------------------------------------
    if (mSettings.showFpsCounter && !mEditLayoutMode) {
        drawFpsPill();
    }

    // -------------------------------------------------------------
    // Real SMG Component Buttons:
    //  - Title Screen: Settings button (top-right)
    //  - Pause Menu: Settings (+ Galaxy Warp in Plus) at bottom
    //  - Sub-Menus (File Select / Galaxy Map / Dialogs): Back arrow pill (bottom-left)
    //  - Active Gameplay: NO floating Settings button anywhere!
    // -------------------------------------------------------------
    auto drawRealSmgActionPill = [&](float x0, float y0, float x1, float y1, bool pressed, bool goldTheme,
                                     smg_ui::TexId iconId, const char* label) {
        float scPress = pressed ? 0.96f : 1.0f;
        float cx = (x0 + x1) * 0.5f;
        float cy = (y0 + y1) * 0.5f;
        float hw = (x1 - x0) * 0.5f * scPress;
        float hh = (y1 - y0) * 0.5f * scPress;
        float ax0 = cx - hw, ay0 = cy - hh, ax1 = cx + hw, ay1 = cy + hh;
        Color rim = goldTheme ? rgba(0.96f, 0.72f, 0.08f, 1.0f) : rgba(0.0f, 0.63f, 1.0f, 1.0f);
        Color fill = goldTheme ? rgba(1.0f, 0.96f, 0.78f, 1.0f) : rgba(1.0f, 1.0f, 1.0f, 1.0f);
        Color txtCol = goldTheme ? rgba(0.24f, 0.14f, 0.02f, 1.0f) : rgba(0.24f, 0.27f, 0.32f, 1.0f); // exact pausemenu.brlyt Txt1 charcoal!
        if (!drawSmgCapsule(ax0, ay0, ax1, ay1, smg_ui::TEX_BTN_A, rim, fill, 1.0f, true)) {
            float pr = hh;
            drawRoundRect(ax0, ay0 + 2.5f * uiScale, ax1, ay1 + 2.5f * uiScale, pr, rgba(0.0f, 0.0f, 0.0f, 0.30f));
            drawRoundRect(ax0, ay0, ax1, ay1, pr, rim);
            drawRoundRect(ax0 + 2.0f * uiScale, ay0 + 2.0f * uiScale, ax1 - 2.0f * uiScale, ay1 - 2.0f * uiScale, pr - 2.0f * uiScale, fill);
        }
        float ix = ax0 + 24.0f * uiScale;
        if (!drawSmgIcon(iconId, ix, cy, 24.0f * uiScale, 1.0f,
                         goldTheme ? rgba(0.65f, 0.38f, 0.02f, 1.0f) : rgba(0.0f, 0.45f, 0.85f, 1.0f),
                         goldTheme ? rgba(1.0f, 0.92f, 0.45f, 1.0f) : rgba(0.10f, 0.50f, 0.90f, 1.0f))) {
            if (goldTheme) drawStar(ix, cy, 9.0f * uiScale, rgba(1.0f, 0.82f, 0.12f, 1.0f), 0.0f);
            else if (iconId == smg_ui::TEX_ICON_BACK) drawChevron(ix, cy, 9.0f * uiScale, txtCol, 3.14159265f);
            else drawCogwheel(ix, cy, 9.0f * uiScale, rgba(0.08f, 0.48f, 0.90f, 1.0f), cogRot);
        }
        drawText(label, cx + 10.0f * uiScale, cy + 6.0f * uiScale, 0.35f * uiScale, txtCol, 1);
    };

    if (mDrawerAnim < 0.95f && liveHud.onTitleScreen) {
        float btnW = 166.0f * uiScale;
        float btnH = 48.0f * uiScale;
        float bx1 = w - 24.0f * uiScale;
        float bx0 = bx1 - btnW;
        float by0 = 22.0f * uiScale;
        drawRealSmgActionPill(bx0, by0, bx1, by0 + btnH, mBtnCfgPressed, false, smg_ui::TEX_ICON_GET_STAR, "Settings");
    } else if (mDrawerAnim < 0.95f && liveHud.pauseMenuSelecting) {
        float pH = 48.0f * uiScale;
        float pY0 = h - pH - 20.0f * uiScale;
        float pY1 = pY0 + pH;
        if (mPlusEdition) {
            float btnW = 174.0f * uiScale;
            float gap = 16.0f * uiScale;
            float x0 = w * 0.5f - btnW - gap * 0.5f;
            float wx0 = w * 0.5f + gap * 0.5f;
            drawRealSmgActionPill(x0, pY0, x0 + btnW, pY1, mBtnCfgPressed, false, smg_ui::TEX_ICON_GET_STAR, "Settings");
            drawRealSmgActionPill(wx0, pY0, wx0 + btnW, pY1, mBtnWarpPressed, true, smg_ui::TEX_ICON_MAP, "Galaxy Warp");
        } else {
            float btnW = 192.0f * uiScale;
            float x0 = (w - btnW) * 0.5f;
            drawRealSmgActionPill(x0, pY0, x0 + btnW, pY1, mBtnCfgPressed, false, smg_ui::TEX_ICON_GET_STAR, "Settings");
        }
    } else if (mDrawerAnim < 0.95f && liveHud.inMenuMode) {
        float backW = 132.0f * uiScale;
        float backH = 46.0f * uiScale;
        float backX0 = 20.0f * uiScale;
        float backY0 = h - backH - 20.0f * uiScale;
        drawRealSmgActionPill(backX0, backY0, backX0 + backW, backY0 + backH, mBtnBackPressed, false, smg_ui::TEX_ICON_BACK, "Back");
    }

    // -------------------------------------------------------------
    // Draw Edit Layout Overlay
    // -------------------------------------------------------------
    if (mEditLayoutMode) {
        // Scrim
        drawRoundRect(0, 0, w, h, 0.0f, rgba(0.0f, 0.0f, 0.0f, 0.45f));

        // M3 Top bar card
        drawRoundRect(w * 0.5f - 240.0f, 30.0f, w * 0.5f + 240.0f, 95.0f, 20.0f, rgba(0.12f, 0.14f, 0.18f, 0.96f));
        drawText("DRAG TO MOVE • CORNER TO RESIZE FPS", w * 0.5f, 55.0f, 0.40f, rgba(0.90f, 0.92f, 0.96f, 1.0f), 1);

        // Save button (M3 Primary Pill)
        float saveBtnX = w * 0.5f - 110.0f;
        drawRoundRect(saveBtnX, 65.0f, saveBtnX + 100.0f, 90.0f, 12.0f, rgba(0.043f, 0.341f, 0.816f, 0.95f));
        drawText("SAVE", saveBtnX + 50.0f, 83.0f, 0.42f, rgba(1.0f, 1.0f, 1.0f, 1.0f), 1);

        // Reset button (M3 Outline Pill)
        float rstBtnX = w * 0.5f + 10.0f;
        drawRoundRect(rstBtnX, 65.0f, rstBtnX + 100.0f, 90.0f, 12.0f, rgba(0.35f, 0.18f, 0.20f, 0.95f));
        drawText("RESET", rstBtnX + 50.0f, 83.0f, 0.42f, rgba(1.0f, 1.0f, 1.0f, 1.0f), 1);

        if (mSettings.showControls) {
            // Stick cluster bounding outline
            float defaultStickX = 175.0f * scale + mSettings.stickOffsetX;
            float defaultStickY = h - 175.0f * scale + mSettings.stickOffsetY;
            drawRing(defaultStickX, defaultStickY, 120.0f * scale, 0.96f, rgba(0.40f, 0.65f, 0.98f, 0.85f));
            drawText("JOYSTICK", defaultStickX, defaultStickY - 130.0f * scale, 0.45f, rgba(0.40f, 0.65f, 0.98f, 0.95f), 1);

            // Button cluster bounding outline
            float btnBaseX = w - 160.0f * scale + mSettings.buttonOffsetX;
            float btnBaseY = h - 160.0f * scale + mSettings.buttonOffsetY;
            drawRing(btnBaseX - 60.0f * scale, btnBaseY - 60.0f * scale, 160.0f * scale, 0.96f, rgba(0.40f, 0.65f, 0.98f, 0.85f));
            drawText("BUTTONS", btnBaseX - 60.0f * scale, btnBaseY - 230.0f * scale, 0.45f, rgba(0.40f, 0.65f, 0.98f, 0.95f), 1);

            // Camera D-Pad bounding outline
            if (mSettings.showDpad) {
                float baseDpadX = mSettings.dpadOnRight ? (w - 380.0f * scale) : (140.0f * scale);
                float baseDpadY = mSettings.dpadOnRight ? (h - 220.0f * scale) : (h - 390.0f * scale);
                float curDpadX = baseDpadX + mSettings.dpadOffsetX;
                float curDpadY = baseDpadY + mSettings.dpadOffsetY;
                drawRing(curDpadX, curDpadY, 78.0f * scale, 0.96f, rgba(0.40f, 0.65f, 0.98f, 0.85f));
                drawText("CAMERA D-PAD", curDpadX, curDpadY - 88.0f * scale, 0.42f, rgba(0.40f, 0.65f, 0.98f, 0.95f), 1);
            }
        }

        if (mSettings.showFpsCounter) {
            drawFpsPill();
            float fpsX, fpsY, fpsW, fpsH, fpsBaseW;
            computeFpsRect(screenW, screenH, fpsX, fpsY, fpsW, fpsH, fpsBaseW);
            (void)fpsBaseW;

            float pad = 4.0f * baseDpi;
            Color boxCol = rgba(0.220f, 0.741f, 0.969f, 0.95f);
            float x0 = fpsX - pad, y0 = fpsY - pad, x1 = fpsX + fpsW + pad, y1 = fpsY + fpsH + pad;
            float stroke = 2.0f * baseDpi;
            drawLine(x0, y0, x1, y0, stroke, boxCol);
            drawLine(x1, y0, x1, y1, stroke, boxCol);
            drawLine(x1, y1, x0, y1, stroke, boxCol);
            drawLine(x0, y1, x0, y0, stroke, boxCol);

            // Bottom-right circular resize handle
            float hx = fpsX + fpsW + 2.0f * baseDpi;
            float hy = fpsY + fpsH + 2.0f * baseDpi;
            drawCircle(hx, hy, 11.0f * baseDpi, boxCol);
            drawCircle(hx, hy, 5.0f * baseDpi, rgba(1.0f, 1.0f, 1.0f, 1.0f));

            char fpsTag[32];
            int pct = (int)lroundf(mSettings.fpsScale * 100.0f);
            snprintf(fpsTag, sizeof(fpsTag), "FPS (%d%%)", pct);
            float labelY = (fpsY > 36.0f * baseDpi) ? (y0 - 8.0f * baseDpi) : (y1 + 20.0f * baseDpi);
            drawText(fpsTag, fpsX + fpsW * 0.5f, labelY, 0.34f * baseDpi, boxCol, 1);
        }
    }

    // -------------------------------------------------------------
    // Authentic Super Mario Galaxy Wii UI Overlay (Floats over Live Game!)
    // -------------------------------------------------------------
    if (mDrawerAnim > 0.02f) {
        float oa = std::max(0.0f, std::min(1.0f, mDrawerAnim));
        float slideY = (1.0f - oa) * 20.0f * uiScale;
        auto sc = [&](Color c) { c.a *= oa; return c; };

        // 1. Live Game Frosted Veil (Matches SMG's real Pause Menu instead of opaque neon wallpaper)
        if (liveHud.inGame) {
            addGradRect(0.0f, 0.0f, w, h,
                        rgba(0.015f, 0.022f, 0.048f, 0.52f * oa),
                        rgba(0.010f, 0.016f, 0.040f, 0.68f * oa));
            // Subtle top-right & bottom-left Wii pause glow vignette
            drawCircle(w * 0.85f, h * 0.12f, h * 0.55f, rgba(0.28f, 0.62f, 1.0f, 0.06f * oa));
        } else {
            // Soft SMG File Select twilight backdrop when no game scene is running yet
            addGradRect(0.0f, 0.0f, w, h,
                        rgba(0.022f, 0.036f, 0.115f, 0.96f * oa),
                        rgba(0.045f, 0.068f, 0.185f, 0.97f * oa));
            drawCircle(w * 0.50f, h * 0.25f, h * 0.62f, rgba(0.20f, 0.45f, 0.92f, 0.10f * oa));
        }

        // Authentic Wii SMG Glass Plaque Geometry & Palette
        float railX0 = 18.0f * uiScale;
        float railW = 224.0f * uiScale;
        float railX1 = railX0 + railW;
        float railTopY = sideTopY;
        float railBotY = h - 16.0f * uiScale;

        mDeckLeftX = railX1 + 14.0f * uiScale;
        mDeckTopY = headerH + 14.0f * uiScale;
        mDeckBottomY = h - 16.0f * uiScale;
        float deckX0 = mDeckLeftX;
        float deckX1 = w - 20.0f * uiScale;
        float deckW = std::max(280.0f * uiScale, deckX1 - deckX0);
        float colGap = 14.0f * uiScale;
        bool twoCol = (deckW >= 620.0f * uiScale);
        float colW = twoCol ? ((deckW - colGap) * 0.5f) : deckW;
        float visibleDeckH = std::max(1.0f, mDeckBottomY - mDeckTopY);

        // Exact PauseMenu.arc (pausemenu.brlyt) Cerulean Teal Stagebase palette!
        Color cCardBg = sc(rgba(0.025f, 0.165f, 0.245f, 0.88f));
        Color cCardBgAlt = sc(rgba(0.040f, 0.215f, 0.310f, 0.92f));
        Color cCardBorder = sc(rgba(0.45f, 0.84f, 1.00f, 0.92f));
        Color cCardBorderGold = sc(rgba(1.00f, 0.87f, 0.34f, 0.96f));
        Color cDivider = sc(rgba(1.00f, 1.00f, 1.00f, 0.16f));
        Color cHeader = sc(rgba(0.55f, 0.90f, 1.00f, 1.0f));
        Color cGold = sc(rgba(1.00f, 0.87f, 0.28f, 1.0f));
        Color cTextPrimary = sc(rgba(0.99f, 0.99f, 1.00f, 1.0f));
        Color cTextSecondary = sc(rgba(0.84f, 0.91f, 0.97f, 0.92f));
        float swW = 50.0f * uiScale, swH = 28.0f * uiScale;

        auto pushFixedHit = [&](float x0, float y0, float x1, float y1, int kind, int arg0 = 0, int arg1 = 0, float p0 = 0.0f, float p1 = 0.0f) {
            if (x1 <= x0 || y1 <= y0) return;
            mSettingsHits.push_back({x0, y0, x1, y1, kind, arg0, arg1, p0, p1, true});
        };
        auto pushDeckHit = [&](float x0, float y0, float x1, float y1, int kind, int arg0 = 0, int arg1 = 0, float p0 = 0.0f, float p1 = 0.0f) {
            float cy0 = std::max(mDeckTopY, y0);
            float cy1 = std::min(mDeckBottomY, y1);
            if (cy1 <= cy0 || x1 <= x0) return;
            mSettingsHits.push_back({x0, cy0, x1, cy1, kind, arg0, arg1, p0, p1, false});
        };

        auto drawSectionTitle = [&](float x0, float y, const char* title, const Color& accent, bool starGlyph = true) {
            smg_ui::TexId icon = starGlyph ? smg_ui::TEX_ICON_GET_STAR : smg_ui::TEX_ICON_HAND_STAR;
            if (!drawSmgIcon(icon, x0 + 18.0f * uiScale, y + 18.0f * uiScale, 16.0f * uiScale, oa,
                             rgba(0.10f, 0.55f, 0.95f, 1.0f), accent)) {
                if (starGlyph) drawStar(x0 + 17.0f * uiScale, y + 18.0f * uiScale, 6.8f * uiScale, accent, sinf(animPhase * 1.4f) * 0.14f);
                else drawSparkle(x0 + 17.0f * uiScale, y + 18.0f * uiScale, 6.2f * uiScale, accent, animPhase * 0.6f);
            }
            drawText(title, x0 + 31.0f * uiScale, y + 23.0f * uiScale, 0.31f * uiScale, sc(rgba(0.0f, 0.0f, 0.0f, 0.50f)), 0);
            drawText(title, x0 + 30.0f * uiScale, y + 22.0f * uiScale, 0.31f * uiScale, accent, 0);
        };

        auto drawGlossyBtn = [&](float x0, float y0, float x1, float y1, float r, const Color& rim, const Color& fill, const char* label, const Color& txtCol, float txtScale = 0.33f) {
            // Real PauseMenu.arc/mybuttonatypeside.tpl 6-quad mirrored Nintendo capsule!
            if (!drawSmgCapsule(x0, y0, x1, y1, smg_ui::TEX_BTN_A, sc(rim), sc(fill), oa, true)) {
                float hBtn = y1 - y0;
                float pr = std::min(r * 1.15f, hBtn * 0.5f);
                drawRoundRect(x0, y0 + 2.2f * uiScale, x1, y1 + 2.2f * uiScale, pr, rgba(0.0f, 0.0f, 0.0f, 0.30f * oa));
                drawRoundRect(x0, y0, x1, y1, pr, sc(rim));
                float inset = 1.6f * uiScale;
                drawRoundRect(x0 + inset, y0 + inset, x1 - inset, y1 - inset, std::max(1.0f, pr - inset), sc(fill));
            }
            float lum = txtCol.r * 0.299f + txtCol.g * 0.587f + txtCol.b * 0.114f;
            if (lum > 0.55f) {
                drawText(label, (x0 + x1) * 0.5f + 0.9f * uiScale, (y0 + y1) * 0.5f + 6.1f * uiScale, txtScale * uiScale, sc(rgba(0.0f, 0.0f, 0.0f, 0.42f)), 1);
            }
            drawText(label, (x0 + x1) * 0.5f, (y0 + y1) * 0.5f + 5.0f * uiScale, txtScale * uiScale, sc(txtCol), 1);
        };

        // ---------------------------------------------------------
        // A. Scrollable Right Observatory Content Deck (Rendered BEFORE Fixed Chrome)
        // ---------------------------------------------------------
        if (mWarpMenuOpen) {
            int matchingIndices[64];
            int matchingCount = 0;
            for (int i = 0; i < kNumGalaxies && matchingCount < 64; i++) {
                if (mWarpCategoryIndex == 0 || kGalaxies[i].category == mWarpCategoryIndex) {
                    matchingIndices[matchingCount++] = i;
                }
            }
            int warpCols = (deckW >= 600.0f * uiScale) ? 2 : 1;
            float cardH = 78.0f * uiScale;
            float rowGap = 10.0f * uiScale;
            float rowStep = cardH + rowGap;
            int rows = (matchingCount + warpCols - 1) / warpCols;
            float totalWarpH = rows * rowStep + 8.0f * uiScale;
            mWarpMaxScroll = std::max(0.0f, totalWarpH - visibleDeckH);

            if (fabsf(mWarpScrollY - mWarpScrollTarget) > 0.5f) {
                mWarpScrollY += (mWarpScrollTarget - mWarpScrollY) * (1.0f - expf(-18.0f * dt));
                mDirty = true;
            } else {
                mWarpScrollY = mWarpScrollTarget;
            }
            mWarpScrollY = std::max(0.0f, std::min(mWarpScrollY, mWarpMaxScroll));
            mWarpScrollTarget = std::max(0.0f, std::min(mWarpScrollTarget, mWarpMaxScroll));

            float wCardW = (warpCols == 2) ? ((deckW - colGap - 10.0f * uiScale) * 0.5f) : (deckW - 10.0f * uiScale);
            for (int m = 0; m < matchingCount; m++) {
                int i = matchingIndices[m];
                int row = m / warpCols;
                int col = m % warpCols;
                float cardX0 = deckX0 + col * (wCardW + colGap);
                float cardX1 = cardX0 + wCardW;
                float cardY = mDeckTopY + slideY + row * rowStep - mWarpScrollY;

                if (cardY + cardH >= mDeckTopY - 24.0f && cardY <= mDeckBottomY + 24.0f) {
                    bool isSel = (mWarpSelectedGalaxy == i);
                    Color bg = isSel ? sc(rgba(0.09f, 0.22f, 0.48f, 0.96f)) : cCardBg;
                    Color brd = isSel ? cGold : cCardBorder;
                    drawCard(cardX0, cardY, cardX1, cardY + cardH, 16.0f * uiScale, bg, brd);
                    pushDeckHit(cardX0, cardY, cardX1, cardY + cardH, HIT_WARP_CARD, i);

                    drawStar(cardX0 + 18.0f * uiScale, cardY + 21.0f * uiScale, 6.2f * uiScale, isSel ? cGold : cHeader, isSel ? animPhase * 0.8f : 0.0f);
                    drawText(kGalaxies[i].displayName, cardX0 + 30.0f * uiScale, cardY + 25.0f * uiScale, 0.35f * uiScale, cTextPrimary, 0);

                    const char* catName = kCategoryNames[kGalaxies[i].category];
                    drawText(catName, cardX1 - 14.0f * uiScale, cardY + 23.0f * uiScale, 0.26f * uiScale, isSel ? cGold : rgba(0.62f, 0.78f, 0.96f, 0.85f * oa), 2);

                    int maxSc = kGalaxies[i].maxScenarios;
                    float pillW = 28.0f * uiScale;
                    float pillGap = 5.0f * uiScale;
                    float pStartX = cardX0 + 14.0f * uiScale;
                    float pY = cardY + 40.0f * uiScale;
                    float pH = 27.0f * uiScale;

                    for (int s = 1; s <= maxSc; s++) {
                        float px0 = pStartX + (s - 1) * (pillW + pillGap);
                        float px1 = px0 + pillW;
                        bool sActive = isSel && (mWarpSelectedScenario == s);
                        Color pRim = sActive ? rgba(1.0f, 0.86f, 0.32f, 0.98f) : rgba(0.30f, 0.50f, 0.82f, 0.45f);
                        Color pBg = sActive ? rgba(0.08f, 0.42f, 0.92f, 1.0f) : rgba(0.09f, 0.14f, 0.32f, 0.92f);
                        char sBuf[8];
                        snprintf(sBuf, sizeof(sBuf), "%d", s);
                        drawGlossyBtn(px0, pY, px1, pY + pH, 9.0f * uiScale, pRim, pBg, sBuf, sActive ? rgba(1.0f, 0.96f, 0.78f, 1.0f) : rgba(0.78f, 0.86f, 0.98f, 0.90f), 0.31f);
                        pushDeckHit(px0, pY, px1, pY + pH, HIT_WARP_SCENARIO, i, s);
                    }

                    float qWarpX0 = cardX1 - 78.0f * uiScale;
                    float qWarpX1 = cardX1 - 12.0f * uiScale;
                    Color qRim = isSel ? rgba(0.45f, 0.96f, 0.65f, 0.95f) : rgba(0.32f, 0.68f, 0.95f, 0.55f);
                    Color qBg = isSel ? rgba(0.11f, 0.52f, 0.28f, 0.98f) : rgba(0.10f, 0.22f, 0.45f, 0.90f);
                    drawGlossyBtn(qWarpX0, pY, qWarpX1, pY + pH, 9.0f * uiScale, qRim, qBg, "WARP", isSel ? rgba(0.92f, 1.0f, 0.94f, 1.0f) : rgba(0.78f, 0.90f, 1.0f, 0.92f), 0.29f);
                    pushDeckHit(qWarpX0, pY, qWarpX1, pY + pH, HIT_WARP_QUICK, i);
                }
            }

            if (mWarpMaxScroll > 1.0f) {
                float thumbH = std::max(28.0f * uiScale, visibleDeckH * (visibleDeckH / totalWarpH));
                float thumbY = mDeckTopY + (mWarpScrollY / mWarpMaxScroll) * (visibleDeckH - thumbH);
                drawRoundRect(deckX1 - 4.0f * uiScale, thumbY, deckX1, thumbY + thumbH, 2.0f * uiScale, rgba(0.45f, 0.85f, 1.0f, 0.48f * oa));
            }
        } else {
            // Smooth deck scroll clamping using latest known max scroll
            mDrawerScrollY = std::max(0.0f, std::min(mDrawerScrollY, mSettingsMaxScroll));
            mDrawerScrollTarget = std::max(0.0f, std::min(mDrawerScrollTarget, mSettingsMaxScroll));
            if (fabsf(mDrawerScrollY - mDrawerScrollTarget) > 0.5f) {
                mDrawerScrollY += (mDrawerScrollTarget - mDrawerScrollY) * (1.0f - expf(-18.0f * dt));
                mDirty = true;
            } else {
                mDrawerScrollY = mDrawerScrollTarget;
            }

            float colY[2] = { 0.0f, 0.0f };
            float cardGap = 12.0f * uiScale;
            float scrollAreaW = deckW - (mSettingsMaxScroll > 1.0f ? 8.0f * uiScale : 0.0f);
            float effColW = twoCol ? ((scrollAreaW - colGap) * 0.5f) : scrollAreaW;

            auto placeCard = [&](int prefCol, float cardH, auto func) {
                int col = twoCol ? prefCol : 0;
                float cX0 = deckX0 + col * (effColW + colGap);
                float cX1 = cX0 + effColW;
                float y = mDeckTopY + slideY + colY[col] - mDrawerScrollY;
                colY[col] += cardH + cardGap;
                if (y + cardH >= mDeckTopY - 24.0f && y <= mDeckBottomY + 24.0f) {
                    func(cX0, cX1, effColW, y, cardH);
                }
            };

            auto drawLangSliderCard = [&](float cX0, float cX1, float cw, float y, float ch) {
                static const char* kLangNames[7] = {
                    "English", "Espanol", "Francais", "Deutsch", "Italiano", "Nederlands", "Japanese"
                };
                static const char* kLangCodes[7] = {
                    "EN", "ES", "FR", "DE", "IT", "NL", "JP"
                };
                drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorder);
                drawSectionTitle(cX0, y, "GAME LANGUAGE", cHeader, false);

                int curLang = std::max(0, std::min(6, mSettings.languageIndex));
                drawText(kLangNames[curLang], cX1 - 14.0f * uiScale, y + 22.0f * uiScale, 0.32f * uiScale, cGold, 2);

                float trackX0 = cX0 + 24.0f * uiScale;
                float trackX1 = cX1 - 24.0f * uiScale;
                float trackY = y + 54.0f * uiScale;
                float frac = (float)curLang / 6.0f;
                float knobX = trackX0 + frac * (trackX1 - trackX0);

                drawRoundRect(trackX0, trackY - 3.5f * uiScale, trackX1, trackY + 3.5f * uiScale, 3.5f * uiScale, sc(rgba(0.10f, 0.16f, 0.36f, 0.95f)));
                if (knobX > trackX0 + 1.0f) {
                    drawRoundRect(trackX0, trackY - 3.5f * uiScale, knobX, trackY + 3.5f * uiScale, 3.5f * uiScale, sc(rgba(0.14f, 0.54f, 0.98f, 1.0f)));
                }
                for (int l = 0; l < 7; l++) {
                    float stepX = trackX0 + ((float)l / 6.0f) * (trackX1 - trackX0);
                    bool isCur = (l == curLang);
                    Color dotCol = (l <= curLang) ? sc(rgba(0.68f, 0.94f, 1.0f, 0.98f)) : sc(rgba(0.36f, 0.48f, 0.72f, 0.75f));
                    drawCircle(stepX, trackY, 3.2f * uiScale, dotCol);
                    drawText(kLangCodes[l], stepX, y + 84.0f * uiScale, (isCur ? 0.29f : 0.25f) * uiScale, isCur ? cTextPrimary : cTextSecondary, 1);
                }
                drawCircle(knobX, trackY, 11.0f * uiScale, sc(rgba(0.22f, 0.80f, 1.0f, 0.98f)));
                drawCircle(knobX, trackY, 6.0f * uiScale, sc(rgba(1.0f, 0.98f, 0.88f, 1.0f)));
                pushDeckHit(cX0 + 8.0f * uiScale, y + 32.0f * uiScale, cX1 - 8.0f * uiScale, y + ch - 4.0f * uiScale, HIT_SLIDER_LANGUAGE, 0, 0, trackX0, trackX1);
                (void)cw;
            };

            auto drawHapticsCard = [&](float cX0, float cX1, float cw, float y, float ch) {
                drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorder);
                drawSectionTitle(cX0, y, "VIBRATION & HAPTICS", cHeader, false);
                float r1Y = y + 34.0f * uiScale;
                drawText("Tactile Haptic Feedback", cX0 + 14.0f * uiScale, r1Y + 18.0f * uiScale, 0.36f * uiScale, cTextPrimary, 0);
                drawText("Vibration pulse on buttons & UI clicks", cX0 + 14.0f * uiScale, r1Y + 34.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                drawM3Switch(cX1 - swW - 14.0f * uiScale, r1Y + 8.0f * uiScale, swW, swH, mSwAnimHaptics);
                pushDeckHit(cX0 + 8.0f * uiScale, r1Y, cX1 - 8.0f * uiScale, y + ch - 4.0f * uiScale, HIT_TOGGLE_HAPTICS);
                (void)cw;
            };

            auto drawDonateAndLogCards = [&](int col) {
                placeCard(col, 126.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorder);
                    drawSectionTitle(cX0, y, "SAVE DATA BACKUP & TRANSFER", cHeader, true);
                    bool hasSave = mCachedHasSave;
                    if (hasSave) {
                        drawStatusChip(cX0 + 14.0f * uiScale, y + 34.0f * uiScale, "Save Active (GameData.bin)", sc(rgba(0.10f, 0.34f, 0.22f, 0.90f)), sc(rgba(0.55f, 0.96f, 0.65f, 1.0f)), sc(rgba(0.290f, 0.871f, 0.502f, 1.0f)));
                    } else {
                        drawStatusChip(cX0 + 14.0f * uiScale, y + 34.0f * uiScale, "No Save Found Yet", sc(rgba(0.36f, 0.28f, 0.10f, 0.90f)), sc(rgba(1.0f, 0.88f, 0.42f, 1.0f)), cGold);
                    }
                    drawText("Back up or transfer your Stars across devices (.zip / .bin)", cX0 + 14.0f * uiScale, y + 71.0f * uiScale, 0.24f * uiScale, cTextSecondary, 0);
                    float gap = 10.0f * uiScale;
                    float btnW = (cw - 28.0f * uiScale - gap) * 0.5f;
                    float btnY = y + 81.0f * uiScale;
                    float btnX0 = cX0 + 14.0f * uiScale;
                    float btnX1 = btnX0 + btnW + gap;
                    drawGlossyBtn(btnX0, btnY, btnX0 + btnW, btnY + 35.0f * uiScale, 13.0f * uiScale,
                                  rgba(0.30f, 0.80f, 0.99f, 0.90f), rgba(0.06f, 0.38f, 0.86f, 0.98f),
                                  "EXPORT SAVE", rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.29f);
                    pushDeckHit(btnX0, btnY, btnX0 + btnW, btnY + 35.0f * uiScale, HIT_EXPORT_SAVE);
                    drawGlossyBtn(btnX1, btnY, btnX1 + btnW, btnY + 35.0f * uiScale, 13.0f * uiScale,
                                  rgba(1.0f, 0.86f, 0.30f, 0.92f), rgba(0.76f, 0.48f, 0.04f, 0.98f),
                                  "IMPORT SAVE", rgba(1.0f, 0.99f, 0.90f, 1.0f), 0.29f);
                    pushDeckHit(btnX1, btnY, btnX1 + btnW, btnY + 35.0f * uiScale, HIT_IMPORT_SAVE);
                });

                placeCard(col, 118.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, sc(rgba(0.95f, 0.42f, 0.46f, 0.55f)));
                    drawSectionTitle(cX0, y, "SUPPORT & DONATIONS", sc(rgba(0.98f, 0.48f, 0.52f, 1.0f)), true);
                    drawText("Support GalaxyMobile development on Ko-fi!", cX0 + 14.0f * uiScale, y + 40.0f * uiScale, 0.26f * uiScale, cTextSecondary, 0);
                    float btnY = y + 56.0f * uiScale;
                    drawGlossyBtn(cX0 + 14.0f * uiScale, btnY, cX1 - 14.0f * uiScale, btnY + 44.0f * uiScale, 15.0f * uiScale,
                                  rgba(1.0f, 0.62f, 0.66f, 0.85f), rgba(0.84f, 0.22f, 0.28f, 0.96f),
                                  "DONATE ON KO-FI (ko-fi.com/sebsies)", rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.31f);
                    pushDeckHit(cX0 + 14.0f * uiScale, btnY, cX1 - 14.0f * uiScale, btnY + 44.0f * uiScale, HIT_DONATE);
                    (void)cw;
                });

                placeCard(col, 118.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorder);
                    drawSectionTitle(cX0, y, "DEBUG & DIAGNOSTICS", cHeader, false);
                    drawText("Export engine log & device info for troubleshooting", cX0 + 14.0f * uiScale, y + 40.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                    float btnY = y + 56.0f * uiScale;
                    drawGlossyBtn(cX0 + 14.0f * uiScale, btnY, cX1 - 14.0f * uiScale, btnY + 44.0f * uiScale, 15.0f * uiScale,
                                  rgba(0.30f, 0.78f, 0.98f, 0.85f), rgba(0.06f, 0.38f, 0.86f, 0.96f),
                                  "SHARE DEBUG LOG", rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.32f);
                    pushDeckHit(cX0 + 14.0f * uiScale, btnY, cX1 - 14.0f * uiScale, btnY + 44.0f * uiScale, HIT_SHARE_LOG);
                    (void)cw;
                });
            };

            auto drawRiivolutionModsCard = [&](int col) {
                int totalMods = port_mods_count();
                int shownMods = std::min(totalMods, 5);
                bool pendingRestart = (port_mods_has_pending_changes() != 0);
                int enabledCount = 0;
                for (int mi = 0; mi < totalMods; mi++) {
                    PortModInfo info{};
                    if (port_mods_get(mi, &info) && info.enabled) enabledCount++;
                }
                float rowH = 44.0f * uiScale;
                float baseH = (totalMods > 0 ? 120.0f : 124.0f) * uiScale;
                if (pendingRestart) baseH += 22.0f * uiScale;
                float cardH = baseH + shownMods * rowH;

                placeCard(col, cardH, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, enabledCount > 0 ? cCardBorderGold : cCardBorder);
                    drawSectionTitle(cX0, y, "RIIVOLUTION MODS", enabledCount > 0 ? cGold : cHeader, enabledCount > 0);
                    char chipBuf[64];
                    if (totalMods == 0) {
                        snprintf(chipBuf, sizeof(chipBuf), "None Installed");
                    } else {
                        snprintf(chipBuf, sizeof(chipBuf), "%d Active / %d Installed", enabledCount, totalMods);
                    }
                    drawStatusChip(cX0 + 14.0f * uiScale, y + 34.0f * uiScale, chipBuf,
                                   enabledCount > 0 ? sc(rgba(0.10f, 0.34f, 0.22f, 0.90f)) : sc(rgba(0.18f, 0.22f, 0.32f, 0.90f)),
                                   enabledCount > 0 ? sc(rgba(0.55f, 0.96f, 0.65f, 1.0f)) : cTextSecondary,
                                   enabledCount > 0 ? sc(rgba(0.290f, 0.871f, 0.502f, 1.0f)) : cHeader);

                    float curY = y + 66.0f * uiScale;
                    if (totalMods == 0) {
                        drawText("Install Riivolution .zip or /sdcard/Riivolution packs",
                                 cX0 + 14.0f * uiScale, curY + 6.0f * uiScale, 0.24f * uiScale, cTextSecondary, 0);
                        curY += 14.0f * uiScale;
                    } else {
                        for (int mi = 0; mi < shownMods; mi++) {
                            PortModInfo info{};
                            if (!port_mods_get(mi, &info)) continue;
                            float ry = curY + mi * rowH;
                            drawRoundRect(cX0 + 10.0f * uiScale, ry + 2.0f * uiScale,
                                          cX1 - 10.0f * uiScale, ry + rowH - 2.0f * uiScale,
                                          10.0f * uiScale, sc(rgba(0.10f, 0.16f, 0.28f, 0.72f)));
                            char titleBuf[64];
                            snprintf(titleBuf, sizeof(titleBuf), "%.24s", info.name);
                            drawText(titleBuf, cX0 + 18.0f * uiScale, ry + 18.0f * uiScale, 0.31f * uiScale, cTextPrimary, 0);
                            char subBuf[96];
                            if (info.ppcPatchCount > 0) {
                                snprintf(subBuf, sizeof(subBuf), "%d files • %d PPC ASM skipped", info.fileCount, info.ppcPatchCount);
                            } else {
                                snprintf(subBuf, sizeof(subBuf), "%d files • %d new%s", info.fileCount, info.createdCount,
                                         info.saveId[0] ? " • Mod Save" : "");
                            }
                            drawText(subBuf, cX0 + 18.0f * uiScale, ry + 34.0f * uiScale, 0.22f * uiScale, cTextSecondary, 0);
                            drawM3Switch(cX1 - swW - 18.0f * uiScale, ry + 8.0f * uiScale, swW, swH, info.enabled ? 1.0f : 0.0f);
                            pushDeckHit(cX0 + 10.0f * uiScale, ry, cX1 - 10.0f * uiScale, ry + rowH, HIT_TOGGLE_MOD, mi);
                        }
                        curY += shownMods * rowH + 6.0f * uiScale;
                    }

                    if (pendingRestart) {
                        drawText("Restart app to apply mod changes on next boot!",
                                 cX0 + 14.0f * uiScale, curY + 8.0f * uiScale, 0.24f * uiScale, cGold, 0);
                        curY += 20.0f * uiScale;
                    }

                    float btnY = curY + 2.0f * uiScale;
                    drawGlossyBtn(cX0 + 14.0f * uiScale, btnY, cX1 - 14.0f * uiScale, btnY + 36.0f * uiScale, 14.0f * uiScale,
                                  rgba(0.32f, 0.78f, 0.99f, 0.88f), rgba(0.06f, 0.38f, 0.86f, 0.98f),
                                  totalMods > 0 ? "INSTALL / MANAGE MODS" : "INSTALL RIIVOLUTION MOD",
                                  rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.30f);
                    pushDeckHit(cX0 + 14.0f * uiScale, btnY, cX1 - 14.0f * uiScale, btnY + 36.0f * uiScale, HIT_OPEN_MOD_INSTALLER);
                    (void)cw;
                });
            };

            if (mInstallerMode == 0) {
                if (mSettingsTab == 0) {
                // =====================================================
                // Tab 0: Controls
                // =====================================================
                placeCard(0, 244.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorder);
                    drawSectionTitle(cX0, y, "ON-SCREEN CONTROLS (HUD)", cHeader, true);

                    float r1Y = y + 34.0f * uiScale;
                    drawText("Show Controls", cX0 + 14.0f * uiScale, r1Y + 18.0f * uiScale, 0.36f * uiScale, cTextPrimary, 0);
                    drawText("Display virtual thumbstick & buttons", cX0 + 14.0f * uiScale, r1Y + 34.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                    drawM3Switch(cX1 - swW - 14.0f * uiScale, r1Y + 8.0f * uiScale, swW, swH, mSwAnimShowControls);
                    pushDeckHit(cX0 + 8.0f * uiScale, r1Y, cX1 - 8.0f * uiScale, r1Y + 44.0f * uiScale, HIT_TOGGLE_SHOW_CONTROLS);

                    drawRoundRect(cX0 + 14.0f * uiScale, y + 80.0f * uiScale, cX1 - 14.0f * uiScale, y + 81.0f * uiScale, 0.5f, cDivider);

                    float r2Y = y + 82.0f * uiScale;
                    drawText("Camera D-Pad", cX0 + 14.0f * uiScale, r2Y + 18.0f * uiScale, 0.36f * uiScale, cTextPrimary, 0);
                    drawText("Directional camera rotation dial", cX0 + 14.0f * uiScale, r2Y + 34.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                    drawM3Switch(cX1 - swW - 14.0f * uiScale, r2Y + 8.0f * uiScale, swW, swH, mSwAnimShowDpad);
                    pushDeckHit(cX0 + 8.0f * uiScale, r2Y, cX1 - 8.0f * uiScale, r2Y + 44.0f * uiScale, HIT_TOGGLE_SHOW_DPAD);

                    drawRoundRect(cX0 + 14.0f * uiScale, y + 128.0f * uiScale, cX1 - 14.0f * uiScale, y + 129.0f * uiScale, 0.5f, cDivider);

                    float r3Y = y + 130.0f * uiScale;
                    drawText("D-Pad Placement", cX0 + 14.0f * uiScale, r3Y + 14.0f * uiScale, 0.32f * uiScale, cTextPrimary, 0);
                    const char* dpadSideOpts[2] = {"Left Hand", "Right Hand"};
                    float grpW = cw - 28.0f * uiScale;
                    float segY0 = r3Y + 18.0f * uiScale;
                    drawSegmentedGroup(cX0 + 14.0f * uiScale, segY0, grpW, 30.0f * uiScale, dpadSideOpts, 2, mSettings.dpadOnRight ? 1 : 0);
                    for (int s = 0; s < 2; s++) {
                        float sx0 = cX0 + 14.0f * uiScale + s * (grpW * 0.5f);
                        pushDeckHit(sx0, segY0 - 4.0f * uiScale, sx0 + grpW * 0.5f, segY0 + 34.0f * uiScale, HIT_SEG_DPAD_SIDE, s);
                    }

                    drawRoundRect(cX0 + 14.0f * uiScale, y + 184.0f * uiScale, cX1 - 14.0f * uiScale, y + 185.0f * uiScale, 0.5f, cDivider);

                    float r4Y = y + 186.0f * uiScale;
                    drawText("Joystick Placement", cX0 + 14.0f * uiScale, r4Y + 14.0f * uiScale, 0.32f * uiScale, cTextPrimary, 0);
                    const char* joyOpts[2] = {"Dynamic (Touch)", "Fixed Anchor"};
                    float joyY0 = r4Y + 18.0f * uiScale;
                    drawSegmentedGroup(cX0 + 14.0f * uiScale, joyY0, grpW, 30.0f * uiScale, joyOpts, 2, mSettings.dynamicStick ? 0 : 1);
                    for (int s = 0; s < 2; s++) {
                        float sx0 = cX0 + 14.0f * uiScale + s * (grpW * 0.5f);
                        pushDeckHit(sx0, joyY0 - 4.0f * uiScale, sx0 + grpW * 0.5f, joyY0 + 34.0f * uiScale, HIT_SEG_STICK_MODE, s);
                    }
                });

                placeCard(0, 186.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorder);
                    drawSectionTitle(cX0, y, "CONTROLLER (GAMEPAD & POINTER)", cHeader, false);

                    float grpW = cw - 28.0f * uiScale;
                    float r1Y = y + 32.0f * uiScale;
                    drawText("Right Joystick Mode", cX0 + 14.0f * uiScale, r1Y + 14.0f * uiScale, 0.32f * uiScale, cTextPrimary, 0);
                    const char* rStickOpts[2] = {"Star Pointer", "Camera"};
                    float rsY0 = r1Y + 18.0f * uiScale;
                    drawSegmentedGroup(cX0 + 14.0f * uiScale, rsY0, grpW, 30.0f * uiScale, rStickOpts, 2, mSettings.rightStickPointer ? 0 : 1);
                    for (int s = 0; s < 2; s++) {
                        float sx0 = cX0 + 14.0f * uiScale + s * (grpW * 0.5f);
                        pushDeckHit(sx0, rsY0 - 4.0f * uiScale, sx0 + grpW * 0.5f, rsY0 + 34.0f * uiScale, HIT_SEG_RIGHT_STICK_MODE, s);
                    }

                    drawRoundRect(cX0 + 14.0f * uiScale, y + 88.0f * uiScale, cX1 - 14.0f * uiScale, y + 89.0f * uiScale, 0.5f, cDivider);

                    float r2Y = y + 92.0f * uiScale;
                    drawText("Pointer Sensitivity", cX0 + 14.0f * uiScale, r2Y + 18.0f * uiScale, 0.33f * uiScale, cTextPrimary, 0);
                    float curSens = std::max(0.50f, std::min(3.00f, mSettings.rightStickSensitivity));
                    char sensTxt[32];
                    snprintf(sensTxt, sizeof(sensTxt), "%.2fx (%d%%)", curSens, (int)lroundf(curSens * 100.0f));
                    drawText(sensTxt, cX1 - 14.0f * uiScale, r2Y + 18.0f * uiScale, 0.32f * uiScale, cGold, 2);

                    float trackX0 = cX0 + 24.0f * uiScale;
                    float trackX1 = cX1 - 24.0f * uiScale;
                    float trackY = r2Y + 46.0f * uiScale;
                    float frac = (curSens - 0.50f) / 2.50f;
                    float knobX = trackX0 + frac * (trackX1 - trackX0);

                    drawRoundRect(trackX0, trackY - 3.5f * uiScale, trackX1, trackY + 3.5f * uiScale, 3.5f * uiScale, sc(rgba(0.10f, 0.16f, 0.36f, 0.95f)));
                    if (knobX > trackX0 + 1.0f) {
                        drawRoundRect(trackX0, trackY - 3.5f * uiScale, knobX, trackY + 3.5f * uiScale, 3.5f * uiScale, sc(rgba(0.14f, 0.54f, 0.98f, 1.0f)));
                    }
                    static const char* kSensTicks[6] = {"0.5x", "1.0x", "1.5x", "2.0x", "2.5x", "3.0x"};
                    for (int s = 0; s < 6; s++) {
                        float stepFrac = (float)s / 5.0f;
                        float stepX = trackX0 + stepFrac * (trackX1 - trackX0);
                        Color dotCol = (stepFrac <= frac + 0.01f) ? sc(rgba(0.68f, 0.94f, 1.0f, 0.98f)) : sc(rgba(0.36f, 0.48f, 0.72f, 0.75f));
                        drawCircle(stepX, trackY, 3.2f * uiScale, dotCol);
                        drawText(kSensTicks[s], stepX, r2Y + 76.0f * uiScale, 0.24f * uiScale, cTextSecondary, 1);
                    }
                    drawCircle(knobX, trackY, 11.0f * uiScale, sc(rgba(0.22f, 0.80f, 1.0f, 0.98f)));
                    drawCircle(knobX, trackY, 6.0f * uiScale, sc(rgba(1.0f, 0.98f, 0.88f, 1.0f)));
                    pushDeckHit(cX0 + 8.0f * uiScale, r2Y + 24.0f * uiScale, cX1 - 8.0f * uiScale, r2Y + 74.0f * uiScale, HIT_SLIDER_SENSITIVITY, 0, 0, trackX0, trackX1);
                });

                placeCard(1, 210.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorder);
                    drawSectionTitle(cX0, y, "CUSTOMIZE TOUCH CONTROLS", cHeader, true);

                    float grpW = cw - 28.0f * uiScale;
                    float r1Y = y + 34.0f * uiScale;
                    drawText("Opacity Level", cX0 + 14.0f * uiScale, r1Y + 14.0f * uiScale, 0.32f * uiScale, cTextPrimary, 0);
                    const char* opOpts[4] = {"25%", "50%", "75%", "100%"};
                    int opIdx = (fabsf(mSettings.opacity - 0.25f) < 0.12f) ? 0 : (fabsf(mSettings.opacity - 0.50f) < 0.12f) ? 1 : (fabsf(mSettings.opacity - 0.75f) < 0.12f) ? 2 : 3;
                    float opY0 = r1Y + 18.0f * uiScale;
                    drawSegmentedGroup(cX0 + 14.0f * uiScale, opY0, grpW, 30.0f * uiScale, opOpts, 4, opIdx);
                    for (int s = 0; s < 4; s++) {
                        float sx0 = cX0 + 14.0f * uiScale + s * (grpW * 0.25f);
                        pushDeckHit(sx0, opY0 - 4.0f * uiScale, sx0 + grpW * 0.25f, opY0 + 34.0f * uiScale, HIT_SEG_OPACITY, s);
                    }

                    drawRoundRect(cX0 + 14.0f * uiScale, y + 90.0f * uiScale, cX1 - 14.0f * uiScale, y + 91.0f * uiScale, 0.5f, cDivider);

                    float r2Y = y + 94.0f * uiScale;
                    drawText("Button Size", cX0 + 14.0f * uiScale, r2Y + 14.0f * uiScale, 0.32f * uiScale, cTextPrimary, 0);
                    const char* scOpts[3] = {"Small (85%)", "Medium (100%)", "Large (125%)"};
                    int scIdx = (fabsf(mSettings.scale - 0.85f) < 0.08f) ? 0 : (fabsf(mSettings.scale - 1.25f) < 0.08f) ? 2 : 1;
                    float scY0 = r2Y + 18.0f * uiScale;
                    drawSegmentedGroup(cX0 + 14.0f * uiScale, scY0, grpW, 30.0f * uiScale, scOpts, 3, scIdx);
                    for (int s = 0; s < 3; s++) {
                        float sx0 = cX0 + 14.0f * uiScale + s * (grpW / 3.0f);
                        pushDeckHit(sx0, scY0 - 4.0f * uiScale, sx0 + grpW / 3.0f, scY0 + 34.0f * uiScale, HIT_SEG_BTN_SIZE, s);
                    }

                    drawRoundRect(cX0 + 14.0f * uiScale, y + 150.0f * uiScale, cX1 - 14.0f * uiScale, y + 151.0f * uiScale, 0.5f, cDivider);

                    float r3Y = y + 156.0f * uiScale;
                    float b1X0 = cX0 + 14.0f * uiScale;
                    float b1X1 = b1X0 + (cw - 36.0f * uiScale) * 0.62f;
                    float b2X0 = b1X1 + 8.0f * uiScale;
                    float b2X1 = cX1 - 14.0f * uiScale;
                    drawGlossyBtn(b1X0, r3Y, b1X1, r3Y + 38.0f * uiScale, 15.0f * uiScale,
                                  rgba(0.32f, 0.78f, 0.99f, 0.85f), rgba(0.06f, 0.38f, 0.86f, 0.98f),
                                  "Reposition Layout", rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.33f);
                    pushDeckHit(b1X0, r3Y, b1X1, r3Y + 38.0f * uiScale, HIT_LAYOUT_EDIT);

                    drawGlossyBtn(b2X0, r3Y, b2X1, r3Y + 38.0f * uiScale, 15.0f * uiScale,
                                  rgba(0.92f, 0.45f, 0.48f, 0.65f), rgba(0.42f, 0.14f, 0.18f, 0.95f),
                                  "Reset", rgba(1.0f, 0.78f, 0.78f, 1.0f), 0.33f);
                    pushDeckHit(b2X0, r3Y, b2X1, r3Y + 38.0f * uiScale, HIT_LAYOUT_RESET);
                });

                placeCard(1, 108.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorder);
                    drawSectionTitle(cX0, y, "MOTION & TILT GALAXIES", cHeader, false);
                    float grpW = cw - 28.0f * uiScale;
                    drawText("Star Ball & Manta Ray Steering", cX0 + 14.0f * uiScale, y + 44.0f * uiScale, 0.32f * uiScale, cTextPrimary, 0);
                    const char* tiltOpts[2] = {"Gyro (Tilt)", "Joystick"};
                    float segY0 = y + 52.0f * uiScale;
                    drawSegmentedGroup(cX0 + 14.0f * uiScale, segY0, grpW, 30.0f * uiScale, tiltOpts, 2, mSettings.gyroTilt ? 0 : 1);
                    for (int s = 0; s < 2; s++) {
                        float sx0 = cX0 + 14.0f * uiScale + s * (grpW * 0.5f);
                        pushDeckHit(sx0, segY0 - 4.0f * uiScale, sx0 + grpW * 0.5f, segY0 + 34.0f * uiScale, HIT_SEG_TILT_MODE, s);
                    }
                    drawText("Steer motion-only galaxies with phone tilt or main stick", cX0 + 14.0f * uiScale, y + 97.0f * uiScale, 0.23f * uiScale, cTextSecondary, 0);
                });

                placeCard(1, 118.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBgAlt, cCardBorderGold);
                    drawSectionTitle(cX0, y, "STAR POINTER FLIGHT TIPS", cGold, true);
                    drawText("• Touch anywhere on screen to aim Star Bits manually.", cX0 + 16.0f * uiScale, y + 48.0f * uiScale, 0.26f * uiScale, cTextSecondary, 0);
                    drawText("• Connect a controller to use Right Stick as Star Pointer or Camera.", cX0 + 16.0f * uiScale, y + 70.0f * uiScale, 0.26f * uiScale, cTextSecondary, 0);
                    drawText("• Use Reposition Layout to freely drag sticks, buttons & camera dial.", cX0 + 16.0f * uiScale, y + 92.0f * uiScale, 0.26f * uiScale, cTextSecondary, 0);
                    (void)cw;
                });
            } else if (mSettingsTab == 1) {
                // =====================================================
                // Tab 1: Display & FPS
                // =====================================================
                placeCard(0, 158.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorder);
                    drawSectionTitle(cX0, y, "DISPLAY & VIEWPORT", cHeader, true);

                    float r1Y = y + 34.0f * uiScale;
                    drawText("Aspect Ratio", cX0 + 14.0f * uiScale, r1Y + 14.0f * uiScale, 0.34f * uiScale, cTextPrimary, 0);
                    float grpW = cw - 28.0f * uiScale;
                    static const char* kAspectOpts[3] = { "4:3", "16:9", "Fullscreen" };
                    static const int kAspectBySeg[3] = { 1, 0, 2 };
                    static const int kSegByAspect[3] = { 1, 0, 2 };
                    int activeSeg = (mSettings.aspectMode >= 0 && mSettings.aspectMode < 3) ? kSegByAspect[mSettings.aspectMode] : 1;
                    float segY = r1Y + 18.0f * uiScale;
                    drawSegmentedGroup(cX0 + 14.0f * uiScale, segY, grpW, 30.0f * uiScale, kAspectOpts, 3, activeSeg);
                    for (int s = 0; s < 3; s++) {
                        float sx0 = cX0 + 14.0f * uiScale + s * (grpW / 3.0f);
                        pushDeckHit(sx0, segY - 4.0f * uiScale, sx0 + grpW / 3.0f, segY + 34.0f * uiScale, HIT_SEG_ASPECT_MODE, kAspectBySeg[s]);
                    }
                    const char* aspectDesc = (mSettings.aspectMode == 1)
                        ? "Classic 4:3 view with unscaled 4:3 game HUD"
                        : ((mSettings.aspectMode == 2)
                            ? "Ultrawide Hor+ 3D FOV with safe-framed HUD"
                            : "Standard 16:9 widescreen with framed HUD");
                    drawText(aspectDesc, cX0 + 14.0f * uiScale, segY + 42.0f * uiScale, 0.24f * uiScale, cTextSecondary, 0);

                    drawRoundRect(cX0 + 14.0f * uiScale, y + 102.0f * uiScale, cX1 - 14.0f * uiScale, y + 103.0f * uiScale, 0.5f, cDivider);

                    float r2Y = y + 105.0f * uiScale;
                    drawText("Show Camera Cutout", cX0 + 14.0f * uiScale, r2Y + 18.0f * uiScale, 0.36f * uiScale, cTextPrimary, 0);
                    drawText("Extend display into camera punch-hole", cX0 + 14.0f * uiScale, r2Y + 34.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                    drawM3Switch(cX1 - swW - 14.0f * uiScale, r2Y + 8.0f * uiScale, swW, swH, mSwAnimCameraCutout);
                    pushDeckHit(cX0 + 8.0f * uiScale, r2Y, cX1 - 8.0f * uiScale, r2Y + 46.0f * uiScale, HIT_TOGGLE_CAMERA_CUTOUT);
                });

                placeCard(0, 180.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorder);
                    drawSectionTitle(cX0, y, "3D RENDER RESOLUTION PRESET", cHeader, false);

                    float r1Y = y + 36.0f * uiScale;
                    float grpW = cw - 28.0f * uiScale;
                    static const char* kPresetNames[5] = { "480p", "720p", "900p", "1080p", "Ultra" };
                    static const int kSegmentByPreset[5] = { 1, 2, 3, 4, 0 };
                    static const int kPresetBySegment[5] = { 4, 0, 1, 2, 3 };
                    int activeSeg = (mSettings.graphicsPreset >= 0 && mSettings.graphicsPreset < 5) ? kSegmentByPreset[mSettings.graphicsPreset] : 3;
                    drawSegmentedGroup(cX0 + 14.0f * uiScale, r1Y, grpW, 34.0f * uiScale, kPresetNames, 5, activeSeg);
                    for (int s = 0; s < 5; s++) {
                        float sx0 = cX0 + 14.0f * uiScale + s * (grpW * 0.20f);
                        pushDeckHit(sx0, r1Y - 4.0f * uiScale, sx0 + grpW * 0.20f, r1Y + 38.0f * uiScale, HIT_SEG_RESOLUTION, kPresetBySegment[s]);
                    }

                    float boxY = y + 78.0f * uiScale;
                    float boxH = 88.0f * uiScale;
                    drawRoundRect(cX0 + 14.0f * uiScale, boxY, cX1 - 14.0f * uiScale, boxY + boxH, 12.0f * uiScale, sc(rgba(0.08f, 0.14f, 0.34f, 0.95f)));

                    const char* resChip = "1080p FHD • Recommended";
                    const char* resSub = (mSettings.aspectMode == 1)
                        ? "Internal 1440x1080 (4:3) target. Optimal balance."
                        : ((mSettings.aspectMode == 2)
                            ? "1080p height matched to full screen. Optimal balance."
                            : "Internal 1920x1080 render target. Optimal balance.");
                    Color badgeBg = sc(rgba(0.10f, 0.28f, 0.44f, 0.90f));
                    Color badgeTxt = sc(rgba(0.45f, 0.88f, 1.0f, 1.0f));
                    Color badgeDot = cHeader;

                    if (mSettings.graphicsPreset == 4) {
                        resChip = "480p SD • Wii Native";
                        resSub = (mSettings.aspectMode == 1)
                            ? "Internal 640x480 (4:3) target. Maximum battery & speed."
                            : ((mSettings.aspectMode == 2)
                                ? "480p height matched to full screen. Maximum speed."
                                : "Internal 854x480 target. Maximum battery & speed.");
                        badgeBg = sc(rgba(0.14f, 0.24f, 0.40f, 0.90f));
                        badgeTxt = sc(rgba(0.72f, 0.88f, 1.0f, 1.0f));
                    } else if (mSettings.graphicsPreset == 0) {
                        resChip = "720p HD • Power Saver";
                        resSub = (mSettings.aspectMode == 1)
                            ? "Internal 960x720 (4:3) target. Cooler battery operation."
                            : ((mSettings.aspectMode == 2)
                                ? "720p height matched to full screen. Cooler battery."
                                : "Internal 1280x720 target. Cooler battery operation.");
                        badgeBg = sc(rgba(0.10f, 0.34f, 0.22f, 0.90f));
                        badgeTxt = sc(rgba(0.55f, 0.96f, 0.65f, 1.0f));
                        badgeDot = sc(rgba(0.290f, 0.871f, 0.502f, 1.0f));
                    } else if (mSettings.graphicsPreset == 1) {
                        resChip = "900p HD+ • Performance";
                        resSub = (mSettings.aspectMode == 1)
                            ? "Internal 1200x900 (4:3) target. High fluidity."
                            : ((mSettings.aspectMode == 2)
                                ? "900p height matched to full screen. High fluidity."
                                : "Internal 1600x900 target. High fluidity.");
                        badgeBg = sc(rgba(0.36f, 0.28f, 0.10f, 0.90f));
                        badgeTxt = sc(rgba(1.0f, 0.88f, 0.42f, 1.0f));
                        badgeDot = cGold;
                    } else if (mSettings.graphicsPreset == 3) {
                        resChip = "Native Display • Ultra Fidelity";
                        resSub = (mSettings.aspectMode == 1)
                            ? "Full 4:3 native height pixels. Maximum crispness."
                            : "Full QHD+ native device pixels. Maximum crispness.";
                        badgeBg = sc(rgba(0.34f, 0.16f, 0.44f, 0.90f));
                        badgeTxt = sc(rgba(0.92f, 0.68f, 1.0f, 1.0f));
                        badgeDot = sc(rgba(0.85f, 0.45f, 0.98f, 1.0f));
                    }

                    drawStatusChip(cX0 + 24.0f * uiScale, boxY + 12.0f * uiScale, resChip, badgeBg, badgeTxt, badgeDot);
                    drawText(resSub, cX0 + 24.0f * uiScale, boxY + 54.0f * uiScale, 0.26f * uiScale, cTextSecondary, 0);
                    drawText("Scales 3D scene geometry & offscreen EFB framebuffers.", cX0 + 24.0f * uiScale, boxY + 72.0f * uiScale, 0.23f * uiScale, sc(rgba(0.58f, 0.68f, 0.86f, 0.80f)), 0);
                });

                placeCard(0, 92.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorder);
                    drawSectionTitle(cX0, y, "TEXTURE ENHANCEMENTS", cHeader, false);

                    float r1Y = y + 34.0f * uiScale;
                    drawText("HD UI & HUD (3D All-Stars)", cX0 + 14.0f * uiScale, r1Y + 18.0f * uiScale, 0.36f * uiScale, cTextPrimary, 0);
                    drawText("Crisp upscaled fonts, icons & HUD overlays", cX0 + 14.0f * uiScale, r1Y + 34.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                    drawM3Switch(cX1 - swW - 14.0f * uiScale, r1Y + 8.0f * uiScale, swW, swH, mSwAnimHdUi);
                    pushDeckHit(cX0 + 8.0f * uiScale, r1Y, cX1 - 8.0f * uiScale, y + ch - 4.0f * uiScale, HIT_TOGGLE_HD_UI);
                    (void)cw;
                });

                placeCard(1, 316.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorderGold);
                    drawSectionTitle(cX0, y, "PERFORMANCE & FPS LIMITER", cGold, true);

                    float r1Y = y + 34.0f * uiScale;
                    drawText("Show FPS Counter", cX0 + 14.0f * uiScale, r1Y + 18.0f * uiScale, 0.36f * uiScale, cTextPrimary, 0);
                    drawText("Display movable & resizable frame rate badge", cX0 + 14.0f * uiScale, r1Y + 34.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                    drawM3Switch(cX1 - swW - 14.0f * uiScale, r1Y + 8.0f * uiScale, swW, swH, mSwAnimFpsCounter);
                    pushDeckHit(cX0 + 8.0f * uiScale, r1Y, cX1 - 8.0f * uiScale, r1Y + 44.0f * uiScale, HIT_TOGGLE_FPS_COUNTER);

                    drawRoundRect(cX0 + 14.0f * uiScale, y + 80.0f * uiScale, cX1 - 14.0f * uiScale, y + 81.0f * uiScale, 0.5f, cDivider);

                    float r2Y = y + 84.0f * uiScale;
                    drawText("Counter Size", cX0 + 14.0f * uiScale, r2Y + 14.0f * uiScale, 0.32f * uiScale, cTextPrimary, 0);
                    char sizePct[24];
                    snprintf(sizePct, sizeof(sizePct), "%d%%", (int)lroundf(mSettings.fpsScale * 100.0f));
                    const char* fpsSizeOpts[3] = {"- Smaller", sizePct, "+ Larger"};
                    float grpW = cw - 28.0f * uiScale;
                    float szY0 = r2Y + 18.0f * uiScale;
                    drawSegmentedGroup(cX0 + 14.0f * uiScale, szY0, grpW, 30.0f * uiScale, fpsSizeOpts, 3, 1);
                    static const int kStepArg[3] = { -1, 0, 1 };
                    for (int s = 0; s < 3; s++) {
                        float sx0 = cX0 + 14.0f * uiScale + s * (grpW / 3.0f);
                        pushDeckHit(sx0, szY0 - 4.0f * uiScale, sx0 + grpW / 3.0f, szY0 + 34.0f * uiScale, HIT_STEP_FPS_SCALE, kStepArg[s]);
                    }

                    drawRoundRect(cX0 + 14.0f * uiScale, y + 142.0f * uiScale, cX1 - 14.0f * uiScale, y + 143.0f * uiScale, 0.5f, cDivider);

                    float r3Y = y + 148.0f * uiScale;
                    float b1X0 = cX0 + 14.0f * uiScale;
                    float b1X1 = b1X0 + (cw - 36.0f * uiScale) * 0.62f;
                    float b2X0 = b1X1 + 8.0f * uiScale;
                    float b2X1 = cX1 - 14.0f * uiScale;
                    drawGlossyBtn(b1X0, r3Y, b1X1, r3Y + 36.0f * uiScale, 14.0f * uiScale,
                                  rgba(0.32f, 0.78f, 0.99f, 0.85f), rgba(0.06f, 0.38f, 0.86f, 0.98f),
                                  "Move & Resize Badge", rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.32f);
                    pushDeckHit(b1X0, r3Y, b1X1, r3Y + 36.0f * uiScale, HIT_FPS_EDIT);

                    drawGlossyBtn(b2X0, r3Y, b2X1, r3Y + 36.0f * uiScale, 14.0f * uiScale,
                                  rgba(0.92f, 0.45f, 0.48f, 0.65f), rgba(0.42f, 0.14f, 0.18f, 0.95f),
                                  "Reset", rgba(1.0f, 0.78f, 0.78f, 1.0f), 0.32f);
                    pushDeckHit(b2X0, r3Y, b2X1, r3Y + 36.0f * uiScale, HIT_FPS_RESET);

                    drawRoundRect(cX0 + 14.0f * uiScale, y + 196.0f * uiScale, cX1 - 14.0f * uiScale, y + 197.0f * uiScale, 0.5f, cDivider);

                    float r4Y = y + 202.0f * uiScale;
                    drawText("FPS Limiter (Physics stays 60 Hz)", cX0 + 14.0f * uiScale, r4Y + 18.0f * uiScale, 0.31f * uiScale, cTextPrimary, 0);
                    int curLimit = std::max(30, std::min(60, mSettings.fpsLimit));
                    char limitTxt[32];
                    if (curLimit >= 60) {
                        snprintf(limitTxt, sizeof(limitTxt), "60 FPS (Full)");
                    } else if (curLimit == 30) {
                        snprintf(limitTxt, sizeof(limitTxt), "30 FPS (Saver)");
                    } else {
                        snprintf(limitTxt, sizeof(limitTxt), "%d FPS", curLimit);
                    }
                    drawText(limitTxt, cX1 - 14.0f * uiScale, r4Y + 18.0f * uiScale, 0.31f * uiScale, cGold, 2);

                    float trackX0 = cX0 + 24.0f * uiScale;
                    float trackX1 = cX1 - 24.0f * uiScale;
                    float trackY = r4Y + 46.0f * uiScale;
                    float frac = (float)(curLimit - 30) / 30.0f;
                    float knobX = trackX0 + frac * (trackX1 - trackX0);

                    drawRoundRect(trackX0, trackY - 3.5f * uiScale, trackX1, trackY + 3.5f * uiScale, 3.5f * uiScale, sc(rgba(0.10f, 0.16f, 0.36f, 0.95f)));
                    if (knobX > trackX0 + 1.0f) {
                        drawRoundRect(trackX0, trackY - 3.5f * uiScale, knobX, trackY + 3.5f * uiScale, 3.5f * uiScale, sc(rgba(0.14f, 0.54f, 0.98f, 1.0f)));
                    }
                    static const char* kFpsTicks[7] = {"30", "35", "40", "45", "50", "55", "60"};
                    for (int s = 0; s < 7; s++) {
                        float stepFrac = (float)s / 6.0f;
                        float stepX = trackX0 + stepFrac * (trackX1 - trackX0);
                        Color dotCol = (stepFrac <= frac + 0.01f) ? sc(rgba(0.68f, 0.94f, 1.0f, 0.98f)) : sc(rgba(0.36f, 0.48f, 0.72f, 0.75f));
                        drawCircle(stepX, trackY, 3.2f * uiScale, dotCol);
                        drawText(kFpsTicks[s], stepX, r4Y + 76.0f * uiScale, 0.24f * uiScale, cTextSecondary, 1);
                    }
                    drawCircle(knobX, trackY, 11.0f * uiScale, sc(rgba(0.22f, 0.80f, 1.0f, 0.98f)));
                    drawCircle(knobX, trackY, 6.0f * uiScale, sc(rgba(1.0f, 0.98f, 0.88f, 1.0f)));
                    drawText("Frame cap skips redundant renders while preserving full speed.", cX0 + 14.0f * uiScale, r4Y + 98.0f * uiScale, 0.23f * uiScale, cTextSecondary, 0);
                    pushDeckHit(cX0 + 8.0f * uiScale, r4Y + 24.0f * uiScale, cX1 - 8.0f * uiScale, r4Y + 78.0f * uiScale, HIT_SLIDER_FPS_LIMIT, 0, 0, trackX0, trackX1);
                });

                placeCard(1, 96.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBgAlt, cCardBorder);
                    drawSectionTitle(cX0, y, "ENGINE & GRAPHICS PIPELINE", cHeader, false);
                    drawText("GX-to-GLES3 hardware shader translation runs live on GPU.", cX0 + 16.0f * uiScale, y + 48.0f * uiScale, 0.26f * uiScale, cTextSecondary, 0);
                    drawText("Lower resolution or FPS cap to cool device during long play.", cX0 + 16.0f * uiScale, y + 70.0f * uiScale, 0.26f * uiScale, cTextSecondary, 0);
                    (void)cw;
                });
            } else if (mPlusEdition && mSettingsTab == 2) {
                // =====================================================
                // Tab 2 (Plus): Cosmic Mods, Riivolution, Power-Ups & Warp
                // =====================================================
                drawRiivolutionModsCard(1);
                placeCard(0, 240.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorderGold);
                    drawSectionTitle(cX0, y, "COSMIC CHEATS & MODS", cGold, true);

                    float r1Y = y + 34.0f * uiScale;
                    drawText("Skip Cutscenes", cX0 + 14.0f * uiScale, r1Y + 18.0f * uiScale, 0.36f * uiScale, cTextPrimary, 0);
                    drawText("Bypass intro & story event cinematics", cX0 + 14.0f * uiScale, r1Y + 34.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                    drawM3Switch(cX1 - swW - 14.0f * uiScale, r1Y + 8.0f * uiScale, swW, swH, mSwAnimSkipCutscenes);
                    pushDeckHit(cX0 + 8.0f * uiScale, r1Y, cX1 - 8.0f * uiScale, r1Y + 46.0f * uiScale, HIT_TOGGLE_SKIP_CUTSCENES);

                    drawRoundRect(cX0 + 14.0f * uiScale, y + 82.0f * uiScale, cX1 - 14.0f * uiScale, y + 83.0f * uiScale, 0.5f, cDivider);

                    float r2Y = y + 84.0f * uiScale;
                    drawText("Infinite Health", cX0 + 14.0f * uiScale, r2Y + 18.0f * uiScale, 0.36f * uiScale, cTextPrimary, 0);
                    drawText("Invulnerable Hero locked at 6 HP max", cX0 + 14.0f * uiScale, r2Y + 34.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                    drawM3Switch(cX1 - swW - 14.0f * uiScale, r2Y + 8.0f * uiScale, swW, swH, mSwAnimInfiniteHp);
                    pushDeckHit(cX0 + 8.0f * uiScale, r2Y, cX1 - 8.0f * uiScale, r2Y + 46.0f * uiScale, HIT_TOGGLE_INF_HP);

                    drawRoundRect(cX0 + 14.0f * uiScale, y + 132.0f * uiScale, cX1 - 14.0f * uiScale, y + 133.0f * uiScale, 0.5f, cDivider);

                    float r3Y = y + 134.0f * uiScale;
                    drawText("Infinite Power-Up Duration", cX0 + 14.0f * uiScale, r3Y + 18.0f * uiScale, 0.36f * uiScale, cTextPrimary, 0);
                    drawText("Never lose Fire, Bee, Boo or Ice timer", cX0 + 14.0f * uiScale, r3Y + 34.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                    drawM3Switch(cX1 - swW - 14.0f * uiScale, r3Y + 8.0f * uiScale, swW, swH, mSwAnimInfinitePowerup);
                    pushDeckHit(cX0 + 8.0f * uiScale, r3Y, cX1 - 8.0f * uiScale, r3Y + 46.0f * uiScale, HIT_TOGGLE_INF_POWERUP);

                    drawRoundRect(cX0 + 14.0f * uiScale, y + 182.0f * uiScale, cX1 - 14.0f * uiScale, y + 183.0f * uiScale, 0.5f, cDivider);

                    float r4Y = y + 184.0f * uiScale;
                    drawText("Flight Everywhere (Red Star)", cX0 + 14.0f * uiScale, r4Y + 18.0f * uiScale, 0.36f * uiScale, cTextPrimary, 0);
                    drawText("Soar in any galaxy using Red Star suit", cX0 + 14.0f * uiScale, r4Y + 34.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                    drawM3Switch(cX1 - swW - 14.0f * uiScale, r4Y + 8.0f * uiScale, swW, swH, mSwAnimFlightEverywhere);
                    pushDeckHit(cX0 + 8.0f * uiScale, r4Y, cX1 - 8.0f * uiScale, y + ch - 4.0f * uiScale, HIT_TOGGLE_FLIGHT);
                    (void)cw;
                });

                placeCard(0, 110.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorder);
                    drawSectionTitle(cX0, y, "PLAYER CHARACTER (MARIO / LUIGI)", cHeader, true);
                    drawText("Switch hero anytime in solo or co-op multiplayer", cX0 + 14.0f * uiScale, y + 42.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);

                    float mBtnY = y + 54.0f * uiScale;
                    float mBtnW = (cw - 36.0f * uiScale) * 0.5f;
                    bool isLuigi = (mSettings.playerCharacter != 0);

                    drawGlossyBtn(cX0 + 14.0f * uiScale, mBtnY, cX0 + 14.0f * uiScale + mBtnW, mBtnY + 40.0f * uiScale, 14.0f * uiScale,
                                  !isLuigi ? rgba(1.0f, 0.52f, 0.52f, 0.90f) : rgba(0.32f, 0.45f, 0.72f, 0.45f),
                                  !isLuigi ? rgba(0.78f, 0.16f, 0.18f, 0.98f) : rgba(0.09f, 0.14f, 0.32f, 0.92f),
                                  "MARIO", !isLuigi ? rgba(1.0f, 1.0f, 1.0f, 1.0f) : rgba(0.72f, 0.80f, 0.94f, 0.85f), 0.34f);
                    pushDeckHit(cX0 + 14.0f * uiScale, mBtnY, cX0 + 14.0f * uiScale + mBtnW, mBtnY + 40.0f * uiScale, HIT_SEG_CHARACTER, 0);

                    drawGlossyBtn(cX1 - 14.0f * uiScale - mBtnW, mBtnY, cX1 - 14.0f * uiScale, mBtnY + 40.0f * uiScale, 14.0f * uiScale,
                                  isLuigi ? rgba(0.45f, 0.95f, 0.62f, 0.90f) : rgba(0.32f, 0.45f, 0.72f, 0.45f),
                                  isLuigi ? rgba(0.12f, 0.56f, 0.24f, 0.98f) : rgba(0.09f, 0.14f, 0.32f, 0.92f),
                                  "LUIGI", isLuigi ? rgba(1.0f, 1.0f, 1.0f, 1.0f) : rgba(0.72f, 0.80f, 0.94f, 0.85f), 0.34f);
                    pushDeckHit(cX1 - 14.0f * uiScale - mBtnW, mBtnY, cX1 - 14.0f * uiScale, mBtnY + 40.0f * uiScale, HIT_SEG_CHARACTER, 1);
                });

                placeCard(1, 174.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorder);
                    drawSectionTitle(cX0, y, "LIVE POWER-UP MORPH", cHeader, true);
                    drawText("Tap any form to transform Mario/Luigi instantly", cX0 + 14.0f * uiScale, y + 40.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);

                    int curMode = port_get_current_powerup();
                    struct PowerupItem { const char* label; int type; int playerMode; };
                    static const PowerupItem kPowerupGrid[3][3] = {
                        { {"Normal", 0, 0}, {"Fire", 5, 2}, {"Ice", 4, 3} },
                        { {"Bee", 2, 4}, {"Flying", 6, 7}, {"Rainbow", 7, 1} },
                        { {"Boo", 3, 6}, {"Spring", 1, 5}, {"+Life 6HP", 10, -1} }
                    };

                    float pStartX = cX0 + 14.0f * uiScale;
                    float pillW = (cw - 28.0f * uiScale - 12.0f * uiScale) / 3.0f;
                    float pillH = 34.0f * uiScale;
                    float pillGapY = 6.0f * uiScale;

                    for (int r = 0; r < 3; r++) {
                        for (int c = 0; c < 3; c++) {
                            const auto& item = kPowerupGrid[r][c];
                            float px0 = pStartX + c * (pillW + 6.0f * uiScale);
                            float px1 = px0 + pillW;
                            float py0 = y + 50.0f * uiScale + r * (pillH + pillGapY);
                            float py1 = py0 + pillH;
                            bool isActive = (item.playerMode >= 0 && curMode == item.playerMode);
                            Color rim = isActive ? rgba(1.0f, 0.86f, 0.32f, 0.98f) : rgba(0.32f, 0.56f, 0.88f, 0.50f);
                            Color fill = isActive ? rgba(0.08f, 0.42f, 0.92f, 1.0f) : rgba(0.09f, 0.15f, 0.34f, 0.92f);
                            drawGlossyBtn(px0, py0, px1, py1, 10.0f * uiScale, rim, fill, item.label, isActive ? rgba(1.0f, 0.98f, 0.80f, 1.0f) : rgba(0.84f, 0.90f, 1.0f, 0.92f), 0.30f);
                            pushDeckHit(px0, py0, px1, py1, HIT_POWERUP_MORPH, item.type);
                        }
                    }
                });

                placeCard(1, 144.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorderGold);
                    drawSectionTitle(cX0, y, "WARP OBSERVATORY & ABILITIES", cGold, true);

                    float btnW = 104.0f * uiScale;
                    float btnH = 34.0f * uiScale;
                    float r1Y = y + 36.0f * uiScale;
                    drawText("Galaxy Warp Menu", cX0 + 14.0f * uiScale, r1Y + 18.0f * uiScale, 0.35f * uiScale, cTextPrimary, 0);
                    drawText("Teleport to any galaxy & scenario star", cX0 + 14.0f * uiScale, r1Y + 34.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                    drawGlossyBtn(cX1 - btnW - 14.0f * uiScale, r1Y + 5.0f * uiScale, cX1 - 14.0f * uiScale, r1Y + 5.0f * uiScale + btnH, 14.0f * uiScale,
                                  rgba(1.0f, 0.86f, 0.32f, 0.95f), rgba(0.14f, 0.42f, 0.90f, 0.98f),
                                  "Open Warp", rgba(1.0f, 0.98f, 0.84f, 1.0f), 0.31f);
                    pushDeckHit(cX1 - btnW - 14.0f * uiScale, r1Y + 2.0f * uiScale, cX1 - 14.0f * uiScale, r1Y + 8.0f * uiScale + btnH, HIT_OPEN_WARP);

                    drawRoundRect(cX0 + 14.0f * uiScale, y + 86.0f * uiScale, cX1 - 14.0f * uiScale, y + 87.0f * uiScale, 0.5f, cDivider);

                    float r2Y = y + 90.0f * uiScale;
                    drawText("Early Spin Ability", cX0 + 14.0f * uiScale, r2Y + 18.0f * uiScale, 0.35f * uiScale, cTextPrimary, 0);
                    drawText("Unlock Spin & Launch Stars early", cX0 + 14.0f * uiScale, r2Y + 34.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                    bool isSpinUnlocked = (port_is_spin_unlocked() != 0);
                    Color sRim = isSpinUnlocked ? rgba(0.45f, 0.95f, 0.65f, 0.90f) : rgba(0.32f, 0.78f, 0.99f, 0.85f);
                    Color sBg = isSpinUnlocked ? rgba(0.12f, 0.52f, 0.28f, 0.98f) : rgba(0.06f, 0.38f, 0.86f, 0.98f);
                    drawGlossyBtn(cX1 - btnW - 14.0f * uiScale, r2Y + 5.0f * uiScale, cX1 - 14.0f * uiScale, r2Y + 5.0f * uiScale + btnH, 14.0f * uiScale,
                                  sRim, sBg, isSpinUnlocked ? "Unlocked" : "Unlock Spin", rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.31f);
                    pushDeckHit(cX1 - btnW - 14.0f * uiScale, r2Y + 2.0f * uiScale, cX1 - 14.0f * uiScale, r2Y + 8.0f * uiScale + btnH, HIT_UNLOCK_SPIN);
                    (void)cw;
                });
            } else if (mPlusEdition && mSettingsTab == 3) {
                // =====================================================
                // Tab 3 (Plus): Netplay (Wi-Fi LAN & Online Multiplayer)
                // =====================================================
                bool isConn = (port_net_is_connected() != 0);
                int netRole = port_net_get_role();
                int netMode = port_net_get_mode();
                int ping = port_net_get_ping_ms();
                const char* peerIp = port_net_get_peer_ip();
                const char* localIp = port_net_get_local_ip();

                placeCard(0, 114.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, isConn ? sc(rgba(0.35f, 0.92f, 0.56f, 0.65f)) : cCardBorder);
                    drawSectionTitle(cX0, y, "MULTIPLAYER STATUS", isConn ? sc(rgba(0.35f, 0.92f, 0.56f, 1.0f)) : cHeader, true);

                    if (isConn) {
                        char statusBuf[64];
                        snprintf(statusBuf, sizeof(statusBuf), "Connected (%s)", (netRole == 1) ? "Host" : "Client");
                        drawStatusChip(cX0 + 14.0f * uiScale, y + 36.0f * uiScale, statusBuf,
                                       sc(rgba(0.12f, 0.36f, 0.22f, 0.90f)), sc(rgba(0.55f, 0.98f, 0.65f, 1.0f)), sc(rgba(0.290f, 0.871f, 0.502f, 1.0f)));
                        char pingBuf[32];
                        snprintf(pingBuf, sizeof(pingBuf), "%d ms", ping);
                        drawStatusChip(cX0 + 178.0f * uiScale, y + 36.0f * uiScale, pingBuf,
                                       sc(rgba(0.14f, 0.26f, 0.42f, 0.90f)), sc(rgba(0.65f, 0.88f, 1.0f, 1.0f)), cHeader);

                        char peerBuf[64];
                        snprintf(peerBuf, sizeof(peerBuf), "Peer: %s", (peerIp && *peerIp) ? peerIp : "Unknown");
                        drawText(peerBuf, cX0 + 14.0f * uiScale, y + 84.0f * uiScale, 0.26f * uiScale, cTextSecondary, 0);

                        float dcBtnY = y + 70.0f * uiScale;
                        drawGlossyBtn(cX1 - 112.0f * uiScale, dcBtnY, cX1 - 14.0f * uiScale, dcBtnY + 32.0f * uiScale, 13.0f * uiScale,
                                      rgba(0.95f, 0.48f, 0.48f, 0.85f), rgba(0.62f, 0.15f, 0.18f, 0.96f),
                                      "DISCONNECT", rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.27f);
                        pushDeckHit(cX1 - 112.0f * uiScale, dcBtnY, cX1 - 14.0f * uiScale, dcBtnY + 32.0f * uiScale, HIT_NET_DISCONNECT);
                    } else if (netRole == 1) {
                        drawStatusChip(cX0 + 14.0f * uiScale, y + 36.0f * uiScale, "Hosting • Port 24601",
                                       sc(rgba(0.38f, 0.28f, 0.08f, 0.95f)), sc(rgba(1.0f, 0.90f, 0.42f, 1.0f)), cGold);
                        char localBuf[64];
                        snprintf(localBuf, sizeof(localBuf), "Local IP: %s (Beacon active)", (localIp && *localIp) ? localIp : "127.0.0.1");
                        drawText(localBuf, cX0 + 14.0f * uiScale, y + 84.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);

                        float stopBtnY = y + 70.0f * uiScale;
                        drawGlossyBtn(cX1 - 96.0f * uiScale, stopBtnY, cX1 - 14.0f * uiScale, stopBtnY + 32.0f * uiScale, 13.0f * uiScale,
                                      rgba(0.95f, 0.48f, 0.48f, 0.85f), rgba(0.62f, 0.15f, 0.18f, 0.96f),
                                      "STOP", rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.28f);
                        pushDeckHit(cX1 - 96.0f * uiScale, stopBtnY, cX1 - 14.0f * uiScale, stopBtnY + 32.0f * uiScale, HIT_NET_DISCONNECT);
                    } else {
                        drawStatusChip(cX0 + 14.0f * uiScale, y + 36.0f * uiScale, "Offline / Ready",
                                       sc(rgba(0.14f, 0.20f, 0.36f, 0.90f)), sc(rgba(0.75f, 0.82f, 0.95f, 1.0f)), rgba(0.55f, 0.65f, 0.85f, 1.0f * oa));
                        char localBuf[64];
                        snprintf(localBuf, sizeof(localBuf), "Local IP: %s", (localIp && *localIp) ? localIp : "127.0.0.1");
                        drawText(localBuf, cX0 + 14.0f * uiScale, y + 76.0f * uiScale, 0.26f * uiScale, cTextSecondary, 0);
                        drawText("Host a room or join a friend on Wi-Fi or Hotspot.", cX0 + 14.0f * uiScale, y + 96.0f * uiScale, 0.24f * uiScale, cTextSecondary, 0);
                    }
                    (void)cw;
                });

                placeCard(0, 136.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorder);
                    drawSectionTitle(cX0, y, "GAMEPLAY MODE & HERO", cHeader, false);

                    float mBtnY = y + 34.0f * uiScale;
                    float mBtnW = (cw - 36.0f * uiScale) * 0.5f;
                    bool isCoop = (netMode == 1);
                    bool isCostar = (netMode == 2);

                    drawGlossyBtn(cX0 + 14.0f * uiScale, mBtnY, cX0 + 14.0f * uiScale + mBtnW, mBtnY + 36.0f * uiScale, 14.0f * uiScale,
                                  isCoop ? rgba(0.32f, 0.78f, 0.99f, 0.92f) : rgba(0.32f, 0.45f, 0.72f, 0.45f),
                                  isCoop ? rgba(0.06f, 0.38f, 0.86f, 0.98f) : rgba(0.09f, 0.14f, 0.32f, 0.92f),
                                  "Mario & Luigi Co-op", isCoop ? rgba(1.0f, 1.0f, 1.0f, 1.0f) : rgba(0.72f, 0.80f, 0.94f, 0.85f), 0.28f);
                    pushDeckHit(cX0 + 14.0f * uiScale, mBtnY, cX0 + 14.0f * uiScale + mBtnW, mBtnY + 36.0f * uiScale, HIT_SEG_NET_MODE, 1);

                    drawGlossyBtn(cX1 - 14.0f * uiScale - mBtnW, mBtnY, cX1 - 14.0f * uiScale, mBtnY + 36.0f * uiScale, 14.0f * uiScale,
                                  isCostar ? rgba(0.78f, 0.52f, 1.0f, 0.92f) : rgba(0.32f, 0.45f, 0.72f, 0.45f),
                                  isCostar ? rgba(0.42f, 0.20f, 0.74f, 0.98f) : rgba(0.09f, 0.14f, 0.32f, 0.92f),
                                  "Co-Star Assist Mode", isCostar ? rgba(1.0f, 1.0f, 1.0f, 1.0f) : rgba(0.72f, 0.80f, 0.94f, 0.85f), 0.28f);
                    pushDeckHit(cX1 - 14.0f * uiScale - mBtnW, mBtnY, cX1 - 14.0f * uiScale, mBtnY + 36.0f * uiScale, HIT_SEG_NET_MODE, 2);

                    drawRoundRect(cX0 + 14.0f * uiScale, y + 78.0f * uiScale, cX1 - 14.0f * uiScale, y + 79.0f * uiScale, 0.5f, cDivider);

                    float cBtnY = y + 86.0f * uiScale;
                    bool isLuigi = (mSettings.playerCharacter != 0);
                    drawGlossyBtn(cX0 + 14.0f * uiScale, cBtnY, cX0 + 14.0f * uiScale + mBtnW, cBtnY + 36.0f * uiScale, 14.0f * uiScale,
                                  !isLuigi ? rgba(1.0f, 0.52f, 0.52f, 0.90f) : rgba(0.32f, 0.45f, 0.72f, 0.45f),
                                  !isLuigi ? rgba(0.78f, 0.16f, 0.18f, 0.98f) : rgba(0.09f, 0.14f, 0.32f, 0.92f),
                                  "MARIO (Host)", !isLuigi ? rgba(1.0f, 1.0f, 1.0f, 1.0f) : rgba(0.72f, 0.80f, 0.94f, 0.85f), 0.29f);
                    pushDeckHit(cX0 + 14.0f * uiScale, cBtnY, cX0 + 14.0f * uiScale + mBtnW, cBtnY + 36.0f * uiScale, HIT_SEG_CHARACTER, 0);

                    drawGlossyBtn(cX1 - 14.0f * uiScale - mBtnW, cBtnY, cX1 - 14.0f * uiScale, cBtnY + 36.0f * uiScale, 14.0f * uiScale,
                                  isLuigi ? rgba(0.45f, 0.95f, 0.62f, 0.90f) : rgba(0.32f, 0.45f, 0.72f, 0.45f),
                                  isLuigi ? rgba(0.12f, 0.56f, 0.24f, 0.98f) : rgba(0.09f, 0.14f, 0.32f, 0.92f),
                                  "LUIGI (Joiner)", isLuigi ? rgba(1.0f, 1.0f, 1.0f, 1.0f) : rgba(0.72f, 0.80f, 0.94f, 0.85f), 0.29f);
                    pushDeckHit(cX1 - 14.0f * uiScale - mBtnW, cBtnY, cX1 - 14.0f * uiScale, cBtnY + 36.0f * uiScale, HIT_SEG_CHARACTER, 1);
                });

                placeCard(0, 104.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorderGold);
                    drawSectionTitle(cX0, y, "HOST A GAME ROOM", cGold, true);
                    drawText("Broadcasts room on Wi-Fi / Hotspot (UDP 24601)", cX0 + 14.0f * uiScale, y + 44.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                    float hBtnY = y + 56.0f * uiScale;
                    bool hosting = (netRole == 1);
                    drawGlossyBtn(cX0 + 14.0f * uiScale, hBtnY, cX1 - 14.0f * uiScale, hBtnY + 36.0f * uiScale, 14.0f * uiScale,
                                  hosting ? rgba(0.95f, 0.48f, 0.48f, 0.85f) : rgba(0.32f, 0.78f, 0.99f, 0.90f),
                                  hosting ? rgba(0.55f, 0.16f, 0.18f, 0.96f) : rgba(0.06f, 0.38f, 0.86f, 0.98f),
                                  hosting ? "STOP HOSTING ROOM" : "START HOSTING ROOM (PORT 24601)", rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.31f);
                    pushDeckHit(cX0 + 14.0f * uiScale, hBtnY, cX1 - 14.0f * uiScale, hBtnY + 36.0f * uiScale, HIT_NET_HOST_TOGGLE);
                    (void)cw;
                });

                placeCard(1, 196.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorder);
                    drawSectionTitle(cX0, y, "DISCOVERED LAN ROOMS", cHeader, false);

                    float rBtnW = 78.0f * uiScale;
                    float rBtnH = 26.0f * uiScale;
                    float rBtnX1 = cX1 - 14.0f * uiScale;
                    float rBtnX0 = rBtnX1 - rBtnW;
                    float rBtnY0 = y + 8.0f * uiScale;
                    drawGlossyBtn(rBtnX0, rBtnY0, rBtnX1, rBtnY0 + rBtnH, 11.0f * uiScale,
                                  rgba(0.35f, 0.78f, 0.98f, 0.75f), rgba(0.14f, 0.28f, 0.56f, 0.96f),
                                  "RELOAD", rgba(0.88f, 0.95f, 1.0f, 1.0f), 0.26f);
                    pushDeckHit(rBtnX0, rBtnY0, rBtnX1, rBtnY0 + rBtnH, HIT_NET_REFRESH);

                    PortLanHostInfo hosts[3];
                    int numHosts = port_net_get_lan_hosts(hosts, 3);
                    if (numHosts == 0) {
                        drawStatusChip(cX0 + 14.0f * uiScale, y + 40.0f * uiScale, "Searching LAN for active rooms...",
                                       sc(rgba(0.14f, 0.20f, 0.36f, 0.90f)), sc(rgba(0.75f, 0.82f, 0.95f, 1.0f)), cHeader);
                        drawText("Both devices must be on the same Wi-Fi or Hotspot.", cX0 + 14.0f * uiScale, y + 82.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                        drawText("Host must tap 'Start Hosting Room' on the left.", cX0 + 14.0f * uiScale, y + 102.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                    } else {
                        for (int hIdx = 0; hIdx < numHosts; hIdx++) {
                            float rowY = y + 40.0f * uiScale + hIdx * 48.0f * uiScale;
                            drawRoundRect(cX0 + 14.0f * uiScale, rowY, cX1 - 14.0f * uiScale, rowY + 42.0f * uiScale, 12.0f * uiScale, sc(rgba(0.08f, 0.15f, 0.36f, 0.96f)));
                            drawText(hosts[hIdx].name, cX0 + 24.0f * uiScale, rowY + 18.0f * uiScale, 0.30f * uiScale, cTextPrimary, 0);
                            char infoStr[64];
                            snprintf(infoStr, sizeof(infoStr), "%s:%d • %s", hosts[hIdx].ip, hosts[hIdx].port, (hosts[hIdx].mode == 1) ? "Co-op" : "Co-Star");
                            drawText(infoStr, cX0 + 24.0f * uiScale, rowY + 34.0f * uiScale, 0.24f * uiScale, cTextSecondary, 0);

                            float jBtnX1 = cX1 - 22.0f * uiScale;
                            float jBtnX0 = jBtnX1 - 72.0f * uiScale;
                            float jBtnY = rowY + 7.0f * uiScale;
                            drawGlossyBtn(jBtnX0, jBtnY, jBtnX1, jBtnY + 28.0f * uiScale, 11.0f * uiScale,
                                          rgba(0.45f, 0.95f, 0.65f, 0.90f), rgba(0.12f, 0.52f, 0.28f, 0.96f),
                                          "JOIN", rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.28f);
                            pushDeckHit(jBtnX0, jBtnY, jBtnX1, jBtnY + 28.0f * uiScale, HIT_NET_JOIN_HOST, hIdx);
                        }
                    }
                    (void)cw;
                });

                placeCard(1, 112.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorder);
                    drawSectionTitle(cX0, y, "DIRECT IP CONNECT (HOTSPOT)", cHeader, false);
                    drawText("Connect directly to Hotspot gateway host", cX0 + 14.0f * uiScale, y + 44.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                    float cBtnY = y + 58.0f * uiScale;
                    drawGlossyBtn(cX0 + 14.0f * uiScale, cBtnY, cX1 - 14.0f * uiScale, cBtnY + 38.0f * uiScale, 14.0f * uiScale,
                                  rgba(0.32f, 0.78f, 0.99f, 0.75f), rgba(0.14f, 0.30f, 0.62f, 0.96f),
                                  "CONNECT TO GATEWAY (192.168.43.1)", rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.29f);
                    pushDeckHit(cX0 + 14.0f * uiScale, cBtnY, cX1 - 14.0f * uiScale, cBtnY + 38.0f * uiScale, HIT_NET_DIRECT_CONNECT);
                    (void)cw;
                });

                placeCard(1, 86.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBgAlt, cCardBorderGold);
                    drawStatusChip(cX0 + 16.0f * uiScale, y + 14.0f * uiScale, "Galaxy Netplay Core v1.0",
                                   sc(rgba(0.38f, 0.28f, 0.08f, 0.95f)), sc(rgba(1.0f, 0.90f, 0.42f, 1.0f)), cGold);
                    drawText("Ultra-low latency UDP protocol • Auto LAN discovery", cX0 + 16.0f * uiScale, y + 54.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                    drawText("Both heroes enjoy synchronized 60 FPS cosmic gameplay.", cX0 + 16.0f * uiScale, y + 70.0f * uiScale, 0.24f * uiScale, sc(rgba(0.60f, 0.72f, 0.90f, 0.85f)), 0);
                    (void)cw;
                });
            } else {
                // =====================================================
                // System Tab: Plus (Tab 4) & Vanilla (Tab 2)
                // =====================================================
                auto drawVersionCard = [&](int col) {
                    placeCard(col, 134.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                        drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBgAlt, mPlusEdition ? cCardBorderGold : cCardBorder);
                        drawStatusChip(cX0 + 16.0f * uiScale, y + 14.0f * uiScale,
                                       mPlusEdition ? "GalaxyMobile+ v0.7.8" : "GalaxyMobile v0.7.8",
                                       mPlusEdition ? sc(rgba(0.38f, 0.28f, 0.08f, 0.95f)) : sc(rgba(0.10f, 0.28f, 0.46f, 0.92f)),
                                       mPlusEdition ? sc(rgba(1.0f, 0.90f, 0.42f, 1.0f)) : sc(rgba(0.45f, 0.88f, 1.0f, 1.0f)),
                                       mPlusEdition ? cGold : cHeader);
                        drawText(mPlusEdition ? "All-Star Edition • Native ARM64 • GLES3 / Vulkan"
                                              : "Vanilla Edition • Native ARM64 • GLES3 / Vulkan",
                                 cX0 + 16.0f * uiScale, y + 52.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                        drawText(mPlusEdition ? "Mods, Power-Ups, Warp & Netplay run live in-engine."
                                              : "Tuned for Android 11+ Snapdragon & Dimensity devices.",
                                 cX0 + 16.0f * uiScale, y + 69.0f * uiScale, 0.23f * uiScale, sc(rgba(0.60f, 0.72f, 0.90f, 0.85f)), 0);
                        float btnY = y + 84.0f * uiScale;
                        drawGlossyBtn(cX0 + 14.0f * uiScale, btnY, cX1 - 14.0f * uiScale, btnY + 36.0f * uiScale, 14.0f * uiScale,
                                      mPlusEdition ? rgba(1.0f, 0.86f, 0.30f, 0.92f) : rgba(0.32f, 0.78f, 0.99f, 0.88f),
                                      mPlusEdition ? rgba(0.76f, 0.48f, 0.04f, 0.98f) : rgba(0.06f, 0.38f, 0.86f, 0.98f),
                                      "CHECK FOR UPDATES",
                                      mPlusEdition ? rgba(1.0f, 0.99f, 0.90f, 1.0f) : rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.31f);
                        pushDeckHit(cX0 + 14.0f * uiScale, btnY, cX1 - 14.0f * uiScale, btnY + 36.0f * uiScale, HIT_CHECK_UPDATES);
                        (void)cw;
                    });
                };

                if (!mPlusEdition) {
                    placeCard(0, 130.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                        drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorder);
                        drawSectionTitle(cX0, y, "GAME STORAGE & DUMP SETUP", cHeader, true);
                        bool hasData = mCachedHasData;
                        if (hasData) {
                            drawStatusChip(cX0 + 14.0f * uiScale, y + 36.0f * uiScale, "Ready (/sdcard/GalaxyData)", sc(rgba(0.10f, 0.34f, 0.22f, 0.90f)), sc(rgba(0.55f, 0.96f, 0.65f, 1.0f)), sc(rgba(0.290f, 0.871f, 0.502f, 1.0f)));
                        } else {
                            drawStatusChip(cX0 + 14.0f * uiScale, y + 36.0f * uiScale, "Missing - Setup Required", sc(rgba(0.36f, 0.28f, 0.10f, 0.90f)), sc(rgba(1.0f, 0.88f, 0.42f, 1.0f)), cGold);
                        }
                        drawText("Select .rvz, .wbfs, .iso or .zip to install or re-cook.", cX0 + 14.0f * uiScale, y + 74.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                        float btnY = y + 84.0f * uiScale;
                        drawGlossyBtn(cX0 + 14.0f * uiScale, btnY, cX1 - 14.0f * uiScale, btnY + 36.0f * uiScale, 14.0f * uiScale,
                                      rgba(0.32f, 0.78f, 0.99f, 0.85f), rgba(0.06f, 0.38f, 0.86f, 0.98f),
                                      "OPEN GAME INSTALLER & COOKER", rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.31f);
                        pushDeckHit(cX0 + 14.0f * uiScale, btnY, cX1 - 14.0f * uiScale, btnY + 36.0f * uiScale, HIT_OPEN_INSTALLER);
                        (void)cw;
                    });

                    placeCard(0, 130.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                        drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorderGold);
                        drawSectionTitle(cX0, y, "GALAXYMOBILE+ ALL-STAR EDITION", cGold, true);
                        bool plusInstalled = mCachedPlusInstalled;
                        if (plusInstalled) {
                            drawStatusChip(cX0 + 14.0f * uiScale, y + 36.0f * uiScale, "Installed on Device", sc(rgba(0.10f, 0.34f, 0.22f, 0.90f)), sc(rgba(0.55f, 0.96f, 0.65f, 1.0f)), sc(rgba(0.290f, 0.871f, 0.502f, 1.0f)));
                        } else {
                            drawStatusChip(cX0 + 14.0f * uiScale, y + 36.0f * uiScale, "Bundled APK Ready (v0.7.8)", sc(rgba(0.36f, 0.28f, 0.10f, 0.90f)), sc(rgba(1.0f, 0.88f, 0.42f, 1.0f)), cGold);
                        }
                        drawText("Includes Cheats, Netplay Co-op, Power-Ups & Galaxy Warp.", cX0 + 14.0f * uiScale, y + 74.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                        float btnY = y + 84.0f * uiScale;
                        drawGlossyBtn(cX0 + 14.0f * uiScale, btnY, cX1 - 14.0f * uiScale, btnY + 36.0f * uiScale, 14.0f * uiScale,
                                      plusInstalled ? rgba(0.45f, 0.95f, 0.65f, 0.90f) : rgba(0.82f, 0.58f, 1.0f, 0.90f),
                                      plusInstalled ? rgba(0.12f, 0.52f, 0.28f, 0.98f) : rgba(0.40f, 0.20f, 0.72f, 0.98f),
                                      plusInstalled ? "OPEN GALAXYMOBILE+" : "INSTALL GALAXYMOBILE+", rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.32f);
                        pushDeckHit(cX0 + 14.0f * uiScale, btnY, cX1 - 14.0f * uiScale, btnY + 36.0f * uiScale, HIT_INSTALL_PLUS);
                        (void)cw;
                    });

                    drawRiivolutionModsCard(1);
                    placeCard(0, 92.0f * uiScale, drawHapticsCard);
                    placeCard(1, 102.0f * uiScale, drawLangSliderCard);
                    drawVersionCard(1);
                    drawDonateAndLogCards(1);
                } else {
                    drawRiivolutionModsCard(0);
                    placeCard(0, 126.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                        drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorder);
                        drawSectionTitle(cX0, y, "GAME STORAGE & SETUP COOKER", cHeader, true);
                        drawStatusChip(cX0 + 14.0f * uiScale, y + 36.0f * uiScale,
                                       mCachedHasData ? "Ready (/sdcard/GalaxyData)" : "Missing - Setup Required",
                                       mCachedHasData ? sc(rgba(0.10f, 0.34f, 0.22f, 0.90f)) : sc(rgba(0.36f, 0.28f, 0.10f, 0.90f)),
                                       mCachedHasData ? sc(rgba(0.55f, 0.96f, 0.65f, 1.0f)) : sc(rgba(1.0f, 0.88f, 0.42f, 1.0f)),
                                       mCachedHasData ? sc(rgba(0.290f, 0.871f, 0.502f, 1.0f)) : cGold);
                        float btnY = y + 78.0f * uiScale;
                        drawGlossyBtn(cX0 + 14.0f * uiScale, btnY, cX1 - 14.0f * uiScale, btnY + 36.0f * uiScale, 14.0f * uiScale,
                                      rgba(0.32f, 0.78f, 0.99f, 0.85f), rgba(0.06f, 0.38f, 0.86f, 0.98f),
                                      "OPEN GAME INSTALLER & COOKER", rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.31f);
                        pushDeckHit(cX0 + 14.0f * uiScale, btnY, cX1 - 14.0f * uiScale, btnY + 36.0f * uiScale, HIT_OPEN_INSTALLER);
                        (void)cw;
                    });
                    placeCard(0, 92.0f * uiScale, drawHapticsCard);
                    placeCard(1, 102.0f * uiScale, drawLangSliderCard);
                    drawVersionCard(0);
                    drawDonateAndLogCards(1);
                }
            }
            } else {
                bool isBusy = (strcmp(cookSt.state, "running") == 0 || strcmp(cookSt.state, "inspecting") == 0);
                bool isOptions = (strcmp(cookSt.state, "options") == 0);
                bool isDone = (strcmp(cookSt.state, "done") == 0);
                bool isErr = (strcmp(cookSt.state, "error") == 0);

                if (!cookSt.storageGranted) {
                    placeCard(0, 126.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                        drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBgAlt, cCardBorderGold);
                        drawSectionTitle(cX0, y, "STORAGE ACCESS REQUIRED", cGold, true);
                        drawText("Allow 'All files access' so GalaxyMobile can read your", cX0 + 14.0f * uiScale, y + 40.0f * uiScale, 0.25f * uiScale, cTextPrimary, 0);
                        drawText("game disc, Riivolution mods, and save to /sdcard/GalaxyData.", cX0 + 14.0f * uiScale, y + 57.0f * uiScale, 0.24f * uiScale, cTextSecondary, 0);
                        float bY = y + 74.0f * uiScale;
                        drawGlossyBtn(cX0 + 14.0f * uiScale, bY, cX1 - 14.0f * uiScale, bY + 38.0f * uiScale, 14.0f * uiScale,
                                      rgba(1.0f, 0.86f, 0.30f, 0.95f), rgba(0.76f, 0.48f, 0.04f, 0.98f),
                                      "ALLOW STORAGE ACCESS", rgba(1.0f, 0.99f, 0.90f, 1.0f), 0.32f);
                        pushDeckHit(cX0 + 14.0f * uiScale, bY, cX1 - 14.0f * uiScale, bY + 38.0f * uiScale, HIT_INST_GRANT_STORAGE);
                        (void)cw;
                    });
                }

                PortCookerCandidate allCand[16];
                int totalCand = hasCookerStatus ? port_cooker_get_candidates(allCand, 16) : 0;
                int filteredIdx[6];
                int filteredCount = 0;
                for (int ci = 0; ci < totalCand && filteredCount < 5; ci++) {
                    if ((mInstallerMode == 2 && allCand[ci].isMod) || (mInstallerMode == 1 && !allCand[ci].isMod)) {
                        filteredIdx[filteredCount++] = ci;
                    }
                }

                if (mInstallerMode == 1) {
                    // =====================================================
                    // Observatory Game Setup & Disc Cooker
                    // =====================================================
                    float candRowH = 34.0f * uiScale;
                    float srcCardH = (176.0f + (filteredCount > 0 ? (26.0f + filteredCount * candRowH) : 0.0f)) * uiScale;
                    placeCard(0, srcCardH, [&](float cX0, float cX1, float cw, float y, float ch) {
                        drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorder);
                        drawSectionTitle(cX0, y, "GAME DATA SOURCE (PC-LESS)", cHeader, true);
                        bool hasSrc = (cookSt.sourcePath[0] != 0 && strcmp(cookSt.mode, "mod") != 0);
                        drawStatusChip(cX0 + 14.0f * uiScale, y + 34.0f * uiScale,
                                       hasSrc ? (cookSt.sourceLabel[0] ? cookSt.sourceLabel : "Selected Source") : "No Disc or Folder Selected",
                                       hasSrc ? sc(rgba(0.10f, 0.34f, 0.22f, 0.90f)) : sc(rgba(0.24f, 0.20f, 0.12f, 0.90f)),
                                       hasSrc ? sc(rgba(0.55f, 0.96f, 0.65f, 1.0f)) : cGold,
                                       hasSrc ? sc(rgba(0.290f, 0.871f, 0.502f, 1.0f)) : cGold);

                        float bY1 = y + 70.0f * uiScale;
                        drawGlossyBtn(cX0 + 14.0f * uiScale, bY1, cX1 - 14.0f * uiScale, bY1 + 38.0f * uiScale, 14.0f * uiScale,
                                      rgba(0.32f, 0.78f, 0.99f, 0.88f), rgba(0.06f, 0.38f, 0.86f, 0.98f),
                                      "SELECT DISC (.RVZ / .WBFS / .ISO / .ZIP)", rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.29f);
                        if (!isBusy) pushDeckHit(cX0 + 14.0f * uiScale, bY1, cX1 - 14.0f * uiScale, bY1 + 38.0f * uiScale, HIT_INST_PICK_FILE);

                        float bY2 = y + 116.0f * uiScale;
                        float halfW = (cw - 36.0f * uiScale) * 0.5f;
                        drawGlossyBtn(cX0 + 14.0f * uiScale, bY2, cX0 + 14.0f * uiScale + halfW, bY2 + 36.0f * uiScale, 13.0f * uiScale,
                                      rgba(0.32f, 0.60f, 0.92f, 0.65f), rgba(0.09f, 0.17f, 0.38f, 0.95f),
                                      "SELECT FOLDER", rgba(0.92f, 0.96f, 1.0f, 1.0f), 0.28f);
                        drawGlossyBtn(cX1 - 14.0f * uiScale - halfW, bY2, cX1 - 14.0f * uiScale, bY2 + 36.0f * uiScale, 13.0f * uiScale,
                                      rgba(0.32f, 0.60f, 0.92f, 0.65f), rgba(0.09f, 0.17f, 0.38f, 0.95f),
                                      "SCAN DOWNLOADS", rgba(0.92f, 0.96f, 1.0f, 1.0f), 0.28f);
                        if (!isBusy) {
                            pushDeckHit(cX0 + 14.0f * uiScale, bY2, cX0 + 14.0f * uiScale + halfW, bY2 + 36.0f * uiScale, HIT_INST_PICK_FOLDER);
                            pushDeckHit(cX1 - 14.0f * uiScale - halfW, bY2, cX1 - 14.0f * uiScale, bY2 + 36.0f * uiScale, HIT_INST_SCAN);
                        }

                        if (filteredCount > 0) {
                            float cy = y + 166.0f * uiScale;
                            drawText("DETECTED ON DEVICE (TAP TO SELECT):", cX0 + 14.0f * uiScale, cy + 10.0f * uiScale, 0.22f * uiScale, cGold, 0);
                            cy += 18.0f * uiScale;
                            for (int k = 0; k < filteredCount; k++) {
                                int idx = filteredIdx[k];
                                float ry = cy + k * candRowH;
                                bool isSel = (strcmp(cookSt.sourcePath, allCand[idx].path) == 0);
                                drawRoundRect(cX0 + 12.0f * uiScale, ry + 2.0f * uiScale, cX1 - 12.0f * uiScale, ry + candRowH - 2.0f * uiScale,
                                              10.0f * uiScale, isSel ? sc(rgba(0.10f, 0.30f, 0.56f, 0.95f)) : sc(rgba(0.09f, 0.15f, 0.28f, 0.80f)));
                                char lblBuf[64];
                                snprintf(lblBuf, sizeof(lblBuf), "%.34s", allCand[idx].label);
                                drawText(lblBuf, cX0 + 20.0f * uiScale, ry + 21.0f * uiScale, 0.27f * uiScale, isSel ? cGold : cTextPrimary, 0);
                                if (!isBusy) pushDeckHit(cX0 + 12.0f * uiScale, ry, cX1 - 12.0f * uiScale, ry + candRowH, HIT_INST_SELECT_CANDIDATE, idx);
                            }
                        }
                    });

                    placeCard(1, 224.0f * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                        drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, isDone ? cCardBorderGold : cCardBorder);
                        drawSectionTitle(cX0, y, "CONVERSION & COOKER PROGRESS", isDone ? cGold : cHeader, true);

                        float swRowY = y + 32.0f * uiScale;
                        drawText("Include Cutscene Movies (~2.3 GB)", cX0 + 14.0f * uiScale, swRowY + 18.0f * uiScale, 0.32f * uiScale, cTextPrimary, 0);
                        drawText("Uncheck to save storage on mobile", cX0 + 14.0f * uiScale, swRowY + 34.0f * uiScale, 0.23f * uiScale, cTextSecondary, 0);
                        drawM3Switch(cX1 - swW - 14.0f * uiScale, swRowY + 6.0f * uiScale, swW, swH, mCookIncludeMovies ? 1.0f : 0.0f);
                        if (!isBusy) pushDeckHit(cX0 + 8.0f * uiScale, swRowY, cX1 - 8.0f * uiScale, swRowY + 42.0f * uiScale, HIT_INST_TOGGLE_MOVIES);

                        float pBarY = y + 86.0f * uiScale;
                        float barX0 = cX0 + 14.0f * uiScale;
                        float barX1 = cX1 - 14.0f * uiScale;
                        float pctFrac = isDone ? 1.0f : std::max(0.0f, std::min(1.0f, cookSt.percent / 100.0f));
                        drawRoundRect(barX0, pBarY, barX1, pBarY + 10.0f * uiScale, 5.0f * uiScale, sc(rgba(0.10f, 0.16f, 0.34f, 0.96f)));
                        if (pctFrac > 0.01f) {
                            drawRoundRect(barX0, pBarY, barX0 + (barX1 - barX0) * pctFrac, pBarY + 10.0f * uiScale, 5.0f * uiScale,
                                          isDone ? sc(rgba(0.32f, 0.94f, 0.58f, 1.0f)) : sc(rgba(0.22f, 0.80f, 1.0f, 1.0f)));
                        }
                        char stBuf[128];
                        snprintf(stBuf, sizeof(stBuf), "%.46s", cookSt.status[0] ? cookSt.status : "Ready to cook.");
                        drawText(stBuf, cX0 + 14.0f * uiScale, pBarY + 28.0f * uiScale, 0.26f * uiScale, isErr ? rgba(1.0f, 0.45f, 0.45f, oa) : (isDone ? cGold : cTextPrimary), 0);

                        float actY = y + 132.0f * uiScale;
                        const char* btnTxt = isBusy ? "COOKING GAME DATA..." : (isDone ? "RE-COOK GAME DATA" : "START COOKING GAME DATA");
                        drawGlossyBtn(cX0 + 14.0f * uiScale, actY, cX1 - 14.0f * uiScale, actY + 40.0f * uiScale, 15.0f * uiScale,
                                      isBusy ? rgba(0.42f, 0.50f, 0.65f, 0.55f) : (isDone ? rgba(0.45f, 0.96f, 0.65f, 0.95f) : rgba(1.0f, 0.86f, 0.30f, 0.95f)),
                                      isBusy ? rgba(0.14f, 0.18f, 0.28f, 0.85f) : (isDone ? rgba(0.11f, 0.52f, 0.28f, 0.98f) : rgba(0.10f, 0.42f, 0.90f, 0.98f)),
                                      btnTxt, rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.32f);
                        if (!isBusy && cookSt.sourcePath[0]) {
                            pushDeckHit(cX0 + 14.0f * uiScale, actY, cX1 - 14.0f * uiScale, actY + 40.0f * uiScale, HIT_INST_START_GAME);
                        }
                        drawText(mCachedHasData ? "Target: /sdcard/GalaxyData (Ready to play!)" : "Target: /sdcard/GalaxyData",
                                 cX0 + 14.0f * uiScale, y + 196.0f * uiScale, 0.24f * uiScale, mCachedHasData ? sc(rgba(0.48f, 0.95f, 0.64f, 1.0f)) : cTextSecondary, 0);
                        (void)cw;
                    });
                } else {
                    // =====================================================
                    // Observatory Riivolution Mod Studio (Mode 2)
                    // =====================================================
                    if (isOptions) {
                        PortRiivPack packs[8];
                        int packCount = port_cooker_get_riiv_packs(packs, 8);
                        if (mCookSelectedPackIdx < 0 || mCookSelectedPackIdx >= packCount) mCookSelectedPackIdx = 0;
                        PortRiivOpt opts[24];
                        int optCount = (packCount > 0) ? port_cooker_get_riiv_opts(mCookSelectedPackIdx, opts, 24) : 0;
                        int shownOpts = std::min(optCount, 8);
                        int memCount = (packCount > 0) ? packs[mCookSelectedPackIdx].ppcPatches : cookSt.ppcPatches;

                        float optRowH = 44.0f * uiScale;
                        float cfgH = (126.0f + (packCount > 1 ? 40.0f : 0.0f) + (memCount > 0 ? 24.0f : 0.0f) + shownOpts * optRowH) * uiScale;
                        placeCard(0, cfgH, [&](float cX0, float cX1, float cw, float y, float ch) {
                            drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBgAlt, cCardBorderGold);
                            char hdrBuf[96];
                            snprintf(hdrBuf, sizeof(hdrBuf), "RIIVOLUTION: %.24s", packCount > 0 ? packs[mCookSelectedPackIdx].name : cookSt.packName);
                            drawSectionTitle(cX0, y, hdrBuf, cGold, true);

                            float cy = y + 36.0f * uiScale;
                            if (packCount > 1) {
                                float pw = (cw - 28.0f * uiScale - (packCount - 1) * 6.0f * uiScale) / (float)std::min(packCount, 4);
                                for (int pi = 0; pi < std::min(packCount, 4); pi++) {
                                    float px0 = cX0 + 14.0f * uiScale + pi * (pw + 6.0f * uiScale);
                                    bool sel = (pi == mCookSelectedPackIdx);
                                    drawGlossyBtn(px0, cy, px0 + pw, cy + 30.0f * uiScale, 10.0f * uiScale,
                                                  sel ? rgba(1.0f, 0.86f, 0.32f, 0.95f) : rgba(0.32f, 0.54f, 0.85f, 0.45f),
                                                  sel ? rgba(0.10f, 0.42f, 0.90f, 0.98f) : rgba(0.08f, 0.14f, 0.30f, 0.90f),
                                                  packs[pi].id, rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.25f);
                                    pushDeckHit(px0, cy, px0 + pw, cy + 30.0f * uiScale, HIT_INST_SELECT_PACK, pi);
                                }
                                cy += 40.0f * uiScale;
                            }

                            if (memCount > 0) {
                                char mBuf[96];
                                snprintf(mBuf, sizeof(mBuf), "Note: %d Wii PPC <memory> patches skipped on ARM64; assets active.", memCount);
                                drawText(mBuf, cX0 + 14.0f * uiScale, cy + 12.0f * uiScale, 0.22f * uiScale, cGold, 0);
                                cy += 24.0f * uiScale;
                            }

                            for (int oi = 0; oi < shownOpts; oi++) {
                                float ry = cy + oi * optRowH;
                                drawRoundRect(cX0 + 12.0f * uiScale, ry + 2.0f * uiScale, cX1 - 12.0f * uiScale, ry + optRowH - 2.0f * uiScale,
                                              10.0f * uiScale, sc(rgba(0.09f, 0.16f, 0.30f, 0.82f)));
                                char oname[48];
                                snprintf(oname, sizeof(oname), "%.26s", opts[oi].name);
                                drawText(oname, cX0 + 18.0f * uiScale, ry + 25.0f * uiScale, 0.28f * uiScale, cTextPrimary, 0);

                                int cidx = std::max(0, std::min(opts[oi].choiceCount - 1, mCookOptionChoices[oi]));
                                const char* cname = (opts[oi].choiceCount > 0) ? opts[oi].choices[cidx] : "Default";
                                char chLbl[48];
                                snprintf(chLbl, sizeof(chLbl), "< %.16s >", cname);
                                float pw = 136.0f * uiScale;
                                drawGlossyBtn(cX1 - 16.0f * uiScale - pw, ry + 6.0f * uiScale, cX1 - 16.0f * uiScale, ry + optRowH - 6.0f * uiScale,
                                              11.0f * uiScale, rgba(0.32f, 0.80f, 0.99f, 0.82f), rgba(0.08f, 0.32f, 0.72f, 0.96f),
                                              chLbl, rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.25f);
                                pushDeckHit(cX0 + 12.0f * uiScale, ry, cX1 - 12.0f * uiScale, ry + optRowH, HIT_INST_CYCLE_OPT, oi);
                            }

                            float btnY = y + ch - 48.0f * uiScale;
                            float bW = (cw - 36.0f * uiScale) * 0.58f;
                            drawGlossyBtn(cX0 + 14.0f * uiScale, btnY, cX0 + 14.0f * uiScale + bW, btnY + 38.0f * uiScale, 14.0f * uiScale,
                                          rgba(0.45f, 0.95f, 0.65f, 0.95f), rgba(0.11f, 0.52f, 0.28f, 0.98f),
                                          "COOK & INSTALL MOD", rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.31f);
                            pushDeckHit(cX0 + 14.0f * uiScale, btnY, cX0 + 14.0f * uiScale + bW, btnY + 38.0f * uiScale, HIT_INST_START_MOD);

                            float cW = cw - 36.0f * uiScale - bW;
                            drawGlossyBtn(cX1 - 14.0f * uiScale - cW, btnY, cX1 - 14.0f * uiScale, btnY + 38.0f * uiScale, 14.0f * uiScale,
                                          rgba(0.85f, 0.36f, 0.40f, 0.78f), rgba(0.38f, 0.12f, 0.18f, 0.94f),
                                          "CANCEL", rgba(1.0f, 0.92f, 0.92f, 1.0f), 0.29f);
                            pushDeckHit(cX1 - 14.0f * uiScale - cW, btnY, cX1 - 14.0f * uiScale, btnY + 38.0f * uiScale, HIT_INST_CANCEL_MOD);
                        });
                    } else {
                        float candRowH = 34.0f * uiScale;
                        float modSrcH = (166.0f + (filteredCount > 0 ? (26.0f + filteredCount * candRowH) : 16.0f)) * uiScale;
                        placeCard(0, modSrcH, [&](float cX0, float cX1, float cw, float y, float ch) {
                            drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, cCardBorderGold);
                            drawSectionTitle(cX0, y, "INSTALL RIIVOLUTION MOD", cGold, true);
                            drawText("Pick a .zip archive or extracted riivolution/ folder", cX0 + 14.0f * uiScale, y + 38.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);

                            float bY1 = y + 54.0f * uiScale;
                            float halfW = (cw - 36.0f * uiScale) * 0.5f;
                            drawGlossyBtn(cX0 + 14.0f * uiScale, bY1, cX0 + 14.0f * uiScale + halfW, bY1 + 38.0f * uiScale, 14.0f * uiScale,
                                          rgba(0.32f, 0.78f, 0.99f, 0.88f), rgba(0.06f, 0.38f, 0.86f, 0.98f),
                                          "SELECT MOD .ZIP", rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.29f);
                            drawGlossyBtn(cX1 - 14.0f * uiScale - halfW, bY1, cX1 - 14.0f * uiScale, bY1 + 38.0f * uiScale, 14.0f * uiScale,
                                          rgba(1.0f, 0.86f, 0.30f, 0.90f), rgba(0.76f, 0.48f, 0.04f, 0.96f),
                                          "SELECT MOD FOLDER", rgba(1.0f, 0.99f, 0.90f, 1.0f), 0.29f);
                            if (!isBusy) {
                                pushDeckHit(cX0 + 14.0f * uiScale, bY1, cX0 + 14.0f * uiScale + halfW, bY1 + 38.0f * uiScale, HIT_INST_PICK_FILE);
                                pushDeckHit(cX1 - 14.0f * uiScale - halfW, bY1, cX1 - 14.0f * uiScale, bY1 + 38.0f * uiScale, HIT_INST_PICK_FOLDER);
                            }

                            float bY2 = y + 100.0f * uiScale;
                            drawGlossyBtn(cX0 + 14.0f * uiScale, bY2, cX1 - 14.0f * uiScale, bY2 + 34.0f * uiScale, 13.0f * uiScale,
                                          rgba(0.32f, 0.60f, 0.92f, 0.65f), rgba(0.09f, 0.17f, 0.38f, 0.95f),
                                          "SCAN /sdcard/Riivolution & DOWNLOADS", rgba(0.92f, 0.96f, 1.0f, 1.0f), 0.27f);
                            if (!isBusy) pushDeckHit(cX0 + 14.0f * uiScale, bY2, cX1 - 14.0f * uiScale, bY2 + 34.0f * uiScale, HIT_INST_SCAN);

                            if (filteredCount > 0) {
                                float cy = y + 148.0f * uiScale;
                                drawText("DETECTED MODS (TAP TO INSTALL):", cX0 + 14.0f * uiScale, cy + 10.0f * uiScale, 0.22f * uiScale, cGold, 0);
                                cy += 18.0f * uiScale;
                                for (int k = 0; k < filteredCount; k++) {
                                    int idx = filteredIdx[k];
                                    float ry = cy + k * candRowH;
                                    drawRoundRect(cX0 + 12.0f * uiScale, ry + 2.0f * uiScale, cX1 - 12.0f * uiScale, ry + candRowH - 2.0f * uiScale,
                                                  10.0f * uiScale, sc(rgba(0.09f, 0.15f, 0.28f, 0.82f)));
                                    char lblBuf[64];
                                    snprintf(lblBuf, sizeof(lblBuf), "%.34s", allCand[idx].label);
                                    drawText(lblBuf, cX0 + 20.0f * uiScale, ry + 21.0f * uiScale, 0.27f * uiScale, cTextPrimary, 0);
                                    if (!isBusy) pushDeckHit(cX0 + 12.0f * uiScale, ry, cX1 - 12.0f * uiScale, ry + candRowH, HIT_INST_SELECT_CANDIDATE, idx);
                                }
                            } else {
                                drawText("Tip: Drop packs in /sdcard/Riivolution/ or Downloads.", cX0 + 14.0f * uiScale, y + 158.0f * uiScale, 0.22f * uiScale, cTextSecondary, 0);
                            }
                        });
                    }

                    // Progress + Installed Mods management card on Col 1
                    int modCount = port_mods_count();
                    int shownMods = std::min(modCount, 5);
                    float modRowH = 42.0f * uiScale;
                    float modProgH = (118.0f + shownMods * modRowH) * uiScale;
                    placeCard(1, modProgH, [&](float cX0, float cX1, float cw, float y, float ch) {
                        drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, cCardBg, isDone ? cCardBorderGold : cCardBorder);
                        drawSectionTitle(cX0, y, "MOD COOKER & INSTALLED MODS", cHeader, true);

                        float barX0 = cX0 + 14.0f * uiScale;
                        float barX1 = cX1 - 14.0f * uiScale;
                        float barY = y + 36.0f * uiScale;
                        float pctFrac = isDone ? 1.0f : std::max(0.0f, std::min(1.0f, cookSt.percent / 100.0f));
                        drawRoundRect(barX0, barY, barX1, barY + 9.0f * uiScale, 4.5f * uiScale, sc(rgba(0.10f, 0.16f, 0.34f, 0.96f)));
                        if (pctFrac > 0.01f) {
                            drawRoundRect(barX0, barY, barX0 + (barX1 - barX0) * pctFrac, barY + 9.0f * uiScale, 4.5f * uiScale,
                                          isDone ? sc(rgba(0.32f, 0.94f, 0.58f, 1.0f)) : sc(rgba(0.22f, 0.80f, 1.0f, 1.0f)));
                        }
                        char stBuf[128];
                        snprintf(stBuf, sizeof(stBuf), "%.46s", cookSt.status[0] ? cookSt.status : "Ready.");
                        drawText(stBuf, cX0 + 14.0f * uiScale, barY + 26.0f * uiScale, 0.25f * uiScale, isErr ? rgba(1.0f, 0.45f, 0.45f, oa) : cTextPrimary, 0);

                        float cy = y + 84.0f * uiScale;
                        if (shownMods == 0) {
                            drawText("No cooked Riivolution mods yet.", cX0 + 14.0f * uiScale, cy + 8.0f * uiScale, 0.25f * uiScale, cTextSecondary, 0);
                        } else {
                            for (int mi = 0; mi < shownMods; mi++) {
                                PortModInfo info{};
                                if (!port_mods_get(mi, &info)) continue;
                                float ry = cy + mi * modRowH;
                                drawRoundRect(cX0 + 10.0f * uiScale, ry + 2.0f * uiScale, cX1 - 10.0f * uiScale, ry + modRowH - 2.0f * uiScale,
                                              10.0f * uiScale, sc(rgba(0.10f, 0.16f, 0.28f, 0.78f)));
                                char tbuf[48];
                                snprintf(tbuf, sizeof(tbuf), "%.20s", info.name);
                                drawText(tbuf, cX0 + 18.0f * uiScale, ry + 18.0f * uiScale, 0.28f * uiScale, cTextPrimary, 0);
                                char sbuf[64];
                                snprintf(sbuf, sizeof(sbuf), "%d files (%d new)", info.fileCount, info.createdCount);
                                drawText(sbuf, cX0 + 18.0f * uiScale, ry + 33.0f * uiScale, 0.21f * uiScale, cTextSecondary, 0);

                                float delW = 30.0f * uiScale;
                                float delX1 = cX1 - 14.0f * uiScale;
                                float delX0 = delX1 - delW;
                                float swX = delX0 - swW - 8.0f * uiScale;
                                drawM3Switch(swX, ry + 7.0f * uiScale, swW, swH, info.enabled ? 1.0f : 0.0f);
                                pushDeckHit(cX0 + 10.0f * uiScale, ry, swX + swW + 2.0f * uiScale, ry + modRowH, HIT_TOGGLE_MOD, mi);

                                drawGlossyBtn(delX0, ry + 7.0f * uiScale, delX1, ry + modRowH - 7.0f * uiScale, 8.0f * uiScale,
                                              rgba(0.95f, 0.42f, 0.46f, 0.72f), rgba(0.42f, 0.12f, 0.18f, 0.92f),
                                              "X", rgba(1.0f, 0.92f, 0.92f, 1.0f), 0.26f);
                                if (!isBusy) pushDeckHit(delX0, ry + 4.0f * uiScale, delX1, ry + modRowH - 4.0f * uiScale, HIT_INST_DELETE_MOD, mi);
                            }
                        }
                        (void)cw;
                    });
                }

                // Live Console Log Card (Column 1)
                char logLines[8][160];
                int logN = hasCookerStatus ? port_cooker_get_log_lines(logLines, 7) : 0;
                placeCard(1, (48.0f + std::max(2, logN) * 18.0f) * uiScale, [&](float cX0, float cX1, float cw, float y, float ch) {
                    drawCard(cX0, y, cX1, y + ch, 18.0f * uiScale, sc(rgba(0.032f, 0.056f, 0.160f, 0.95f)), cCardBorder);
                    drawSectionTitle(cX0, y, "ENGINE CONSOLE", cHeader, false);
                    float ly = y + 38.0f * uiScale;
                    if (logN == 0) {
                        drawText("[Ready] Select a source or mod to begin.", cX0 + 14.0f * uiScale, ly, 0.23f * uiScale, cTextSecondary, 0);
                    } else {
                        for (int li = 0; li < logN; li++) {
                            char truncBuf[72];
                            snprintf(truncBuf, sizeof(truncBuf), "%.56s", logLines[li]);
                            drawText(truncBuf, cX0 + 14.0f * uiScale, ly + li * 17.0f * uiScale, 0.22f * uiScale, cTextSecondary, 0);
                        }
                    }
                    (void)cw;
                });
            }

            float totalContentH = (twoCol ? std::max(colY[0], colY[1]) : colY[0]) + 8.0f * uiScale;
            mSettingsMaxScroll = std::max(0.0f, totalContentH - visibleDeckH);
            mDrawerScrollY = std::max(0.0f, std::min(mDrawerScrollY, mSettingsMaxScroll));
            mDrawerScrollTarget = std::max(0.0f, std::min(mDrawerScrollTarget, mSettingsMaxScroll));

            if (mSettingsMaxScroll > 1.0f) {
                float thumbH = std::max(28.0f * uiScale, visibleDeckH * (visibleDeckH / totalContentH));
                float thumbY = mDeckTopY + (mDrawerScrollY / mSettingsMaxScroll) * (visibleDeckH - thumbH);
                drawRoundRect(deckX1 - 4.0f * uiScale, thumbY, deckX1, thumbY + thumbH, 2.0f * uiScale, rgba(0.45f, 0.85f, 1.0f, 0.48f * oa));
            }
        }

        // ---------------------------------------------------------
        // B. Real SMG Cerulean Stagebase Header Bar (exact pausemenu.brlyt PicStagebase!)
        // ---------------------------------------------------------
        addGradRect(0.0f, 0.0f, w, headerH,
                    rgba(0.00f, 0.36f, 0.48f, (liveHud.inGame ? 0.88f : 0.95f) * oa),
                    rgba(0.00f, 0.26f, 0.38f, (liveHud.inGame ? 0.80f : 0.92f) * oa));
        drawRoundRect(0.0f, headerH - 2.0f * uiScale, w, headerH, 0.0f, rgba(0.45f, 0.86f, 1.00f, 0.72f * oa));
        drawRoundRect(0.0f, mDeckBottomY + 2.0f * uiScale, w, h, 0.0f, rgba(0.00f, 0.18f, 0.28f, (liveHud.inGame ? 0.60f : 0.92f) * oa));

        // ---------------------------------------------------------
        // C. Top Header Bar: Real SMG PauseMenu Title & Live Counters
        // ---------------------------------------------------------
        float doneW = 122.0f * uiScale;
        float doneX1 = w - 20.0f * uiScale;
        float doneX0 = doneX1 - doneW;
        drawGlossyBtn(doneX0, 14.0f * uiScale, doneX1, headerH - 14.0f * uiScale, 20.0f * uiScale,
                      rgba(0.32f, 0.78f, 1.00f, 0.98f), rgba(0.96f, 0.98f, 1.00f, 0.98f),
                      mOpenedFromPauseMenu ? "< Pause" : (liveHud.inGame ? "Continue" : "Done"),
                      rgba(0.11f, 0.16f, 0.25f, 1.0f), 0.35f);
        pushFixedHit(doneX0, 8.0f * uiScale, doneX1, headerH - 8.0f * uiScale, HIT_CLOSE);

        if (mWarpMenuOpen) {
            float backX0 = 18.0f * uiScale;
            float backX1 = backX0 + 106.0f * uiScale;
            drawGlossyBtn(backX0, 14.0f * uiScale, backX1, headerH - 14.0f * uiScale, 20.0f * uiScale,
                          rgba(0.92f, 0.96f, 1.00f, 0.72f), rgba(0.12f, 0.16f, 0.24f, 0.84f),
                          "< Back", rgba(0.96f, 0.98f, 1.0f, 1.0f), 0.33f);
            pushFixedHit(backX0, 8.0f * uiScale, backX1, headerH - 8.0f * uiScale, HIT_WARP_BACK);

            drawStar(backX1 + 26.0f * uiScale, headerH * 0.5f, 13.0f * uiScale, cGold, animPhase * 0.9f);
            drawText("Galaxy Warp", backX1 + 47.0f * uiScale, headerH * 0.5f + 8.0f * uiScale, 0.48f * uiScale, sc(rgba(0,0,0,0.45f)), 0);
            drawText("Galaxy Warp", backX1 + 46.0f * uiScale, headerH * 0.5f + 7.0f * uiScale, 0.48f * uiScale, cTextPrimary, 0);

            float lW = 138.0f * uiScale;
            float lX1 = doneX0 - 12.0f * uiScale;
            float lX0 = lX1 - lW;
            drawGlossyBtn(lX0, 14.0f * uiScale, lX1, headerH - 14.0f * uiScale, 20.0f * uiScale,
                          rgba(1.00f, 0.90f, 0.36f, 0.98f), rgba(0.98f, 0.78f, 0.18f, 0.98f),
                          "Launch Warp", rgba(0.22f, 0.14f, 0.02f, 1.0f), 0.32f);
            pushFixedHit(lX0, 8.0f * uiScale, lX1, headerH - 8.0f * uiScale, HIT_WARP_LAUNCH);
        } else if (mInstallerMode != 0) {
            float backX0 = 18.0f * uiScale;
            float backX1 = backX0 + 116.0f * uiScale;
            drawGlossyBtn(backX0, 14.0f * uiScale, backX1, headerH - 14.0f * uiScale, 20.0f * uiScale,
                          rgba(0.92f, 0.96f, 1.00f, 0.72f), rgba(0.12f, 0.16f, 0.24f, 0.84f),
                          "< Settings", rgba(0.96f, 0.98f, 1.0f, 1.0f), 0.32f);
            pushFixedHit(backX0, 8.0f * uiScale, backX1, headerH - 8.0f * uiScale, HIT_INST_BACK);

            drawStar(backX1 + 26.0f * uiScale, headerH * 0.5f, 13.0f * uiScale, cGold, animPhase * 0.9f);
            const char* instTitle = mInstallerMode == 2 ? "Riivolution Mod Studio" : "GalaxyInstaller";
            drawText(instTitle, backX1 + 47.0f * uiScale, headerH * 0.5f + 8.0f * uiScale, 0.46f * uiScale, sc(rgba(0,0,0,0.45f)), 0);
            drawText(instTitle, backX1 + 46.0f * uiScale, headerH * 0.5f + 7.0f * uiScale, 0.46f * uiScale, cTextPrimary, 0);
        } else if (liveHud.inGame) {
            // Actual SMG Pause Menu top bar: Power Star + Galaxy Title + Live Star / Coin / Star Bit / Lives Counters!
            float emblemX = 34.0f * uiScale;
            float emblemY = headerH * 0.5f;
            drawStar(emblemX, emblemY, 14.0f * uiScale, cGold, sinf(animPhase * 1.1f) * 0.12f);
            const char* galTitle = lookupGalaxyName(liveHud.stageName);
            if (!galTitle[0]) galTitle = mPlusEdition ? "GalaxyMobile+" : "GalaxyMobile";
            drawText(galTitle, emblemX + 24.0f * uiScale, headerH * 0.5f + 1.0f * uiScale, 0.44f * uiScale, sc(rgba(0,0,0,0.52f)), 0);
            drawText(galTitle, emblemX + 23.0f * uiScale, headerH * 0.5f, 0.44f * uiScale, cTextPrimary, 0);
            drawText(mPlusEdition ? "PAUSED  •  GalaxyMobile+ v0.7.8" : "PAUSED  •  GalaxyMobile v0.7.8",
                     emblemX + 24.0f * uiScale, headerH * 0.5f + 18.0f * uiScale, 0.24f * uiScale, cGold, 0);

            // Real SMG HUD Counter Pills (real Star/Coin/Star Bit/Mario-Luigi textures + NumberFont.brfnt!)
            auto drawCounterPill = [&](float rightX, const char* numTxt, int iconKind) -> float {
                float pw = 80.0f * uiScale;
                float ph = 34.0f * uiScale;
                float x0 = rightX - pw;
                float y0 = (headerH - ph) * 0.5f;
                if (!drawSmgCapsule(x0, y0, rightX, y0 + ph, smg_ui::TEX_BTN_C,
                                    rgba(0.45f, 0.86f, 1.0f, 0.82f), rgba(0.02f, 0.16f, 0.26f, 0.86f), oa, false)) {
                    drawRoundRect(x0, y0, rightX, y0 + ph, ph * 0.5f, sc(rgba(0.92f, 0.96f, 1.0f, 0.45f)));
                    drawRoundRect(x0 + 1.4f * uiScale, y0 + 1.4f * uiScale, rightX - 1.4f * uiScale, y0 + ph - 1.4f * uiScale, (ph - 2.8f * uiScale) * 0.5f, sc(rgba(0.05f, 0.08f, 0.14f, 0.78f)));
                }
                float ix = x0 + 18.0f * uiScale;
                float iy = y0 + ph * 0.5f;
                bool isLuigi = mPlusEdition && (mSettings.playerCharacter != 0);
                smg_ui::TexId tid = (iconKind == 0) ? smg_ui::TEX_ICON_STAR :
                                    (iconKind == 1) ? smg_ui::TEX_ICON_COIN :
                                    (iconKind == 2) ? smg_ui::TEX_ICON_STAR_PIECE :
                                    (isLuigi ? smg_ui::TEX_ICON_LUIGI : smg_ui::TEX_ICON_MARIO);
                if (!drawSmgIcon(tid, ix, iy, 22.0f * uiScale, oa)) {
                    if (iconKind == 0) drawStar(ix, iy, 8.2f * uiScale, cGold, 0.0f);
                    else if (iconKind == 1) {
                        drawCircle(ix, iy, 7.2f * uiScale, sc(rgba(1.0f, 0.80f, 0.16f, 1.0f)));
                        drawCircle(ix, iy, 4.4f * uiScale, sc(rgba(1.0f, 0.93f, 0.48f, 1.0f)));
                    } else if (iconKind == 2) drawSparkle(ix, iy, 8.0f * uiScale, sc(rgba(0.45f, 0.90f, 1.0f, 1.0f)), 0.35f);
                    else drawCircle(ix, iy, 7.0f * uiScale, sc(isLuigi ? rgba(0.22f, 0.82f, 0.32f, 1.0f) : rgba(0.94f, 0.24f, 0.22f, 1.0f)));
                }
                if (!drawSmgDigits(numTxt, rightX - 11.0f * uiScale, iy + 8.5f * uiScale, 20.0f * uiScale, sc(rgba(1, 1, 1, 1)), 2)) {
                    drawText(numTxt, rightX - 11.0f * uiScale, iy + 5.5f * uiScale, 0.32f * uiScale, cTextPrimary, 2);
                }
                return x0 - 8.0f * uiScale;
            };

            if (w >= 900.0f * uiScale) {
                char buf[16];
                float cx = doneX0 - 14.0f * uiScale;
                snprintf(buf, sizeof(buf), "%d", liveHud.lives);
                cx = drawCounterPill(cx, buf, 3);
                snprintf(buf, sizeof(buf), "%d", liveHud.starPieces);
                cx = drawCounterPill(cx, buf, 2);
                snprintf(buf, sizeof(buf), "%d", liveHud.coins);
                cx = drawCounterPill(cx, buf, 1);
                snprintf(buf, sizeof(buf), "%d", liveHud.stars);
                drawCounterPill(cx, buf, 0);
            }
        } else {
            float emblemX = 38.0f * uiScale;
            float emblemY = headerH * 0.5f;
            if (!drawSmgIcon(smg_ui::TEX_ICON_GET_STAR, emblemX, emblemY, 30.0f * uiScale, oa)) {
                drawStar(emblemX, emblemY, 15.0f * uiScale, cGold, sinf(animPhase * 1.2f) * 0.14f);
            }
            const char* mainTitle = mPlusEdition ? "GalaxyMobile+" : "GalaxyMobile";
            drawText(mainTitle, emblemX + 27.0f * uiScale, headerH * 0.5f, 0.50f * uiScale, sc(rgba(0,0,0,0.45f)), 0);
            drawText(mainTitle, emblemX + 26.0f * uiScale, headerH * 0.5f - 1.0f * uiScale, 0.50f * uiScale, cTextPrimary, 0);
            drawText("v0.7.8", emblemX + 27.0f * uiScale, headerH * 0.5f + 17.0f * uiScale, 0.28f * uiScale, mPlusEdition ? cGold : cHeader, 0);

            float donateW = 92.0f * uiScale;
            float donateX1 = doneX0 - 12.0f * uiScale;
            float donateX0 = donateX1 - donateW;
            drawGlossyBtn(donateX0, 14.0f * uiScale, donateX1, headerH - 14.0f * uiScale, 20.0f * uiScale,
                          rgba(1.0f, 0.72f, 0.75f, 0.92f), rgba(0.84f, 0.22f, 0.28f, 0.96f),
                          "Ko-fi", rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.34f);
            pushFixedHit(donateX0, 8.0f * uiScale, donateX1, headerH - 8.0f * uiScale, HIT_DONATE);
        }

        // ---------------------------------------------------------
        // D. Floating Wii SMG Left Capsule Navigation (No Heavy Boxy Sidebar!)
        // ---------------------------------------------------------
        float navX0 = railX0 + 6.0f * uiScale;
        float navX1 = railX1 - 6.0f * uiScale;

        // Helper for unselected real SMG capsule pill behind each tab
        auto drawNavPillBg = [&](float y, float hPill, bool isSel) {
            if (!isSel) {
                if (!drawSmgCapsule(navX0, y, navX1, y + hPill, smg_ui::TEX_BTN_C,
                                    rgba(0.45f, 0.84f, 1.00f, 0.78f), rgba(0.02f, 0.16f, 0.25f, 0.82f), oa, true)) {
                    float pr = hPill * 0.5f;
                    drawRoundRect(navX0, y, navX1, y + hPill, pr, sc(rgba(0.90f, 0.94f, 1.00f, 0.40f)));
                    drawRoundRect(navX0 + 1.4f * uiScale, y + 1.4f * uiScale, navX1 - 1.4f * uiScale, y + hPill - 1.4f * uiScale, std::max(1.0f, pr - 1.4f * uiScale), sc(rgba(0.06f, 0.09f, 0.14f, 0.70f)));
                }
            }
        };

        // Animated Real SMG Active Capsule Indicator (PauseMenu.arc/mybuttonatypeside.tpl!)
        if (!drawSmgCapsule(navX0, mTabIndicatorY, navX1, mTabIndicatorY + mTabIndicatorH, smg_ui::TEX_BTN_A,
                            rgba(0.00f, 0.63f, 1.00f, 1.00f), rgba(0.10f, 0.54f, 0.94f, 1.00f), oa, true)) {
            float indR = mTabIndicatorH * 0.5f;
            drawRoundRect(navX0, mTabIndicatorY, navX1, mTabIndicatorY + mTabIndicatorH, indR, sc(rgba(0.95f, 0.98f, 1.00f, 0.96f)));
            drawRoundRect(navX0 + 1.8f * uiScale, mTabIndicatorY + 1.8f * uiScale, navX1 - 1.8f * uiScale, mTabIndicatorY + mTabIndicatorH - 1.8f * uiScale, std::max(1.0f, indR - 1.8f * uiScale), sc(rgba(0.10f, 0.50f, 0.95f, 0.98f)));
        }

        if (mWarpMenuOpen) {
            for (int c = 0; c < 8; c++) {
                float ty = railTopY + 14.0f * uiScale + c * (34.0f * uiScale);
                float th = 30.0f * uiScale;
                bool isSel = (mWarpCategoryIndex == c);
                drawNavPillBg(ty, th, isSel);
                if (isSel) {
                    drawStar(navX0 + 18.0f * uiScale, ty + th * 0.5f, 6.2f * uiScale, cGold, animPhase * 0.6f);
                } else {
                    drawSparkle(navX0 + 18.0f * uiScale, ty + th * 0.5f, 4.8f * uiScale, sc(rgba(0.86f, 0.92f, 1.00f, 0.68f)), 0.0f);
                }
                drawText(kCategoryNames[c], navX0 + 32.0f * uiScale, ty + 20.0f * uiScale, 0.32f * uiScale, isSel ? cTextPrimary : cTextSecondary, 0);
                pushFixedHit(navX0, ty, navX1, ty + th, HIT_WARP_CAT, c);
            }

            // Selected Galaxy & Launch Star Beacon Card pinned at bottom of Left Rail
            float launchTop = railBotY - 96.0f * uiScale;
            if (launchTop > railTopY + 14.0f * uiScale + 8 * 34.0f * uiScale + 8.0f * uiScale) {
                if (!drawSmgWindow(navX0, launchTop, navX1, railBotY - 12.0f * uiScale, smg_ui::TEX_SYS_WINDOW,
                                   sc(rgba(0.55f, 0.88f, 1.00f, 0.90f)), sc(rgba(0.025f, 0.165f, 0.245f, 0.88f)), 1.0f, true, 14.0f * uiScale)) {
                    drawRoundRect(navX0, launchTop, navX1, railBotY - 12.0f * uiScale, 16.0f * uiScale, sc(rgba(0.95f, 0.98f, 1.00f, 0.52f)));
                    drawRoundRect(navX0 + 1.4f * uiScale, launchTop + 1.4f * uiScale, navX1 - 1.4f * uiScale, railBotY - 13.4f * uiScale, 14.6f * uiScale, sc(rgba(0.05f, 0.08f, 0.13f, 0.78f)));
                }
                drawText("DESTINATION", navX0 + 10.0f * uiScale, launchTop + 17.0f * uiScale, 0.22f * uiScale, cGold, 0);
                drawText(kGalaxies[mWarpSelectedGalaxy].displayName, navX0 + 10.0f * uiScale, launchTop + 33.0f * uiScale, 0.27f * uiScale, cTextPrimary, 0);
                char btnLbl[32];
                snprintf(btnLbl, sizeof(btnLbl), "LAUNCH STAR %d", mWarpSelectedScenario);
                drawGlossyBtn(navX0 + 6.0f * uiScale, launchTop + 42.0f * uiScale, navX1 - 6.0f * uiScale, railBotY - 18.0f * uiScale, 18.0f * uiScale,
                              rgba(1.00f, 0.90f, 0.36f, 0.98f), rgba(0.98f, 0.78f, 0.18f, 0.98f),
                              btnLbl, rgba(0.22f, 0.14f, 0.02f, 1.0f), 0.30f);
                pushFixedHit(navX0 + 6.0f * uiScale, launchTop + 42.0f * uiScale, navX1 - 6.0f * uiScale, railBotY - 18.0f * uiScale, HIT_WARP_LAUNCH);
            }
        } else if (mInstallerMode != 0) {
            const char* instTitles[2] = { "Game Setup", "Riivolution" };
            const char* instSubs[2]   = { "Disc / Folder Cooker", "XML Mods & Options" };
            for (int t = 0; t < 2; t++) {
                float ty = railTopY + 14.0f * uiScale + t * (53.0f * uiScale);
                float th = 46.0f * uiScale;
                bool isSel = (mInstallerMode == (t + 1));
                drawNavPillBg(ty, th, isSel);
                if (isSel) {
                    drawStar(navX0 + 21.0f * uiScale, ty + th * 0.5f, 8.2f * uiScale, cGold, sinf(animPhase * 1.6f) * 0.14f);
                } else {
                    drawSparkle(navX0 + 21.0f * uiScale, ty + th * 0.5f, 5.8f * uiScale, sc(rgba(0.86f, 0.92f, 1.00f, 0.72f)), 0.0f);
                }
                drawText(instTitles[t], navX0 + 37.0f * uiScale, ty + 22.0f * uiScale, 0.34f * uiScale, sc(rgba(0,0,0,0.42f)), 0);
                drawText(instTitles[t], navX0 + 36.0f * uiScale, ty + 21.0f * uiScale, 0.34f * uiScale, isSel ? cTextPrimary : sc(rgba(0.92f, 0.95f, 1.0f, 0.94f)), 0);
                drawText(instSubs[t], navX0 + 36.0f * uiScale, ty + 36.0f * uiScale, 0.22f * uiScale, isSel ? rgba(0.90f, 0.97f, 1.0f, 0.96f * oa) : cTextSecondary, 0);
                pushFixedHit(navX0, ty, navX1, ty + th, HIT_INST_MODE, t + 1);
            }

            float backBtnY = railTopY + 14.0f * uiScale + 2 * (53.0f * uiScale) + 12.0f * uiScale;
            drawGlossyBtn(navX0, backBtnY, navX1, backBtnY + 42.0f * uiScale, 21.0f * uiScale,
                          rgba(0.95f, 0.98f, 1.00f, 0.92f), rgba(0.92f, 0.95f, 0.99f, 0.96f),
                          "< Settings Menu", rgba(0.12f, 0.17f, 0.26f, 1.0f), 0.30f);
            pushFixedHit(navX0, backBtnY, navX1, backBtnY + 42.0f * uiScale, HIT_INST_BACK);
        } else {
            const char* tabTitles[5];
            const char* tabSubs[5];
            if (mPlusEdition) {
                tabTitles[0] = "Controls";       tabSubs[0] = "HUD, Sticks & Pointer";
                tabTitles[1] = "Display & FPS";  tabSubs[1] = "Resolution & Limiter";
                tabTitles[2] = "Cosmic Mods";    tabSubs[2] = "Cheats, Riivolution & Warp";
                tabTitles[3] = "Netplay";        tabSubs[3] = "Co-op & Co-Star Room";
                tabTitles[4] = "System";         tabSubs[4] = "Riivolution, Lang & Log";
            } else {
                tabTitles[0] = "Controls";       tabSubs[0] = "HUD, Sticks & Pointer";
                tabTitles[1] = "Display & FPS";  tabSubs[1] = "Resolution & Limiter";
                tabTitles[2] = "System";         tabSubs[2] = "Dump, Mods, Lang & Log";
            }

            for (int t = 0; t < numTabs; t++) {
                float ty = railTopY + 14.0f * uiScale + t * (53.0f * uiScale);
                float th = 46.0f * uiScale;
                bool isSel = (mSettingsTab == t);
                drawNavPillBg(ty, th, isSel);
                smg_ui::TexId tabIcon = smg_ui::TEX_ICON_HAND_STAR;
                if (t == 0) tabIcon = smg_ui::TEX_ICON_HAND_STAR;
                else if (t == 1) tabIcon = smg_ui::TEX_ICON_STAR_PIECE;
                else if (mPlusEdition && t == 2) tabIcon = smg_ui::TEX_ICON_GET_STAR;
                else if (mPlusEdition && t == 3) tabIcon = smg_ui::TEX_ICON_MAP;
                else tabIcon = smg_ui::TEX_ICON_LETTER;
                if (!drawSmgIcon(tabIcon, navX0 + 21.0f * uiScale, ty + th * 0.5f, isSel ? 20.0f * uiScale : 17.0f * uiScale, oa,
                                 isSel ? rgba(0.05f, 0.35f, 0.72f, 1.0f) : rgba(0.0f, 0.45f, 0.75f, 1.0f),
                                 isSel ? rgba(1.0f, 1.0f, 1.0f, 1.0f) : rgba(0.75f, 0.90f, 1.0f, 1.0f))) {
                    if (isSel) drawStar(navX0 + 21.0f * uiScale, ty + th * 0.5f, 8.4f * uiScale, cGold, sinf(animPhase * 1.6f) * 0.14f);
                    else drawSparkle(navX0 + 21.0f * uiScale, ty + th * 0.5f, 5.8f * uiScale, sc(rgba(0.86f, 0.92f, 1.00f, 0.72f)), 0.0f);
                }
                drawText(tabTitles[t], navX0 + 37.0f * uiScale, ty + 22.0f * uiScale, 0.34f * uiScale, sc(rgba(0,0,0,0.42f)), 0);
                drawText(tabTitles[t], navX0 + 36.0f * uiScale, ty + 21.0f * uiScale, 0.34f * uiScale, isSel ? cTextPrimary : sc(rgba(0.92f, 0.95f, 1.0f, 0.94f)), 0);
                drawText(tabSubs[t], navX0 + 36.0f * uiScale, ty + 36.0f * uiScale, 0.22f * uiScale, isSel ? rgba(0.90f, 0.97f, 1.0f, 0.96f * oa) : cTextSecondary, 0);
                pushFixedHit(navX0, ty, navX1, ty + th, HIT_TAB, t);
            }

            // Authentic In-Game SMG Return Action Pill (Back to Observatory / Return to Title)
            float tabsBottom = railTopY + 14.0f * uiScale + numTabs * (53.0f * uiScale);
            if (liveHud.inGame && railBotY - tabsBottom > 58.0f * uiScale) {
                float retY = tabsBottom + 12.0f * uiScale;
                const char* retLbl = liveHud.isObservatory ? "Return to Title" : "To Observatory";
                drawGlossyBtn(navX0, retY, navX1, retY + 42.0f * uiScale, 21.0f * uiScale,
                              rgba(0.95f, 0.98f, 1.00f, 0.92f), rgba(0.92f, 0.95f, 0.99f, 0.96f),
                              retLbl, rgba(0.12f, 0.17f, 0.26f, 1.0f), 0.31f);
                pushFixedHit(navX0, retY, navX1, retY + 42.0f * uiScale, HIT_GAME_RETURN_ASTRO);
            }

            // Compact SMG Frosted Status Badge pinned at bottom of rail
            float teleTop = railBotY - 102.0f * uiScale;
            float minClear = tabsBottom + (liveHud.inGame ? 64.0f : 12.0f) * uiScale;
            if (teleTop > minClear) {
                if (!drawSmgWindow(navX0, teleTop, navX1, railBotY - 12.0f * uiScale, smg_ui::TEX_SYS_WINDOW,
                                   sc(rgba(0.45f, 0.84f, 1.00f, 0.86f)), sc(rgba(0.025f, 0.165f, 0.245f, 0.86f)), 1.0f, true, 14.0f * uiScale)) {
                    drawRoundRect(navX0, teleTop + 2.0f * uiScale, navX1, railBotY - 10.0f * uiScale, 16.0f * uiScale, sc(rgba(0.0f, 0.0f, 0.0f, 0.24f)));
                    drawRoundRect(navX0, teleTop, navX1, railBotY - 12.0f * uiScale, 16.0f * uiScale, sc(rgba(0.90f, 0.94f, 1.00f, 0.42f)));
                    drawRoundRect(navX0 + 1.4f * uiScale, teleTop + 1.4f * uiScale, navX1 - 1.4f * uiScale, railBotY - 13.4f * uiScale, 14.6f * uiScale, sc(rgba(0.05f, 0.08f, 0.13f, 0.72f)));
                }

                char fpsLine[40];
                if (mDisplayedFps >= 0) snprintf(fpsLine, sizeof(fpsLine), "%d / %d FPS", mDisplayedFps, std::max(30, std::min(60, mSettings.fpsLimit)));
                else snprintf(fpsLine, sizeof(fpsLine), "%d Hz Cap", std::max(30, std::min(60, mSettings.fpsLimit)));
                drawText(fpsLine, navX0 + 12.0f * uiScale, teleTop + 24.0f * uiScale, 0.28f * uiScale, cGold, 0);

                static const char* kShortRes[5] = { "720p HD", "900p HD+", "1080p FHD", "Ultra Native", "480p Wii" };
                int gp = std::max(0, std::min(4, mSettings.graphicsPreset));
                char resLine[40];
                snprintf(resLine, sizeof(resLine), "Res: %s", kShortRes[gp]);
                drawText(resLine, navX0 + 12.0f * uiScale, teleTop + 46.0f * uiScale, 0.25f * uiScale, cTextPrimary, 0);

                const char* heroLine = mPlusEdition ? ((mSettings.playerCharacter != 0) ? "Hero: Luigi" : "Hero: Mario")
                                                    : (mSettings.hdUiTextures ? "HUD: HD Upscaled" : "HUD: Wii Classic");
                drawText(heroLine, navX0 + 12.0f * uiScale, teleTop + 67.0f * uiScale, 0.24f * uiScale, cTextSecondary, 0);
            }
        }
    }

    if (verts.empty()) return;

    // -------------------------------------------------------------
    // Single GLES Draw Call
    // -------------------------------------------------------------
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    glUseProgram(mProg);

    float proj[16] = {
        2.0f / w, 0.0f,      0.0f, 0.0f,
        0.0f,     -2.0f / h, 0.0f, 0.0f,
        0.0f,     0.0f,     -1.0f, 0.0f,
        -1.0f,    1.0f,      0.0f, 1.0f
    };
    if (mProjLoc >= 0) {
        glUniformMatrix4fv(mProjLoc, 1, GL_FALSE, proj);
    }

    glActiveTexture(GL_TEXTURE0);
    glBindSampler(0, 0);

    int vboIdx = mVboIdx;
    mVboIdx = (mVboIdx + 1) % kNumVbos;
    glBindVertexArray(mVaos[vboIdx]);
    glBindBuffer(GL_ARRAY_BUFFER, mVbos[vboIdx]);
    size_t needBytes = verts.size() * sizeof(UIVertex);
    if (needBytes > mVboCaps[vboIdx]) {
        mVboCaps[vboIdx] = needBytes + needBytes / 4 + 4096;
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)mVboCaps[vboIdx], nullptr, GL_STREAM_DRAW);
    }
    glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)needBytes, verts.data());

    unsigned int boundTex = 0;
    for (const auto& b : mBatches) {
        if (b.vertCount == 0) continue;
        unsigned int tex = b.tex ? b.tex : mFontTex;
        if (tex != boundTex) {
            glBindTexture(GL_TEXTURE_2D, tex);
            boundTex = tex;
        }
        if (mTevBlackLoc >= 0) {
            glUniform3f(mTevBlackLoc, b.br, b.bg, b.bb);
        }
        glDrawArrays(GL_TRIANGLES, (GLint)b.startVert, (GLsizei)b.vertCount);
    }

    glBindVertexArray(0);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

}  // namespace mobile_ui
