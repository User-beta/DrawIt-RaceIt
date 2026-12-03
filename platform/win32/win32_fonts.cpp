// Glyph rasterising with DirectWrite (system fonts, no font files shipped).
#include "win32_internal.h"

#include <dwrite.h>
#include <math.h>

#include "../../engine/base/log.h"

struct plat::FontFace {
    IDWriteFontFace* face = nullptr;
    DWRITE_FONT_METRICS metrics = {};
};

namespace {

struct State {
    IDWriteFactory* factory = nullptr;
    IDWriteFontCollection* collection = nullptr;
    Array<plat::FontFace*> faces;
    Array<u8> rgb;
};

State g;

bool ensure_factory() {
    if (g.factory) return true;
    HRESULT hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&g.factory);
    if (FAILED(hr)) {
        LOG_ERROR("DirectWrite is not available (0x%08lx)", (unsigned long)hr);
        return false;
    }
    if (FAILED(g.factory->GetSystemFontCollection(&g.collection, FALSE))) {
        LOG_ERROR("No system font collection");
        return false;
    }
    return true;
}

}  // namespace

namespace win32 {

void fonts_shutdown() {
    for (plat::FontFace* f : g.faces) {
        if (f->face) f->face->Release();
        mem_delete(f);
    }
    g.faces.release();
    if (g.collection) g.collection->Release();
    if (g.factory) g.factory->Release();
    g.collection = nullptr;
    g.factory = nullptr;
}

}  // namespace win32

namespace plat {

FontFace* font_load(Str family, i32 weight, i32 stretch, bool italic) {
    if (!ensure_factory()) return nullptr;
    Array<wchar_t> w;
    UINT32 index = 0;
    BOOL exists = FALSE;
    if (FAILED(g.collection->FindFamilyName(win32::widen(family, &w), &index, &exists)) || !exists) return nullptr;
    IDWriteFontFamily* fam = nullptr;
    if (FAILED(g.collection->GetFontFamily(index, &fam))) return nullptr;
    IDWriteFont* font = nullptr;
    HRESULT hr = fam->GetFirstMatchingFont((DWRITE_FONT_WEIGHT)weight, (DWRITE_FONT_STRETCH)Clamp(stretch, 1, 9),
                                           italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, &font);
    fam->Release();
    if (FAILED(hr)) return nullptr;
    IDWriteFontFace* face = nullptr;
    hr = font->CreateFontFace(&face);
    font->Release();
    if (FAILED(hr)) return nullptr;
    FontFace* f = mem_new_zero<FontFace>();
    f->face = face;
    face->GetMetrics(&f->metrics);
    g.faces.push(f);
    return f;
}

FontMetrics font_metrics(FontFace* f, f32 px) {
    FontMetrics m;
    if (!f) return m;
    f32 s = px / (f32)f->metrics.designUnitsPerEm;
    m.ascent = ceilf((f32)f->metrics.ascent * s);
    m.descent = ceilf((f32)f->metrics.descent * s);
    m.line_gap = roundf((f32)f->metrics.lineGap * s);
    return m;
}

bool font_has_glyph(FontFace* f, u32 cp) {
    if (!f) return false;
    UINT32 c = cp;
    UINT16 gi = 0;
    if (FAILED(f->face->GetGlyphIndices(&c, 1, &gi))) return false;
    return gi != 0;
}

bool font_glyph(FontFace* f, u32 cp, f32 px, GlyphImage* out) {
    if (!f || !g.factory) return false;
    UINT32 c = cp;
    UINT16 gi = 0;
    if (FAILED(f->face->GetGlyphIndices(&c, 1, &gi))) return false;
    DWRITE_GLYPH_METRICS gm;
    if (FAILED(f->face->GetDesignGlyphMetrics(&gi, 1, &gm, FALSE))) return false;
    out->advance = (f32)gm.advanceWidth * px / (f32)f->metrics.designUnitsPerEm;
    out->width = out->height = 0;
    out->left = out->top = 0;
    out->coverage.clear();

    FLOAT advance = 0;
    DWRITE_GLYPH_OFFSET offset = {0, 0};
    DWRITE_GLYPH_RUN run = {};
    run.fontFace = f->face;
    run.fontEmSize = px;
    run.glyphCount = 1;
    run.glyphIndices = &gi;
    run.glyphAdvances = &advance;
    run.glyphOffsets = &offset;
    IDWriteGlyphRunAnalysis* an = nullptr;
    HRESULT hr = g.factory->CreateGlyphRunAnalysis(&run, 1.0f, nullptr, DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC,
                                                   DWRITE_MEASURING_MODE_NATURAL, 0.0f, 0.0f, &an);
    if (FAILED(hr)) return true;  // the advance is still valid
    RECT b;
    if (SUCCEEDED(an->GetAlphaTextureBounds(DWRITE_TEXTURE_CLEARTYPE_3x1, &b)) && b.right > b.left && b.bottom > b.top) {
        i32 w = b.right - b.left, h = b.bottom - b.top;
        g.rgb.resize((u32)(w * h * 3));
        if (SUCCEEDED(an->CreateAlphaTexture(DWRITE_TEXTURE_CLEARTYPE_3x1, &b, g.rgb.data, g.rgb.count))) {
            out->width = w;
            out->height = h;
            out->left = b.left;
            out->top = b.top;
            out->coverage.resize((u32)(w * h));
            for (i32 i = 0; i < w * h; i++) {
                u32 sum = (u32)g.rgb[(u32)i * 3] + g.rgb[(u32)i * 3 + 1] + g.rgb[(u32)i * 3 + 2];
                out->coverage[(u32)i] = (u8)((sum + 1) / 3);
            }
        }
    }
    an->Release();
    return true;
}

}  // namespace plat
