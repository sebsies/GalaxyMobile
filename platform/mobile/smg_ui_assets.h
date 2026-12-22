#pragma once

#include <stdint.h>
#include <string>
#include <vector>

namespace smg_ui {

enum TexId {
    TEX_BTN_A = 0,         // PauseMenu.arc / mybuttonatypeside.tpl (32x32 IA4 rounded capsule cap)
    TEX_BTN_B,             // SelectButton.arc / mybuttonbtypeside.tpl (32x32 RGB5A3 glossy cap)
    TEX_BTN_C,             // PauseMenu.arc / mybuttonctypeside.tpl (32x32 IA4 card/tab cap)
    TEX_SYS_WINDOW,        // SysInfoWindow.arc / mysysinfowindow.tpl (24x24 IA4 dialog frame corner)
    TEX_FILE_FRAME,        // FileSelect.arc / myfileselwinframe.tpl (32x32 I4 card frame corner)
    TEX_ICON_STAR,         // StarCounter.arc / imiconstar.tpl (32x40 RGB5A3 Power Star)
    TEX_ICON_GET_STAR,     // PauseMenu.arc / imgetstaricon.tpl (32x32 RGB5A3 Gold Star)
    TEX_ICON_COIN,         // CoinCounter.arc / myiconcoin.tpl (32x40 RGB5A3 Coin)
    TEX_ICON_STAR_PIECE,   // StarPieceCounter.arc / myiconstarpiece.tpl (32x40 RGB5A3 Star Bit)
    TEX_ICON_MARIO,        // PlayerLeft.arc / mymarios.tpl (40x40 RGB5A3 Mario head)
    TEX_ICON_LUIGI,        // PlayerLeft.arc / myluigi.tpl (40x40 RGB5A3 Luigi head)
    TEX_ICON_BACK,         // BackButton.arc / mybackarrow.tpl (48x48 I4 back arrow)
    TEX_ICON_MAP,          // MapButton.arc / mymaplist.tpl (48x48 IA4 galaxy map icon)
    TEX_ICON_LETTER,       // PauseMenu.arc / imluigiletter.tpl (64x64 RGB5A3 Luigi letter)
    TEX_ICON_HAND_STAR,    // DPDPointer.arc / handpointerstarp.tpl (32x32 IA4 pointer star)
    TEX_TITLE_LOGO,        // TitleLogo.arc / mytitlelogo.tpl (440x256 RGB5A3 SMG logo)
    TEX_COUNT
};

enum FontId {
    FONT_MSG = 0,          // messagefont26.brfnt (I4, body/labels/descriptions)
    FONT_MENU,             // menufont64.brfnt (IA4, crisp headings/buttons)
    FONT_NUM,              // numberfont.brfnt (RGB5A3, glossy outlined counters)
    FONT_COUNT
};

struct TextureInfo {
    unsigned int glTex = 0;
    int width = 0;
    int height = 0;
    uint32_t gxFmt = 0;
    bool isIntensity = false; // true for I4/I8/IA4/IA8 (tintable via TEV black/white)
    bool loaded = false;
};

struct GlyphInfo {
    uint16_t sheet = 0;
    float u0 = 0.0f, v0 = 0.0f, u1 = 0.0f, v1 = 0.0f;
    float left = 0.0f;
    float glyphWidth = 0.0f;
    float advance = 0.0f;
};

struct FontInfo {
    bool loaded = false;
    bool isIntensity = false;
    uint32_t gxFmt = 0;
    float cellWidth = 0.0f;
    float cellHeight = 0.0f;
    float baselinePos = 0.0f;
    float lineHeight = 0.0f;
    float ascent = 0.0f;
    uint16_t alterCharIndex = 0;
    GlyphInfo defaultGlyph;
    std::vector<unsigned int> sheetTex; // GL_TEXTURE_2D per loaded sheet
    // Parsed tables kept for arbitrary UTF-16/Latin lookup
    struct WidthRange {
        uint16_t begin = 0, end = 0;
        struct W { int8_t left; uint8_t glyphW; int8_t charW; };
        std::vector<W> table;
    };
    struct CmapRange {
        uint16_t begin = 0, end = 0, method = 0;
        uint16_t directBase = 0;
        std::vector<uint16_t> table;
        struct ScanEntry { uint16_t ccode; uint16_t index; };
        std::vector<ScanEntry> scan;
    };
    uint16_t sheetRow = 1;
    uint16_t sheetLine = 1;
    uint16_t sheetW = 1;
    uint16_t sheetH = 1;
    uint16_t sheetNum = 0;
    std::vector<WidthRange> widths;
    std::vector<CmapRange> cmaps;

    bool lookupGlyph(uint32_t codepoint, GlyphInfo& out) const;
    float measureText(const char* utf8, float pxHeight) const;
};

class AssetPack {
public:
    static AssetPack& get();

    // Sets <dataRoot> (e.g. /sdcard/GalaxyData). Triggers reload on next ensureLoaded().
    void setDataRoot(const std::string& root);
    const std::string& dataRoot() const { return mDataRoot; }

    // Must be called on the GL thread with an active EGL context.
    // Returns true if real SMG UI assets are loaded and ready.
    bool ensureLoaded();
    void invalidate();
    bool isReady() const { return mReady; }

    const TextureInfo& tex(TexId id) const { return mTex[id]; }
    const FontInfo& font(FontId id) const { return mFonts[id]; }
    bool hasFont(FontId id) const { return mFonts[id].loaded && !mFonts[id].sheetTex.empty(); }
    bool hasTex(TexId id) const { return mTex[id].loaded && mTex[id].glTex != 0; }

private:
    AssetPack() = default;
    void destroyGl();
    bool loadAll();

    std::string mDataRoot;
    std::string mLoadedRoot;
    bool mTriedLoad = false;
    bool mReady = false;
    int64_t mLastRetryNs = 0;
    TextureInfo mTex[TEX_COUNT];
    FontInfo mFonts[FONT_COUNT];
};

// Pure-CPU helpers exposed for desktop parser unit testing as well.
namespace parser {

struct RawSlice {
    const uint8_t* data = nullptr;
    size_t size = 0;
};

bool findCrarEntry(const uint8_t* arc, size_t arcSize, const char* entryName, RawSlice& out);
bool parseTplFirstImage(const uint8_t* tpl, size_t tplSize,
                        uint32_t& outW, uint32_t& outH, uint32_t& outFmt,
                        const uint8_t*& outPixels, size_t& outPixelBytes,
                        const uint16_t*& outTlut, uint32_t& outTlutFmt);
bool parseRfntMeta(const uint8_t* rfnt, size_t rfntSize, FontInfo& outMeta,
                   uint32_t& outSheetImgOff, uint32_t& outSheetSize);
uint32_t nextUtf8(const char*& p);

}  // namespace parser

}  // namespace smg_ui
