#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <vector>
#include <cstdint>
#include <cstring>
#include <memory>
#include <unordered_map>

// Local space for ward drop: 320 x 320. (160, 212) is the exact ground anchor.
namespace castfx {
using namespace Gdiplus;
constexpr float tau = 6.28318531f;
inline float sat(float x) { return std::clamp(x, 0.f, 1.f); }
inline float smooth(float a, float b, float v) {
    float u = sat((v - a) / (b - a));
    return u * u * (3.f - 2.f * u);
}
inline Color rgb(unsigned c, float a = 1.f) {
    return Color((ARGB(unsigned(sat(a) * 255.f)) << 24) | (c & 0xffffffu));
}

// Pre-baked 32x32 radial glow cache quantized by (color, alphaBucket):
// Eliminates BOTH CPU PathGradientBrush AND slow GDI+ ColorMatrix per-pixel 5x5 matrix multiplies!
inline std::unordered_map<uint64_t, std::unique_ptr<Bitmap>>& glowCache() {
    static std::unordered_map<uint64_t, std::unique_ptr<Bitmap>> m;
    return m;
}
inline void shutdownGlowCache() { glowCache().clear(); }
inline Bitmap* getGlowBitmap(unsigned c, float alpha) {
    int bucket = std::clamp(int(alpha * 16.f + 0.5f), 1, 16);
    uint64_t key = (uint64_t(c & 0xffffffu) << 8) | uint64_t(bucket);
    auto& m = glowCache();
    if (auto it = m.find(key); it != m.end()) return it->second.get();
    if (m.size() > 160) m.clear();
    constexpr int S = 32;
    float aScale = bucket / 16.f;
    auto bmp = std::make_unique<Bitmap>(S, S, PixelFormat32bppPARGB);
    BitmapData bd{};
    Rect rc(0, 0, S, S);
    if (bmp->LockBits(&rc, ImageLockModeWrite, PixelFormat32bppPARGB, &bd) == Ok) {
        unsigned r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
        for (int y = 0; y < S; y++) {
            auto* row = reinterpret_cast<uint32_t*>(static_cast<BYTE*>(bd.Scan0) + y * bd.Stride);
            float dy = (y + 0.5f - S * 0.5f) / (S * 0.5f);
            for (int x = 0; x < S; x++) {
                float dx = (x + 0.5f - S * 0.5f) / (S * 0.5f);
                float d = std::sqrt(dx * dx + dy * dy);
                float fall = sat(1.f - d);
                float a = fall * fall * aScale;
                unsigned aa = unsigned(a * 255.f + 0.5f);
                unsigned pr = (r * aa) / 255, pg = (g * aa) / 255, pb = (b * aa) / 255;
                row[x] = (aa << 24) | (pr << 16) | (pg << 8) | pb;
            }
        }
        bmp->UnlockBits(&bd);
    }
    auto* raw = bmp.get();
    m[key] = std::move(bmp);
    return raw;
}

// High-speed premultiplied PARGB pixel blitter & elliptical halo rasterizer
// (Eliminates GDI+ software resampling & 5x5 ColorMatrix -> 10-50x faster per ward!)
namespace pix {
inline uint32_t premulBlendOver(uint32_t sp, uint32_t dp) {
    uint32_t sa = sp >> 24;
    if (sa == 0) return dp;
    if (sa == 255) return sp;
    uint32_t inv = 255u - sa;
    uint32_t rb = (sp & 0x00FF00FFu) + ((((dp & 0x00FF00FFu) * inv + 0x00800080u) >> 8) & 0x00FF00FFu);
    uint32_t ag = ((sp >> 8) & 0x00FF00FFu) + (((((dp >> 8) & 0x00FF00FFu) * inv + 0x00800080u) >> 8) & 0x00FF00FFu);
    return (rb & 0x00FF00FFu) | ((ag & 0x00FF00FFu) << 8);
}

inline uint32_t scalePremul(uint32_t sp, uint32_t a256) {
    uint32_t rb = (((sp & 0x00FF00FFu) * a256 + 0x00800080u) >> 8) & 0x00FF00FFu;
    uint32_t ag = ((((sp >> 8) & 0x00FF00FFu) * a256 + 0x00800080u) >> 8) & 0x00FF00FFu;
    return rb | (ag << 8);
}

inline uint32_t brightenPremul(uint32_t sp, uint32_t lift256) {
    uint32_t sa = sp >> 24;
    if (!sa || !lift256) return sp;
    uint32_t r = (sp >> 16) & 255u, g = (sp >> 8) & 255u, b = sp & 255u;
    // Perceptual ~8-12% brightness lift strictly bounded by premultiplied alpha `sa` (zero edge bleed!)
    uint32_t add = (sa * lift256) >> 10;
    r = std::min(sa, r + ((r * lift256) >> 8) + add);
    g = std::min(sa, g + ((g * lift256) >> 8) + add);
    b = std::min(sa, b + ((b * lift256) >> 8) + add);
    return (sa << 24) | (r << 16) | (g << 8) | b;
}

inline void blitSprite(uint32_t* dst, int dstW, int dstH,
                       const uint32_t* src, int srcStride, int srcX, int srcY, int w, int h,
                       int dstX, int dstY, float alpha, float lift = 0.f) {
    if (!dst || !src || alpha <= 0.004f || w <= 0 || h <= 0) return;
    int x0 = std::max(0, dstX), y0 = std::max(0, dstY);
    int x1 = std::min(dstW, dstX + w), y1 = std::min(dstH, dstY + h);
    if (x0 >= x1 || y0 >= y1) return;
    uint32_t a256 = uint32_t(std::clamp(alpha, 0.f, 1.f) * 256.f + 0.5f);
    uint32_t lift256 = lift > 0.002f ? uint32_t(std::clamp(lift, 0.f, 0.5f) * 256.f + 0.5f) : 0u;
    if (a256 == 0) return;
    int sxOff = srcX + (x0 - dstX);
    if (a256 >= 256 && !lift256) {
        for (int y = y0; y < y1; y++) {
            uint32_t* drow = dst + y * dstW + x0;
            const uint32_t* srow = src + (srcY + (y - dstY)) * srcStride + sxOff;
            int n = x1 - x0;
            for (int i = 0; i < n; i++) {
                uint32_t sp = srow[i];
                if (!sp) continue;
                uint32_t sa = sp >> 24;
                if (sa == 255) { drow[i] = sp; continue; }
                uint32_t dp = drow[i];
                drow[i] = dp ? premulBlendOver(sp, dp) : sp;
            }
        }
    } else {
        for (int y = y0; y < y1; y++) {
            uint32_t* drow = dst + y * dstW + x0;
            const uint32_t* srow = src + (srcY + (y - dstY)) * srcStride + sxOff;
            int n = x1 - x0;
            for (int i = 0; i < n; i++) {
                uint32_t sp = srow[i];
                if (!sp) continue;
                if (lift256) sp = brightenPremul(sp, lift256);
                if (a256 < 256) sp = scalePremul(sp, a256);
                uint32_t dp = drow[i];
                drow[i] = dp ? premulBlendOver(sp, dp) : sp;
            }
        }
    }
}

inline uint32_t lerpPremul(uint32_t a, uint32_t b, uint32_t t256) {
    if (a == b) return a;
    uint32_t inv = 256u - t256;
    uint32_t rb = (((a & 0x00FF00FFu) * inv + (b & 0x00FF00FFu) * t256 + 0x00800080u) >> 8) & 0x00FF00FFu;
    uint32_t ag = ((((a >> 8) & 0x00FF00FFu) * inv + ((b >> 8) & 0x00FF00FFu) * t256 + 0x00800080u) >> 8) & 0x00FF00FFu;
    return rb | (ag << 8);
}

inline void blitSpriteLerp(uint32_t* dst, int dstW, int dstH,
                           const uint32_t* src, int srcStride, int srcXA, int srcXB, int srcY, int w, int h,
                           int dstX, int dstY, float frac, float alpha, float lift = 0.f) {
    if (!dst || !src || alpha <= 0.004f || w <= 0 || h <= 0) return;
    uint32_t t256 = uint32_t(std::clamp(frac, 0.f, 1.f) * 256.f + 0.5f);
    if (srcXA == srcXB || t256 <= 2) {
        blitSprite(dst, dstW, dstH, src, srcStride, srcXA, srcY, w, h, dstX, dstY, alpha, lift);
        return;
    }
    if (t256 >= 254) {
        blitSprite(dst, dstW, dstH, src, srcStride, srcXB, srcY, w, h, dstX, dstY, alpha, lift);
        return;
    }
    int x0 = std::max(0, dstX), y0 = std::max(0, dstY);
    int x1 = std::min(dstW, dstX + w), y1 = std::min(dstH, dstY + h);
    if (x0 >= x1 || y0 >= y1) return;
    uint32_t a256 = uint32_t(std::clamp(alpha, 0.f, 1.f) * 256.f + 0.5f);
    uint32_t lift256 = lift > 0.002f ? uint32_t(std::clamp(lift, 0.f, 0.5f) * 256.f + 0.5f) : 0u;
    if (a256 == 0) return;
    int sxAOff = srcXA + (x0 - dstX);
    int sxBOff = srcXB + (x0 - dstX);
    for (int y = y0; y < y1; y++) {
        uint32_t* drow = dst + y * dstW + x0;
        const uint32_t* rowA = src + (srcY + (y - dstY)) * srcStride + sxAOff;
        const uint32_t* rowB = src + (srcY + (y - dstY)) * srcStride + sxBOff;
        int n = x1 - x0;
        for (int i = 0; i < n; i++) {
            uint32_t pa = rowA[i], pb = rowB[i];
            if (!pa && !pb) continue;
            uint32_t sp = lerpPremul(pa, pb, t256);
            if (!sp) continue;
            if (lift256) sp = brightenPremul(sp, lift256);
            if (a256 < 256) sp = scalePremul(sp, a256);
            uint32_t dp = drow[i];
            drow[i] = dp ? premulBlendOver(sp, dp) : sp;
        }
    }
}

inline const uint8_t* haloFalloffLut() {
    static uint8_t lut[257];
    static bool init = false;
    if (!init) {
        for (int i = 0; i <= 256; i++) {
            float d = std::sqrt(float(i) / 256.f);
            float f = std::max(0.f, 1.f - d);
            // Rich optical radial glow (softer mid-falloff than d^2 so halos stay luminous and visible!)
            lut[i] = uint8_t(std::pow(f, 1.55f) * 255.f + 0.5f);
        }
        init = true;
    }
    return lut;
}

inline void fillHalo(uint32_t* dst, int dstW, int dstH,
                     float cx, float cy, float rx, float ry, unsigned c, float alpha) {
    if (!dst || alpha <= 0.02f || rx <= 0.5f || ry <= 0.5f) return;
    int x0 = std::max(0, int(std::floor(cx - rx)));
    int x1 = std::min(dstW, int(std::ceil(cx + rx)));
    int y0 = std::max(0, int(std::floor(cy - ry)));
    int y1 = std::min(dstH, int(std::ceil(cy + ry)));
    if (x0 >= x1 || y0 >= y1) return;

    const uint8_t* lut = haloFalloffLut();
    float invRx = 1.f / rx, invRy = 1.f / ry;
    uint32_t aScale = uint32_t(std::clamp(alpha, 0.f, 1.f) * 256.f + 0.5f);
    if (!aScale) return;
    uint32_t cr = (c >> 16) & 255u, cg = (c >> 8) & 255u, cb = c & 255u;

    int spanW = x1 - x0;
    float stackDx2[640];
    std::vector<float> heapDx2;
    float* dx2 = stackDx2;
    if (spanW > 640) { heapDx2.resize(spanW); dx2 = heapDx2.data(); }
    for (int i = 0; i < spanW; i++) {
        float dx = ((x0 + i) + 0.5f - cx) * invRx;
        dx2[i] = dx * dx;
    }

    for (int y = y0; y < y1; y++) {
        float dy = (y + 0.5f - cy) * invRy;
        float y2 = dy * dy;
        float rem = 1.f - y2;
        if (rem <= 0.f) continue;
        float xLim = std::sqrt(rem) * rx;
        int ix0 = std::max(x0, int(std::floor(cx - xLim)));
        int ix1 = std::min(x1, int(std::ceil(cx + xLim)));
        uint32_t* drow = dst + y * dstW;
        for (int x = ix0; x < ix1; x++) {
            float u = dx2[x - x0] + y2;
            if (u >= 1.f) continue;
            uint32_t aa = (uint32_t(lut[int(u * 256.f)]) * aScale) >> 8;
            if (!aa) continue;
            uint32_t pr = (cr * aa + 128u) >> 8;
            uint32_t pg = (cg * aa + 128u) >> 8;
            uint32_t pb = (cb * aa + 128u) >> 8;
            uint32_t sp = (aa << 24) | (pr << 16) | (pg << 8) | pb;
            uint32_t dp = drow[x];
            drow[x] = dp ? premulBlendOver(sp, dp) : sp;
        }
    }
}
} // namespace pix

struct RawSurfaceRef {
    uint32_t* bits = nullptr;
    int w = 0, h = 0;
    float ox = 0.f, oy = 0.f;
    float sx = 1.f, sy = 1.f;
};

// Both radar strokes share one ellipse. Visit only its narrow edge band.
// In scaled coordinates F=x²+(y/k)²-r², F/|grad F| gives the signed
// distance at the edge. A one-pixel coverage ramp keeps subpixel motion smooth.
inline void radarRing(RawSurfaceRef raw,float r,float k,unsigned halo,float ha,unsigned line,float la) {
    float cy=raw.oy*raw.sy, radius=r*raw.sx;
    // GDI+ switches to a one-pixel hairline below 1.5 device pixels.
    auto edge=[](float width){return width<1.5f?1.f:width*.5f+.5f;};
    float outer=edge(2.8f*raw.sx),inner=edge(1.3f*raw.sx);
    if(inner==1.f)la*=.94f; // match antialiased hairline coverage
    float invK=1.f/k, pad=(outer+1.f)*invK;
    int half=raw.w/2;float offset=(raw.w%2)?0.f:.5f;
    float lo=std::max(0.f,radius-pad), hi=radius+pad;
    int first=std::max(0,int(cy-hi*k)), last=std::min(raw.h,int(cy+hi*k)+1);
    auto over=[](uint32_t& d,unsigned color,float alpha) {
        if(alpha<=0.f)return;
        auto src=pix::scalePremul(0xff000000u|color,unsigned(alpha*256.f+.5f));
        d=d?pix::premulBlendOver(src,d):src;
    };
    for(int y=first;y<last;++y){
        float v=(y+.5f-cy)*invK, vv=v*v;
        int begin=std::max(0,int(std::sqrt(std::max(0.f,lo*lo-vv))));
        int end=std::min(raw.w-half,int(std::sqrt(std::max(0.f,hi*hi-vv)))+1);
        auto row=raw.bits+y*raw.w;
        for(int i=begin;i<end;++i){
            float x=i+offset, x2=x*x;
            float dist=std::abs(x2+vv-radius*radius)*.5f/std::sqrt(x2+vv*invK*invK);
            if(dist>=outer)continue;
            auto& left=row[raw.w-1-half-i];auto& right=row[half+i];
            float glow=ha*sat(outer-dist), stroke=la*sat(inner-dist);
            over(left,halo,glow);over(left,line,stroke);
            if(&left!=&right){over(right,halo,glow);over(right,line,stroke);}
        }
    }
}

struct Canvas {
    Graphics& g;
    RawSurfaceRef raw{};
    bool dirtyGdi = false;
    void poly(unsigned c, std::initializer_list<PointF> v, float a = 1.f) {
        SolidBrush b(rgb(c, a));
        g.FillPolygon(&b, v.begin(), int(v.size()));
        dirtyGdi = true;
    }
    void oval(float x, float y, float rx, float ry, unsigned c, float a = 1.f) {
        SolidBrush b(rgb(c, a));
        g.FillEllipse(&b, x - rx, y - ry, rx * 2.f, ry * 2.f);
        dirtyGdi = true;
    }
    void halo(float x, float y, float rx, float ry, unsigned c, float a) {
        a = sat(a);
        if (a <= 0.03f || rx <= 0.5f || ry <= 0.5f) return;
        if (raw.bits) {
            if (dirtyGdi) { g.Flush(FlushIntentionSync); dirtyGdi = false; }
            pix::fillHalo(raw.bits, raw.w, raw.h,
                          (raw.ox + x) * raw.sx, (raw.oy + y) * raw.sy,
                          rx * raw.sx, ry * raw.sy, c, a);
            return;
        }
        if (auto* bm = getGlowBitmap(c, a)) {
            auto prev = g.GetInterpolationMode();
            g.SetInterpolationMode(InterpolationModeBilinear);
            g.DrawImage(bm, RectF(x - rx, y - ry, rx * 2.f, ry * 2.f));
            g.SetInterpolationMode(prev);
            dirtyGdi = true;
        }
    }
    void arc(float x, float y, float r, float k, float start, float sweep, unsigned c, float a, float w = 1.f) {
        if (r < .1f || a <= 0.f || sweep == 0.f) return;
        Pen p(rgb(c, a), w);
        if (sweep >= 359.9f || sweep <= -359.9f) {
            g.DrawEllipse(&p, x - r, y - r * k, r * 2.f, r * 2.f * k);
            dirtyGdi = true;
            return;
        }
        p.SetStartCap(LineCapRound);
        p.SetEndCap(LineCapRound);
        g.DrawArc(&p, x - r, y - r * k, r * 2.f, r * 2.f * k, start, sweep);
        dirtyGdi = true;
    }
    void star(float x, float y, float r, unsigned c, float a) {
        if (a <= 0.f) return;
        poly(c, {
            {x - r, y}, {x - r * .18f, y - r * .18f}, {x, y - r * 1.5f}, {x + r * .18f, y - r * .18f},
            {x + r, y}, {x + r * .18f, y + r * .18f}, {x, y + r * 1.5f}, {x - r * .18f, y + r * .18f}
        }, a);
    }
};

// Authentic 2026 League in-game ground layer (drawn BEHIND ward — calibrated frame-by-frame to 2026 gameplay video):
// - Stealth Ward: grounded contact shadow + persistent mint radiance pool + continuous crisp luminous pale-mint radar rings (ZERO gap!)
// - Control Ward: wide sky-blue vision reveal shockwave (0.00..0.30s) + jagged amber-gold EMP ring (0.10..0.48s) + seamless continuous crimson-pink radar rings (ZERO blackout!)
inline void renderWardGround(Graphics& g, float t, bool red, uint32_t* rawBits = nullptr, int surfW = 0, int surfH = 0) {
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetCompositingQuality(CompositingQualityHighSpeed);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    auto orig = g.Save();
    g.TranslateTransform(160.f, 212.f);
    RawSurfaceRef rr{rawBits, surfW, surfH, 160.f, 212.f, surfW ? surfW / 320.f : 1.f, surfH ? surfH / 320.f : 1.f};
    Canvas c{g, rr};

    unsigned ringCol = red ? 0xfda4af : 0xe2fce8;
    unsigned ringHaloCol = red ? 0xf43f5e : 0x34d399;
    unsigned glowCol = red ? 0xe11d48 : 0x34d399;
    float aspect = 0.58f;
    float entry = smooth(0.f, .12f, t);
    float pulse = 0.90f + 0.10f * std::sin(t * 2.5f);

    // Grounded 3D cast shadow (subtle down-right directional drop) + contact occlusion + persistent soft radiance pool
    c.halo(13, 6, red ? 40.f : 36.f, red ? 21.f : 18.f, 0x09131f, .34f * entry);
    c.halo(0, 4, red ? 34.f : 29.f, red ? 19.f : 16.f, 0x05090e, .44f * entry);
    c.halo(0, 1, red ? 64.f : 58.f, red ? 36.f : 33.f, glowCol, (red ? .25f : .26f) * entry * pulse);

    if (red) {
        // Stage 1 (0.00s..0.30s): Wide luminous sky-blue vision reveal pulse ring (real_control_28f f250..f258)
        if (t < .31f) {
            float vp = sat(t / .31f);
            float ease = 1.f - (1.f - vp) * (1.f - vp);
            float vr = 22.f + 126.f * ease;
            float va = (1.f - vp) * .86f;
            c.halo(0, 0, vr * .80f, vr * .80f * aspect, 0x38bdf8, va * .22f);
            c.arc(0, 0, vr, aspect, 0, 360, 0x38bdf8, va * .56f, 4.6f * (1.f - vp) + 1.3f);
            c.arc(0, 0, vr * .96f, aspect, 0, 360, 0xe0f2fe, va * .92f, 1.5f);
        }

        // Stage 2 (0.10s..0.48s): Jagged electric golden-amber EMP zigzag ring (real_control_28f f252..f262)
        if (t > .09f && t < .49f) {
            float ep = sat((t - .09f) / .40f);
            float ease = 1.f - (1.f - ep) * (1.f - ep);
            float baseR = 28.f + 106.f * ease;
            float alpha = smooth(0.f, .10f, ep) * (1.f - smooth(.56f, 1.f, ep)) * .92f;
            std::vector<PointF> jag;
            constexpr int N = 48;
            jag.reserve(N + 1);
            for (int i = 0; i <= N; i++) {
                float a = tau * float(i) / N;
                float tooth = (i % 4 == 0) ? 12.f * (1.f - ep * .35f) : ((i % 2) ? 4.8f : -4.4f);
                float r = baseR + tooth * std::cos(a * 5.f + t * 22.f);
                jag.push_back({std::cos(a) * r, std::sin(a) * r * aspect});
            }
            Pen empGlow(rgb(0xf59e0b, alpha * .40f), 3.8f);
            Pen empCore(rgb(0xfde68a, alpha * .96f), 1.55f);
            g.DrawLines(&empGlow, jag.data(), int(jag.size()));
            g.DrawLines(&empCore, jag.data(), int(jag.size()));
        }
    } else {
        // Stealth Ward (0.00s..0.32s): Crisp initial ground sprout ring
        if (t < .34f) {
            float sp = sat(t / .34f);
            float ease = 1.f - (1.f - sp) * (1.f - sp);
            c.arc(0, 0, 14.f + 74.f * ease, aspect, 0, 360, 0xd1fae5, (1.f - sp) * .68f, 1.5f);
        }
        // Stealth Ward (0.34s..0.66s): Crisp luminous aqua-mint vision activation pulse as leaves bloom open
        if (t > .33f && t < .68f) {
            float ap = sat((t - .33f) / .35f);
            float ease = 1.f - (1.f - ap) * (1.f - ap);
            float ar = 24.f + 92.f * ease;
            c.arc(0, 0, ar, aspect, 0, 360, 0x6ee7b7, (1.f - ap) * .35f, 3.6f);
            c.arc(0, 0, ar, aspect, 0, 360, 0xdcfce7, (1.f - ap) * .80f, 1.55f);
        }
    }

    // 2 wide, airy continuous concentric vision radar rings with smooth global fade-in:
    // Stealth Ward waits cleanly for initial spawn/activation ring (0.45..0.72s) so rings never crowd at +333..+467ms!
    float ringGate = smooth(red ? .24f : .45f, red ? .44f : .72f, t);
    if (ringGate > 0.01f) {
        for (int i = 0; i < 2; i++) {
            float phase = std::fmod(t * 0.48f + i * 0.50f, 1.f);
            float r = 34.f + phase * 92.f;
            float alpha = ringGate * smooth(0.f, .14f, phase) * (1.f - smooth(.66f, 1.f, phase));
            if(rawBits && surfW==surfH && surfW>=172 && t>=.72f){
                radarRing(rr,r,aspect,ringHaloCol,alpha*(red?.20f:.22f),ringCol,alpha*(red?.64f:.62f));
                continue;
            }
            c.arc(0, 0, r, aspect, 0, 360, ringHaloCol, alpha * (red ? .20f : .22f), 2.8f);
            c.arc(0, 0, r, aspect, 0, 360, ringCol, alpha * (red ? .64f : .62f), 1.30f);
        }
    }
    g.Restore(orig);
}

// Authentic 2026 League in-game foreground & top HUD overlay (drawn IN FRONT OF / ABOVE ward model):
// - Stealth Ward: delicate emerging wisp + soft hollow mint vision orb + 2026 dual-row HUD (white live countdown bar ON TOP of 3 sky-blue gradient pips!)
// - Control Ward: warm crimson lens glow + exact 2026 smooth hollow rose-pink elliptical True-Sight sigil & center orb + 4 sky-blue gradient pips
inline void renderWardTop(Graphics& g, float t, bool red, bool saved, float modelTopY = -84.f,
                          uint32_t* rawBits = nullptr, int surfW = 0, int surfH = 0, float remainFrac = 1.f) {
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetCompositingQuality(CompositingQualityHighSpeed);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    auto orig = g.Save();
    g.TranslateTransform(160.f, 212.f);
    RawSurfaceRef rr{rawBits, surfW, surfH, 160.f, 212.f, surfW ? surfW / 320.f : 1.f, surfH ? surfH / 320.f : 1.f};
    Canvas c{g, rr};

    float bob = 1.1f * std::sin(t * 2.8f);
    float pulse = 0.90f + 0.10f * std::sin(t * 3.0f);
    // In 2026 LOL, the overhead True-Sight Eye & allied HP bar sit at steady full height from frame 0
    float settledTop = red ? -78.f : -84.f;
    float hudIconY = settledTop - (red ? 15.f : 4.f) + bob;
    float iconY = red ? hudIconY : (modelTopY - 4.f + bob);

    if (!red) {
        // Stage 1 (0.04s..0.34s): Delicate organic pale-white rising air wisp above emerging bud (matches 2026 LOL f220..f226!)
        if (t > .04f && t < .35f) {
            float wp = sat((t - .04f) / .31f);
            float wa = smooth(0.f, .20f, wp) * (1.f - smooth(.50f, 1.f, wp));
            float baseTip = modelTopY - 4.f;
            PointF w1[4] = {
                {-2.f + 3.f * wp, baseTip - 2.f - 12.f * wp},
                { 7.f + 3.f * wp, baseTip - 8.f - 14.f * wp},
                {-6.f + 4.f * wp, baseTip - 15.f - 15.f * wp},
                { 3.f + 4.f * wp, baseTip - 21.f - 16.f * wp}
            };
            PointF w2[3] = {
                { 4.f - 2.f * wp, baseTip - 5.f - 10.f * wp},
                {-4.f - 2.f * wp, baseTip - 12.f - 12.f * wp},
                { 2.f - 1.f * wp, baseTip - 18.f - 13.f * wp}
            };
            Pen wispGlow(rgb(0xcffafe, wa * .28f), 2.2f);
            wispGlow.SetStartCap(LineCapRound); wispGlow.SetEndCap(LineCapRound);
            Pen wispCore(rgb(0xf0fdf4, wa * .68f), 0.95f);
            wispCore.SetStartCap(LineCapRound); wispCore.SetEndCap(LineCapRound);
            g.DrawCurve(&wispGlow, w1, 4, .85f);
            g.DrawCurve(&wispCore, w1, 4, .85f);
            g.DrawCurve(&wispCore, w2, 3, .80f);
            c.dirtyGdi = true;
        }

        // Stage 2 (0.36s..0.66s): Radiant mint-cyan bloom flash right on crown as spiral opens
        if (t > .35f && t < .68f) {
            float fp = sat((t - .35f) / .33f);
            float bell = std::sin(fp * 3.14159f);
            c.halo(0, iconY + 6.f, 36.f, 34.f, 0x6ee7b7, bell * .52f);
            c.arc(0, iconY, 13.f + 10.f * fp, 1.f, 0, 360, 0xdcfce7, (1.f - fp) * .76f, 1.4f);
        }

        // Persistent soft ethereal mint-white bubble orb seated right on top of the spiral crest (matched to zoom6x_stealth_bar.png!)
        float appear = smooth(.24f, .46f, t);
        c.halo(0, iconY, 27.f, 27.f, 0x6ee7b7, .58f * appear * pulse);
        c.halo(0, iconY, 15.f, 15.f, 0xe6ffef, .64f * appear * pulse);
        c.halo(0, iconY, 8.0f, 8.0f, 0xffffff, .92f * appear);
        c.arc(0, iconY, 13.0f, 1.f, 0, 360, 0x86efac, .34f * appear * pulse, 3.2f);
        c.arc(0, iconY, 13.0f, 1.f, 0, 360, 0xdcfce7, .74f * appear, 1.35f);
        c.oval(0, iconY, 4.2f, 4.2f, 0xf8fffb, .94f * appear);
    } else {
        // Stage 1 (0.06s..0.34s): Crisp white-pink electric sparks right at the cap/eye (no hazy halo covering the 3-lobe dish!)
        if (t > .05f && t < .35f) {
            float sp = sat((t - .05f) / .30f);
            float sa = (1.f - sp) * .90f;
            for (int k = 0; k < 4; k++) {
                float ang = k * 1.57f + t * 14.f;
                float r0 = 8.f, r1 = 18.f + 10.f * sp;
                PointF bolt[3] = {
                    {std::cos(ang) * r0, iconY + std::sin(ang) * r0 * .55f},
                    {std::cos(ang + .30f) * (r0 + r1) * .5f, iconY - 3.f + std::sin(ang) * r0 * .45f},
                    {std::cos(ang) * r1, iconY - 6.f * sp + std::sin(ang) * r1 * .45f}
                };
                Pen bp(rgb(0xfce7f3, sa), 1.35f);
                g.DrawLines(&bp, bolt, 3);
                c.dirtyGdi = true;
            }
        }

        // Exact 2026 LOL Control Ward True-Sight Eye (matched 1:1 to zoom6x_ctrl_eye.png!):
        // Smooth rounded HOLLOW rose-pink elliptical ring (NOT pointy sharp cat-eye!) + faint outer sphere shimmer + soft round rose-pink center orb
        float appear = smooth(.0f, .03f, t);
        // Subtle ghostly circular aura wrapping the horizontal pink ellipse (visible above/below in zoom6x_ctrl_eye.png!)
        c.arc(0, iconY, 16.5f, 1.0f, 0, 360, 0xf9a8d4, .22f * appear * pulse, 1.4f);
        c.halo(0, iconY, 24.f, 17.f, 0xf43f5e, .36f * appear * pulse);
        // Smooth hollow elliptical rose-pink ring (rx = 15.2, ry = 9.4, ratio ~1.62)
        float rx = 15.2f, ry = 9.4f;
        Pen epBloom(rgb(0xf43f5e, .32f * appear * pulse), 5.0f);
        g.DrawEllipse(&epBloom, -rx, iconY - ry, rx * 2.f, ry * 2.f);
        Pen epMain(rgb(0xff8fb8, .92f * appear), 2.7f);
        g.DrawEllipse(&epMain, -rx, iconY - ry, rx * 2.f, ry * 2.f);
        Pen epCore(rgb(0xffd0e2, .68f * appear), 1.0f);
        g.DrawEllipse(&epCore, -rx, iconY - ry, rx * 2.f, ry * 2.f);
        c.dirtyGdi = true;
        // Soft glowing round rose-pink center pupil orb (no harsh white dot!)
        c.halo(0, iconY, 8.2f, 8.2f, 0xf472b6, .62f * appear * pulse);
        c.oval(0, iconY, 3.9f, 3.9f, 0xff9ec2, .94f * appear);
        c.oval(0, iconY, 2.2f, 2.2f, 0xffd6e6, .82f * appear);
    }

    // Exact 2026 LOL overhead ward HUD bar (matched 1:1 to zoom6x_stealth_bar.png & zoom6x_ctrl_eye.png!):
    // - Stealth Ward: bright WHITE live countdown bar ON TOP of 3 sky-blue gradient pips (same crisp dark frame!)
    // - Control Ward: 4 sky-blue gradient pips (permanent, no countdown bar)
    if (saved && t > .01f) {
        float ba = smooth(.01f, .05f, t);
        int pips = red ? 4 : 3;
        float totalW = red ? 64.f : 58.f;
        float x0 = -totalW / 2.f;
        float pipH = 5.0f;
        float timerH = red ? 0.f : 3.2f;
        float gapH = red ? 0.f : 1.0f;
        float boxH = timerH + gapH + pipH;
        float y0 = hudIconY - (red ? 22.f : 26.f);

        // Crisp 1px dark outer frame
        SolidBrush frame(rgb(0x080d14, .94f * ba));
        g.FillRectangle(&frame, x0 - 1.2f, y0 - 1.2f, totalW + 2.4f, boxH + 2.4f);

        // Stealth Ward top white lifetime countdown bar (gradually shrinks from 100% -> 0% left-to-right!)
        if (!red) {
            float rf = sat(remainFrac);
            SolidBrush track(rgb(0x111a26, .92f * ba));
            g.FillRectangle(&track, x0, y0, totalW, timerH);
            if (rf > 0.004f) {
                float fillW = std::max(1.5f, totalW * rf);
                unsigned topCol = (rf < 0.15f) ? 0xfef3c7 : 0xf4f9fd;
                unsigned botCol = (rf < 0.15f) ? 0xf59e0b : 0xcbdbe8;
                LinearGradientBrush tb(RectF(x0, y0, fillW, timerH + 0.5f),
                                       rgb(topCol, .98f * ba), rgb(botCol, .98f * ba),
                                       LinearGradientModeVertical);
                g.FillRectangle(&tb, x0, y0, fillW, timerH);
            }
        }

        // Segmented allied sky-blue health pips with League vertical gradient
        float pipY = y0 + timerH + gapH;
        float divW = 1.2f;
        float pipW = (totalW - divW * (pips - 1)) / float(pips);
        LinearGradientBrush pb(RectF(x0, pipY, totalW, pipH + 0.5f),
                               rgb(0x6bb8ec, .97f * ba), rgb(0x2f6fa6, .97f * ba),
                               LinearGradientModeVertical);
        for (int k = 0; k < pips; k++) {
            float px = x0 + k * (pipW + divW);
            g.FillRectangle(&pb, px, pipY, pipW, pipH);
        }
    }
    g.Restore(orig);
}

// Authentic League of Legends Ward-Kill VFX (calibrated 1:1 to Summoner's Rift in-game ward destruction frames!):
// - Identical crisp animation for both ward types, differing only in official color:
//     * Stealth Ward (red=false): soft golden-yellow / lime-yellow rays & tiny crystal shards
//     * Control Ward (red=true):  soft violet-purple / lavender rays & tiny crystal shards
// - Stage 1 (0.00..0.26s): slender tapered radial starburst needles shooting straight out from the ward crystal core
// - Stage 2 (0.03..0.62s): 12 tiny (3..6px) sharp glowing crystal specks spraying wide outward and fading gently
// - Zero smoke clouds, zero ground circle, zero heavy debris, zero gold coins; toned down to light desktop translucency!
inline void renderClearAt(Graphics& g, float t, float cx, float cy, bool red = true,
                          uint32_t* rawBits = nullptr, int surfW = 0, int surfH = 0) {
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetCompositingQuality(CompositingQualityHighSpeed);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    auto orig = g.Save();
    g.TranslateTransform(cx, cy);
    RawSurfaceRef rr{rawBits, surfW, surfH, cx, cy, surfW ? surfW / 320.f : 1.f, surfH ? surfH / 320.f : 1.f};
    Canvas c{g, rr};

    constexpr float dur = 0.66f;
    float p = sat(t / dur);
    if (p >= 1.f) { g.Restore(orig); return; }

    // Official two-color palette: Control Ward purple-violet (red=true), Stealth Ward golden-yellow (red=false)
    // Calibrated so golden-yellow stays crisp and legible on BOTH light/white webpages and dark wallpapers!
    unsigned colGlow = red ? 0x9333ea : 0xd97706;
    unsigned colMain = red ? 0xc084fc : 0xf59e0b;
    unsigned colCore = red ? 0xf3e8ff : 0xfef08a;
    float cyOff = -50.f;

    // 1. Snappy asymmetric radial starburst needles shooting out from ward core (0.00s..0.22s)
    if (t < 0.23f) {
        float rp = sat(t / 0.23f);
        float expand = 1.f - (1.f - rp) * (1.f - rp);
        float alpha = smooth(0.f, 0.06f, rp) * std::pow(1.f - rp, 1.55f);

        // Restrained center crystal flash (light & translucent, never blinding)
        c.halo(0, cyOff, 24.f + 10.f * expand, 24.f + 10.f * expand, colGlow, alpha * .30f);
        c.halo(0, cyOff, 11.f + 4.f * expand, 11.f + 4.f * expand, colCore, alpha * .38f);

        // 7 organic asymmetric razor-sharp needles (longer diagonal accents + shorter secondary rays)
        static constexpr float kAngs[7] = {-2.28f, -1.52f, -0.74f, 0.14f, 0.68f, 1.94f, 2.86f};
        static constexpr float kLens[7] = { 74.f,   42.f,   68.f,  36.f,  66.f,  46.f,  34.f};
        for (int k = 0; k < 7; k++) {
            float ang = kAngs[k];
            float r0 = 2.f + 9.f * expand;
            float r1 = kLens[k] * (0.36f + 0.84f * expand);
            float wOut = (kLens[k] > 60.f ? 3.5f : 2.4f) * (1.f - 0.56f * rp);
            float wIn  = wOut * 0.44f;
            float dx = std::cos(ang), dy = std::sin(ang);
            float nx = -dy, ny = dx;
            float bx = dx * r0, by = cyOff + dy * r0;
            float tx = dx * r1, ty = cyOff + dy * r1;
            float mx = dx * (r0 + (r1 - r0) * 0.24f), my = cyOff + dy * (r0 + (r1 - r0) * 0.24f);
            c.poly(colGlow, {{bx, by}, {mx + nx * wOut, my + ny * wOut}, {tx, ty}, {mx - nx * wOut, my - ny * wOut}}, alpha * .46f);
            c.poly(colCore, {{bx, by}, {mx + nx * wIn,  my + ny * wIn},  {tx, ty}, {mx - nx * wIn,  my - ny * wIn}},  alpha * .64f);
        }
    }

    // 2. 13 organically scattered tiny (2.5..5.5px) glowing crystal specks spraying outward with air drag (0.02s..0.60s)
    if (t >= 0.015f) {
        float st = t - 0.015f;
        // Fast initial burst decelerating smoothly via exponential air drag (matches Riot birthDrag=2..4)
        float dragDisp = (1.f - std::exp(-5.4f * st)) / 5.4f;
        // Irregular organic angles & wide speed spread so specks scatter naturally instead of forming a uniform ring!
        static constexpr float kSAngs[13] = {-2.94f, -2.41f, -2.18f, -1.61f, -1.04f, -0.78f, -0.19f, 0.31f, 0.64f, 1.38f, 2.04f, 2.49f, 2.88f};
        static constexpr float kSSpd[13]  = { 430.f,  215.f,  495.f,  310.f,  465.f,  190.f,  360.f, 510.f, 240.f, 345.f, 445.f, 175.f, 295.f};
        static constexpr float kSLife[13] = { .48f,   .54f,   .44f,   .56f,   .46f,   .52f,   .58f,  .42f,  .50f,  .55f,  .47f,  .58f,  .45f};
        for (int i = 0; i < 13; i++) {
            float life = kSLife[i];
            if (st >= life) continue;
            float u = st / life;
            float ang = kSAngs[i];
            float rad = 8.f + kSSpd[i] * dragDisp;
            float x = std::cos(ang) * rad;
            float y = cyOff + std::sin(ang) * rad * 0.80f - 10.f * dragDisp * 5.4f + 22.f * st * st;
            float sa = smooth(0.f, 0.08f, u) * (1.f - smooth(0.38f, 1.f, u));
            // Slightly streaked early while flying fast, softening to tiny crisp dots as drag slows them down
            float speedFactor = std::exp(-5.4f * st);
            float baseSz = (2.1f + float((i * 7) % 3) * 0.55f) * (1.f - 0.45f * u);
            float len = baseSz * (1.15f + 1.45f * speedFactor);
            float wid = baseSz * 0.72f;
            float dx = std::cos(ang), dy = std::sin(ang) * 0.80f;
            float nrm = std::sqrt(dx * dx + dy * dy);
            if (nrm > 1e-4f) { dx /= nrm; dy /= nrm; }
            float nx = -dy, ny = dx;

            // Delicate outer glow + crisp tiny crystal speck
            c.halo(x, y, baseSz * 3.1f, baseSz * 3.1f, colGlow, sa * .25f);
            c.poly(colMain, {{x - dx * len, y - dy * len}, {x + nx * wid, y + ny * wid},
                             {x + dx * len, y + dy * len}, {x - nx * wid, y - ny * wid}}, sa * .64f);
            c.oval(x, y, wid * 0.78f, wid * 0.78f, colCore, sa * .70f);
        }
    }

    g.Restore(orig);
}

inline void renderClear(Graphics& g, float t, uint32_t* rawBits = nullptr, int surfW = 0, int surfH = 0, bool red = true) {
    renderClearAt(g, t, 160.f, 195.f, red, rawBits, surfW, surfH);
}

inline void renderClearBurst(Graphics& g, float t, bool red = true, uint32_t* rawBits = nullptr, int surfW = 0, int surfH = 0) {
    renderClearAt(g, t, 160.f, 212.f, red, rawBits, surfW, surfH);
}

// Backward-compatible wrapper used by tests/render.cpp
inline void render(Graphics& g, float t, bool red, bool saved, bool custom = false) {
    renderWardGround(g, t, red);
    if (!custom) {
        auto orig = g.Save();
        g.TranslateTransform(160.f, 212.f);
        Canvas c{g};
        c.oval(0, -40, 14, 24, red ? 0x9f1239 : 0x059669, .92f);
        g.Restore(orig);
    }
    renderWardTop(g, t, red, saved, -104.f);
}

// Classic League of Legends Violet-Cyan Vertical Teleport Beam — refined to be light, airy, and translucent!
// Local space: 260 x 360, ground anchor (130, 304).
inline void renderTeleport(Graphics& g, float t, uint32_t* rawBits = nullptr, int surfW = 0, int surfH = 0) {
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetCompositingQuality(CompositingQualityHighSpeed);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    auto orig = g.Save();
    g.TranslateTransform(130.f, 304.f);
    RawSurfaceRef rr{rawBits, surfW, surfH, 130.f, 304.f, surfW ? surfW / 260.f : 1.f, surfH ? surfH / 360.f : 1.f};
    Canvas c{g, rr};

    float dur = 0.88f;
    float p = sat(t / dur);
    float fade = p > .76f ? 1.f - (p - .76f) / .24f : smooth(0.f, .10f, p);
    float channel = sat(p / .66f);

    unsigned violet = 0xa855f7;
    unsigned cyan   = 0x38bdf8;
    unsigned ice    = 0xe0f2fe;

    // Ground soft translucent pool + clean channel progress ring
    c.halo(0, 2, 48, 18, 0x090614, .14f * fade);
    c.halo(0, 0, 42, 16, violet, .18f * fade);
    c.arc(0, 0, 40, .44f, 0, 360, violet, .18f * fade, 1.1f);
    c.arc(0, 0, 40, .44f, -90.f, 360.f * channel, ice, .56f * fade, 1.75f);
    c.arc(0, 0, 49, .44f, -p * 220.f, 48.f, cyan, .34f * fade, 1.05f);
    c.arc(0, 0, 49, .44f, 180.f - p * 220.f, 48.f, violet, .34f * fade, 1.05f);

    // Light, translucent vertical Teleport beam that gracefully feathers to 0 alpha upward
    float beamH = 248.f;
    float beamW = 12.f + 1.6f * std::sin(p * 24.f);
    int strips = 22;
    for (int s = 0; s < strips; s++) {
        float y0 = -float(s) * (beamH / strips);
        float y1 = -float(s + 1) * (beamH / strips);
        float hFrac = float(s) / strips;
        float vFade = std::pow(1.f - hFrac, 1.75f) * fade;
        float w = beamW * (1.f - 0.22f * hFrac);
        LinearGradientBrush br(PointF(-w, y0), PointF(w, y0), rgb(violet, 0.f), rgb(cyan, 0.f));
        Color cols[5] = {rgb(violet, 0.f), rgb(violet, .17f * vFade), rgb(ice, .38f * vFade), rgb(cyan, .17f * vFade), rgb(cyan, 0.f)};
        REAL pos[5]   = {0.f, .28f, .50f, .72f, 1.f};
        br.SetInterpolationColors(cols, pos, 5);
        g.FillRectangle(&br, -w, y1, w * 2.f, (y0 - y1) + 0.8f);
    }

    // Subtle twin spiraling energy strands fading gently upward
    for (int s = 0; s < 2; s++) {
        for (int k = 0; k < 30; k++) {
            float yf0 = -float(k) * 7.8f, yf1 = -float(k + 1) * 7.8f;
            float frac = float(k) / 30.f;
            float a = std::pow(1.f - frac, 1.55f) * .38f * fade;
            if (a < .015f) continue;
            float ang0 = yf0 * .058f - p * 18.f + s * 3.14159f;
            float ang1 = yf1 * .058f - p * 18.f + s * 3.14159f;
            float r0 = 15.f * (1.f - .28f * frac), r1 = 15.f * (1.f - .28f * (frac + 1.f / 30.f));
            Pen pen(rgb(s == 0 ? 0xd8b4fe : 0x7dd3fc, a), 1.15f);
            g.DrawLine(&pen, std::cos(ang0) * r0, yf0, std::cos(ang1) * r1, yf1);
            c.dirtyGdi = true;
        }
    }

    // Gentle arrival ripple at p >= 0.64
    if (p >= .64f) {
        float bp = sat((p - .64f) / .36f);
        float ease = 1.f - (1.f - bp) * (1.f - bp);
        c.halo(0, -4, 52 * ease, 22 * ease, ice, (1.f - bp) * .28f);
        c.arc(0, 0, 20.f + 68.f * ease, .44f, 0, 360, ice, (1.f - bp) * .48f, 1.5f * (1.f - bp) + .5f);
    }
    g.Restore(orig);
}

// TRUE 3D Isometric Oracle Lens (神谕透镜 3D 立体扫描):
// Floating red Oracle drone projecting a rotating volumetric 3D scan cone onto an oblique ground plane.
// Local space: 380 x 340, ground center (190, 232), floating lens orb at (190, 92).
inline void renderScan(Graphics& g, float t, uint32_t* rawBits = nullptr, int surfW = 0, int surfH = 0) {
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetCompositingQuality(CompositingQualityHighSpeed);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    auto orig = g.Save();
    g.TranslateTransform(190.f, 232.f);
    RawSurfaceRef rr{rawBits, surfW, surfH, 190.f, 232.f, surfW ? surfW / 380.f : 1.f, surfH ? surfH / 340.f : 1.f};
    Canvas c{g, rr};

    float dur = 1.15f;
    float p = sat(t / dur);
    float fade = p > .78f ? 1.f - (p - .78f) / .22f : smooth(0.f, .10f, p);
    float grow = smooth(0.f, .16f, p);

    float R = 148.f * grow;
    float aspect = 0.44f; // 3D isometric ground ellipse compression
    float ry = R * aspect;
    float orbY = -134.f + 4.f * std::sin(t * 5.f);

    unsigned crimson = 0xf43f5e;
    unsigned deepRed = 0xbe123c;
    unsigned rose    = 0xfda4af;

    // 1. 3D Isometric Ground Projection Plane (elliptical crimson glow + 3 perspective rings)
    c.halo(0, 0, R, ry, crimson, .24f * fade);
    for (float k : {.38f, .70f, 1.f}) {
        Pen ring(rgb(k > .9f ? rose : crimson, (k > .9f ? .78f : .34f) * fade), k > .9f ? 1.7f : 1.1f);
        if (k > .9f) ring.SetDashStyle(DashStyleDash);
        g.DrawEllipse(&ring, -R * k, -ry * k, R * 2.f * k, ry * 2.f * k);
    }

    // Subtle 3D cross-axis projection lines on ground plane
    Pen axisPen(rgb(crimson, .20f * fade), 1.f);
    g.DrawLine(&axisPen, -R, 0.f, R, 0.f);
    g.DrawLine(&axisPen, 0.f, -ry, 0.f, ry);

    // 2. 3D Volumetric Rotating Scan Cone (projected down from floating Oracle Lens orb to ground ellipse!)
    if (R > 12.f) {
        float sweepAngle = p * tau * 1.65f - 1.1f; // rotating around Y axis in 3D
        float arcSpan = 1.05f; // ~60-degree volumetric beam curtain
        int segs = 14;

        // Draw layered translucent triangular beam slices for soft volumetric fade
        for (int i = 0; i < segs; i++) {
            float f0 = float(i) / segs;
            float f1 = float(i + 1) / segs;
            float a0 = sweepAngle - arcSpan * (1.f - f0);
            float a1 = sweepAngle - arcSpan * (1.f - f1);
            float gx0 = std::cos(a0) * R, gy0 = std::sin(a0) * ry;
            float gx1 = std::cos(a1) * R, gy1 = std::sin(a1) * ry;
            float intensity = std::pow(f1, 1.5f); // brightest at leading edge!

            // Volumetric cone face from orb down to ground rim
            PointF tri[3] = {{0.f, orbY}, {gx0, gy0}, {gx1, gy1}};
            LinearGradientBrush coneBr(PointF(0.f, orbY), PointF((gx0 + gx1) * .5f, (gy0 + gy1) * .5f),
                rgb(rose, .34f * intensity * fade), rgb(crimson, .06f * intensity * fade));
            g.FillPolygon(&coneBr, tri, 3);

            // Illuminated wedge directly on the 3D ground ellipse
            PointF gtri[3] = {{0.f, 0.f}, {gx0, gy0}, {gx1, gy1}};
            SolidBrush gBr(rgb(crimson, .26f * intensity * fade));
            g.FillPolygon(&gBr, gtri, 3);
        }

        // Crisp leading 3D laser beam ray + ground sweep line
        float lx = std::cos(sweepAngle) * R, ly = std::sin(sweepAngle) * ry;
        Pen beamEdge(rgb(rose, .88f * fade), 1.8f);
        g.DrawLine(&beamEdge, 0.f, orbY, lx, ly);
        Pen groundRay(rgb(rose, .82f * fade), 1.8f);
        g.DrawLine(&groundRay, 0.f, 0.f, lx, ly);
        c.dirtyGdi = true;
        c.halo(lx, ly, 12, 6, rose, .7f * fade);
    }

    // 3. Rising 3D Holographic Scan Ring (creates undeniable 3D cylinder depth!)
    float lift = std::fmod(p * 1.8f, 1.f);
    float ringY = -lift * 115.f;
    float ringScale = 1.f - lift * 0.72f;
    float ringA = (1.f - lift) * .55f * fade;
    c.arc(0, ringY, R * ringScale, aspect, 0, 360, rose, ringA, 1.3f);

    // 4. Floating 3D Oracle Lens Core Drone at Apex
    c.halo(0, orbY, 28, 22, crimson, .58f * fade);
    c.arc(0, orbY, 18.f, .48f, p * 360.f, 220.f, rose, .78f * fade, 1.6f);
    c.oval(0, orbY, 10.f, 10.f, 0x160910, .95f * fade);
    c.arc(0, orbY, 10.f, 1.f, 0, 360, rose, .90f * fade, 1.6f);
    c.oval(0, orbY, 5.5f, 5.5f, crimson, .95f * fade);
    c.oval(-1.5f, orbY - 1.5f, 2.2f, 2.2f, 0xfff1f2, .95f * fade);

    // Subtle 3D sonar echo diamonds on ground plane
    float pulse = std::fmod(p * 2.2f, 1.f);
    for (auto [ex, ey] : {std::pair{-58.f, -14.f}, std::pair{66.f, 18.f}}) {
        c.arc(ex, ey, 6.f + pulse * 18.f, aspect, 0, 360, rose, (1.f - pulse) * .68f * fade, 1.3f);
        c.star(ex, ey - 8.f * pulse, 3.2f, rose, .85f * fade);
    }

    g.Restore(orig);
}

// Helper to pack mono 16-bit PCM WAV bytes in memory (32kHz matches native Riot WAVs so 100% of audio shares the same zero-latency HWAVEOUT pool!).
inline std::vector<unsigned char> packWav(const std::vector<float>& pcm, int rate = 32000) {
    int n = int(pcm.size());
    std::vector<unsigned char> bytes(44 + n * 2);
    auto le = [&](int pos, unsigned val, int count) {
        for (int k = 0; k < count; k++) bytes[pos + k] = (val >> (8 * k)) & 255;
    };
    memcpy(bytes.data(), "RIFF", 4);
    le(4, 36 + 2 * n, 4);
    memcpy(bytes.data() + 8, "WAVEfmt ", 8);
    le(16, 16, 4); le(20, 1, 2); le(22, 1, 2);
    le(24, rate, 4); le(28, rate * 2, 4); le(32, 2, 2); le(34, 16, 2);
    memcpy(bytes.data() + 36, "data", 4);
    le(40, 2 * n, 4);
    for (int i = 0; i < n; i++) {
        int s = int(std::clamp(pcm[i], -1.f, 1.f) * 30000.f);
        le(44 + i * 2, unsigned(s), 2);
    }
    return bytes;
}

// Soft, calm modern desktop acoustic cues ("轻柔合成音" mode — never harsh or loud).
inline std::vector<unsigned char> sound(bool red) {
    constexpr int rate = 32000, n = rate * 46 / 100;
    std::vector<float> pcm(n);
    for (int i = 0; i < n; i++) {
        float t = float(i) / rate;
        float v = 0.f;
        if (!red) {
            float e1 = sat(t / .008f) * std::exp(-11.f * t);
            v += .22f * std::sin(tau * 659.25f * t) * e1;
            v += .07f * std::sin(tau * 1318.5f * t) * std::exp(-18.f * t);
            float t2 = t - .055f;
            if (t2 > 0.f) {
                float e2 = sat(t2 / .008f) * std::exp(-9.5f * t2);
                v += .20f * std::sin(tau * 987.77f * t2) * e2;
            }
        } else {
            float e1 = sat(t / .010f) * std::exp(-8.5f * t);
            v += .22f * std::sin(tau * 293.66f * t) * e1;
            v += .15f * std::sin(tau * 440.00f * t) * std::exp(-10.f * t);
            v += .09f * std::sin(tau * 146.83f * t) * std::exp(-14.f * t);
        }
        pcm[i] = v * sat((.46f - t) * 16.f);
    }
    return packWav(pcm, rate);
}

inline std::vector<unsigned char> teleportSound() {
    constexpr int rate = 32000, n = rate * 72 / 100;
    std::vector<float> pcm(n);
    for (int i = 0; i < n; i++) {
        float t = float(i) / rate;
        float env = sat(t / .08f) * (1.f - sat((t - .48f) / .24f));
        float f = 260.f + 180.f * t;
        float v = (.14f * std::sin(tau * f * t) + .08f * std::sin(tau * f * 1.5f * t)) * env;
        float a = t - .44f;
        if (a > 0.f) {
            v += .18f * std::sin(tau * 783.99f * a) * sat(a / .01f) * std::exp(-10.f * a);
            v += .11f * std::sin(tau * 1174.66f * a) * sat(a / .01f) * std::exp(-13.f * a);
        }
        pcm[i] = v * sat((.72f - t) * 18.f);
    }
    return packWav(pcm, rate);
}

inline std::vector<unsigned char> scanSound() {
    constexpr int rate = 32000, n = rate * 45 / 100;
    std::vector<float> pcm(n);
    for (int i = 0; i < n; i++) {
        float t = float(i) / rate;
        float v = .16f * std::sin(tau * 880.f * t) * sat(t / .012f) * std::exp(-10.f * t);
        float t2 = t - .13f;
        if (t2 > 0.f) v += .12f * std::sin(tau * 1174.66f * t2) * sat(t2 / .012f) * std::exp(-12.f * t2);
        pcm[i] = v * sat((.45f - t) * 18.f);
    }
    return packWav(pcm, rate);
}

inline std::vector<unsigned char> clearSound() {
    constexpr int rate = 32000, n = rate * 28 / 100;
    std::vector<float> pcm(n);
    for (int i = 0; i < n; i++) {
        float t = float(i) / rate;
        float f = 520.f - 180.f * t;
        float v = .18f * std::sin(tau * f * t) * sat(t / .006f) * std::exp(-16.f * t);
        pcm[i] = v * sat((.28f - t) * 20.f);
    }
    return packWav(pcm, rate);
}

} // namespace castfx
