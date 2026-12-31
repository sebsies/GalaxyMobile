#pragma once

#include <android/input.h>
#include <stdint.h>
#include <string>
#include <vector>
#include "port/input.h"
#include "port/net.h"

namespace mobile_ui {

// In-shader vertex for 2D batching
struct UIVertex {
    float x, y;
    float u, v;
    float r, g, b, a;
    float mode;   // 0 = rect, 1 = circle/ring, 2 = font glyph, 3 = cogwheel, 4 = close 'X'
    float param;  // ring: inner ratio; rect: corner radius ratio; cogwheel: rot angle
    float aspect; // rect aspect ratio (w/h or h/w)
    float extra;  // rect: 0 = horiz/square, 1 = vert
};

// Unified bind code:
//   0 = unbound ("None")
//   > 0 = Android AKEYCODE_* key code
//   < 0 = virtual analog hat / trigger / stick digital direction
enum PadBindCode : int32_t {
    PAD_BIND_NONE      = 0,
    PAD_BIND_HAT_LEFT  = -1,
    PAD_BIND_HAT_RIGHT = -2,
    PAD_BIND_HAT_UP    = -3,
    PAD_BIND_HAT_DOWN  = -4,
    PAD_BIND_L2_ANALOG = -5,
    PAD_BIND_R2_ANALOG = -6,
    PAD_BIND_LS_LEFT   = -7,
    PAD_BIND_LS_RIGHT  = -8,
    PAD_BIND_LS_UP     = -9,
    PAD_BIND_LS_DOWN   = -10,
    PAD_BIND_RS_LEFT   = -11,
    PAD_BIND_RS_RIGHT  = -12,
    PAD_BIND_RS_UP     = -13,
    PAD_BIND_RS_DOWN   = -14,
};

enum PadAction : int {
    PAD_ACT_JUMP = 0,          // A (Jump / Confirm)       -> 0x0800
    PAD_ACT_SHOOT,             // B (Star Bit / Cancel)    -> 0x0400
    PAD_ACT_SPIN,              // Spin / Shake             -> 0x0020
    PAD_ACT_SPIN_ALT,          // Spin (Alt)               -> 0x0020
    PAD_ACT_CROUCH,            // Z (Crouch / Pound)       -> 0x2000
    PAD_ACT_CENTER_CAM,        // C (Center Cam / Exit FP) -> 0x4000 | 0x0004
    PAD_ACT_FIRST_PERSON,      // First-Person View        -> 0x0008
    PAD_ACT_CAM_LEFT,          // Camera Orbit Left        -> 0x0001
    PAD_ACT_CAM_RIGHT,         // Camera Orbit Right       -> 0x0002
    PAD_ACT_PAUSE,             // Plus (+) / Pause         -> 0x0010
    PAD_ACT_MAP,               // Minus (-) / Star Map     -> 0x1000
    PAD_ACT_RECENTER_PTR,      // Recenter Star Pointer    -> port action
    PAD_ACT_OPEN_SETTINGS,     // Toggle Settings Menu     -> port action
    PAD_ACT_COUNT
};

static constexpr int kPadActionCount = PAD_ACT_COUNT;
static constexpr int kPadBindSlots = 2;

const char* padActionName(int action);
void padBindName(int32_t code, char* out, size_t outSz);

struct Settings {
    bool showControls = true;
    bool fullscreen = false;
    int aspectMode = 0; // 0 = 16:9 Framed, 1 = 4:3 Classic, 2 = Fullscreen (Ultrawide Hor+)
    bool showCameraCutout = true;
    int languageIndex = 0;
    int playerCharacter = 0;
    float opacity = 0.65f;
    float scale = 1.0f;
    bool dynamicStick = true;
    float stickOffsetX = 0.0f;
    float stickOffsetY = 0.0f;
    float buttonOffsetX = 0.0f;
    float buttonOffsetY = 0.0f;
    float btnAOffsetX = 0.0f;
    float btnAOffsetY = 0.0f;
    float btnBOffsetX = 0.0f;
    float btnBOffsetY = 0.0f;
    float btnSpinOffsetX = 0.0f;
    float btnSpinOffsetY = 0.0f;
    float btnZOffsetX = 0.0f;
    float btnZOffsetY = 0.0f;
    float btnPlusOffsetX = 0.0f;
    float btnPlusOffsetY = 0.0f;
    float hudSpread = 1.0f; // 0.65 (closer to center) .. 1.35 (farther to edges)
    float fontScale = 1.0f; // 0.75 (smaller) .. 1.35 (bigger) for Settings/Setup UI text
    bool showDpad = true;
    bool dpadOnRight = false;
    float dpadOffsetX = 0.0f;
    float dpadOffsetY = 0.0f;
    bool rightStickPointer = true;
    float rightStickSensitivity = 1.0f;
    bool pointerPassthroughControls = false;
    bool gyroTilt = true;

