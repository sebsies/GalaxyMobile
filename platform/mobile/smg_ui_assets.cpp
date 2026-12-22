#include "smg_ui_assets.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include <algorithm>
#include <vector>

#ifdef __ANDROID__
#include <GLES3/gl32.h>
#include <android/log.h>
#define SMG_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "SMGUIAssets", __VA_ARGS__)
#define SMG_LOGW(...) __android_log_print(ANDROID_LOG_WARN, "SMGUIAssets", __VA_ARGS__)
#else
#define SMG_LOGI(...) do {} while (0)
#define SMG_LOGW(...) do {} while (0)
#endif

#include "gx/tex_decode.h"

namespace smg_ui {

namespace {

inline uint16_t u16le(const uint8_t* p) {
    return (uint16_t)(p[0] | (p[1] << 8));
}

inline uint32_t u32le(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int64_t nowNs() {
#ifdef __ANDROID__
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
#else
    return 0;
#endif
}

bool readFileAll(const std::string& path, std::vector<uint8_t>& out) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz <= 0 || sz > 32 * 1024 * 1024) {
        fclose(f);
        return false;
    }
    fseek(f, 0, SEEK_SET);
    out.resize((size_t)sz);
    size_t got = fread(out.data(), 1, (size_t)sz, f);
    fclose(f);
    return got == (size_t)sz;
}

bool isIntensityFmt(uint32_t fmt) {
    return fmt == gpu::TF_I4 || fmt == gpu::TF_I8 || fmt == gpu::TF_IA4 || fmt == gpu::TF_IA8;
}

#ifdef __ANDROID__
GLuint uploadRgbaTexture(const uint8_t* rgba, int w, int h) {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}
#endif

}  // namespace

