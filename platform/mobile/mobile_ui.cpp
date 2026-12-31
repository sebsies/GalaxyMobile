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
#include "author_avatar.h"
#include "port/port.h"
#include "mobile_haptics.h"
#include "mobile_perf.h"

extern "C" int port_has_controller(void);
extern "C" int port_get_window_left_px(void);
extern "C" int port_get_window_width_px(void);
extern "C" void port_game_get_storybook_state(int* outActive, int* outWaitingForTap, float* outNormX, float* outNormY);
extern "C" void port_skip_set_touch_held(int held);
extern "C" void port_skip_set_suppress_a(int suppress);
extern "C" int port_skip_get_context(void);
extern "C" void port_updater_init(void);
extern "C" void port_updater_check(void);
extern "C" void port_updater_download(void);
extern "C" void port_updater_cancel(void);
extern "C" void port_updater_install(void);
extern "C" void port_updater_get_status(int* outState, int* outPercent, int* outRemoteCode,
                                        char* outVer, int verSz,
                                        long long* outDone, long long* outTotal,
                                        char* outMsg, int msgSz,
                                        char* outChangelog, int logSz);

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
    HIT_TOGGLE_POINTER_PASSTHROUGH,
    HIT_STEP_HUD_SPREAD,
    HIT_STEP_FONT_SCALE,
    HIT_SLIDER_SENSITIVITY,
    HIT_SEG_ASPECT_MODE,
    HIT_TOGGLE_CAMERA_CUTOUT,
    HIT_SEG_RESOLUTION,
    HIT_TOGGLE_HD_UI,
    HIT_TOGGLE_WII_STRAP,
    HIT_TOGGLE_FPS_COUNTER,
    HIT_TOGGLE_FPS_SHOW_FPS,
    HIT_TOGGLE_FPS_CPU_USAGE,
    HIT_TOGGLE_FPS_GPU_USAGE,
    HIT_TOGGLE_FPS_CPU_TEMP,
    HIT_TOGGLE_FPS_GPU_TEMP,
    HIT_TOGGLE_FPS_BATT_TEMP,
    HIT_TOGGLE_FPS_BATT_PCT,
    HIT_SEG_FPS_TEMP_UNIT,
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
    HIT_GAME_RETURN_ASTRO,
    HIT_OPEN_PAD_MAP,
    HIT_PAD_BACK,
    HIT_PAD_BIND_SLOT,
    HIT_PAD_CANCEL_BIND,
    HIT_PAD_CLEAR_BIND,
    HIT_PAD_PRESET,
    HIT_PAD_RESET,
    HIT_SEG_PAD_STICK_SWAP,
    HIT_SEG_PAD_RS_MODE,
    HIT_TOGGLE_PAD_INV_RX,
    HIT_TOGGLE_PAD_INV_RY,
    HIT_SLIDER_PAD_L_DZ,
    HIT_SLIDER_PAD_R_DZ,
    HIT_SLIDER_PAD_TRIG,
    HIT_VIB_SELECT,
    HIT_VIB_TEST,
    HIT_OPEN_URL,
    HIT_UPDATE_CHECK,
    HIT_UPDATE_DOWNLOAD,
    HIT_UPDATE_CANCEL,
    HIT_UPDATE_INSTALL,
    HIT_OPEN_SETUP,
    HIT_SETUP_START,
    HIT_SETUP_PREV,
    HIT_SETUP_NEXT,
    HIT_SETUP_SKIP,
    HIT_SETUP_FINISH,
    HIT_SETUP_GOTO,
    HIT_SETUP_ASPECT,
    HIT_SETUP_RES,
    HIT_SETUP_CUTOUT,
    HIT_SETUP_LANG,
    HIT_SETUP_CONTROLS,
    HIT_SETUP_PASSTHROUGH,
    HIT_SETUP_GYRO,
    HIT_SETUP_HAPTICS,
    HIT_SETUP_FPS,
    HIT_SETUP_GRANT_STORAGE,
    HIT_SETUP_OPEN_INSTALLER,
    HIT_SETUP_RESCAN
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
    } else if (mode > 12.5 && mode < 13.5) {
        // Mode 13: Exact NW4R/GX 2-stage button/frame/window TEV combiner (pausemenu.brlyt):
        //   tev[0]: mix(uTevBlack, vColor.rgb, t.r), alpha = t.a * vColor.a
        //   tev[1]: clamp(tev0 * vertMulScale2, 0.0, 1.0)
        //   vertMulScale2 is interpolated per-vertex in vParams.yzw (reproducing the iconic
        //   glossy white top reflection, icy blue mid sheen, neon cyan rim & dark bottom bevel!).
        vec4 t = texture(uFontTex, vUv);
        float a = t.a * vColor.a;
        if (a <= 0.002) discard;
        vec3 tev0 = mix(uTevBlack, vColor.rgb, t.r);
        vec3 col = clamp(tev0 * vParams.yzw, 0.0, 1.0);
        FragColor = vec4(col, a);
        return;
    } else if (mode > 13.5 && mode < 14.5) {
        // Mode 14: Procedural Wii-style Finger Tap Hand SDF (no image generator!)
        // vUv in [-1..1], y down. param: 0 = glossy white fill + crease shading,
        // 1 = Wii sky-blue outline pass, 2 = soft drop shadow pass.
        vec2 p = vUv;
        // Capsule distance helper inlined for GLSL ES 3.2 portability
        vec2 pa; float h;
        pa = p - vec2(-0.17, -0.66); h = clamp(dot(pa, vec2(0.0, 0.80)) / 0.64, 0.0, 1.0);
        float dIdx = length(pa - vec2(0.0, 0.80) * h) - 0.108;

        pa = p - vec2(0.065, -0.14); h = clamp(dot(pa, vec2(0.0, 0.30)) / 0.09, 0.0, 1.0);
        float dMid = length(pa - vec2(0.0, 0.30) * h) - 0.096;

        pa = p - vec2(0.275, -0.07); h = clamp(dot(pa, vec2(0.0, 0.28)) / 0.0784, 0.0, 1.0);
        float dRng = length(pa - vec2(0.0, 0.28) * h) - 0.090;

        pa = p - vec2(0.465, 0.03); h = clamp(dot(pa, vec2(0.0, 0.26)) / 0.0676, 0.0, 1.0);
        float dPnk = length(pa - vec2(0.0, 0.26) * h) - 0.078;

        pa = p - vec2(-0.52, 0.06); h = clamp(dot(pa, vec2(0.22, 0.34)) / 0.164, 0.0, 1.0);
        float dThm = length(pa - vec2(0.22, 0.34) * h) - 0.096;

        vec2 qp = p - vec2(0.11, 0.36);
        vec2 qd = abs(qp) - vec2(0.25, 0.12);
        float dPalm = length(max(qd, 0.0)) + min(max(qd.x, qd.y), 0.0) - 0.19;

        // Polynomial smooth union (k = 0.055) for organic gloved-hand silhouette
        float k = 0.055;
        float d = dPalm;
        float hm;
        hm = clamp(0.5 + 0.5 * (dIdx - d) / k, 0.0, 1.0); d = mix(dIdx, d, hm) - k * hm * (1.0 - hm);
        hm = clamp(0.5 + 0.5 * (dMid - d) / k, 0.0, 1.0); d = mix(dMid, d, hm) - k * hm * (1.0 - hm);
        hm = clamp(0.5 + 0.5 * (dRng - d) / k, 0.0, 1.0); d = mix(dRng, d, hm) - k * hm * (1.0 - hm);
        hm = clamp(0.5 + 0.5 * (dPnk - d) / k, 0.0, 1.0); d = mix(dPnk, d, hm) - k * hm * (1.0 - hm);
        k = 0.075;
        hm = clamp(0.5 + 0.5 * (dThm - d) / k, 0.0, 1.0); d = mix(dThm, d, hm) - k * hm * (1.0 - hm);

        float fw = fwidth(d);
        if (fw < 0.002) fw = 0.008;
        if (param > 1.5) {
            float a = smoothstep(0.08, -0.06, d) * vColor.a;
            if (a <= 0.002) discard;
            FragColor = vec4(vColor.rgb, a);
            return;
        } else if (param > 0.5) {
            float a = smoothstep(0.078, 0.078 - fw * 1.4, d) * vColor.a;
            if (a <= 0.002) discard;
            FragColor = vec4(vColor.rgb, a);
            return;
        } else {
            float a = smoothstep(0.0, -fw * 1.4, d) * vColor.a;
            if (a <= 0.002) discard;
            // Subtle glossy top sheen + delicate cool bottom tint + curled-finger crease lines
            float gradY = clamp((p.y + 0.72) / 1.38, 0.0, 1.0);
            vec3 baseCol = mix(vec3(1.0, 1.0, 1.0), vec3(0.84, 0.94, 1.0), gradY * 0.75);
            // Soft crease lines separating the curled knuckles
            float c1 = (1.0 - smoothstep(0.0, 0.022, abs(p.x - (-0.048)))) * smoothstep(-0.14, -0.04, p.y) * smoothstep(0.24, 0.14, p.y);
            float c2 = (1.0 - smoothstep(0.0, 0.020, abs(p.x - 0.172))) * smoothstep(-0.08, 0.02, p.y) * smoothstep(0.24, 0.14, p.y);
            float c3 = (1.0 - smoothstep(0.0, 0.018, abs(p.x - 0.372))) * smoothstep(0.02, 0.10, p.y) * smoothstep(0.26, 0.17, p.y);
            float crease = max(c1, max(c2, c3));
            vec3 col = mix(baseCol, vec3(0.56, 0.79, 0.96), crease * 0.75) * vColor.rgb;
            FragColor = vec4(col, a);
            return;
        }
    } else if (mode > 14.5 && mode < 15.5) {
        // Mode 15: Super Mario Galaxy / Wii glossy acrylic dome button (vUv in -1..1, y down)
        // param: 0 = cosmic glass button tinted by vColor, 1 = pressed glowing flip dome,
        //        2 = pearl-white Wii Nunchuk/Wiimote acrylic cap (tinted softly by vColor).
        float d = length(vUv);
        float fw = fwidth(d);
        if (fw < 0.002) fw = 0.008;
        float disc = smoothstep(1.0, 1.0 - fw * 1.4, d);
        if (disc <= 0.002) discard;

        vec2 p = vUv;
        float y01 = clamp((p.y + 1.0) * 0.5, 0.0, 1.0);
        // Spherical dome edge bevel (subtle darkening toward rim, brighter core)
        float bevel = smoothstep(1.0, 0.58, d);
        // Signature curved Wii top glass reflection crescent (pausemenu.brlyt PicShine)
        vec2 hp = vec2(p.x * 1.08, (p.y + 0.42) * 1.85);
        float hd = length(hp);
        float glossMask = smoothstep(0.82, 0.34, hd) * smoothstep(0.06, -0.22, p.y) * smoothstep(0.96, 0.72, d);
        // Soft bottom caustic / inner rim bounce glow
        vec2 bp = vec2(p.x * 0.92, (p.y - 0.68) * 1.75);
        float bounce = smoothstep(0.88, 0.15, length(bp)) * smoothstep(0.98, 0.74, d);

        vec3 col;
        float outA = vColor.a * disc;
        if (param > 1.5) {
            // Pearl-white Wii acrylic cap (joystick puck & '+' button)
            vec3 topPearl = vec3(1.0, 1.0, 1.0);
            vec3 botIce = mix(vec3(0.74, 0.88, 1.0), vColor.rgb, 0.25);
            col = mix(topPearl, botIce, smoothstep(0.08, 0.92, y01));
            col = mix(col * 0.82, col, bevel);
            col = mix(col, vec3(1.0), glossMask * 0.65);
            col = mix(col, mix(vec3(1.0), vColor.rgb, 0.45), bounce * 0.38);
        } else if (param > 0.5) {
            // Pressed glowing Wii flip (bright bottom radiance + icy white highlight!)
            vec3 topCol = mix(vColor.rgb * 0.68, vec3(1.0), 0.18);
            vec3 botCol = mix(vColor.rgb, vec3(0.92, 0.99, 1.0), 0.42);
            col = mix(topCol, botCol, smoothstep(0.0, 0.85, y01));
            col = mix(col, vec3(1.0), glossMask * 0.52);
            col = mix(col, vec3(1.0), bounce * 0.45);
        } else {
            // Idle cosmic-glass dome: deep space-blue/accent core + bright accent bounce & glass arc
            vec3 deepCore = mix(vec3(0.04, 0.10, 0.22), vColor.rgb * 0.52, 0.48);
            vec3 midTint  = mix(vec3(0.07, 0.18, 0.34), vColor.rgb * 0.80, 0.58);
            col = mix(midTint, deepCore, smoothstep(0.05, 0.72, y01));
            col = mix(col, mix(vColor.rgb, vec3(0.88, 0.97, 1.0), 0.35), bounce * 0.55);
            col = mix(col, vec3(1.0), glossMask * 0.46);
            // Subtle crisp inner glass bevel near perimeter
            float rimShade = smoothstep(0.76, 0.98, d);
            col = mix(col, mix(vColor.rgb, vec3(1.0), 0.45), rimShade * 0.36);
        }
        FragColor = vec4(clamp(col, 0.0, 1.0), outA);
        return;
    } else if (mode > 15.5 && mode < 16.5) {
        // Mode 16: Seamless Wii Remote '+' Cross SDF (zero double-alpha overlap!)
        // vUv in [-1..1], y down. param: 0 = glossy pearl-ice fill, 1 = Wii sky-blue rim pass, 2 = soft shadow pass.
        vec2 p = abs(vUv);
        vec2 qH = p - vec2(0.76, 0.24);
        vec2 qV = p - vec2(0.24, 0.76);
        float dH = length(max(qH, 0.0)) + min(max(qH.x, qH.y), 0.0) - 0.11;
        float dV = length(max(qV, 0.0)) + min(max(qV.x, qV.y), 0.0) - 0.11;
        float d = min(dH, dV);
        float fw = fwidth(d);
        if (fw < 0.002) fw = 0.008;
        if (param > 1.5) {
            float a = smoothstep(0.06, -0.06, d) * vColor.a;
            if (a <= 0.002) discard;
            FragColor = vec4(vColor.rgb, a);
            return;
        } else if (param > 0.5) {
            float a = smoothstep(0.055, 0.055 - fw * 1.4, d) * vColor.a;
            if (a <= 0.002) discard;
            FragColor = vec4(vColor.rgb, a);
            return;
        } else {
            float a = smoothstep(0.0, -fw * 1.4, d) * vColor.a;
            if (a <= 0.002) discard;
            float y01 = clamp((vUv.y + 0.87) / 1.74, 0.0, 1.0);
            vec3 fillCol = mix(vec3(1.0, 1.0, 1.0), vec3(0.78, 0.91, 1.0), y01) * vColor.rgb;
            float gloss = smoothstep(0.22, -0.45, vUv.y) * smoothstep(-0.88, -0.58, vUv.y) * 0.22;
            FragColor = vec4(clamp(fillCol + gloss, 0.0, 1.0), a);
            return;
        }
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

static const char* kPadActionIds[kPadActionCount] = {
    "jump", "shoot", "spin", "spin_alt", "crouch",
    "center_cam", "first_person", "cam_left", "cam_right",
    "pause", "map", "recenter_ptr", "open_settings"
};

static const char* kPadActionLabels[kPadActionCount] = {
    "Jump / Confirm (A)",
    "Star Bit / Cancel (B)",
    "Spin / Shake",
    "Spin (Alt)",
    "Crouch / Pound (Z)",
    "Center Camera (C)",
    "First-Person View",
    "Camera Left",
    "Camera Right",
    "Pause (+)",
    "Star Map (-)",
    "Recenter Pointer",
    "Open Settings"
};

const char* padActionName(int action) {
    if (action >= 0 && action < kPadActionCount) return kPadActionLabels[action];
    return "Action";
}

void padBindName(int32_t code, char* out, size_t outSz) {
    if (!out || outSz == 0) return;
    if (code == PAD_BIND_NONE) { snprintf(out, outSz, "None"); return; }
    switch (code) {
    case PAD_BIND_HAT_LEFT:  snprintf(out, outSz, "D-Left"); return;
    case PAD_BIND_HAT_RIGHT: snprintf(out, outSz, "D-Right"); return;
    case PAD_BIND_HAT_UP:    snprintf(out, outSz, "D-Up"); return;
    case PAD_BIND_HAT_DOWN:  snprintf(out, outSz, "D-Down"); return;
    case PAD_BIND_L2_ANALOG: snprintf(out, outSz, "L2 / LT"); return;
    case PAD_BIND_R2_ANALOG: snprintf(out, outSz, "R2 / RT"); return;
    case PAD_BIND_LS_LEFT:   snprintf(out, outSz, "LS-Left"); return;
    case PAD_BIND_LS_RIGHT:  snprintf(out, outSz, "LS-Right"); return;
    case PAD_BIND_LS_UP:     snprintf(out, outSz, "LS-Up"); return;
    case PAD_BIND_LS_DOWN:   snprintf(out, outSz, "LS-Down"); return;
    case PAD_BIND_RS_LEFT:   snprintf(out, outSz, "RS-Left"); return;
    case PAD_BIND_RS_RIGHT:  snprintf(out, outSz, "RS-Right"); return;
    case PAD_BIND_RS_UP:     snprintf(out, outSz, "RS-Up"); return;
    case PAD_BIND_RS_DOWN:   snprintf(out, outSz, "RS-Down"); return;
    case AKEYCODE_BUTTON_A:      snprintf(out, outSz, "A"); return;
    case AKEYCODE_BUTTON_B:      snprintf(out, outSz, "B"); return;
    case AKEYCODE_BUTTON_C:      snprintf(out, outSz, "C"); return;
    case AKEYCODE_BUTTON_X:      snprintf(out, outSz, "X"); return;
    case AKEYCODE_BUTTON_Y:      snprintf(out, outSz, "Y"); return;
    case AKEYCODE_BUTTON_Z:      snprintf(out, outSz, "Z"); return;
    case AKEYCODE_BUTTON_L1:     snprintf(out, outSz, "L1 / LB"); return;
    case AKEYCODE_BUTTON_R1:     snprintf(out, outSz, "R1 / RB"); return;
    case AKEYCODE_BUTTON_L2:     snprintf(out, outSz, "L2 Btn"); return;
    case AKEYCODE_BUTTON_R2:     snprintf(out, outSz, "R2 Btn"); return;
    case AKEYCODE_BUTTON_THUMBL: snprintf(out, outSz, "L3"); return;
    case AKEYCODE_BUTTON_THUMBR: snprintf(out, outSz, "R3"); return;
    case AKEYCODE_BUTTON_START:  snprintf(out, outSz, "Start"); return;
    case AKEYCODE_BUTTON_SELECT: snprintf(out, outSz, "Select"); return;
    case AKEYCODE_BUTTON_MODE:   snprintf(out, outSz, "Mode"); return;
    case AKEYCODE_MENU:          snprintf(out, outSz, "Menu"); return;
    case AKEYCODE_DPAD_UP:       snprintf(out, outSz, "Pad Up"); return;
    case AKEYCODE_DPAD_DOWN:     snprintf(out, outSz, "Pad Dn"); return;
    case AKEYCODE_DPAD_LEFT:     snprintf(out, outSz, "Pad L"); return;
    case AKEYCODE_DPAD_RIGHT:    snprintf(out, outSz, "Pad R"); return;
    case AKEYCODE_DPAD_CENTER:   snprintf(out, outSz, "Center"); return;
    case AKEYCODE_SPACE:         snprintf(out, outSz, "Space"); return;
    case AKEYCODE_ENTER:         snprintf(out, outSz, "Enter"); return;
    case AKEYCODE_TAB:           snprintf(out, outSz, "Tab"); return;
    case AKEYCODE_SHIFT_LEFT:    snprintf(out, outSz, "L-Shift"); return;
    case AKEYCODE_SHIFT_RIGHT:   snprintf(out, outSz, "R-Shift"); return;
    case AKEYCODE_CTRL_LEFT:     snprintf(out, outSz, "L-Ctrl"); return;
    case AKEYCODE_CTRL_RIGHT:    snprintf(out, outSz, "R-Ctrl"); return;
    case AKEYCODE_ALT_LEFT:      snprintf(out, outSz, "L-Alt"); return;
    case AKEYCODE_ALT_RIGHT:     snprintf(out, outSz, "R-Alt"); return;
    default: break;
    }
    if (code >= AKEYCODE_A && code <= AKEYCODE_Z) {
        snprintf(out, outSz, "Key %c", (char)('A' + (code - AKEYCODE_A)));
    } else if (code >= AKEYCODE_0 && code <= AKEYCODE_9) {
        snprintf(out, outSz, "Key %c", (char)('0' + (code - AKEYCODE_0)));
    } else if (code >= AKEYCODE_BUTTON_1 && code <= AKEYCODE_BUTTON_16) {
        snprintf(out, outSz, "Btn %d", (int)(1 + (code - AKEYCODE_BUTTON_1)));
    } else {
        snprintf(out, outSz, "Key %d", (int)code);
    }
}

void Settings::resetPadBindings(int preset) {
    for (int a = 0; a < kPadActionCount; a++) {
        padBindings[a][0] = PAD_BIND_NONE;
        padBindings[a][1] = PAD_BIND_NONE;
    }
    padBindings[PAD_ACT_FIRST_PERSON][0] = PAD_BIND_HAT_UP;
    padBindings[PAD_ACT_FIRST_PERSON][1] = AKEYCODE_DPAD_UP;
    padBindings[PAD_ACT_CAM_LEFT][0]     = PAD_BIND_HAT_LEFT;
    padBindings[PAD_ACT_CAM_LEFT][1]     = AKEYCODE_DPAD_LEFT;
    padBindings[PAD_ACT_CAM_RIGHT][0]    = PAD_BIND_HAT_RIGHT;
    padBindings[PAD_ACT_CAM_RIGHT][1]    = AKEYCODE_DPAD_RIGHT;
    padBindings[PAD_ACT_PAUSE][0]        = AKEYCODE_BUTTON_START;
    padBindings[PAD_ACT_PAUSE][1]        = AKEYCODE_MENU;
    padBindings[PAD_ACT_MAP][0]          = AKEYCODE_BUTTON_SELECT;
    padBindings[PAD_ACT_MAP][1]          = AKEYCODE_BUTTON_MODE;
    padBindings[PAD_ACT_RECENTER_PTR][0] = AKEYCODE_BUTTON_THUMBR;
    padBindings[PAD_ACT_OPEN_SETTINGS][0]= PAD_BIND_NONE;

    if (preset == 1) {
        // Nintendo (swaps A/B & X/Y so physical East/South/North match Nintendo layout)
        padBindings[PAD_ACT_JUMP][0]       = AKEYCODE_BUTTON_B;
        padBindings[PAD_ACT_JUMP][1]       = AKEYCODE_DPAD_CENTER;
        padBindings[PAD_ACT_SHOOT][0]      = AKEYCODE_BUTTON_A;
        padBindings[PAD_ACT_SPIN][0]       = AKEYCODE_BUTTON_Y;
        padBindings[PAD_ACT_SPIN][1]       = AKEYCODE_BUTTON_X;
        padBindings[PAD_ACT_SPIN_ALT][0]   = AKEYCODE_BUTTON_R1;
        padBindings[PAD_ACT_SPIN_ALT][1]   = PAD_BIND_R2_ANALOG;
        padBindings[PAD_ACT_CROUCH][0]     = AKEYCODE_BUTTON_L1;
        padBindings[PAD_ACT_CROUCH][1]     = PAD_BIND_L2_ANALOG;
        padBindings[PAD_ACT_CENTER_CAM][0] = AKEYCODE_BUTTON_THUMBL;
        padBindings[PAD_ACT_CENTER_CAM][1] = PAD_BIND_HAT_DOWN;
    } else if (preset == 2) {
        // Triggers (ergonomic shoulder-focused)
        padBindings[PAD_ACT_JUMP][0]         = AKEYCODE_BUTTON_A;
        padBindings[PAD_ACT_JUMP][1]         = AKEYCODE_DPAD_CENTER;
        padBindings[PAD_ACT_SHOOT][0]        = AKEYCODE_BUTTON_B;
        padBindings[PAD_ACT_SPIN][0]         = PAD_BIND_R2_ANALOG;
        padBindings[PAD_ACT_SPIN][1]         = AKEYCODE_BUTTON_R1;
        padBindings[PAD_ACT_SPIN_ALT][0]     = AKEYCODE_BUTTON_X;
        padBindings[PAD_ACT_CROUCH][0]       = PAD_BIND_L2_ANALOG;
        padBindings[PAD_ACT_CROUCH][1]       = AKEYCODE_BUTTON_L1;
        padBindings[PAD_ACT_CENTER_CAM][0]   = AKEYCODE_BUTTON_Y;
        padBindings[PAD_ACT_CENTER_CAM][1]   = PAD_BIND_HAT_DOWN;
        padBindings[PAD_ACT_FIRST_PERSON][0] = AKEYCODE_BUTTON_THUMBL;
        padBindings[PAD_ACT_FIRST_PERSON][1] = PAD_BIND_HAT_UP;
    } else {
        // Standard (matches classic GalaxyMobile default)
        padBindings[PAD_ACT_JUMP][0]       = AKEYCODE_BUTTON_A;
        padBindings[PAD_ACT_JUMP][1]       = AKEYCODE_DPAD_CENTER;
        padBindings[PAD_ACT_SHOOT][0]      = AKEYCODE_BUTTON_B;
        padBindings[PAD_ACT_SPIN][0]       = AKEYCODE_BUTTON_X;
        padBindings[PAD_ACT_SPIN][1]       = AKEYCODE_BUTTON_Y;
        padBindings[PAD_ACT_SPIN_ALT][0]   = AKEYCODE_BUTTON_R1;
        padBindings[PAD_ACT_SPIN_ALT][1]   = PAD_BIND_R2_ANALOG;
        padBindings[PAD_ACT_CROUCH][0]     = AKEYCODE_BUTTON_L1;
        padBindings[PAD_ACT_CROUCH][1]     = PAD_BIND_L2_ANALOG;
        padBindings[PAD_ACT_CENTER_CAM][0] = AKEYCODE_BUTTON_THUMBL;
        padBindings[PAD_ACT_CENTER_CAM][1] = PAD_BIND_HAT_DOWN;
    }
}

void Settings::load(const std::string& path) {
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return;
    bool sawAspectMode = false;
    bool sawRsMode = false;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (!strncmp(line, "vib_device_name=", 16)) {
            const char* valStr = line + 16;
            size_t len = strlen(valStr);
            while (len > 0 && (valStr[len - 1] == '\n' || valStr[len - 1] == '\r')) len--;
            if (len >= sizeof(vibDeviceName)) len = sizeof(vibDeviceName) - 1;
            memcpy(vibDeviceName, valStr, len);
            vibDeviceName[len] = '\0';
            continue;
        }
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
            else if (!strcmp(key, "btn_a_offset_x")) btnAOffsetX = val;
            else if (!strcmp(key, "btn_a_offset_y")) btnAOffsetY = val;
            else if (!strcmp(key, "btn_b_offset_x")) btnBOffsetX = val;
            else if (!strcmp(key, "btn_b_offset_y")) btnBOffsetY = val;
            else if (!strcmp(key, "btn_spin_offset_x")) btnSpinOffsetX = val;
            else if (!strcmp(key, "btn_spin_offset_y")) btnSpinOffsetY = val;
            else if (!strcmp(key, "btn_z_offset_x")) btnZOffsetX = val;
            else if (!strcmp(key, "btn_z_offset_y")) btnZOffsetY = val;
            else if (!strcmp(key, "btn_plus_offset_x")) btnPlusOffsetX = val;
            else if (!strcmp(key, "btn_plus_offset_y")) btnPlusOffsetY = val;
            else if (!strcmp(key, "hud_spread")) hudSpread = std::max(0.65f, std::min(1.35f, val));
            else if (!strcmp(key, "font_scale")) fontScale = std::max(0.75f, std::min(1.35f, val));
            else if (!strcmp(key, "show_dpad")) showDpad = (val > 0.5f);
            else if (!strcmp(key, "dpad_on_right")) dpadOnRight = (val > 0.5f);
            else if (!strcmp(key, "dpad_offset_x")) dpadOffsetX = val;
            else if (!strcmp(key, "dpad_offset_y")) dpadOffsetY = val;
            else if (!strcmp(key, "right_stick_pointer")) rightStickPointer = (val > 0.5f);
            else if (!strcmp(key, "right_stick_sensitivity")) rightStickSensitivity = std::max(0.50f, std::min(3.00f, val));
            else if (!strcmp(key, "pointer_passthrough_controls")) pointerPassthroughControls = (val > 0.5f);
            else if (!strcmp(key, "gyro_tilt")) gyroTilt = (val > 0.5f);
            else if (!strcmp(key, "pad_swap_sticks")) padSwapSticks = (val > 0.5f);
            else if (!strcmp(key, "pad_left_deadzone")) padLeftDeadzone = std::max(0.05f, std::min(0.45f, val));
            else if (!strcmp(key, "pad_right_deadzone")) padRightDeadzone = std::max(0.05f, std::min(0.45f, val));
            else if (!strcmp(key, "pad_trigger_threshold")) padTriggerThreshold = std::max(0.10f, std::min(0.85f, val));
            else if (!strcmp(key, "pad_right_stick_mode")) { padRightStickMode = std::max(0, std::min(2, (int)(val + 0.5f))); sawRsMode = true; }
            else if (!strcmp(key, "pad_invert_right_x")) padInvertRightX = (val > 0.5f);
            else if (!strcmp(key, "pad_invert_right_y")) padInvertRightY = (val > 0.5f);
            else if (!strncmp(key, "pad_bind_", 9)) {
                for (int a = 0; a < kPadActionCount; a++) {
                    char k0[64], k1[64];
                    snprintf(k0, sizeof(k0), "pad_bind_%s_0", kPadActionIds[a]);
                    snprintf(k1, sizeof(k1), "pad_bind_%s_1", kPadActionIds[a]);
                    if (!strcmp(key, k0)) { padBindings[a][0] = (int32_t)lroundf(val); break; }
                    if (!strcmp(key, k1)) { padBindings[a][1] = (int32_t)lroundf(val); break; }
                }
            }
            else if (!strcmp(key, "show_fps_counter")) showFpsCounter = (val > 0.5f);
            else if (!strcmp(key, "fps_show_fps")) fpsShowFps = (val > 0.5f);
            else if (!strcmp(key, "fps_show_cpu_usage")) fpsShowCpuUsage = (val > 0.5f);
            else if (!strcmp(key, "fps_show_gpu_usage")) fpsShowGpuUsage = (val > 0.5f);
            else if (!strcmp(key, "fps_show_cpu_temp")) fpsShowCpuTemp = (val > 0.5f);
            else if (!strcmp(key, "fps_show_gpu_temp")) fpsShowGpuTemp = (val > 0.5f);
            else if (!strcmp(key, "fps_show_batt_temp")) fpsShowBattTemp = (val > 0.5f);
            else if (!strcmp(key, "fps_show_batt_pct")) fpsShowBattPct = (val > 0.5f);
            else if (!strcmp(key, "fps_temp_fahrenheit")) fpsTempFahrenheit = (val > 0.5f);
            else if (!strcmp(key, "fps_offset_x")) fpsOffsetX = val;
            else if (!strcmp(key, "fps_offset_y")) fpsOffsetY = val;
            else if (!strcmp(key, "fps_scale")) fpsScale = std::max(0.60f, std::min(2.20f, val));
            else if (!strcmp(key, "fps_limit")) fpsLimit = std::max(30, std::min(60, (int)(val + 0.5f)));
            else if (!strcmp(key, "mod_skip_cutscenes")) modSkipCutscenes = (val > 0.5f);
            else if (!strcmp(key, "mod_infinite_health")) modInfiniteHealth = (val > 0.5f);
            else if (!strcmp(key, "mod_infinite_powerup")) modInfinitePowerup = (val > 0.5f);
            else if (!strcmp(key, "graphics_preset")) graphicsPreset = std::max(0, std::min(4, (int)(val + 0.5f)));
            else if (!strcmp(key, "hd_ui_textures")) hdUiTextures = (val > 0.5f);
            else if (!strcmp(key, "show_wii_strap_splash")) showWiiStrapSplash = (val > 0.5f);
            else if (!strcmp(key, "setup_completed")) setupCompleted = (val > 0.5f);
            else if (!strcmp(key, "mod_advanced_haptics")) modAdvancedHaptics = (val > 0.5f);
            else if (!strcmp(key, "vib_device_id")) vibDeviceId = (int)lroundf(val);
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
    if (!sawRsMode) {
        padRightStickMode = rightStickPointer ? 0 : 1;
    } else {
        rightStickPointer = (padRightStickMode == 0);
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
    fprintf(f, "btn_a_offset_x=%.1f\n", btnAOffsetX);
    fprintf(f, "btn_a_offset_y=%.1f\n", btnAOffsetY);
    fprintf(f, "btn_b_offset_x=%.1f\n", btnBOffsetX);
    fprintf(f, "btn_b_offset_y=%.1f\n", btnBOffsetY);
    fprintf(f, "btn_spin_offset_x=%.1f\n", btnSpinOffsetX);
    fprintf(f, "btn_spin_offset_y=%.1f\n", btnSpinOffsetY);
    fprintf(f, "btn_z_offset_x=%.1f\n", btnZOffsetX);
    fprintf(f, "btn_z_offset_y=%.1f\n", btnZOffsetY);
    fprintf(f, "btn_plus_offset_x=%.1f\n", btnPlusOffsetX);
    fprintf(f, "btn_plus_offset_y=%.1f\n", btnPlusOffsetY);
    fprintf(f, "hud_spread=%.2f\n", hudSpread);
    fprintf(f, "font_scale=%.2f\n", fontScale);
    fprintf(f, "show_dpad=%d\n", showDpad ? 1 : 0);
    fprintf(f, "dpad_on_right=%d\n", dpadOnRight ? 1 : 0);
    fprintf(f, "dpad_offset_x=%.1f\n", dpadOffsetX);
    fprintf(f, "dpad_offset_y=%.1f\n", dpadOffsetY);
    fprintf(f, "right_stick_pointer=%d\n", (padRightStickMode == 0) ? 1 : 0);
    fprintf(f, "right_stick_sensitivity=%.2f\n", rightStickSensitivity);
    fprintf(f, "pointer_passthrough_controls=%d\n", pointerPassthroughControls ? 1 : 0);
    fprintf(f, "gyro_tilt=%d\n", gyroTilt ? 1 : 0);
    fprintf(f, "pad_swap_sticks=%d\n", padSwapSticks ? 1 : 0);
    fprintf(f, "pad_left_deadzone=%.2f\n", padLeftDeadzone);
    fprintf(f, "pad_right_deadzone=%.2f\n", padRightDeadzone);
    fprintf(f, "pad_trigger_threshold=%.2f\n", padTriggerThreshold);
    fprintf(f, "pad_right_stick_mode=%d\n", padRightStickMode);
    fprintf(f, "pad_invert_right_x=%d\n", padInvertRightX ? 1 : 0);
    fprintf(f, "pad_invert_right_y=%d\n", padInvertRightY ? 1 : 0);
    for (int a = 0; a < kPadActionCount; a++) {
        fprintf(f, "pad_bind_%s_0=%d\n", kPadActionIds[a], (int)padBindings[a][0]);
        fprintf(f, "pad_bind_%s_1=%d\n", kPadActionIds[a], (int)padBindings[a][1]);
    }
    fprintf(f, "show_fps_counter=%d\n", showFpsCounter ? 1 : 0);
    fprintf(f, "fps_show_fps=%d\n", fpsShowFps ? 1 : 0);
    fprintf(f, "fps_show_cpu_usage=%d\n", fpsShowCpuUsage ? 1 : 0);
    fprintf(f, "fps_show_gpu_usage=%d\n", fpsShowGpuUsage ? 1 : 0);
    fprintf(f, "fps_show_cpu_temp=%d\n", fpsShowCpuTemp ? 1 : 0);
    fprintf(f, "fps_show_gpu_temp=%d\n", fpsShowGpuTemp ? 1 : 0);
    fprintf(f, "fps_show_batt_temp=%d\n", fpsShowBattTemp ? 1 : 0);
    fprintf(f, "fps_show_batt_pct=%d\n", fpsShowBattPct ? 1 : 0);
    fprintf(f, "fps_temp_fahrenheit=%d\n", fpsTempFahrenheit ? 1 : 0);
    fprintf(f, "fps_offset_x=%.1f\n", fpsOffsetX);
    fprintf(f, "fps_offset_y=%.1f\n", fpsOffsetY);
    fprintf(f, "fps_scale=%.2f\n", fpsScale);
    fprintf(f, "fps_limit=%d\n", fpsLimit);
    fprintf(f, "mod_skip_cutscenes=%d\n", modSkipCutscenes ? 1 : 0);
    fprintf(f, "mod_infinite_health=%d\n", modInfiniteHealth ? 1 : 0);
    fprintf(f, "mod_infinite_powerup=%d\n", modInfinitePowerup ? 1 : 0);
    fprintf(f, "graphics_preset=%d\n", graphicsPreset);
    fprintf(f, "hd_ui_textures=%d\n", hdUiTextures ? 1 : 0);
    fprintf(f, "show_wii_strap_splash=%d\n", showWiiStrapSplash ? 1 : 0);
    fprintf(f, "setup_completed=%d\n", setupCompleted ? 1 : 0);
    fprintf(f, "mod_advanced_haptics=%d\n", modAdvancedHaptics ? 1 : 0);
    fprintf(f, "vib_device_id=%d\n", vibDeviceId);
    fprintf(f, "vib_device_name=%s\n", vibDeviceName);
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
    mSwAnimWiiStrap = 0.0f;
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
    mSwAnimWiiStrap = mSettings.showWiiStrapSplash ? 1.0f : 0.0f;
    mSwAnimSkipCutscenes = mSettings.modSkipCutscenes ? 1.0f : 0.0f;
    mSwAnimInfiniteHp = mSettings.modInfiniteHealth ? 1.0f : 0.0f;
    mSwAnimInfinitePowerup = mSettings.modInfinitePowerup ? 1.0f : 0.0f;
    mSwAnimHaptics = mSettings.modAdvancedHaptics ? 1.0f : 0.0f;
    mSwAnimFlightEverywhere = mSettings.modFlightEverywhere ? 1.0f : 0.0f;
    mSwAnimFpsCounter = mSettings.showFpsCounter ? 1.0f : 0.0f;
    mSwAnimFpsShowFps = mSettings.fpsShowFps ? 1.0f : 0.0f;
    mSwAnimFpsCpuUsage = mSettings.fpsShowCpuUsage ? 1.0f : 0.0f;
    mSwAnimFpsGpuUsage = mSettings.fpsShowGpuUsage ? 1.0f : 0.0f;
    mSwAnimFpsCpuTemp = mSettings.fpsShowCpuTemp ? 1.0f : 0.0f;
    mSwAnimFpsGpuTemp = mSettings.fpsShowGpuTemp ? 1.0f : 0.0f;
    mSwAnimFpsBattTemp = mSettings.fpsShowBattTemp ? 1.0f : 0.0f;
    mSwAnimFpsBattPct = mSettings.fpsShowBattPct ? 1.0f : 0.0f;
    mSwAnimPointerPassthrough = mSettings.pointerPassthroughControls ? 1.0f : 0.0f;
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
    if (mIsLoading || mLoadingFade > 0.01f) {
        return true;
    }
    if (mSetupOpen || mSetupFade > 0.01f) {
        return true;
    }
    if (mSettingsOpen && mInstallerMode != 0) {
        return true;
    }
    if (mSettingsOpen && mSettingsTab == (mPlusEdition ? 5 : 3)) {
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
        switchActive(mSwAnimWiiStrap, mSettings.showWiiStrapSplash) ||
        switchActive(mSwAnimSkipCutscenes, mSettings.modSkipCutscenes) ||
        switchActive(mSwAnimInfiniteHp, mSettings.modInfiniteHealth) ||
        switchActive(mSwAnimInfinitePowerup, mSettings.modInfinitePowerup) ||
        switchActive(mSwAnimHaptics, mSettings.modAdvancedHaptics) ||
        switchActive(mSwAnimFlightEverywhere, mSettings.modFlightEverywhere) ||
        switchActive(mSwAnimFpsCounter, mSettings.showFpsCounter) ||
        switchActive(mSwAnimFpsShowFps, mSettings.fpsShowFps) ||
        switchActive(mSwAnimFpsCpuUsage, mSettings.fpsShowCpuUsage) ||
        switchActive(mSwAnimFpsGpuUsage, mSettings.fpsShowGpuUsage) ||
        switchActive(mSwAnimFpsCpuTemp, mSettings.fpsShowCpuTemp) ||
        switchActive(mSwAnimFpsGpuTemp, mSettings.fpsShowGpuTemp) ||
        switchActive(mSwAnimFpsBattTemp, mSettings.fpsShowBattTemp) ||
        switchActive(mSwAnimFpsBattPct, mSettings.fpsShowBattPct) ||
        switchActive(mSwAnimPointerPassthrough, mSettings.pointerPassthroughControls)) {
        return true;
    }
    {
        float sp = 0.0f;
        int sf = 0;
        unsigned sc = 0;
        port_skip_indicator(&sp, &sf, &sc);
        if (sp > 0.005f || sf != 0 || mSkipUiAlpha > 0.01f || mSkipBlackFade > 0.01f || mSkipCompletePop > 0.01f ||
            mSkipStarPop[0] > 0.01f || mSkipStarPop[1] > 0.01f || mSkipStarPop[2] > 0.01f ||
            mFpsPopAnim > 0.01f || mMonitorPopAnim > 0.01f ||
            (mSkipCompleteUntilNs != 0 && monotonicNowNs() < mSkipCompleteUntilNs)) {
            return true;
        }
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
    mPadMapOpen = false;
    mPadListenAction = -1;
    mPadListenSlot = -1;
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
    mobile_haptics::refreshDevices();
    mDirty = true;
}

void UIOverlay::openWarpView() {
    openSettings();
    if (mPlusEdition) {
        mWarpMenuOpen = true;
        mPadMapOpen = false;
        mPadListenAction = -1;
        mPadListenSlot = -1;
        mWarpScrollY = 0.0f;
        mWarpScrollTarget = 0.0f;
        mDirty = true;
    }
}

bool UIOverlay::handleBindCaptureKey(int32_t keyCode) {
    if (!isListeningForBind()) return false;
    if (keyCode == AKEYCODE_VOLUME_UP || keyCode == AKEYCODE_VOLUME_DOWN || keyCode == AKEYCODE_VOLUME_MUTE) {
        return false;
    }
    if (keyCode == AKEYCODE_BACK) {
        mPadListenAction = -1;
        mPadListenSlot = -1;
        port_play_ui_se(PORT_UI_SE_CANCEL);
        mDirty = true;
        return true;
    }
    mSettings.padBindings[mPadListenAction][mPadListenSlot] = keyCode;
    padBindName(keyCode, mPadLastInputLabel, sizeof(mPadLastInputLabel));
    mPadListenAction = -1;
    mPadListenSlot = -1;
    if (!mSavePath.empty()) mSettings.save(mSavePath);
    port_play_ui_se(PORT_UI_SE_DECIDE);
    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
    mDirty = true;
    return true;
}

bool UIOverlay::handleBindCaptureAxis(int32_t bindCode) {
    if (!isListeningForBind()) return false;
    if (bindCode == PAD_BIND_NONE) return false;
    if ((monotonicNowNs() - mPadListenStartNs) < 120000000LL) return true;
    mSettings.padBindings[mPadListenAction][mPadListenSlot] = bindCode;
    padBindName(bindCode, mPadLastInputLabel, sizeof(mPadLastInputLabel));
    mPadListenAction = -1;
    mPadListenSlot = -1;
    if (!mSavePath.empty()) mSettings.save(mSavePath);
    port_play_ui_se(PORT_UI_SE_DECIDE);
    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
    mDirty = true;
    return true;
}

void UIOverlay::notifyGamepadInputLabel(const char* label) {
    if (!mPadMapOpen || !label) return;
    if (strncmp(mPadLastInputLabel, label, sizeof(mPadLastInputLabel)) != 0) {
        snprintf(mPadLastInputLabel, sizeof(mPadLastInputLabel), "%s", label);
        mDirty = true;
    }
}

void UIOverlay::spawnSetupBurst(float x, float y, int count, bool gold) {
    if (mSetupRipples.size() < 12) {
        SetupRipple rp{};
        rp.x = x;
        rp.y = y;
        rp.age = 0.0f;
        rp.maxAge = 0.65f;
        if (gold || !mPlusEdition) {
            rp.r = 1.0f; rp.g = 0.87f; rp.b = 0.36f;
        } else {
            rp.r = 0.42f; rp.g = 0.90f; rp.b = 1.0f;
        }
        mSetupRipples.push_back(rp);
    }
    for (int i = 0; i < count && mSetupSparks.size() < 64; i++) {
        float ang = (float)i * (6.2831853f / (float)std::max(1, count)) + mSetupTime * 1.7f;
        float spd = 55.0f + (float)((i * 37) % 5) * 28.0f;
        SetupSpark sp{};
        sp.x = x;
        sp.y = y;
        sp.vx = cosf(ang) * spd;
        sp.vy = sinf(ang) * spd;
        sp.size = 5.5f + (float)(i % 3) * 2.5f;
        sp.rot = ang;
        sp.vrot = (i % 2 == 0) ? 2.6f : -2.6f;
        sp.age = 0.0f;
        sp.maxAge = 0.55f + (float)(i % 3) * 0.16f;
        if (gold || (i % 2 == 0 && !mPlusEdition)) {
            sp.r = 1.0f; sp.g = 0.92f; sp.b = 0.46f;
        } else if (mPlusEdition) {
            if (i % 3 == 0) { sp.r = 0.40f; sp.g = 0.92f; sp.b = 1.0f; }
            else if (i % 3 == 1) { sp.r = 0.96f; sp.g = 0.48f; sp.b = 0.78f; }
            else { sp.r = 0.72f; sp.g = 0.76f; sp.b = 1.0f; }
        } else {
            sp.r = 0.62f; sp.g = 0.88f; sp.b = 1.0f;
        }
        mSetupSparks.push_back(sp);
    }
}

void UIOverlay::gotoSetupStep(int step) {
    int clamped = std::max(0, std::min(3, step));
    if (clamped == mSetupStep) return;
    mSetupSlideDir = (clamped > mSetupStep) ? 1 : -1;
    mSetupStep = clamped;
    mSetupSlideAnim = 0.0f;
    mSetupStarPop[clamped] = 1.0f;
    if (clamped == 3) {
        mLastStatusProbeNs = 0;
        mLastCookerPollNs = 0;
    }
    mDirty = true;
}

void UIOverlay::openSetupWizard() {
    mSettingsOpen = false;
    mWarpMenuOpen = false;
    mPadMapOpen = false;
    mInstallerMode = 0;
    mReturnToSetupAfterInstaller = false;
    mSetupOpen = true;
    mSetupStep = 0;
    mSetupSlideDir = 1;
    mSetupSlideAnim = 0.0f;
    if (mSetupFade < 0.01f) mSetupFade = 1.0f;
    mSetupStarPop[0] = 1.0f;
    mSetupStarPop[1] = mSetupStarPop[2] = mSetupStarPop[3] = 0.0f;
    mSetupRipples.clear();
    mSetupSparks.clear();
    mLastStatusProbeNs = 0;
    mLastCookerPollNs = 0;
    mobile_haptics::refreshDevices();
    port_play_ui_se(PORT_UI_SE_OPEN);
    mDirty = true;
}

void UIOverlay::finishSetupWizard() {
    mSettings.setupCompleted = true;
    if (!mSavePath.empty()) {
        mSettings.save(mSavePath);
    }
    mReturnToSetupAfterInstaller = false;
    mSetupOpen = false;
    mSuppressTouchUntilUp = true;
    port_play_ui_se(PORT_UI_SE_WARP);
    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
    if (!port_has_game_data()) {
        openInstallerView(1);
        port_cooker_scan("game");
    }
    mDirty = true;
}

bool UIOverlay::handleBackButton() {
    if (mSetupOpen) {
        if (mSetupStep > 0) {
            gotoSetupStep(mSetupStep - 1);
            port_play_ui_se(PORT_UI_SE_CANCEL);
            mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
            return true;
        }
        if (mSettings.setupCompleted) {
            mSetupOpen = false;
            port_play_ui_se(PORT_UI_SE_CANCEL);
            mDirty = true;
            return true;
        }
        // First-time setup: swallow back button so the user doesn't accidentally exit
        return true;
    }
    if (mEditLayoutMode) {
        mEditLayoutMode = false;
        mDraggingCluster = 0;
        mDragPointerId = -1;
        mEditSavePressed = false;
        mEditResetPressed = false;
        if (!mSavePath.empty()) {
            mSettings.save(mSavePath);
        }
        port_play_ui_se(PORT_UI_SE_CANCEL);
        mDirty = true;
        return true;
    }
    if (mSettingsOpen) {
        if (mPadMapOpen) {
            if (mPadListenAction >= 0) {
                mPadListenAction = -1;
                mPadListenSlot = -1;
                port_play_ui_se(PORT_UI_SE_CANCEL);
                mDirty = true;
                return true;
            }
            mPadMapOpen = false;
            port_play_ui_se(PORT_UI_SE_CANCEL);
            mDirty = true;
            return true;
        }
        if (mWarpMenuOpen) {
            mWarpMenuOpen = false;
            port_play_ui_se(PORT_UI_SE_CANCEL);
            mDirty = true;
            return true;
        }
        if (mInstallerMode != 0) {
            if (mReturnToSetupAfterInstaller) {
                mReturnToSetupAfterInstaller = false;
                mInstallerMode = 0;
                mSettingsOpen = false;
                mSetupOpen = true;
                mSetupStep = 3;
                mSetupFade = 1.0f;
                mSetupSlideAnim = 1.0f;
                mLastStatusProbeNs = 0;
                mLastCookerPollNs = 0;
                port_play_ui_se(PORT_UI_SE_CANCEL);
                mDirty = true;
                return true;
            }
            mInstallerMode = 0;
            mDrawerScrollY = 0.0f;
            mDrawerScrollTarget = 0.0f;
            mLastStatusProbeNs = 0;
            port_play_ui_se(PORT_UI_SE_CANCEL);
            mDirty = true;
            return true;
        }
        closeSettings(true);
        return true;
    }
    return false;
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
    int sbActive = 0, sbWaitTap = 0;
    float sbX = 0.773f, sbY = 0.50f;
    port_game_get_storybook_state(&sbActive, &sbWaitTap, &sbX, &sbY);
    (void)sbWaitTap; (void)sbX; (void)sbY;
    bool inMenu = (hud.inMenuMode != 0 || hud.onTitleScreen != 0 || hud.pauseMenuSelecting != 0 || sbActive != 0);
    if (!inMenu) {
        port_skip_set_suppress_a(0);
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

    // Suppress controller/synthetic A hold-skip while storybook or synthetic menu tap pulse is active
    port_skip_set_suppress_a((sbActive != 0 || mMenuClickEndNs != 0) ? 1 : 0);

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

void UIOverlay::setPointer(float x, float y, float maxX) {
    float limitX = std::max(1.0f, maxX);
    mPointerX = std::max(-limitX, std::min(limitX, x));
    mPointerY = std::max(-1.0f, std::min(1.0f, y));
}

void UIOverlay::setFps(float fps) {
    mCurrentFps = std::max(0.0f, fps);
    int rounded = (int)lroundf(mCurrentFps);
    if (rounded != mDisplayedFps) {
        auto tier = [](int v) { return v >= 55 ? 2 : (v >= 35 ? 1 : (v >= 0 ? 0 : -1)); };
        if (mDisplayedFps >= 0 && (abs(rounded - mDisplayedFps) >= 3 || tier(rounded) != tier(mDisplayedFps))) {
            mFpsPopAnim = 1.0f;
        }
        mDisplayedFps = rounded;
        if (mSettings.showFpsCounter) {
            mDirty = true;
        }
    }
}

void UIOverlay::setLoadingState(bool loading) {
    if (mIsLoading != loading) {
        mIsLoading = loading;
        mDirty = true;
    }
    if (loading) {
        mDirty = true;
    }
}

namespace {
struct ControlCoords {
    float stickX, stickY, stickBaseR, stickMaxR;
    float aX, aY, aR;
    float bX, bY, bR;
    float spinX, spinY, spinR;
    float zX, zY, zR;
    float plusX, plusY, plusR;
    float dpadX, dpadY, dpadHitR;
};
static ControlCoords calcControlCoords(const Settings& s, float w, float h, float scale, float baseDpi) {
    ControlCoords c{};
    float cutoutInset = s.showCameraCutout ? 0.0f : (42.0f * baseDpi);
    float btnBaseX = w - 160.0f * scale - cutoutInset + s.buttonOffsetX;
    float btnBaseY = h - 160.0f * scale + s.buttonOffsetY;
    c.stickX = 175.0f * scale + cutoutInset + s.stickOffsetX;
    c.stickY = h - 175.0f * scale + s.stickOffsetY;
    c.stickBaseR = 95.0f * scale;
    c.stickMaxR = 100.0f * scale;
    c.aX = btnBaseX + s.btnAOffsetX;
    c.aY = btnBaseY + s.btnAOffsetY;
    c.aR = 54.0f * scale;
    c.bX = btnBaseX - 120.0f * scale + s.btnBOffsetX;
    c.bY = btnBaseY + 25.0f * scale + s.btnBOffsetY;
    c.bR = 45.0f * scale;
    c.spinX = btnBaseX + 35.0f * scale + s.btnSpinOffsetX;
    c.spinY = btnBaseY - 130.0f * scale + s.btnSpinOffsetY;
    c.spinR = 48.0f * scale;
    c.zX = btnBaseX - 90.0f * scale + s.btnZOffsetX;
    c.zY = btnBaseY - 105.0f * scale + s.btnZOffsetY;
    c.zR = 44.0f * scale;
    c.plusX = w - 70.0f * scale - cutoutInset + s.btnPlusOffsetX;
    c.plusY = 70.0f * scale + s.btnPlusOffsetY;
    c.plusR = 34.0f * scale;
    float baseDpadX = s.dpadOnRight ? (w - 380.0f * scale - cutoutInset) : (140.0f * scale + cutoutInset);
    float baseDpadY = s.dpadOnRight ? (h - 220.0f * scale) : (h - 390.0f * scale);
    c.dpadX = baseDpadX + s.dpadOffsetX;
    c.dpadY = baseDpadY + s.dpadOffsetY;
    c.dpadHitR = 86.0f * scale;
    return c;
}
struct MonitorLayout {
    enum Kind { PILL_FPS = 0, PILL_CPU, PILL_GPU, PILL_BAT };
    struct Pill {
        Kind kind;
        float x, y, w, h; // relative to cluster origin (0,0)
    };
    Pill pills[4];
    int count = 0;
    float totalW = 0.0f;
    float totalH = 0.0f;
    float pillH = 0.0f;
};

static MonitorLayout calcMonitorLayout(const Settings& s, float fs, float uiScale, float fpsScale,
                                       int screenW, bool hasSmg, const smg_ui::AssetPack& smg, float& outBaseW) {
    MonitorLayout m;
    auto measureRealTxt = [&](const char* str, float ts) -> float {
        if (!str || !*str) return 0.0f;
        if (hasSmg && smg.hasFont(smg_ui::FONT_MSG)) {
            return smg.font(smg_ui::FONT_MSG).measureText(str, ts * 44.0f);
        }
        const ui_font::Face& face = ui_font::kFaces[0];
        float adv = 0.0f;
        for (const char* p = str; *p; p++) {
            char ch = *p;
            if (ch >= 32 && ch < 127) adv += (face.glyphs[ch - 32].advance * 0.25f) * ts;
        }
        return adv;
    };
    auto measureRealNum = [&](const char* str, float digH, float fbTs) -> float {
        if (hasSmg && smg.hasFont(smg_ui::FONT_NUM)) {
            return smg.font(smg_ui::FONT_NUM).measureText(str, digH);
        }
        return measureRealTxt(str, fbTs);
    };

    bool wantCpu = s.fpsShowCpuUsage || s.fpsShowCpuTemp;
    bool wantGpu = s.fpsShowGpuUsage || s.fpsShowGpuTemp;
    bool wantBat = s.fpsShowBattPct || s.fpsShowBattTemp;
    bool wantFps = s.fpsShowFps || (!wantCpu && !wantGpu && !wantBat);

    float pillH = 28.0f * fs;
    float gapX = 5.5f * fs;
    float gapY = 5.0f * fs;
    m.pillH = pillH;

    float digH = 16.5f * fs;
    float fpsDigH = 17.5f * fs;
    float unitTs = 0.25f * fs;
    float lblTs = 0.25f * fs;
    float fbNumTs = 0.31f * fs;
    float sepGap = 11.0f * fs;
    const char* refTemp = s.fpsTempFahrenheit ? "199" : "99";
    const char* uLbl = s.fpsTempFahrenheit ? "F" : "C";

    auto calcFpsW = [&]() -> float {
        float minW = 84.0f * uiScale * fpsScale;
        float numW = std::max(measureRealNum("100", fpsDigH, 0.34f * fs), measureRealTxt("--", 0.34f * fs));
        float realW = 21.5f * fs + numW + 5.5f * fs + measureRealTxt("FPS", 0.26f * fs) + 10.5f * fs;
        return std::max(minW, realW);
    };
    auto calcChipW = [&](const char* lbl, bool hasUse, bool hasTemp) -> float {
        float w = 21.0f * fs + measureRealTxt(lbl, lblTs) + 6.0f * fs;
        if (hasUse) {
            float uW = std::max(measureRealNum("100", digH, fbNumTs), measureRealTxt("--", fbNumTs));
            w += uW + 1.5f * fs + measureRealTxt("%", unitTs);
        }
        if (hasUse && hasTemp) w += sepGap;
        if (hasTemp) {
            float tW = std::max(measureRealNum(refTemp, digH, fbNumTs), measureRealTxt("--", fbNumTs));
            w += tW + 1.5f * fs + measureRealTxt(uLbl, unitTs);
        }
        w += 11.5f * fs;
        return w;
    };
    auto calcBatW = [&](bool hasPct, bool hasTemp) -> float {
        // left pad + battery body (14.5*fs) + nub (2.2*fs) + gap (5.8*fs) = 33.5*fs
        float w = 33.5f * fs;
        if (hasPct) {
            float pW = std::max(measureRealNum("100", digH, fbNumTs), measureRealTxt("--", fbNumTs));
            w += pW + 1.5f * fs + measureRealTxt("%", unitTs);
        }
        if (hasPct && hasTemp) w += sepGap;
        if (hasTemp) {
            float tW = std::max(measureRealNum(refTemp, digH, fbNumTs), measureRealTxt("--", fbNumTs));
            w += tW + 1.5f * fs + measureRealTxt(uLbl, unitTs);
        }
        w += 11.5f * fs;
        return w;
    };

    float ws[4] = {};
    if (wantFps) { m.pills[m.count].kind = MonitorLayout::PILL_FPS; ws[m.count] = calcFpsW(); m.count++; }
    if (wantCpu) { m.pills[m.count].kind = MonitorLayout::PILL_CPU; ws[m.count] = calcChipW("CPU", s.fpsShowCpuUsage, s.fpsShowCpuTemp); m.count++; }
    if (wantGpu) { m.pills[m.count].kind = MonitorLayout::PILL_GPU; ws[m.count] = calcChipW("GPU", s.fpsShowGpuUsage, s.fpsShowGpuTemp); m.count++; }
    if (wantBat) { m.pills[m.count].kind = MonitorLayout::PILL_BAT; ws[m.count] = calcBatW(s.fpsShowBattPct, s.fpsShowBattTemp); m.count++; }

    // Wrap up to 2 pills per row, or earlier if the screen is narrow (e.g. 4:3)
    float maxRowW = std::max(120.0f * uiScale, (float)screenW - 24.0f * uiScale);
    float curX = 0.0f;
    int row = 0;
    int col = 0;
    float bestW = 0.0f;
    for (int i = 0; i < m.count; i++) {
        float nextX = (col > 0) ? (curX + gapX) : 0.0f;
        if (col > 0 && (col >= 2 || nextX + ws[i] > maxRowW)) {
            row++;
            col = 0;
            nextX = 0.0f;
        }
        m.pills[i].x = nextX;
        m.pills[i].y = row * (pillH + gapY);
        m.pills[i].w = ws[i];
        m.pills[i].h = pillH;
        curX = nextX + ws[i];
        bestW = std::max(bestW, curX);
        col++;
    }

    int rows = row + 1;
    m.totalW = bestW;
    m.totalH = rows * pillH + (rows - 1) * gapY;
    outBaseW = (fpsScale > 0.001f) ? (m.totalW / fpsScale) : m.totalW;
    return m;
}
static MonitorLayout calcMonitorLayoutCached(const Settings& s, float fs, float uiScale, float fpsScale,
                                             int screenW, bool hasSmg, smg_ui::AssetPack& smg, float& outBaseW) {
    struct CacheKey {
        int screenW;
        int flags;
        int fpsScalePct;
        int uiScaleX100;
        bool hasSmg;
        unsigned int perfVer;
        bool operator==(const CacheKey& o) const {
            return screenW == o.screenW && flags == o.flags && fpsScalePct == o.fpsScalePct &&
                   uiScaleX100 == o.uiScaleX100 && hasSmg == o.hasSmg && perfVer == o.perfVer;
        }
    };
    const mobile_perf::PerfStats ps = mobile_perf::getStats();
    int flags = (s.fpsShowFps ? 1 : 0) | (s.fpsShowCpuUsage ? 2 : 0) | (s.fpsShowGpuUsage ? 4 : 0) |
                (s.fpsShowCpuTemp ? 8 : 0) | (s.fpsShowGpuTemp ? 16 : 0) | (s.fpsShowBattTemp ? 32 : 0) |
                (s.fpsShowBattPct ? 64 : 0) | (s.fpsTempFahrenheit ? 128 : 0);
    CacheKey key{
        screenW, flags, (int)lroundf(fpsScale * 100.0f), (int)lroundf(uiScale * 100.0f), hasSmg, ps.version
    };
    static bool sValid = false;
    static CacheKey sKey{};
    static MonitorLayout sLayout{};
    static float sBaseW = 90.0f;
    if (!sValid || !(key == sKey)) {
        sLayout = calcMonitorLayout(s, fs, uiScale, fpsScale, screenW, hasSmg, smg, sBaseW);
        sKey = key;
        sValid = true;
    }
    outBaseW = sBaseW;
    return sLayout;
}
} // namespace

void UIOverlay::computeFpsRect(int screenW, int screenH, float& outX, float& outY, float& outW, float& outH, float& outBaseW) const {
    float w = (float)screenW;
    float h = (float)screenH;
    float uiScale = h / 650.0f;
    float fpsScale = std::max(0.60f, std::min(2.20f, mSettings.fpsScale));
    float fs = uiScale * fpsScale;

    smg_ui::AssetPack& smg = smg_ui::AssetPack::get();
    bool hasSmg = smg.ensureLoaded();
    MonitorLayout ml = calcMonitorLayoutCached(mSettings, fs, uiScale, fpsScale, screenW, hasSmg, smg, outBaseW);
    outW = ml.totalW;
    outH = ml.totalH;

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

    glGenTextures(1, &mAuthorAvatarTex);
    glBindTexture(GL_TEXTURE_2D, mAuthorAvatarTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kAuthorAvatarSize, kAuthorAvatarSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, kAuthorAvatarRGBA);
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
        mPointerFingerId = -1;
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

    // AMotionEvent_getX() is already in ANativeWindow / EGL surface pixel coordinates (0..screenW),
    // matching render()'s glViewport(0, 0, screenW, screenH) and the Settings UI hit-testing.
    // Subtracting (getRawX - getX - winLeft) shifted touches left whenever Android reported a
    // non-zero content view offset or mismatched raw/local coordinates.
    auto getTouchX = [&](size_t idx) -> float {
        return AMotionEvent_getX(event, idx);
    };

    // Handle Edit Layout Mode BEFORE menu/title screen touch routing so editing works
    // seamlessly even when launched from the Pause Menu or Title Screen!
    if (mEditLayoutMode) {
        float barW = std::min(w - 32.0f * uiScale, 460.0f * uiScale);
        float barH = 92.0f * uiScale;
        float barX0 = (w - barW) * 0.5f;
        float barY0 = 18.0f * uiScale;
        float btnW = 136.0f * uiScale;
        float btnH = 38.0f * uiScale;
        float btnGap = 18.0f * uiScale;
        float saveX0 = w * 0.5f - btnW - btnGap * 0.5f;
        float rstX0 = w * 0.5f + btnGap * 0.5f;
        float btnY0 = barY0 + barH - btnH - 12.0f * uiScale;
        float cutoutInset = mSettings.showCameraCutout ? 0.0f : (42.0f * baseDpi);

        auto findPointerIdx = [&](int32_t targetId) -> int {
            for (size_t i = 0; i < pointerCount; i++) {
                if (AMotionEvent_getPointerId(event, i) == targetId) return (int)i;
            }
            return -1;
        };

        if (action == AMOTION_EVENT_ACTION_DOWN || action == AMOTION_EVENT_ACTION_POINTER_DOWN) {
            float px = getTouchX(pointerIndex);
            float py = AMotionEvent_getY(event, pointerIndex);
            int32_t pid = AMotionEvent_getPointerId(event, pointerIndex);

            // Top bar Save button
            if (px >= saveX0 - 6.0f * uiScale && px <= saveX0 + btnW + 6.0f * uiScale &&
                py >= btnY0 - 6.0f * uiScale && py <= btnY0 + btnH + 6.0f * uiScale) {
                mEditSavePressed = true;
                mEditResetPressed = false;
                mDragPointerId = pid;
                mDraggingCluster = 6; // Save button press
                port_play_ui_se(PORT_UI_SE_TICK);
                mDirty = true;
                return true;
            }
            // Top bar Reset button
            if (px >= rstX0 - 6.0f * uiScale && px <= rstX0 + btnW + 6.0f * uiScale &&
                py >= btnY0 - 6.0f * uiScale && py <= btnY0 + btnH + 6.0f * uiScale) {
                mEditResetPressed = true;
                mEditSavePressed = false;
                mDragPointerId = pid;
                mDraggingCluster = 7; // Reset button press
                port_play_ui_se(PORT_UI_SE_TICK);
                mDirty = true;
                return true;
            }
            // Swallow taps elsewhere on the top bar card so they don't accidentally drag controls
            if (px >= barX0 && px <= barX0 + barW && py >= barY0 && py <= barY0 + barH) {
                mDirty = true;
                return true;
            }

            if (mSettings.showFpsCounter) {
                float fpsX, fpsY, fpsW, fpsH, fpsBaseW;
                computeFpsRect(screenW, screenH, fpsX, fpsY, fpsW, fpsH, fpsBaseW);
                float handleX = fpsX + fpsW + 2.0f * baseDpi;
                float handleY = fpsY + fpsH + 2.0f * baseDpi;
                float dHandle2 = (px - handleX) * (px - handleX) + (py - handleY) * (py - handleY);
                if (dHandle2 <= (30.0f * baseDpi) * (30.0f * baseDpi)) {
                    mDraggingCluster = 5; // FPS resize handle
                    mDragPointerId = pid;
                    mDragStartX = px;
                    mDragStartY = py;
                    mInitialFpsScale = mSettings.fpsScale;
                    mFpsBasePillW = fpsBaseW;
                    mDirty = true;
                    return true;
                }
                if (px >= fpsX - 16.0f * baseDpi && px <= fpsX + fpsW + 16.0f * baseDpi &&
                    py >= fpsY - 16.0f * baseDpi && py <= fpsY + fpsH + 16.0f * baseDpi) {
                    float fpsInset = mSettings.showCameraCutout ? 0.0f : (42.0f * baseDpi);
                    float baseX = 70.0f * baseDpi + fpsInset;
                    float baseY = 26.0f * baseDpi;
                    mDraggingCluster = 4; // FPS position
                    mDragPointerId = pid;
                    mDragStartX = px;
                    mDragStartY = py;
                    mInitialFpsOfsX = fpsX - baseX;
                    mInitialFpsOfsY = fpsY - baseY;
                    mDirty = true;
                    return true;
                }
            }

            if (mSettings.showControls && mDraggingCluster == 0) {
                ControlCoords cc = calcControlCoords(mSettings, w, h, scale, baseDpi);
                struct DragTarget { int id; float cx, cy, hr; float* ox; float* oy; };
                DragTarget targets[7] = {
                    { 12, cc.plusX, cc.plusY, cc.plusR * 1.45f, &mSettings.btnPlusOffsetX, &mSettings.btnPlusOffsetY },
                    {  8, cc.aX,    cc.aY,    cc.aR * 1.25f,    &mSettings.btnAOffsetX,    &mSettings.btnAOffsetY    },
                    {  9, cc.bX,    cc.bY,    cc.bR * 1.25f,    &mSettings.btnBOffsetX,    &mSettings.btnBOffsetY    },
                    { 10, cc.spinX, cc.spinY, cc.spinR * 1.25f, &mSettings.btnSpinOffsetX, &mSettings.btnSpinOffsetY },
                    { 11, cc.zX,    cc.zY,    cc.zR * 1.25f,    &mSettings.btnZOffsetX,    &mSettings.btnZOffsetY    },
                    {  3, cc.dpadX, cc.dpadY, 80.0f * scale,    &mSettings.dpadOffsetX,    &mSettings.dpadOffsetY    },
                    {  1, cc.stickX, cc.stickY, 120.0f * scale, &mSettings.stickOffsetX,   &mSettings.stickOffsetY   },
                };
                int bestIdx = -1;
                float bestD2 = 1e30f;
                for (int ti = 0; ti < 7; ti++) {
                    if (targets[ti].id == 3 && !mSettings.showDpad) continue;
                    float dx = px - targets[ti].cx;
                    float dy = py - targets[ti].cy;
                    float d2 = dx * dx + dy * dy;
                    if (d2 <= targets[ti].hr * targets[ti].hr && d2 < bestD2) {
                        bestD2 = d2;
                        bestIdx = ti;
                    }
                }
                if (bestIdx >= 0) {
                    mDraggingCluster = targets[bestIdx].id;
                    mDragPointerId = pid;
                    mDragStartX = px;
                    mDragStartY = py;
                    mInitialBtnOfsX = *targets[bestIdx].ox;
                    mInitialBtnOfsY = *targets[bestIdx].oy;
                }
            }
            mDirty = true;
            return true;
        } else if (action == AMOTION_EVENT_ACTION_MOVE && mDraggingCluster > 0) {
            int pIdx = (mDragPointerId >= 0) ? findPointerIdx(mDragPointerId) : 0;
            if (pIdx < 0) return true;
            float px = getTouchX((size_t)pIdx);
            float py = AMotionEvent_getY(event, (size_t)pIdx);
            if (mDraggingCluster == 1) {
                mSettings.stickOffsetX = mInitialBtnOfsX + (px - mDragStartX);
                mSettings.stickOffsetY = mInitialBtnOfsY + (py - mDragStartY);
            } else if (mDraggingCluster == 2) {
                mSettings.buttonOffsetX = mInitialBtnOfsX + (px - mDragStartX);
                mSettings.buttonOffsetY = mInitialBtnOfsY + (py - mDragStartY);
            } else if (mDraggingCluster == 3) {
                mSettings.dpadOffsetX = mInitialBtnOfsX + (px - mDragStartX);
                mSettings.dpadOffsetY = mInitialBtnOfsY + (py - mDragStartY);
            } else if (mDraggingCluster == 8) {
                mSettings.btnAOffsetX = mInitialBtnOfsX + (px - mDragStartX);
                mSettings.btnAOffsetY = mInitialBtnOfsY + (py - mDragStartY);
            } else if (mDraggingCluster == 9) {
                mSettings.btnBOffsetX = mInitialBtnOfsX + (px - mDragStartX);
                mSettings.btnBOffsetY = mInitialBtnOfsY + (py - mDragStartY);
            } else if (mDraggingCluster == 10) {
                mSettings.btnSpinOffsetX = mInitialBtnOfsX + (px - mDragStartX);
                mSettings.btnSpinOffsetY = mInitialBtnOfsY + (py - mDragStartY);
            } else if (mDraggingCluster == 11) {
                mSettings.btnZOffsetX = mInitialBtnOfsX + (px - mDragStartX);
                mSettings.btnZOffsetY = mInitialBtnOfsY + (py - mDragStartY);
            } else if (mDraggingCluster == 12) {
                mSettings.btnPlusOffsetX = mInitialBtnOfsX + (px - mDragStartX);
                mSettings.btnPlusOffsetY = mInitialBtnOfsY + (py - mDragStartY);
            } else if (mDraggingCluster == 4) {
                float fpsInset = mSettings.showCameraCutout ? 0.0f : (42.0f * baseDpi);
                float baseX = 70.0f * baseDpi + fpsInset;
                float baseY = 26.0f * baseDpi;
                float fpsX, fpsY, fpsW, fpsH, fpsBaseW;
                computeFpsRect(screenW, screenH, fpsX, fpsY, fpsW, fpsH, fpsBaseW);
                float minX = 6.0f * baseDpi;
                float minY = 6.0f * baseDpi;
                float maxX = std::max(minX, w - fpsW - 6.0f * baseDpi);
                float maxY = std::max(minY, h - fpsH - 6.0f * baseDpi);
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
        } else if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL ||
                   (action == AMOTION_EVENT_ACTION_POINTER_UP && AMotionEvent_getPointerId(event, pointerIndex) == mDragPointerId)) {
            int cluster = mDraggingCluster;
            float px = getTouchX(pointerIndex);
            float py = AMotionEvent_getY(event, pointerIndex);
            mDraggingCluster = 0;
            mDragPointerId = -1;
            mEditSavePressed = false;
            mEditResetPressed = false;
            if (action != AMOTION_EVENT_ACTION_CANCEL) {
                if (cluster == 6 &&
                    px >= saveX0 - 12.0f * uiScale && px <= saveX0 + btnW + 12.0f * uiScale &&
                    py >= btnY0 - 12.0f * uiScale && py <= btnY0 + btnH + 12.0f * uiScale) {
                    mEditLayoutMode = false;
                    mSuppressTouchUntilUp = true;
                    resetLiveTouchState();
                    if (!mSavePath.empty()) mSettings.save(mSavePath);
                    port_play_ui_se(PORT_UI_SE_DECIDE);
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                } else if (cluster == 7 &&
                           px >= rstX0 - 12.0f * uiScale && px <= rstX0 + btnW + 12.0f * uiScale &&
                           py >= btnY0 - 12.0f * uiScale && py <= btnY0 + btnH + 12.0f * uiScale) {
                    mSettings.stickOffsetX = 0.0f;
                    mSettings.stickOffsetY = 0.0f;
                    mSettings.buttonOffsetX = 0.0f;
                    mSettings.buttonOffsetY = 0.0f;
                    mSettings.btnAOffsetX = 0.0f;
                    mSettings.btnAOffsetY = 0.0f;
                    mSettings.btnBOffsetX = 0.0f;
                    mSettings.btnBOffsetY = 0.0f;
                    mSettings.btnSpinOffsetX = 0.0f;
                    mSettings.btnSpinOffsetY = 0.0f;
                    mSettings.btnZOffsetX = 0.0f;
                    mSettings.btnZOffsetY = 0.0f;
                    mSettings.btnPlusOffsetX = 0.0f;
                    mSettings.btnPlusOffsetY = 0.0f;
                    mSettings.dpadOffsetX = 0.0f;
                    mSettings.dpadOffsetY = 0.0f;
                    mSettings.fpsOffsetX = 0.0f;
                    mSettings.fpsOffsetY = 0.0f;
                    mSettings.fpsScale = 1.0f;
                    if (!mSavePath.empty()) mSettings.save(mSavePath);
                    port_play_ui_se(PORT_UI_SE_CANCEL);
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                } else if ((cluster >= 1 && cluster <= 5) || (cluster >= 8 && cluster <= 12)) {
                    if (!mSavePath.empty()) mSettings.save(mSavePath);
                }
            }
            mDirty = true;
            return true;
        }
        return true;
    }

    // ---------------------------------------------------------
    // First-Time Animated & Interactive Setup Wizard Touch Input
    // ---------------------------------------------------------
    if (mSetupOpen) {
        if (action == AMOTION_EVENT_ACTION_DOWN || action == AMOTION_EVENT_ACTION_POINTER_DOWN) {
            float px = getTouchX(pointerIndex);
            float py = AMotionEvent_getY(event, pointerIndex);
            bool hitBtn = false;
            for (int i = (int)mSetupHits.size() - 1; i >= 0; i--) {
                const UiHitbox& hb = mSetupHits[i];
                if (px >= hb.x0 && px <= hb.x1 && py >= hb.y0 && py <= hb.y1) {
                    hitBtn = true;
                    bool saveNow = false;
                    switch (hb.kind) {
                    case HIT_SETUP_START:
                        spawnSetupBurst(px, py, 14, true);
                        gotoSetupStep(1);
                        port_play_ui_se(PORT_UI_SE_DECIDE);
                        mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                        break;
                    case HIT_SETUP_PREV:
                        spawnSetupBurst(px, py, 6, false);
                        gotoSetupStep(mSetupStep - 1);
                        port_play_ui_se(PORT_UI_SE_CANCEL);
                        mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                        break;
                    case HIT_SETUP_NEXT:
                        spawnSetupBurst(px, py, 10, true);
                        gotoSetupStep(mSetupStep + 1);
                        port_play_ui_se(PORT_UI_SE_DECIDE);
                        mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                        break;
                    case HIT_SETUP_GOTO:
                        spawnSetupBurst(px, py, 8, hb.arg0 >= mSetupStep);
                        gotoSetupStep(hb.arg0);
                        port_play_ui_se(PORT_UI_SE_TAB);
                        mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                        break;
                    case HIT_SETUP_SKIP:
                        spawnSetupBurst(px, py, 10, false);
                        if (mCachedHasData) {
                            finishSetupWizard();
                        } else {
                            gotoSetupStep(3);
                            port_play_ui_se(PORT_UI_SE_TAB);
                            mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                        }
                        break;
                    case HIT_SETUP_FINISH:
                        spawnSetupBurst(px, py, 20, true);
                        finishSetupWizard();
                        break;
                    case HIT_SETUP_ASPECT:
                        mSettings.aspectMode = std::max(0, std::min(2, hb.arg0));
                        mSettings.fullscreen = (mSettings.aspectMode == 2);
                        spawnSetupBurst(px, py, 6, false);
                        port_play_ui_se(PORT_UI_SE_TICK);
                        mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                        saveNow = true;
                        break;
                    case HIT_SETUP_RES:
                        mSettings.graphicsPreset = std::max(0, std::min(4, hb.arg0));
                        spawnSetupBurst(px, py, 6, false);
                        port_play_ui_se(PORT_UI_SE_TICK);
                        mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                        saveNow = true;
                        break;
                    case HIT_SETUP_CUTOUT:
                        mSettings.showCameraCutout = !mSettings.showCameraCutout;
                        port_set_camera_cutout(mSettings.showCameraCutout ? 1 : 0);
                        spawnSetupBurst(px, py, 5, false);
                        port_play_ui_se(PORT_UI_SE_TICK);
                        mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                        saveNow = true;
                        break;
                    case HIT_SETUP_LANG: {
                        int delta = (hb.arg0 < 0) ? -1 : 1;
                        mSettings.languageIndex = (mSettings.languageIndex + delta + 7) % 7;
                        port_set_game_language(mSettings.languageIndex);
                        spawnSetupBurst(px, py, 6, false);
                        port_play_ui_se(PORT_UI_SE_TICK);
                        mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                        saveNow = true;
                        break;
                    }
                    case HIT_SETUP_CONTROLS:
                        mSettings.showControls = !mSettings.showControls;
                        spawnSetupBurst(px, py, 5, false);
                        port_play_ui_se(PORT_UI_SE_TICK);
                        mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                        saveNow = true;
                        break;
                    case HIT_SETUP_PASSTHROUGH:
                        mSettings.pointerPassthroughControls = !mSettings.pointerPassthroughControls;
                        spawnSetupBurst(px, py, 5, false);
                        port_play_ui_se(PORT_UI_SE_TICK);
                        mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                        saveNow = true;
                        break;
                    case HIT_SETUP_GYRO:
                        mSettings.gyroTilt = (hb.arg0 != 0);
                        spawnSetupBurst(px, py, 5, false);
                        port_play_ui_se(PORT_UI_SE_TICK);
                        mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                        saveNow = true;
                        break;
                    case HIT_SETUP_HAPTICS:
                        mSettings.modAdvancedHaptics = !mSettings.modAdvancedHaptics;
                        spawnSetupBurst(px, py, 7, true);
                        port_play_ui_se(PORT_UI_SE_TICK);
                        if (mSettings.modAdvancedHaptics) mobile_haptics::triggerTest();
                        else mobile_haptics::cancel();
                        saveNow = true;
                        break;
                    case HIT_SETUP_FPS:
                        mSettings.showFpsCounter = !mSettings.showFpsCounter;
                        spawnSetupBurst(px, py, 5, false);
                        port_play_ui_se(PORT_UI_SE_TICK);
                        mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                        saveNow = true;
                        break;
                    case HIT_SETUP_GRANT_STORAGE:
                        spawnSetupBurst(px, py, 8, false);
                        port_cooker_pick("grant_storage");
                        mLastCookerPollNs = 0;
                        port_play_ui_se(PORT_UI_SE_DECIDE);
                        mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                        break;
                    case HIT_SETUP_OPEN_INSTALLER:
                        mSettings.setupCompleted = true;
                        if (!mSavePath.empty()) mSettings.save(mSavePath);
                        mReturnToSetupAfterInstaller = true;
                        mSetupOpen = false;
                        mSetupFade = 0.0f;
                        openInstallerView(1);
                        port_cooker_scan("game");
                        mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                        break;
                    case HIT_SETUP_RESCAN:
                        spawnSetupBurst(px, py, 8, false);
                        mLastStatusProbeNs = 0;
                        mLastCookerPollNs = 0;
                        port_cooker_scan("game");
                        port_play_ui_se(PORT_UI_SE_TICK);
                        mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                        break;
                    default: break;
                    }
                    if (saveNow && !mSavePath.empty()) {
                        mSettings.save(mSavePath);
                    }
                    break;
                }
            }
            if (!hitBtn) {
                // Interactive cosmic ripple + sparkle burst when tapping the starry sky or logo!
                spawnSetupBurst(px, py, 8, false);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
            }
            mDirty = true;
        }
        return true;
    }

    // Settings buttons belong strictly on Title Screen & Pause Menu (NEVER floating during active gameplay!)
    if (mSettingsOpen || mDrawerAnim >= 0.15f) {
        if (mSkipTouchHeld) {
            mSkipTouchHeld = false;
            port_skip_set_touch_held(0);
        }
    }
    if (!mSettingsOpen && mDrawerAnim < 0.15f) {
        PortGameHudInfo hud{};
        port_game_get_hud_info(&hud);
        int sbActive = 0, sbWaitTap = 0;
        float sbX = 0.773f, sbY = 0.50f;
        port_game_get_storybook_state(&sbActive, &sbWaitTap, &sbX, &sbY);
        (void)sbWaitTap; (void)sbX; (void)sbY;
        int64_t now = monotonicNowNs();
        float px = getTouchX(pointerIndex);
        float py = AMotionEvent_getY(event, pointerIndex);
        int32_t pid = AMotionEvent_getPointerId(event, pointerIndex);

        if (action == AMOTION_EVENT_ACTION_DOWN) {
            LOGI("TouchDown: loc=%.1f raw=%.1f winLeft=%d winW=%d screen=%dx%d ptr=%d,%d %dx%d sb=%d menu=%d",
                 AMotionEvent_getX(event, pointerIndex), AMotionEvent_getRawX(event, pointerIndex),
                 port_get_window_left_px(), port_get_window_width_px(), screenW, screenH, vpX, vpY, vpW, vpH,
                 sbActive, hud.inMenuMode);
        }

        float ptrMaxX = 1.0f;
        if (mSettings.aspectMode == 2 && screenH > 0) {
            float hudAspect = port_is_4x3_aspect() ? (4.0f / 3.0f) : (16.0f / 9.0f);
            float dispAspect = port_get_display_aspect();
            if (dispAspect > hudAspect + 0.01f) {
                ptrMaxX = dispAspect / hudAspect;
            }
        }

        auto mapToPointer = [&](float tx, float ty) {
            if (vpW > 0 && vpH > 0) {
                mPointerX = std::max(-ptrMaxX, std::min(ptrMaxX, ((tx - vpX) / (float)vpW) * 2.0f - 1.0f));
                mPointerY = std::max(-1.0f, std::min(1.0f, ((ty - vpY) / (float)vpH) * 2.0f - 1.0f));
            }
        };

        auto scheduleMenuPulse = [&](uint32_t mask, int64_t dwellNs, int64_t holdNs) {
            mMenuClickMask = mask;
            mMenuClickStartNs = now + dwellNs;
            mMenuClickEndNs = mMenuClickStartNs + holdNs;
            mDirty = true;
        };

        // Track whether any finger is held down anywhere on screen for 3-second hold-to-skip cutscenes.
        // Only update on explicit down/up/cancel transitions so ACTION_MOVE never resurrects a lifted tap.
        {
            int pCount = AMotionEvent_getPointerCount(event);
            bool anyDown = mSkipTouchHeld;
            if (action == AMOTION_EVENT_ACTION_DOWN || action == AMOTION_EVENT_ACTION_POINTER_DOWN) {
                anyDown = (pCount > 0);
            } else if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
                anyDown = false;
            } else if (action == AMOTION_EVENT_ACTION_POINTER_UP) {
                anyDown = (pCount > 1);
            }
            if (hud.onTitleScreen || hud.pauseMenuSelecting) {
                anyDown = false;
            }
            mSkipTouchHeld = anyDown;
            port_skip_set_touch_held(anyDown ? 1 : 0);
            port_skip_set_suppress_a((sbActive != 0 || mMenuClickEndNs != 0) ? 1 : 0);
        }

        // 0. Starting Storybook (PrologueDemo): quick tap turns page, hold past grace delay + 3s skips!
        if (sbActive != 0) {
            resetLiveTouchState();
            if (action == AMOTION_EVENT_ACTION_DOWN || action == AMOTION_EVENT_ACTION_POINTER_DOWN) {
                mSbTapDownNs = now;
            } else if (action == AMOTION_EVENT_ACTION_UP) {
                float sp = 0.0f;
                int sf = 0;
                unsigned sc = 0;
                port_skip_indicator(&sp, &sf, &sc);
                if (!sf && mSbTapDownNs > 0 && (now - mSbTapDownNs) < 450000000LL) {
                    scheduleMenuPulse(0x0800u, 0, 140000000LL);
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                }
                mSbTapDownNs = 0;
            } else if (action == AMOTION_EVENT_ACTION_CANCEL) {
                mSbTapDownNs = 0;
            }
            return true;
        }

        // 1. Title Screen: clean 4-layer Wii Settings pill (top-right) + tap anywhere else to start!
        if (hud.onTitleScreen) {
            resetLiveTouchState();
            float btnW = 148.0f * uiScale;
            float btnH = 44.0f * uiScale;
            float bx1 = w - 24.0f * uiScale;
            float bx0 = bx1 - btnW;
            float by0 = 20.0f * uiScale;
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

        // 2. Real Pause Menu: Settings (and Warp in Plus) are now REAL PauseMenu.arc LayoutActor buttons
        //    inside PauseMenu.cpp — route ALL touches directly to Nintendo's Star Pointer & tap-to-click!
        // 3. All other SMG interactive UI menus (File Select, Scenario Select, Yes/No, Galaxy Map, Picture Book, etc.):
        //    Already render Nintendo's real native BackButton.arc (including PictureBookCloseButton).
        if (hud.pauseMenuSelecting || hud.inMenuMode) {
            resetLiveTouchState();
            if (action == AMOTION_EVENT_ACTION_DOWN || action == AMOTION_EVENT_ACTION_POINTER_DOWN) {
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
                size_t moveIdx = pointerIndex;
                for (size_t i = 0; i < pointerCount; i++) {
                    if (AMotionEvent_getPointerId(event, i) == mMenuTouchPointerId) {
                        moveIdx = i;
                        break;
                    }
                }
                float mx = getTouchX(moveIdx);
                float my = AMotionEvent_getY(event, moveIdx);
                mapToPointer(mx, my);
                float dx = mx - mMenuTouchStartX, dy = my - mMenuTouchStartY;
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
                mBtnBackPressed = false;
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
        (void)tabW;
        (void)tabH;
        (void)tabY;
    } else if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
        mBtnCfgPressed = false;
        mBtnBackPressed = false;
        mBtnWarpPressed = false;
    }

    // (Old Edit Layout block moved above menu/title routing so it works everywhere!)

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
            } else if (sliderKind == HIT_SLIDER_PAD_L_DZ) {
                float newDz = std::max(0.05f, std::min(0.45f, roundf((0.05f + t * 0.40f) * 100.0f) * 0.01f));
                if (fabsf(newDz - mSettings.padLeftDeadzone) > 0.005f) {
                    mSettings.padLeftDeadzone = newDz;
                    if (((int)lroundf(newDz * 100.0f)) % 5 == 0) {
                        mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                        port_play_ui_se(PORT_UI_SE_TICK);
                    }
                }
            } else if (sliderKind == HIT_SLIDER_PAD_R_DZ) {
                float newDz = std::max(0.05f, std::min(0.45f, roundf((0.05f + t * 0.40f) * 100.0f) * 0.01f));
                if (fabsf(newDz - mSettings.padRightDeadzone) > 0.005f) {
                    mSettings.padRightDeadzone = newDz;
                    if (((int)lroundf(newDz * 100.0f)) % 5 == 0) {
                        mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                        port_play_ui_se(PORT_UI_SE_TICK);
                    }
                }
            } else if (sliderKind == HIT_SLIDER_PAD_TRIG) {
                float newThr = std::max(0.10f, std::min(0.85f, roundf((0.10f + t * 0.75f) * 100.0f) * 0.01f));
                if (fabsf(newThr - mSettings.padTriggerThreshold) > 0.005f) {
                    mSettings.padTriggerThreshold = newThr;
                    if (((int)lroundf(newThr * 100.0f)) % 5 == 0) {
                        mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                        port_play_ui_se(PORT_UI_SE_TICK);
                    }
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
            case HIT_OPEN_URL: {
                static const char* kAboutUrls[] = {
                    "https://github.com/sebsies",                                  // 0: Profile
                    "https://github.com/sebsies/GalaxyMobile",                     // 1: Repo
                    "https://github.com/sebsies/GalaxyMobile/releases/latest",     // 2: Latest Release
                    "https://github.com/sebsies/GalaxyMobile/releases",            // 3: All Releases
                    "https://ko-fi.com/sebsies",                                   // 4: Ko-fi
                    "https://github.com/bigmak94/GalaxyQuest",                     // 5: GalaxyQuest
                    "https://github.com/SMGCommunity/Petari",                      // 6: Petari
                    "https://github.com/GPUOpen-Effects/FidelityFX-CAS",           // 7: FidelityFX CAS
                    "https://github.com/rsms/inter"                                // 8: Inter Font
                };
                int n = (int)(sizeof(kAboutUrls) / sizeof(kAboutUrls[0]));
                if (hb.arg0 >= 0 && hb.arg0 < n) {
                    port_open_url(kAboutUrls[hb.arg0]);
                    port_play_ui_se(PORT_UI_SE_DECIDE);
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                }
                return;
            }
            case HIT_OPEN_SETUP:
                openSetupWizard();
                return;
            case HIT_UPDATE_CHECK:
                port_updater_check();
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                mDirty = true;
                return;
            case HIT_UPDATE_DOWNLOAD:
                port_updater_download();
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                mDirty = true;
                return;
            case HIT_UPDATE_CANCEL:
                port_updater_cancel();
                port_play_ui_se(PORT_UI_SE_CANCEL);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                mDirty = true;
                return;
            case HIT_UPDATE_INSTALL:
                port_updater_install();
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                mDirty = true;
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
                mDraggingCluster = 0;
                mDragPointerId = -1;
                mEditSavePressed = false;
                mEditResetPressed = false;
                mSuppressTouchUntilUp = true;
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_LAYOUT_RESET:
                mSettings.stickOffsetX = 0.0f;
                mSettings.stickOffsetY = 0.0f;
                mSettings.buttonOffsetX = 0.0f;
                mSettings.buttonOffsetY = 0.0f;
                mSettings.btnAOffsetX = 0.0f;
                mSettings.btnAOffsetY = 0.0f;
                mSettings.btnBOffsetX = 0.0f;
                mSettings.btnBOffsetY = 0.0f;
                mSettings.btnSpinOffsetX = 0.0f;
                mSettings.btnSpinOffsetY = 0.0f;
                mSettings.btnZOffsetX = 0.0f;
                mSettings.btnZOffsetY = 0.0f;
                mSettings.btnPlusOffsetX = 0.0f;
                mSettings.btnPlusOffsetY = 0.0f;
                mSettings.dpadOffsetX = 0.0f;
                mSettings.dpadOffsetY = 0.0f;
                port_play_ui_se(PORT_UI_SE_CANCEL);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_STEP_HUD_SPREAD:
                if (hb.arg0 < 0) {
                    mSettings.hudSpread = std::max(0.65f, mSettings.hudSpread - 0.05f);
                } else if (hb.arg0 > 0) {
                    mSettings.hudSpread = std::min(1.35f, mSettings.hudSpread + 0.05f);
                } else {
                    mSettings.hudSpread = 1.0f;
                }
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_STEP_FONT_SCALE:
                if (hb.arg0 < 0) {
                    mSettings.fontScale = std::max(0.75f, mSettings.fontScale - 0.05f);
                } else if (hb.arg0 > 0) {
                    mSettings.fontScale = std::min(1.35f, mSettings.fontScale + 0.05f);
                } else {
                    mSettings.fontScale = 1.0f;
                }
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_SEG_RIGHT_STICK_MODE:
                mSettings.padRightStickMode = std::max(0, std::min(2, hb.arg0));
                mSettings.rightStickPointer = (mSettings.padRightStickMode == 0);
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_OPEN_PAD_MAP:
                mPadMapOpen = true;
                mPadListenAction = -1;
                mPadListenSlot = -1;
                mPadScrollY = 0.0f;
                mPadScrollTarget = 0.0f;
                port_play_ui_se(PORT_UI_SE_WINDOW_OPEN);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_PAD_BACK:
                if (mPadListenAction >= 0) {
                    mPadListenAction = -1;
                    mPadListenSlot = -1;
                } else {
                    mPadMapOpen = false;
                }
                port_play_ui_se(PORT_UI_SE_CANCEL);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_PAD_BIND_SLOT:
                if (hb.arg0 >= 0 && hb.arg0 < kPadActionCount && hb.arg1 >= 0 && hb.arg1 < kPadBindSlots) {
                    mPadListenAction = hb.arg0;
                    mPadListenSlot = hb.arg1;
                    mPadListenStartNs = monotonicNowNs();
                    port_play_ui_se(PORT_UI_SE_DECIDE);
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                }
                break;
            case HIT_PAD_CANCEL_BIND:
                mPadListenAction = -1;
                mPadListenSlot = -1;
                port_play_ui_se(PORT_UI_SE_CANCEL);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_PAD_CLEAR_BIND:
                if (mPadListenAction >= 0 && mPadListenAction < kPadActionCount &&
                    mPadListenSlot >= 0 && mPadListenSlot < kPadBindSlots) {
                    mSettings.padBindings[mPadListenAction][mPadListenSlot] = PAD_BIND_NONE;
                    mPadListenAction = -1;
                    mPadListenSlot = -1;
                    saveNow = true;
                    port_play_ui_se(PORT_UI_SE_CANCEL);
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                }
                break;
            case HIT_PAD_PRESET:
                mSettings.resetPadBindings(hb.arg0);
                mPadListenAction = -1;
                mPadListenSlot = -1;
                saveNow = true;
                port_play_ui_se(PORT_UI_SE_TAB);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_PAD_RESET:
                mSettings.resetPadBindings(0);
                mSettings.padSwapSticks = false;
                mSettings.padLeftDeadzone = 0.15f;
                mSettings.padRightDeadzone = 0.10f;
                mSettings.padTriggerThreshold = 0.30f;
                mSettings.padRightStickMode = 0;
                mSettings.rightStickPointer = true;
                mSettings.padInvertRightX = false;
                mSettings.padInvertRightY = false;
                mPadListenAction = -1;
                mPadListenSlot = -1;
                saveNow = true;
                port_play_ui_se(PORT_UI_SE_CANCEL);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_SEG_PAD_STICK_SWAP:
                mSettings.padSwapSticks = (hb.arg0 != 0);
                saveNow = true;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_SEG_PAD_RS_MODE:
                mSettings.padRightStickMode = std::max(0, std::min(2, hb.arg0));
                mSettings.rightStickPointer = (mSettings.padRightStickMode == 0);
                saveNow = true;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_TOGGLE_PAD_INV_RX:
                mSettings.padInvertRightX = !mSettings.padInvertRightX;
                saveNow = true;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_TOGGLE_PAD_INV_RY:
                mSettings.padInvertRightY = !mSettings.padInvertRightY;
                saveNow = true;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                break;
            case HIT_SEG_TILT_MODE:
                mSettings.gyroTilt = (hb.arg0 == 0);
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_TOGGLE_POINTER_PASSTHROUGH:
                mSettings.pointerPassthroughControls = !mSettings.pointerPassthroughControls;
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
            case HIT_TOGGLE_WII_STRAP:
                mSettings.showWiiStrapSplash = !mSettings.showWiiStrapSplash;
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
            case HIT_TOGGLE_FPS_SHOW_FPS:
                mSettings.fpsShowFps = !mSettings.fpsShowFps;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_TOGGLE_FPS_CPU_USAGE:
                mSettings.fpsShowCpuUsage = !mSettings.fpsShowCpuUsage;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_TOGGLE_FPS_GPU_USAGE:
                mSettings.fpsShowGpuUsage = !mSettings.fpsShowGpuUsage;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_TOGGLE_FPS_CPU_TEMP:
                mSettings.fpsShowCpuTemp = !mSettings.fpsShowCpuTemp;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_TOGGLE_FPS_GPU_TEMP:
                mSettings.fpsShowGpuTemp = !mSettings.fpsShowGpuTemp;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_TOGGLE_FPS_BATT_TEMP:
                mSettings.fpsShowBattTemp = !mSettings.fpsShowBattTemp;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_TOGGLE_FPS_BATT_PCT:
                mSettings.fpsShowBattPct = !mSettings.fpsShowBattPct;
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                saveNow = true;
                break;
            case HIT_SEG_FPS_TEMP_UNIT:
                mSettings.fpsTempFahrenheit = (hb.arg0 != 0);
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
                mDraggingCluster = 0;
                mDragPointerId = -1;
                mEditSavePressed = false;
                mEditResetPressed = false;
                mSuppressTouchUntilUp = true;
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
                if (mSettings.modAdvancedHaptics) {
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                } else {
                    mobile_haptics::cancel();
                }
                saveNow = true;
                break;
            case HIT_VIB_SELECT: {
                mobile_haptics::cancel();
                if (hb.arg0 <= 0) {
                    mSettings.vibDeviceId = (hb.arg0 == 0) ? 0 : -1;
                    mSettings.vibDeviceName[0] = '\0';
                } else {
                    mobile_haptics::VibDevice devs[8];
                    int devCount = mobile_haptics::getDevices(devs, 8);
                    int idx = hb.arg0 - 1;
                    if (idx >= 0 && idx < devCount) {
                        mSettings.vibDeviceId = devs[idx].id;
                        snprintf(mSettings.vibDeviceName, sizeof(mSettings.vibDeviceName), "%s", devs[idx].name);
                    }
                }
                port_play_ui_se(PORT_UI_SE_DECIDE);
                mobile_haptics::triggerTest();
                saveNow = true;
                break;
            }
            case HIT_VIB_TEST:
                port_play_ui_se(PORT_UI_SE_TICK);
                mobile_haptics::triggerTest();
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
                if (mReturnToSetupAfterInstaller) {
                    mReturnToSetupAfterInstaller = false;
                    mInstallerMode = 0;
                    mSettingsOpen = false;
                    mSetupOpen = true;
                    mSetupStep = 3;
                    mSetupFade = 1.0f;
                    mSetupSlideAnim = 1.0f;
                    mLastStatusProbeNs = 0;
                    mLastCookerPollNs = 0;
                    port_play_ui_se(PORT_UI_SE_CANCEL);
                    mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
                    break;
                }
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
            } else if (mPadMapOpen && mPadScrollPointerId >= 0) {
                for (size_t i = 0; i < pointerCount; i++) {
                    if (AMotionEvent_getPointerId(event, i) == mPadScrollPointerId) {
                        float px = AMotionEvent_getX(event, i);
                        float py = AMotionEvent_getY(event, i);
                        if (mActiveSliderKind != 0) {
                            applySliderAtX(mActiveSliderKind, px, mActiveSliderX0, mActiveSliderX1);
                            return true;
                        }
                        float deltaY = py - mPadTouchStartY;
                        if (fabsf(deltaY) > 6.0f * uiScale || mPadIsScrolling) {
                            mPadIsScrolling = true;
                            mPadScrollTarget = std::max(0.0f, std::min(mPadScrollStartOffset - deltaY, mPadMaxScroll));
                            mDirty = true;
                        }
                        return true;
                    }
                }
            } else if (!mWarpMenuOpen && !mPadMapOpen && mDrawerScrollPointerId >= 0) {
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
            } else if (mPadMapOpen && liftedPid == mPadScrollPointerId) {
                if (mActiveSliderKind != 0) {
                    if (!mSavePath.empty()) mSettings.save(mSavePath);
                } else if (!mPadIsScrolling && action != AMOTION_EVENT_ACTION_CANCEL) {
                    float px = AMotionEvent_getX(event, pointerIndex);
                    float py = AMotionEvent_getY(event, pointerIndex);
                    if (const UiHitbox* hb = findHit(px, py, false)) {
                        executeHit(*hb);
                    }
                }
                mPadScrollPointerId = -1;
                mPadIsScrolling = false;
                mActiveSliderKind = 0;
                mDirty = true;
                return true;
            } else if (!mWarpMenuOpen && !mPadMapOpen && liftedPid == mDrawerScrollPointerId) {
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
                } else if (mPadMapOpen) {
                    mPadScrollPointerId = pid;
                    mPadTouchStartY = py;
                    mPadScrollStartOffset = mPadScrollY;
                    mPadIsScrolling = false;
                    mActiveSliderKind = 0;
                    for (int i = (int)mSettingsHits.size() - 1; i >= 0; i--) {
                        const UiHitbox& hb = mSettingsHits[i];
                        if (!hb.fixed &&
                            (hb.kind == HIT_SLIDER_PAD_L_DZ || hb.kind == HIT_SLIDER_PAD_R_DZ || hb.kind == HIT_SLIDER_PAD_TRIG) &&
                            px >= hb.x0 && px <= hb.x1 && py >= hb.y0 && py <= hb.y1) {
                            mActiveSliderKind = hb.kind;
                            mActiveSliderX0 = hb.p0;
                            mActiveSliderX1 = hb.p1;
                            applySliderAtX(hb.kind, px, hb.p0, hb.p1);
                            break;
                        }
                    }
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

    // Shared control coordinates (individual button offsets + cutoutInset)
    ControlCoords cc = calcControlCoords(mSettings, w, h, scale, baseDpi);
    float aX = cc.aX, aY = cc.aY, aR = cc.aR;
    float bX = cc.bX, bY = cc.bY, bR = cc.bR;
    float spinX = cc.spinX, spinY = cc.spinY, spinR = cc.spinR;
    float zX = cc.zX, zY = cc.zY, zR = cc.zR;
    float plusX = cc.plusX, plusY = cc.plusY, plusR = cc.plusR;
    float dpadX = cc.dpadX, dpadY = cc.dpadY;
    float dpadTotalR = mSettings.pointerPassthroughControls ? (58.0f * scale) : cc.dpadHitR;
    float defaultStickX = cc.stickX, defaultStickY = cc.stickY;
    float stickBaseR = cc.stickBaseR, stickMaxR = cc.stickMaxR;

    // Complete release: when all fingers are lifted or gesture canceled
    if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
        mStickPointerId = -1;
        mPointerFingerId = -1;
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
        if (liftedPid == mPointerFingerId) {
            mPointerFingerId = -1;
        }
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
    // Only captures fresh touches during active gameplay!
    PortGameHudInfo liveTouchHud{};
    port_game_get_hud_info(&liveTouchHud);
    int sbTouchActive = 0, sbTouchWait = 0;
    float sbTouchX = 0.773f, sbTouchY = 0.50f;
    port_game_get_storybook_state(&sbTouchActive, &sbTouchWait, &sbTouchX, &sbTouchY);
    (void)sbTouchWait; (void)sbTouchX; (void)sbTouchY;
    bool controlsActive = mSettings.showControls && (liveTouchHud.inGame != 0) &&
                          !liveTouchHud.inMenuMode && !liveTouchHud.onTitleScreen &&
                          !liveTouchHud.pauseMenuSelecting && !sbTouchActive;
    bool passthrough = mSettings.pointerPassthroughControls;
    float btnHitMult = passthrough ? 1.0f : 1.55f;
    float plusHitMult = passthrough ? 1.0f : 1.85f;
    if (controlsActive && (action == AMOTION_EVENT_ACTION_DOWN || action == AMOTION_EVENT_ACTION_POINTER_DOWN)) {
        float px = getTouchX(pointerIndex);
        float py = AMotionEvent_getY(event, pointerIndex);
        int32_t pid = AMotionEvent_getPointerId(event, pointerIndex);

        auto inPad = [](float tx, float ty, float cx, float cy, float r, float mult) {
            float d2 = (tx - cx) * (tx - cx) + (ty - cy) * (ty - cy);
            float hr = r * mult;
            return d2 <= hr * hr;
        };
        bool hitsDpad = mSettings.showDpad && inPad(px, py, dpadX, dpadY, dpadTotalR, 1.0f);
        bool hitsAction = inPad(px, py, aX, aY, aR, btnHitMult) ||
                          inPad(px, py, bX, bY, bR, btnHitMult) ||
                          inPad(px, py, spinX, spinY, spinR, btnHitMult) ||
                          inPad(px, py, zX, zY, zR, btnHitMult) ||
                          inPad(px, py, plusX, plusY, plusR, plusHitMult);

        bool stickEligible = false;
        if (!hitsDpad && !hitsAction && pid != mPointerFingerId) {
            if (passthrough) {
                // Passthrough ON: only direct press on the joystick circle acquires the stick
                float d2 = (px - defaultStickX) * (px - defaultStickX) + (py - defaultStickY) * (py - defaultStickY);
                stickEligible = (d2 <= stickBaseR * stickBaseR);
            } else if (mSettings.dynamicStick) {
                // Strictly bottom-left quadrant: left 36% of screen AND bottom 50% of screen
                stickEligible = (px <= w * 0.36f && py >= h * 0.50f);
            } else {
                // Fixed mode: generous 1.85x of stick center
                float d2 = (px - defaultStickX) * (px - defaultStickX) + (py - defaultStickY) * (py - defaultStickY);
                stickEligible = (d2 <= (stickBaseR * 1.85f) * (stickBaseR * 1.85f));
            }
        }

        if (stickEligible && mStickPointerId < 0) {
            mStickPointerId = pid;
            if (mSettings.dynamicStick && !passthrough) {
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
    auto updateGameplayPointer = [&](float tx, float ty) {
        if (vpW <= 0 || vpH <= 0) return;
        float localMaxX = 1.0f;
        if (mSettings.aspectMode == 2 && screenH > 0) {
            float hudAspect = port_is_4x3_aspect() ? (4.0f / 3.0f) : (16.0f / 9.0f);
            float dispAspect = port_get_display_aspect();
            if (dispAspect > hudAspect + 0.01f) {
                localMaxX = dispAspect / hudAspect;
            }
        }
        mPointerX = std::max(-localMaxX, std::min(localMaxX, ((tx - vpX) / (float)vpW) * 2.0f - 1.0f));
        mPointerY = std::max(-1.0f, std::min(1.0f, ((ty - vpY) / (float)vpH) * 2.0f - 1.0f));
    };

    bool stickFound = false;
    for (size_t i = 0; i < pointerCount; i++) {
        // Skip pointer that is releasing right now
        if (action == AMOTION_EVENT_ACTION_POINTER_UP && (int32_t)i == pointerIndex) {
            continue;
        }

        int32_t pid = AMotionEvent_getPointerId(event, i);
        float px = getTouchX(i);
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
            // Button hit testing: when Pointer Passthrough is ON, only direct presses inside
            // exact visual button circles count (no gap padding), and an active pointer-drag
            // finger glides right over buttons without pressing them.
            bool hitButton = false;
            bool skipBtnsForPtrDrag = (passthrough && pid == mPointerFingerId);
            if (controlsActive && !skipBtnsForPtrDrag) {
                struct BtnSpec { float cx, cy, r, hitMult; uint32_t mask; bool* pressed; };
                BtnSpec btns[4] = {
                    { aX,    aY,    aR,    btnHitMult, 0x0800u, &mBtnAPressed    },
                    { bX,    bY,    bR,    btnHitMult, 0x0400u, &mBtnBPressed    },
                    { spinX, spinY, spinR, btnHitMult, 0x0020u, &mBtnSpinPressed },
                    { zX,    zY,    zR,    btnHitMult, 0x2000u, &mBtnZPressed    },
                };
                bool anyDirect = false;
                int bestPadIdx = -1;
                float bestPadDist2 = 1e30f;
                for (int bi = 0; bi < 4; bi++) {
                    float dx = px - btns[bi].cx;
                    float dy = py - btns[bi].cy;
                    float d2 = dx * dx + dy * dy;
                    float hr = btns[bi].r * btns[bi].hitMult;
                    if (d2 <= btns[bi].r * btns[bi].r) {
                        touchButtons |= btns[bi].mask;
                        *btns[bi].pressed = true;
                        hitButton = true;
                        anyDirect = true;
                    } else if (!passthrough && d2 <= hr * hr && d2 < bestPadDist2) {
                        bestPadDist2 = d2;
                        bestPadIdx = bi;
                    }
                }
                if (!anyDirect && bestPadIdx >= 0) {
                    touchButtons |= btns[bestPadIdx].mask;
                    *btns[bestPadIdx].pressed = true;
                    hitButton = true;
                }

                float pdx = px - plusX;
                float pdy = py - plusY;
                float plusHr = plusR * plusHitMult;
                if (pdx * pdx + pdy * pdy <= plusHr * plusHr) {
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
                        float deadzone = 6.0f * scale;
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

            // Sticky single-finger pointer tracking: once following one finger, never jump to another.
            if (!hitButton || passthrough) {
                if (mPointerFingerId == pid) {
                    updateGameplayPointer(px, py);
                } else if (mPointerFingerId < 0 && !hitButton) {
                    mPointerFingerId = pid;
                    updateGameplayPointer(px, py);
                }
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

void UIOverlay::render(int screenW, int screenH, int vpX, int vpY, int vpW, int vpH) {
    mSettingsHits.clear();
    mSetupHits.clear();
    if (!init()) return;
    if (vpW <= 0 || vpH <= 0) {
        vpX = 0;
        vpY = 0;
        vpW = screenW;
        vpH = screenH;
    }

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
    updateSwAnim(mSwAnimWiiStrap, mSettings.showWiiStrapSplash);
    updateSwAnim(mSwAnimSkipCutscenes, mSettings.modSkipCutscenes);
    updateSwAnim(mSwAnimInfiniteHp, mSettings.modInfiniteHealth);
    updateSwAnim(mSwAnimInfinitePowerup, mSettings.modInfinitePowerup);
    updateSwAnim(mSwAnimHaptics, mSettings.modAdvancedHaptics);
    updateSwAnim(mSwAnimFlightEverywhere, mSettings.modFlightEverywhere);
    updateSwAnim(mSwAnimFpsCounter, mSettings.showFpsCounter);
    updateSwAnim(mSwAnimFpsShowFps, mSettings.fpsShowFps);
    updateSwAnim(mSwAnimFpsCpuUsage, mSettings.fpsShowCpuUsage);
    updateSwAnim(mSwAnimFpsGpuUsage, mSettings.fpsShowGpuUsage);
    updateSwAnim(mSwAnimFpsCpuTemp, mSettings.fpsShowCpuTemp);
    updateSwAnim(mSwAnimFpsGpuTemp, mSettings.fpsShowGpuTemp);
    updateSwAnim(mSwAnimFpsBattTemp, mSettings.fpsShowBattTemp);
    updateSwAnim(mSwAnimFpsBattPct, mSettings.fpsShowBattPct);
    updateSwAnim(mSwAnimSwapSticks, mSettings.padSwapSticks);
    updateSwAnim(mSwAnimInvertRightX, mSettings.padInvertRightX);
    updateSwAnim(mSwAnimInvertRightY, mSettings.padInvertRightY);
    updateSwAnim(mSwAnimPointerPassthrough, mSettings.pointerPassthroughControls);

    int numTabs = mPlusEdition ? 6 : 4;
    if (mSettingsTab < 0 || mSettingsTab >= numTabs) mSettingsTab = 0;

    if ((mSettingsOpen && (mInstallerMode != 0 || mSettingsTab == (numTabs - 2) || (mPlusEdition && mSettingsTab == 2))) ||
        mSetupOpen) {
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
    if ((mSettingsOpen && mInstallerMode != 0) || mSetupOpen) {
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
    mCurAdditive = false;
    mCurScissor = false;
    mCurScX = mCurScY = mCurScW = mCurScH = 0;

    auto setScissorRect = [&](bool enable, int x = 0, int y = 0, int sw = 0, int sh = 0) {
        mCurScissor = enable;
        mCurScX = x;
        mCurScY = y;
        mCurScW = sw;
        mCurScH = sh;
    };

    auto setBatch = [&](unsigned int tex, float br, float bg, float bb, bool additive = false) {
        bool scChanged = mBatches.empty() || mBatches.back().scissor != mCurScissor ||
                         (mCurScissor && (mBatches.back().scX != mCurScX || mBatches.back().scY != mCurScY ||
                                          mBatches.back().scW != mCurScW || mBatches.back().scH != mCurScH));
        if (scChanged || mCurBatchTex != tex || mCurAdditive != additive ||
            fabsf(mCurTevBR - br) > 0.002f || fabsf(mCurTevBG - bg) > 0.002f || fabsf(mCurTevBB - bb) > 0.002f) {
            mBatches.push_back({tex, br, bg, bb, additive, mCurScissor, mCurScX, mCurScY, mCurScW, mCurScH, verts.size(), 0});
            mCurBatchTex = tex;
            mCurTevBR = br;
            mCurTevBG = bg;
            mCurTevBB = bb;
            mCurAdditive = additive;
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

    auto pushGlowQuad = [&](unsigned int tex, float x0, float y0, float x1, float y1,
                            float u0, float v0, float u1, float v1,
                            const Color& bgCol, const Color& fgCol,
                            float tr, float tg, float tb, float br, float bg, float bb,
                            bool additive = false) {
        if (!tex || x1 <= x0 || y1 <= y0) return;
        setBatch(tex, fgCol.r, fgCol.g, fgCol.b, additive);
        verts.push_back({x0, y0, u0, v0, bgCol.r, bgCol.g, bgCol.b, bgCol.a, 13.0f, tr, tg, tb});
        verts.push_back({x1, y0, u1, v0, bgCol.r, bgCol.g, bgCol.b, bgCol.a, 13.0f, tr, tg, tb});
        verts.push_back({x1, y1, u1, v1, bgCol.r, bgCol.g, bgCol.b, bgCol.a, 13.0f, br, bg, bb});

        verts.push_back({x0, y0, u0, v0, bgCol.r, bgCol.g, bgCol.b, bgCol.a, 13.0f, tr, tg, tb});
        verts.push_back({x1, y1, u1, v1, bgCol.r, bgCol.g, bgCol.b, bgCol.a, 13.0f, br, bg, bb});
        verts.push_back({x0, y1, u0, v1, bgCol.r, bgCol.g, bgCol.b, bgCol.a, 13.0f, br, bg, bb});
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
    float uiFontMul = 1.0f;
    // Single uniform SMG font (MessageFont26.brfnt) across all labels/tabs/buttons/titles
    // matching Nintendo's real PauseMenu / BackButton / SysInfoWindow / FileSelect .brlyt files.
    auto measureUiText = [&](const char* text, float sizeScale) -> float {
        if (!text || !*text) return 0.0f;
        sizeScale *= uiFontMul;
        if (hasSmgAssets && smg.hasFont(smg_ui::FONT_MSG)) {
            return smg.font(smg_ui::FONT_MSG).measureText(text, sizeScale * 44.0f);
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
        const float origScale = sizeScale;
        sizeScale *= uiFontMul;
        // Keep text vertically centered around the same baseline when scaled by fontScale.
        baseline += origScale * (uiFontMul - 1.0f) * 15.0f;
        if (hasSmgAssets && smg.hasFont(smg_ui::FONT_MSG)) {
            const auto& f = smg.font(smg_ui::FONT_MSG);
            float pxH = sizeScale * 44.0f;
            float s = (f.lineHeight > 0.0f) ? (pxH / f.lineHeight) : 1.0f;
            float strW = f.measureText(text, pxH);
            float curX = x;
            if (align == 1) curX -= strW * 0.5f;
            else if (align == 2) curX -= strW;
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
                                   g.u0, g.v0, g.u1, g.v1, c, 12.0f, rgba(0.0f, 0.0f, 0.0f, 1.0f));
                }
                curX += g.advance * s;
            }
            return;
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
    int sbActive = 0, sbWaitTap = 0;
    float sbNormX = 0.773f, sbNormY = 0.50f;
    port_game_get_storybook_state(&sbActive, &sbWaitTap, &sbNormX, &sbNormY);

    // -------------------------------------------------------------
    // Draw On-Screen Controls (HUD) - Authentic Super Mario Galaxy / Wii Style!
    // Hidden on real SMG UI menus & Starting Storybook, ALWAYS shown live during Edit Layout Mode!
    // -------------------------------------------------------------
    bool showLiveControls = mEditLayoutMode ||
                            (liveHud.inGame != 0 && !liveHud.inMenuMode && !liveHud.onTitleScreen &&
                             !liveHud.pauseMenuSelecting && !sbActive);
    if (mSettings.showControls && mDrawerAnim < 0.98f && showLiveControls) {
        float hudOp = mEditLayoutMode ? std::max(0.85f, op) : (op * (1.0f - mDrawerAnim * 0.75f));
        float cutoutInset = mSettings.showCameraCutout ? 0.0f : (42.0f * baseDpi);

        // ---------------------------------------------------------
        // 1. Virtual Joystick - Wii Nunchuk Analog Gate & Cosmic Cyan Trail
        // ---------------------------------------------------------
        float defaultStickX = 175.0f * scale + cutoutInset + mSettings.stickOffsetX;
        float defaultStickY = h - 175.0f * scale + mSettings.stickOffsetY;
        float baseX = (mStickPointerId >= 0) ? mStickBaseX : defaultStickX;
        float baseY = (mStickPointerId >= 0) ? mStickBaseY : defaultStickY;
        float knobX = (mStickPointerId >= 0) ? mStickKnobX : baseX;
        float knobY = (mStickPointerId >= 0) ? mStickKnobY : baseY;
        float baseR = 95.0f * scale;
        float knobR = 40.0f * scale;
        bool stickActive = (mStickPointerId >= 0);

        // Soft ambient drop shadow & cosmic midnight-blue gate disc
        drawCircle(baseX, baseY + 3.0f * scale, baseR * 1.03f, rgba(0.0f, 0.0f, 0.0f, hudOp * 0.28f));
        drawCircle(baseX, baseY, baseR, rgba(0.03f, 0.11f, 0.22f, hudOp * 0.36f));
        // Subtle glossy top-half inner glass highlight
        drawRing(baseX, baseY, baseR * 0.92f, 0.96f, rgba(1.0f, 1.0f, 1.0f, hudOp * 0.22f));
        // Crisp Wii sky-blue outer halo rim (brightens while steering!)
        Color gateRim = stickActive ? rgba(0.28f, 0.84f, 1.0f, hudOp * 0.95f) : rgba(0.0f, 0.627f, 1.0f, hudOp * 0.68f);
        drawRing(baseX, baseY, baseR, 0.935f, gateRim);

        // Octagonal Wii Nunchuk Gate Notches (8 cardinal + diagonal ticks)
        float tickIn = baseR * 0.81f;
        float tickOut = baseR * 0.93f;
        for (int n = 0; n < 8; n++) {
            float ang = (float)n * 0.78539816f;
            float ca = cosf(ang), sa = sinf(ang);
            bool cardinal = (n % 2 == 0);
            float tw = (cardinal ? 2.4f : 1.5f) * scale;
            Color tc = cardinal ? rgba(0.84f, 0.95f, 1.0f, hudOp * 0.68f) : rgba(0.55f, 0.82f, 1.0f, hudOp * 0.38f);
            drawLine(baseX + ca * tickIn, baseY + sa * tickIn, baseX + ca * tickOut, baseY + sa * tickOut, tw, tc);
        }

        // Inner cosmic orbit ring & soft center star target
        drawRing(baseX, baseY, 17.0f * scale, 0.88f, rgba(0.45f, 0.80f, 1.0f, hudOp * 0.32f));
        drawCircle(baseX, baseY, 3.0f * scale, rgba(0.85f, 0.96f, 1.0f, hudOp * 0.58f));

        // Glowing Star-Bit cyan tether + midpoint Luma sparkle while deflected
        float sDx = knobX - baseX;
        float sDy = knobY - baseY;
        float sDist = sqrtf(sDx * sDx + sDy * sDy);
        if (sDist > 5.0f * scale) {
            drawLine(baseX, baseY, knobX, knobY, 6.0f * scale, rgba(0.0f, 0.65f, 1.0f, hudOp * 0.35f));
            drawLine(baseX, baseY, knobX, knobY, 2.6f * scale, rgba(0.55f, 0.90f, 1.0f, hudOp * 0.85f));
            drawLine(baseX, baseY, knobX, knobY, 1.2f * scale, rgba(1.0f, 1.0f, 1.0f, hudOp * 0.95f));
            drawSparkle((baseX + knobX) * 0.5f, (baseY + knobY) * 0.5f, 8.0f * scale, rgba(1.0f, 0.95f, 0.65f, hudOp * 0.85f), sDist * 0.02f);
        }

        // Glossy Pearl-White Wii Nunchuk Thumb Puck (Mode 15 param=2.0)
        float kpR = stickActive ? (knobR * 1.05f) : knobR;
        drawCircle(knobX, knobY + 3.0f * scale, kpR * 1.04f, rgba(0.0f, 0.0f, 0.0f, hudOp * 0.34f));
        drawRing(knobX, knobY, kpR * 1.07f, 0.89f, stickActive ? rgba(0.28f, 0.86f, 1.0f, hudOp * 0.96f) : rgba(0.0f, 0.627f, 1.0f, hudOp * 0.78f));
        addQuad(knobX - kpR, knobY - kpR, knobX + kpR, knobY + kpR,
                -1.0f, -1.0f, 1.0f, 1.0f, rgba(0.20f, 0.72f, 1.0f, hudOp * (stickActive ? 0.95f : 0.82f)), 15.0f, 2.0f);
        // Subtle tactile concave thumb groove ring + glowing center star dot
        drawRing(knobX, knobY, kpR * 0.62f, 0.91f, rgba(0.0f, 0.55f, 0.92f, hudOp * 0.35f));
        drawStar(knobX, knobY, kpR * 0.24f, stickActive ? rgba(0.0f, 0.627f, 1.0f, hudOp * 0.95f) : rgba(0.18f, 0.58f, 0.90f, hudOp * 0.62f), 0.0f);

        // ---------------------------------------------------------
        // 2. Action Buttons - Authentic Glossy Wii / SMG Dome Caps
        // ---------------------------------------------------------
        float btnBaseX = w - 160.0f * scale - cutoutInset + mSettings.buttonOffsetX;
        float btnBaseY = h - 160.0f * scale + mSettings.buttonOffsetY;

        auto drawGalaxyButton = [&](float cx, float cy, float r, const char* label, uint32_t rimHex, uint32_t domeHex,
                                    bool pressed, int specialGlyph = 0) {
            float scP = pressed ? 0.94f : 1.0f;
            float pr = r * scP;
            float shOfs = (pressed ? 1.5f : 3.5f) * scale;
            Color rimCol = hexColor(rimHex, hudOp * (pressed ? 1.0f : 0.86f));
            Color domeCol = hexColor(domeHex, hudOp * (pressed ? 0.96f : 0.76f));

            // 1. Soft drop shadow
            drawCircle(cx, cy + shOfs, pr * 1.04f, rgba(0.0f, 0.0f, 0.0f, hudOp * 0.34f));
            // 2. Luminous Wii outer bezel halo (glows crisp white-cyan on press!)
            if (pressed) {
                drawRing(cx, cy, pr * 1.15f, 0.82f, rgba(1.0f, 1.0f, 1.0f, hudOp * 0.38f));
            }
            drawRing(cx, cy, pr * 1.04f, 0.87f, pressed ? rgba(1.0f, 1.0f, 1.0f, hudOp * 0.98f) : rimCol);
            // 3. Mode 15 glossy acrylic dome (param=2 pearl-white for '+', param=1 pressed flip, param=0 cosmic glass)
            float modeParam = (specialGlyph == 2 && !pressed) ? 2.0f : (pressed ? 1.0f : 0.0f);
            addQuad(cx - pr, cy - pr, cx + pr, cy + pr, -1.0f, -1.0f, 1.0f, 1.0f, domeCol, 15.0f, modeParam);
            // 4. Crisp inner glass specular ring
            drawRing(cx, cy, pr * 0.91f, 0.955f, rgba(1.0f, 1.0f, 1.0f, hudOp * (pressed ? 0.72f : 0.36f)));

            // 5. Sharp shadowed Mario Galaxy glyph / typography
            Color shCol = rgba(0.0f, 0.08f, 0.20f, hudOp * (specialGlyph == 2 && !pressed ? 0.20f : 0.55f));
            Color glyphCol = (specialGlyph == 2 && !pressed)
                                 ? rgba(0.04f, 0.38f, 0.68f, hudOp * 0.95f)
                                 : rgba(1.0f, 1.0f, 1.0f, hudOp * 0.98f);

            if (specialGlyph == 1) { // SPIN: Double cosmic cyclone + mini Power Star + crisp micro-label
                float iconR = pr * 0.48f;
                drawCyclone(cx, cy - 6.0f * scale + 1.4f * scale, iconR, shCol, 0.0f);
                drawCyclone(cx, cy - 6.0f * scale, iconR, glyphCol, 0.0f);
                drawStar(cx, cy - 6.0f * scale, pr * 0.16f, rgba(1.0f, 0.92f, 0.32f, hudOp * 0.98f), 0.0f);
                drawText("SPIN", cx, cy + pr * 0.62f + 1.4f * scale, 0.25f * scale, shCol, 1);
                drawText("SPIN", cx, cy + pr * 0.62f, 0.25f * scale, glyphCol, 1);
                // Signature tiny Luma sparkle on rim
                drawSparkle(cx + pr * 0.72f, cy - pr * 0.66f, pr * 0.22f, rgba(1.0f, 0.95f, 0.58f, hudOp * (pressed ? 1.0f : 0.85f)), 0.0f);
            } else if (specialGlyph == 2) { // PLUS (+): Seamless rounded Wii Remote '+' cross (Mode 16)
                float pr2 = pr * 0.45f;
                addQuad(cx - pr2, cy - pr2 + 1.4f * scale, cx + pr2, cy + pr2 + 1.4f * scale,
                        -1.0f, -1.0f, 1.0f, 1.0f, shCol, 16.0f, 2.0f);
                addQuad(cx - pr2, cy - pr2, cx + pr2, cy + pr2,
                        -1.0f, -1.0f, 1.0f, 1.0f, glyphCol, 16.0f, 0.0f);
            } else {
                float textSize = (r > 48.0f * scale) ? (0.68f * scale) : (0.56f * scale);
                drawText(label, cx, cy + 11.5f * scale + 2.0f * scale, textSize, shCol, 1);
                drawText(label, cx, cy + 11.5f * scale, textSize, glyphCol, 1);
                if (specialGlyph == 3) { // Star Bit Shoot sparkle accent on B!
                    drawSparkle(cx + pr * 0.70f, cy - pr * 0.64f, pr * 0.22f, rgba(1.0f, 0.94f, 0.48f, hudOp * (pressed ? 1.0f : 0.88f)), 0.35f);
                }
            }
        };

        ControlCoords rc = calcControlCoords(mSettings, w, h, scale, baseDpi);

        // Button A (Jump) - Iconic Wii Sky-Blue (#00A0FF)
        drawGalaxyButton(rc.aX, rc.aY, rc.aR, "A", 0x38C6FF, 0x0088F5, mBtnAPressed);

        // Button B (Star Bit Shoot) - Comet / Star-Bit Gold (#FBBF24)
        drawGalaxyButton(rc.bX, rc.bY, rc.bR, "B", 0xFFE066, 0xE59A00, mBtnBPressed, 3);

        // Button SPIN (Star Spin) - Luma Power-Star Yellow-Cyan (#FFD43B)
        drawGalaxyButton(rc.spinX, rc.spinY, rc.spinR, "SPIN", 0xFFE680, 0x16B89A, mBtnSpinPressed, 1);

        // Button Z (Crouch / Ground Pound) - Nunchuk Twilight Violet-Blue (#818CF8)
        drawGalaxyButton(rc.zX, rc.zY, rc.zR, "Z", 0xA5B4FC, 0x5B5FEF, mBtnZPressed);

        // Button + (Pause) - Authentic Pearl-White Wii Remote '+' Button
        drawGalaxyButton(rc.plusX, rc.plusY, rc.plusR, "+", 0x00A0FF, 0x0090F0, mBtnPlusPressed, 2);

        // ---------------------------------------------------------
        // 3. Camera D-Pad - Classic Sculpted Wii Remote '+' Cross Pad
        // ---------------------------------------------------------
        if (mSettings.showDpad) {
            float baseDpadX = mSettings.dpadOnRight ? (w - 380.0f * scale - cutoutInset) : (140.0f * scale + cutoutInset);
            float baseDpadY = mSettings.dpadOnRight ? (h - 220.0f * scale) : (h - 390.0f * scale);
            float dpadX = baseDpadX + mSettings.dpadOffsetX;
            float dpadY = baseDpadY + mSettings.dpadOffsetY;
            float dialR = 58.0f * scale;
            float armDist = 34.0f * scale;
            float chevronR = 13.0f * scale;

            // Cosmic midnight-blue backing disc + Wii sky-blue halo rim
            drawCircle(dpadX, dpadY + 3.0f * scale, dialR * 1.03f, rgba(0.0f, 0.0f, 0.0f, hudOp * 0.30f));
            drawCircle(dpadX, dpadY, dialR, rgba(0.03f, 0.11f, 0.22f, hudOp * 0.42f));
            drawRing(dpadX, dpadY, dialR, 0.93f, rgba(0.0f, 0.627f, 1.0f, hudOp * 0.66f));

            // Seamless sculpted Wii '+' Cross silhouette (Mode 16 SDF: zero center double-alpha seam!)
            float crossR = 54.0f * scale;
            addQuad(dpadX - crossR, dpadY - crossR + 2.8f * scale, dpadX + crossR, dpadY + crossR + 2.8f * scale,
                    -1.0f, -1.0f, 1.0f, 1.0f, rgba(0.0f, 0.0f, 0.0f, hudOp * 0.32f), 16.0f, 2.0f);
            addQuad(dpadX - crossR, dpadY - crossR, dpadX + crossR, dpadY + crossR,
                    -1.0f, -1.0f, 1.0f, 1.0f, rgba(0.0f, 0.627f, 1.0f, hudOp * 0.90f), 16.0f, 1.0f);
            addQuad(dpadX - crossR, dpadY - crossR, dpadX + crossR, dpadY + crossR,
                    -1.0f, -1.0f, 1.0f, 1.0f, rgba(1.0f, 1.0f, 1.0f, hudOp * 0.80f), 16.0f, 0.0f);

            // 4 Directional Chevron Sectors (◀ ▶ ▲ ▼)
            auto drawDpadSector = [&](float cx, float cy, float rotAngle, bool pressed) {
                if (pressed) {
                    drawCircle(cx, cy, 16.5f * scale, rgba(0.0f, 0.627f, 1.0f, hudOp * 0.92f));
                    drawRing(cx, cy, 16.5f * scale, 0.85f, rgba(1.0f, 1.0f, 1.0f, hudOp * 0.98f));
                }
                Color chevCol = pressed ? rgba(1.0f, 1.0f, 1.0f, hudOp * 1.0f) : rgba(0.05f, 0.36f, 0.66f, hudOp * 0.92f);
                float chevSize = pressed ? (chevronR * 1.12f) : chevronR;
                drawChevron(cx, cy, chevSize, chevCol, rotAngle);
            };

            drawDpadSector(dpadX - armDist, dpadY, 3.14159265f, mBtnDpadLeft);
            drawDpadSector(dpadX + armDist, dpadY, 0.0f, mBtnDpadRight);
            drawDpadSector(dpadX, dpadY - armDist, -1.5707963f, mBtnDpadUp);
            drawDpadSector(dpadX, dpadY + armDist, 1.5707963f, mBtnDpadDown);

            // Center Hub with Camera Icon
            float hubR = 14.5f * scale;
            drawCircle(dpadX, dpadY, hubR, rgba(0.04f, 0.18f, 0.34f, hudOp * 0.90f));
            drawRing(dpadX, dpadY, hubR, 0.87f, rgba(0.35f, 0.80f, 1.0f, hudOp * 0.82f));
            drawCameraIcon(dpadX, dpadY, 9.5f * scale, rgba(0.92f, 0.98f, 1.0f, hudOp * 0.95f));
        }
    }

    // Layered authentic Super Mario Galaxy Power Star helper (halo + Wii dark outline + body + bright core)
    auto drawSmgMiniStar = [&](float cx, float cy, float r, const Color& bodyCol, const Color& outlineCol,
                               const Color& coreCol, float rot, float alpha) {
        if (alpha <= 0.005f || r <= 0.2f) return;
        drawCircle(cx, cy, r * 1.48f, rgba(bodyCol.r, bodyCol.g, bodyCol.b, 0.34f * alpha));
        drawStar(cx, cy, r * 1.24f, rgba(outlineCol.r, outlineCol.g, outlineCol.b, 0.90f * alpha), rot);
        drawStar(cx, cy, r, rgba(bodyCol.r, bodyCol.g, bodyCol.b, alpha), rot);
        drawStar(cx, cy, r * 0.56f, rgba(coreCol.r, coreCol.g, coreCol.b, 0.96f * alpha), rot);
    };

    auto drawShadowText = [&](const char* txt, float x, float baseline, float ts, const Color& col, int align, float shOff, float shAlpha) {
        drawText(txt, x, baseline + shOff, ts, rgba(0.02f, 0.07f, 0.16f, shAlpha * col.a), align);
        drawText(txt, x, baseline, ts, col, align);
    };

    // Subtle periodic Wii PicShine diagonal sweep clipped gently inside a pill
    auto drawPillShine = [&](float px, float py, float pw, float ph, float phase, float alpha) {
        if (phase < 0.0f || phase > 1.0f || alpha <= 0.005f) return;
        float barW = std::min(pw * 0.30f, ph * 0.95f);
        float sx = px + (pw + barW) * phase - barW * 0.5f;
        float x0 = std::max(px + ph * 0.30f, sx - barW * 0.5f);
        float x1 = std::min(px + pw - ph * 0.30f, sx + barW * 0.5f);
        if (x1 <= x0 + 0.5f) return;
        float bell = sinf(phase * 3.14159265f);
        drawRoundRect(x0, py + 2.0f * uiScale, x1, py + ph * 0.52f, (ph * 0.25f),
                      rgba(1.0f, 1.0f, 1.0f, 0.20f * bell * alpha));
    };

    float uiClock = (float)((now % 60000000000LL) * 1e-9);

    auto drawFpsPill = [&]() {
        float fpsX, fpsY, fpsW, fpsH, fpsBaseW;
        computeFpsRect(screenW, screenH, fpsX, fpsY, fpsW, fpsH, fpsBaseW);
        (void)fpsW; (void)fpsH; (void)fpsBaseW;
        float fpsScale = std::max(0.60f, std::min(2.20f, mSettings.fpsScale));
        float fs = baseDpi * fpsScale;

        float dummyBase = 0.0f;
        MonitorLayout ml = calcMonitorLayoutCached(mSettings, fs, baseDpi, fpsScale, screenW, hasSmgAssets, smg, dummyBase);
        if (ml.count != mMonitorLastCount) {
            mMonitorLastCount = ml.count;
            mMonitorPopAnim = 1.0f;
        }
        if (mMonitorPopAnim > 0.0f) {
            mMonitorPopAnim = std::max(0.0f, mMonitorPopAnim - dt * 3.6f);
            mDirty = true;
        }
        if (mFpsPopAnim > 0.0f) {
            mFpsPopAnim = std::max(0.0f, mFpsPopAnim - dt * 4.4f);
            mDirty = true;
        }

        mobile_perf::PerfStats ps = mobile_perf::getStats();
        bool useF = mSettings.fpsTempFahrenheit;
        auto toUnit = [&](float c) { return useF ? (c * 1.8f + 32.0f) : c; };
        const char* uLbl = useF ? "F" : "C";

        auto drawGlossyPillShell = [&](float px, float py, float pw, float ph, const Color& rimCol, float shinePhase) {
            float pillR = ph * 0.5f;
            if (!drawSmgCapsule(px, py, px + pw, py + ph, smg_ui::TEX_BTN_C,
                                rimCol, rgba(0.03f, 0.14f, 0.24f, 0.85f), 1.0f, true)) {
                drawRoundRect(px, py, px + pw, py + ph, pillR, rgba(rimCol.r, rimCol.g, rimCol.b, 0.68f));
                float inset = 1.2f * baseDpi;
                drawRoundRect(px + inset, py + inset, px + pw - inset, py + ph - inset,
                              std::max(1.0f, pillR - inset), rgba(0.03f, 0.13f, 0.24f, 0.86f));
            }
            drawPillShine(px, py, pw, ph, shinePhase, 0.72f);
        };

        // Draws bold outlined SMG digits if valid (>= 0), otherwise crisp "--", returns exact advance width.
        auto drawPillNum = [&](const char* numStr, float x, float baseline, float digH, float fallbackTs, const Color& col) -> float {
            bool allDigits = (numStr && numStr[0]);
            for (const char* p = numStr; allDigits && *p; p++) {
                if (*p < '0' || *p > '9') allDigits = false;
            }
            if (allDigits && hasSmgAssets && smg.hasFont(smg_ui::FONT_NUM)) {
                drawSmgDigits(numStr, x, baseline, digH, col, 0);
                return smg.font(smg_ui::FONT_NUM).measureText(numStr, digH);
            }
            drawShadowText(numStr, x, baseline - 1.5f * fs, fallbackTs, col, 0, 0.9f * fs, 0.55f);
            return measureUiText(numStr, fallbackTs);
        };

        auto usageDotCol = [](float pct) -> Color {
            if (pct < 0.0f) return rgba(0.45f, 0.65f, 0.85f, 0.85f);
            if (pct >= 85.0f) return rgba(0.98f, 0.38f, 0.36f, 1.0f);
            if (pct >= 65.0f) return rgba(1.0f, 0.82f, 0.22f, 1.0f);
            return rgba(0.32f, 0.84f, 1.0f, 1.0f);
        };
        auto chipTempCol = [](float c) -> Color {
            if (c < -100.0f) return rgba(0.55f, 0.68f, 0.82f, 0.85f);
            if (c >= 85.0f) return rgba(0.98f, 0.38f, 0.36f, 1.0f);
            if (c >= 70.0f) return rgba(1.0f, 0.82f, 0.22f, 1.0f);
            return rgba(0.34f, 0.92f, 0.56f, 1.0f);
        };
        auto battTempCol = [](float c) -> Color {
            if (c < -100.0f) return rgba(0.55f, 0.68f, 0.82f, 0.85f);
            if (c >= 43.0f) return rgba(0.98f, 0.38f, 0.36f, 1.0f);
            if (c >= 38.0f) return rgba(1.0f, 0.82f, 0.22f, 1.0f);
            return rgba(0.34f, 0.92f, 0.56f, 1.0f);
        };
        auto battPctCol = [](int pct, bool charging) -> Color {
            if (charging) return rgba(0.38f, 0.96f, 0.66f, 1.0f);
            if (pct < 0) return rgba(0.55f, 0.68f, 0.82f, 0.85f);
            if (pct <= 15) return rgba(0.98f, 0.38f, 0.36f, 1.0f);
            if (pct <= 30) return rgba(1.0f, 0.82f, 0.22f, 1.0f);
            return rgba(0.34f, 0.92f, 0.56f, 1.0f);
        };

        const Color defaultRim = rgba(0.32f, 0.72f, 0.96f, 0.86f);
        const Color lblCol = rgba(0.80f, 0.92f, 1.0f, 0.96f);
        const Color unitCol = rgba(0.88f, 0.95f, 1.0f, 0.96f);
        const Color whiteCol = rgba(1.0f, 1.0f, 1.0f, 1.0f);
        const Color darkOutline = rgba(0.03f, 0.10f, 0.22f, 1.0f);
        float digH = 16.5f * fs;
        float unitTs = 0.25f * fs;
        float lblTs = 0.25f * fs;
        float fbNumTs = 0.31f * fs;

        auto severity = [](float pct, float tempC, bool isBatt) -> int {
            int s = 0;
            if (pct >= 85.0f) s = std::max(s, 2);
            else if (pct >= 65.0f) s = std::max(s, 1);
            if (tempC > -100.0f) {
                float warn = isBatt ? 38.0f : 70.0f;
                float hot  = isBatt ? 43.0f : 85.0f;
                if (tempC >= hot) s = std::max(s, 2);
                else if (tempC >= warn) s = std::max(s, 1);
            }
            return s;
        };

        float clusterBounce = 1.0f + 0.08f * sinf(mMonitorPopAnim * 3.14159265f);

        for (int i = 0; i < ml.count; i++) {
            const auto& p = ml.pills[i];
            float pScale = clusterBounce;
            if (p.kind == MonitorLayout::PILL_FPS && mFpsPopAnim > 0.0f) {
                pScale *= (1.0f + 0.06f * sinf(mFpsPopAnim * 3.14159265f));
            }
            float cxMid = fpsX + p.x + p.w * 0.5f;
            float cyMid = fpsY + p.y + p.h * 0.5f;
            float pw = p.w * pScale;
            float ph = p.h * pScale;
            float px = cxMid - pw * 0.5f;
            float py = cyMid - ph * 0.5f;
            float midY = cyMid;
            float numBase = py + 20.8f * fs * pScale;
            float txtBase = py + 18.6f * fs * pScale;
            float sfs = fs * pScale;

            // Gentle staggered diagonal Wii glass shimmer every ~6 seconds
            float cycle = fmodf(uiClock + (float)i * 1.15f, 6.0f);
            float shinePhase = (cycle < 0.75f) ? (cycle / 0.75f) : -1.0f;

            if (p.kind == MonitorLayout::PILL_FPS) {
                Color starCol = rgba(0.45f, 0.70f, 0.92f, 1.0f);
                Color rimCol = defaultRim;
                if (mDisplayedFps >= 55) {
                    starCol = rgba(0.38f, 0.94f, 0.56f, 1.0f);
                    rimCol = rgba(0.34f, 0.80f, 1.0f, 0.90f);
                } else if (mDisplayedFps >= 35) {
                    starCol = rgba(1.0f, 0.82f, 0.22f, 1.0f);
                    rimCol = rgba(1.0f, 0.80f, 0.28f, 0.90f);
                } else if (mDisplayedFps >= 0) {
                    starCol = rgba(0.98f, 0.38f, 0.36f, 1.0f);
                    rimCol = rgba(0.98f, 0.42f, 0.40f, 0.92f);
                }

                drawGlossyPillShell(px, py, pw, ph, rimCol, shinePhase);
                float starSway = sinf(uiClock * 2.8f) * 0.18f;
                float starPop = 1.0f + 0.24f * sinf(mFpsPopAnim * 3.14159265f);
                drawSmgMiniStar(px + 12.2f * sfs, midY, 5.1f * sfs * starPop, starCol, darkOutline,
                                rgba(0.96f, 1.0f, 0.92f, 1.0f), starSway, 1.0f);

                char numOnly[16];
                float fpsNumH = 17.5f * sfs * (1.0f + 0.10f * sinf(mFpsPopAnim * 3.14159265f));
                if (mDisplayedFps >= 0 && snprintf(numOnly, sizeof(numOnly), "%d", mDisplayedFps) > 0 &&
                    drawSmgDigits(numOnly, px + 21.5f * sfs, py + 20.8f * sfs, fpsNumH, whiteCol, 0)) {
                    drawShadowText("FPS", px + pw - 9.5f * sfs, py + 18.8f * sfs, 0.26f * sfs,
                                   rgba(0.90f, 0.96f, 1.0f, 0.98f), 2, 0.9f * sfs, 0.55f);
                } else {
                    char fpsTxt[32];
                    if (mDisplayedFps >= 0) snprintf(fpsTxt, sizeof(fpsTxt), "%d FPS", mDisplayedFps);
                    else snprintf(fpsTxt, sizeof(fpsTxt), "-- FPS");
                    drawShadowText(fpsTxt, px + 21.5f * sfs, py + 18.8f * sfs, 0.34f * sfs,
                                   rgba(0.96f, 0.97f, 1.0f, 0.98f), 0, 0.9f * sfs, 0.55f);
                }
            } else if (p.kind == MonitorLayout::PILL_CPU || p.kind == MonitorLayout::PILL_GPU) {
                bool isCpu = (p.kind == MonitorLayout::PILL_CPU);
                const char* tag = isCpu ? "CPU" : "GPU";
                bool hasUse = isCpu ? mSettings.fpsShowCpuUsage : mSettings.fpsShowGpuUsage;
                bool hasTemp = isCpu ? mSettings.fpsShowCpuTemp : mSettings.fpsShowGpuTemp;
                float useVal = isCpu ? ps.cpuUsage : ps.gpuUsage;
                float tempC = isCpu ? ps.cpuTempC : ps.gpuTempC;

                int sev = severity(hasUse ? useVal : -1.0f, hasTemp ? tempC : -1000.0f, false);
                Color starCol = (sev == 2) ? rgba(0.98f, 0.38f, 0.36f, 1.0f)
                              : (sev == 1) ? rgba(1.0f, 0.82f, 0.22f, 1.0f)
                              : (hasUse ? usageDotCol(useVal) : chipTempCol(tempC));
                Color rimCol = (sev == 2) ? rgba(0.98f, 0.42f, 0.40f, 0.92f)
                             : (sev == 1) ? rgba(1.0f, 0.80f, 0.28f, 0.90f)
                             : defaultRim;

                drawGlossyPillShell(px, py, pw, ph, rimCol, shinePhase);
                float pulse = (sev > 0) ? (1.0f + 0.12f * sinf(uiClock * (sev == 2 ? 9.0f : 5.0f))) : 1.0f;
                float sway = sinf(uiClock * 2.4f + (isCpu ? 0.8f : 2.1f)) * 0.16f;
                drawSmgMiniStar(px + 12.2f * sfs, midY, 4.7f * sfs * pulse, starCol, darkOutline,
                                rgba(0.95f, 0.98f, 1.0f, 1.0f), sway, 1.0f);

                float cx = px + 21.0f * sfs;
                drawShadowText(tag, cx, txtBase, lblTs * pScale, lblCol, 0, 0.85f * sfs, 0.55f);
                cx += measureUiText(tag, lblTs * pScale) + 6.0f * sfs;

                if (hasUse) {
                    char uNum[16];
                    if (useVal >= 0.0f) snprintf(uNum, sizeof(uNum), "%d", (int)lroundf(useVal));
                    else snprintf(uNum, sizeof(uNum), "--");
                    cx += drawPillNum(uNum, cx, numBase, digH * pScale, fbNumTs * pScale, whiteCol) + 1.5f * sfs;
                    drawShadowText("%", cx, txtBase, unitTs * pScale, unitCol, 0, 0.8f * sfs, 0.55f);
                    cx += measureUiText("%", unitTs * pScale);
                }
                if (hasUse && hasTemp) {
                    float sp = 0.65f + 0.35f * sinf(uiClock * 4.0f + (isCpu ? 0.0f : 1.7f));
                    drawSparkle(cx + 5.5f * sfs, midY, 2.8f * sfs * sp, rgba(0.84f, 0.94f, 1.0f, 0.85f), uiClock * 0.4f);
                    cx += 11.0f * sfs;
                }
                if (hasTemp) {
                    char tNum[16];
                    if (tempC > -100.0f) snprintf(tNum, sizeof(tNum), "%d", (int)lroundf(toUnit(tempC)));
                    else snprintf(tNum, sizeof(tNum), "--");
                    Color tCol = (tempC >= 70.0f) ? chipTempCol(tempC) : whiteCol;
                    cx += drawPillNum(tNum, cx, numBase, digH * pScale, fbNumTs * pScale, tCol) + 1.5f * sfs;
                    drawShadowText(uLbl, cx, txtBase, unitTs * pScale, unitCol, 0, 0.8f * sfs, 0.55f);
                }
            } else if (p.kind == MonitorLayout::PILL_BAT) {
                bool hasPct = mSettings.fpsShowBattPct;
                bool hasTemp = mSettings.fpsShowBattTemp;
                Color pctCol = battPctCol(ps.batteryPct, ps.batteryCharging);
                Color tempCol = battTempCol(ps.batteryTempC);
                int sev = severity(-1.0f, hasTemp ? ps.batteryTempC : -1000.0f, true);
                if (hasPct && ps.batteryPct >= 0 && ps.batteryPct <= 15 && !ps.batteryCharging) sev = 2;
                else if (hasPct && ps.batteryPct >= 0 && ps.batteryPct <= 30 && !ps.batteryCharging) sev = std::max(sev, 1);

                Color rimCol = (sev == 2) ? rgba(0.98f, 0.42f, 0.40f, 0.92f)
                             : (sev == 1) ? rgba(1.0f, 0.80f, 0.28f, 0.90f)
                             : (ps.batteryCharging ? rgba(0.38f, 0.96f, 0.66f, 0.92f) : defaultRim);

                drawGlossyPillShell(px, py, pw, ph, rimCol, shinePhase);

                // Glossy SMG Wii battery icon with white top gloss glint
                float bx = px + 11.0f * sfs;
                float bw = 14.5f * sfs;
                float bh = 9.4f * sfs;
                float by = midY - bh * 0.5f;
                drawRoundRect(bx, by, bx + bw, by + bh, 2.2f * sfs, rgba(0.88f, 0.95f, 1.0f, 0.95f));
                float bi = 1.15f * std::max(0.75f, sfs);
                drawRoundRect(bx + bi, by + bi, bx + bw - bi, by + bh - bi, 1.3f * sfs, rgba(0.03f, 0.12f, 0.22f, 0.94f));
                drawRoundRect(bx + bw + 0.5f * sfs, midY - 2.1f * sfs, bx + bw + 2.2f * sfs, midY + 2.1f * sfs,
                              0.8f * sfs, rgba(0.88f, 0.95f, 1.0f, 0.92f));
                float frac = (ps.batteryPct >= 0) ? std::max(0.08f, std::min(1.0f, ps.batteryPct / 100.0f)) : 0.0f;
                if (frac > 0.0f) {
                    float fPad = bi + 0.8f * sfs;
                    float fMaxW = std::max(1.0f, bw - 2.0f * fPad);
                    drawRoundRect(bx + fPad, by + fPad, bx + fPad + fMaxW * frac, by + bh - fPad,
                                  0.9f * sfs, pctCol);
                    // Gloss highlight across upper half of liquid charge bar
                    drawRoundRect(bx + fPad, by + fPad, bx + fPad + fMaxW * frac, by + bh * 0.48f,
                                  0.6f * sfs, rgba(1.0f, 1.0f, 1.0f, 0.35f));
                }
                if (ps.batteryCharging) {
                    float tw = 0.72f + 0.28f * sinf(uiClock * 7.5f);
                    drawSparkle(bx + bw * 0.52f, midY, 4.6f * sfs * tw, rgba(1.0f, 0.96f, 0.58f, 0.96f), uiClock * 1.4f);
                }

                float cx = px + 33.5f * sfs;
                if (hasPct) {
                    char pNum[16];
                    if (ps.batteryPct >= 0) snprintf(pNum, sizeof(pNum), "%d", ps.batteryPct);
                    else snprintf(pNum, sizeof(pNum), "--");
                    Color nCol = (ps.batteryPct >= 0 && ps.batteryPct <= 15 && !ps.batteryCharging) ? pctCol : whiteCol;
                    cx += drawPillNum(pNum, cx, numBase, digH * pScale, fbNumTs * pScale, nCol) + 1.5f * sfs;
                    drawShadowText("%", cx, txtBase, unitTs * pScale, unitCol, 0, 0.8f * sfs, 0.55f);
                    cx += measureUiText("%", unitTs * pScale);
                }
                if (hasPct && hasTemp) {
                    float sp = 0.65f + 0.35f * sinf(uiClock * 4.0f + 3.1f);
                    drawSparkle(cx + 5.5f * sfs, midY, 2.8f * sfs * sp, rgba(0.84f, 0.94f, 1.0f, 0.85f), uiClock * 0.4f);
                    cx += 11.0f * sfs;
                }
                if (hasTemp) {
                    char tNum[16];
                    if (ps.batteryTempC > -100.0f) snprintf(tNum, sizeof(tNum), "%d", (int)lroundf(toUnit(ps.batteryTempC)));
                    else snprintf(tNum, sizeof(tNum), "--");
                    Color tCol = (ps.batteryTempC >= 38.0f) ? tempCol : whiteCol;
                    cx += drawPillNum(tNum, cx, numBase, digH * pScale, fbNumTs * pScale, tCol) + 1.5f * sfs;
                    drawShadowText(uLbl, cx, txtBase, unitTs * pScale, unitCol, 0, 0.8f * sfs, 0.55f);
                }
            }
        }
    };

    // -------------------------------------------------------------
    // Performance Overlay (FPS Counter)
    // -------------------------------------------------------------
    if (mSettings.showFpsCounter && !mEditLayoutMode) {
        drawFpsPill();
    }

    // -------------------------------------------------------------
    // Exact Nintendo Wii Button & 9-Slice Window Primitives
    // (Matches PauseMenu.arc/pausemenu.brlyt, BackButton.arc/backbutton.brlyt,
    //  and SysInfoWindow.arc/sysinfowindow.brlyt 2-stage TEV shaders:
    //  tev0 = mix(fg, bg, I), tev1 = clamp(tev0 * vc * 2.0, 0, 1) + additive PicShine!)
    // -------------------------------------------------------------
    auto drawCap6Alpha = [&](float x0, float y0, float x1, float y1, smg_ui::TexId texId, const Color& col) -> bool {
        if (!hasSmgAssets || !smg.hasTex(texId)) return false;
        const auto& ti = smg.tex(texId);
        float bw = x1 - x0;
        float bh = y1 - y0;
        if (bw <= 1.0f || bh <= 1.0f) return false;
        float capW = std::min(bh * 0.5f, bw * 0.5f);
        float my = (y0 + y1) * 0.5f;
        drawSmgTexQuad(ti.glTex, x0, y0, x0 + capW, my, 0.0f, 0.0f, 1.0f, 1.0f, col, 12.0f, rgba(0, 0, 0, 1));
        if (x1 - capW > x0 + capW) {
            drawSmgTexQuad(ti.glTex, x0 + capW, y0, x1 - capW, my, 0.96f, 0.0f, 1.0f, 1.0f, col, 12.0f, rgba(0, 0, 0, 1));
        }
        drawSmgTexQuad(ti.glTex, x1 - capW, y0, x1, my, 1.0f, 0.0f, 0.0f, 1.0f, col, 12.0f, rgba(0, 0, 0, 1));
        drawSmgTexQuad(ti.glTex, x0, my, x0 + capW, y1, 0.0f, 1.0f, 1.0f, 0.0f, col, 12.0f, rgba(0, 0, 0, 1));
        if (x1 - capW > x0 + capW) {
            drawSmgTexQuad(ti.glTex, x0 + capW, my, x1 - capW, y1, 0.96f, 1.0f, 1.0f, 0.0f, col, 12.0f, rgba(0, 0, 0, 1));
        }
        drawSmgTexQuad(ti.glTex, x1 - capW, my, x1, y1, 1.0f, 1.0f, 0.0f, 0.0f, col, 12.0f, rgba(0, 0, 0, 1));
        return true;
    };

    auto drawCap6Glow = [&](float x0, float y0, float x1, float y1, smg_ui::TexId texId,
                            const Color& fgCol, const Color& bgCol,
                            float tr, float tg, float tb, float br, float bg, float bb,
                            bool additive = false) -> bool {
        if (!hasSmgAssets || !smg.hasTex(texId)) return false;
        const auto& ti = smg.tex(texId);
        float bw = x1 - x0;
        float bh = y1 - y0;
        if (bw <= 1.0f || bh <= 1.0f) return false;
        float capW = std::min(bh * 0.5f, bw * 0.5f);
        float my = (y0 + y1) * 0.5f;
        float mr = (tr + br) * 0.5f, mg = (tg + bg) * 0.5f, mb = (tb + bb) * 0.5f;
        // Top half (vc interpolates top -> mid)
        pushGlowQuad(ti.glTex, x0, y0, x0 + capW, my, 0.0f, 0.0f, 1.0f, 1.0f, bgCol, fgCol, tr, tg, tb, mr, mg, mb, additive);
        if (x1 - capW > x0 + capW) {
            pushGlowQuad(ti.glTex, x0 + capW, y0, x1 - capW, my, 0.99f, 0.0f, 1.0f, 1.0f, bgCol, fgCol, tr, tg, tb, mr, mg, mb, additive);
        }
        pushGlowQuad(ti.glTex, x1 - capW, y0, x1, my, 1.0f, 0.0f, 0.0f, 1.0f, bgCol, fgCol, tr, tg, tb, mr, mg, mb, additive);
        // Bottom half (vc interpolates mid -> bottom)
        pushGlowQuad(ti.glTex, x0, my, x0 + capW, y1, 0.0f, 1.0f, 1.0f, 0.0f, bgCol, fgCol, mr, mg, mb, br, bg, bb, additive);
        if (x1 - capW > x0 + capW) {
            pushGlowQuad(ti.glTex, x0 + capW, my, x1 - capW, y1, 0.99f, 1.0f, 1.0f, 0.0f, bgCol, fgCol, mr, mg, mb, br, bg, bb, additive);
        }
        pushGlowQuad(ti.glTex, x1 - capW, my, x1, y1, 1.0f, 1.0f, 0.0f, 0.0f, bgCol, fgCol, mr, mg, mb, br, bg, bb, additive);
        return true;
    };

    auto drawWiiBtn4 = [&](float x0, float y0, float x1, float y1, float borderPx,
                           const Color& rim, const Color& fill, float alpha,
                           bool shadow = true, bool pressed = false, bool shine = false) {
        float scP = pressed ? 1.05f : 1.0f; // Classic Wii press/hover swell (pausemenu.brlyt 1.00 -> 1.15)
        float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
        float hw = (x1 - x0) * 0.5f * scP, hh = (y1 - y0) * 0.5f * scP;
        float ax0 = cx - hw, ay0 = cy - hh, ax1 = cx + hw, ay1 = cy + hh;
        float bh = ay1 - ay0;
        // Exact pausemenu.brlyt PicFrame expansion (1.10x vertical + matching horizontal rim)
        float fy = std::max(borderPx * scP, bh * 0.05f);
        float fx = fy * 1.10f;
        Color cRim = {rim.r, rim.g, rim.b, rim.a * alpha};
        Color cFill = {fill.r, fill.g, fill.b, fill.a * alpha};

        // Exact pausemenu.brlyt vertex color * 2.0 (GX_CS_SCALE_2):
        //   Wait state:   TOP (150,200,255)*2  -> BOT (60,65,70)*2
        //   Hover/Active: TOP (50,60,70)*2     -> BOT (130,170,210)*2 (bottom cyan glow flip!)
        bool isWhiteFill = (fill.r > 0.85f && fill.g > 0.85f && fill.b > 0.85f);
        float tr, tg, tb, br, bg, bb;
        if (pressed) {
            tr = 0.58f; tg = 0.72f; tb = 0.88f;
            br = 1.08f; bg = 1.38f; bb = 1.72f;
        } else if (isWhiteFill) {
            tr = 1.176f; tg = 1.569f; tb = 2.000f;
            br = 0.471f; bg = 0.510f; bb = 0.549f;
        } else {
            // Glossy colored Wii pill (active tab, segment, primary CTA, Mario/Luigi, Gold)
            tr = 1.24f; tg = 1.34f; tb = 1.48f;
            br = 0.62f; bg = 0.70f; bb = 0.84f;
        }

        if (hasSmgAssets && smg.hasTex(smg_ui::TEX_BTN_A)) {
            if (shadow) {
                float sy = std::max(2.5f * uiScale, bh * (6.0f / 64.0f));
                float shx = hw * 0.035f, shy = hh * 0.05f;
                drawCap6Alpha(ax0 - shx, ay0 + sy - shy, ax1 + shx, ay1 + sy + shy,
                              smg_ui::TEX_BTN_A, rgba(0.0f, 0.0f, 0.0f, 0.24f * alpha));
            }
            // Layer 2: PicFrame (exact scale 1.10, fg=rim, bg=white, Mode 13 gloss & bevel!)
            Color frameBg = rgba(1.0f, 1.0f, 1.0f, alpha);
            drawCap6Glow(ax0 - fx, ay0 - fy, ax1 + fx, ay1 + fy, smg_ui::TEX_BTN_A,
                         cRim, frameBg, tr, tg, tb, br, bg, bb, false);
            // Layer 3: PicButton (exact inner capsule, fg=rim, bg=fill, Mode 13 gloss & bevel!)
            drawCap6Glow(ax0, ay0, ax1, ay1, smg_ui::TEX_BTN_A,
                         cRim, cFill, tr, tg, tb, br, bg, bb, false);
            // Layer 4: Additive PicShine cyan glow wave (blendMode=[1,4,1,3] from pausemenu.brlyt!)
            if (pressed || shine) {
                float shA = pressed ? 0.42f : 0.14f;
                Color cShine = rgba(0.0f, 1.0f, 1.0f, shA * alpha);
                drawCap6Glow(ax0 - fx * 0.6f, ay0 - fy * 0.6f, ax1 + fx * 0.6f, ay1 + fy * 0.6f,
                             smg_ui::TEX_BTN_A, cShine, cShine, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, true);
            }
        } else {
            float r = hh;
            if (shadow) drawRoundRect(ax0, ay0 + 3.0f * uiScale, ax1, ay1 + 3.0f * uiScale, r, rgba(0.0f, 0.0f, 0.0f, 0.26f * alpha));
            drawRoundRect(ax0 - fx, ay0 - fy, ax1 + fx, ay1 + fy, r + fy, cRim);
            drawRoundRect(ax0, ay0, ax1, ay1, r, cFill);
            drawRoundRect(ax0 + hh * 0.3f, ay0 + 2.0f, ax1 - hh * 0.3f, cy, hh * 0.45f, rgba(1.0f, 1.0f, 1.0f, 0.32f * alpha));
        }
    };

    auto drawWin9Alpha = [&](float x0, float y0, float x1, float y1, float cs, const Color& col) -> bool {
        if (!hasSmgAssets || !smg.hasTex(smg_ui::TEX_SYS_WINDOW)) return false;
        const auto& ti = smg.tex(smg_ui::TEX_SYS_WINDOW);
        float bw = x1 - x0, bh = y1 - y0;
        if (bw <= 2.0f || bh <= 2.0f) return false;
        float c = std::min(cs, std::min(bw * 0.5f, bh * 0.5f));
        drawSmgTexQuad(ti.glTex, x0, y0, x0 + c, y0 + c, 0.0f, 0.0f, 1.0f, 1.0f, col, 12.0f, rgba(0,0,0,1));
        drawSmgTexQuad(ti.glTex, x1 - c, y0, x1, y0 + c, 1.0f, 0.0f, 0.0f, 1.0f, col, 12.0f, rgba(0,0,0,1));
        drawSmgTexQuad(ti.glTex, x0, y1 - c, x0 + c, y1, 0.0f, 1.0f, 1.0f, 0.0f, col, 12.0f, rgba(0,0,0,1));
        drawSmgTexQuad(ti.glTex, x1 - c, y1 - c, x1, y1, 1.0f, 1.0f, 0.0f, 0.0f, col, 12.0f, rgba(0,0,0,1));
        if (x1 - c > x0 + c) {
            drawSmgTexQuad(ti.glTex, x0 + c, y0, x1 - c, y0 + c, 0.96f, 0.0f, 1.0f, 1.0f, col, 12.0f, rgba(0,0,0,1));
            drawSmgTexQuad(ti.glTex, x0 + c, y1 - c, x1 - c, y1, 0.96f, 1.0f, 1.0f, 0.0f, col, 12.0f, rgba(0,0,0,1));
        }
        if (y1 - c > y0 + c) {
            drawSmgTexQuad(ti.glTex, x0, y0 + c, x0 + c, y1 - c, 0.0f, 0.96f, 1.0f, 1.0f, col, 12.0f, rgba(0,0,0,1));
            drawSmgTexQuad(ti.glTex, x1 - c, y0 + c, x1, y1 - c, 1.0f, 0.96f, 0.0f, 1.0f, col, 12.0f, rgba(0,0,0,1));
        }
        if (x1 - c > x0 + c && y1 - c > y0 + c) {
            drawSmgTexQuad(ti.glTex, x0 + c, y0 + c, x1 - c, y1 - c, 0.96f, 0.96f, 1.0f, 1.0f, col, 12.0f, rgba(0,0,0,1));
        }
        return true;
    };

    auto drawWiiCard9 = [&](float x0, float y0, float x1, float y1, const Color& rim, const Color& fill, float alpha) {
        float cs = 16.0f * uiScale;
        float bp = 2.0f * uiScale;
        Color cRim = {rim.r, rim.g, rim.b, rim.a * alpha};
        Color cFill = {fill.r, fill.g, fill.b, fill.a * alpha};
        if (hasSmgAssets && smg.hasTex(smg_ui::TEX_SYS_WINDOW)) {
            const auto& ti = smg.tex(smg_ui::TEX_SYS_WINDOW);
            float bw = x1 - x0, bh = y1 - y0;
            float c = std::min(cs, std::min(bw * 0.5f, bh * 0.5f));
            drawWin9Alpha(x0, y0 + 4.0f * uiScale, x1, y1 + 4.0f * uiScale, cs, rgba(0.0f, 0.0f, 0.0f, 0.24f * alpha));
            // Real 9-slice SysInfoWindow Mode 13 bevel + soft pearl sheen (top -> bottom)
            float tr = 1.05f, tg = 1.08f, tb = 1.14f;
            float br = 0.90f, bg = 0.94f, bb = 0.98f;
            pushGlowQuad(ti.glTex, x0, y0, x0 + c, y0 + c, 0.0f, 0.0f, 1.0f, 1.0f, cFill, cRim, tr, tg, tb, tr, tg, tb);
            pushGlowQuad(ti.glTex, x1 - c, y0, x1, y0 + c, 1.0f, 0.0f, 0.0f, 1.0f, cFill, cRim, tr, tg, tb, tr, tg, tb);
            pushGlowQuad(ti.glTex, x0, y1 - c, x0 + c, y1, 0.0f, 1.0f, 1.0f, 0.0f, cFill, cRim, br, bg, bb, br, bg, bb);
            pushGlowQuad(ti.glTex, x1 - c, y1 - c, x1, y1, 1.0f, 1.0f, 0.0f, 0.0f, cFill, cRim, br, bg, bb, br, bg, bb);
            if (x1 - c > x0 + c) {
                pushGlowQuad(ti.glTex, x0 + c, y0, x1 - c, y0 + c, 0.96f, 0.0f, 1.0f, 1.0f, cFill, cRim, tr, tg, tb, tr, tg, tb);
                pushGlowQuad(ti.glTex, x0 + c, y1 - c, x1 - c, y1, 0.96f, 1.0f, 1.0f, 0.0f, cFill, cRim, br, bg, bb, br, bg, bb);
            }
            if (y1 - c > y0 + c) {
                pushGlowQuad(ti.glTex, x0, y0 + c, x0 + c, y1 - c, 0.0f, 0.96f, 1.0f, 1.0f, cFill, cRim, tr, tg, tb, br, bg, bb);
                pushGlowQuad(ti.glTex, x1 - c, y0 + c, x1, y1 - c, 1.0f, 0.96f, 0.0f, 1.0f, cFill, cRim, tr, tg, tb, br, bg, bb);
            }
            if (x1 - c > x0 + c && y1 - c > y0 + c) {
                pushGlowQuad(ti.glTex, x0 + c, y0 + c, x1 - c, y1 - c, 0.96f, 0.96f, 1.0f, 1.0f, cFill, cRim, tr, tg, tb, br, bg, bb);
            }
        } else {
            drawRoundRect(x0, y0 + 3.5f * uiScale, x1, y1 + 3.5f * uiScale, cs, rgba(0.0f, 0.0f, 0.0f, 0.22f * alpha));
            drawRoundRect(x0 - bp, y0 - bp, x1 + bp, y1 + bp, cs + bp, cRim);
            drawRoundRect(x0, y0, x1, y1, cs, cFill);
        }
    };

    auto drawWiiBackBtn = [&](float x0, float y0, float x1, float y1, const char* label, float alpha, bool pressed = false) {
        drawWiiBtn4(x0, y0, x1, y1, 2.8f * uiScale,
                    rgba(0.0f, 0.627f, 1.0f, 1.0f), rgba(1.0f, 1.0f, 1.0f, 1.0f),
                    alpha, true, pressed);
        float bh = y1 - y0;
        float cy = (y0 + y1) * 0.5f;
        float ax = x0 + bh * 0.52f;
        float ar = bh * 0.72f;
        if (!drawSmgIcon(smg_ui::TEX_ICON_BACK, ax, cy, ar, alpha,
                         rgba(0.0f, 0.39f, 1.0f, 1.0f), rgba(0.0f, 0.39f, 1.0f, 1.0f))) {
            drawChevron(ax, cy, ar * 0.34f, rgba(0.0f, 0.39f, 1.0f, alpha), 3.14159265f);
        }
        float txtCx = (ax + bh * 0.34f + x1) * 0.5f - 2.0f * uiScale;
        drawText(label, txtCx, cy + 6.5f * uiScale, 0.42f * uiScale, rgba(0.27f, 0.30f, 0.34f, alpha), 1);
    };

    auto drawWiiSwitch = [&](float x, float y, float swW, float swH, float anim, float alpha) {
        float t = std::max(0.0f, std::min(1.0f, anim));
        Color offRim = rgba(0.62f, 0.70f, 0.78f, 0.95f), onRim = rgba(0.0f, 0.52f, 0.88f, 1.0f);
        Color offBg  = rgba(0.82f, 0.86f, 0.91f, 1.0f),  onBg  = rgba(0.0f, 0.61f, 0.96f, 1.0f);
        Color rim = {offRim.r + (onRim.r - offRim.r) * t, offRim.g + (onRim.g - offRim.g) * t, offRim.b + (onRim.b - offRim.b) * t, 1.0f};
        Color bg  = {offBg.r  + (onBg.r  - offBg.r)  * t, offBg.g  + (onBg.g  - offBg.g)  * t, offBg.b  + (onBg.b  - offBg.b)  * t, 1.0f};
        drawWiiBtn4(x, y, x + swW, y + swH, 1.4f * uiScale, rim, bg, alpha, false, false);
        float pad = 2.5f * uiScale;
        float knobSz = swH - pad * 2.0f;
        float kx0 = x + pad + (swW - pad * 2.0f - knobSz) * t;
        drawCap6Alpha(kx0, y + pad, kx0 + knobSz, y + pad + knobSz, smg_ui::TEX_BTN_A, rgba(1.0f, 1.0f, 1.0f, alpha));
        if (!hasSmgAssets) {
            drawCircle(kx0 + knobSz * 0.5f, y + swH * 0.5f, knobSz * 0.5f, rgba(1.0f, 1.0f, 1.0f, alpha));
        }
    };

    auto drawWiiSeg = [&](float x0, float y0, float x1, float y1, const char** labels, int count, int activeIdx, float alpha) {
        drawWiiBtn4(x0, y0, x1, y1, 1.4f * uiScale,
                    rgba(0.55f, 0.72f, 0.86f, 0.90f), rgba(0.87f, 0.92f, 0.97f, 1.0f),
                    alpha, false, false);
        float segW = (x1 - x0) / (float)count;
        float cy = (y0 + y1) * 0.5f;
        for (int i = 0; i < count; i++) {
            float sx0 = x0 + i * segW;
            float sx1 = sx0 + segW;
            if (i == activeIdx) {
                drawWiiBtn4(sx0 + 2.0f * uiScale, y0 + 2.0f * uiScale, sx1 - 2.0f * uiScale, y1 - 2.0f * uiScale,
                            1.0f * uiScale, rgba(1.0f, 1.0f, 1.0f, 0.85f), rgba(0.0f, 0.59f, 0.96f, 1.0f),
                            alpha, false, false);
                drawText(labels[i], (sx0 + sx1) * 0.5f, cy + 5.5f * uiScale, 0.34f * uiScale, rgba(1.0f, 1.0f, 1.0f, alpha), 1);
            } else {
                drawText(labels[i], (sx0 + sx1) * 0.5f, cy + 5.5f * uiScale, 0.34f * uiScale, rgba(0.28f, 0.32f, 0.38f, alpha), 1);
                if (i > 0 && (i - 1) != activeIdx) {
                    drawRoundRect(sx0 - 0.5f, y0 + 8.0f * uiScale, sx0 + 0.5f, y1 - 8.0f * uiScale, 0.0f, rgba(0.45f, 0.60f, 0.75f, 0.35f * alpha));
                }
            }
        }
    };

    auto drawWiiSlider = [&](float tx0, float tx1, float midY, float frac, int dots, float alpha) {
        frac = std::max(0.0f, std::min(1.0f, frac));
        float th = 6.0f * uiScale;
        drawRoundRect(tx0, midY - th * 0.5f, tx1, midY + th * 0.5f, th * 0.5f, rgba(0.76f, 0.84f, 0.91f, alpha));
        float kx = tx0 + (tx1 - tx0) * frac;
        if (kx > tx0 + 1.0f) {
            drawRoundRect(tx0, midY - th * 0.5f, kx, midY + th * 0.5f, th * 0.5f, rgba(0.0f, 0.59f, 0.96f, alpha));
        }
        if (dots > 1) {
            for (int i = 0; i < dots; i++) {
                float dx = tx0 + ((float)i / (float)(dots - 1)) * (tx1 - tx0);
                drawCircle(dx, midY, 2.5f * uiScale, (dx <= kx) ? rgba(1, 1, 1, 0.9f * alpha) : rgba(0.48f, 0.62f, 0.75f, 0.7f * alpha));
            }
        }
        drawCircle(kx, midY + 1.5f * uiScale, 11.0f * uiScale, rgba(0.0f, 0.0f, 0.0f, 0.18f * alpha));
        drawCircle(kx, midY, 10.5f * uiScale, rgba(0.0f, 0.59f, 0.96f, alpha));
        drawCircle(kx, midY, 8.2f * uiScale, rgba(1.0f, 1.0f, 1.0f, alpha));
    };

    // Smooth fade-in for Pause Menu & Title Screen overlay buttons (matches PauseMenu Appear!)
    float tgtPause = (mDrawerAnim < 0.95f && liveHud.pauseMenuSelecting) ? 1.0f : 0.0f;
    mPauseBtnAnim += (tgtPause - mPauseBtnAnim) * (1.0f - expf((tgtPause > mPauseBtnAnim ? -16.0f : -30.0f) * dt));
    if (fabsf(mPauseBtnAnim - tgtPause) < 0.01f) mPauseBtnAnim = tgtPause;
    else mDirty = true;

    float tgtTitle = (mDrawerAnim < 0.95f && liveHud.onTitleScreen) ? 1.0f : 0.0f;
    mTitleBtnAnim += (tgtTitle - mTitleBtnAnim) * (1.0f - expf((tgtTitle > mTitleBtnAnim ? -14.0f : -30.0f) * dt));
    if (fabsf(mTitleBtnAnim - tgtTitle) < 0.01f) mTitleBtnAnim = tgtTitle;
    else mDirty = true;

    // 1. Title Screen: clean 4-layer glossy Wii Settings button (top-right, no icon!)
    if (mTitleBtnAnim > 0.02f && mDrawerAnim < 0.95f) {
        float btnW = 148.0f * uiScale;
        float btnH = 44.0f * uiScale;
        float bx1 = w - 24.0f * uiScale;
        float bx0 = bx1 - btnW;
        float by0 = 20.0f * uiScale;
        drawWiiBtn4(bx0, by0, bx1, by0 + btnH, 2.6f * uiScale,
                    rgba(0.0f, 0.627f, 1.0f, 1.0f), rgba(1.0f, 1.0f, 1.0f, 1.0f),
                    mTitleBtnAnim, true, mBtnCfgPressed, false);
        drawText("Settings", (bx0 + bx1) * 0.5f, by0 + btnH * 0.5f + 6.5f * uiScale + 1.2f * uiScale, 0.42f * uiScale,
                 rgba(0.0f, 0.0f, 0.0f, 0.20f * mTitleBtnAnim), 1);
        drawText("Settings", (bx0 + bx1) * 0.5f, by0 + btnH * 0.5f + 6.5f * uiScale, 0.42f * uiScale,
                 rgba(0.314f, 0.314f, 0.314f, mTitleBtnAnim), 1);
    }
    // Note: Pause Menu's Settings (+ Warp in Plus) button is now a REAL PauseMenu.arc LayoutActor
    // inside decomp/src/Game/Screen/PauseMenu.cpp (exact glow/reflection, animations, SFX, cursor on top!),
    // and PictureBook already renders Nintendo's real BackButton.arc via PictureBookCloseButton.cpp.

    // 3. Universal 3-second hold-to-skip cutscene indicator (3 authentic SMG Power Stars + elastic pop & sparkle bursts!)
    if (mDrawerAnim < 0.95f) {
        float skipProg = 0.0f;
        int skipFwd = 0;
        unsigned skipCount = 0;
        port_skip_indicator(&skipProg, &skipFwd, &skipCount);
        if (!mSkipCountInit) {
            mSkipSeenCount = skipCount;
            mSkipCountInit = true;
        } else if (skipCount != mSkipSeenCount) {
            mSkipSeenCount = skipCount;
            mSkipCompleteUntilNs = now + 520000000LL;
            mSkipCompletePop = 1.0f;
            for (int di = 0; di < 3; di++) mSkipStarPop[di] = 1.0f;
            mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
            mDirty = true;
        }

        bool completeFlash = (mSkipCompleteUntilNs != 0 && now < mSkipCompleteUntilNs);
        if (mSkipCompleteUntilNs != 0 && now >= mSkipCompleteUntilNs) {
            mSkipCompleteUntilNs = 0;
        }
        bool activeSkip = (skipProg > 0.005f) || (skipFwd != 0) || completeFlash;
        float tgtBlack = (skipFwd != 0) ? 1.0f : 0.0f;
        mSkipBlackFade += (tgtBlack - mSkipBlackFade) * (1.0f - expf((tgtBlack > mSkipBlackFade ? -30.0f : -8.0f) * dt));
        if (fabsf(mSkipBlackFade - tgtBlack) < 0.01f) mSkipBlackFade = tgtBlack;
        else mDirty = true;
        if (mSkipBlackFade > 0.01f) {
            addGradRect(0.0f, 0.0f, w, h, rgba(0.0f, 0.0f, 0.0f, mSkipBlackFade), rgba(0.0f, 0.0f, 0.0f, mSkipBlackFade));
        }

        float tgtSkipAlpha = activeSkip ? 1.0f : 0.0f;
        mSkipUiAlpha += (tgtSkipAlpha - mSkipUiAlpha) * (1.0f - expf((tgtSkipAlpha > mSkipUiAlpha ? -20.0f : -12.0f) * dt));
        if (fabsf(mSkipUiAlpha - tgtSkipAlpha) < 0.01f) mSkipUiAlpha = tgtSkipAlpha;
        else mDirty = true;

        float tgtPop = activeSkip ? 1.0f : 0.0f;
        mSkipPopScale += (tgtPop - mSkipPopScale) * (1.0f - expf((tgtPop > mSkipPopScale ? -16.0f : -14.0f) * dt));
        if (fabsf(mSkipPopScale - tgtPop) < 0.005f) mSkipPopScale = tgtPop;
        else mDirty = true;

        if (mSkipCompletePop > 0.0f) {
            mSkipCompletePop = std::max(0.0f, mSkipCompletePop - dt * 2.4f);
            mDirty = true;
        }
        for (int di = 0; di < 3; di++) {
            if (mSkipStarPop[di] > 0.0f) {
                mSkipStarPop[di] = std::max(0.0f, mSkipStarPop[di] - dt * 2.6f);
                mDirty = true;
            }
        }

        int litCount = 0;
        if (skipFwd != 0 || completeFlash || skipProg >= 0.999f) {
            litCount = 3;
        } else if (skipProg >= (2.0f / 3.0f)) {
            litCount = 2;
        } else if (skipProg >= (1.0f / 3.0f)) {
            litCount = 1;
        }
        if (skipProg > 0.005f && litCount > mSkipLastLit) {
            for (int di = mSkipLastLit; di < litCount && di < 3; di++) {
                mSkipStarPop[di] = 1.0f;
            }
            if (litCount < 3) {
                mobile_haptics::trigger(mobile_haptics::HapticType::Tick);
            }
        }
        mSkipLastLit = activeSkip ? litCount : 0;

        if (mSkipUiAlpha > 0.02f) {
            mDirty = true;
            bool allLit = (litCount >= 3);
            const char* skipLabel = (skipFwd != 0 || completeFlash) ? "SKIPPING" : "SKIP";
            float lblTs = 0.25f * uiScale;
            float lblW = measureUiText(skipLabel, lblTs);
            float starR = 6.4f * uiScale;
            float starStep = 17.5f * uiScale;
            float starsW = starStep * 2.0f + starR * 2.0f;
            float padL = 13.5f * uiScale;
            float padR = 12.5f * uiScale;
            float gap = 9.0f * uiScale;
            float basePillW = padL + lblW + gap + starsW + padR;
            float basePillH = 30.0f * uiScale;

            // SMG ease-out-back elastic overshoot on appear + celebratory Star-Get pulse on skip
            float t = std::max(0.0f, std::min(1.0f, mSkipPopScale));
            float c1 = 1.9f, c3 = c1 + 1.0f;
            float back = 1.0f + c3 * powf(t - 1.0f, 3.0f) + c1 * powf(t - 1.0f, 2.0f);
            float pop = (0.72f + 0.28f * back) * (1.0f + 0.14f * sinf(mSkipCompletePop * 3.14159265f));
            float pillW = basePillW * pop;
            float pillH = basePillH * pop;

            float cutoutInset = mSettings.showCameraCutout ? 0.0f : (42.0f * uiScale);
            float anchorRight = w - 24.0f * uiScale - cutoutInset;
            float anchorMidY = 26.0f * uiScale + basePillH * 0.5f;
            float px1 = anchorRight + (pillW - basePillW) * 0.5f;
            float px0 = px1 - pillW;
            float py0 = anchorMidY - pillH * 0.5f;
            float midY = anchorMidY;
            float s = uiScale * pop;

            Color rimCol = allLit ? rgba(1.0f, 0.85f, 0.22f, 0.98f) : rgba(0.32f, 0.72f, 0.96f, 0.90f);
            Color fillCol = allLit ? rgba(0.10f, 0.14f, 0.28f, 0.88f) : rgba(0.03f, 0.14f, 0.24f, 0.86f);
            if (!drawSmgCapsule(px0, py0, px1, py0 + pillH, smg_ui::TEX_BTN_C, rimCol, fillCol, mSkipUiAlpha, true)) {
                drawRoundRect(px0, py0, px1, py0 + pillH, pillH * 0.5f, rgba(rimCol.r, rimCol.g, rimCol.b, 0.78f * mSkipUiAlpha));
                float in = 1.2f * s;
                drawRoundRect(px0 + in, py0 + in, px1 - in, py0 + pillH - in, pillH * 0.5f - in,
                              rgba(fillCol.r, fillCol.g, fillCol.b, 0.88f * mSkipUiAlpha));
            }
            // Sweeping Wii PicShine reflection across capsule when skipping completes
            if (mSkipCompletePop > 0.01f) {
                drawPillShine(px0, py0, pillW, pillH, 1.0f - mSkipCompletePop, mSkipUiAlpha * 1.15f);
            }

            drawShadowText(skipLabel, px0 + padL * pop, py0 + 20.0f * s, lblTs * pop,
                           allLit ? rgba(1.0f, 0.96f, 0.70f, mSkipUiAlpha) : rgba(0.92f, 0.97f, 1.0f, mSkipUiAlpha),
                           0, 1.0f * s, 0.62f);

            float firstStarX = px0 + (padL + lblW + gap + starR) * pop;
            for (int di = 0; di < 3; di++) {
                float sx = firstStarX + di * (starStep * pop);
                float sy = midY;
                bool isLit = (di < litCount);
                float secFrac = (!allLit && skipProg > 0.0f) ? std::max(0.0f, std::min(1.0f, skipProg * 3.0f - (float)di)) : 0.0f;
                float sp = mSkipStarPop[di]; // 1 -> 0 over ~0.38s
                float e = 1.0f - sp;         // 0 -> 1

                if (allLit) {
                    // Playful out-of-phase Star-Get bob & gentle sway
                    sy += sinf(uiClock * 7.5f + (float)di * 1.4f) * (1.8f * s);
                }

                // Uncollected Power Star recessed slot
                drawStar(sx, sy, starR * pop * 1.14f, rgba(0.02f, 0.08f, 0.18f, 0.86f * mSkipUiAlpha), 0.0f);
                drawStar(sx, sy, starR * pop * 0.96f, rgba(0.32f, 0.62f, 0.86f, 0.42f * mSkipUiAlpha), 0.0f);
                drawStar(sx, sy, starR * pop * 0.68f, rgba(0.03f, 0.14f, 0.26f, 0.92f * mSkipUiAlpha), 0.0f);

                if (isLit) {
                    // Spin-in + elastic overshoot pop!
                    float bounce = (sp > 0.0f) ? (1.0f + 0.52f * sinf(e * 3.14159265f) * (1.0f - 0.30f * e)) : 1.0f;
                    float rot = (sp > 0.0f) ? (-0.75f * sp * sp) : (allLit ? sinf(uiClock * 4.5f + di * 1.1f) * 0.16f : 0.0f);
                    Color starGold = rgba(1.0f, 0.84f, 0.16f, 1.0f);
                    Color starRim  = rgba(0.38f, 0.22f, 0.04f, 1.0f);
                    Color starCore = rgba(1.0f, 0.98f, 0.82f, 1.0f);
                    drawSmgMiniStar(sx, sy, starR * pop * bounce, starGold, starRim, starCore, rot, mSkipUiAlpha);

                    // 4-point Cosmic Luma Sparkle burst shooting out when this star lights up!
                    if (sp > 0.02f) {
                        for (int k = 0; k < 4; k++) {
                            float ang = (float)k * 1.5707963f + 0.785398f + e * 0.6f;
                            float dist = starR * pop * (0.95f + 1.15f * e);
                            float sr = 3.8f * s * (1.0f - e * 0.7f);
                            float sa = (1.0f - e * e) * mSkipUiAlpha;
                            drawSparkle(sx + cosf(ang) * dist, sy + sinf(ang) * dist, sr,
                                        rgba(1.0f, 0.96f, 0.68f, sa), ang);
                        }
                    }
                } else if (secFrac > 0.01f) {
                    // Charging star: softly spins & fills with glowing cyan-gold Luma energy
                    float fillR = starR * pop * (0.30f + 0.68f * secFrac);
                    float rot = (1.0f - secFrac) * -0.45f + sinf(uiClock * 8.0f) * 0.06f;
                    Color chargeCol = rgba(0.38f + 0.62f * secFrac, 0.86f - 0.04f * secFrac, 1.0f - 0.78f * secFrac, 1.0f);
                    drawCircle(sx, sy, fillR * 1.35f, rgba(chargeCol.r, chargeCol.g, chargeCol.b, 0.30f * secFrac * mSkipUiAlpha));
                    drawStar(sx, sy, fillR, rgba(chargeCol.r, chargeCol.g, chargeCol.b, (0.45f + 0.55f * secFrac) * mSkipUiAlpha), rot);
                }
            }

            // Extra twinkling Luma sparkles orbiting the pill when skipping triggers
            if (allLit) {
                for (int k = 0; k < 3; k++) {
                    float phase = uiClock * 3.8f + k * 2.094f;
                    float tw = 0.45f + 0.55f * sinf(phase * 2.3f);
                    float lx = px0 + pillW * (0.20f + 0.30f * k) + cosf(phase) * 6.0f * s;
                    float ly = py0 + (k == 1 ? -2.0f : pillH + 1.5f) * s + sinf(phase) * 2.5f * s;
                    drawSparkle(lx, ly, 4.2f * s * tw, rgba(1.0f, 0.95f, 0.65f, 0.90f * mSkipUiAlpha * tw), phase * 0.5f);
                }
            }
        }
    }

    // 2. Starting Storybook (PrologueDemo): procedural SDF finger-tap symbol + concentric tap ripples!
    float tgtSbTap = (mDrawerAnim < 0.95f && sbActive && sbWaitTap && !port_has_controller()) ? 1.0f : 0.0f;
    mStorybookTapAnim += (tgtSbTap - mStorybookTapAnim) * (1.0f - expf((tgtSbTap > mStorybookTapAnim ? -14.0f : -22.0f) * dt));
    if (fabsf(mStorybookTapAnim - tgtSbTap) < 0.01f) mStorybookTapAnim = tgtSbTap;
    else mDirty = true;

    if (mStorybookTapAnim > 0.02f && mDrawerAnim < 0.95f) {
        mDirty = true; // Keep animating the tap bounce & ripple smoothly
        // Map normalized HUD coordinates into the centered HUD-safe box in ultrawide fullscreen mode
        float hudX = (float)vpX, hudY = (float)vpY, hudW = (float)vpW, hudH = (float)vpH;
        if (mSettings.aspectMode == 2 && hudH > 0.0f) {
            float hudAspect = port_is_4x3_aspect() ? (4.0f / 3.0f) : (16.0f / 9.0f);
            float dispAspect = hudW / hudH;
            if (dispAspect > hudAspect + 0.01f) {
                float boxW = hudH * hudAspect;
                hudX += (hudW - boxW) * 0.5f;
                hudW = boxW;
            }
        }
        float rawX = hudX + sbNormX * hudW;
        float rawY = hudY + sbNormY * hudH;
        float iconR = 32.0f * (hudH / 456.0f);
        iconR = std::max(30.0f * uiScale, std::min(58.0f * uiScale, iconR));
        float maxLift = iconR * 0.24f;
        // Center the full hand + ripples comfortably inside the frame (AButtonPosition sits at ~91% down,
        // which would clip the hand body off the bottom edge if aligned by the fingertip).
        float tapX = std::max(hudX + iconR * 1.15f, std::min(hudX + hudW - iconR * 1.15f, rawX));
        float desiredCenterY = rawY - hudH * 0.10f;
        float maxCenterY = hudY + hudH - iconR * 0.88f - maxLift;
        float handCenterY = std::max(hudY + iconR * 1.25f, std::min(maxCenterY, desiredCenterY));
        float tapY = handCenterY - iconR * 0.55f;

        // 1.4s repeating tap cycle: float -> tap down -> impact ripple -> lift
        float phase = (float)((now / 1000000LL) % 1400LL) / 1400.0f;
        float press = 0.0f;
        if (phase < 0.24f) {
            float u = phase / 0.24f;
            press = u * u * (3.0f - 2.0f * u);
        } else if (phase < 0.36f) {
            press = 1.0f;
        } else if (phase < 0.72f) {
            float u = (phase - 0.36f) / 0.36f;
            press = 1.0f - (u * u * (3.0f - 2.0f * u));
        }

        auto drawRipple = [&](float startPhase, float span, float maxR, float alphaScale) {
            float rp = phase - startPhase;
            if (rp < 0.0f) rp += 1.0f;
            if (rp >= 0.0f && rp < span) {
                float u = rp / span;
                float ease = 1.0f - (1.0f - u) * (1.0f - u);
                float r = iconR * (0.20f + ease * maxR);
                float fade = (1.0f - u) * (1.0f - u) * mStorybookTapAnim * alphaScale;
                float inner = std::max(0.55f, 1.0f - (0.14f - 0.06f * u));
                drawRing(tapX, tapY, r, inner, rgba(0.0f, 0.65f, 1.0f, 0.90f * fade));
                drawRing(tapX, tapY, r * 0.96f, std::min(0.95f, inner + 0.03f), rgba(1.0f, 1.0f, 1.0f, 0.75f * fade));
            }
        };
        drawRipple(0.22f, 0.56f, 0.98f, 1.0f);
        drawRipple(0.36f, 0.52f, 0.72f, 0.72f);

        // Soft glowing contact dot right as the finger strikes
        if (press > 0.4f) {
            float glowA = ((press - 0.4f) / 0.6f) * mStorybookTapAnim;
            drawCircle(tapX, tapY, iconR * 0.24f, rgba(0.0f, 0.68f, 1.0f, 0.40f * glowA));
            drawCircle(tapX, tapY, iconR * 0.12f, rgba(1.0f, 1.0f, 1.0f, 0.65f * glowA));
        }

        // Align the SDF fingertip (-0.17, -0.768) cleanly to (tapX, tapY) when pressed!
        float handScale = 1.0f - 0.09f * press;
        float r = iconR * handScale;
        float liftY = (1.0f - press) * maxLift;
        float handCx = tapX + 0.17f * r;
        float handCy = tapY + 0.768f * r + liftY;
        float shOfs = iconR * 0.08f + liftY * 0.22f;

        // 3-pass SDF rendering: drop shadow -> Wii sky-blue outline -> glossy white gloved hand
        addQuad(handCx - r + shOfs, handCy - r + shOfs, handCx + r + shOfs, handCy + r + shOfs,
                -1.0f, -1.0f, 1.0f, 1.0f, rgba(0.0f, 0.0f, 0.0f, 0.28f * mStorybookTapAnim), 14.0f, 2.0f);
        addQuad(handCx - r, handCy - r, handCx + r, handCy + r,
                -1.0f, -1.0f, 1.0f, 1.0f, rgba(0.0f, 0.627f, 1.0f, mStorybookTapAnim), 14.0f, 1.0f);
        addQuad(handCx - r, handCy - r, handCx + r, handCy + r,
                -1.0f, -1.0f, 1.0f, 1.0f, rgba(1.0f, 1.0f, 1.0f, mStorybookTapAnim), 14.0f, 0.0f);
    }

    // -------------------------------------------------------------
    // Draw Edit Layout Overlay (Authentic Super Mario Galaxy / Wii Style!)
    // Matches handleInput() geometry exactly (including cutoutInset & uiScale).
    // -------------------------------------------------------------
    if (mEditLayoutMode) {
        float cutoutInset = mSettings.showCameraCutout ? 0.0f : (42.0f * baseDpi);

        // Soft translucent scrim behind UI guides (controls already drawn live above!)
        drawRoundRect(0, 0, w, h, 0.0f, rgba(0.02f, 0.07f, 0.14f, 0.34f));

        if (mSettings.showControls) {
            auto drawDragTag = [&](float cx, float cy, const char* label, bool active) {
                float tw = measureUiText(label, 0.34f * uiScale) + 24.0f * uiScale;
                float th = 26.0f * uiScale;
                drawWiiCard9(cx - tw * 0.5f, cy - th * 0.5f, cx + tw * 0.5f, cy + th * 0.5f,
                             active ? rgba(1.0f, 0.88f, 0.22f, 1.0f) : rgba(0.0f, 0.627f, 1.0f, 0.95f),
                             rgba(0.97f, 0.99f, 1.0f, 0.96f), 1.0f);
                drawText(label, cx, cy + 5.5f * uiScale, 0.34f * uiScale, rgba(0.18f, 0.24f, 0.32f, 1.0f), 1);
            };

            // Individual draggable guides for Joystick, A, B, SPIN, Z, +, and Camera D-Pad
            ControlCoords ec = calcControlCoords(mSettings, w, h, scale, baseDpi);
            bool stickSel = (mDraggingCluster == 1);
            drawRing(ec.stickX, ec.stickY, 114.0f * scale, 0.955f,
                     stickSel ? rgba(1.0f, 0.88f, 0.22f, 0.96f) : rgba(0.28f, 0.82f, 1.0f, 0.88f));
            drawDragTag(ec.stickX, ec.stickY - 128.0f * scale, "Joystick", stickSel);

            auto drawBtnGuide = [&](float cx, float cy, float r, const char* tag, int id) {
                bool sel = (mDraggingCluster == id);
                drawRing(cx, cy, r + 6.0f * scale, 0.92f,
                         sel ? rgba(1.0f, 0.88f, 0.22f, 0.98f) : rgba(0.28f, 0.82f, 1.0f, 0.88f));
                drawDragTag(cx, cy - r - 18.0f * scale, tag, sel);
            };
            drawBtnGuide(ec.aX, ec.aY, ec.aR, "A", 8);
            drawBtnGuide(ec.bX, ec.bY, ec.bR, "B", 9);
            drawBtnGuide(ec.spinX, ec.spinY, ec.spinR, "SPIN", 10);
            drawBtnGuide(ec.zX, ec.zY, ec.zR, "Z", 11);
            drawBtnGuide(ec.plusX, ec.plusY, ec.plusR, "+", 12);

            // Camera D-Pad bounding outline
            if (mSettings.showDpad) {
                bool dpadSel = (mDraggingCluster == 3);
                drawRing(ec.dpadX, ec.dpadY, 74.0f * scale, 0.945f,
                         dpadSel ? rgba(1.0f, 0.88f, 0.22f, 0.96f) : rgba(0.28f, 0.82f, 1.0f, 0.88f));
                drawDragTag(ec.dpadX, ec.dpadY - 90.0f * scale, "Camera D-Pad", dpadSel);
            }
        }

        if (mSettings.showFpsCounter) {
            drawFpsPill();
            float fpsX, fpsY, fpsW, fpsH, fpsBaseW;
            computeFpsRect(screenW, screenH, fpsX, fpsY, fpsW, fpsH, fpsBaseW);
            (void)fpsBaseW;

            float pad = 4.0f * baseDpi;
            bool fpsSel = (mDraggingCluster == 4 || mDraggingCluster == 5);
            Color boxCol = fpsSel ? rgba(1.0f, 0.88f, 0.22f, 0.98f) : rgba(0.220f, 0.741f, 0.969f, 0.95f);
            float x0 = fpsX - pad, y0 = fpsY - pad, x1 = fpsX + fpsW + pad, y1 = fpsY + fpsH + pad;
            float stroke = 2.0f * baseDpi;
            drawLine(x0, y0, x1, y0, stroke, boxCol);
            drawLine(x1, y0, x1, y1, stroke, boxCol);
            drawLine(x1, y1, x0, y1, stroke, boxCol);
            drawLine(x0, y1, x0, y0, stroke, boxCol);

            // Bottom-right circular resize handle
            float hx = fpsX + fpsW + 2.0f * baseDpi;
            float hy = fpsY + fpsH + 2.0f * baseDpi;
            drawCircle(hx, hy, 11.5f * baseDpi, boxCol);
            drawCircle(hx, hy, 5.2f * baseDpi, rgba(1.0f, 1.0f, 1.0f, 1.0f));

            char fpsTag[32];
            int pct = (int)lroundf(mSettings.fpsScale * 100.0f);
            snprintf(fpsTag, sizeof(fpsTag), "FPS (%d%%)", pct);
            float labelY = (fpsY > 36.0f * baseDpi) ? (y0 - 10.0f * baseDpi) : (y1 + 22.0f * baseDpi);
            drawText(fpsTag, fpsX + fpsW * 0.5f, labelY, 0.34f * baseDpi, boxCol, 1);
        }

        // Authentic Wii-styled Top Bar Card (matches handleInput() exact hitbox rects!)
        float barW = std::min(w - 32.0f * uiScale, 460.0f * uiScale);
        float barH = 92.0f * uiScale;
        float barX0 = (w - barW) * 0.5f;
        float barY0 = 18.0f * uiScale;
        float btnW = 136.0f * uiScale;
        float btnH = 38.0f * uiScale;
        float btnGap = 18.0f * uiScale;
        float saveX0 = w * 0.5f - btnW - btnGap * 0.5f;
        float rstX0 = w * 0.5f + btnGap * 0.5f;
        float btnY0 = barY0 + barH - btnH - 12.0f * uiScale;

        drawWiiCard9(barX0, barY0, barX0 + barW, barY0 + barH,
                     rgba(0.0f, 0.627f, 1.0f, 0.96f), rgba(0.973f, 0.988f, 1.0f, 0.97f), 1.0f);
        drawText("Drag controls to move • Corner resizes FPS", w * 0.5f, barY0 + 27.0f * uiScale,
                 0.36f * uiScale, rgba(0.227f, 0.259f, 0.306f, 1.0f), 1);

        // Glossy Save Pill (Wii sky-blue)
        drawWiiBtn4(saveX0, btnY0, saveX0 + btnW, btnY0 + btnH, 2.2f * uiScale,
                    rgba(0.0f, 0.627f, 1.0f, 1.0f), rgba(0.0f, 0.55f, 0.94f, 1.0f),
                    1.0f, true, mEditSavePressed, true);
        drawText("Save", saveX0 + btnW * 0.5f, btnY0 + btnH * 0.5f + 6.0f * uiScale,
                 0.38f * uiScale, rgba(1.0f, 1.0f, 1.0f, 1.0f), 1);

        // Glossy Reset Pill (classic white Wii pill)
        drawWiiBtn4(rstX0, btnY0, rstX0 + btnW, btnY0 + btnH, 2.2f * uiScale,
                    rgba(0.0f, 0.627f, 1.0f, 0.95f), rgba(1.0f, 1.0f, 1.0f, 1.0f),
                    1.0f, true, mEditResetPressed, false);
        drawText("Reset", rstX0 + btnW * 0.5f, btnY0 + btnH * 0.5f + 6.0f * uiScale,
                 0.38f * uiScale, rgba(0.28f, 0.32f, 0.38f, 1.0f), 1);
    }

    // -------------------------------------------------------------
    // Animated Galaxy Boot / Loading Screen (smooth fade-out into game!)
    // -------------------------------------------------------------
    {
        float tgtLoad = mIsLoading ? 1.0f : 0.0f;
        if (mIsLoading) {
            mLoadingFade = 1.0f;
            mLoadingTime += dt;
            mDirty = true;
        } else if (mLoadingFade > 0.005f) {
            mLoadingFade += (tgtLoad - mLoadingFade) * (1.0f - expf(-9.0f * dt));
            if (mLoadingFade < 0.01f) mLoadingFade = 0.0f;
            mLoadingTime += dt;
            mDirty = true;
        }
    }

    // Reusable exact newest GalaxyMobile vector logo star + 3D tilted orbital ring
    // (100% procedural from ic_launcher_foreground.xml — requires zero game assets!)
    auto drawLogoStar = [&](float cx, float cy, float starR, float rot, float la) {
        const float sUnit = starR / 28.0f;
        const float ca = cosf(rot), sa = sinf(rot);

        auto pushGradTri = [&](float x0, float y0, const Color& c0,
                               float x1, float y1, const Color& c1,
                               float x2, float y2, const Color& c2) {
            setBatch(mFontTex, 0.0f, 0.0f, 0.0f);
            verts.push_back({x0, y0, 0.0f, 0.0f, c0.r, c0.g, c0.b, c0.a, 0.0f, 0.0f, 1.0f, 0.0f});
            verts.push_back({x1, y1, 0.0f, 0.0f, c1.r, c1.g, c1.b, c1.a, 0.0f, 0.0f, 1.0f, 0.0f});
            verts.push_back({x2, y2, 0.0f, 0.0f, c2.r, c2.g, c2.b, c2.a, 0.0f, 0.0f, 1.0f, 0.0f});
            mBatches.back().vertCount += 3;
        };
        auto hexC = [&](uint32_t rgb, float a) -> Color {
            return { ((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f, (rgb & 0xFF) / 255.0f, a * la };
        };
        auto lerpC = [](const Color& a, const Color& b, float u) -> Color {
            return { a.r + (b.r - a.r) * u, a.g + (b.g - a.g) * u, a.b + (b.b - a.b) * u, a.a + (b.a - a.a) * u };
        };
        auto xformStar = [&](float vx, float vy, float& ox, float& oy) {
            float lx = (vx - 54.0f) * sUnit;
            float ly = (vy - 55.5f) * sUnit;
            ox = cx + lx * ca - ly * sa;
            oy = cy + lx * sa + ly * ca;
        };

        // Soft halo matching the icon background glow
        drawCircle(cx, cy, starR * 1.18f, mPlusEdition ? hexC(0x67E8F9, 0.16f) : hexC(0xFDE047, 0.16f));
        drawCircle(cx, cy, starR * 0.85f, mPlusEdition ? hexC(0x818CF8, 0.10f) : hexC(0xF59E0B, 0.08f));

        // Exact tilted 3D orbital ring (rx=28.5, ry=9.2, tilt=-24°)
        const float ringTilt = -0.418879f;
        const float rtc = cosf(ringTilt), rts = sinf(ringTilt);
        const float rOuterX = 28.8f * sUnit, rOuterY = 9.4f * sUnit;
        const float rInnerX = 25.0f * sUnit, rInnerY = 6.7f * sUnit;
        Color backCol0  = mPlusEdition ? hexC(0x0E7490, 0.96f) : hexC(0xBD7712, 0.96f);
        Color backCol1  = mPlusEdition ? hexC(0x5B5CE6, 0.96f) : hexC(0xDDA026, 0.96f);
        Color backCol2  = mPlusEdition ? hexC(0xBE185D, 0.96f) : hexC(0x9A5B08, 0.96f);
        Color frontCol0 = mPlusEdition ? hexC(0x67E8F9, 1.00f) : hexC(0xFFE073, 1.00f);
        Color frontCol1 = mPlusEdition ? hexC(0xA5B4FC, 1.00f) : hexC(0xFFF7D0, 1.00f);
        Color frontCol2 = mPlusEdition ? hexC(0xF472B6, 1.00f) : hexC(0xE59819, 1.00f);

        auto ringGrad = [&](float u, bool front) -> Color {
            const Color& c0 = front ? frontCol0 : backCol0;
            const Color& c1 = front ? frontCol1 : backCol1;
            const Color& c2 = front ? frontCol2 : backCol2;
            return (u < 0.5f) ? lerpC(c0, c1, u * 2.0f) : lerpC(c1, c2, (u - 0.5f) * 2.0f);
        };
        auto emitRingHalf = [&](float aStart, float aEnd, bool front) {
            const int segs = 36;
            for (int s = 0; s < segs; s++) {
                float f0 = (float)s / (float)segs;
                float f1 = (float)(s + 1) / (float)segs;
                float a0 = aStart + (aEnd - aStart) * f0;
                float a1 = aStart + (aEnd - aStart) * f1;
                auto rpt = [&](float ang, float rx, float ry, float& ox, float& oy) {
                    float ex = cosf(ang) * rx;
                    float ey = sinf(ang) * ry;
                    ox = cx + ex * rtc - ey * rts;
                    oy = cy + ex * rts + ey * rtc;
                };
                float ox0, oy0, ix0, iy0, ox1, oy1, ix1, iy1;
                rpt(a0, rOuterX, rOuterY, ox0, oy0);
                rpt(a0, rInnerX, rInnerY, ix0, iy0);
                rpt(a1, rOuterX, rOuterY, ox1, oy1);
                rpt(a1, rInnerX, rInnerY, ix1, iy1);
                float u0 = std::max(0.0f, std::min(1.0f, (cosf(a0) + 1.0f) * 0.5f));
                float u1 = std::max(0.0f, std::min(1.0f, (cosf(a1) + 1.0f) * 0.5f));
                Color c0 = ringGrad(u0, front);
                Color c1 = ringGrad(u1, front);
                pushGradTri(ox0, oy0, c0, ox1, oy1, c1, ix1, iy1, c1);
                pushGradTri(ox0, oy0, c0, ix1, iy1, c1, ix0, iy0, c0);
                if (front) {
                    float hx0, hy0, hx1, hy1, hix0, hiy0, hix1, hiy1;
                    rpt(a0, rInnerX + (rOuterX - rInnerX) * 0.88f, rInnerY + (rOuterY - rInnerY) * 0.88f, hx0, hy0);
                    rpt(a1, rInnerX + (rOuterX - rInnerX) * 0.88f, rInnerY + (rOuterY - rInnerY) * 0.88f, hx1, hy1);
                    rpt(a0, rInnerX + (rOuterX - rInnerX) * 0.56f, rInnerY + (rOuterY - rInnerY) * 0.56f, hix0, hiy0);
                    rpt(a1, rInnerX + (rOuterX - rInnerX) * 0.56f, rInnerY + (rOuterY - rInnerY) * 0.56f, hix1, hiy1);
                    Color hc = hexC(0xFFFFFF, 0.52f);
                    pushGradTri(hx0, hy0, hc, hx1, hy1, hc, hix1, hiy1, hc);
                    pushGradTri(hx0, hy0, hc, hix1, hiy1, hc, hix0, hiy0, hc);
                }
            }
        };

        emitRingHalf(3.14159265f, 6.28318530f, false);

        struct FacetDef { float sx, sy, c1x, c1y, mx, my, c2x, c2y, ex, ey; uint32_t colIn, colOut; };
        static const FacetDef kFacets[10] = {
            { 54.00f,36.25f, 54.66f,36.25f, 55.33f,37.59f, 59.19f,45.42f, 59.19f,45.42f, 0xFFFCE5, 0xFFD863 },
            { 60.32f,46.80f, 61.02f,47.31f, 61.98f,47.45f, 70.62f,48.70f, 72.31f,49.55f, 0xFFD25A, 0xEAA01C },
            { 72.31f,49.55f, 72.52f,50.18f, 71.44f,51.23f, 65.19f,57.32f, 64.23f,58.82f, 0xFFE67D, 0xF5B32B },
            { 64.23f,58.82f, 63.96f,59.64f, 64.13f,60.60f, 65.60f,69.21f, 65.32f,71.08f, 0xEC9815, 0xB86305 },
            { 65.32f,71.08f, 64.78f,71.47f, 63.45f,70.77f, 55.73f,66.71f, 54.00f,66.25f, 0xF8B72E, 0xC67108 },
            { 54.00f,66.25f, 53.14f,66.25f, 52.27f,66.71f, 44.55f,70.77f, 42.68f,71.08f, 0xD8810A, 0x9B4B04 },
            { 42.68f,71.08f, 42.15f,70.69f, 42.40f,69.21f, 43.87f,60.60f, 43.77f,58.82f, 0xF5B630, 0xC67208 },
            { 43.77f,58.82f, 43.51f,58.00f, 42.81f,57.32f, 36.56f,51.23f, 35.69f,49.55f, 0xFFE175, 0xE89E1C },
            { 35.69f,49.55f, 35.89f,48.92f, 37.38f,48.70f, 46.02f,47.45f, 47.68f,46.80f, 0xFFF3AE, 0xF7BC37 },
            { 47.68f,46.80f, 48.38f,46.29f, 48.81f,45.42f, 52.67f,37.59f, 54.00f,36.25f, 0xFFFFFF, 0xFFE885 },
        };
        struct QuadSeg { float p0x, p0y, cx, cy, p1x, p1y; };
        static const QuadSeg kRimSegs[10] = {
            { 52.67f,37.59f, 54.00f,34.90f, 55.33f,37.59f },
            { 59.19f,45.42f, 60.05f,47.17f, 61.98f,47.45f },
            { 70.62f,48.70f, 73.59f,49.13f, 71.44f,51.23f },
            { 65.19f,57.32f, 63.80f,58.68f, 64.13f,60.60f },
            { 65.60f,69.21f, 66.11f,72.17f, 63.45f,70.77f },
            { 55.73f,66.71f, 54.00f,65.80f, 52.27f,66.71f },
            { 44.55f,70.77f, 41.89f,72.17f, 42.40f,69.21f },
            { 43.87f,60.60f, 44.20f,58.68f, 42.81f,57.32f },
            { 36.56f,51.23f, 34.41f,49.13f, 37.38f,48.70f },
            { 46.02f,47.45f, 47.95f,47.17f, 48.81f,45.42f },
        };
        auto emitQuadFan = [&](const QuadSeg& qs, const Color& cCenter, const Color& cEdge, int sub) {
            float prevX, prevY;
            xformStar(qs.p0x, qs.p0y, prevX, prevY);
            for (int k = 1; k <= sub; k++) {
                float u = (float)k / (float)sub;
                float iu = 1.0f - u;
                float qx = iu * iu * qs.p0x + 2.0f * iu * u * qs.cx + u * u * qs.p1x;
                float qy = iu * iu * qs.p0y + 2.0f * iu * u * qs.cy + u * u * qs.p1y;
                float wx, wy;
                xformStar(qx, qy, wx, wy);
                pushGradTri(cx, cy, cCenter, prevX, prevY, cEdge, wx, wy, cEdge);
                prevX = wx; prevY = wy;
            }
        };
        auto emitLineFan = [&](float x0, float y0, float x1, float y1, const Color& cCenter, const Color& cEdge) {
            float ax, ay, bx, by;
            xformStar(x0, y0, ax, ay);
            xformStar(x1, y1, bx, by);
            pushGradTri(cx, cy, cCenter, ax, ay, cEdge, bx, by, cEdge);
        };

        Color rimWhite = hexC(0xFFF6C2, 0.92f);
        for (int i = 0; i < 10; i++) {
            const QuadSeg& qs = kRimSegs[i];
            const QuadSeg& qn = kRimSegs[(i + 1) % 10];
            auto expPt = [](float vx, float vy, float& ox, float& oy) {
                ox = 54.0f + (vx - 54.0f) * 1.035f;
                oy = 55.5f + (vy - 55.5f) * 1.035f;
            };
            QuadSeg rs;
            expPt(qs.p0x, qs.p0y, rs.p0x, rs.p0y);
            expPt(qs.cx,  qs.cy,  rs.cx,  rs.cy);
            expPt(qs.p1x, qs.p1y, rs.p1x, rs.p1y);
            float n0x, n0y; expPt(qn.p0x, qn.p0y, n0x, n0y);
            emitQuadFan(rs, rimWhite, rimWhite, 5);
            emitLineFan(rs.p1x, rs.p1y, n0x, n0y, rimWhite, rimWhite);
        }

        for (int i = 0; i < 10; i++) {
            const FacetDef& fd = kFacets[i];
            const QuadSeg& qs = kRimSegs[i];
            const QuadSeg& qn = kRimSegs[(i + 1) % 10];
            Color cIn  = hexC(fd.colIn,  1.0f);
            Color cOut = hexC(fd.colOut, 1.0f);
            auto qMid = [](const QuadSeg& q, bool firstHalf) -> QuadSeg {
                float mx = 0.25f * q.p0x + 0.5f * q.cx + 0.25f * q.p1x;
                float my = 0.25f * q.p0y + 0.5f * q.cy + 0.25f * q.p1y;
                if (firstHalf) return { q.p0x, q.p0y, 0.5f * (q.p0x + q.cx), 0.5f * (q.p0y + q.cy), mx, my };
                return { mx, my, 0.5f * (q.cx + q.p1x), 0.5f * (q.cy + q.p1y), q.p1x, q.p1y };
            };
            QuadSeg hA = qMid(qs, false);
            QuadSeg hB = qMid(qn, true);
            emitQuadFan(hA, cIn, cOut, 4);
            emitLineFan(hA.p1x, hA.p1y, hB.p0x, hB.p0y, cIn, cOut);
            emitQuadFan(hB, cIn, cOut, 4);
        }

        auto drawStarEllipse = [&](float ecx, float ecy, float rx, float ry, const Color& col) {
            float ccx, ccy;
            xformStar(ecx, ecy, ccx, ccy);
            const int segs = 16;
            for (int s = 0; s < segs; s++) {
                float a0 = (float)s * (6.2831853f / (float)segs);
                float a1 = (float)(s + 1) * (6.2831853f / (float)segs);
                float x0, y0, x1, y1;
                xformStar(ecx + cosf(a0) * rx, ecy + sinf(a0) * ry, x0, y0);
                xformStar(ecx + cosf(a1) * rx, ecy + sinf(a1) * ry, x1, y1);
                pushGradTri(ccx, ccy, col, x0, y0, col, x1, y1, col);
            }
        };
        Color eyeCol   = hexC(0x0F172A, 1.00f);
        Color glintCol = hexC(0xFFFFFF, 0.95f);
        drawStarEllipse(50.95f, 55.10f, 1.44f, 3.25f, eyeCol);
        drawStarEllipse(57.05f, 55.10f, 1.44f, 3.25f, eyeCol);
        drawStarEllipse(50.44f, 53.62f, 0.54f, 0.92f, glintCol);
        drawStarEllipse(56.54f, 53.62f, 0.54f, 0.92f, glintCol);

        emitRingHalf(0.0f, 3.14159265f, true);
    };

    if (mLoadingFade > 0.01f && !mSetupOpen) {
        float la = std::max(0.0f, std::min(1.0f, mLoadingFade));
        addGradRect(0.0f, 0.0f, w, h, rgba(0.0f, 0.0f, 0.0f, la), rgba(0.0f, 0.0f, 0.0f, la));
        drawLogoStar(w - 78.0f * uiScale, h - 72.0f * uiScale, 44.0f * uiScale, mLoadingTime * 1.35f, la);
    }

    // -------------------------------------------------------------
    // Redesigned Super Mario Galaxy Wii Settings Overlay
    // (Single-column ice-white Wii cards, 4-layer pausemenu.brlyt buttons,
    //  BackButton.arc header button, uniform MessageFont26.brfnt,
    //  cerulean #006886 top & bottom Stagebase bands)
    // -------------------------------------------------------------
    if (mDrawerAnim > 0.02f) {
        float oa = std::max(0.0f, std::min(1.0f, mDrawerAnim));
        float slideY = (1.0f - oa) * 18.0f * uiScale;
        auto sc = [&](Color c) { c.a *= oa; return c; };

        // Clean soft dimmed backdrop letting the live game breathe subtly behind
        addGradRect(0.0f, 0.0f, w, h,
                    rgba(0.04f, 0.11f, 0.19f, (liveHud.inGame ? 0.76f : 0.98f) * oa),
                    rgba(0.07f, 0.17f, 0.28f, (liveHud.inGame ? 0.84f : 0.99f) * oa));

        // Exact Nintendo Wii Palette (from pausemenu.brlyt & sysinfowindow.brlyt)
        const Color cBlue       = rgba(0.0f, 0.59f, 0.96f, 1.0f);   // Active Wii sky-blue
        const Color cRimBlue    = rgba(0.0f, 0.627f, 1.0f, 0.92f);  // #00A0FF button/card rim
        const Color cCardWhite  = rgba(0.973f, 0.988f, 1.0f, 0.97f);// #F8FCFF ice-white card
        const Color cGoldRim    = rgba(0.96f, 0.77f, 0.08f, 0.95f); // Power Star gold accent
        const Color cGoldFill   = rgba(1.0f, 0.95f, 0.74f, 1.0f);
        const Color cDangerRim  = rgba(0.86f, 0.26f, 0.28f, 0.92f);
        const Color cDangerFill = rgba(0.99f, 0.91f, 0.91f, 1.0f);
        const Color cOkRim      = rgba(0.16f, 0.68f, 0.36f, 0.92f);
        const Color cInk        = sc(rgba(0.227f, 0.259f, 0.306f, 1.0f)); // #3A424E charcoal
        const Color cMuted      = sc(rgba(0.38f, 0.45f, 0.53f, 1.0f));    // slate subtitle
        const Color cDivider    = sc(rgba(0.71f, 0.82f, 0.92f, 0.80f));   // soft ice hairline
        const Color cStageBand  = rgba(0.0f, 0.408f, 0.525f, 1.0f * oa); // #006886 PicStagebase
        const Color cStageLine  = rgba(0.43f, 0.82f, 1.0f, 0.76f * oa);

        float topBarH = 60.0f * uiScale;
        float botBarH = 48.0f * uiScale;
        float tabStripH = 52.0f * uiScale;
        float deckTopY = topBarH + tabStripH + 8.0f * uiScale;
        float deckBotY = h - botBarH - 10.0f * uiScale;
        float visibleDeckH = std::max(1.0f, deckBotY - deckTopY);

        float colW = std::min(w - 48.0f * uiScale, 740.0f * uiScale);
        float colX0 = (w - colW) * 0.5f;
        float colX1 = colX0 + colW;
        float padX = 24.0f * uiScale;
        float rowH = 54.0f * uiScale * (1.0f + std::max(0.0f, mSettings.fontScale - 1.0f) * 0.35f);
        uiFontMul = mSettings.fontScale;
        float swW = 54.0f * uiScale, swH = 28.0f * uiScale;

        // Allow scrolling from anywhere vertically across the card zone
        mDeckLeftX = 0.0f;
        mDeckTopY = deckTopY;
        mDeckBottomY = deckBotY;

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

        auto drawPillLabelBtn = [&](float x0, float y0, float x1, float y1, const char* label, bool active,
                                    const Color& rim, const Color& fill, const Color& txtCol, float txtScale = 0.34f) {
            drawWiiBtn4(x0, y0, x1, y1, active ? 1.8f * uiScale : 1.6f * uiScale, rim, fill, oa, true, false, active);
            Color tc = txtCol;
            tc.a *= oa;
            drawText(label, (x0 + x1) * 0.5f, (y0 + y1) * 0.5f + 5.5f * uiScale, txtScale * uiScale, tc, 1);
        };

        auto drawRowDivider = [&](float x0, float x1, float y) {
            drawRoundRect(x0 + 20.0f * uiScale, y, x1 - 20.0f * uiScale, y + 1.5f * uiScale, 0.0f, cDivider);
        };

        auto drawRowSegHits = [&](float sx0, float sy0, float sx1, float sy1, int count, int kind, const int* mapIdx = nullptr) {
            float segW = (sx1 - sx0) / (float)count;
            for (int i = 0; i < count; i++) {
                int arg = mapIdx ? mapIdx[i] : i;
                pushDeckHit(sx0 + i * segW, sy0, sx0 + (i + 1) * segW, sy1, kind, arg);
            }
        };

        auto drawGroupHeader = [&](float y, const char* title) {
            drawText(title, colX0 + 14.0f * uiScale, y + 16.0f * uiScale, 0.31f * uiScale, sc(rgba(0.68f, 0.88f, 1.0f, 0.95f)), 0);
        };

        // ---------------------------------------------------------
        // A. Scrollable Single-Column Content Area (hardware scissor-clipped!)
        // ---------------------------------------------------------
        {
            int scY0 = std::max(0, (int)floorf(h - deckBotY));
            int scY1 = std::min(screenH, (int)ceilf(h - deckTopY));
            setScissorRect(true, 0, scY0, screenW, std::max(0, scY1 - scY0));
        }
        if (mWarpMenuOpen) {
            int matchingIdx[64];
            int matchingCount = 0;
            for (int i = 0; i < kNumGalaxies && matchingCount < 64; i++) {
                if (mWarpCategoryIndex == 0 || kGalaxies[i].category == mWarpCategoryIndex) {
                    matchingIdx[matchingCount++] = i;
                }
            }
            float wRowH = 62.0f * uiScale;
            float cardPad = 8.0f * uiScale;
            float totalH = cardPad * 2.0f + matchingCount * wRowH + 16.0f * uiScale;
            mWarpMaxScroll = std::max(0.0f, totalH - visibleDeckH);
            if (fabsf(mWarpScrollY - mWarpScrollTarget) > 0.5f) {
                mWarpScrollY += (mWarpScrollTarget - mWarpScrollY) * (1.0f - expf(-18.0f * dt));
                mDirty = true;
            } else {
                mWarpScrollY = mWarpScrollTarget;
            }
            mWarpScrollY = std::max(0.0f, std::min(mWarpScrollY, mWarpMaxScroll));
            mWarpScrollTarget = std::max(0.0f, std::min(mWarpScrollTarget, mWarpMaxScroll));

            float cardY0 = deckTopY + slideY + 6.0f * uiScale - mWarpScrollY;
            float cardH = cardPad * 2.0f + matchingCount * wRowH;
            drawWiiCard9(colX0, cardY0, colX1, cardY0 + cardH, cRimBlue, cCardWhite, oa);

            for (int m = 0; m < matchingCount; m++) {
                int gi = matchingIdx[m];
                float ry = cardY0 + cardPad + m * wRowH;
                if (ry + wRowH < deckTopY - 24.0f || ry > deckBotY + 24.0f) continue;
                if (m > 0) drawRowDivider(colX0, colX1, ry);
                bool isSel = (mWarpSelectedGalaxy == gi);
                if (isSel) {
                    drawRoundRect(colX0 + 8.0f * uiScale, ry + 4.0f * uiScale, colX1 - 8.0f * uiScale, ry + wRowH - 4.0f * uiScale,
                                  10.0f * uiScale, sc(rgba(0.88f, 0.95f, 1.0f, 0.95f)));
                }
                drawText(kGalaxies[gi].displayName, colX0 + padX, ry + 27.0f * uiScale, 0.39f * uiScale, isSel ? sc(cBlue) : cInk, 0);
                drawText(kCategoryNames[kGalaxies[gi].category], colX0 + padX, ry + 46.0f * uiScale, 0.28f * uiScale, cMuted, 0);
                pushDeckHit(colX0 + 8.0f * uiScale, ry, colX1 - 280.0f * uiScale, ry + wRowH, HIT_WARP_CARD, gi);

                // Inline Star 1..6 pills + Warp button on right
                float warpBtnW = 76.0f * uiScale;
                float warpX1 = colX1 - 18.0f * uiScale;
                float warpX0 = warpX1 - warpBtnW;
                float btnY0 = ry + (wRowH - 32.0f * uiScale) * 0.5f;
                float btnY1 = btnY0 + 32.0f * uiScale;
                drawPillLabelBtn(warpX0, btnY0, warpX1, btnY1, "Warp", isSel,
                                 isSel ? cGoldRim : cRimBlue, isSel ? cBlue : rgba(1, 1, 1, 1),
                                 isSel ? rgba(1, 1, 1, 1) : rgba(0.24f, 0.28f, 0.34f, 1), 0.33f);
                pushDeckHit(warpX0, btnY0 - 4.0f * uiScale, warpX1, btnY1 + 4.0f * uiScale, HIT_WARP_QUICK, gi);

                int maxSc = kGalaxies[gi].maxScenarios;
                float stW = 28.0f * uiScale;
                float stGap = 5.0f * uiScale;
                float stStart = warpX0 - 14.0f * uiScale - maxSc * stW - (maxSc - 1) * stGap;
                for (int s = 1; s <= maxSc; s++) {
                    float sx0 = stStart + (s - 1) * (stW + stGap);
                    bool sAct = isSel && (mWarpSelectedScenario == s);
                    char sBuf[8];
                    snprintf(sBuf, sizeof(sBuf), "%d", s);
                    drawPillLabelBtn(sx0, btnY0, sx0 + stW, btnY1, sBuf, sAct,
                                     sAct ? cBlue : rgba(0.62f, 0.76f, 0.88f, 0.9f),
                                     sAct ? cBlue : rgba(0.92f, 0.96f, 1.0f, 1.0f),
                                     sAct ? rgba(1, 1, 1, 1) : rgba(0.28f, 0.34f, 0.42f, 1.0f), 0.32f);
                    pushDeckHit(sx0, btnY0 - 4.0f * uiScale, sx0 + stW, btnY1 + 4.0f * uiScale, HIT_WARP_SCENARIO, gi, s);
                }
            }

            if (mWarpMaxScroll > 1.0f) {
                float thumbH = std::max(28.0f * uiScale, visibleDeckH * (visibleDeckH / totalH));
                float thumbY = deckTopY + (mWarpScrollY / mWarpMaxScroll) * (visibleDeckH - thumbH);
                drawRoundRect(colX1 + 10.0f * uiScale, thumbY, colX1 + 15.0f * uiScale, thumbY + thumbH, 2.5f * uiScale, rgba(1, 1, 1, 0.55f * oa));
            }
        } else if (mPadMapOpen) {
            mPadScrollY = std::max(0.0f, std::min(mPadScrollY, mPadMaxScroll));
            mPadScrollTarget = std::max(0.0f, std::min(mPadScrollTarget, mPadMaxScroll));
            if (fabsf(mPadScrollY - mPadScrollTarget) > 0.5f) {
                mPadScrollY += (mPadScrollTarget - mPadScrollY) * (1.0f - expf(-18.0f * dt));
                mDirty = true;
            } else {
                mPadScrollY = mPadScrollTarget;
            }

            float curY = deckTopY + slideY + 4.0f * uiScale - mPadScrollY;
            float baseContentY = curY;

            auto beginPadGroup = [&](const char* title, const char* rightHint, float bodyH) -> float {
                if (title && title[0]) {
                    if (curY + 24.0f * uiScale >= deckTopY - 24.0f && curY <= deckBotY + 24.0f) {
                        drawGroupHeader(curY, title);
                        if (rightHint && rightHint[0]) {
                            drawText(rightHint, colX1 - 14.0f * uiScale, curY + 16.0f * uiScale, 0.27f * uiScale, sc(rgba(0.76f, 0.90f, 1.0f, 0.85f)), 2);
                        }
                    }
                    curY += 24.0f * uiScale;
                }
                float cardY = curY;
                if (cardY + bodyH >= deckTopY - 24.0f && cardY <= deckBotY + 24.0f) {
                    drawWiiCard9(colX0, cardY, colX1, cardY + bodyH, cRimBlue, cCardWhite, oa);
                }
                curY += bodyH + 16.0f * uiScale;
                return cardY;
            };

            char lastHint[64];
            if (mPadLastInputLabel[0]) snprintf(lastHint, sizeof(lastHint), "Last: %s", mPadLastInputLabel);
            else snprintf(lastHint, sizeof(lastHint), "Tap a slot to remap");
            float yBtn = beginPadGroup("Buttons & Actions", lastHint, kPadActionCount * rowH);
            float slotW = 114.0f * uiScale;
            float slotGap = 10.0f * uiScale;
            float s1x1 = colX1 - padX, s1x0 = s1x1 - slotW;
            float s0x1 = s1x0 - slotGap, s0x0 = s0x1 - slotW;
            for (int a = 0; a < kPadActionCount; a++) {
                float ry = yBtn + a * rowH;
                if (ry + rowH < deckTopY - 20.0f || ry > deckBotY + 20.0f) continue;
                if (a > 0) drawRowDivider(colX0, colX1, ry);
                float midY = ry + rowH * 0.5f;
                drawText(kPadActionLabels[a], colX0 + padX, midY + 6.0f * uiScale, 0.37f * uiScale, cInk, 0);
                float by0 = midY - 17.0f * uiScale, by1 = midY + 17.0f * uiScale;
                for (int sl = 0; sl < kPadBindSlots; sl++) {
                    float bx0 = (sl == 0) ? s0x0 : s1x0;
                    float bx1 = (sl == 0) ? s0x1 : s1x1;
                    bool listening = (mPadListenAction == a && mPadListenSlot == sl);
                    int32_t code = mSettings.padBindings[a][sl];
                    char bLbl[32];
                    if (listening) snprintf(bLbl, sizeof(bLbl), "Press...");
                    else padBindName(code, bLbl, sizeof(bLbl));
                    bool isSet = (code != PAD_BIND_NONE);
                    Color rim = listening ? cGoldRim : (isSet ? cRimBlue : rgba(0.68f, 0.78f, 0.88f, 0.85f));
                    Color fill = listening ? cGoldFill : (isSet ? rgba(0.92f, 0.97f, 1.0f, 1.0f) : rgba(0.96f, 0.97f, 0.99f, 1.0f));
                    Color tc = listening ? rgba(0.28f, 0.16f, 0.02f, 1.0f) : (isSet ? rgba(0.10f, 0.30f, 0.52f, 1.0f) : rgba(0.48f, 0.54f, 0.62f, 1.0f));
                    drawPillLabelBtn(bx0, by0, bx1, by1, bLbl, listening, rim, fill, tc, 0.31f);
                    pushDeckHit(bx0, by0 - 4.0f * uiScale, bx1, by1 + 4.0f * uiScale, HIT_PAD_BIND_SLOT, a, sl);
                }
            }

            float yStk = beginPadGroup("Sticks & Triggers", nullptr, 7 * rowH);
            auto drawPadSeg = [&](float ry, bool div, const char* label, float segW, const char** opts, int count, int activeIdx, int hitKind) {
                if (ry + rowH < deckTopY - 20.0f || ry > deckBotY + 20.0f) return;
                if (div) drawRowDivider(colX0, colX1, ry);
                float midY = ry + rowH * 0.5f;
                drawText(label, colX0 + padX, midY + 6.0f * uiScale, 0.39f * uiScale, cInk, 0);
                float sx1 = colX1 - padX, sx0 = sx1 - segW;
                float sy0 = midY - 17.0f * uiScale, sy1 = midY + 17.0f * uiScale;
                drawWiiSeg(sx0, sy0, sx1, sy1, opts, count, activeIdx, oa);
                drawRowSegHits(sx0, sy0 - 4.0f * uiScale, sx1, sy1 + 4.0f * uiScale, count, hitKind);
            };
            auto drawPadSlider = [&](float ry, bool div, const char* label, const char* valTxt, float frac, int hitKind) {
                if (ry + rowH < deckTopY - 20.0f || ry > deckBotY + 20.0f) return;
                if (div) drawRowDivider(colX0, colX1, ry);
                float midY = ry + rowH * 0.5f;
                drawText(label, colX0 + padX, midY + 6.0f * uiScale, 0.39f * uiScale, cInk, 0);
                float tx1 = colX1 - padX - 74.0f * uiScale;
                float tx0 = tx1 - 210.0f * uiScale;
                drawWiiSlider(tx0, tx1, midY, frac, 0, oa);
                drawText(valTxt, colX1 - padX, midY + 5.5f * uiScale, 0.34f * uiScale, sc(cBlue), 2);
                pushDeckHit(tx0 - 14.0f * uiScale, ry + 4.0f * uiScale, tx1 + 14.0f * uiScale, ry + rowH - 4.0f * uiScale, hitKind, 0, 0, tx0, tx1);
            };
            auto drawPadToggle = [&](float ry, bool div, const char* label, float anim, int hitKind) {
                if (ry + rowH < deckTopY - 20.0f || ry > deckBotY + 20.0f) return;
                if (div) drawRowDivider(colX0, colX1, ry);
                float midY = ry + rowH * 0.5f;
                drawText(label, colX0 + padX, midY + 6.0f * uiScale, 0.39f * uiScale, cInk, 0);
                drawWiiSwitch(colX1 - padX - swW, midY - swH * 0.5f, swW, swH, anim, oa);
                pushDeckHit(colX0 + 8.0f * uiScale, ry, colX1 - 8.0f * uiScale, ry + rowH, hitKind);
            };
            static const char* kSwapLbl[2] = { "Normal", "Swap L/R" };
            drawPadSeg(yStk + 0 * rowH, false, "Stick Layout", 216.0f * uiScale, kSwapLbl, 2, mSettings.padSwapSticks ? 1 : 0, HIT_SEG_PAD_STICK_SWAP);
            static const char* kRsMode[3] = { "Pointer", "Camera", "Off" };
            drawPadSeg(yStk + 1 * rowH, true, "Right Stick", 264.0f * uiScale, kRsMode, 3, std::max(0, std::min(2, mSettings.padRightStickMode)), HIT_SEG_PAD_RS_MODE);
            char dzL[16], dzR[16], trTxt[16];
            snprintf(dzL, sizeof(dzL), "%d%%", (int)lroundf(mSettings.padLeftDeadzone * 100.0f));
            snprintf(dzR, sizeof(dzR), "%d%%", (int)lroundf(mSettings.padRightDeadzone * 100.0f));
            snprintf(trTxt, sizeof(trTxt), "%d%%", (int)lroundf(mSettings.padTriggerThreshold * 100.0f));
            drawPadSlider(yStk + 2 * rowH, true, "Left Deadzone",     dzL,   (mSettings.padLeftDeadzone - 0.05f) / 0.40f, HIT_SLIDER_PAD_L_DZ);
            drawPadSlider(yStk + 3 * rowH, true, "Right Deadzone",    dzR,   (mSettings.padRightDeadzone - 0.05f) / 0.40f, HIT_SLIDER_PAD_R_DZ);
            drawPadSlider(yStk + 4 * rowH, true, "Trigger Threshold", trTxt, (mSettings.padTriggerThreshold - 0.10f) / 0.75f, HIT_SLIDER_PAD_TRIG);
            drawPadToggle(yStk + 5 * rowH, true, "Invert Right Stick X", mSwAnimInvertRightX, HIT_TOGGLE_PAD_INV_RX);
            drawPadToggle(yStk + 6 * rowH, true, "Invert Right Stick Y", mSwAnimInvertRightY, HIT_TOGGLE_PAD_INV_RY);

            float totalPadH = (curY - baseContentY) + 10.0f * uiScale;
            mPadMaxScroll = std::max(0.0f, totalPadH - visibleDeckH);
            mPadScrollY = std::max(0.0f, std::min(mPadScrollY, mPadMaxScroll));
            mPadScrollTarget = std::max(0.0f, std::min(mPadScrollTarget, mPadMaxScroll));
            if (mPadMaxScroll > 1.0f) {
                float thumbH = std::max(28.0f * uiScale, visibleDeckH * (visibleDeckH / totalPadH));
                float thumbY = deckTopY + (mPadScrollY / mPadMaxScroll) * (visibleDeckH - thumbH);
                drawRoundRect(colX1 + 10.0f * uiScale, thumbY, colX1 + 15.0f * uiScale, thumbY + thumbH, 2.5f * uiScale, rgba(1, 1, 1, 0.55f * oa));
            }
        } else {
            mDrawerScrollY = std::max(0.0f, std::min(mDrawerScrollY, mSettingsMaxScroll));
            mDrawerScrollTarget = std::max(0.0f, std::min(mDrawerScrollTarget, mSettingsMaxScroll));
            if (fabsf(mDrawerScrollY - mDrawerScrollTarget) > 0.5f) {
                mDrawerScrollY += (mDrawerScrollTarget - mDrawerScrollY) * (1.0f - expf(-18.0f * dt));
                mDirty = true;
            } else {
                mDrawerScrollY = mDrawerScrollTarget;
            }

            float curY = deckTopY + slideY + 4.0f * uiScale - mDrawerScrollY;
            float baseContentY = curY;

            // Helper: draw one ice-white grouped card containing N uniform rows!
            auto beginGroup = [&](const char* title, float bodyH) -> float {
                if (title && title[0]) {
                    if (curY + 24.0f * uiScale >= deckTopY - 24.0f && curY <= deckBotY + 24.0f) {
                        drawGroupHeader(curY, title);
                    }
                    curY += 24.0f * uiScale;
                }
                float cardY = curY;
                if (cardY + bodyH >= deckTopY - 24.0f && cardY <= deckBotY + 24.0f) {
                    drawWiiCard9(colX0, cardY, colX1, cardY + bodyH, cRimBlue, cCardWhite, oa);
                }
                curY += bodyH + 16.0f * uiScale;
                return cardY;
            };

            auto drawRowToggle = [&](float ry, bool div, const char* label, const char* sub, float anim, int hitKind, int hitArg = 0) {
                if (div) drawRowDivider(colX0, colX1, ry);
                float midY = ry + rowH * 0.5f;
                if (sub && sub[0]) {
                    drawText(label, colX0 + padX, ry + 23.0f * uiScale, 0.38f * uiScale, cInk, 0);
                    drawText(sub,   colX0 + padX, ry + 41.0f * uiScale, 0.27f * uiScale, cMuted, 0);
                } else {
                    drawText(label, colX0 + padX, midY + 6.0f * uiScale, 0.40f * uiScale, cInk, 0);
                }
                drawWiiSwitch(colX1 - padX - swW, midY - swH * 0.5f, swW, swH, anim, oa);
                pushDeckHit(colX0 + 8.0f * uiScale, ry, colX1 - 8.0f * uiScale, ry + rowH, hitKind, hitArg);
            };

            auto drawRowSeg = [&](float ry, bool div, const char* label, float segW, const char** opts, int count, int activeIdx, int hitKind, const int* mapArg = nullptr) {
                if (div) drawRowDivider(colX0, colX1, ry);
                float midY = ry + rowH * 0.5f;
                drawText(label, colX0 + padX, midY + 6.0f * uiScale, 0.40f * uiScale, cInk, 0);
                float sx1 = colX1 - padX;
                float sx0 = sx1 - segW;
                float sy0 = midY - 17.0f * uiScale, sy1 = midY + 17.0f * uiScale;
                drawWiiSeg(sx0, sy0, sx1, sy1, opts, count, activeIdx, oa);
                drawRowSegHits(sx0, sy0 - 4.0f * uiScale, sx1, sy1 + 4.0f * uiScale, count, hitKind, mapArg);
            };

            auto drawRowSlider = [&](float ry, bool div, const char* label, const char* valTxt, float frac, int dots, int hitKind) {
                if (div) drawRowDivider(colX0, colX1, ry);
                float midY = ry + rowH * 0.5f;
                drawText(label, colX0 + padX, midY + 6.0f * uiScale, 0.40f * uiScale, cInk, 0);
                float tx1 = colX1 - padX - 78.0f * uiScale;
                float tx0 = tx1 - 210.0f * uiScale;
                drawWiiSlider(tx0, tx1, midY, frac, dots, oa);
                drawText(valTxt, colX1 - padX, midY + 5.5f * uiScale, 0.34f * uiScale, sc(cBlue), 2);
                pushDeckHit(tx0 - 14.0f * uiScale, ry + 4.0f * uiScale, tx1 + 14.0f * uiScale, ry + rowH - 4.0f * uiScale, hitKind, 0, 0, tx0, tx1);
            };

            auto drawRowAction = [&](float ry, bool div, const char* label, const char* sub, const char* btnLbl, bool primary, int hitKind, int hitArg = 0, float btnW = 136.0f) {
                if (div) drawRowDivider(colX0, colX1, ry);
                float midY = ry + rowH * 0.5f;
                if (sub && sub[0]) {
                    drawText(label, colX0 + padX, ry + 23.0f * uiScale, 0.38f * uiScale, cInk, 0);
                    drawText(sub,   colX0 + padX, ry + 41.0f * uiScale, 0.27f * uiScale, cMuted, 0);
                } else {
                    drawText(label, colX0 + padX, midY + 6.0f * uiScale, 0.40f * uiScale, cInk, 0);
                }
                float bx1 = colX1 - padX;
                float bx0 = bx1 - btnW * uiScale;
                float by0 = midY - 17.0f * uiScale, by1 = midY + 17.0f * uiScale;
                drawPillLabelBtn(bx0, by0, bx1, by1, btnLbl, primary,
                                 primary ? cBlue : cRimBlue, primary ? cBlue : rgba(1, 1, 1, 1),
                                 primary ? rgba(1, 1, 1, 1) : rgba(0.24f, 0.28f, 0.34f, 1), 0.34f);
                pushDeckHit(bx0 - 4.0f * uiScale, ry + 2.0f * uiScale, bx1 + 4.0f * uiScale, ry + rowH - 2.0f * uiScale, hitKind, hitArg);
            };

            auto drawRowDualAction = [&](float ry, bool div, const char* label, const char* lblA, bool primA, int kindA, const char* lblB, int kindB) {
                if (div) drawRowDivider(colX0, colX1, ry);
                float midY = ry + rowH * 0.5f;
                drawText(label, colX0 + padX, midY + 6.0f * uiScale, 0.40f * uiScale, cInk, 0);
                float bw = 112.0f * uiScale;
                float gap = 10.0f * uiScale;
                float b1x1 = colX1 - padX, b1x0 = b1x1 - bw;
                float b0x1 = b1x0 - gap,   b0x0 = b0x1 - bw;
                float by0 = midY - 17.0f * uiScale, by1 = midY + 17.0f * uiScale;
                drawPillLabelBtn(b0x0, by0, b0x1, by1, lblA, primA,
                                 primA ? cBlue : cRimBlue, primA ? cBlue : rgba(1, 1, 1, 1),
                                 primA ? rgba(1, 1, 1, 1) : rgba(0.24f, 0.28f, 0.34f, 1), 0.33f);
                drawPillLabelBtn(b1x0, by0, b1x1, by1, lblB, false,
                                 cRimBlue, rgba(1, 1, 1, 1), rgba(0.24f, 0.28f, 0.34f, 1), 0.33f);
                pushDeckHit(b0x0, by0 - 4.0f * uiScale, b0x1, by1 + 4.0f * uiScale, kindA);
                pushDeckHit(b1x0, by0 - 4.0f * uiScale, b1x1, by1 + 4.0f * uiScale, kindB);
            };

            auto drawRiivolutionGroup = [&]() {
                int modCount = port_mods_count();
                int shown = std::min(modCount, 6);
                int rows = 1 + shown;
                float y0 = beginGroup("Riivolution Mods", rows * rowH);
                int enabledCount = 0;
                for (int i = 0; i < modCount; i++) {
                    PortModInfo info{};
                    if (port_mods_get(i, &info) && info.enabled) enabledCount++;
                }
                char sub[64];
                if (modCount == 0) snprintf(sub, sizeof(sub), "No mods installed yet");
                else snprintf(sub, sizeof(sub), "%d installed, %d enabled (restart to apply)", modCount, enabledCount);
                drawRowAction(y0, false, "Mod Studio", sub, "Open", true, HIT_OPEN_MOD_INSTALLER, 0, 110.0f);
                for (int i = 0; i < shown; i++) {
                    PortModInfo info{};
                    if (!port_mods_get(i, &info)) continue;
                    char mSub[64];
                    snprintf(mSub, sizeof(mSub), "%d files%s", info.fileCount, info.enabled != info.activeAtBoot ? " - restart pending" : "");
                    drawRowToggle(y0 + (i + 1) * rowH, true, info.name, mSub, info.enabled ? 1.0f : 0.0f, HIT_TOGGLE_MOD, i);
                }
            };

            if (mInstallerMode == 0) {
                if (mSettingsTab == 0) {
                    // ---------- Controls ----------
                    float y = beginGroup("Touch Controls", 7 * rowH);
                    drawRowToggle(y + 0 * rowH, false, "On-Screen Controls", nullptr, mSwAnimShowControls, HIT_TOGGLE_SHOW_CONTROLS);
                    drawRowToggle(y + 1 * rowH, true,  "Camera D-Pad",       nullptr, mSwAnimShowDpad,     HIT_TOGGLE_SHOW_DPAD);
                    static const char* kSide[2] = { "Left", "Right" };
                    drawRowSeg(y + 2 * rowH, true, "D-Pad Side", 180.0f * uiScale, kSide, 2, mSettings.dpadOnRight ? 1 : 0, HIT_SEG_DPAD_SIDE);
                    static const char* kStick[2] = { "Dynamic", "Fixed" };
                    drawRowSeg(y + 3 * rowH, true, "Stick Mode", 200.0f * uiScale, kStick, 2, mSettings.dynamicStick ? 0 : 1, HIT_SEG_STICK_MODE);
                    static const char* kOp[4] = { "25%", "50%", "75%", "100%" };
                    int opIdx = (mSettings.opacity < 0.37f) ? 0 : (mSettings.opacity < 0.62f) ? 1 : (mSettings.opacity < 0.87f) ? 2 : 3;
                    drawRowSeg(y + 4 * rowH, true, "Opacity", 272.0f * uiScale, kOp, 4, opIdx, HIT_SEG_OPACITY);
                    static const char* kSz[3] = { "Small", "Normal", "Large" };
                    int szIdx = (mSettings.scale < 0.92f) ? 0 : (mSettings.scale < 1.12f) ? 1 : 2;
                    drawRowSeg(y + 5 * rowH, true, "Button Size", 240.0f * uiScale, kSz, 3, szIdx, HIT_SEG_BTN_SIZE);
                    drawRowDualAction(y + 6 * rowH, true, "Touch Layout", "Edit Layout", true, HIT_LAYOUT_EDIT, "Reset", HIT_LAYOUT_RESET);

                    float y2 = beginGroup("Pointer & Motion", 4 * rowH);
                    static const char* kRs[3] = { "Pointer", "Camera", "Off" };
                    drawRowSeg(y2 + 0 * rowH, false, "Right Stick", 264.0f * uiScale, kRs, 3, std::max(0, std::min(2, mSettings.padRightStickMode)), HIT_SEG_RIGHT_STICK_MODE);
                    char sVal[16];
                    snprintf(sVal, sizeof(sVal), "%.2fx", mSettings.rightStickSensitivity);
                    drawRowSlider(y2 + 1 * rowH, true, "Pointer Speed", sVal, (mSettings.rightStickSensitivity - 0.50f) / 2.50f, 0, HIT_SLIDER_SENSITIVITY);
                    drawRowToggle(y2 + 2 * rowH, true, "Pointer Passthrough", "Move pointer through buttons & stick", mSwAnimPointerPassthrough, HIT_TOGGLE_POINTER_PASSTHROUGH);
                    static const char* kTilt[2] = { "Gyro", "Stick" };
                    drawRowSeg(y2 + 3 * rowH, true, "Tilt Galaxies", 180.0f * uiScale, kTilt, 2, mSettings.gyroTilt ? 0 : 1, HIT_SEG_TILT_MODE);

                    mobile_haptics::VibDevice vibDevs[8];
                    int vibCount = mobile_haptics::getDevices(vibDevs, 8);
                    int selCtrlIdx = -1;
                    if (mSettings.vibDeviceId > 0) {
                        for (int i = 0; i < vibCount; i++) {
                            if (vibDevs[i].id == mSettings.vibDeviceId) { selCtrlIdx = i; break; }
                        }
                        if (selCtrlIdx < 0 && mSettings.vibDeviceName[0]) {
                            for (int i = 0; i < vibCount; i++) {
                                if (strcmp(vibDevs[i].name, mSettings.vibDeviceName) == 0) { selCtrlIdx = i; break; }
                            }
                        }
                    }
                    bool savedCtrlDisconnected = (mSettings.vibDeviceId > 0 && selCtrlIdx < 0);
                    int vibRows = 3 + (savedCtrlDisconnected ? 1 : 0) + (vibCount > 0 ? vibCount : 1);
                    float yv = beginGroup("Vibration & Haptics", vibRows * rowH);
                    drawRowToggle(yv + 0 * rowH, false, "Vibration & Haptics", "Rumble, button clicks, and UI taps", mSwAnimHaptics, HIT_TOGGLE_HAPTICS);

                    auto drawVibSelectRow = [&](float ry, bool div, const char* title, const char* sub, bool selected, int hitArg, bool showTest, bool interactive) {
                        if (div) drawRowDivider(colX0, colX1, ry);
                        float midY = ry + rowH * 0.5f;
                        char dispTitle[44];
                        size_t tlen = strlen(title);
                        if (tlen > 36) {
                            memcpy(dispTitle, title, 33);
                            memcpy(dispTitle + 33, "...", 4);
                        } else {
                            memcpy(dispTitle, title, tlen + 1);
                        }
                        if (sub && sub[0]) {
                            drawText(dispTitle, colX0 + padX, ry + 23.0f * uiScale, 0.37f * uiScale, interactive ? cInk : cMuted, 0);
                            drawText(sub,       colX0 + padX, ry + 41.0f * uiScale, 0.26f * uiScale, cMuted, 0);
                        } else {
                            drawText(dispTitle, colX0 + padX, midY + 6.0f * uiScale, 0.39f * uiScale, interactive ? cInk : cMuted, 0);
                        }
                        if (!interactive) return;
                        float selW = 96.0f * uiScale;
                        float bx1 = colX1 - padX;
                        float bx0 = bx1 - selW;
                        float by0 = midY - 17.0f * uiScale, by1 = midY + 17.0f * uiScale;
                        if (showTest) {
                            float testW = 82.0f * uiScale;
                            float gap = 8.0f * uiScale;
                            float tx1 = bx0 - gap;
                            float tx0 = tx1 - testW;
                            drawPillLabelBtn(tx0, by0, tx1, by1, "Test", false,
                                             cRimBlue, rgba(1, 1, 1, 1), rgba(0.24f, 0.28f, 0.34f, 1), 0.32f);
                            pushDeckHit(tx0 - 2.0f * uiScale, ry + 2.0f * uiScale, tx1 + 2.0f * uiScale, ry + rowH - 2.0f * uiScale, HIT_VIB_TEST, 0);
                        }
                        drawPillLabelBtn(bx0, by0, bx1, by1, selected ? "Active" : "Select", selected,
                                         selected ? cBlue : cRimBlue, selected ? cBlue : rgba(1, 1, 1, 1),
                                         selected ? rgba(1, 1, 1, 1) : rgba(0.24f, 0.28f, 0.34f, 1), 0.32f);
                        pushDeckHit(bx0 - 2.0f * uiScale, ry + 2.0f * uiScale, bx1 + 2.0f * uiScale, ry + rowH - 2.0f * uiScale, HIT_VIB_SELECT, hitArg);
                    };

                    char autoLabel[96];
                    mobile_haptics::getActiveDeviceLabel(-1, "", autoLabel, sizeof(autoLabel));
                    char autoSub[112];
                    if (strncmp(autoLabel, "Auto (", 6) == 0) {
                        size_t al = strlen(autoLabel);
                        if (al > 7 && autoLabel[al - 1] == ')') {
                            snprintf(autoSub, sizeof(autoSub), "Using: %.*s", (int)(al - 7), autoLabel + 6);
                        } else {
                            snprintf(autoSub, sizeof(autoSub), "%s", autoLabel);
                        }
                    } else {
                        snprintf(autoSub, sizeof(autoSub), "Using: %s", autoLabel);
                    }

                    int vr = 1;
                    drawVibSelectRow(yv + (vr++) * rowH, true, "Auto", autoSub, (mSettings.vibDeviceId == -1), -1, true, true);
                    drawVibSelectRow(yv + (vr++) * rowH, true, "Phone", "Built-in phone vibrator", (mSettings.vibDeviceId == 0), 0, false, true);
                    if (savedCtrlDisconnected) {
                        const char* savedNm = mSettings.vibDeviceName[0] ? mSettings.vibDeviceName : "Saved Controller";
                        drawVibSelectRow(yv + (vr++) * rowH, true, savedNm, "Disconnected - falls back to Auto", true, -1, false, true);
                    }
                    if (vibCount > 0) {
                        for (int i = 0; i < vibCount; i++) {
                            char cSub[64];
                            snprintf(cSub, sizeof(cSub), "Controller ID %d - Rumble ready", vibDevs[i].id);
                            drawVibSelectRow(yv + (vr++) * rowH, true, vibDevs[i].name, cSub, (selCtrlIdx == i), i + 1, false, true);
                        }
                    } else {
                        drawVibSelectRow(yv + (vr++) * rowH, true, "No vibrating controller detected", "Connect a rumble gamepad to choose it here", false, 0, false, false);
                    }

                    float y3 = beginGroup("Physical Controller", 2 * rowH);
                    drawRowAction(y3 + 0 * rowH, false, "Controller Mapping", "Buttons, sticks, deadzones & triggers", "Configure", true, HIT_OPEN_PAD_MAP, 0, 128.0f);
                    static const char* kPadSwap[2] = { "Normal", "Swap L/R" };
                    drawRowSeg(y3 + 1 * rowH, true, "Stick Layout", 216.0f * uiScale, kPadSwap, 2, mSettings.padSwapSticks ? 1 : 0, HIT_SEG_PAD_STICK_SWAP);
                } else if (mSettingsTab == 1) {
                    // ---------- Display ----------
                    float y = beginGroup("Screen & Quality", 7 * rowH);
                    static const char* kAsp[3] = { "16:9", "4:3", "Full" };
                    drawRowSeg(y + 0 * rowH, false, "Aspect Ratio", 252.0f * uiScale, kAsp, 3, std::max(0, std::min(2, mSettings.aspectMode)), HIT_SEG_ASPECT_MODE);
                    drawRowToggle(y + 1 * rowH, true, "Camera Cutout", "Extend image into punch-hole area", mSwAnimCameraCutout, HIT_TOGGLE_CAMERA_CUTOUT);
                    // Display order: SD(4), 720p(0), 900p(1), 1080p(2), Ultra(3)
                    static const char* kResLbl[5] = { "SD", "720p", "900p", "1080p", "Ultra" };
                    static const int kResMap[5] = { 4, 0, 1, 2, 3 };
                    int dispIdx = 3;
                    for (int k = 0; k < 5; k++) if (kResMap[k] == mSettings.graphicsPreset) dispIdx = k;
                    drawRowSeg(y + 2 * rowH, true, "Resolution", 320.0f * uiScale, kResLbl, 5, dispIdx, HIT_SEG_RESOLUTION, kResMap);
                    drawRowToggle(y + 3 * rowH, true, "HD UI & Textures", "Sharp upscaled HUD and icons", mSwAnimHdUi, HIT_TOGGLE_HD_UI);
                    drawRowToggle(y + 4 * rowH, true, "Wii Remote Splash", "Show safety screen on startup", mSwAnimWiiStrap, HIT_TOGGLE_WII_STRAP);
                    {
                        float ry = y + 5 * rowH;
                        drawRowDivider(colX0, colX1, ry);
                        float midY = ry + rowH * 0.5f;
                        char hLbl[36];
                        snprintf(hLbl, sizeof(hLbl), "HUD Position (%d%%)", (int)lroundf(mSettings.hudSpread * 100.0f));
                        drawText(hLbl, colX0 + padX, midY + 6.0f * uiScale, 0.40f * uiScale, cInk, 0);
                        float bw = 58.0f * uiScale, rstW = 68.0f * uiScale, gap = 8.0f * uiScale;
                        float ox1 = colX1 - padX, ox0 = ox1 - bw;
                        float rx1 = ox0 - gap,    rx0 = rx1 - rstW;
                        float ix1 = rx0 - gap,    ix0 = ix1 - bw;
                        float by0 = midY - 17.0f * uiScale, by1 = midY + 17.0f * uiScale;
                        drawPillLabelBtn(ix0, by0, ix1, by1, "In", false, cRimBlue, rgba(1, 1, 1, 1), rgba(0.24f, 0.28f, 0.34f, 1), 0.34f);
                        drawPillLabelBtn(rx0, by0, rx1, by1, "Reset", false, cRimBlue, rgba(1, 1, 1, 1), rgba(0.24f, 0.28f, 0.34f, 1), 0.32f);
                        drawPillLabelBtn(ox0, by0, ox1, by1, "Out", false, cRimBlue, rgba(1, 1, 1, 1), rgba(0.24f, 0.28f, 0.34f, 1), 0.34f);
                        pushDeckHit(ix0, by0 - 4.0f * uiScale, ix1, by1 + 4.0f * uiScale, HIT_STEP_HUD_SPREAD, -1);
                        pushDeckHit(rx0, by0 - 4.0f * uiScale, rx1, by1 + 4.0f * uiScale, HIT_STEP_HUD_SPREAD, 0);
                        pushDeckHit(ox0, by0 - 4.0f * uiScale, ox1, by1 + 4.0f * uiScale, HIT_STEP_HUD_SPREAD, 1);
                    }
                    {
                        float ry = y + 6 * rowH;
                        drawRowDivider(colX0, colX1, ry);
                        float midY = ry + rowH * 0.5f;
                        char fsLbl[36];
                        snprintf(fsLbl, sizeof(fsLbl), "Font Size (%d%%)", (int)lroundf(mSettings.fontScale * 100.0f));
                        drawText(fsLbl, colX0 + padX, midY + 6.0f * uiScale, 0.40f * uiScale, cInk, 0);
                        float bw = 48.0f * uiScale, rstW = 68.0f * uiScale, gap = 8.0f * uiScale;
                        float ox1 = colX1 - padX, ox0 = ox1 - bw;
                        float rx1 = ox0 - gap,    rx0 = rx1 - rstW;
                        float ix1 = rx0 - gap,    ix0 = ix1 - bw;
                        float by0 = midY - 17.0f * uiScale, by1 = midY + 17.0f * uiScale;
                        drawPillLabelBtn(ix0, by0, ix1, by1, "-", false, cRimBlue, rgba(1, 1, 1, 1), rgba(0.24f, 0.28f, 0.34f, 1), 0.40f);
                        drawPillLabelBtn(rx0, by0, rx1, by1, "Reset", false, cRimBlue, rgba(1, 1, 1, 1), rgba(0.24f, 0.28f, 0.34f, 1), 0.32f);
                        drawPillLabelBtn(ox0, by0, ox1, by1, "+", false, cRimBlue, rgba(1, 1, 1, 1), rgba(0.24f, 0.28f, 0.34f, 1), 0.40f);
                        pushDeckHit(ix0, by0 - 4.0f * uiScale, ix1, by1 + 4.0f * uiScale, HIT_STEP_FONT_SCALE, -1);
                        pushDeckHit(rx0, by0 - 4.0f * uiScale, rx1, by1 + 4.0f * uiScale, HIT_STEP_FONT_SCALE, 0);
                        pushDeckHit(ox0, by0 - 4.0f * uiScale, ox1, by1 + 4.0f * uiScale, HIT_STEP_FONT_SCALE, 1);
                    }

                    bool anyTempOn = mSettings.fpsShowCpuTemp || mSettings.fpsShowGpuTemp || mSettings.fpsShowBattTemp;
                    int fpsRows = mSettings.showFpsCounter ? (11 + (anyTempOn ? 1 : 0)) : 2;
                    float y2 = beginGroup("Frame Rate & Monitor", fpsRows * rowH);
                    int fpsCap = std::max(30, std::min(60, mSettings.fpsLimit));
                    char fVal[20];
                    snprintf(fVal, sizeof(fVal), "%d FPS", fpsCap);
                    drawRowSlider(y2 + 0 * rowH, false, "FPS Limit", fVal, (float)(fpsCap - 30) / 30.0f, 4, HIT_SLIDER_FPS_LIMIT);
                    drawRowToggle(y2 + 1 * rowH, true, "FPS Counter", "Show performance overlay", mSwAnimFpsCounter, HIT_TOGGLE_FPS_COUNTER);
                    if (mSettings.showFpsCounter) {
                        int rIdx = 2;
                        drawRowToggle(y2 + rIdx++ * rowH, true, "Show FPS", nullptr, mSwAnimFpsShowFps, HIT_TOGGLE_FPS_SHOW_FPS);
                        drawRowToggle(y2 + rIdx++ * rowH, true, "CPU Usage", nullptr, mSwAnimFpsCpuUsage, HIT_TOGGLE_FPS_CPU_USAGE);
                        drawRowToggle(y2 + rIdx++ * rowH, true, "GPU Usage", nullptr, mSwAnimFpsGpuUsage, HIT_TOGGLE_FPS_GPU_USAGE);
                        drawRowToggle(y2 + rIdx++ * rowH, true, "CPU Temp", nullptr, mSwAnimFpsCpuTemp, HIT_TOGGLE_FPS_CPU_TEMP);
                        drawRowToggle(y2 + rIdx++ * rowH, true, "GPU Temp", nullptr, mSwAnimFpsGpuTemp, HIT_TOGGLE_FPS_GPU_TEMP);
                        drawRowToggle(y2 + rIdx++ * rowH, true, "Battery %", nullptr, mSwAnimFpsBattPct, HIT_TOGGLE_FPS_BATT_PCT);
                        drawRowToggle(y2 + rIdx++ * rowH, true, "Battery Temp", nullptr, mSwAnimFpsBattTemp, HIT_TOGGLE_FPS_BATT_TEMP);
                        if (anyTempOn) {
                            static const char* kTempUnits[2] = { "C", "F" };
                            drawRowSeg(y2 + rIdx++ * rowH, true, "Temp Unit", 136.0f * uiScale, kTempUnits, 2, mSettings.fpsTempFahrenheit ? 1 : 0, HIT_SEG_FPS_TEMP_UNIT);
                        }
                        float ry = y2 + rIdx++ * rowH;
                        drawRowDivider(colX0, colX1, ry);
                        float midY = ry + rowH * 0.5f;
                        char pctBuf[32];
                        snprintf(pctBuf, sizeof(pctBuf), "Overlay Size (%d%%)", (int)lroundf(mSettings.fpsScale * 100.0f));
                        drawText(pctBuf, colX0 + padX, midY + 6.0f * uiScale, 0.40f * uiScale, cInk, 0);
                        float bw = 46.0f * uiScale, gap = 8.0f * uiScale;
                        float bx1 = colX1 - padX, bx0 = bx1 - bw;
                        float ax1 = bx0 - gap,    ax0 = ax1 - bw;
                        float by0 = midY - 17.0f * uiScale, by1 = midY + 17.0f * uiScale;
                        drawPillLabelBtn(ax0, by0, ax1, by1, "-", false, cRimBlue, rgba(1, 1, 1, 1), rgba(0.24f, 0.28f, 0.34f, 1), 0.40f);
                        drawPillLabelBtn(bx0, by0, bx1, by1, "+", false, cRimBlue, rgba(1, 1, 1, 1), rgba(0.24f, 0.28f, 0.34f, 1), 0.40f);
                        pushDeckHit(ax0, by0 - 4.0f * uiScale, ax1, by1 + 4.0f * uiScale, HIT_STEP_FPS_SCALE, -1);
                        pushDeckHit(bx0, by0 - 4.0f * uiScale, bx1, by1 + 4.0f * uiScale, HIT_STEP_FPS_SCALE, 1);

                        drawRowDualAction(y2 + rIdx * rowH, true, "Overlay Position", "Move", true, HIT_FPS_EDIT, "Reset", HIT_FPS_RESET);
                    }
                } else if (mPlusEdition && mSettingsTab == 2) {
                    // ---------- Mods (Plus) ----------
                    float y = beginGroup("Gameplay Mods", 4 * rowH);
                    drawRowToggle(y + 0 * rowH, false, "Skip Cutscenes",       "Bypass intro and event demos",          mSwAnimSkipCutscenes,   HIT_TOGGLE_SKIP_CUTSCENES);
                    drawRowToggle(y + 1 * rowH, true,  "Infinite Health",      "Keep hero locked at 6 HP",              mSwAnimInfiniteHp,      HIT_TOGGLE_INF_HP);
                    drawRowToggle(y + 2 * rowH, true,  "Infinite Power-Up",    "Keep Fire, Bee, Boo and Ice active",    mSwAnimInfinitePowerup, HIT_TOGGLE_INF_POWERUP);
                    drawRowToggle(y + 3 * rowH, true,  "Flight Everywhere",    "Use Red Star flight in any galaxy",     mSwAnimFlightEverywhere,HIT_TOGGLE_FLIGHT);

                    float pGridH = 104.0f * uiScale;
                    float y2 = beginGroup("Hero & Abilities", 3 * rowH + pGridH);
                    {
                        float ry = y2;
                        float midY = ry + rowH * 0.5f;
                        drawText("Character", colX0 + padX, midY + 6.0f * uiScale, 0.40f * uiScale, cInk, 0);
                        bool isLuigi = (mSettings.playerCharacter != 0);
                        float bw = 112.0f * uiScale, gap = 10.0f * uiScale;
                        float lx1 = colX1 - padX, lx0 = lx1 - bw;
                        float mx1 = lx0 - gap,    mx0 = mx1 - bw;
                        float by0 = midY - 17.0f * uiScale, by1 = midY + 17.0f * uiScale;
                        drawPillLabelBtn(mx0, by0, mx1, by1, "Mario", !isLuigi,
                                         !isLuigi ? rgba(0.88f, 0.22f, 0.22f, 1.0f) : cRimBlue,
                                         !isLuigi ? rgba(0.90f, 0.24f, 0.24f, 1.0f) : rgba(1, 1, 1, 1),
                                         !isLuigi ? rgba(1, 1, 1, 1) : rgba(0.24f, 0.28f, 0.34f, 1), 0.34f);
                        drawPillLabelBtn(lx0, by0, lx1, by1, "Luigi", isLuigi,
                                         isLuigi ? rgba(0.18f, 0.68f, 0.32f, 1.0f) : cRimBlue,
                                         isLuigi ? rgba(0.18f, 0.68f, 0.32f, 1.0f) : rgba(1, 1, 1, 1),
                                         isLuigi ? rgba(1, 1, 1, 1) : rgba(0.24f, 0.28f, 0.34f, 1), 0.34f);
                        drawSmgIcon(smg_ui::TEX_ICON_MARIO, mx0 + 18.0f * uiScale, midY, 20.0f * uiScale, oa);
                        drawSmgIcon(smg_ui::TEX_ICON_LUIGI, lx0 + 18.0f * uiScale, midY, 20.0f * uiScale, oa);
                        pushDeckHit(mx0, by0 - 4.0f * uiScale, mx1, by1 + 4.0f * uiScale, HIT_SEG_CHARACTER, 0);
                        pushDeckHit(lx0, by0 - 4.0f * uiScale, lx1, by1 + 4.0f * uiScale, HIT_SEG_CHARACTER, 1);
                    }
                    bool spinOk = (port_is_spin_unlocked() != 0);
                    drawRowAction(y2 + 1 * rowH, true, "Early Spin", "Unlock Spin and Launch Stars early",
                                  spinOk ? "Unlocked" : "Unlock", !spinOk, HIT_UNLOCK_SPIN, 0, 118.0f);
                    drawRowAction(y2 + 2 * rowH, true, "Galaxy Warp", "Jump directly to any galaxy and star",
                                  "Open", true, HIT_OPEN_WARP, 0, 110.0f);
                    {
                        float ry = y2 + 3 * rowH;
                        drawRowDivider(colX0, colX1, ry);
                        drawText("Power-Up Morph", colX0 + padX, ry + 24.0f * uiScale, 0.35f * uiScale, cInk, 0);
                        int curMode = port_get_current_powerup();
                        struct PItem { const char* lbl; int type; int mode; };
                        static const PItem kP[9] = {
                            {"Normal", 0, 0}, {"Fire", 5, 2}, {"Ice", 4, 3},
                            {"Bee", 2, 4}, {"Flying", 6, 7}, {"Rainbow", 7, 1},
                            {"Boo", 3, 6}, {"Spring", 1, 5}, {"6 HP", 10, -1}
                        };
                        float gapX = 6.0f * uiScale, gapY = 6.0f * uiScale;
                        float totalW = colW - padX * 2.0f;
                        float pW = (totalW - 4.0f * gapX) / 5.0f;
                        float pH = 29.0f * uiScale;
                        for (int i = 0; i < 9; i++) {
                            int r = i / 5, c = i % 5;
                            float px0 = colX0 + padX + c * (pW + gapX);
                            float py0 = ry + 34.0f * uiScale + r * (pH + gapY);
                            bool act = (kP[i].mode >= 0 && curMode == kP[i].mode);
                            drawPillLabelBtn(px0, py0, px0 + pW, py0 + pH, kP[i].lbl, act,
                                             act ? cBlue : cRimBlue, act ? cBlue : rgba(0.95f, 0.98f, 1.0f, 1.0f),
                                             act ? rgba(1, 1, 1, 1) : rgba(0.24f, 0.28f, 0.34f, 1.0f), 0.29f);
                            pushDeckHit(px0, py0, px0 + pW, py0 + pH, HIT_POWERUP_MORPH, kP[i].type);
                        }
                    }

                    drawRiivolutionGroup();
                } else if (mPlusEdition && mSettingsTab == 3) {
                    // ---------- Netplay (Plus) ----------
                    bool isConn = (port_net_is_connected() != 0);
                    int netRole = port_net_get_role();
                    int netMode = port_net_get_mode();
                    int ping = port_net_get_ping_ms();
                    const char* peerIp = port_net_get_peer_ip();
                    const char* localIp = port_net_get_local_ip();

                    float y = beginGroup("Multiplayer Session", 3 * rowH);
                    char stTxt[80];
                    if (isConn) snprintf(stTxt, sizeof(stTxt), "Connected (%s) - %d ms - %s", netRole == 1 ? "Host" : "Client", ping, (peerIp && *peerIp) ? peerIp : "Peer");
                    else if (netRole == 1) snprintf(stTxt, sizeof(stTxt), "Hosting on %s:24601", (localIp && *localIp) ? localIp : "127.0.0.1");
                    else snprintf(stTxt, sizeof(stTxt), "Local IP: %s", (localIp && *localIp) ? localIp : "127.0.0.1");
                    if (isConn || netRole == 1) {
                        drawRowAction(y, false, isConn ? "Online" : "Hosting Room", stTxt, isConn ? "Disconnect" : "Stop", false, HIT_NET_DISCONNECT, 0, 128.0f);
                    } else {
                        drawRowAction(y, false, "Offline / Ready", stTxt, "Host Room", true, HIT_NET_HOST_TOGGLE, 0, 128.0f);
                    }
                    static const char* kModes[2] = { "Co-op", "Co-Star" };
                    int modeMap[2] = { 1, 2 };
                    drawRowSeg(y + 1 * rowH, true, "Mode", 200.0f * uiScale, kModes, 2, (netMode == 2) ? 1 : 0, HIT_SEG_NET_MODE, modeMap);
                    static const char* kHeroes[2] = { "Mario", "Luigi" };
                    drawRowSeg(y + 2 * rowH, true, "Hero", 180.0f * uiScale, kHeroes, 2, (mSettings.playerCharacter != 0) ? 1 : 0, HIT_SEG_CHARACTER);

                    PortLanHostInfo hosts[4];
                    int numHosts = port_net_get_lan_hosts(hosts, 4);
                    int rCount = 2 + std::max(1, numHosts);
                    float y2 = beginGroup("Local Rooms", rCount * rowH);
                    drawRowAction(y2, false, "LAN Discovery", "Find rooms on the same Wi-Fi or Hotspot", "Refresh", false, HIT_NET_REFRESH, 0, 110.0f);
                    if (numHosts == 0) {
                        float ry = y2 + rowH;
                        drawRowDivider(colX0, colX1, ry);
                        drawText("Searching for rooms...", colX0 + padX, ry + rowH * 0.5f + 5.5f * uiScale, 0.35f * uiScale, cMuted, 0);
                    } else {
                        for (int hi = 0; hi < numHosts; hi++) {
                            char hSub[64];
                            snprintf(hSub, sizeof(hSub), "%s:%d - %s", hosts[hi].ip, hosts[hi].port, hosts[hi].mode == 1 ? "Co-op" : "Co-Star");
                            drawRowAction(y2 + (1 + hi) * rowH, true, hosts[hi].name, hSub, "Join", true, HIT_NET_JOIN_HOST, hi, 92.0f);
                        }
                    }
                    drawRowAction(y2 + (1 + std::max(1, numHosts)) * rowH, true, "Hotspot Gateway", "Connect directly to 192.168.43.1", "Connect", false, HIT_NET_DIRECT_CONNECT, 0, 110.0f);
                } else if ((!mPlusEdition && mSettingsTab == 2) || (mPlusEdition && mSettingsTab == 4)) {
                    // ---------- System (Both Editions) ----------
                    int dataRows = mPlusEdition ? 1 : 2;
                    float y = beginGroup("Game Data", dataRows * rowH);
                    drawRowAction(y, false, "Game Setup",
                                  mCachedHasData ? "Ready (/sdcard/GalaxyData)" : "Missing - setup required",
                                  "Open", !mCachedHasData, HIT_OPEN_INSTALLER, 0, 110.0f);
                    if (!mPlusEdition) {
                        drawRowAction(y + rowH, true, "GalaxyMobile+",
                                      mCachedPlusInstalled ? "Installed on device" : "Cheats, Warp, Netplay & Power-Ups",
                                      mCachedPlusInstalled ? "Open" : "Install", true, HIT_INSTALL_PLUS, 0, 110.0f);
                    }

                    if (!mPlusEdition) {
                        drawRiivolutionGroup();
                    }

                    float y2 = beginGroup("Language & Save", 2 * rowH);
                    static const char* kLangNames[7] = { "English", "Espanol", "Francais", "Deutsch", "Italiano", "Nederlands", "Japanese" };
                    int curLang = std::max(0, std::min(6, mSettings.languageIndex));
                    drawRowSlider(y2, false, "Game Language", kLangNames[curLang], (float)curLang / 6.0f, 7, HIT_SLIDER_LANGUAGE);
                    drawRowDualAction(y2 + rowH, true, mCachedHasSave ? "Save Data (Active)" : "Save Data (None)",
                                      "Export", false, HIT_EXPORT_SAVE, "Import", HIT_IMPORT_SAVE);

                    float y3 = beginGroup("Tools", 3 * rowH);
                    drawRowAction(y3 + 0 * rowH, false, "Setup Wizard", "Replay the animated welcome setup", "Replay", false, HIT_OPEN_SETUP, 0, 110.0f);
                    drawRowAction(y3 + 1 * rowH, true, "Diagnostics", "Share runtime debug log", "Share Log", false, HIT_SHARE_LOG, 0, 116.0f);
                    drawRowAction(y3 + 2 * rowH, true, "About & Credits", "GitHub profile, links, releases & thanks", "Open", true, HIT_TAB, numTabs - 1, 106.0f);
                } else {
                    // ---------- About & Credits (Both Editions) ----------
                    float profH = 104.0f * uiScale;
                    float yp = beginGroup("Developer", profH);
                    {
                        float avSz = 70.0f * uiScale;
                        float avCx = colX0 + padX + avSz * 0.5f;
                        float avCy = yp + profH * 0.5f;
                        Color avRim = mPlusEdition ? rgba(0.28f, 0.78f, 1.0f, 0.96f) : cGoldRim;
                        drawCircle(avCx, avCy + 2.0f * uiScale, avSz * 0.5f + 3.0f * uiScale, sc(rgba(0.0f, 0.0f, 0.0f, 0.18f)));
                        drawCircle(avCx, avCy, avSz * 0.5f + 3.2f * uiScale, sc(avRim));
                        drawCircle(avCx, avCy, avSz * 0.5f + 0.8f * uiScale, sc(rgba(1.0f, 1.0f, 1.0f, 0.96f)));
                        if (mAuthorAvatarTex) {
                            drawSmgTexQuad(mAuthorAvatarTex,
                                           avCx - avSz * 0.5f, avCy - avSz * 0.5f,
                                           avCx + avSz * 0.5f, avCy + avSz * 0.5f,
                                           0.0f, 0.0f, 1.0f, 1.0f,
                                           rgba(1.0f, 1.0f, 1.0f, oa), 10.0f, rgba(0, 0, 0, 1));
                        } else {
                            drawCircle(avCx, avCy, avSz * 0.5f, sc(cBlue));
                            drawText("S", avCx, avCy + 9.0f * uiScale, 0.55f * uiScale, sc(rgba(1, 1, 1, 1)), 1);
                        }

                        float tx = avCx + avSz * 0.5f + 18.0f * uiScale;
                        drawText("sebs_", tx, yp + 34.0f * uiScale, 0.52f * uiScale, cInk, 0);
                        drawText("@sebsies", tx, yp + 55.0f * uiScale, 0.31f * uiScale, sc(cBlue), 0);
                        drawText("Android apps, ports, mini games & more", tx, yp + 77.0f * uiScale, 0.27f * uiScale, cMuted, 0);

                        float bw = 96.0f * uiScale, bh = 34.0f * uiScale, gap = 8.0f * uiScale;
                        float kx1 = colX1 - padX, kx0 = kx1 - bw;
                        float gx1 = kx0 - gap,    gx0 = gx1 - bw;
                        float by0 = avCy - bh * 0.5f, by1 = avCy + bh * 0.5f;
                        drawPillLabelBtn(gx0, by0, gx1, by1, "GitHub", true, cBlue, cBlue, rgba(1, 1, 1, 1), 0.33f);
                        drawPillLabelBtn(kx0, by0, kx1, by1, "Ko-fi", false, cGoldRim, cGoldFill, rgba(0.45f, 0.30f, 0.02f, 1.0f), 0.33f);
                        pushDeckHit(gx0, by0 - 4.0f * uiScale, gx1, by1 + 4.0f * uiScale, HIT_OPEN_URL, 0);
                        pushDeckHit(kx0, by0 - 4.0f * uiScale, kx1, by1 + 4.0f * uiScale, HIT_OPEN_URL, 4);
                    }

                    static int sUpdState = 0, sUpdPct = 0, sUpdCode = 0;
                    static char sUpdVer[48] = {}, sUpdMsg[128] = {}, sUpdLog[192] = {};
                    static long long sUpdDone = 0, sUpdTotal = 0;
                    static int64_t sLastUpdPollNs = 0;
                    if (sLastUpdPollNs == 0 || (now - sLastUpdPollNs) >= 200000000LL) {
                        sLastUpdPollNs = now;
                        port_updater_get_status(&sUpdState, &sUpdPct, &sUpdCode, sUpdVer, sizeof(sUpdVer),
                                                &sUpdDone, &sUpdTotal, sUpdMsg, sizeof(sUpdMsg), sUpdLog, sizeof(sUpdLog));
                    }
                    int updState = sUpdState, updPct = sUpdPct, updCode = sUpdCode;
                    const char* updVer = sUpdVer;
                    const char* updMsg = sUpdMsg;
                    const char* updLog = sUpdLog;
                    long long updDone = sUpdDone, updTotal = sUpdTotal;
                    (void)updCode;
                    bool updHasBar = (updState == 4 || updState == 5 || updState == 7);
                    bool updHasLog = (updState == 3 && updLog[0] != '\0');
                    float updExtraH = (updHasBar ? 26.0f : 0.0f) + (updHasLog ? 20.0f : 0.0f);
                    float yr = beginGroup("Repository & Releases", 4 * rowH + updExtraH * uiScale);
                    drawRowAction(yr + 0 * rowH, false,
                                  mPlusEdition ? "GalaxyMobile+ v0.8.0 stable" : "GalaxyMobile v0.8.0 stable",
                                  "github.com/sebsies/GalaxyMobile",
                                  "Open Repo", true, HIT_OPEN_URL, 1, 118.0f);
                    {
                        float ry = yr + 1 * rowH;
                        drawRowDivider(colX0, colX1, ry);
                        char updTitle[80];
                        char updSub[160];
                        const char* btnLbl = "Check";
                        int btnHit = HIT_UPDATE_CHECK;
                        bool btnAccent = true;
                        float btnW = 112.0f;
                        if (updState == 1) {
                            snprintf(updTitle, sizeof(updTitle), "Checking for Updates...");
                            snprintf(updSub, sizeof(updSub), "Fetching latest version.json");
                            btnLbl = "Wait"; btnHit = HIT_NONE; btnAccent = false;
                        } else if (updState == 2) {
                            snprintf(updTitle, sizeof(updTitle), "Up to Date");
                            snprintf(updSub, sizeof(updSub), "%s", updMsg[0] ? updMsg : "You have the latest version");
                            btnLbl = "Check"; btnHit = HIT_UPDATE_CHECK; btnAccent = false;
                        } else if (updState == 3) {
                            snprintf(updTitle, sizeof(updTitle), "Update Available: %s", updVer[0] ? updVer : "New");
                            if (updTotal > 0) snprintf(updSub, sizeof(updSub), "Download in background (%.1f MB)", (double)updTotal / (1024.0 * 1024.0));
                            else snprintf(updSub, sizeof(updSub), "Ready to download in background");
                            btnLbl = "Download"; btnHit = HIT_UPDATE_DOWNLOAD; btnAccent = true; btnW = 122.0f;
                        } else if (updState == 4) {
                            snprintf(updTitle, sizeof(updTitle), "Downloading %d%%", updPct);
                            if (updTotal > 0) snprintf(updSub, sizeof(updSub), "%.1f / %.1f MB (keeps going in background)", (double)updDone / (1024.0 * 1024.0), (double)updTotal / (1024.0 * 1024.0));
                            else snprintf(updSub, sizeof(updSub), "%s", updMsg[0] ? updMsg : "Downloading in background...");
                            btnLbl = "Cancel"; btnHit = HIT_UPDATE_CANCEL; btnAccent = false; btnW = 104.0f;
                        } else if (updState == 5) {
                            snprintf(updTitle, sizeof(updTitle), "Verifying Update...");
                            snprintf(updSub, sizeof(updSub), "Checking SHA-256 integrity");
                            btnLbl = "Wait"; btnHit = HIT_NONE; btnAccent = false;
                        } else if (updState == 6) {
                            snprintf(updTitle, sizeof(updTitle), "Ready to Install: %s", updVer[0] ? updVer : "Update");
                            snprintf(updSub, sizeof(updSub), "%s", updMsg[0] ? updMsg : "Verified - tap Install to update");
                            btnLbl = "Install"; btnHit = HIT_UPDATE_INSTALL; btnAccent = true; btnW = 114.0f;
                        } else if (updState == 7) {
                            snprintf(updTitle, sizeof(updTitle), "Installing Update...");
                            snprintf(updSub, sizeof(updSub), "%s", updMsg[0] ? updMsg : "Confirm system popup to finish");
                            btnLbl = "Install"; btnHit = HIT_UPDATE_INSTALL; btnAccent = false; btnW = 114.0f;
                        } else if (updState == 8) {
                            snprintf(updTitle, sizeof(updTitle), "Update Notice");
                            snprintf(updSub, sizeof(updSub), "%s", updMsg[0] ? updMsg : "Could not check for updates");
                            btnLbl = "Retry"; btnHit = HIT_UPDATE_CHECK; btnAccent = true; btnW = 104.0f;
                        } else {
                            snprintf(updTitle, sizeof(updTitle), "App Update");
                            snprintf(updSub, sizeof(updSub), "Download & install without leaving the app");
                            btnLbl = "Check"; btnHit = HIT_UPDATE_CHECK; btnAccent = true; btnW = 112.0f;
                        }
                        float midY = ry + rowH * 0.5f;
                        drawText(updTitle, colX0 + padX, ry + 23.0f * uiScale, 0.39f * uiScale, cInk, 0);
                        drawText(updSub, colX0 + padX, ry + 41.5f * uiScale, 0.27f * uiScale, cMuted, 0);
                        float bw = btnW * uiScale;
                        float bx1 = colX1 - padX, bx0 = bx1 - bw;
                        float by0 = midY - 17.0f * uiScale, by1 = midY + 17.0f * uiScale;
                        Color rim = (updState == 6) ? cGoldRim : (btnAccent ? cBlue : cRimBlue);
                        Color fill = (updState == 6) ? cGoldFill : (btnAccent ? cBlue : rgba(1, 1, 1, 1));
                        Color tc = (updState == 6) ? rgba(0.45f, 0.30f, 0.02f, 1.0f) : (btnAccent ? rgba(1, 1, 1, 1) : rgba(0.24f, 0.28f, 0.34f, 1));
                        drawPillLabelBtn(bx0, by0, bx1, by1, btnLbl, btnAccent && updState != 6, rim, fill, tc, 0.33f);
                        if (btnHit != HIT_NONE) {
                            pushDeckHit(bx0, by0 - 4.0f * uiScale, bx1, by1 + 4.0f * uiScale, btnHit);
                        }
                        if (updHasBar) {
                            float barY = ry + rowH + 6.0f * uiScale;
                            float frac = (updState == 4) ? std::max(0.02f, std::min(1.0f, updPct / 100.0f)) : 1.0f;
                            drawRoundRect(colX0 + padX, barY, colX1 - padX, barY + 10.0f * uiScale, 5.0f * uiScale, sc(rgba(0.82f, 0.89f, 0.96f, 1.0f)));
                            drawRoundRect(colX0 + padX, barY, colX0 + padX + (colW - padX * 2.0f) * frac, barY + 10.0f * uiScale, 5.0f * uiScale,
                                          (updState == 5) ? sc(cGoldRim) : sc(cBlue));
                        }
                        if (updHasLog) {
                            float logY = ry + rowH + (updHasBar ? 26.0f : 0.0f) * uiScale + 12.0f * uiScale;
                            char lbuf[96];
                            snprintf(lbuf, sizeof(lbuf), "New: %.84s", updLog);
                            drawText(lbuf, colX0 + padX, logY, 0.255f * uiScale, sc(cBlue), 0);
                        }
                    }
                    float rowOff = updExtraH * uiScale;
                    drawRowAction(yr + 2 * rowH + rowOff, true, "All Releases",
                                  "View changelogs & past beta builds",
                                  "Releases", false, HIT_OPEN_URL, 3, 112.0f);
                    drawRowAction(yr + 3 * rowH + rowOff, true, "Setup Wizard",
                                  "Replay the animated welcome setup",
                                  "Replay", false, HIT_OPEN_SETUP, 0, 110.0f);

                    float yt = beginGroup("Special Thanks", 7 * rowH);
                    drawRowAction(yt + 0 * rowH, false, "bigmak94 / GalaxyQuest",
                                  "Original standalone VR & port foundation",
                                  "GitHub", false, HIT_OPEN_URL, 5, 102.0f);
                    drawRowAction(yt + 1 * rowH, true, "SMGCommunity / Petari",
                                  "Super Mario Galaxy decompilation (CC0)",
                                  "GitHub", false, HIT_OPEN_URL, 6, 102.0f);
                    drawRowAction(yt + 2 * rowH, true, "AMD FidelityFX CAS",
                                  "Contrast Adaptive Sharpening filter (MIT)",
                                  "GitHub", false, HIT_OPEN_URL, 7, 102.0f);
                    drawRowAction(yt + 3 * rowH, true, "The Inter Project",
                                  "Inter Bold UI font (SIL OFL 1.1)",
                                  "GitHub", false, HIT_OPEN_URL, 8, 102.0f);
                    {
                        auto drawCreditStatic = [&](float ry, const char* title, const char* sub) {
                            drawRowDivider(colX0, colX1, ry);
                            drawText(title, colX0 + padX, ry + 23.5f * uiScale, 0.39f * uiScale, cInk, 0);
                            drawText(sub, colX0 + padX, ry + 42.0f * uiScale, 0.275f * uiScale, cMuted, 0);
                        };
                        drawCreditStatic(yt + 4 * rowH, "Nintendo", "Creators of Super Mario Galaxy");
                        drawCreditStatic(yt + 5 * rowH, "Google Antigravity", "Gemini & Claude development assistance");
                        drawCreditStatic(yt + 6 * rowH, "Community & Testers", "Everyone reporting bugs, testing & supporting!");
                    }
                }
            } else {
                // ---------- Integrated Game Setup (1) & Mod Studio (2) ----------
                bool isBusy = (strcmp(cookSt.state, "running") == 0 || strcmp(cookSt.state, "inspecting") == 0);
                bool isOptions = (strcmp(cookSt.state, "options") == 0);
                bool isDone = (strcmp(cookSt.state, "done") == 0);
                bool isErr = (strcmp(cookSt.state, "error") == 0);

                if (!cookSt.storageGranted) {
                    float ys = beginGroup("Permission Required", rowH);
                    drawRowAction(ys, false, "All Files Access", "Needed to read discs/mods and write /sdcard/GalaxyData",
                                  "Allow", true, HIT_INST_GRANT_STORAGE, 0, 110.0f);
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
                    int sRows = 2 + filteredCount;
                    float y = beginGroup("Game Source", sRows * rowH);
                    bool hasSrc = (cookSt.sourcePath[0] != 0 && strcmp(cookSt.mode, "mod") != 0);
                    char sSub[160];
                    snprintf(sSub, sizeof(sSub), "%.48s", hasSrc ? (cookSt.sourceLabel[0] ? cookSt.sourceLabel : "Selected source") : "No .rvz, .wbfs, .iso or folder selected");
                    drawRowDualAction(y, false, "Choose Disc or Folder", "Pick File", true, isBusy ? HIT_NONE : HIT_INST_PICK_FILE,
                                      "Pick Folder", isBusy ? HIT_NONE : HIT_INST_PICK_FOLDER);
                    drawRowAction(y + rowH, true, "Auto-Detect", sSub, "Scan", false, isBusy ? HIT_NONE : HIT_INST_SCAN, 0, 100.0f);
                    for (int k = 0; k < filteredCount; k++) {
                        int idx = filteredIdx[k];
                        bool sel = (strcmp(cookSt.sourcePath, allCand[idx].path) == 0);
                        char lbl[64];
                        snprintf(lbl, sizeof(lbl), "%.34s", allCand[idx].label);
                        drawRowAction(y + (2 + k) * rowH, true, lbl, sel ? "Selected" : "Tap to select",
                                      sel ? "Selected" : "Use", sel, isBusy ? HIT_NONE : HIT_INST_SELECT_CANDIDATE, idx, 108.0f);
                    }

                    float y2 = beginGroup("Install", 2 * rowH + 46.0f * uiScale);
                    drawRowToggle(y2, false, "Include Movies (~2.3 GB)", "Turn off to save storage",
                                  mCookIncludeMovies ? 1.0f : 0.0f, isBusy ? HIT_NONE : HIT_INST_TOGGLE_MOVIES);
                    drawRowAction(y2 + rowH, true, isBusy ? "Cooking..." : (isDone ? "Finished" : "Ready to Cook"),
                                  cookSt.status[0] ? cookSt.status : "Target: /sdcard/GalaxyData",
                                  isBusy ? "Working" : (isDone ? "Re-Cook" : "Start"), !isBusy && cookSt.sourcePath[0] != 0,
                                  (!isBusy && cookSt.sourcePath[0] != 0) ? HIT_INST_START_GAME : HIT_NONE, 0, 118.0f);
                    float barY = y2 + 2 * rowH + 18.0f * uiScale;
                    float frac = isDone ? 1.0f : std::max(0.0f, std::min(1.0f, cookSt.percent / 100.0f));
                    drawRoundRect(colX0 + padX, barY, colX1 - padX, barY + 10.0f * uiScale, 5.0f * uiScale, sc(rgba(0.82f, 0.89f, 0.96f, 1.0f)));
                    if (frac > 0.01f) {
                        drawRoundRect(colX0 + padX, barY, colX0 + padX + (colW - padX * 2.0f) * frac, barY + 10.0f * uiScale, 5.0f * uiScale,
                                      isDone ? sc(cOkRim) : (isErr ? sc(cDangerRim) : sc(cBlue)));
                    }
                } else {
                    if (isOptions) {
                        PortRiivPack packs[8];
                        int packCount = port_cooker_get_riiv_packs(packs, 8);
                        if (mCookSelectedPackIdx < 0 || mCookSelectedPackIdx >= packCount) mCookSelectedPackIdx = 0;
                        PortRiivOpt opts[24];
                        int optCount = (packCount > 0) ? port_cooker_get_riiv_opts(mCookSelectedPackIdx, opts, 24) : 0;
                        int shownOpts = std::min(optCount, 8);
                        float y = beginGroup("Configure Mod Options", (1 + shownOpts + 1) * rowH);
                        char pSub[96];
                        snprintf(pSub, sizeof(pSub), "Pack: %.32s", packCount > 0 ? packs[mCookSelectedPackIdx].name : cookSt.packName);
                        drawRowAction(y, false, "Riivolution Pack", pSub, "Next Pack", false, HIT_INST_SELECT_PACK,
                                      (packCount > 0 ? (mCookSelectedPackIdx + 1) % packCount : 0), 118.0f);
                        for (int oi = 0; oi < shownOpts; oi++) {
                            int cidx = std::max(0, std::min(opts[oi].choiceCount - 1, mCookOptionChoices[oi]));
                            const char* cname = (opts[oi].choiceCount > 0) ? opts[oi].choices[cidx] : "Default";
                            char cLbl[40];
                            snprintf(cLbl, sizeof(cLbl), "%.16s", cname);
                            drawRowAction(y + (1 + oi) * rowH, true, opts[oi].name, nullptr, cLbl, false, HIT_INST_CYCLE_OPT, oi, 152.0f);
                        }
                        drawRowDualAction(y + (1 + shownOpts) * rowH, true, "Install Pack",
                                          "Install", true, HIT_INST_START_MOD, "Cancel", HIT_INST_CANCEL_MOD);
                    } else {
                        int sRows = 2 + filteredCount;
                        float y = beginGroup("Install Riivolution Mod", sRows * rowH);
                        drawRowDualAction(y, false, "Mod Archive or Folder", "Pick .ZIP", true, isBusy ? HIT_NONE : HIT_INST_PICK_FILE,
                                          "Pick Folder", isBusy ? HIT_NONE : HIT_INST_PICK_FOLDER);
                        drawRowAction(y + rowH, true, "Scan /sdcard/Riivolution",
                                      cookSt.status[0] ? cookSt.status : "Drop packs in Riivolution or Downloads",
                                      "Scan", false, isBusy ? HIT_NONE : HIT_INST_SCAN, 0, 100.0f);
                        for (int k = 0; k < filteredCount; k++) {
                            int idx = filteredIdx[k];
                            char lbl[64];
                            snprintf(lbl, sizeof(lbl), "%.34s", allCand[idx].label);
                            drawRowAction(y + (2 + k) * rowH, true, lbl, "Tap to inspect options",
                                          "Select", true, isBusy ? HIT_NONE : HIT_INST_SELECT_CANDIDATE, idx, 108.0f);
                        }
                    }

                    int modCount = port_mods_count();
                    int shownMods = std::min(modCount, 6);
                    float y2 = beginGroup("Installed Mods", std::max(1, shownMods) * rowH);
                    if (shownMods == 0) {
                        drawText("No cooked Riivolution mods installed yet.", colX0 + padX, y2 + rowH * 0.5f + 5.5f * uiScale, 0.35f * uiScale, cMuted, 0);
                    } else {
                        for (int mi = 0; mi < shownMods; mi++) {
                            PortModInfo info{};
                            if (!port_mods_get(mi, &info)) continue;
                            float ry = y2 + mi * rowH;
                            if (mi > 0) drawRowDivider(colX0, colX1, ry);
                            float midY = ry + rowH * 0.5f;
                            drawText(info.name, colX0 + padX, ry + 23.0f * uiScale, 0.38f * uiScale, cInk, 0);
                            char sbuf[64];
                            snprintf(sbuf, sizeof(sbuf), "%d files (%d new)", info.fileCount, info.createdCount);
                            drawText(sbuf, colX0 + padX, ry + 41.0f * uiScale, 0.27f * uiScale, cMuted, 0);
                            float delW = 68.0f * uiScale;
                            float delX1 = colX1 - padX, delX0 = delX1 - delW;
                            float swX = delX0 - swW - 14.0f * uiScale;
                            drawWiiSwitch(swX, midY - swH * 0.5f, swW, swH, info.enabled ? 1.0f : 0.0f, oa);
                            pushDeckHit(colX0 + 8.0f * uiScale, ry, swX + swW + 6.0f * uiScale, ry + rowH, HIT_TOGGLE_MOD, mi);
                            drawPillLabelBtn(delX0, midY - 15.0f * uiScale, delX1, midY + 15.0f * uiScale, "Remove", false,
                                             cDangerRim, cDangerFill, rgba(0.65f, 0.12f, 0.12f, 1.0f), 0.27f);
                            if (!isBusy) pushDeckHit(delX0, ry + 4.0f * uiScale, delX1, ry + rowH - 4.0f * uiScale, HIT_INST_DELETE_MOD, mi);
                        }
                    }
                }

                char logLines[8][160];
                int logN = hasCookerStatus ? port_cooker_get_log_lines(logLines, 6) : 0;
                float logH = (24.0f + std::max(1, logN) * 20.0f) * uiScale;
                float yl = beginGroup("Log", logH);
                if (logN == 0) {
                    drawText("Ready.", colX0 + padX, yl + 28.0f * uiScale, 0.31f * uiScale, cMuted, 0);
                } else {
                    for (int li = 0; li < logN; li++) {
                        char tbuf[76];
                        snprintf(tbuf, sizeof(tbuf), "%.64s", logLines[li]);
                        drawText(tbuf, colX0 + padX, yl + (24.0f + li * 20.0f) * uiScale, 0.28f * uiScale, cMuted, 0);
                    }
                }
            }

            float totalContentH = (curY - baseContentY) + 10.0f * uiScale;
            mSettingsMaxScroll = std::max(0.0f, totalContentH - visibleDeckH);
            mDrawerScrollY = std::max(0.0f, std::min(mDrawerScrollY, mSettingsMaxScroll));
            mDrawerScrollTarget = std::max(0.0f, std::min(mDrawerScrollTarget, mSettingsMaxScroll));
            if (mSettingsMaxScroll > 1.0f) {
                float thumbH = std::max(28.0f * uiScale, visibleDeckH * (visibleDeckH / totalContentH));
                float thumbY = deckTopY + (mDrawerScrollY / mSettingsMaxScroll) * (visibleDeckH - thumbH);
                drawRoundRect(colX1 + 10.0f * uiScale, thumbY, colX1 + 15.0f * uiScale, thumbY + thumbH, 2.5f * uiScale, rgba(1, 1, 1, 0.55f * oa));
            }
        }

        // ---------------------------------------------------------
        // B. Fixed Header Chrome (scissor disabled for full-bleed top/bottom bands)
        // ---------------------------------------------------------
        setScissorRect(false);
        drawRoundRect(0.0f, topBarH, w, deckTopY, 0.0f, rgba(0.04f, 0.11f, 0.19f, 0.96f * oa));
        drawRoundRect(0.0f, 0.0f, w, topBarH, 0.0f, cStageBand);
        drawRoundRect(0.0f, topBarH - 2.0f * uiScale, w, topBarH, 0.0f, cStageLine);

        // Top-left REAL BackButton.arc button
        float backW = 136.0f * uiScale, backH = 40.0f * uiScale;
        float backX0 = 24.0f * uiScale, backY0 = (topBarH - backH) * 0.5f;
        const char* backLabel = mPadMapOpen ? "Controls" : (mWarpMenuOpen ? "Mods" : (mInstallerMode != 0 ? "Settings" : "Back"));
        int backKind = mPadMapOpen ? HIT_PAD_BACK : (mWarpMenuOpen ? HIT_WARP_BACK : (mInstallerMode != 0 ? HIT_INST_BACK : HIT_CLOSE));
        drawWiiBackBtn(backX0, backY0, backX0 + backW, backY0 + backH, backLabel, oa, false);
        pushFixedHit(backX0 - 6.0f * uiScale, backY0 - 6.0f * uiScale, backX0 + backW + 6.0f * uiScale, backY0 + backH + 6.0f * uiScale, backKind);

        // Centered clean page title (MessageFont26.brfnt, crisp white + soft shadow)
        const char* pageTitle = mPadMapOpen ? "Controller"
                              : (mWarpMenuOpen ? "Galaxy Warp"
                              : (mInstallerMode == 1 ? "Game Setup"
                              : (mInstallerMode == 2 ? "Mod Studio" : "Settings")));
        drawText(pageTitle, w * 0.5f, topBarH * 0.5f + 10.0f * uiScale + 2.0f * uiScale, 0.62f * uiScale, rgba(0, 0, 0, 0.42f * oa), 1);
        drawText(pageTitle, w * 0.5f, topBarH * 0.5f + 10.0f * uiScale, 0.62f * uiScale, rgba(1, 1, 1, oa), 1);

        // Optional right-side header action (Launch Warp only!)
        if (mWarpMenuOpen) {
            float lw = 128.0f * uiScale;
            float lx1 = w - 24.0f * uiScale, lx0 = lx1 - lw;
            drawPillLabelBtn(lx0, backY0, lx1, backY0 + backH, "Launch", true, cGoldRim, cGoldFill, rgba(0.24f, 0.14f, 0.02f, 1.0f), 0.36f);
            pushFixedHit(lx0, backY0 - 6.0f * uiScale, lx1, backY0 + backH + 6.0f * uiScale, HIT_WARP_LAUNCH);
        }

        // Centered Horizontal Capsule Tab Strip
        float ty0 = topBarH + 12.0f * uiScale;
        float th = 34.0f * uiScale;
        if (mPadMapOpen) {
            if (mPadListenAction >= 0) {
                char msg[96];
                snprintf(msg, sizeof(msg), "Press button or axis for \"%s\" (%s)",
                         padActionName(mPadListenAction), mPadListenSlot == 0 ? "Primary" : "Alt");
                float pillW = 92.0f * uiScale;
                float cx1 = colX1;
                float cx0 = cx1 - pillW;
                float clx1 = cx0 - 8.0f * uiScale;
                float clx0 = clx1 - pillW;
                drawRoundRect(colX0, ty0, clx0 - 12.0f * uiScale, ty0 + th, th * 0.5f, rgba(0.96f, 0.77f, 0.08f, 0.24f * oa));
                drawText(msg, (colX0 + clx0 - 12.0f * uiScale) * 0.5f, ty0 + th * 0.5f + 5.5f * uiScale, 0.31f * uiScale, rgba(1.0f, 0.94f, 0.65f, oa), 1);
                drawPillLabelBtn(clx0, ty0, clx1, ty0 + th, "Clear", false, cDangerRim, cDangerFill, rgba(0.68f, 0.14f, 0.16f, 1.0f), 0.32f);
                drawPillLabelBtn(cx0, ty0, cx1, ty0 + th, "Cancel", false, cRimBlue, rgba(1, 1, 1, 0.96f), rgba(0.24f, 0.28f, 0.34f, 1.0f), 0.32f);
                pushFixedHit(clx0, ty0 - 4.0f * uiScale, clx1, ty0 + th + 4.0f * uiScale, HIT_PAD_CLEAR_BIND);
                pushFixedHit(cx0, ty0 - 4.0f * uiScale, cx1, ty0 + th + 4.0f * uiScale, HIT_PAD_CANCEL_BIND);
            } else {
                const char* pLbl[4] = { "Standard", "Nintendo", "Triggers", "Reset All" };
                float pillW = 128.0f * uiScale, tGap = 10.0f * uiScale;
                float tx = (w - (pillW * 4.0f + tGap * 3.0f)) * 0.5f;
                for (int p = 0; p < 4; p++) {
                    float px0 = tx + p * (pillW + tGap);
                    bool isReset = (p == 3);
                    drawPillLabelBtn(px0, ty0, px0 + pillW, ty0 + th, pLbl[p], false,
                                     isReset ? cDangerRim : cRimBlue,
                                     isReset ? cDangerFill : rgba(1, 1, 1, 0.96f),
                                     isReset ? rgba(0.68f, 0.14f, 0.16f, 1.0f) : rgba(0.24f, 0.28f, 0.34f, 1.0f), 0.34f);
                    pushFixedHit(px0, ty0 - 4.0f * uiScale, px0 + pillW, ty0 + th + 4.0f * uiScale,
                                 isReset ? HIT_PAD_RESET : HIT_PAD_PRESET, isReset ? 0 : p);
                }
            }
        } else if (mWarpMenuOpen) {
            float tGap = 6.0f * uiScale;
            float maxBarW = std::min(w - 36.0f * uiScale, 820.0f * uiScale);
            float pillW = (maxBarW - 7.0f * tGap) / 8.0f;
            float tx = (w - maxBarW) * 0.5f;
            for (int c = 0; c < 8; c++) {
                float px0 = tx + c * (pillW + tGap);
                bool sel = (mWarpCategoryIndex == c);
                drawPillLabelBtn(px0, ty0, px0 + pillW, ty0 + th, kCategoryNames[c], sel,
                                 sel ? rgba(1, 1, 1, 0.95f) : cRimBlue,
                                 sel ? cBlue : rgba(1, 1, 1, 0.96f),
                                 sel ? rgba(1, 1, 1, 1.0f) : rgba(0.27f, 0.31f, 0.36f, 1.0f), 0.31f);
                pushFixedHit(px0, ty0 - 4.0f * uiScale, px0 + pillW, ty0 + th + 4.0f * uiScale, HIT_WARP_CAT, c);
            }
        } else if (mInstallerMode != 0) {
            const char* iLbl[2] = { "Game Setup", "Mod Studio" };
            float pillW = 152.0f * uiScale, tGap = 12.0f * uiScale;
            float tx = (w - (pillW * 2.0f + tGap)) * 0.5f;
            for (int t = 0; t < 2; t++) {
                float px0 = tx + t * (pillW + tGap);
                bool sel = (mInstallerMode == t + 1);
                drawPillLabelBtn(px0, ty0, px0 + pillW, ty0 + th, iLbl[t], sel,
                                 sel ? rgba(1, 1, 1, 0.95f) : cRimBlue,
                                 sel ? cBlue : rgba(1, 1, 1, 0.96f),
                                 sel ? rgba(1, 1, 1, 1.0f) : rgba(0.27f, 0.31f, 0.36f, 1.0f), 0.36f);
                pushFixedHit(px0, ty0 - 4.0f * uiScale, px0 + pillW, ty0 + th + 4.0f * uiScale, HIT_INST_MODE, t + 1);
            }
        } else {
            const char* tabLbls[6];
            if (mPlusEdition) {
                tabLbls[0] = "Controls"; tabLbls[1] = "Display"; tabLbls[2] = "Mods"; tabLbls[3] = "Netplay"; tabLbls[4] = "System"; tabLbls[5] = "About";
            } else {
                tabLbls[0] = "Controls"; tabLbls[1] = "Display"; tabLbls[2] = "System"; tabLbls[3] = "About";
            }
            float pillW = (mPlusEdition ? 114.0f : 126.0f) * uiScale;
            float tGap = (mPlusEdition ? 8.0f : 10.0f) * uiScale;
            float totalW = numTabs * pillW + (numTabs - 1) * tGap;
            float tx = (w - totalW) * 0.5f;
            for (int t = 0; t < numTabs; t++) {
                float px0 = tx + t * (pillW + tGap);
                bool sel = (mSettingsTab == t);
                drawPillLabelBtn(px0, ty0, px0 + pillW, ty0 + th, tabLbls[t], sel,
                                 sel ? rgba(1, 1, 1, 0.95f) : cRimBlue,
                                 sel ? cBlue : rgba(1, 1, 1, 0.96f),
                                 sel ? rgba(1, 1, 1, 1.0f) : rgba(0.27f, 0.31f, 0.36f, 1.0f), mPlusEdition ? 0.34f : 0.37f);
                pushFixedHit(px0, ty0 - 4.0f * uiScale, px0 + pillW, ty0 + th + 4.0f * uiScale, HIT_TAB, t);
            }
        }

        // ---------------------------------------------------------
        // C. Fixed Bottom Cerulean Stagebase Band (Real SMG Icons & Counters!)
        // ---------------------------------------------------------
        float botY = h - botBarH;
        drawRoundRect(0.0f, deckBotY, w, botY, 0.0f, rgba(0.05f, 0.13f, 0.22f, 0.85f * oa));
        drawRoundRect(0.0f, botY, w, h, 0.0f, cStageBand);
        drawRoundRect(0.0f, botY - 2.0f * uiScale, w, botY, 0.0f, cStageLine);

        const char* foot = mPlusEdition ? "GalaxyMobile+ v0.8.0 stable" : "GalaxyMobile v0.8.0 stable";
        drawText(foot, w * 0.5f, botY + botBarH * 0.5f + 6.5f * uiScale, 0.36f * uiScale, rgba(0.88f, 0.96f, 1.0f, 0.90f * oa), 1);
        uiFontMul = 1.0f;
    }

    // -------------------------------------------------------------
    // Animated & Interactive First-Time Setup Wizard
    // (100% procedural cosmic SMG atmosphere — works cleanly before game files exist!)
    // -------------------------------------------------------------
    {
        float tgtSetup = mSetupOpen ? 1.0f : 0.0f;
        if (mSetupOpen) {
            mSetupFade += (1.0f - mSetupFade) * (1.0f - expf(-12.0f * dt));
            if (mSetupFade > 0.995f) mSetupFade = 1.0f;
            mSetupTime += dt;
            mSetupSlideAnim += (1.0f - mSetupSlideAnim) * (1.0f - expf(-11.0f * dt));
            if (mSetupSlideAnim > 0.995f) mSetupSlideAnim = 1.0f;
            for (int si = 0; si < 4; si++) {
                if (mSetupStarPop[si] > 0.0f) {
                    mSetupStarPop[si] = std::max(0.0f, mSetupStarPop[si] - dt * 2.2f);
                }
            }
            for (size_t i = 0; i < mSetupRipples.size(); ) {
                mSetupRipples[i].age += dt;
                if (mSetupRipples[i].age >= mSetupRipples[i].maxAge) {
                    mSetupRipples.erase(mSetupRipples.begin() + (ptrdiff_t)i);
                } else {
                    i++;
                }
            }
            for (size_t i = 0; i < mSetupSparks.size(); ) {
                auto& sp = mSetupSparks[i];
                sp.age += dt;
                sp.x += sp.vx * dt;
                sp.y += sp.vy * dt;
                sp.vx *= expf(-2.6f * dt);
                sp.vy *= expf(-2.6f * dt);
                sp.rot += sp.vrot * dt;
                if (sp.age >= sp.maxAge) {
                    mSetupSparks.erase(mSetupSparks.begin() + (ptrdiff_t)i);
                } else {
                    i++;
                }
            }
            mDirty = true;
        } else if (mSetupFade > 0.005f) {
            mSetupFade += (tgtSetup - mSetupFade) * (1.0f - expf(-9.0f * dt));
            if (mSetupFade < 0.01f) mSetupFade = 0.0f;
            mSetupTime += dt;
            mDirty = true;
        }
    }

    if (mSetupFade > 0.01f) {
        float sa = std::max(0.0f, std::min(1.0f, mSetupFade));
        float t = mSetupTime;
        auto scA = [&](Color c) { c.a *= sa; return c; };
        auto pushSetupHit = [&](float x0, float y0, float x1, float y1, int kind, int arg0 = 0) {
            if (mSetupOpen && x1 > x0 && y1 > y0) {
                mSetupHits.push_back({x0, y0, x1, y1, kind, arg0, 0, 0.0f, 0.0f, true});
            }
        };

        // 1. Deep cosmic night-sky gradient backdrop
        if (mPlusEdition) {
            addGradRect(0.0f, 0.0f, w, h,
                        scA(rgba(0.020f, 0.035f, 0.115f, 1.0f)),
                        scA(rgba(0.075f, 0.055f, 0.195f, 1.0f)));
        } else {
            addGradRect(0.0f, 0.0f, w, h,
                        scA(rgba(0.016f, 0.032f, 0.105f, 1.0f)),
                        scA(rgba(0.055f, 0.105f, 0.235f, 1.0f)));
        }

        // Soft drifting cosmic nebula glows
        float neb1X = w * (0.22f + 0.04f * sinf(t * 0.28f));
        float neb1Y = h * (0.28f + 0.05f * cosf(t * 0.23f));
        float neb2X = w * (0.78f + 0.04f * cosf(t * 0.21f));
        float neb2Y = h * (0.74f + 0.05f * sinf(t * 0.26f));
        drawCircle(neb1X, neb1Y, h * 0.42f, scA(mPlusEdition ? rgba(0.18f, 0.72f, 0.96f, 0.10f) : rgba(0.16f, 0.56f, 0.96f, 0.11f)));
        drawCircle(neb2X, neb2Y, h * 0.46f, scA(mPlusEdition ? rgba(0.88f, 0.28f, 0.66f, 0.10f) : rgba(0.98f, 0.72f, 0.18f, 0.09f)));
        drawCircle(w * 0.5f, h * 0.42f, h * 0.36f, scA(mPlusEdition ? rgba(0.42f, 0.34f, 0.92f, 0.09f) : rgba(0.12f, 0.36f, 0.76f, 0.10f)));

        // 2. Multi-layer parallax twinkling starfield & Luma sparkles
        for (int i = 0; i < 54; i++) {
            float h1 = fmodf(sinf((float)(i + 1) * 12.9898f) * 43758.5453f, 1.0f);
            float h2 = fmodf(sinf((float)(i + 1) * 78.2330f) * 24634.6345f, 1.0f);
            if (h1 < 0.0f) h1 += 1.0f;
            if (h2 < 0.0f) h2 += 1.0f;
            int layer = i % 3;
            float speed = (layer == 0) ? 3.5f : (layer == 1 ? 8.0f : 14.0f);
            float sx = fmodf(h1 * w + t * speed + w, w);
            float sy = h2 * h + sinf(t * (0.4f + layer * 0.25f) + (float)i) * (3.0f * uiScale);
            float tw = 0.45f + 0.55f * sinf(t * (1.8f + (i % 5) * 0.55f) + (float)i * 1.9f);
            float sr = ((layer == 0) ? 1.4f : (layer == 1 ? 2.1f : 2.9f)) * uiScale;
            Color stCol;
            if (i % 7 == 0) stCol = mPlusEdition ? rgba(0.62f, 0.94f, 1.0f, 0.88f * tw) : rgba(1.0f, 0.92f, 0.55f, 0.88f * tw);
            else if (i % 11 == 0) stCol = mPlusEdition ? rgba(0.98f, 0.62f, 0.84f, 0.82f * tw) : rgba(0.66f, 0.88f, 1.0f, 0.82f * tw);
            else stCol = rgba(0.94f, 0.97f, 1.0f, (0.30f + 0.55f * tw));

            if (i % 6 == 0) {
                drawSparkle(sx, sy, sr * 2.2f * (0.8f + 0.25f * tw), scA(stCol), t * 0.35f + (float)i);
            } else {
                drawCircle(sx, sy, sr, scA(stCol));
            }
        }

        // Accent palette tailored per edition
        const Color cAccent     = mPlusEdition ? rgba(0.28f, 0.82f, 1.0f, 1.0f)  : rgba(1.0f, 0.82f, 0.24f, 1.0f);
        const Color cAccentRim  = mPlusEdition ? rgba(0.40f, 0.88f, 1.0f, 0.95f) : rgba(0.0f, 0.66f, 1.0f, 0.95f);
        const Color cPriFill    = mPlusEdition ? rgba(0.32f, 0.42f, 0.95f, 1.0f) : rgba(0.0f, 0.58f, 0.96f, 1.0f);
        const Color cPriRim     = mPlusEdition ? rgba(0.55f, 0.92f, 1.0f, 1.0f)  : rgba(0.46f, 0.88f, 1.0f, 1.0f);
        const Color cCardBg     = rgba(0.055f, 0.115f, 0.240f, 0.84f);
        const Color cCardRim    = mPlusEdition ? rgba(0.42f, 0.82f, 1.0f, 0.72f) : rgba(0.32f, 0.74f, 1.0f, 0.68f);
        const Color cDivider    = scA(rgba(0.60f, 0.82f, 1.0f, 0.20f));
        const Color cWhite      = scA(rgba(0.98f, 0.99f, 1.0f, 1.0f));
        const Color cSub        = scA(rgba(0.76f, 0.86f, 0.98f, 0.92f));
        const Color cDarkInk    = scA(rgba(0.10f, 0.14f, 0.22f, 1.0f));
        const Color cGold       = rgba(1.0f, 0.84f, 0.24f, 1.0f);
        const Color cOkGreen    = rgba(0.26f, 0.88f, 0.54f, 1.0f);

        auto drawSetupPill = [&](float x0, float y0, float x1, float y1, const char* label, bool active,
                                 const Color& actFill, const Color& actRim, float txtScale = 0.34f, bool darkText = false) {
            float rad = (y1 - y0) * 0.5f;
            Color rim = active ? actRim : rgba(0.48f, 0.70f, 0.94f, 0.48f);
            Color fill = active ? actFill : rgba(0.09f, 0.17f, 0.32f, 0.82f);
            drawRoundRect(x0, y0 + 2.5f * uiScale, x1, y1 + 2.5f * uiScale, rad, scA(rgba(0.0f, 0.0f, 0.0f, 0.26f)));
            drawRoundRect(x0 - 1.5f * uiScale, y0 - 1.5f * uiScale, x1 + 1.5f * uiScale, y1 + 1.5f * uiScale, rad + 1.5f * uiScale, scA(rim));
            drawRoundRect(x0, y0, x1, y1, rad, scA(fill));
            // Classic Wii glossy top highlight band
            drawRoundRect(x0 + 5.0f * uiScale, y0 + 2.5f * uiScale, x1 - 5.0f * uiScale, (y0 + y1) * 0.5f - 1.0f * uiScale,
                          rad * 0.6f, scA(rgba(1.0f, 1.0f, 1.0f, active ? 0.28f : 0.10f)));
            Color tc = (active && darkText) ? cDarkInk : (active ? cWhite : cSub);
            drawText(label, (x0 + x1) * 0.5f, (y0 + y1) * 0.5f + 5.5f * uiScale, txtScale * uiScale, tc, 1);
        };

        auto drawSetupCard = [&](float x0, float y0, float x1, float y1) {
            float rad = 20.0f * uiScale;
            drawRoundRect(x0, y0 + 6.0f * uiScale, x1, y1 + 6.0f * uiScale, rad, scA(rgba(0.0f, 0.0f, 0.0f, 0.34f)));
            drawRoundRect(x0 - 2.0f * uiScale, y0 - 2.0f * uiScale, x1 + 2.0f * uiScale, y1 + 2.0f * uiScale, rad + 2.0f * uiScale, scA(cCardRim));
            drawRoundRect(x0, y0, x1, y1, rad, scA(cCardBg));
            // Delicate top glossy rim sheen
            drawRoundRect(x0 + 14.0f * uiScale, y0 + 3.0f * uiScale, x1 - 14.0f * uiScale, y0 + 20.0f * uiScale, 9.0f * uiScale, scA(rgba(1.0f, 1.0f, 1.0f, 0.08f)));
        };

        // 3. Top Header: 4-Power-Star Step Indicator (clickable!)
        const float starRowY = 42.0f * uiScale;
        const float starGap = 72.0f * uiScale;
        const float starStartX = w * 0.5f - starGap * 1.5f;
        for (int i = 0; i < 3; i++) {
            float ax = starStartX + i * starGap + 15.0f * uiScale;
            float bx = starStartX + (i + 1) * starGap - 15.0f * uiScale;
            bool lit = (i < mSetupStep);
            drawRoundRect(ax, starRowY - 1.5f * uiScale, bx, starRowY + 1.5f * uiScale, 1.5f * uiScale,
                          scA(lit ? cGold : rgba(0.55f, 0.72f, 0.92f, 0.28f)));
        }
        for (int i = 0; i < 4; i++) {
            float sx = starStartX + i * starGap;
            bool isCur = (i == mSetupStep);
            bool isDone = (i < mSetupStep);
            float popBounce = 1.0f + 0.36f * sinf(mSetupStarPop[i] * 3.14159265f);
            float pulse = isCur ? (1.0f + 0.08f * sinf(t * 4.5f)) : 1.0f;
            float sr = (isCur ? 14.5f : 11.5f) * uiScale * popBounce * pulse;
            if (isCur) {
                drawCircle(sx, starRowY, sr * 1.48f, scA(rgba(cAccent.r, cAccent.g, cAccent.b, 0.24f)));
            }
            if (isDone || isCur) {
                drawStar(sx, starRowY, sr * 1.18f, scA(rgba(0.18f, 0.12f, 0.02f, 0.72f)), isCur ? sinf(t * 2.2f) * 0.14f : 0.0f);
                drawStar(sx, starRowY, sr, scA(isCur ? cAccent : cGold), isCur ? sinf(t * 2.2f) * 0.14f : 0.0f);
                drawStar(sx, starRowY - 0.8f * uiScale, sr * 0.56f, scA(rgba(1.0f, 0.98f, 0.86f, 0.88f)), isCur ? sinf(t * 2.2f) * 0.14f : 0.0f);
            } else {
                drawStar(sx, starRowY, sr * 1.05f, scA(rgba(0.32f, 0.48f, 0.68f, 0.45f)), 0.0f);
                drawStar(sx, starRowY, sr * 0.76f, scA(rgba(0.08f, 0.16f, 0.30f, 0.82f)), 0.0f);
            }
            pushSetupHit(sx - 26.0f * uiScale, starRowY - 26.0f * uiScale, sx + 26.0f * uiScale, starRowY + 26.0f * uiScale, HIT_SETUP_GOTO, i);
        }

        // Slide offset for smooth step transitions
        float ease = 1.0f - powf(1.0f - mSetupSlideAnim, 3.0f);
        float slideX = (1.0f - ease) * (float)mSetupSlideDir * 72.0f * uiScale;
        float contentAlpha = sa * (0.25f + 0.75f * ease);
        auto ccA = [&](Color c) { c.a *= contentAlpha; return c; };

        float cardW = std::min(w - 56.0f * uiScale, 760.0f * uiScale);
        float cardX0 = (w - cardW) * 0.5f + slideX;
        float cardX1 = cardX0 + cardW;

        // Helper for compact header badge on Steps 1-3
        auto drawStepHeader = [&](const char* title, const char* subtitle) {
            float hy = 98.0f * uiScale;
            drawLogoStar(cardX0 + 28.0f * uiScale, hy - 4.0f * uiScale, 20.0f * uiScale, t * 0.85f, contentAlpha);
            drawText(title, cardX0 + 62.0f * uiScale, hy + 2.0f * uiScale, 0.58f * uiScale, ccA(rgba(1, 1, 1, 1)), 0);
            drawText(subtitle, cardX0 + 62.0f * uiScale, hy + 24.0f * uiScale, 0.31f * uiScale, ccA(rgba(0.76f, 0.86f, 0.98f, 0.92f)), 0);
        };

        // 4. Step Content
        if (mSetupStep == 0) {
            // ---------- STEP 0: WELCOME ----------
            float heroY = h * 0.36f + sinf(t * 2.1f) * 7.0f * uiScale;
            float heroR = std::min(88.0f * uiScale, h * 0.145f);
            float cx = w * 0.5f + slideX;

            // Subtle orbiting accent sparkles around the hero star
            for (int k = 0; k < 4; k++) {
                float ang = t * 0.85f + (float)k * 1.5707963f;
                float ox = cx + cosf(ang) * heroR * 1.48f;
                float oy = heroY + sinf(ang) * heroR * 0.62f;
                float tw = 0.65f + 0.35f * sinf(t * 4.2f + (float)k * 1.7f);
                drawSparkle(ox, oy, 7.5f * uiScale * tw, ccA(k % 2 == 0 ? cGold : cAccentRim), t * 1.2f);
            }
            drawLogoStar(cx, heroY, heroR, sinf(t * 0.9f) * 0.22f + t * 0.45f, contentAlpha);

            const char* appName = mPlusEdition ? "GalaxyMobile+" : "GalaxyMobile";
            float titleY = heroY + heroR + 48.0f * uiScale;
            drawText(appName, cx, titleY + 2.5f * uiScale, 0.92f * uiScale, ccA(rgba(0, 0, 0, 0.45f)), 1);
            drawText(appName, cx, titleY, 0.92f * uiScale, ccA(rgba(1, 1, 1, 1)), 1);

            // Version pill badge
            float vW = 132.0f * uiScale, vH = 24.0f * uiScale;
            float vY = titleY + 12.0f * uiScale;
            drawRoundRect(cx - vW * 0.5f, vY, cx + vW * 0.5f, vY + vH, vH * 0.5f,
                          ccA(mPlusEdition ? rgba(0.28f, 0.82f, 1.0f, 0.24f) : rgba(1.0f, 0.82f, 0.24f, 0.22f)));
            drawText("v0.8.0 stable", cx, vY + 16.5f * uiScale, 0.29f * uiScale, ccA(cAccent), 1);

            drawText("Tap anywhere for stardust, or begin setup to customize your experience.",
                     cx, vY + 52.0f * uiScale, 0.33f * uiScale, ccA(rgba(0.80f, 0.89f, 1.0f, 0.92f)), 1);

            // Primary pulsing CTA button
            float btnW = 248.0f * uiScale, btnH = 52.0f * uiScale;
            float btnY = std::min(h - 94.0f * uiScale, vY + 74.0f * uiScale);
            float pulseGlow = 0.22f + 0.14f * sinf(t * 3.8f);
            drawRoundRect(cx - btnW * 0.5f - 5.0f * uiScale, btnY - 5.0f * uiScale,
                          cx + btnW * 0.5f + 5.0f * uiScale, btnY + btnH + 5.0f * uiScale,
                          (btnH + 10.0f * uiScale) * 0.5f, ccA(rgba(cPriRim.r, cPriRim.g, cPriRim.b, pulseGlow)));
            drawSetupPill(cx - btnW * 0.5f, btnY, cx + btnW * 0.5f, btnY + btnH, "Start Setup", true, cPriFill, cPriRim, 0.44f);
            pushSetupHit(cx - btnW * 0.5f, btnY, cx + btnW * 0.5f, btnY + btnH, HIT_SETUP_START);

            float skW = 148.0f * uiScale, skH = 32.0f * uiScale;
            float skY = btnY + btnH + 10.0f * uiScale;
            if (skY + skH <= h - 6.0f * uiScale) {
                drawText("Skip for now", cx, skY + 20.0f * uiScale, 0.32f * uiScale, ccA(rgba(0.70f, 0.82f, 0.96f, 0.85f)), 1);
                pushSetupHit(cx - skW * 0.5f, skY, cx + skW * 0.5f, skY + skH, HIT_SETUP_SKIP);
            }
        } else if (mSetupStep == 1) {
            // ---------- STEP 1: DISPLAY & LANGUAGE ----------
            drawStepHeader("Display & Language", "Choose how Super Mario Galaxy fills your screen");

            float cY0 = 144.0f * uiScale;
            float rowH = std::min(74.0f * uiScale, (h - 246.0f * uiScale) / 4.0f);
            float cY1 = cY0 + rowH * 4.0f + 16.0f * uiScale;
            float padX = 26.0f * uiScale;
            drawSetupCard(cardX0, cY0, cardX1, cY1);

            // Row 0: Aspect Ratio
            {
                float ry = cY0 + 8.0f * uiScale;
                float midY = ry + rowH * 0.5f;
                drawText("Aspect Ratio", cardX0 + padX, midY - 2.0f * uiScale, 0.40f * uiScale, cWhite, 0);
                drawText("16:9 widescreen, 4:3 classic, or Full", cardX0 + padX, midY + 17.0f * uiScale, 0.27f * uiScale, cSub, 0);
                static const char* kAsp[3] = { "16:9", "4:3", "Full" };
                float bw = 74.0f * uiScale, gap = 8.0f * uiScale, bh = 36.0f * uiScale;
                float xStart = cardX1 - padX - (bw * 3.0f + gap * 2.0f);
                for (int i = 0; i < 3; i++) {
                    float bx0 = xStart + i * (bw + gap);
                    drawSetupPill(bx0, midY - bh * 0.5f, bx0 + bw, midY + bh * 0.5f, kAsp[i], mSettings.aspectMode == i, cPriFill, cPriRim, 0.33f);
                    pushSetupHit(bx0, midY - bh * 0.5f - 6.0f * uiScale, bx0 + bw, midY + bh * 0.5f + 6.0f * uiScale, HIT_SETUP_ASPECT, i);
                }
            }

            // Row 1: Resolution Preset
            {
                float ry = cY0 + 8.0f * uiScale + rowH;
                drawRoundRect(cardX0 + padX, ry, cardX1 - padX, ry + 1.2f * uiScale, 0.0f, cDivider);
                float midY = ry + rowH * 0.5f;
                drawText("Resolution", cardX0 + padX, midY - 2.0f * uiScale, 0.40f * uiScale, cWhite, 0);
                drawText("Higher looks sharper, lower saves battery", cardX0 + padX, midY + 17.0f * uiScale, 0.27f * uiScale, cSub, 0);
                static const char* kResLbl[5] = { "SD", "720p", "900p", "1080p", "Ultra" };
                static const int kResVal[5] = { 4, 0, 1, 2, 3 };
                float bw = 58.0f * uiScale, gap = 6.0f * uiScale, bh = 36.0f * uiScale;
                float xStart = cardX1 - padX - (bw * 5.0f + gap * 4.0f);
                for (int i = 0; i < 5; i++) {
                    float bx0 = xStart + i * (bw + gap);
                    bool act = (mSettings.graphicsPreset == kResVal[i]);
                    drawSetupPill(bx0, midY - bh * 0.5f, bx0 + bw, midY + bh * 0.5f, kResLbl[i], act, cPriFill, cPriRim, 0.29f);
                    pushSetupHit(bx0, midY - bh * 0.5f - 6.0f * uiScale, bx0 + bw, midY + bh * 0.5f + 6.0f * uiScale, HIT_SETUP_RES, kResVal[i]);
                }
            }

            // Row 2: Camera Cutout
            {
                float ry = cY0 + 8.0f * uiScale + rowH * 2.0f;
                drawRoundRect(cardX0 + padX, ry, cardX1 - padX, ry + 1.2f * uiScale, 0.0f, cDivider);
                float midY = ry + rowH * 0.5f;
                drawText("Camera Cutout", cardX0 + padX, midY - 2.0f * uiScale, 0.40f * uiScale, cWhite, 0);
                drawText("Extend game behind display notch / punch-hole", cardX0 + padX, midY + 17.0f * uiScale, 0.27f * uiScale, cSub, 0);
                float swW = 58.0f * uiScale, swH = 30.0f * uiScale;
                drawWiiSwitch(cardX1 - padX - swW, midY - swH * 0.5f, swW, swH, mSwAnimCameraCutout, contentAlpha);
                pushSetupHit(cardX0 + 10.0f * uiScale, ry, cardX1 - 10.0f * uiScale, ry + rowH, HIT_SETUP_CUTOUT);
            }

            // Row 3: Game Language
            {
                float ry = cY0 + 8.0f * uiScale + rowH * 3.0f;
                drawRoundRect(cardX0 + padX, ry, cardX1 - padX, ry + 1.2f * uiScale, 0.0f, cDivider);
                float midY = ry + rowH * 0.5f;
                drawText("Game Language", cardX0 + padX, midY - 2.0f * uiScale, 0.40f * uiScale, cWhite, 0);
                drawText("Tap arrows to cycle text language", cardX0 + padX, midY + 17.0f * uiScale, 0.27f * uiScale, cSub, 0);
                static const char* kLangs[7] = { "English", "Espanol", "Francais", "Deutsch", "Italiano", "Nederlands", "Japanese" };
                int curLang = std::max(0, std::min(6, mSettings.languageIndex));
                float arrW = 38.0f * uiScale, midW = 136.0f * uiScale, gap = 8.0f * uiScale, bh = 36.0f * uiScale;
                float rx1 = cardX1 - padX;
                float rx0 = rx1 - arrW;
                float mx1 = rx0 - gap;
                float mx0 = mx1 - midW;
                float lx1 = mx0 - gap;
                float lx0 = lx1 - arrW;
                drawSetupPill(lx0, midY - bh * 0.5f, lx1, midY + bh * 0.5f, "<", false, cPriFill, cPriRim, 0.36f);
                drawSetupPill(mx0, midY - bh * 0.5f, mx1, midY + bh * 0.5f, kLangs[curLang], true, cPriFill, cPriRim, 0.32f);
                drawSetupPill(rx0, midY - bh * 0.5f, rx1, midY + bh * 0.5f, ">", false, cPriFill, cPriRim, 0.36f);
                pushSetupHit(lx0, midY - bh * 0.5f - 6.0f * uiScale, lx1, midY + bh * 0.5f + 6.0f * uiScale, HIT_SETUP_LANG, -1);
                pushSetupHit(mx0, midY - bh * 0.5f - 6.0f * uiScale, mx1, midY + bh * 0.5f + 6.0f * uiScale, HIT_SETUP_LANG, 1);
                pushSetupHit(rx0, midY - bh * 0.5f - 6.0f * uiScale, rx1, midY + bh * 0.5f + 6.0f * uiScale, HIT_SETUP_LANG, 1);
            }
        } else if (mSetupStep == 2) {
            // ---------- STEP 2: CONTROLS & COMFORT ----------
            drawStepHeader("Controls & Comfort", "Tune touch controls, motion, haptics, and telemetry");

            float cY0 = 144.0f * uiScale;
            float rowH = std::min(62.0f * uiScale, (h - 246.0f * uiScale) / 5.0f);
            float cY1 = cY0 + rowH * 5.0f + 16.0f * uiScale;
            float padX = 26.0f * uiScale;
            float swW = 56.0f * uiScale, swH = 29.0f * uiScale;
            drawSetupCard(cardX0, cY0, cardX1, cY1);

            auto drawSetupToggleRow = [&](int idx, const char* title, const char* sub, float anim, int hitKind) {
                float ry = cY0 + 8.0f * uiScale + rowH * idx;
                if (idx > 0) drawRoundRect(cardX0 + padX, ry, cardX1 - padX, ry + 1.2f * uiScale, 0.0f, cDivider);
                float midY = ry + rowH * 0.5f;
                drawText(title, cardX0 + padX, midY - 2.0f * uiScale, 0.39f * uiScale, cWhite, 0);
                drawText(sub, cardX0 + padX, midY + 16.0f * uiScale, 0.26f * uiScale, cSub, 0);
                drawWiiSwitch(cardX1 - padX - swW, midY - swH * 0.5f, swW, swH, anim, contentAlpha);
                pushSetupHit(cardX0 + 10.0f * uiScale, ry, cardX1 - 10.0f * uiScale, ry + rowH, hitKind);
            };

            drawSetupToggleRow(0, "On-Screen Controls", "Disable if you play with a Bluetooth controller", mSwAnimShowControls, HIT_SETUP_CONTROLS);
            drawSetupToggleRow(1, "Pointer Passthrough", "Allow Star Pointer to glide across buttons", mSwAnimPointerPassthrough, HIT_SETUP_PASSTHROUGH);
            {
                float ry = cY0 + 8.0f * uiScale + rowH * 2;
                drawRoundRect(cardX0 + padX, ry, cardX1 - padX, ry + 1.2f * uiScale, 0.0f, cDivider);
                float midY = ry + rowH * 0.5f;
                drawText("Tilt Galaxies", cardX0 + padX, midY - 2.0f * uiScale, 0.39f * uiScale, cWhite, 0);
                drawText("Motion steering for Star Ball & Manta Ray", cardX0 + padX, midY + 16.0f * uiScale, 0.26f * uiScale, cSub, 0);
                float bw = 82.0f * uiScale, gap = 8.0f * uiScale, bh = 34.0f * uiScale;
                float gx0 = cardX1 - padX - (bw * 2.0f + gap);
                drawSetupPill(gx0, midY - bh * 0.5f, gx0 + bw, midY + bh * 0.5f, "Gyro", mSettings.gyroTilt, cPriFill, cPriRim, 0.32f);
                drawSetupPill(gx0 + bw + gap, midY - bh * 0.5f, gx0 + bw * 2.0f + gap, midY + bh * 0.5f, "Stick", !mSettings.gyroTilt, cPriFill, cPriRim, 0.32f);
                pushSetupHit(gx0, midY - bh * 0.5f - 6.0f * uiScale, gx0 + bw, midY + bh * 0.5f + 6.0f * uiScale, HIT_SETUP_GYRO, 1);
                pushSetupHit(gx0 + bw + gap, midY - bh * 0.5f - 6.0f * uiScale, gx0 + bw * 2.0f + gap, midY + bh * 0.5f + 6.0f * uiScale, HIT_SETUP_GYRO, 0);
            }
            drawSetupToggleRow(3, "Vibration & Haptics", "Phone & controller rumble feedback", mSwAnimHaptics, HIT_SETUP_HAPTICS);
            drawSetupToggleRow(4, "Performance Counter", "Show customizable FPS / Temp overlay", mSwAnimFpsCounter, HIT_SETUP_FPS);
        } else {
            // ---------- STEP 3: GAME DATA & READY ----------
            drawStepHeader("Game Data & Launch", "Everything is saved automatically to your device");

            float cY0 = 148.0f * uiScale;
            float cY1 = std::min(h - 98.0f * uiScale, cY0 + 290.0f * uiScale);
            float cx = (cardX0 + cardX1) * 0.5f;
            drawSetupCard(cardX0, cY0, cardX1, cY1);

            bool hasData = mCachedHasData;
            bool storageOk = (!hasCookerStatus) || cookSt.storageGranted;
            float iconY = cY0 + 62.0f * uiScale;
            if (hasData) {
                float glow = 0.24f + 0.12f * sinf(t * 4.0f);
                drawCircle(cx, iconY, 44.0f * uiScale, scA(rgba(1.0f, 0.84f, 0.24f, glow)));
                drawStar(cx, iconY, 31.0f * uiScale, scA(cGold), sinf(t * 2.2f) * 0.12f);
                drawStar(cx, iconY - 1.5f * uiScale, 16.0f * uiScale, scA(rgba(1.0f, 0.98f, 0.85f, 0.92f)), sinf(t * 2.2f) * 0.12f);
                drawText("Game Data Ready!", cx, iconY + 56.0f * uiScale, 0.52f * uiScale, scA(cOkGreen), 1);
                drawText("/sdcard/GalaxyData detected and ready for launch", cx, iconY + 79.0f * uiScale, 0.29f * uiScale, cSub, 1);
            } else {
                drawCircle(cx, iconY, 38.0f * uiScale, scA(rgba(cAccent.r, cAccent.g, cAccent.b, 0.18f)));
                drawSparkle(cx, iconY, 22.0f * uiScale, scA(cAccent), t * 0.8f);
                drawText("Game Data Required", cx, iconY + 56.0f * uiScale, 0.50f * uiScale, cWhite, 1);
                drawText("Select your legally dumped .rvz, .wbfs, .iso or folder", cx, iconY + 79.0f * uiScale, 0.29f * uiScale, cSub, 1);

                float actY = iconY + 98.0f * uiScale;
                float bw = 186.0f * uiScale, bh = 40.0f * uiScale, gap = 12.0f * uiScale;
                if (!storageOk) {
                    float total = bw * 2.0f + gap;
                    float sx0 = cx - total * 0.5f;
                    drawSetupPill(sx0, actY, sx0 + bw, actY + bh, "Grant Storage", true, cGold, rgba(1.0f, 0.94f, 0.62f, 1.0f), 0.32f, true);
                    pushSetupHit(sx0, actY, sx0 + bw, actY + bh, HIT_SETUP_GRANT_STORAGE);
                    drawSetupPill(sx0 + bw + gap, actY, sx0 + total, actY + bh, "Open Game Setup", true, cPriFill, cPriRim, 0.32f);
                    pushSetupHit(sx0 + bw + gap, actY, sx0 + total, actY + bh, HIT_SETUP_OPEN_INSTALLER);
                } else {
                    float total = bw + 116.0f * uiScale + gap;
                    float sx0 = cx - total * 0.5f;
                    drawSetupPill(sx0, actY, sx0 + bw, actY + bh, "Open Game Setup", true, cPriFill, cPriRim, 0.33f);
                    pushSetupHit(sx0, actY, sx0 + bw, actY + bh, HIT_SETUP_OPEN_INSTALLER);
                    drawSetupPill(sx0 + bw + gap, actY, sx0 + total, actY + bh, "Rescan", false, cPriFill, cPriRim, 0.32f);
                    pushSetupHit(sx0 + bw + gap, actY, sx0 + total, actY + bh, HIT_SETUP_RESCAN);
                }
            }

            // Summary chips of chosen preferences
            static const char* kAspS[3] = { "16:9", "4:3", "Full" };
            static const char* kResS[5] = { "720p", "900p", "1080p", "Ultra", "SD" };
            static const char* kLangS[7] = { "EN", "ES", "FR", "DE", "IT", "NL", "JP" };
            char sumBuf[128];
            snprintf(sumBuf, sizeof(sumBuf), "%s  •  %s  •  %s  •  %s  •  %s",
                     kAspS[std::max(0, std::min(2, mSettings.aspectMode))],
                     kResS[std::max(0, std::min(4, mSettings.graphicsPreset))],
                     kLangS[std::max(0, std::min(6, mSettings.languageIndex))],
                     mSettings.showControls ? "Touch" : "Gamepad",
                     mSettings.gyroTilt ? "Gyro" : "Stick");
            float sumY = cY1 - 24.0f * uiScale;
            drawRoundRect(cx - 210.0f * uiScale, sumY - 17.0f * uiScale, cx + 210.0f * uiScale, sumY + 13.0f * uiScale, 15.0f * uiScale,
                          scA(rgba(0.14f, 0.24f, 0.42f, 0.72f)));
            drawText(sumBuf, cx, sumY + 3.0f * uiScale, 0.29f * uiScale, cWhite, 1);
        }

        // 5. Bottom Navigation Bar (Steps 1-3)
        if (mSetupStep > 0) {
            float navY = h - 72.0f * uiScale;
            float navH = 46.0f * uiScale;
            float backW = 132.0f * uiScale;
            float nextW = (mSetupStep == 3) ? 210.0f * uiScale : 156.0f * uiScale;
            drawSetupPill(cardX0, navY, cardX0 + backW, navY + navH, "Back", false, cPriFill, cPriRim, 0.36f);
            pushSetupHit(cardX0, navY, cardX0 + backW, navY + navH, HIT_SETUP_PREV);

            if (mSetupStep < 3) {
                drawSetupPill(cardX1 - nextW, navY, cardX1, navY + navH, "Next", true, cPriFill, cPriRim, 0.38f);
                pushSetupHit(cardX1 - nextW, navY, cardX1, navY + navH, HIT_SETUP_NEXT);
            } else {
                const char* finLbl = mCachedHasData ? "Launch Galaxy!" : "Finish Setup";
                drawSetupPill(cardX1 - nextW, navY, cardX1, navY + navH, finLbl, true,
                              mCachedHasData ? cGold : cPriFill,
                              mCachedHasData ? rgba(1.0f, 0.96f, 0.68f, 1.0f) : cPriRim,
                              0.38f, mCachedHasData);
                pushSetupHit(cardX1 - nextW, navY, cardX1, navY + navH, HIT_SETUP_FINISH);
            }
        }

        // 6. Interactive Cosmic Tap Ripples & Burst Sparkles (drawn on top!)
        for (const auto& rp : mSetupRipples) {
            float u = std::max(0.0f, std::min(1.0f, rp.age / rp.maxAge));
            float r = (10.0f + u * 64.0f) * uiScale;
            float a = (1.0f - u) * (1.0f - u) * 0.72f * sa;
            drawRing(rp.x, rp.y, r, 0.86f, rgba(rp.r, rp.g, rp.b, a));
        }
        for (const auto& sp : mSetupSparks) {
            float u = std::max(0.0f, std::min(1.0f, sp.age / sp.maxAge));
            float a = (1.0f - u) * 0.95f * sa;
            drawSparkle(sp.x, sp.y, sp.size * uiScale * (1.0f - u * 0.45f), rgba(sp.r, sp.g, sp.b, a), sp.rot);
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
    bool boundAdditive = false;
    bool boundScissor = false;
    int boundScX = -1, boundScY = -1, boundScW = -1, boundScH = -1;
    float boundBR = -1.0f, boundBG = -1.0f, boundBB = -1.0f;
    for (const auto& b : mBatches) {
        if (b.vertCount == 0) continue;
        if (b.scissor != boundScissor) {
            if (b.scissor) glEnable(GL_SCISSOR_TEST);
            else glDisable(GL_SCISSOR_TEST);
            boundScissor = b.scissor;
        }
        if (b.scissor && (b.scX != boundScX || b.scY != boundScY || b.scW != boundScW || b.scH != boundScH)) {
            glScissor(b.scX, b.scY, b.scW, b.scH);
            boundScX = b.scX; boundScY = b.scY; boundScW = b.scW; boundScH = b.scH;
        }
        unsigned int tex = b.tex ? b.tex : mFontTex;
        if (tex != boundTex) {
            glBindTexture(GL_TEXTURE_2D, tex);
            boundTex = tex;
        }
        if (b.additive != boundAdditive) {
            glBlendFunc(GL_SRC_ALPHA, b.additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
            boundAdditive = b.additive;
        }
        if (mTevBlackLoc >= 0 && (b.br != boundBR || b.bg != boundBG || b.bb != boundBB)) {
            glUniform3f(mTevBlackLoc, b.br, b.bg, b.bb);
            boundBR = b.br; boundBG = b.bg; boundBB = b.bb;
        }
        glDrawArrays(GL_TRIANGLES, (GLint)b.startVert, (GLsizei)b.vertCount);
    }
    if (boundScissor) {
        glDisable(GL_SCISSOR_TEST);
    }
    if (boundAdditive) {
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }

    glBindVertexArray(0);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

}  // namespace mobile_ui