    // Full Physical Controller Mapping
    int32_t padBindings[kPadActionCount][kPadBindSlots] = {};
    bool padSwapSticks = false;
    float padLeftDeadzone = 0.15f;
    float padRightDeadzone = 0.10f;
    float padTriggerThreshold = 0.30f;
    int padRightStickMode = 0; // 0 = Pointer, 1 = Camera, 2 = Off
    bool padInvertRightX = false;
    bool padInvertRightY = false;

    void resetPadBindings(int preset = 0); // 0=Standard, 1=Nintendo, 2=Xbox/PS

    Settings() { resetPadBindings(0); }
    bool showFpsCounter = false;
    bool fpsShowFps = true;
    bool fpsShowCpuUsage = false;
    bool fpsShowGpuUsage = false;
    bool fpsShowCpuTemp = false;
    bool fpsShowGpuTemp = false;
    bool fpsShowBattTemp = false;
    bool fpsShowBattPct = false;
    bool fpsTempFahrenheit = false;
    float fpsOffsetX = 0.0f;
    float fpsOffsetY = 0.0f;
    float fpsScale = 1.0f;
    int fpsLimit = 60;

    // Graphics Preset: 0=Low (720p), 1=Medium (900p), 2=High (1080p normal, default), 3=Ultra (Native), 4=SD (480p Wii Native)
    int graphicsPreset = 2;

    // HD UI & HUD Upscaler (high-res crisp UI, icons & fonts, ON by default)
    bool hdUiTextures = true;

    // Wii Remote safety / wrist-strap splash screen on startup (OFF by default)
    bool showWiiStrapSplash = false;

    // First-time interactive setup wizard completed flag
    bool setupCompleted = false;

    // Advanced Mods (all OFF by default, user preferences saved and restored across sessions)
    bool modSkipCutscenes = false;
    bool modInfiniteHealth = false;
    bool modInfinitePowerup = false;
    bool modAdvancedHaptics = false;
    int vibDeviceId = -1; // -1 = Auto, 0 = Phone, >0 = Android InputDevice ID
    char vibDeviceName[64] = {};
    bool modFlightEverywhere = false;

    void load(const std::string& path);
    void save(const std::string& path) const;
};

class UIOverlay {
public:
    static UIOverlay& get();

    bool init();
    void setSavePath(const std::string& path);

    // Processes an Android motion or key event.
    // Returns true if consumed (e.g., settings menu or virtual controls).
    bool handleInput(const AInputEvent* event, PortPadState& pad,
                     int screenW, int screenH, int vpX, int vpY, int vpW, int vpH);

    // Render the overlay (touch controls + settings menu)
    void render(int screenW, int screenH, int vpX = 0, int vpY = 0, int vpW = 0, int vpH = 0);