namespace parser {

bool findCrarEntry(const uint8_t* arc, size_t arcSize, const char* entryName, RawSlice& out) {
    out = {};
    if (!arc || arcSize < 0x20 || !entryName || !entryName[0]) return false;
    if (arc[0] != 'C' || arc[1] != 'R' || arc[2] != 'A' || arc[3] != 'R') return false;

    uint32_t hdr = u32le(arc + 8);
    uint32_t hdrLen = u32le(arc + 12);
    if (hdr > arcSize || hdrLen > arcSize - hdr || hdrLen < 0x20) return false;
    uint32_t dataStart = hdr + hdrLen;

    uint32_t nfiles = u32le(arc + hdr + 8);
    uint32_t fileOff = u32le(arc + hdr + 12);
    uint32_t strSz = u32le(arc + hdr + 16);
    uint32_t strOff = u32le(arc + hdr + 20);
    if (fileOff > arcSize - hdr || (uint64_t)nfiles * 0x14ULL > (uint64_t)(arcSize - hdr - fileOff)) return false;
    if (strOff > arcSize - hdr || strSz > arcSize - hdr - strOff) return false;

    const char* strBase = (const char*)(arc + hdr + strOff);
    for (uint32_t i = 0; i < nfiles; i++) {
        const uint8_t* f = arc + hdr + fileOff + 0x14 * i;
        uint32_t flagsName = u32le(f + 4);
        uint32_t flags = flagsName >> 24;
        if (flags & 2u) continue;  // directory
        uint32_t nameOff = flagsName & 0xFFFFFFu;
        if (nameOff >= strSz) continue;
        const char* name = strBase + nameOff;
        size_t maxLen = strSz - nameOff;
        if (strnlen(name, maxLen) >= maxLen) continue;
        if (strcasecmp(name, entryName) == 0) {
            uint32_t doff = u32le(f + 8);
            uint32_t sz = u32le(f + 12);
            if (doff > arcSize - dataStart || sz > arcSize - dataStart - doff) return false;
            out.data = arc + dataStart + doff;
            out.size = sz;
            return true;
        }
    }
    return false;
}

bool parseTplFirstImage(const uint8_t* tpl, size_t tplSize,
                        uint32_t& outW, uint32_t& outH, uint32_t& outFmt,
                        const uint8_t*& outPixels, size_t& outPixelBytes,
                        const uint16_t*& outTlut, uint32_t& outTlutFmt) {
    outW = outH = outFmt = outTlutFmt = 0;
    outPixels = nullptr;
    outPixelBytes = 0;
    outTlut = nullptr;

    if (!tpl || tplSize < 12) return false;
    uint32_t ntex = u32le(tpl + 4);
    uint32_t tableOff = u32le(tpl + 8);
    if (ntex == 0 || tableOff > tplSize || tplSize - tableOff < 8) return false;

    uint32_t texHdrOff = u32le(tpl + tableOff);
    uint32_t clutHdrOff = u32le(tpl + tableOff + 4);
    if (texHdrOff == 0 || texHdrOff > tplSize || tplSize - texHdrOff < 12) return false;

    uint32_t h = u16le(tpl + texHdrOff);
    uint32_t w = u16le(tpl + texHdrOff + 2);
    uint32_t fmt = u32le(tpl + texHdrOff + 4);
    uint32_t dataOff = u32le(tpl + texHdrOff + 8);
    if (w == 0 || h == 0 || w > 4096 || h > 4096 || dataOff > tplSize) return false;

    size_t need = gpu::texLevelSize(fmt, w, h);
    if (need == 0 || need > tplSize - dataOff) return false;

    if (clutHdrOff != 0 && clutHdrOff <= tplSize && tplSize - clutHdrOff >= 12) {
        uint16_t numEntries = u16le(tpl + clutHdrOff);
        uint32_t clutFmt = u32le(tpl + clutHdrOff + 4);
        uint32_t clutDataOff = u32le(tpl + clutHdrOff + 8);
        if (clutDataOff <= tplSize && (size_t)numEntries * 2 <= tplSize - clutDataOff) {
            outTlut = (const uint16_t*)(tpl + clutDataOff);
            outTlutFmt = clutFmt;
        }
    }

    outW = w;
    outH = h;
    outFmt = fmt;
    outPixels = tpl + dataOff;
    outPixelBytes = need;
    return true;
}

bool parseRfntMeta(const uint8_t* rfnt, size_t rfntSize, FontInfo& outMeta,
                   uint32_t& outSheetImgOff, uint32_t& outSheetSize) {
    outMeta = {};
    outSheetImgOff = 0;
    outSheetSize = 0;
    if (!rfnt || rfntSize < 16) return false;
    if (memcmp(rfnt, "TNFR", 4) != 0) return false;

    uint16_t hdrSz = u16le(rfnt + 0x0C);
    uint16_t nblk = u16le(rfnt + 0x0E);
    if (hdrSz > rfntSize || nblk == 0) return false;

    uint32_t finfOff = 0;
    uint32_t o = hdrSz;
    for (uint16_t b = 0; b < nblk; b++) {
        if (o + 8 > rfntSize) break;
        uint32_t bsz = u32le(rfnt + o + 4);
        if (bsz < 8 || bsz > rfntSize - o) break;
        if (memcmp(rfnt + o, "FNIF", 4) == 0 && bsz >= 0x20) {
            finfOff = o + 8;
            break;
        }
        o += bsz;
    }
    if (finfOff == 0 || finfOff + 24 > rfntSize) return false;

    const uint8_t* fp = rfnt + finfOff;
    int8_t linefeed = (int8_t)fp[1];
    uint16_t alterIdx = u16le(fp + 2);
    int8_t defL = (int8_t)fp[4];
    uint8_t defG = fp[5];
    int8_t defC = (int8_t)fp[6];
    uint32_t tglpOff = u32le(fp + 8);
    uint32_t cwdhOff = u32le(fp + 12);
    uint32_t cmapOff = u32le(fp + 16);
    uint8_t fHeight = fp[20];
    uint8_t fAscent = fp[22];

    if (tglpOff == 0 || tglpOff > rfntSize || rfntSize - tglpOff < 24) return false;
    const uint8_t* tp = rfnt + tglpOff;
    uint8_t cellW = tp[0];
    uint8_t cellH = tp[1];
    int8_t baseline = (int8_t)tp[2];
    uint32_t sheetSize = u32le(tp + 4);
    uint16_t sheetNum = u16le(tp + 8);
    uint16_t sheetFmt = u16le(tp + 10);
    uint16_t sheetRow = u16le(tp + 12);
    uint16_t sheetLine = u16le(tp + 14);
    uint16_t sheetW = u16le(tp + 16);
    uint16_t sheetH = u16le(tp + 18);
    uint32_t sheetImgOff = u32le(tp + 20);
    if (cellW == 0 || cellH == 0 || sheetNum == 0 || sheetRow == 0 || sheetLine == 0 ||
        sheetW == 0 || sheetH == 0 || sheetImgOff > rfntSize) {
        return false;
    }

    outMeta.cellWidth = (float)cellW;
    outMeta.cellHeight = (float)cellH;
    outMeta.baselinePos = (float)baseline;
    outMeta.lineHeight = (fHeight > 0) ? (float)fHeight : (float)(linefeed > 0 ? linefeed : cellH);
    outMeta.ascent = (fAscent > 0) ? (float)fAscent : (float)baseline;
    outMeta.alterCharIndex = alterIdx;
    outMeta.gxFmt = sheetFmt;
    outMeta.isIntensity = isIntensityFmt(sheetFmt);
    outMeta.sheetRow = sheetRow;
    outMeta.sheetLine = sheetLine;
    outMeta.sheetW = sheetW;
    outMeta.sheetH = sheetH;
    outMeta.sheetNum = sheetNum;

    outMeta.defaultGlyph = {};
    outMeta.defaultGlyph.left = (float)defL;
    outMeta.defaultGlyph.glyphWidth = (float)defG;
    outMeta.defaultGlyph.advance = (float)defC;

    // Parse linked CWDH blocks
    int guard = 0;
    for (uint32_t co = cwdhOff; co != 0 && guard < 128; guard++) {
        if (co > rfntSize || rfntSize - co < 8) break;
        const uint8_t* cp = rfnt + co;
        uint16_t i0 = u16le(cp);
        uint16_t i1 = u16le(cp + 2);
        uint32_t next = u32le(cp + 4);
        if (i1 >= i0) {
            size_t cnt = (size_t)(i1 - i0 + 1);
            if (8 + cnt * 3 <= rfntSize - co) {
                FontInfo::WidthRange wr;
                wr.begin = i0;
                wr.end = i1;
                wr.table.resize(cnt);
                for (size_t i = 0; i < cnt; i++) {
                    wr.table[i].left = (int8_t)cp[8 + i * 3 + 0];
                    wr.table[i].glyphW = cp[8 + i * 3 + 1];
                    wr.table[i].charW = (int8_t)cp[8 + i * 3 + 2];
                }
                outMeta.widths.push_back(std::move(wr));
            }
        }
        co = next;
    }

    // Parse linked CMAP blocks
    guard = 0;
    for (uint32_t mo = cmapOff; mo != 0 && guard < 128; guard++) {
        if (mo > rfntSize || rfntSize - mo < 14) break;
        const uint8_t* mp = rfnt + mo;
        uint16_t c0 = u16le(mp);
        uint16_t c1 = u16le(mp + 2);
        uint16_t method = u16le(mp + 4);
        uint32_t next = u32le(mp + 8);
        FontInfo::CmapRange mr;
        mr.begin = c0;
        mr.end = c1;
        mr.method = method;
        if (method == 0) {
            mr.directBase = u16le(mp + 12);
            outMeta.cmaps.push_back(std::move(mr));
        } else if (method == 1 && c1 >= c0) {
            size_t cnt = (size_t)(c1 - c0 + 1);
            if (12 + cnt * 2 <= rfntSize - mo) {
                mr.table.resize(cnt);
                for (size_t i = 0; i < cnt; i++) {
                    mr.table[i] = u16le(mp + 12 + i * 2);
                }
                outMeta.cmaps.push_back(std::move(mr));
            }
        } else if (method == 2) {
            uint16_t cnt = u16le(mp + 12);
            if (14 + (size_t)cnt * 4 <= rfntSize - mo) {
                mr.scan.resize(cnt);
                for (uint16_t i = 0; i < cnt; i++) {
                    mr.scan[i].ccode = u16le(mp + 14 + i * 4);
                    mr.scan[i].index = u16le(mp + 14 + i * 4 + 2);
                }
                outMeta.cmaps.push_back(std::move(mr));
            }
        }
        mo = next;
    }

    outSheetImgOff = sheetImgOff;
    outSheetSize = sheetSize;
    return true;
}

uint32_t nextUtf8(const char*& p) {
    if (!p || !*p) return 0;
    uint8_t c0 = (uint8_t)*p++;
    if (c0 < 0x80) return c0;
    if ((c0 & 0xE0) == 0xC0 && (*p & 0xC0) == 0x80) {
        uint8_t c1 = (uint8_t)*p++;
        return ((uint32_t)(c0 & 0x1F) << 6) | (c1 & 0x3F);
    }
    if ((c0 & 0xF0) == 0xE0 && (*p & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80) {
        uint8_t c1 = (uint8_t)*p++;
        uint8_t c2 = (uint8_t)*p++;
        return ((uint32_t)(c0 & 0x0F) << 12) | ((uint32_t)(c1 & 0x3F) << 6) | (c2 & 0x3F);
    }
    if ((c0 & 0xF8) == 0xF0 && (*p & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
        uint8_t c1 = (uint8_t)*p++;
        uint8_t c2 = (uint8_t)*p++;
        uint8_t c3 = (uint8_t)*p++;
        return ((uint32_t)(c0 & 0x07) << 18) | ((uint32_t)(c1 & 0x3F) << 12) | ((uint32_t)(c2 & 0x3F) << 6) | (c3 & 0x3F);
    }
    return '?';
}

}  // namespace parser

bool FontInfo::lookupGlyph(uint32_t codepoint, GlyphInfo& out) const {
    if (!loaded || sheetRow == 0 || sheetLine == 0 || sheetW == 0 || sheetH == 0) return false;
    uint16_t ch = (codepoint <= 0xFFFFu) ? (uint16_t)codepoint : (uint16_t)'?';

    // Map common UTF-8 typographic punctuation to ASCII equivalents inside SMG fonts
    if (ch == 0x2022 || ch == 0x00B7) ch = (uint16_t)'-';  // bullet/middot fallback
    else if (ch == 0x2013 || ch == 0x2014) ch = (uint16_t)'-';
    else if (ch == 0x2018 || ch == 0x2019) ch = (uint16_t)'\'';
    else if (ch == 0x201C || ch == 0x201D) ch = (uint16_t)'"';

    uint16_t idx = 0xFFFFu;
    for (const auto& cm : cmaps) {
        if (ch < cm.begin || ch > cm.end) continue;
        if (cm.method == 0) {
            idx = (uint16_t)(cm.directBase + (ch - cm.begin));
            break;
        } else if (cm.method == 1) {
            size_t ti = (size_t)(ch - cm.begin);
            if (ti < cm.table.size()) {
                idx = cm.table[ti];
                if (idx != 0xFFFFu) break;
            }
        } else if (cm.method == 2) {
            size_t lo = 0, hi = cm.scan.size();
            while (lo < hi) {
                size_t mid = lo + (hi - lo) / 2;
                if (cm.scan[mid].ccode < ch) lo = mid + 1;
                else if (cm.scan[mid].ccode > ch) hi = mid;
                else { idx = cm.scan[mid].index; break; }
            }
            if (idx != 0xFFFFu) break;
        }
    }
    if (idx == 0xFFFFu) {
        // Retry with '?' if missing, else alterCharIndex
        if (codepoint != '?') return lookupGlyph('?', out);
        idx = alterCharIndex;
    }

    uint32_t perSheet = (uint32_t)sheetRow * (uint32_t)sheetLine;
    uint32_t sheet = idx / perSheet;
    if (sheet >= sheetTex.size() || sheetTex[sheet] == 0) {
        if (codepoint != ' ') return false;
        out = defaultGlyph;
        out.sheet = 0xFFFFu;
        return true;
    }

    uint32_t cell = idx % perSheet;
    uint32_t unitX = cell % sheetRow;
    uint32_t unitY = cell / sheetRow;
    float cx = (float)(unitX * ((uint32_t)cellWidth + 1u) + 1u);
    float cy = (float)(unitY * ((uint32_t)cellHeight + 1u) + 1u);

    out.sheet = (uint16_t)sheet;
    out.u0 = cx / (float)sheetW;
    out.v0 = cy / (float)sheetH;
    out.u1 = (cx + cellWidth) / (float)sheetW;
    out.v1 = (cy + cellHeight) / (float)sheetH;

    out.left = defaultGlyph.left;
    out.glyphWidth = defaultGlyph.glyphWidth;
    out.advance = defaultGlyph.advance;
    for (const auto& wr : widths) {
        if (idx >= wr.begin && idx <= wr.end) {
            const auto& w = wr.table[idx - wr.begin];
            out.left = (float)w.left;
            out.glyphWidth = (float)w.glyphW;
            out.advance = (float)w.charW;
            break;
        }
    }
    return true;
}

float FontInfo::measureText(const char* utf8, float pxHeight) const {
    if (!utf8 || !*utf8 || lineHeight <= 0.0f) return 0.0f;
    float s = pxHeight / lineHeight;
    float total = 0.0f;
    const char* p = utf8;
    while (uint32_t cp = parser::nextUtf8(p)) {
        GlyphInfo g;
        if (lookupGlyph(cp, g)) {
            total += g.advance * s;
        } else {
            total += defaultGlyph.advance * s;
        }
    }
    return total;
}

AssetPack& AssetPack::get() {
    static AssetPack sInst;
    return sInst;
}

void AssetPack::setDataRoot(const std::string& root) {
    if (root == mDataRoot) return;
    mDataRoot = root;
    mTriedLoad = false;
    mLastRetryNs = 0;
}

void AssetPack::invalidate() {
    destroyGl();
    mTriedLoad = false;
    mReady = false;
    mLoadedRoot.clear();
    mLastRetryNs = 0;
}

void AssetPack::destroyGl() {
#ifdef __ANDROID__
    for (int i = 0; i < TEX_COUNT; i++) {
        if (mTex[i].glTex != 0) {
            glDeleteTextures(1, &mTex[i].glTex);
        }
        mTex[i] = {};
    }
    for (int i = 0; i < FONT_COUNT; i++) {
        for (unsigned int tid : mFonts[i].sheetTex) {
            if (tid != 0) glDeleteTextures(1, &tid);
        }
        mFonts[i] = {};
    }
#endif
    mReady = false;
}

bool AssetPack::ensureLoaded() {
#ifndef __ANDROID__
    return false;
#else
    if (mDataRoot.empty()) return false;
    if (mReady && mLoadedRoot == mDataRoot) return true;
    int64_t t = nowNs();
    if (mTriedLoad && mLoadedRoot == mDataRoot && (t - mLastRetryNs) < 3000000000LL) {
        return mReady;
    }
    destroyGl();
    mTriedLoad = true;
    mLoadedRoot = mDataRoot;
    mLastRetryNs = t;
    mReady = loadAll();
    return mReady;
#endif
}

bool AssetPack::loadAll() {
#ifndef __ANDROID__
    return false;
#else
    std::string layoutDir = mDataRoot + "/files/LayoutData/";
    int loadedTex = 0;
    int loadedFonts = 0;

    // Cache opened archives so we only read PauseMenu.arc / PlayerLeft.arc once.
    std::vector<std::pair<std::string, std::vector<uint8_t>>> arcCache;
    auto getArc = [&](const char* arcName) -> const std::vector<uint8_t>* {
        for (const auto& e : arcCache) {
            if (e.first == arcName) return &e.second;
        }
        std::vector<uint8_t> buf;
        if (!readFileAll(layoutDir + arcName, buf)) {
            SMG_LOGW("Missing LayoutData archive: %s%s", layoutDir.c_str(), arcName);
            return nullptr;
        }
        arcCache.push_back({arcName, std::move(buf)});
        return &arcCache.back().second;
    };

    auto loadTex = [&](TexId id, const char* arcName, const char* tplName) {
        const auto* arc = getArc(arcName);
        if (!arc) return;
        parser::RawSlice slice;
        if (!parser::findCrarEntry(arc->data(), arc->size(), tplName, slice)) {
            SMG_LOGW("Missing TPL %s inside %s", tplName, arcName);
            return;
        }
        uint32_t w = 0, h = 0, fmt = 0, tlutFmt = 0;
        const uint8_t* px = nullptr;
        size_t pxBytes = 0;
        const uint16_t* tlut = nullptr;
        if (!parser::parseTplFirstImage(slice.data, slice.size, w, h, fmt, px, pxBytes, tlut, tlutFmt)) {
            SMG_LOGW("Failed parsing TPL %s/%s", arcName, tplName);
            return;
        }
        std::vector<uint8_t> rgba((size_t)w * (size_t)h * 4);
        gpu::decodeTexture(rgba.data(), px, fmt, w, h, tlut, tlutFmt);
        GLuint tid = uploadRgbaTexture(rgba.data(), (int)w, (int)h);
        if (tid != 0) {
            mTex[id].glTex = tid;
            mTex[id].width = (int)w;
            mTex[id].height = (int)h;
            mTex[id].gxFmt = fmt;
            mTex[id].isIntensity = isIntensityFmt(fmt);
            mTex[id].loaded = true;
            loadedTex++;
            SMG_LOGI("Loaded real SMG texture %s/%s (%ux%u fmt=%u)", arcName, tplName, w, h, fmt);
        }
    };

    loadTex(TEX_BTN_A, "PauseMenu.arc", "mybuttonatypeside.tpl");
    loadTex(TEX_BTN_B, "SelectButton.arc", "mybuttonbtypeside.tpl");
    loadTex(TEX_BTN_C, "PauseMenu.arc", "mybuttonctypeside.tpl");
    loadTex(TEX_SYS_WINDOW, "SysInfoWindow.arc", "mysysinfowindow.tpl");
    loadTex(TEX_FILE_FRAME, "FileSelect.arc", "myfileselwinframe.tpl");
    loadTex(TEX_ICON_STAR, "StarCounter.arc", "imiconstar.tpl");
    loadTex(TEX_ICON_GET_STAR, "PauseMenu.arc", "imgetstaricon.tpl");
    loadTex(TEX_ICON_COIN, "CoinCounter.arc", "myiconcoin.tpl");
    loadTex(TEX_ICON_STAR_PIECE, "StarPieceCounter.arc", "myiconstarpiece.tpl");
    loadTex(TEX_ICON_MARIO, "PlayerLeft.arc", "mymarios.tpl");
    loadTex(TEX_ICON_LUIGI, "PlayerLeft.arc", "myluigi.tpl");
    loadTex(TEX_ICON_BACK, "BackButton.arc", "mybackarrow.tpl");
    loadTex(TEX_ICON_MAP, "MapButton.arc", "mymaplist.tpl");
    loadTex(TEX_ICON_LETTER, "PauseMenu.arc", "imluigiletter.tpl");
    loadTex(TEX_ICON_HAND_STAR, "DPDPointer.arc", "handpointerstarp.tpl");
    loadTex(TEX_TITLE_LOGO, "TitleLogo.arc", "mytitlelogo.tpl");

    auto loadFont = [&](FontId id, const char* brfntName, uint16_t maxSheets) {
        const auto* arc = getArc("Font.arc");
        if (!arc) return;
        parser::RawSlice slice;
        if (!parser::findCrarEntry(arc->data(), arc->size(), brfntName, slice)) {
            SMG_LOGW("Missing font %s inside Font.arc", brfntName);
            return;
        }
        FontInfo fi;
        uint32_t imgOff = 0, sheetSz = 0;
        if (!parser::parseRfntMeta(slice.data, slice.size, fi, imgOff, sheetSz)) {
            SMG_LOGW("Failed parsing RFNT %s", brfntName);
            return;
        }
        uint16_t count = std::min<uint16_t>(fi.sheetNum, maxSheets);
        size_t needLevel = gpu::texLevelSize(fi.gxFmt, fi.sheetW, fi.sheetH);
        fi.sheetTex.assign(count, 0);
        std::vector<uint8_t> rgba((size_t)fi.sheetW * (size_t)fi.sheetH * 4);
        int okSheets = 0;
        for (uint16_t s = 0; s < count; s++) {
            uint32_t off = imgOff + (uint32_t)s * sheetSz;
            if (off > slice.size || needLevel > slice.size - off) break;
            gpu::decodeTexture(rgba.data(), slice.data + off, fi.gxFmt, fi.sheetW, fi.sheetH, nullptr, 0);
            fi.sheetTex[s] = uploadRgbaTexture(rgba.data(), fi.sheetW, fi.sheetH);
            if (fi.sheetTex[s]) okSheets++;
        }
        if (okSheets > 0) {
            fi.loaded = true;
            mFonts[id] = std::move(fi);
            loadedFonts++;
            SMG_LOGI("Loaded real SMG font Font.arc/%s (%ux%u fmt=%u sheets=%d/%u line=%.0f)",
                     brfntName, mFonts[id].sheetW, mFonts[id].sheetH, mFonts[id].gxFmt,
                     okSheets, mFonts[id].sheetNum, mFonts[id].lineHeight);
        }
    };

    // messagefont26: 9x31=279 glyphs/sheet -> sheets 0..1 cover ASCII + Latin-1
    loadFont(FONT_MSG, "messagefont26.brfnt", 2);
    // menufont64: 1x16=16 glyphs/sheet -> sheets 0..6 cover ASCII + accented Latin
    loadFont(FONT_MENU, "menufont64.brfnt", 7);
    // numberfont: 1x3=3 glyphs/sheet -> 4 sheets cover space + '0'..'9'
    loadFont(FONT_NUM, "numberfont.brfnt", 4);

    SMG_LOGI("Real SMG UI AssetPack ready: %d/%d textures, %d/%d fonts from %s",
             loadedTex, (int)TEX_COUNT, loadedFonts, (int)FONT_COUNT, layoutDir.c_str());
    return loadedTex > 0 || loadedFonts > 0;
#endif
}

}  // namespace smg_ui
