#pragma once
#include "assets.h"
#include <cmath>
// Selection stores immutable captures. No HWND or cursor position is read back at submit time.
struct TargetSet {
    Book items;
    size_t first = 0;
    bool add(Ward w) {
        for (auto& prev : items)
            if (prev.kind == w.kind && prev.picture==w.picture && prev.edge == w.edge && prev.url == w.url && prev.quote == w.quote &&
                prev.clientKey==w.clientKey && prev.anchorContext==w.anchorContext && prev.anchorId == w.anchorId && prev.anchorAuthor == w.anchorAuthor &&
                (w.kind != Movie || abs(prev.at - w.at) < 1.5))
                return false;
        w.expires = 0; w.pinned = false; w.removed = 0;
        items.push_back(move(w));
        first = items.size() > 3 ? items.size() - 3 : 0;
        return true;
    }
    void eraseAt(size_t i) {
        if (i >= items.size()) return;
        items.erase(items.begin() + i);
        first = min(first, items.size() > 3 ? items.size() - 3 : 0);
    }
    void scroll(int direction) {
        if (direction > 0 && first) first--;
        else if (direction < 0 && first + 3 < items.size()) first++;
    }
};

namespace ribbon {
using namespace Gdiplus;
constexpr float PAD_X = 14.f, PAD_TOP = 8.f, PAD_BOT = 16.f;
constexpr float PILL_H = 48.f;
constexpr int W = 740, H = int(PAD_TOP + PILL_H + PAD_BOT); // 740 x 72 logical px (includes soft drop shadow)

struct Layout {
    float pillX = PAD_X, pillY = PAD_TOP, pillW = 420.f, pillH = PILL_H;
    int winW = 448, winH = H;
    int visCount = 0;
    float chipX[3]{}, chipW[3]{}, chipY = PAD_TOP + 10.f, chipH = 28.f;
    float extraX = 0.f, extraW = 0.f;
    float hintX = 0.f, hintW = 0.f;
    float saveX = 0.f, saveW = 78.f, saveY = PAD_TOP + 9.f, saveH = 30.f;
    float closeX = 0.f, closeW = 28.f, closeY = PAD_TOP + 10.f, closeH = 28.f;
};

inline wstring compactKey(wstring key) {
    wstring out;
    for (wchar_t ch : key) if (ch != L' ') out.push_back(ch);
    return out;
}

inline Layout measure(const TargetSet& set, const wstring& keyRaw, bool pending) {
    Layout L;
    wstring key = compactKey(keyRaw);
    float cur = L.pillX + 76.f; // crimson dot + "真眼" + hairline divider

    if (set.items.empty()) {
        L.visCount = 0;
        L.hintX = cur;
        L.hintW = pending ? 104.f : clamp(float(key.size() * 7.5f + 106.f), 144.f, 212.f);
        cur += L.hintW + 10.f;
    } else {
        int avail = max(0, int(set.items.size()) - int(set.first));
        L.visCount = min(3, avail);
        float cw = L.visCount == 1 ? 168.f : (L.visCount == 2 ? 148.f : 132.f);
        for (int i = 0; i < L.visCount; i++) {
            L.chipX[i] = cur;
            L.chipW[i] = cw;
            cur += cw + 6.f;
        }
        if (set.items.size() > 3) {
            L.extraX = cur;
            L.extraW = 28.f;
            cur += 32.f;
        }
        L.hintX = cur + 2.f;
        L.hintW = pending ? 62.f : clamp(float(key.size() * 7.0f + 42.f), 76.f, 118.f);
        cur = L.hintX + L.hintW + 10.f;
    }

    L.saveW = set.items.empty() ? 66.f : (set.items.size() >= 10 ? 88.f : 80.f);
    L.saveX = cur;
    cur += L.saveW + 6.f;

    L.closeX = cur;
    L.closeW = 28.f;
    cur += L.closeW + 10.f;

    L.pillW = cur - L.pillX;
    L.winW = min(W, int(ceilf(L.pillW + PAD_X * 2.f)));
    if (L.pillW + PAD_X * 2.f > W) {
        // Guard extremely long custom modifier strings cleanly inside W
        float overflow = (L.pillW + PAD_X * 2.f) - float(W);
        L.hintW = max(54.f, L.hintW - overflow);
        L.saveX -= overflow;
        L.closeX -= overflow;
        L.pillW = float(W) - PAD_X * 2.f;
        L.winW = W;
    }
    L.winH = H;
    return L;
}

inline int hit(const Layout& L, float x, float y) {
    if (y < L.pillY || y >= L.pillY + L.pillH || x < L.pillX || x >= L.pillX + L.pillW) return -1;
    if (x >= L.closeX && x <= L.closeX + L.closeW && y >= L.closeY && y <= L.closeY + L.closeH) return 4;
    if (x >= L.saveX && x <= L.saveX + L.saveW && y >= L.saveY && y <= L.saveY + L.saveH) return 3;
    for (int i = 0; i < L.visCount; i++) {
        if (x >= L.chipX[i] && x <= L.chipX[i] + L.chipW[i] && y >= L.chipY && y <= L.chipY + L.chipH) return i;
    }
    return -1;
}

inline int hit(const TargetSet& set, const wstring& key, bool pending, float x, float y) {
    return hit(measure(set, key, pending), x, y);
}

inline void roundRect(GraphicsPath& p, float x, float y, float w, float h, float r) {
    r = min(r, min(w, h) * 0.5f);
    float d = r * 2.f;
    p.AddArc(x, y, d, d, 180, 90);
    p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    p.AddArc(x, y + h - d, d, d, 90, 90);
    p.CloseFigure();
}

inline void draw(Graphics& g, const TargetSet& set, wstring keyRaw, bool pending, int hover, float offsetX = 0.f) {
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    using castfx::rgb;

    g.Clear(Color(0, 0, 0, 0));
    Layout L = measure(set, keyRaw, pending);
    wstring key = compactKey(keyRaw);
    if (offsetX != 0.f) g.TranslateTransform(offsetX, 0.f);

    auto rfill = [&](float x, float y, float w, float h, float r, Color col) {
        GraphicsPath p; roundRect(p, x, y, w, h, r);
        SolidBrush b(col); g.FillPath(&b, &p);
    };
    auto rstroke = [&](float x, float y, float w, float h, float r, Color col, float pw = 1.f) {
        GraphicsPath p; roundRect(p, x, y, w, h, r);
        Pen pen(col, pw); g.DrawPath(&pen, &p);
    };
    auto drawText = [&](const wstring& s, float x, float y, float w, float h, float size, Color col, bool bold = false, StringAlignment align = StringAlignmentNear, const wchar_t* face = L"Microsoft YaHei UI") {
        Font f(face, size, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
        SolidBrush b(col);
        StringFormat fmt;
        fmt.SetFormatFlags(StringFormatFlagsNoWrap);
        fmt.SetAlignment(align);
        fmt.SetLineAlignment(StringAlignmentCenter);
        fmt.SetTrimming(StringTrimmingEllipsisCharacter);
        g.DrawString(s.c_str(), -1, &f, RectF(x, y, w, h), &fmt, &b);
    };
    auto drawCross = [&](float cx, float cy, float half, Color col, float pw = 1.45f) {
        Pen pen(col, pw); pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound);
        g.DrawLine(&pen, cx - half, cy - half, cx + half, cy + half);
        g.DrawLine(&pen, cx - half, cy + half, cx + half, cy - half);
    };

    // 1. Multi-pass soft floating ambient shadow (Dynamic Island depth)
    for (int s = 3; s >= 0; s--) {
        float expand = float(s) * 2.2f;
        float dy = 3.5f + float(s) * 2.1f;
        BYTE alpha = BYTE(28 - s * 5);
        rfill(L.pillX - expand, L.pillY + dy - expand * 0.35f, L.pillW + expand * 2.f, L.pillH + expand * 0.9f, 24.f + expand, Color(alpha, 0, 0, 0));
    }

    // 2. Machined obsidian glass pill + crisp neutral 1px specular rim (ZERO tacky pink outer box!)
    rfill(L.pillX, L.pillY, L.pillW, L.pillH, 24.f, Color(242, 13, 16, 22));
    rstroke(L.pillX + 0.5f, L.pillY + 0.5f, L.pillW - 1.f, L.pillH - 1.f, 23.5f, Color(34, 255, 255, 255), 1.f);
    {
        Pen topHi(Color(24, 255, 255, 255), 1.f);
        g.DrawLine(&topHi, L.pillX + 24.f, L.pillY + 1.2f, L.pillX + L.pillW - 24.f, L.pillY + 1.2f);
    }

    // 3. Left anchor: Luminous Control Ward crimson pulse dot + crisp "真眼" + divider
    {
        castfx::Canvas c{g};
        float cy = L.pillY + L.pillH * 0.5f;
        c.halo(L.pillX + 20.f, cy, 10.f, 10.f, 0xfb7185, .48f);
        c.oval(L.pillX + 20.f, cy, 4.0f, 4.0f, 0xfb7185, 1.f);
        drawText(L"真眼", L.pillX + 30.f, L.pillY, 34.f, L.pillH, 13.f, Color(248, 241, 245, 249), true, StringAlignmentNear);
        Pen sep(Color(28, 255, 255, 255), 1.f);
        g.DrawLine(&sep, L.pillX + 68.f, cy - 8.f, L.pillX + 68.f, cy + 8.f);
    }

    // 4. Middle zone: Captured target frosted chips (ZERO empty placeholder boxes!)
    if (set.items.empty()) {
        wstring msg = pending ? L"正在捕获目标…" : (key + L" 悬停目标开始标记");
        drawText(msg, L.hintX, L.pillY, L.hintW, L.pillH, 12.f, Color(210, 148, 163, 184), false, StringAlignmentNear);
    } else {
        for (int i = 0; i < L.visCount; i++) {
            const auto& item = set.items[set.first + i];
            bool hv = (hover == i);
            float cx = L.chipX[i], cy = L.chipY, cw = L.chipW[i], ch = L.chipH;
            rfill(cx, cy, cw, ch, 14.f, hv ? Color(42, 251, 113, 133) : Color(18, 255, 255, 255));
            rstroke(cx + 0.5f, cy + 0.5f, cw - 1.f, ch - 1.f, 13.5f, hv ? Color(110, 251, 113, 133) : Color(24, 255, 255, 255), 1.f);

            unsigned dotCol = item.kind == Movie ? 0x38bdf8 : (item.kind == File || item.kind == Folder) ? 0xfbbf24 : item.kind == AppWin ? 0xfb7185 : 0x34d399;
            castfx::Canvas c{g};
            c.oval(cx + 12.f, cy + ch * 0.5f, 2.8f, 2.8f, dotCol, 1.f);

            wstring label = item.name;
            if (item.kind == AppWin && !item.appName.empty() && item.name.find(item.appName) == wstring::npos)
                label = item.appName + L" · " + item.name;
            drawText(label, cx + 19.f, cy, cw - 38.f, ch, 12.f, Color(240, 226, 232, 240), false, StringAlignmentNear);
            drawCross(cx + cw - 12.5f, cy + ch * 0.5f, 3.2f, hv ? Color(255, 251, 113, 133) : Color(175, 115, 128, 148), 1.35f);
        }
        if (set.items.size() > 3) {
            wstring more = L"+" + to_wstring(set.items.size() - 3);
            drawText(more, L.extraX, L.pillY, L.extraW, L.pillH, 11.5f, Color(210, 148, 163, 184), true, StringAlignmentCenter, L"Consolas");
        }
        // Subtle compact keycap hint pill
        float hy = L.pillY + 12.f, hh = 24.f;
        rfill(L.hintX, hy, L.hintW, hh, 6.f, Color(16, 255, 255, 255));
        rstroke(L.hintX + 0.5f, hy + 0.5f, L.hintW - 1.f, hh - 1.f, 5.5f, Color(28, 255, 255, 255), 1.f);
        wstring htxt = pending ? L"捕获中…" : (key + L" 追加");
        drawText(htxt, L.hintX, hy, L.hintW, hh, 11.f, Color(215, 176, 187, 204), false, StringAlignmentCenter);
    }

    // 5. Right Primary Save Pill Button (True horizontal + vertical centering!)
    bool ok = !pending && !set.items.empty();
    Color saveBg = !ok ? Color(255, 26, 30, 40) : (hover == 3 ? Color(255, 255, 255, 255) : Color(246, 241, 245, 249));
    Color saveFg = !ok ? Color(255, 92, 102, 120) : Color(255, 15, 23, 42);
    rfill(L.saveX, L.saveY, L.saveW, L.saveH, 15.f, saveBg);
    wstring saveLbl = set.items.empty() ? L"保存" : (L"保存 (" + to_wstring(set.items.size()) + L")");
    drawText(saveLbl, L.saveX, L.saveY, L.saveW, L.saveH, 12.5f, saveFg, true, StringAlignmentCenter);

    // 6. Quiet Borderless Close Circle Button
    if (hover == 4) rfill(L.closeX, L.closeY, L.closeW, L.closeH, 14.f, Color(28, 255, 255, 255));
    drawCross(L.closeX + L.closeW * 0.5f, L.closeY + L.closeH * 0.5f, 4.3f, hover == 4 ? Color(255, 248, 250, 252) : Color(200, 140, 149, 166), 1.5f);

    if (offsetX != 0.f) g.ResetTransform();
}
} // namespace ribbon