    bool needsRedraw();
    bool isSettingsOpen() const { return mSettingsOpen || mDrawerAnim > 0.01f; }
    void closeSettings(bool playCloseSe = true);
    void openSettings();
    void openWarpView();
    bool handleBackButton();
    bool isControllerMappingOpen() const { return mSettingsOpen && mPadMapOpen; }
    bool isListeningForBind() const { return mSettingsOpen && mPadMapOpen && mPadListenAction >= 0; }
    bool handleBindCaptureKey(int32_t keyCode);
    bool handleBindCaptureAxis(int32_t bindCode);
    void notifyGamepadInputLabel(const char* label);
    void openInstallerView(int mode); // 1 = Game Setup/Cooker, 2 = Riivolution Mod Studio
    void openSetupWizard();
    bool isSetupOpen() const { return mSetupOpen || mSetupFade > 0.01f; }
    void setPointer(float x, float y, float maxX = 1.0f);
    void setFps(float fps);
    void invalidatePerf() { mDirty = true; }
    void setLoadingState(bool loading);
    void tickMenuTouch(PortPadState& pad, int screenW, int screenH);
    bool isInDirectMenuMode() const;
    void invalidateStatusCache() { mLastStatusProbeNs = 0; mLastCookerPollNs = 0; mDirty = true; }
    Settings& settings() { return mSettings; }
    void setPlusEdition(bool plus) { mPlusEdition = plus; }
    bool isPlusEdition() const { return mPlusEdition; }

private:
    UIOverlay();

    Settings mSettings;
    std::string mSavePath;
    bool mPlusEdition = false;
    bool mInitialized = false;
    bool mDirty = false;

    // UI state
    bool mSettingsOpen = false;
    bool mSuppressTouchUntilUp = false;
    int64_t mPauseGuardUntilNs = 0;
    float mDrawerAnim = 0.0f; // 0.0 = closed offscreen, 1.0 = fully open
    int64_t mLastAnimTime = 0;
    bool mEditLayoutMode = false;
    int mDraggingCluster = 0; // 0=none, 1=stick, 2=legacy btns, 3=dpad, 4=fps pos, 5=fps resize, 6=save, 7=reset, 8=A, 9=B, 10=SPIN, 11=Z, 12=PLUS
    int mDragPointerId = -1;
    bool mEditSavePressed = false;
    bool mEditResetPressed = false;
    float mDragStartX = 0.0f, mDragStartY = 0.0f;
    float mInitialStickOfsX = 0.0f, mInitialStickOfsY = 0.0f;
    float mInitialBtnOfsX = 0.0f, mInitialBtnOfsY = 0.0f;
    float mInitialDpadOfsX = 0.0f, mInitialDpadOfsY = 0.0f;
    float mInitialFpsOfsX = 0.0f, mInitialFpsOfsY = 0.0f;
    float mInitialFpsScale = 1.0f;
    float mFpsBasePillW = 90.0f;
    void computeFpsRect(int screenW, int screenH, float& outX, float& outY, float& outW, float& outH, float& outBaseW) const;

    // Settings Navigation & Scrolling
    int mSettingsTab = 0;              // 0=Controls, 1=Display, 2=Mods/System, 3=Netplay, 4=System(Plus)
    float mDrawerScrollY = 0.0f;       // Current scroll offset (pixels)
    float mDrawerScrollTarget = 0.0f;
    float mSettingsMaxScroll = 0.0f;
    float mDeckTopY = 0.0f;
    float mDeckBottomY = 0.0f;
    float mDeckLeftX = 0.0f;
    bool mDrawerIsScrolling = false;
    int mDrawerScrollPointerId = -1;
    float mDrawerTouchStartY = 0.0f;
    float mDrawerTouchStartX = 0.0f;
    float mDrawerScrollStartOffset = 0.0f;

    // Fluid Observatory Tab Indicator Animation
    float mTabIndicatorY = 0.0f;
    float mTabIndicatorH = 0.0f;
    float mTabTargetY = 0.0f;
    float mTabTargetH = 0.0f;

    // Fluid Switch Knob Animations (0.0 = OFF, 1.0 = ON)
    float mSwAnimShowControls = 1.0f;
    float mSwAnimShowDpad = 1.0f;
    float mSwAnimCameraCutout = 1.0f;
    int mActiveSliderKind = 0;
    float mActiveSliderX0 = 0.0f;
    float mActiveSliderX1 = 0.0f;
    float mSwAnimHdUi = 1.0f;
    float mSwAnimWiiStrap = 0.0f;
    float mSwAnimSkipCutscenes = 0.0f;
    float mSwAnimInfiniteHp = 0.0f;
    float mSwAnimInfinitePowerup = 0.0f;
    float mSwAnimHaptics = 0.0f;
    float mSwAnimFlightEverywhere = 0.0f;
    float mSwAnimFpsCounter = 0.0f;
    float mSwAnimFpsShowFps = 1.0f;
    float mSwAnimFpsCpuUsage = 0.0f;
    float mSwAnimFpsGpuUsage = 0.0f;
    float mSwAnimFpsCpuTemp = 0.0f;
    float mSwAnimFpsGpuTemp = 0.0f;
    float mSwAnimFpsBattTemp = 0.0f;
    float mSwAnimFpsBattPct = 0.0f;
    float mSwAnimSwapSticks = 0.0f;
    float mSwAnimInvertRightX = 0.0f;
    float mSwAnimInvertRightY = 0.0f;
    float mSwAnimPointerPassthrough = 0.0f;

    // Controller Mapping Sub-View
    bool mPadMapOpen = false;
    int mPadListenAction = -1;
    int mPadListenSlot = -1;
    int64_t mPadListenStartNs = 0;
    char mPadLastInputLabel[40] = {};
    float mPadScrollY = 0.0f;
    float mPadScrollTarget = 0.0f;
    float mPadMaxScroll = 0.0f;
    bool mPadIsScrolling = false;
    int mPadScrollPointerId = -1;
    float mPadTouchStartY = 0.0f;
    float mPadScrollStartOffset = 0.0f;

    // Netplay State (Local Wi-Fi & Online)
    bool mNetIsHosting = false;
    int mNetSelectedMode = 1; // 1 = Co-op, 2 = Co-Star

    // Warp Menu Sub-View (Plus Edition)
    bool mWarpMenuOpen = false;
    int mWarpCategoryIndex = 0;        // 0=All, 1=Terrace, 2=Fountain, 3=Kitchen, 4=Bedroom, 5=Engine, 6=Garden, 7=Special
    int mWarpSelectedGalaxy = 0;
    int mWarpSelectedScenario = 1;
    float mWarpScrollY = 0.0f;
    float mWarpScrollTarget = 0.0f;
    float mWarpMaxScroll = 0.0f;
    bool mWarpIsScrolling = false;
    int mWarpScrollPointerId = -1;
    float mWarpTouchStartY = 0.0f;
    float mWarpTouchStartX = 0.0f;
    float mWarpScrollStartOffset = 0.0f;

    // Unified In-Settings GalaxyInstaller & Riivolution Mod Cooker View
    int mInstallerMode = 0;            // 0 = closed, 1 = Game Data Cooker, 2 = Riivolution Mod Studio
    bool mCookIncludeMovies = true;
    int mCookSelectedPackIdx = 0;
    int mCookOptionChoices[24] = {};
    std::string mCookLastInspectKey;
    int64_t mLastCookerPollNs = 0;

    // Live Game Pause Menu Integration
    bool mOpenedFromPauseMenu = false;
    bool mRequestedPauseOnOpen = false;
    bool mBtnBackPressed = false;
    bool mBtnWarpPressed = false;

    // Direct Mobile Touch on In-Game Menus (no on-screen controls, tap button directly)
    bool mMenuTouchActive = false;
    bool mMenuPendingClick = false;
    int mMenuTouchPointerId = -1;
    float mMenuTouchStartX = 0.0f;
    float mMenuTouchStartY = 0.0f;
    int64_t mMenuTouchDownNs = 0;
    int64_t mMenuClickStartNs = 0;
    int64_t mMenuClickEndNs = 0;
    uint32_t mMenuClickMask = 0;
    float mPauseBtnAnim = 0.0f;
    float mTitleBtnAnim = 0.0f;
    float mStorybookTapAnim = 0.0f;
    int mLastMenuMode = -999;

    // Virtual Stick State
    int mStickPointerId = -1;
    int mPointerFingerId = -1;
    float mStickBaseX = 0.0f;
    float mStickBaseY = 0.0f;
    float mStickKnobX = 0.0f;
    float mStickKnobY = 0.0f;

    // Button press states (for visual press effect)
    bool mBtnAPressed = false;
    bool mBtnBPressed = false;
    bool mBtnZPressed = false;
    bool mBtnSpinPressed = false;
    bool mBtnPlusPressed = false;
    bool mBtnCfgPressed = false;
    bool mBtnDpadLeft = false;
    bool mBtnDpadRight = false;
    bool mBtnDpadUp = false;
    bool mBtnDpadDown = false;
    uint32_t mPrevButtons = 0;
    bool mPrevSpinPressed = false;

    // Persistent in-game Star Pointer state (normalized -1..1, default to screen center 0, 0)
    float mPointerX = 0.0f;
    float mPointerY = 0.0f;

    struct UiHitbox {
        float x0, y0, x1, y1;
        int kind;
        int arg0;
        int arg1;
        float p0;
        float p1;
        bool fixed;
    };
    std::vector<UiHitbox> mSettingsHits;

    // Performance overlay state
    float mCurrentFps = 0.0f;
    int mDisplayedFps = -1;
    float mFpsPopAnim = 0.0f;
    float mMonitorPopAnim = 0.0f;
    int mMonitorLastCount = 0;

    // Animated Boot / Loading Screen state
    bool mIsLoading = true;
    float mLoadingFade = 1.0f;

    // Animated & Interactive First-Time Setup Wizard state
    bool mSetupOpen = false;
    bool mReturnToSetupAfterInstaller = false;
    int mSetupStep = 0;
    int mSetupSlideDir = 1;
    float mSetupSlideAnim = 1.0f;
    float mSetupFade = 0.0f;
    float mSetupTime = 0.0f;
    float mSetupStarPop[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
    struct SetupRipple {
        float x, y, age, maxAge;
        float r, g, b;
    };
    struct SetupSpark {
        float x, y, vx, vy, size, rot, vrot, age, maxAge;
        float r, g, b;
    };
    std::vector<SetupRipple> mSetupRipples;
    std::vector<SetupSpark> mSetupSparks;
    std::vector<UiHitbox> mSetupHits;
    void spawnSetupBurst(float x, float y, int count = 8, bool gold = false);
    void gotoSetupStep(int step);
    void finishSetupWizard();

    // Hold-to-skip cutscene indicator state (3s hold, 3 progressive SMG Power Stars)
    bool mSkipTouchHeld = false;
    int64_t mSbTapDownNs = 0;
    float mSkipUiAlpha = 0.0f;
    float mSkipBlackFade = 0.0f;
    float mSkipPopScale = 0.0f;
    float mSkipStarPop[3] = { 0.0f, 0.0f, 0.0f };
    float mSkipCompletePop = 0.0f;
    int mSkipLastLit = 0;
    unsigned mSkipSeenCount = 0;
    bool mSkipCountInit = false;
    int64_t mSkipCompleteUntilNs = 0;
    float mLoadingTime = 0.0f;

    // GL resources
    unsigned int mProg = 0;
    int mProjLoc = -1;
    int mTevBlackLoc = -1;
    static constexpr int kNumVbos = 3;
    unsigned int mVaos[kNumVbos] = {};
    unsigned int mVbos[kNumVbos] = {};
    size_t mVboCaps[kNumVbos] = {};
    int mVboIdx = 0;
    unsigned int mFontTex = 0;
    unsigned int mAuthorAvatarTex = 0;
    int mAtlasW = 0;
    int mAtlasH = 0;

    // Multi-texture & GX TEV dual-tint batching for real SMG UI assets
    struct DrawBatch {
        unsigned int tex = 0;
        float br = 0.0f, bg = 0.0f, bb = 0.0f;
        bool additive = false;
        bool scissor = false;
        int scX = 0, scY = 0, scW = 0, scH = 0;
        size_t startVert = 0;
        size_t vertCount = 0;
    };
    std::vector<DrawBatch> mBatches;
    unsigned int mCurBatchTex = 0;
    float mCurTevBR = 0.0f, mCurTevBG = 0.0f, mCurTevBB = 0.0f;
    bool mCurAdditive = false;
    bool mCurScissor = false;
    int mCurScX = 0, mCurScY = 0, mCurScW = 0, mCurScH = 0;

    // Reusable UI vertex staging & cached system probes
    std::vector<UIVertex> mVerts;
    bool mCachedHasData = false;
    bool mCachedHasSave = false;
    bool mCachedPlusInstalled = false;
    int64_t mLastStatusProbeNs = 0;
};

inline UIOverlay& get() {
    return UIOverlay::get();
}

}  // namespace mobile_ui
