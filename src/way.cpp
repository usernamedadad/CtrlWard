#include "waydata.h"
#include "tracker.h"
#include "updater.h"
#include <atomic>
#include <future>
updater::Manager appUpdater;
HWND hub, panel, mapWin, mapPreview, wardPop, layer, tip, flash;
string pendingSelectUid, pendingAppendUid, editingUid;
struct PersistentHit { HWND hwnd; POINT pt; bool isTrue; int idx; bool matched; int member=-1; };
struct PendingCastEntry {
    uint64_t castId = 0;
    shared_future<wstring> url;
    uint64_t version = 0;
};
struct WinPageState {
    uint64_t version = 1;
    wstring lastTitle;
    wstring confirmedUrl;
    string activeTab;
    RECT docBox{};
    bool urlKnown = false;
    bool probeInFlight = false;
    uint64_t inflightVer = 0;
    bool recheckNeeded = false;
    bool nativePictures = false;
    ULONGLONG lastProbeMs = 0, lastSelectionMs = 0, lastExtTrackMs = 0;
    uint64_t pendingCast = 0;
    shared_future<wstring> pendingUrl;
    vector<PendingCastEntry> pendingCasts;
};
unordered_map<HWND, WinPageState> winStates;
// The worker snapshots array indices. Discard the snapshot after a book mutation.
uint64_t bookRevision = 0;
struct PersistentProbeResult {
    uint64_t revision = 0;
    HWND hwnd = nullptr;
    uint64_t ver = 0;
    wstring snapTitle;
    wstring url;
    bool urlKnown = false;
    bool isBrowser = false;
    string activeTab;
    vector<PersistentHit> hits;
};
wstring getWindowTitle(HWND h) {
    if (!h || !IsWindow(h)) return {};
    wchar_t buf[512]{}; GetWindowTextW(h, buf, 512);
    return buf;
}
void invalidateAllWindowStates() {
    for (auto& [_, st] : winStates) {
        st.version++;
        st.confirmedUrl.clear();
        st.activeTab.clear();
        st.urlKnown = false;
        st.lastProbeMs = 0;
        if (st.probeInFlight) st.recheckNeeded = true;
    }
}
void scheduleWindowProbe(HWND h, bool force);
void refreshPollTimer();
void syncContentTracker();
Ptr<ICoreWebView2Controller> controller;
Ptr<ICoreWebView2> web;
NOTIFYICONDATAW tray{sizeof(tray)};
const UINT finish = WM_APP + 11, iconMsg = WM_APP + 12;
bool busy = false, tpBusy = false, loading = false, paused = false;
int activeCasts = 0;
struct TpSelection {
    string active, next;
    bool canCancel=false;
    bool request(const string& uid){
        if(active.empty()){active=uid;canCancel=false;return true;}
        if(uid==active && !canCancel && next.empty())return false;
        next=uid==active?string{}:uid;
        tpwork::stop.store(true);
        return false;
    }
    string finish(){
        active.clear();canCancel=false;
        string value;value.swap(next);return value;
    }
} tpSelection;
void go(int);
inline void syncBusyState() { busy = tpBusy || (activeCasts > 0); }
#include "skin.h"
#include "targetbar.h"
HWND strip{};
TargetSet staged;
bool collecting = false, holding = false, escapeBound = false;
int stripHover = -1;
unsigned batch = 0;
ULONGLONG pressed = 0, wheelOpened = 0;
bool wheelHeld = false;
POINT pressedAt{};
HWND pressedWindow{};
void refreshStrip();
int generation = 0, editGroup = -1, hover = -1, action = 0;
POINT anchor{}, cursor{}, dragStart{};
RECT mapStart{};
bool dragging = false, moved = false;
POINT castOrigin{};
HWND castWindow{};
struct Pick { HWND h; POINT p; int mode; };
vector<int> recent;
#ifdef CTRLWARD_ISOLATED_FIXTURE
wstring message;
#endif
wstring tipText;
unsigned tipAccent = 0x34d399;
#ifdef CTRLWARD_ISOLATED_FIXTURE
function<void(HWND, Gdiplus::Bitmap&)> onPresentLayered;
#endif

// Shared per-pixel alpha layered window presenter with per-HWND reusable DIBSection cache
// (ZERO per-frame CreateDIBSection/DeleteObject kernel churn on wheel hover, minimap & previews!)
unordered_map<HWND, LayeredSurface> uiSurfaces;

template<class Fn>
void presentLayered(HWND h, int w, int ht, const POINT* pos, BYTE alpha, Fn&& draw) {
    if (!h || w <= 0 || ht <= 0) return;
    using namespace Gdiplus;
    auto& surf = uiSurfaces[h];
    if (!surf.ensure(w, ht)) return;
    {
        Bitmap surface(w, ht, w * 4, PixelFormat32bppPARGB, (BYTE*)surf.bits);
        Graphics g(&surface);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        draw(g);
#ifdef CTRLWARD_ISOLATED_FIXTURE
        if (onPresentLayered) onPresentLayered(h, surface);
#endif
    }
    POINT from{}; SIZE sz{w, ht};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA};
    auto dc = GetDC(nullptr);
    UpdateLayeredWindow(h, dc, const_cast<POINT*>(pos), &sz, surf.mem, &from, 0, &blend, ULW_ALPHA);
    ReleaseDC(nullptr, dc);
}

void send(J obj) {
    if (web) web->PostWebMessageAsJson(wide(obj.dump(-1, ' ', false, J::error_handler_t::replace)).c_str());
}

void drawTip() {
    using namespace Gdiplus;
    using castfx::rgb;
    POINT cur{}; GetCursorPos(&cur);
    MONITORINFO mi{sizeof(mi)};
    RECT work{};
    if (GetMonitorInfo(MonitorFromPoint(cur, MONITOR_DEFAULTTONEAREST), &mi)) work = mi.rcWork;
    else SystemParametersInfo(SPI_GETWORKAREA, 0, &work, 0);

    UINT dpi = dpiForPoint(cur);
    float sc = max(1.f, dpi / 96.f);

    // Measure text width so short toasts stay sleek & compact (Dynamic Island style)
    float textW = 160.f;
    {
        Bitmap tmp(1, 1, PixelFormat32bppPARGB);
        Graphics mg(&tmp);
        mg.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        Font f(L"Microsoft YaHei UI", 13.f, FontStyleBold, UnitPixel);
        StringFormat fmt; fmt.SetFormatFlags(StringFormatFlagsNoWrap);
        RectF bb{};
        mg.MeasureString(tipText.c_str(), -1, &f, PointF(0, 0), &fmt, &bb);
        textW = bb.Width;
    }
    constexpr float padX = 12.f, padTop = 6.f, padBot = 14.f, pillH = 38.f;
    float pillW = clamp(ceilf(textW) + 52.f, 118.f, 440.f);
    float logW = pillW + padX * 2.f;
    float logH = padTop + pillH + padBot;
    int w = int(ceilf(logW * sc));
    int h = int(ceilf(logH * sc));
    POINT pos{(work.left + work.right - w) / 2, work.bottom - h - int(42.f * sc)};

    presentLayered(tip, w, h, &pos, 255, [&](Graphics& g) {
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.ScaleTransform(sc, sc);
        // Multi-pass soft floating ambient shadow
        for (int s = 3; s >= 0; s--) {
            float ex = float(s) * 2.0f;
            float dy = 3.0f + float(s) * 1.9f;
            GraphicsPath sp; ribbon::roundRect(sp, padX - ex, padTop + dy - ex * 0.35f, pillW + ex * 2.f, pillH + ex * 0.85f, 19.f + ex);
            SolidBrush sb(Color(BYTE(26 - s * 5), 0, 0, 0));
            g.FillPath(&sb, &sp);
        }
        // Machined obsidian glass pill + neutral 1px specular rim
        GraphicsPath pill; ribbon::roundRect(pill, padX, padTop, pillW, pillH, 19.f);
        SolidBrush bg(Color(242, 13, 16, 22));
        g.FillPath(&bg, &pill);
        GraphicsPath rimP; ribbon::roundRect(rimP, padX + 0.5f, padTop + 0.5f, pillW - 1.f, pillH - 1.f, 18.5f);
        Pen border(Color(34, 255, 255, 255), 1.f);
        g.DrawPath(&border, &rimP);
        Pen topHi(Color(22, 255, 255, 255), 1.f);
        g.DrawLine(&topHi, padX + 19.f, padTop + 1.2f, padX + pillW - 19.f, padTop + 1.2f);
        // Left semantic status glow dot
        castfx::Canvas c{g};
        float cy = padTop + pillH * 0.5f;
        c.halo(padX + 19.f, cy, 9.5f, 9.5f, tipAccent, .46f);
        c.oval(padX + 19.f, cy, 3.8f, 3.8f, tipAccent, 1.f);
        Font f(L"Microsoft YaHei UI", 13.f, FontStyleBold, UnitPixel);
        SolidBrush fg(Color(246, 241, 245, 249));
        StringFormat fmt; fmt.SetFormatFlags(StringFormatFlagsNoWrap);
        fmt.SetLineAlignment(StringAlignmentCenter); fmt.SetTrimming(StringTrimmingEllipsisCharacter);
        g.DrawString(tipText.c_str(), -1, &f, RectF(padX + 32.f, padTop, pillW - 46.f, pillH), &fmt, &fg);
    });
    ShowWindow(tip, SW_SHOWNA);
}

void notifyUser(wstring s, bool toast = true, unsigned accent = 0x34d399) {
#ifdef CTRLWARD_ISOLATED_FIXTURE
    message = s;
#endif
    bool panelActive = panel && IsWindowVisible(panel) && !IsIconic(panel) && GetForegroundWindow() == panel;
    if (panelActive) {
        send({{"notice", u(s)}});
        return;
    }
    if (!toast) return;
    tipText = s;
    tipAccent = accent;
    drawTip();
    SetTimer(hub, 2, 2400, nullptr);
}

// A landing cue belongs to the viewport in which the target was confirmed.
HWND cueOwner{};
RECT cueWindow{};
ULONGLONG cueUntil{};
void dismissCue() {
    if (!cueOwner) return;
    cueOwner = nullptr;
    KillTimer(hub, 3);
    ShowWindow(flash, SW_HIDE);
}
bool cueInterrupted(USHORT flags, bool drag) {
    return drag || (flags & (RI_MOUSE_WHEEL | RI_MOUSE_HWHEEL | RI_MOUSE_LEFT_BUTTON_DOWN | RI_MOUSE_MIDDLE_BUTTON_DOWN));
}
void checkCue() {
    if (!cueOwner) return;
    RECT frame{};
    if (GetTickCount64() >= cueUntil || GetForegroundWindow() != cueOwner ||
        !GetWindowRect(cueOwner, &frame) || !EqualRect(&frame, &cueWindow)) {
        dismissCue(); return;
    }
    for (int key : {VK_NEXT,VK_PRIOR,VK_HOME,VK_END,VK_UP,VK_DOWN,VK_LEFT,VK_RIGHT,VK_SPACE,VK_TAB})
        if (GetAsyncKeyState(key) & 0x8000) { dismissCue(); break; }
}
void markRect(RECT r, int ms = 1800) {
    if (r.right <= r.left || r.bottom <= r.top) return;
    dismissCue();
    HWND owner = GetForegroundWindow();
    RECT visible{};
    if (!owner || !GetWindowRect(owner, &cueWindow) || !IntersectRect(&visible,&cueWindow,&r)) return;
    cueOwner = owner;
    cueUntil = GetTickCount64() + ms;
    int pad = 10;
    int w = (r.right - r.left) + pad * 2;
    int h = (r.bottom - r.top) + pad * 2;
    POINT pos{r.left - pad, r.top - pad};
    presentLayered(flash, w, h, &pos, 255, [&](Gdiplus::Graphics& g) {
        using namespace Gdiplus;
        GraphicsPath p; ribbon::roundRect(p, 5, 5, float(w - 10), float(h - 10), 8);
        SolidBrush fill(Color(34, 56, 189, 248));
        g.FillPath(&fill, &p);
        Pen glow(Color(95, 168, 85, 247), 5.f);
        g.DrawPath(&glow, &p);
        Pen edge(Color(235, 125, 211, 252), 2.f);
        g.DrawPath(&edge, &p);
    });
    ShowWindow(flash, SW_SHOWNA);
    if (!SetTimer(hub, 3, 32, nullptr)) dismissCue();
}

bool isOverlayWin(HWND h) {
    if (!h) return true;
    if (h == hub || h == mapWin || h == mapPreview || h == wardPop || h == layer || h == strip || h == tip || h == flash) return true;
    for (auto& s : fxPool) if (h == s.hwnd || h == s.hitHwnd) return true;
    return false;
}
bool isOwnWindow(HWND h) { return !h || h == panel || isOverlayWin(h); }
bool isDesktopWin(HWND h) {
    if (!h) return false;
    wchar_t cls[64]{}; GetClassNameW(h, cls, 64);
    return !wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") || !wcscmp(cls, L"SHELLDLL_DefView");
}
bool isTaskbarWin(HWND h) {
    if (!h) return false;
    wchar_t cls[64]{}; GetClassNameW(h, cls, 64);
    return !wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Shell_SecondaryTrayWnd");
}
void display();
void update() {
    recent.clear();
    for (int i = 0; i < (int)book.size() && recent.size() < 5; i++)
        if (!book[i].removed) recent.push_back(i);
    display();
    if (web) {
        J a = J::array();
        for (auto& w : book) a.push_back(encode(w, true));
        send({{"list", a}, {"settings", cfg}, {"customAssets", customSkinAssets()}, {"shotDirResolved", u(shotsDir().wstring())}});
    }
}
bool cfgDirtyWrite = false;
void flushPendingCfgWrite() {
    if (!cfgDirtyWrite) return;
    cfgDirtyWrite = false;
    if (hub) KillTimer(hub, 16);
    try { writeDB(); } catch (...) {}
}
// Extension samples apply only to the exact set of wards that was sent.
// Let UIA take over while the bridge fetches the new revision.
void advanceBookRevision() {
    ++bookRevision;
    for (auto& [_, state] : winStates) state.lastExtTrackMs = 0;
}


bool commit() {
    cfgDirtyWrite = false;
    if (hub) KillTimer(hub, 16);
    advanceBookRevision();
    try { writeDB(); update(); syncContentTracker(); return true; }
    catch (...) { hideArt(); invalidateAllWindowStates(); try { readDB(); update(); } catch (...) {} syncContentTracker(); notifyUser(L"存储失败，请检查磁盘和存档", true, 0xfb7185); return false; }
}

// Fast config-only persistence: never bumps bookRevision, never dumps megabytes of customAssets to WebView2,
// never redraws minimap or resets content_tracker unless actually affected!
void saveConfig(bool affectMinimap, bool affectTracker, bool deferDiskWrite = false) {
    if (affectMinimap) display();
    if (affectTracker) syncContentTracker();
    if (web) send({{"settingsOnly", cfg}});
    if (deferDiskWrite && hub && !testing) {
        cfgDirtyWrite = true;
        SetTimer(hub, 16, 220, nullptr);
    } else {
        cfgDirtyWrite = false;
        if (hub) KillTimer(hub, 16);
        try { writeDB(); } catch (...) { notifyUser(L"设置保存失败", true, 0xfb7185); }
    }
}
void onWardMoved(int wardIdx, int relX, int relY,int member) {
    if (wardIdx < 0 || wardIdx >= (int)book.size() || book[wardIdx].removed) return;
    auto& w = book[wardIdx];
    advanceBookRevision();
    w.relX = relX; w.relY = relY;
    if(member>=0 && member<int(w.items.size())){w.items[member].relX=relX;w.items[member].relY=relY;}
    try { writeDB(); } catch (...) {}
    syncContentTracker();
}
void onWardOffsetMoved(int wardIdx, int itemIdx, int offX, int offY, int refW, int refH, int relX, int relY) {
    if (wardIdx < 0 || wardIdx >= (int)book.size() || book[wardIdx].removed) return;
    auto& w = book[wardIdx];
    advanceBookRevision();
    w.relX = relX; w.relY = relY;
    if (w.kind == Group) {
        if (itemIdx >= 0 && itemIdx < (int)w.items.size()) {
            auto& m = w.items[itemIdx];
            m.anchorOffX = offX; m.anchorOffY = offY; m.anchorW = refW; m.anchorH = refH;
            m.relX = relX; m.relY = relY;
        }
    } else {
        w.anchorOffX = offX; w.anchorOffY = offY; w.anchorW = refW; w.anchorH = refH;
    }
    try { writeDB(); } catch (...) {}
    syncContentTracker();
}
void retire(int i);
void onWardRightCleared(int wardIdx) {
    if (wardIdx >= 0 && wardIdx < (int)book.size() && !book[wardIdx].removed) {
        book[wardIdx].removed = time(nullptr);
        for (auto& slot : fxPool)
            if (slot.active() && slot.savedWardIdx == wardIdx) slot.hide();
        invalidateAllWindowStates();
        if (commit()) notifyUser(L"已排眼  ·  7 天内可在回收站恢复", true, 0xfb7185);
    }
}
bool insertWard(Ward w, bool quiet = false, int stayOverride = -1) {
    if (!w.created) w.created = time(nullptr);
    if (w.kind != Group && !w.expires) w.expires = w.created + 3600 * cfg["hours"].get<int>();
    if (stayOverride >= 0) w.stay = (stayOverride != 0);
    else if (!w.stay) w.stay = (cfg.value("mode", 0) == 1);
    wstring kind[] = {L"网页", L"原文", L"视频", L"文件", L"目录", L"真眼", L"窗口"};
    auto tag = w.kind == AppWin && !w.appName.empty() ? w.appName : kind[min<int>(w.kind, 6)];
    if(w.picture)tag=w.picture.whole() && !w.anchorId.starts_with(L"img:")?L"评论":L"图片";
    auto msg = tag + L"  ·  " + label(w).substr(0, 26);
    bool isTrue = w.kind == Group;
    for (auto& s : fxPool) if (s.active() && s.savedWardIdx >= 0) s.savedWardIdx++;
    book.insert(book.begin(), move(w));
    if (!commit()) return false;
    refreshPollTimer();
    notifyUser(msg, !quiet, isTrue ? 0xfb7185 : 0x34d399);
    return true;
}

struct Result {
    vector<string> landedTabs;
    uint64_t tpRevision=0;
    wstring msg;
    Book added;
    RECT mark{};
    RECT anchorRect{};
    RECT docBox{};
    bool permanent = false;
    bool isTp = false;
    HWND target = nullptr;
    uint64_t targetVer = 0, castId = 0;
    wstring startUrl;
    vector<unsigned char> screenshot;
    wstring targetTitle;
    unsigned session = 0;
    unsigned accent = 0x34d399;
};
bool task(function<void(Result&)> fn, uint64_t castId = 0, HWND target = nullptr, bool isTp = false) {
    if (isTp) {
        if (tpBusy) { notifyUser(L"正在处理传送，请稍候"); return false; }
        tpwork::stop.store(false);
        tpBusy = true;
        SetTimer(hub,33,2200,nullptr);
    } else {
        if (tpBusy || activeCasts >= 6) { notifyUser(L"正在处理，请稍候"); return false; }
        // A moving hitbox can cross the capture point while Chromium refreshes.
        if (++activeCasts == 1) for(auto& slot:fxPool)slot.hideHit();
    }
    syncBusyState(); refreshStrip();
    thread([fn, castId, target, isTp] {
        auto out = new Result;
        out->castId = castId; out->target = target; out->isTp = isTp;
        tpwork::active=isTp;
        try { if (!startAX()) throw 1; fn(*out); }
        catch (const wstring& s) { out->msg = s; out->added.clear(); out->accent = 0xfb7185; }
        catch (...) { out->msg = L"未完成，请重试"; out->added.clear(); out->accent = 0xfb7185; }
        ax.Reset(); winrt::uninit_apartment();
        if (!PostMessage(hub, finish, 0, (LPARAM)out)) delete out;
    }).detach();
    return true;
}
// Start reading the page at key-down, even if a long-press or a wheel choice
// defers submission. Never run UI Automation on the window thread.
struct CastOrigin {
    HWND window = nullptr;
    wstring title;
    uint64_t version = 0;
    shared_future<wstring> url;
};
CastOrigin pressedOrigin, wheelOrigin;

CastOrigin rememberOrigin(HWND h) {
    if (!h || !IsWindow(h)) return {};
    auto title = getWindowTitle(h);
    auto& st = winStates[h];
    if (!st.lastTitle.empty() && st.lastTitle != title) {
        ++st.version; st.confirmedUrl.clear(); st.activeTab.clear(); st.urlKnown = false;
        hideWindowSavedWards(h);
    }
    st.lastTitle = title;
    CastOrigin o{h, title, st.version};
    bool edge = false;
    if (browser(h, edge)) {
        promise<wstring> ready;
        o.url = ready.get_future().share();
        thread([h, ready=move(ready)]() mutable {
            wstring url;
            try {
                if (startAX()) {
                    Document d;
                    if (d.read(h, false) || d.read(h, false)) url = d.url;
                }
            } catch (...) {}
            ax.Reset(); winrt::uninit_apartment();
            ready.set_value(move(url));
        }).detach();
    }
    return o;
}

bool currentCapture(const Result& out) {
    auto it = winStates.find(out.target);
    if (it == winStates.end() || !IsWindow(out.target) ||
        it->second.version != out.targetVer || getWindowTitle(out.target) != out.targetTitle)
        return false;
    auto& page = out.added.front().pageUrl;
    return page.empty() ? out.startUrl.empty() : !out.startUrl.empty() &&
        normalizePageUrl(page) == normalizePageUrl(out.startUrl);
}

vector<uint64_t> pendingCastsForUrl(const WinPageState& st, const wstring& url, uint64_t extraKeep = 0) {
    vector<uint64_t> keep;
    if (extraKeep) keep.push_back(extraKeep);
    auto norm = normalizePageUrl(url);
    auto checkOne = [&](uint64_t cid, const shared_future<wstring>& fut) {
        if (!cid || !fut.valid()) return;
        if (fut.wait_for(chrono::milliseconds(0)) == future_status::ready) {
            auto u0 = fut.get();
            if (!u0.empty() && normalizePageUrl(u0) == norm) keep.push_back(cid);
        }
    };
    checkOne(st.pendingCast, st.pendingUrl);
    for (auto& pc : st.pendingCasts) checkOne(pc.castId, pc.url);
    return keep;
}

// Advance the page fence once. Carry only requests started on this generation
// whose own first URL is the newly confirmed document, never old A->B->A work.
void advancePage(WinPageState& st, const vector<uint64_t>& keep) {
    const auto old=st.version++;
    st.lastExtTrackMs=0;
    for(auto& pc:st.pendingCasts)
        if(pc.version==old && find(keep.begin(),keep.end(),pc.castId)!=keep.end())
            pc.version=st.version;
}
void complete(Result& out) {
    auto state = winStates.find(out.target);
    if (state != winStates.end()) {
        if (state->second.pendingCast == out.castId) {
            state->second.pendingCast = 0; state->second.pendingUrl = {};
        }
        for(auto& pc:state->second.pendingCasts)
            if(pc.castId==out.castId && pc.version) out.targetVer=pc.version;
        erase_if(state->second.pendingCasts, [&](const PendingCastEntry& e) { return e.castId == out.castId; });
    }
    if(out.isTp){
        KillTimer(hub,33);
        tpBusy=false;
        auto uid=tpSelection.active;
        auto next=tpSelection.finish();
        if(tpwork::stop.exchange(false)){
            syncBusyState();refreshStrip();
            int ix=next.empty()?-1:wardIndex(next);
            if(ix>=0 && !book[ix].removed)go(ix);
            else notifyUser(L"已取消传送");
            return;
        }
        int ix=wardIndex(uid);
        if(ix>=0 && !book[ix].removed && out.tpRevision==bookRevision){
            auto& w=book[ix];bool changed=false;
            for(size_t i=0;i<out.landedTabs.size();++i){
                if(out.landedTabs[i].empty() || (w.kind==Group && i>=w.items.size()))continue;
                auto& member=w.kind==Group?w.items[i]:w;
                if(member.tabKey==out.landedTabs[i])continue;
                // Only the live tab binding changes. Preserve the saved quote and offsets.
                member.tabKey=out.landedTabs[i];changed=true;
            }
            if(changed){advanceBookRevision();saveConfig(false,true,true);}
        }
    }
    else if (activeCasts > 0) --activeCasts;
    syncBusyState(); refreshStrip();
    if (out.session && (!collecting || batch != out.session)) {
        finishCast(out.castId, false);
        return;
    }
    if (!out.added.empty() && !currentCapture(out)) {
        out.added.clear();
        out.msg = L"页面已切换，未保存，请在原页重试";
        out.accent = 0xfb7185;
    }
    if (!out.added.empty()) {
        auto& w = out.added.front();
        if (!w.pageUrl.empty()) {
            auto& st = winStates.at(out.target);
            bool switched = st.urlKnown && normalizePageUrl(st.confirmedUrl) != normalizePageUrl(w.pageUrl);
            if (switched) {
                // The first result for B can arrive before the polling result for A; preserve all casts on B!
                auto keep = pendingCastsForUrl(st, w.pageUrl, out.castId);
                hideWindowSavedWards(out.target, true, keep);
                advancePage(st,keep);
            }
            st.lastTitle = out.targetTitle;
            st.activeTab = w.tabKey;
            st.confirmedUrl = w.pageUrl;
            st.urlKnown = true;
            if (out.docBox.right > out.docBox.left && out.docBox.bottom > out.docBox.top) st.docBox = out.docBox;
        }
        // Reject stale captures before writing any screenshot or record.
        if (!out.screenshot.empty()) w.shot = saveShotPngBytes(out.screenshot, w.name);
        auto shot = w.shot;
        Ward anchorCopy = w;
        if (out.session) {
            confirmed = staged.add(move(w));
            if (!confirmed) notifyUser(L"此目标已在真眼中", true, 0xfb7185);
            refreshStrip();
        } else {
            bool stayDefault = (cfg.value("mode", 0) == 1);
            confirmed = out.permanent ? insertWard(group(move(out.added)), true, stayDefault ? 1 : 0) : insertWard(move(w), true, stayDefault ? 1 : 0);
        }
        if (!confirmed && !shot.empty()) removeShotFile(shot);
        int itemIdx = (out.permanent && !out.session) ? 0 : -1;
        finishCast(out.castId, confirmed, out.session ? -1 : 0, itemIdx,
                   (confirmed && !out.session && anchorCopy.hasContentAnchor) ? &anchorCopy : nullptr,
                   (confirmed && !out.session && anchorCopy.hasContentAnchor) ? &out.anchorRect : nullptr);
        if (confirmed && !out.session && anchorCopy.hasContentAnchor) {
            syncContentTracker();
            content_tracker::boost(800);
        }
    } else finishCast(out.castId, false);
    if (!out.msg.empty()) notifyUser(out.msg, true, out.accent);
    if (out.isTp) markRect(out.mark);
    refreshPollTimer();
}

void plant(Pick t, bool permanent, CastOrigin origin = {}) {
    if (tpBusy || activeCasts >= 6) { notifyUser(L"正在处理，请稍候"); return; }
    if (!t.h || isOwnWindow(t.h)) {
        notifyUser(L"请将鼠标移到目标窗口上", true, 0xfb7185); return;
    }
    if (isDesktopWin(t.h) || isTaskbarWin(t.h)) {
        notifyUser(L"桌面空白处无窗口可记录  ·  开启「纯特效模式」可随处插眼", true, 0xf59e0b); return;
    }
    shared_ptr<promise<wstring>> inlineOriginProm;
    if (!origin.window) {
        auto title = getWindowTitle(t.h);
        auto& st = winStates[t.h];
        if (!st.lastTitle.empty() && st.lastTitle != title) {
            ++st.version; st.confirmedUrl.clear(); st.activeTab.clear(); st.urlKnown = false;
            hideWindowSavedWards(t.h);
        }
        st.lastTitle = title;
        origin = {t.h, title, st.version};
        bool edge = false;
        if (browser(t.h, edge)) {
            inlineOriginProm = make_shared<promise<wstring>>();
            origin.url = inlineOriginProm->get_future().share();
        }
    }
    if (origin.window != t.h || !winStates.count(t.h) ||
        winStates.at(t.h).version != origin.version || getWindowTitle(t.h) != origin.title) {
        if (inlineOriginProm) inlineOriginProm->set_value(L"");
        notifyUser(L"页面已切换，未保存，请在原页重试", true, 0xfb7185);
        return;
    }
    auto session = collecting ? batch : 0;
    long long castCreatedAt = time(nullptr);
    auto rawCap = cfg.value("capture", true) ? make_shared<RawCapture>(grabPixels(t.h, t.p)) : shared_ptr<RawCapture>{};
    auto castId = showArt(permanent, t.h, t.p, false, -1, origin.version, origin.url.valid());
    if (!castId) castId=++nextCastId;
    if (origin.url.valid()) {
        auto& st = winStates.at(t.h);
        st.pendingCast = castId;
        st.pendingUrl = origin.url;
        st.pendingCasts.push_back({castId, origin.url, origin.version});
    }
    castSound(permanent);
    refreshPollTimer();
    bool started = task([=](Result& out) {
        content_tracker::CaptureScope captureScope;
        bool promSettled = false;
        struct PromGuard {
            shared_ptr<promise<wstring>> p; bool& done;
            ~PromGuard() { if (p && !done) { try { p->set_value(L""); } catch (...) {} } }
        } promGuard{inlineOriginProm, promSettled};
        out.permanent = permanent; out.session = session; out.target = t.h;
        out.targetVer = origin.version; out.targetTitle = origin.title; out.castId = castId;
        auto h = t.h; auto p = t.p;
        auto topAtP = realWindowAtPoint(p, false);
        if (!IsWindow(h) || (topAtP != h && !isOverlayWin(topAtP))) throw wstring(L"目标窗口发生变化，请重新选择");
        Document inlineDoc;
        Document* preDoc = nullptr;
        bool allowLocalFallback = false;
        if (inlineOriginProm) {
            if (inlineDoc.read(h, false) || inlineDoc.read(h, true)) {
                out.startUrl = inlineDoc.url;
                preDoc = &inlineDoc;
            }
            inlineOriginProm->set_value(out.startUrl);
            promSettled = true;
            if (out.startUrl.empty()) {
                wstring raw = Document::readRawUrl(h);
                if (isBrowserInternalOrLocalUrl(raw)) {
                    if (t.mode == 2) throw wstring(L"当前页面不支持视频进度");
                    allowLocalFallback = true;
                } else {
                    throw wstring(L"无法确认起始页面，请等待加载后重试");
                }
            }
        } else if (origin.url.valid()) {
            if (origin.url.wait_for(chrono::milliseconds(2500)) != future_status::ready)
                throw wstring(L"读取原页面超时，请重试");
            out.startUrl = origin.url.get();
            if (out.startUrl.empty()) {
                wstring raw = Document::readRawUrl(h);
                if (isBrowserInternalOrLocalUrl(raw)) {
                    if (t.mode == 2) throw wstring(L"当前页面不支持视频进度");
                    allowLocalFallback = true;
                } else {
                    throw wstring(L"无法确认起始页面，请等待加载后重试");
                }
            }
        }
        if (getWindowTitle(h) != origin.title) throw wstring(L"页面已切换，未能确认原页面");
        Ward w = capture(h, p, t.mode == 2, t.mode == 3, preDoc);
        if (w.hasContentAnchor) {
            out.anchorRect = {p.x - w.anchorOffX, p.y - w.anchorOffY,
                              p.x - w.anchorOffX + max(1, w.anchorW), p.y - w.anchorOffY + max(1, w.anchorH)};
        }
        if (origin.url.valid() && !allowLocalFallback) {
            Document current;
            if ((!current.read(h, false) && !current.read(h, false)) || normalizePageUrl(current.url) != normalizePageUrl(out.startUrl)
                || normalizePageUrl(w.pageUrl) != normalizePageUrl(out.startUrl))
                throw wstring(L"页面已切换，未能确认原页面");
            out.docBox = current.box;
        } else if (allowLocalFallback && getWindowTitle(h) != origin.title) {
            throw wstring(L"页面已切换，未能确认原页面");
        }
        if (rawCap && !rawCap->bgra.empty()) out.screenshot = encodeCapturePngBytes(*rawCap);
        w.created = castCreatedAt;
        if (w.layout.right <= w.layout.left) GetWindowRect(h, &w.layout);
        if (w.relX < 0) w.relX = max(0, int(p.x - w.layout.left));
        if (w.relY < 0) w.relY = max(0, int(p.y - w.layout.top));
        out.added.push_back(move(w));
    }, castId, t.h, false);
    if (!started) {
        if (inlineOriginProm) inlineOriginProm->set_value(L"");
        finishCast(castId, false);
    }
}
void restoreLayout(const Ward& w) {
    auto r = w.layout;
    if (r.right - r.left < 200 || !MonitorFromRect(&r, MONITOR_DEFAULTTONULL)) return;
    HWND h = nullptr;
    if (w.kind == File || w.kind == Folder) {
        auto path = w.kind == File ? fs::path(w.url).parent_path().wstring() : w.url;
        for (auto target : topWindows()) {
            wchar_t cls[64]{}; GetClassName(target, cls, 64);
            if (!wcscmp(cls, L"CabinetWClass") && explorerPath(target, false) == path) { h = target; break; }
        }
    } else if (w.kind == AppWin) {
        bool exact = false;
        h = findAppWindow(w, exact);
        if (!exact) return;
    } else { Document d; h = findWeb(w, d); }
    if (h) {
        if (w.maximized) ShowWindow(h, SW_MAXIMIZE);
        else if (!IsZoomed(h)) SetWindowPos(h, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE | SWP_NOZORDER);
    }
}
static bool suggestSnapshot(const wstring& error) {
    return error == L"未找到原评论" || error == L"没找到原文" || error == L"没找到原评论" ||
           error == L"有重复原文，无法确认落点" || error == L"已找到原文，未能滚动到可见位置";
}
void go(int i) {
    if(i<0 || i>=int(book.size()) || book[i].removed)return;
    dismissCue();
    if(!tpSelection.request(book[i].uid))return;
    auto w = book[i];
    auto revision=bookRevision;
    bool cast = cfg.value("cast", true), layout = cfg.value("layout", true);
    POINT cur{}; GetCursorPos(&cur);
    ULONGLONG startMs = GetTickCount64();
    if (cast) {
        showTeleportFX(cur);
        notifyUser(L"TP 传送引导  ·  " + w.name.substr(0, 20), true, 0xa855f7);
    }
    task([=](Result& out) {
        out.accent = 0x38bdf8;
        out.tpRevision=revision;
        out.landedTabs.resize(w.kind==Group?w.items.size():1);
        // Parallel TP preparation: use the 560ms channel time to discover targets (read-only),
        // then re-verify right before activating, scrolling, or seeking!
        if (w.kind != Group) {
            PreparedTarget prep = prepareTeleport(w);
            if (cast) {
                ULONGLONG elapsed = GetTickCount64() - startMs;
                if (elapsed < 560 && !tpwork::wait(DWORD(560 - elapsed)))return;
            }
            if(tpwork::cancelled())return;
            auto error = teleport(w, out.mark, &prep,&out.landedTabs[0]);
            if(tpwork::cancelled())return;
            if(suggestSnapshot(error) && !w.shot.empty() && !loadShotData(w.shot).empty())error+=L"，可在工作台查看截图";
            out.msg = error.empty() ? L"已传送到位  ·  " + label(w).substr(0, 24) : error;
            if (!error.empty()) { out.mark = {}; out.accent = 0xfb7185; }
            return;
        }
        vector<PreparedTarget> preps;
        preps.reserve(w.items.size());
        for (auto& item : w.items) {if(tpwork::cancelled())return; preps.push_back(prepareTeleport(item));}
        if (cast) {
            ULONGLONG elapsed = GetTickCount64() - startMs;
            if (elapsed < 560 && !tpwork::wait(DWORD(560 - elapsed)))return;
        }
        int count = 0; wstring failure;
        for (size_t idx = 0; idx < w.items.size(); idx++) {
            auto& item = w.items[idx];
            if(tpwork::cancelled())return;
            RECT mark{}; auto err = teleport(item, mark, &preps[idx],&out.landedTabs[idx]);
            if(tpwork::cancelled())return;
            if (err.empty()) {
                count++; if (layout && (item.kind==AppWin || item.kind==File || item.kind==Folder)) restoreLayout(item);
                if (w.items.size() == 1) out.mark = mark;
            } else if (failure.empty()) {
                failure=err;
                if(suggestSnapshot(err) && ((!item.shot.empty() && !loadShotData(item.shot).empty()) ||
                   (!w.shot.empty() && !loadShotData(w.shot).empty())))failure+=L"，可在工作台查看截图";
            }
        }
        if (w.items.size() == 1) {
            out.msg = count == 1
                ? (L"已传送到位  ·  " + label(w.items[0]).substr(0, 24))
                : (failure.empty() ? L"未能定位真眼目标" : failure);
            out.accent = count == 1 ? 0x38bdf8 : 0xfb7185;
        } else {
            out.msg = L"真眼场景已还原  " + to_wstring(count) + L" / " + to_wstring(w.items.size()) + (failure.empty() ? L"" : (L"  ·  " + failure));
            out.accent = (count == (int)w.items.size()) ? 0x38bdf8 : (count > 0 ? 0xf59e0b : 0xfb7185);
        }
    }, 0, nullptr, true);
}
void hideSlotsForWard(int idx) {
    for (auto& s : fxPool) if (s.active() && !s.pureVfx && s.savedWardIdx == idx) s.hide();
}
void onBookIndexErased(int removedIdx) {
    for (auto& s : fxPool) {
        if (!s.active() || s.pureVfx || s.savedWardIdx < 0) continue;
        if (s.savedWardIdx == removedIdx) s.hide();
        else if (s.savedWardIdx > removedIdx) s.savedWardIdx--;
    }
}
void retire(int i) {
    auto& w = book.at(i);
    bool isTrue = (w.kind == Group);
    w.removed = time(nullptr);
    vector<int> toKill;
    for (int k = 0; k < FX_SLOTS; k++) {
        auto& s = fxPool[k];
        if (!s.active() || s.pureVfx || s.savedWardIdx < 0) continue;
        if (s.savedWardIdx == i) {
            if (IsWindowVisible(s.hwnd) && (s.kind == 0 || s.kind == 1)) {
                s.savedWardIdx = -1;
                toKill.push_back(k);
            } else {
                s.hide();
            }
        }
        // Trash preserves book indices. Only onBookIndexErased shifts later slots.
    }
    if (commit()) {
        invalidateAllWindowStates();
        int killed = 0;
        for (int k : toKill) {
            if (killWardSlot(k, killed == 0)) killed++;
        }
        if (killed == 0) {
            POINT cur{}; GetCursorPos(&cur);
            showClearFX(cur, isTrue);
        }
        notifyUser(L"已排眼  ·  7 天内可在回收站恢复", true, 0xfb7185);
    }
}
void toggle();
void wheel();
void selectMode(int edit = -1);
void shortcuts() {
    for (int i = 0; i < 7; i++) UnregisterHotKey(hub, i + 1);
    if (paused || testing) return;
    for (int i = 0; i < 6; i++) {
        int k = cfg.at("keys").at(i);
        int m = (cfg.contains("mods") && cfg["mods"].is_array() && i < (int)cfg["mods"].size()) ? cfg["mods"][i].get<int>() : 0;
        UINT modFlag = (m == 2) ? 0u : (m == 1 ? (MOD_CONTROL | MOD_ALT) : MOD_ALT);
        wstring pfx = (m == 2) ? L"" : (m == 1 ? L"Ctrl + Alt + " : L"Alt + ");
        if (!RegisterHotKey(hub, i + 1, MOD_NOREPEAT | modFlag, k))
            notifyUser(wstring(L"快捷键已被占用  ") + pfx + wchar_t(k), true, 0xfb7185);
    }
}
void chooseFile(bool folder) {
    if (folder) {
        Ptr<IFileOpenDialog> dlg;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return;
        dlg->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        Ptr<IShellItem> item; PWSTR p = nullptr;
        if (SUCCEEDED(dlg->Show(panel)) && SUCCEEDED(dlg->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
            wstring path = p; CoTaskMemFree(p); insertWard(local(path));
        }
    } else {
        wchar_t buf[32768]{}; OPENFILENAME of{sizeof(of)};
        of.hwndOwner = panel; of.lpstrFile = buf; of.nMaxFile = 32768;
        of.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileName(&of)) insertWard(local(buf));
    }
}

void chooseShotDir() {
    Ptr<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return;
    dlg->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    dlg->SetTitle(L"选择 CtrlWard 现场截图保存目录");
    Ptr<IShellItem> item; PWSTR p = nullptr;
    if (SUCCEEDED(dlg->Show(panel)) && SUCCEEDED(dlg->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
        wstring path = p; CoTaskMemFree(p);
        if (!PathIsUNC(path.c_str())) {
            cfg["shotDir"] = u(path);
            commit();
            notifyUser(L"截图目录已更新", true, 0x34d399);
        }
    }
}

void pollVisibleWindows();
void setWardStay(int wardIdx, bool stayOn, bool showToast = false) {
    if (wardIdx < 0 || wardIdx >= (int)book.size() || book[wardIdx].removed) return;
    if (book[wardIdx].stay == stayOn) return;
    book[wardIdx].stay = stayOn;
    if (!stayOn) {
        for (auto& s : fxPool) {
            if (s.active() && s.persistent && !s.pureVfx && s.savedWardIdx == wardIdx) s.hide();
        }
    }
    if (commit()) {
        refreshPollTimer();
        if (stayOn) {
            pollVisibleWindows();
            content_tracker::boost(800);
        } else if (showToast) {
            notifyUser(L"已从桌面隐藏  ·  可在工作台重新开启常驻", true, 0x38bdf8);
        }
    }
}

void openWardDetail(int wardIdx) {
    if (wardIdx < 0 || wardIdx >= (int)book.size()) return;
    if (web && panel) {
        ShowWindow(panel, SW_RESTORE);
        SetForegroundWindow(panel);
        send({{"selectWard", wardIdx}});
    } else {
        pendingSelectUid = book[wardIdx].uid;
        if (!panel || !IsWindowVisible(panel) || IsIconic(panel)) toggle();
    }
}

// =========================================================================
// Minimal Native Dark-Glass Desktop Ward Action Popover (Left-Click Menu)
//   - Saved persistent ward: [ 隐藏 ] | [ 详情 ] | [ 排眼 ]
//   - Pure-VFX persistent ward: [ 排眼 ]
// =========================================================================
int wardPopSlot = -1, wardPopWardIdx = -1, wardPopHover = -1, wardPopW = 0, wardPopH = 0;
string wardPopUid;
bool wardPopPureVfx = false;
POINT wardPopAnchor{};

void closeWardPop() {
    wardPopUid.clear();
    wardPopSlot = -1; wardPopWardIdx = -1; wardPopHover = -1; wardPopPureVfx = false;
    if (wardPop && IsWindowVisible(wardPop)) ShowWindow(wardPop, SW_HIDE);
}

int wardPopBtnCount() { return wardPopPureVfx ? 1 : 3; }

int hitWardPop(int x, int y) {
    if (wardPopW <= 0 || wardPopH <= 0 || y < 3 || y > wardPopH - 3 || x < 4 || x > wardPopW - 4) return -1;
    int n = wardPopBtnCount();
    int bw = max(1, (wardPopW - 8) / n);
    return clamp((x - 4) / bw, 0, n - 1);
}

void renderWardPop(const POINT* pos = nullptr) {
    if (!wardPop || wardPopW <= 0 || wardPopH <= 0) return;
    int n = wardPopBtnCount();
    UINT dpi = dpiForPoint(pos ? *pos : wardPopAnchor);
    float sc = dpi / 96.f;
    presentLayered(wardPop, wardPopW, wardPopH, pos, 250, [&](Gdiplus::Graphics& g) {
        using namespace Gdiplus;
        using castfx::rgb;
        float w = float(wardPopW), h = float(wardPopH);
        GraphicsPath pill; ribbon::roundRect(pill, 1.5f, 1.5f, w - 3.f, h - 3.f, 10.f * sc);
        SolidBrush bg(Color(244, 13, 17, 24));
        g.FillPath(&bg, &pill);
        Pen rim(Color(44, 255, 255, 255), 1.15f);
        g.DrawPath(&rim, &pill);

        const wchar_t* labelsSaved[3] = {L"隐藏", L"详情", L"排眼"};
        const wchar_t* labelsVfx[1] = {L"排眼"};
        const wchar_t** labels = wardPopPureVfx ? labelsVfx : labelsSaved;
        float pad = 4.f * sc;
        float bw = (w - pad * 2.f) / float(n);
        Font f(L"Microsoft YaHei UI", 12.5f * sc, FontStyleBold, UnitPixel);
        StringFormat fmt; fmt.SetAlignment(StringAlignmentCenter); fmt.SetLineAlignment(StringAlignmentCenter);
        for (int i = 0; i < n; i++) {
            float bx = pad + i * bw;
            bool danger = (i == n - 1);
            if (wardPopHover == i) {
                GraphicsPath hp; ribbon::roundRect(hp, bx + 1.5f, pad, bw - 3.f, h - pad * 2.f, 7.f * sc);
                SolidBrush hb(danger ? rgb(0xfb7185, .20f) : Color(28, 255, 255, 255));
                g.FillPath(&hb, &hp);
            }
            if (i > 0) {
                Pen sep(Color(26, 255, 255, 255), 1.f);
                g.DrawLine(&sep, bx, 9.f * sc, bx, h - 9.f * sc);
            }
            SolidBrush tb(danger ? rgb(0xfb7185, 1.f) : (wardPopHover == i ? Color(255, 255, 255, 255) : Color(235, 226, 232, 240)));
            g.DrawString(labels[i], -1, &f, RectF(bx, 0.f, bw, h), &fmt, &tb);
        }
    });
}

void onWardClicked(int slotIdx) {
    if (!wardPop || slotIdx < 0 || slotIdx >= FX_SLOTS) return;
    auto& s = fxPool[slotIdx];
    if (!s.active() || !s.persistent) return;
    bool pure = s.pureVfx || s.savedWardIdx < 0 || s.savedWardIdx >= (int)book.size() || book[s.savedWardIdx].removed;
    wardPopSlot = slotIdx;
    wardPopWardIdx = pure ? -1 : s.savedWardIdx;
    wardPopUid = pure ? string{} : book[s.savedWardIdx].uid;
    wardPopPureVfx = pure;
    wardPopHover = -1;
    wardPopAnchor = s.center;
    UINT dpi = dpiForPoint(s.center);
    wardPopW = MulDiv(pure ? 74 : 186, dpi, 96);
    wardPopH = MulDiv(36, dpi, 96);

    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfo(MonitorFromPoint(s.center, MONITOR_DEFAULTTONEAREST), &mi);
    RECT work = mi.rcWork;
    float sc = s.w / 320.f;
    int px = clamp(int(s.center.x - wardPopW / 2), int(work.left + 8), max(int(work.left + 8), int(work.right - wardPopW - 8)));
    int py = int(s.center.y - int(116.f * sc + .5f) - wardPopH);
    if (py < work.top + 8) py = min(int(work.bottom - wardPopH - 8), int(s.center.y + int(22.f * sc + .5f)));
    POINT pos{px, py};
    renderWardPop(&pos);
    ShowWindow(wardPop, SW_SHOW);
    SetForegroundWindow(wardPop);
}

LRESULT handleWardPopMsg(HWND h, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_ACTIVATE && LOWORD(a) == WA_INACTIVE) { closeWardPop(); return 0; }
    if (m == WM_KEYDOWN && a == VK_ESCAPE) { closeWardPop(); return 0; }
    if (m == WM_SETCURSOR) {
        POINT cp{}; GetCursorPos(&cp); ScreenToClient(h, &cp);
        SetCursor(LoadCursor(nullptr, hitWardPop(cp.x, cp.y) >= 0 ? IDC_HAND : IDC_ARROW));
        return TRUE;
    }
    if (m == WM_MOUSELEAVE) {
        if (wardPopHover != -1) { wardPopHover = -1; renderWardPop(); }
        return 0;
    }
    if (m == WM_MOUSEMOVE) {
        POINT pt{(short)LOWORD(b), (short)HIWORD(b)};
        int k = hitWardPop(pt.x, pt.y);
        if (k != wardPopHover) { wardPopHover = k; renderWardPop(); }
        TRACKMOUSEEVENT te{sizeof(te), TME_LEAVE, h, 0}; TrackMouseEvent(&te);
        return 0;
    }
    if (m == WM_LBUTTONUP) {
        POINT pt{(short)LOWORD(b), (short)HIWORD(b)};
        int k = hitWardPop(pt.x, pt.y);
        int slotIdx = wardPopSlot, wIdx = wardIndex(wardPopUid);
        bool pure = wardPopPureVfx;
        POINT c = wardPopAnchor;
        closeWardPop();
        if(k<0 || slotIdx<0 || slotIdx>=FX_SLOTS) return 0;
        const auto& slot=fxPool[slotIdx];
        if(!slot.active() || !slot.persistent) return 0;
        bool slotPure = slot.pureVfx || slot.savedWardIdx < 0 || slot.savedWardIdx >= (int)book.size() || book[slot.savedWardIdx].removed;
        if(pure ? !slotPure : (wIdx<0 || book[wIdx].removed || slot.savedWardIdx!=wIdx))return 0;
        if (pure) {
            bool hasSlot = (slotIdx >= 0 && slotIdx < FX_SLOTS && fxPool[slotIdx].active());
            bool isRed = hasSlot && (fxPool[slotIdx].kind == 1);
            if (hasSlot) {
                c = fxPool[slotIdx].center;
                if (!killWardSlot(slotIdx, true)) {
                    fxPool[slotIdx].hide();
                    spawnPoolFX(4, c, true, nullptr, false, isRed);
                }
            } else {
                spawnPoolFX(4, c, true, nullptr, false, isRed);
            }
        } else if (k == 0) {
            // 隐藏：仅关闭此眼位的桌面常驻，保留记录
            setWardStay(wIdx, false, true);
        } else if (k == 1) {
            // 详情：打开工作台并定位该眼位
            openWardDetail(wIdx);
        } else if (k == 2) {
            // 排眼：先落盘移入回收站，再原位 60FPS 播放守卫原版死亡动画 + 黄/紫排眼特效，避免落盘卡掉开头帧
            bool hasSlot = (slotIdx >= 0 && slotIdx < FX_SLOTS && fxPool[slotIdx].active());
            bool isRed = hasSlot ? (fxPool[slotIdx].kind == 1) : (wIdx >= 0 && wIdx < (int)book.size() && book[wIdx].kind == Group);
            if (hasSlot) {
                c = fxPool[slotIdx].center;
                if (wIdx >= 0) fxPool[slotIdx].savedWardIdx = -1;
            }
            if (wIdx >= 0) onWardRightCleared(wIdx);
            if (hasSlot) {
                if (!killWardSlot(slotIdx, true)) {
                    fxPool[slotIdx].hide();
                    spawnPoolFX(4, c, true, nullptr, false, isRed);
                }
            } else {
                spawnPoolFX(4, c, true, nullptr, false, isRed);
            }
        }
        return 0;
    }
    return DefWindowProc(h, m, a, b);
}

void applyPanelTheme(bool dark);
void command(J req) {
    string op = req.at("op"); int i = req.value("i", -1);
    if(req.contains("uid")) {
        i=wardIndex(req.at("uid").get<string>());
        if(i<0){update();return;}
    }
    if(req.contains("uids")){
        req["ids"]=J::array();
        for(const auto& uid:req.at("uids")){
            int index=wardIndex(uid.get<string>());
            if(index<0){update();return;}
            req["ids"].push_back(index);
        }
    }
    if (op == "ready") {
        send({{"assets", assets::webAssets()}});
        update();
        send({{"updateState", appUpdater.stateJson()}});
        if (panel) send({{"winState", {{"maximized", (bool)IsZoomed(panel)}, {"active", GetForegroundWindow() == panel}}}});
        if (int pendingSelectWard=wardIndex(pendingSelectUid); pendingSelectWard>=0) {
            send({{"selectWard", pendingSelectWard}});
            pendingSelectUid.clear();
        }
        return;
    }
    if (op == "checkUpdate") { KillTimer(hub, 12); appUpdater.checkNow(false); return; }
    if (op == "installUpdate") { KillTimer(hub, 12); appUpdater.startInstall(binary()); return; }
    if (op == "openReleases") {
        auto url = wide(appUpdater.releaseUrl());
        if (updater::isAllowedUpdateUrl(url)) ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    if (op == "winMin") { if (panel) ShowWindow(panel, SW_MINIMIZE); return; }
    if (op == "winToggleMax") { if (panel) ShowWindow(panel, IsZoomed(panel) ? SW_RESTORE : SW_MAXIMIZE); return; }
    if (op == "winClose") { if (panel) PostMessage(panel, WM_CLOSE, 0, 0); return; }
    if (op == "winDrag") { if (panel) PostMessage(panel, WM_APP + 50, HTCAPTION, 0); return; }
    if (op == "winResize") {
        if (!panel || IsZoomed(panel)) return;
        string edge = req.value("edge", "top");
        WPARAM ht = edge == "topleft" ? HTTOPLEFT : edge == "topright" ? HTTOPRIGHT : HTTOP;
        PostMessage(panel, WM_APP + 50, ht, 0);
        return;
    }
    if (op == "winMenu") { if (panel) PostMessage(panel, WM_APP + 51, 0, 0); return; }
    if (op == "preview") {
        auto& w = book.at(i); int j = req.value("j", -1);
        string img;
        try {
            if(j<0 || j<int(w.items.size())) img=loadShotData(j<0 ? w.shot : w.items[j].shot);
        } catch (...) { img.clear(); }
        send({{"img", img}, {"i", i}, {"uid",w.uid}, {"j",j}, {"request",req.value("request",0)}});
        return;
    }
    if (op == "prewarmSkins") {
        if (!testing) prewarmBuiltInStrips(panel);
        return;
    }
    if (op == "previewFX") {
        if (!panel || !IsWindowVisible(panel) || IsIconic(panel)) return;
        string kind = req.value("kind", "green");
        RECT r{}; GetWindowRect(panel, &r);
        POINT p{(r.left + r.right) / 2, (r.top + r.bottom) / 2 + 24};
        MONITORINFO mi{sizeof(mi)};
        if (GetMonitorInfo(MonitorFromWindow(panel, MONITOR_DEFAULTTONEAREST), &mi)) {
            RECT wk = mi.rcWork;
            p.x = clamp(p.x, wk.left + 120, max(wk.left + 120, wk.right - 120));
            p.y = clamp(p.y, wk.top + 160, max(wk.top + 160, wk.bottom - 100));
        }
        int k = kind == "red" ? 1 : kind == "tp" ? 2 : kind == "scan" ? 3 : kind == "clear" ? 4 : 0;
        spawnPreviewFX(k, p);
        return;
    }
    if (op == "hidePreview") { hidePreviewFX(); return; }
    if (op == "setStay") { setWardStay(i, req.at("stay").get<bool>(), false); return; }
    if (op == "clearScreenWards") { shatterAllScreenWards(); return; }
    if (op == "openShotDir") {
        auto dir = shotsDir();
        ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    if (op == "openDataDir") {
        auto dir = home();
        ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    if (op == "pickShotDir") { PostMessage(hub, WM_APP + 40, 0, 0); return; }
    if (op == "resetShotDir") { cfg["shotDir"] = ""; commit(); return; }
    if (op == "close") { PostMessage(panel, WM_CLOSE, 0, 0); return; }
    if (op == "exit") { PostQuitMessage(0); return; }
    if (op == "file" || op == "folder") { PostMessage(hub, WM_APP + 35, op == "folder", 0); return; }
    if (op == "skins") { PostMessage(hub, WM_APP + 36, req.at("red").get<bool>(), 0); return; }
    if (op == "deleteSkin") {
        // Clear any raw customSkinMem pointers on preview/pureVfx/persistent slots BEFORE erasing customSkinMem (prevents UAF!)
        hidePreviewFX();
        for (auto& s : fxPool) s.custom = nullptr;
        bool deleted = deleteCustomSkin(req.at("id"));
        rebindActiveWardSkins();
        tickFX();
        if (deleted) commit();
        return;
    }

    if (op == "batchTrash") {
        int n = 0; auto now = time(nullptr);
        for (int id : req.at("ids")) {
            if (id >= 0 && id < (int)book.size() && !book[id].removed) {
                book[id].removed = now;
                hideSlotsForWard(id);
                n++;
            }
        }
        if (n) {
            invalidateAllWindowStates();
            if (commit()) {
                playSfx(4);
                notifyUser(L"已排眼 " + to_wstring(n) + L" 处  ·  7 天内可在回收站恢复", true, 0xfb7185);
            }
        }
        return;
    }

    if (op == "batchRestore") {
        int n = 0; auto now = time(nullptr);
        for (int id : req.at("ids")) {
            if (id >= 0 && id < (int)book.size() && book[id].removed) {
                auto& w = book[id]; w.removed = 0;
                if (w.expires <= now && w.kind != Group) w.expires = now + 3600 * cfg["hours"].get<int>();
                n++;
            }
        }
        if (n && commit()) notifyUser(L"已恢复 " + to_wstring(n) + L" 处眼位", true, 0x34d399);
        return;
    }
    if (op == "batchDelete") {
        vector<int> ids;
        for (int id : req.at("ids")) if (id >= 0 && id < (int)book.size() && book[id].removed) ids.push_back(id);
        sort(ids.rbegin(), ids.rend());
        ids.erase(unique(ids.begin(), ids.end()), ids.end());
        for (int id : ids) {
            retireShots(book[id]);
            book.erase(book.begin() + id);
            onBookIndexErased(id);
        }
        if (!ids.empty()) {
            invalidateAllWindowStates();
            if (commit()) notifyUser(L"已彻底删除 " + to_wstring(ids.size()) + L" 处眼位", true, 0xfb7185);
        }
        return;
    }
    if (op == "deletePermanent") {
        if (i >= 0 && i < (int)book.size() && book[i].removed) {
            retireShots(book[i]);
            book.erase(book.begin() + i);
            onBookIndexErased(i);
            invalidateAllWindowStates();
            commit();
        }
        return;
    }
    if (op == "clearSkins") {
        cfg[req.value("red", false) ? "redPreset" : "greenPreset"] = "default";
        rebindActiveWardSkins();
        tickFX();
        saveConfig(false, false, false);
        return;
    }
    if (op == "preset") {
        bool red = req.value("red", false);
        string p = req.value("preset", "default");
        bool doPreview = req.value("preview", false);
        bool isCustom = p.starts_with("custom:") && !findCustomSkinPath(p.substr(7)).empty();
        bool ok = isCustom || assets::isValidBuiltInSkin(p, red);
        if (ok) {
            cfg[red ? "redPreset" : "greenPreset"] = p;
            bool showPreview = doPreview && panel && IsWindowVisible(panel) && !IsIconic(panel);
            rebindActiveWardSkins(showPreview);
            if (showPreview) {
                RECT r{}; GetWindowRect(panel, &r);
                POINT pt{(r.left + r.right) / 2, (r.top + r.bottom) / 2 + 24};
                MONITORINFO mi{sizeof(mi)};
                if (GetMonitorInfo(MonitorFromWindow(panel, MONITOR_DEFAULTTONEAREST), &mi)) {
                    RECT wk = mi.rcWork;
                    pt.x = clamp(pt.x, wk.left + 120, max(wk.left + 120, wk.right - 120));
                    pt.y = clamp(pt.y, wk.top + 160, max(wk.top + 160, wk.bottom - 100));
                }
                spawnPreviewFX(red ? 1 : 0, pt);
            } else {
                tickFX();
            }
            // Debounce disk write (220ms) so NTFS WRITE_THROUGH fsync NEVER stalls the 60 FPS preview animation!
            saveConfig(false, false, true);
        }
        return;
    }
    if (op == "group" || op == "append") {
        if (busy || action || collecting || holding) {
            notifyUser(collecting ? L"请先完成或取消真眼" : L"操作进行中，请稍候");
            update();
            return;
        }
        if (i >= 0 && book.at(i).kind != Group) return;
        pendingAppendUid=i>=0 ? book[i].uid : string{};
        PostMessage(hub, WM_APP + 37, 0, (LPARAM)i);
        return;
    }
    if (op == "config") {
        J next = cfg; string key = req.at("key"); auto val = req.at("value");
        if (!cfg.contains(key)) return;
        if (key == "theme") {
            if (!val.is_string() || (val != "dark" && val != "light")) return;
            applyPanelTheme(val == "dark");
        } else if (key == "mapStyle") {
            if (!val.is_string() || (val != "glass" && val != "rift")) return;
        } else if (key == "soundMode") {
            if (!val.is_string() || (val != "native" && val != "synth" && val != "off")) return;
            next["sound"] = (val != "off");
        } else if (key == "sound") {
            if (!val.is_boolean()) return;
            if (val.get<bool>() && next.value("soundMode", "native") == "off") next["soundMode"] = "native";
        } else if (key == "mods") {
            if (!val.is_array() || val.size() != 6 || !all_of(val.begin(), val.end(), [](const J& v) { return v.is_number_integer() && v.get<int>() >= 0 && v.get<int>() <= 2; })) return;
            J s = J::array();
            for (int m : val) s.push_back(m == 2);
            next["single"] = s;
        } else if (key == "single") {
            if (!val.is_array() || val.size() != 6 || !all_of(val.begin(), val.end(), [](const J& v) { return v.is_boolean(); })) return;
        } else if (key == "keys") {
            if (!val.is_array() || val.size() != 6) return;
            vector<int> used;
            for (int k : val) {
                if (k < 65 || k > 90 || find(used.begin(), used.end(), k) != used.end()) {
                    notifyUser(L"请使用不同的英文字母", true, 0xfb7185); update(); return;
                }
                used.push_back(k);
            }
        } else if (key == "hours" || key == "map" || key == "alpha" || key == "skinAlpha" || key == "wardScale" || key == "mode" || key == "size") {
            int k = val.get<int>(); if (k < 0 || k > 8760) return;
            if ((key == "hours" && !k) || (key == "map" && k > 2) || (key == "mode" && k > 1) || (key == "size" && (k < 70 || k > 160)) || (key == "wardScale" && (k < 65 || k > 150)) || ((key == "alpha" || key == "skinAlpha") && (k < 20 || k > 100))) return;
        } else if (!cfg[key].is_boolean() || !val.is_boolean()) return;
        next[key] = val;
        if (!testing && key == "start") startup(val);
        if (!testing && key == "extension") extension(val);
        cfg = next;
        // mode (0=短暂显示, 1=常驻窗口) is the default policy for NEW wards; never overwrites existing wards' stay state!
        if (key == "skinAlpha" || key == "wardScale") { refreshPersistentStyle(); tickFX(); }
        if (!testing && key == "wardScale" && panel && IsWindowVisible(panel)) prewarmBuiltInStrips(panel);
        bool affectMap = (key == "map" || key == "mapStyle" || key == "size" || key == "alpha");
        bool affectTrack = (key == "extension");
        bool deferDisk = (key == "wardScale" || key == "skinAlpha" || key == "alpha" || key == "size");
        saveConfig(affectMap, affectTrack, deferDisk);
        if (key == "keys" || key == "single" || key == "mods") shortcuts();
        return;
    }
    if (op == "combine") {
        Book items;
        for (int id : req.at("ids"))
            if (book.at(id).kind != Group && !book.at(id).removed) items.push_back(book.at(id));
        insertWard(group(move(items)));
        return;
    }
    if (op == "promote") {
        auto w = book.at(i);
        if (w.kind != Group && !w.removed) insertWard(group({w}), false, w.stay ? 1 : 0);
        return;
    }
    auto& w = book.at(i);
    if (op == "tp") { go(i); return; }
    if (op == "trash") { retire(i); return; }
    if (op == "restore") { w.removed = 0; if (w.expires <= time(nullptr) && w.kind != Group) w.expires = time(nullptr) + 3600 * cfg["hours"].get<int>(); }
    if (op == "pin") w.pinned = !w.pinned;
    if (op == "edit") {
        auto name = trim(wide(req.at("name"))); if (!name.empty()) w.name = name;
        w.note = wide(req.at("note"));
    }
    if (op == "detach" && w.items.size() > 1) {
        int j = req.at("j");
        if (j >= 0 && j < (int)w.items.size()) {
            retireShots(w.items[j]);
            w.items.erase(w.items.begin() + j);
            for (auto& s : fxPool) {
                if (!s.active() || s.pureVfx || s.savedWardIdx != i) continue;
                if (s.savedItemIdx == j) s.hide();
                else if (s.savedItemIdx > j) s.savedItemIdx--;
            }
            invalidateAllWindowStates();
        }
    }
    commit();
}

void applyPanelTheme(bool dark) {
    if (!panel) return;
    BOOL d = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(panel, 20, &d, sizeof(d));
    DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(panel, 33, &corner, sizeof(corner));
    COLORREF border = dark ? RGB(38, 42, 52) : RGB(212, 217, 226);
    DwmSetWindowAttribute(panel, 34, &border, sizeof(border));
    MARGINS mg{0, 0, 1, 0};
    DwmExtendFrameIntoClientArea(panel, &mg);
    if (controller) {
        Ptr<ICoreWebView2Controller2> ctl2;
        if (SUCCEEDED(controller.As(&ctl2)))
            ctl2->put_DefaultBackgroundColor(dark ? COREWEBVIEW2_COLOR{255, 9, 10, 13} : COREWEBVIEW2_COLOR{255, 238, 240, 244});
    }
}

void toggle() {
    if (IsWindowVisible(panel) && !IsIconic(panel)) { PostMessage(panel, WM_CLOSE, 0, 0); return; }
    ShowWindow(panel, IsIconic(panel) ? SW_RESTORE : SW_SHOW); SetForegroundWindow(panel);
    if (loading || web) return;
    loading = true; int ticket = ++generation;
    auto fail = []() { loading = false; notifyUser(L"无法启动工作台，请检查 Microsoft Edge WebView2 运行时", true, 0xfb7185); return S_OK; };
    auto path = home() / L"WebView2";
    auto hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, path.c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([=](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
            if (ticket != generation) return S_OK;
            if (FAILED(hr) || !env) return fail();
            return env->CreateCoreWebView2Controller(panel, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                [=](HRESULT hr, ICoreWebView2Controller* ctl) -> HRESULT {
                if (ticket != generation) { if (ctl) ctl->Close(); return S_OK; }
                loading = false; if (FAILED(hr) || !ctl) return fail();
                controller = ctl; ctl->get_CoreWebView2(&web);
                RECT r; GetClientRect(panel, &r); ctl->put_Bounds(r);
                applyPanelTheme(cfg.value("theme", "dark") != "light");
                Ptr<ICoreWebView2Settings> settings; web->get_Settings(&settings);
                settings->put_AreDevToolsEnabled(FALSE); settings->put_AreDefaultContextMenusEnabled(FALSE);
                settings->put_AreHostObjectsAllowed(FALSE); settings->put_IsStatusBarEnabled(FALSE);
                Ptr<ICoreWebView2Controller4> control4; if (SUCCEEDED(controller.As(&control4))) control4->put_AllowExternalDrop(TRUE);
                EventRegistrationToken ev{};
                web->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>([first = true](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* a) mutable {
                    LPWSTR uri = nullptr; a->get_Uri(&uri);
                    if (!first || !uri || (wcscmp(uri, L"about:blank") && wcsncmp(uri, L"data:text/html", 14))) a->put_Cancel(TRUE);
                    first = false; CoTaskMemFree(uri); return S_OK;
                }).Get(), &ev);
                web->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>([](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) { a->put_Handled(TRUE); return S_OK; }).Get(), &ev);
                web->add_WebMessageReceived(Callback<ICoreWebView2WebMessageReceivedEventHandler>([=](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) {
                    if (ticket != generation) return S_OK;
                    LPWSTR str = nullptr; a->get_WebMessageAsJson(&str);
                    try {
                        auto req = J::parse(u(str ? str : L""));
                        if (req.at("op") == "drop" && !busy && !action && !collecting && !holding) {
                            Ptr<ICoreWebView2WebMessageReceivedEventArgs2> args;
                            Ptr<ICoreWebView2ObjectCollectionView> objects;
                            if (FAILED(a->QueryInterface(IID_PPV_ARGS(&args))) || FAILED(args->get_AdditionalObjects(&objects)) || !objects) throw 1;
                            UINT n = 0; objects->get_Count(&n); Book files;
                            for (UINT j = 0; j < n; j++) {
                                Ptr<IUnknown> obj; Ptr<ICoreWebView2File> file; PWSTR path = nullptr;
                                if (SUCCEEDED(objects->GetValueAtIndex(j, &obj)) && obj && SUCCEEDED(obj.As(&file)) && SUCCEEDED(file->get_Path(&path)) && path) {
                                    wstring value = path; CoTaskMemFree(path); auto item = local(value);
                                    item.created = time(nullptr); item.expires = item.created + 3600 * cfg["hours"].get<int>(); files.push_back(item);
                                }
                            }
                            if (files.empty()) throw 1;
                            for (auto& s : fxPool) if (s.active() && s.savedWardIdx >= 0) s.savedWardIdx += (int)files.size();
                            book.insert(book.begin(), files.begin(), files.end());
                            if (commit()) { castSound(false); notifyUser(L"已添加 " + to_wstring(files.size()) + L" 项"); }
                        } else command(req);
                    } catch (...) { notifyUser(L"操作失败，请重试", true, 0xfb7185); update(); }
                    CoTaskMemFree(str); return S_OK;
                }).Get(), &ev);
                auto id = FindResource(nullptr, MAKEINTRESOURCE(101), RT_RCDATA);
                string html((char*)LockResource(LoadResource(nullptr, id)), SizeofResource(nullptr, id));
                return web->NavigateToString(wide(html).c_str());
            }).Get());
        }).Get());
    if (FAILED(hr)) fail();
}

void closePanel() {
    ++generation; loading = false;
    flushPendingCfgWrite();
    hidePreviewFX();
    ShowWindow(panel, SW_HIDE);
    if (controller) controller->Close();
    web.Reset(); controller.Reset();
    releaseRawStripSources();
}

// Iconic Summoner's Rift ward coordinates in 188x188 logical map space
// (Mid river, Dragon pit entrance, Baron pit entrance, Bot river bush, Top river bush)
POINT mapPoints[] = {{88, 100}, {122, 130}, {64, 58}, {58, 128}, {130, 62}};

void renderMapWin() {
    int mode = cfg.value("map", 0);
    int n = (mode == 1 ? 66 : 188) * cfg.value("size", 100) / 100;
    BYTE alpha = BYTE(cfg.value("alpha", 94) * 2.55 + .5);
    using namespace Gdiplus;
    using castfx::rgb;

    presentLayered(mapWin, n, n, nullptr, alpha, [&](Graphics& g) {
        float k = cfg.value("size", 100) / 100.f;
        g.ScaleTransform(k, k);
        if (mode == 1) {
            // Sleek Obsidian Floating Prism Ward Orb
            castfx::Canvas c{g};
            c.oval(33, 33, 29, 29, 0x0b0f15, .96f);
            if (auto* ico = assets::get(assets::AppLogo)) {
                GraphicsPath clip; clip.AddEllipse(6, 6, 54, 54);
                auto st = g.Save(); g.SetClip(&clip);
                g.DrawImage(ico, 6, 6, 54, 54);
                g.Restore(st);
            }
            Pen rim(rgb(0x34d399, .62f), 1.6f);
            g.DrawEllipse(&rim, 5.5f, 5.5f, 55.f, 55.f);
            if (!recent.empty()) {
                c.oval(53, 53, 10, 10, 0x0b0f15, 1.f);
                c.oval(53, 53, 8.5f, 8.5f, 0x34d399, 1.f);
                Font f(L"Segoe UI", 10.f, FontStyleBold, UnitPixel);
                SolidBrush bk(Color(255, 6, 14, 12));
                StringFormat fmt; fmt.SetAlignment(StringAlignmentCenter); fmt.SetLineAlignment(StringAlignmentCenter);
                g.DrawString(to_wstring(recent.size()).c_str(), -1, &f, PointF(53.f, 53.5f), &fmt, &bk);
            }
            return;
        }

        // Dual-style Desktop Minimap: "glass" (极简暗玻雷达, default) | "rift" (真实 2026 峡谷迷雾)
        bool isRift = cfg.value("mapStyle", "glass") == "rift";
        GraphicsPath clip; ribbon::roundRect(clip, 3, 3, 182, 182, 16);
        auto st = g.Save();
        g.SetClip(&clip);

        SolidBrush baseBg(Color(246, 11, 14, 19));
        g.FillRectangle(&baseBg, 0, 0, 188, 188);

        castfx::Canvas c{g};
        auto now = time(nullptr);

        if (isRift) {
            // Base darkened 2026 Rift Fog-of-War
            if (auto* fog = assets::get(assets::MapRiftFog)) g.DrawImage(fog, 3, 3, 182, 182);
            // Punch real circular vision cutouts revealing vivid full-color 2026 Rift terrain!
            if (auto* lit = assets::get(assets::MapRift)) {
                for (int i = (int)recent.size() - 1; i >= 0; i--) {
                    auto& w = book[recent[i]];
                    bool isTrue = w.kind == Group;
                    float x = float(mapPoints[i].x), y = float(mapPoints[i].y);
                    float vr = hover == i ? 42.f : (isTrue ? 36.f : 31.f);
                    GraphicsPath hole; hole.AddEllipse(x - vr, y - vr, vr * 2.f, vr * 2.f);
                    auto hs = g.Save();
                    g.SetClip(&hole, CombineModeIntersect);
                    g.DrawImage(lit, 3, 3, 182, 182);
                    g.Restore(hs);
                }
            }
        } else {
            // Minimalist Dark Obsidian Glass Radar with subtle monochrome 2026 Rift contour
            if (auto* gl = assets::get(assets::MapRiftGlass)) g.DrawImage(gl, 3, 3, 182, 182);
            Pen grid(Color(18, 255, 255, 255), 1.f);
            for (float rr : {36.f, 66.f, 96.f}) g.DrawEllipse(&grid, 94.f - rr, 94.f - rr, rr * 2.f, rr * 2.f);
            Pen axis(Color(12, 255, 255, 255), 1.f);
            g.DrawLine(&axis, 94.f, 6.f, 94.f, 182.f);
            g.DrawLine(&axis, 6.f, 94.f, 182.f, 94.f);
        }

        // Vision rings & soft luminous vision pools
        for (int i = (int)recent.size() - 1; i >= 0; i--) {
            auto& w = book[recent[i]];
            bool isTrue = w.kind == Group;
            bool low = !isTrue && w.expires > 0 && (w.expires - now) < 7200;
            unsigned col = isTrue ? 0xf43f5e : (low ? 0xf59e0b : 0x34d399);
            float x = float(mapPoints[i].x), y = float(mapPoints[i].y);
            float vr = hover == i ? 38.f : (isTrue ? 33.f : 28.f);
            if (!isRift) c.halo(x, y, vr * 1.15f, vr * 1.15f, col, hover == i ? .30f : .20f);
            Pen vring(rgb(col, hover == i ? .82f : .48f), hover == i ? 1.4f : 1.05f);
            g.DrawEllipse(&vring, x - vr, y - vr, vr * 2.f, vr * 2.f);
        }

        // Crisp glowing emerald winged-sprout / crimson diamond-eye ward markers (zero clunky black discs!)
        for (int i = (int)recent.size() - 1; i >= 0; i--) {
            auto& w = book[recent[i]];
            bool isTrue = w.kind == Group;
            bool low = !isTrue && w.expires > 0 && (w.expires - now) < 7200;
            unsigned col = isTrue ? 0xf43f5e : (low ? 0xf59e0b : 0x34d399);
            unsigned core = isTrue ? 0xffe4e6 : 0xecfdf5;
            float x = float(mapPoints[i].x), y = float(mapPoints[i].y);
            float sc = hover == i ? 1.24f : 1.f;
            c.halo(x, y, 13.f * sc, 13.f * sc, col, hover == i ? .75f : .55f);
            if (isTrue) {
                PointF dm[4] = {{x, y - 6.5f * sc}, {x + 8.5f * sc, y}, {x, y + 6.5f * sc}, {x - 8.5f * sc, y}};
                SolidBrush bg(Color(225, 22, 12, 18)); g.FillPolygon(&bg, dm, 4);
                Pen rim(rgb(0xfda4af, .95f), 1.3f); g.DrawPolygon(&rim, dm, 4);
                c.oval(x, y, 3.2f * sc, 3.2f * sc, col, 1.f);
                c.oval(x, y, 1.3f * sc, 1.3f * sc, core, 1.f);
            } else {
                PointF sp[5] = {{x, y - 7.f * sc}, {x + 6.5f * sc, y - 1.f * sc}, {x + 3.f * sc, y + 6.f * sc}, {x - 3.f * sc, y + 6.f * sc}, {x - 6.5f * sc, y - 1.f * sc}};
                SolidBrush bg(Color(225, 10, 24, 20)); g.FillPolygon(&bg, sp, 5);
                Pen rim(rgb(col, .96f), 1.3f); g.DrawPolygon(&rim, sp, 5);
                c.oval(x, y - 0.8f * sc, 2.7f * sc, 2.7f * sc, col, 1.f);
                c.oval(x, y - 0.8f * sc, 1.2f * sc, 1.2f * sc, core, 1.f);
            }
        }

        // Quiet 5-dot capacity indicator tucked unobtrusively at top-right (zero "3 / 5 WARDS" stamp!)
        for (int k = 0; k < 5; k++) {
            float dx = 132.f + k * 9.5f, dy = 14.f;
            if (k < (int)recent.size()) {
                bool isTrue = book[recent[k]].kind == Group;
                c.oval(dx, dy, 2.5f, 2.5f, isTrue ? 0xf43f5e : 0x34d399, .94f);
            } else {
                c.oval(dx, dy, 2.2f, 2.2f, 0xffffff, .20f);
            }
        }

        g.Restore(st);
        // Ultra-thin glass hairline bezel
        Pen border(Color(52, 255, 255, 255), 1.15f);
        g.DrawPath(&border, &clip);
    });
}

Gdiplus::Bitmap* getPreviewThumbnail(const string& shot) {
    if (shot.empty()) return nullptr;
    if (auto it = previewShotCache.find(shot); it != previewShotCache.end()) return it->second.get();
    if (previewShotCache.size() >= 8) previewShotCache.clear();
    string b64 = loadShotData(shot);
    if (b64.empty()) return nullptr;
    DWORD n = 0;
    if (!CryptStringToBinaryA(b64.data(), DWORD(b64.size()), CRYPT_STRING_BASE64, nullptr, &n, nullptr, nullptr) || !n) return nullptr;
    vector<unsigned char> raw(n);
    if (!CryptStringToBinaryA(b64.data(), DWORD(b64.size()), CRYPT_STRING_BASE64, raw.data(), &n, nullptr, nullptr)) return nullptr;
    Ptr<IStream> st;
    st.Attach(SHCreateMemStream(raw.data(), UINT(n)));
    if (!st) return nullptr;
    unique_ptr<Gdiplus::Bitmap> src(Gdiplus::Bitmap::FromStream(st.Get(), FALSE));
    if (!src || src->GetLastStatus() != Gdiplus::Ok || !src->GetWidth() || !src->GetHeight()) return nullptr;
    // Pre-scale into a clean 228x110 cover thumbnail so repeated hover redraws cost <0.1ms!
    constexpr int tw = 228, th = 110;
    auto thumb = make_unique<Gdiplus::Bitmap>(tw, th, PixelFormat32bppPARGB);
    {
        Gdiplus::Graphics g(thumb.get());
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        float sw = float(src->GetWidth()), sh = float(src->GetHeight());
        float sc = max(tw / sw, th / sh);
        float cw = tw / sc, ch = th / sc;
        float sx = (sw - cw) * 0.5f, sy = (sh - ch) * 0.5f;
        g.DrawImage(src.get(), Gdiplus::RectF(0.f, 0.f, float(tw), float(th)), sx, sy, cw, ch, Gdiplus::UnitPixel);
    }
    auto* ptr = thumb.get();
    previewShotCache[shot] = move(thumb);
    return ptr;
}

wstring formatVideoTime(double sec) {
    int s = max(0, int(sec + 0.5));
    int h = s / 3600, m = (s % 3600) / 60, rem = s % 60;
    wchar_t buf[32]{};
    if (h > 0) swprintf_s(buf, L"%d:%02d:%02d", h, m, rem);
    else swprintf_s(buf, L"%d:%02d", m, rem);
    return buf;
}

void hideMapPreview() {
    if (mapPreview && IsWindowVisible(mapPreview)) ShowWindow(mapPreview, SW_HIDE);
}

void renderMapPreview(int mapIdx) {
    if (!mapPreview) return;
    if (mapIdx < 0 || mapIdx >= (int)recent.size() || paused || action || dragging || !IsWindowVisible(mapWin)) {
        hideMapPreview();
        return;
    }
    int wi = recent[mapIdx];
    if (wi < 0 || wi >= (int)book.size() || book[wi].removed) { hideMapPreview(); return; }
    const auto& w = book[wi];
    bool isTrue = (w.kind == Group);

    string shotRef = w.shot;
    if (shotRef.empty() && isTrue) {
        for (const auto& m : w.items) if (!m.shot.empty()) { shotRef = m.shot; break; }
    }
    Gdiplus::Bitmap* thumb = getPreviewThumbnail(shotRef);
    bool hasImg = (thumb != nullptr);

    wstring videoBadge;
    if (w.kind == Movie || (w.kind == AppWin && w.duration > 0)) videoBadge = formatVideoTime(w.at);
    else if (isTrue && w.items.size() == 1 && (w.items[0].kind == Movie || (w.items[0].kind == AppWin && w.items[0].duration > 0)))
        videoBadge = formatVideoTime(w.items[0].at);

    wstring remainStr;
    if (isTrue) {
        remainStr = w.items.size() > 1 ? (L"永久真眼 · " + to_wstring(w.items.size()) + L" 项") : L"永久真眼";
    } else if (w.expires > 0) {
        long long leftSec = max(0LL, w.expires - time(nullptr));
        long long mins = (leftSec + 59) / 60;
        if (mins >= 60) remainStr = L"剩余 " + to_wstring(mins / 60) + L" 小时 " + to_wstring(mins % 60) + L" 分";
        else remainStr = L"剩余 " + to_wstring(max(1LL, mins)) + L" 分钟";
    } else {
        remainStr = L"假眼";
    }

    int cardW = 248;
    int cardH = hasImg ? 196 : 86;
    RECT mr{}; GetWindowRect(mapWin, &mr);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfo(MonitorFromRect(&mr, MONITOR_DEFAULTTONEAREST), &mi);
    RECT work = mi.rcWork;
    // Place neatly above the minimap (or below/left if near top screen edge)
    int px = clamp(int((mr.left + mr.right - cardW) / 2), int(work.left + 8), max(int(work.left + 8), int(work.right - cardW - 8)));
    int py = mr.top - cardH - 10;
    if (py < work.top + 8) py = mr.bottom + 10;
    if (py + cardH > work.bottom - 8) {
        py = clamp(int(mr.top), int(work.top + 8), max(int(work.top + 8), int(work.bottom - cardH - 8)));
        px = (mr.left - cardW - 10 >= work.left + 8) ? (mr.left - cardW - 10) : min(int(work.right - cardW - 8), int(mr.right + 10));
    }

    unsigned accent = isTrue ? 0xfb7185 : 0x34d399;
    POINT pos{px, py};
    presentLayered(mapPreview, cardW, cardH, &pos, 252, [&](Gdiplus::Graphics& g) {
        using namespace Gdiplus;
        using castfx::rgb;
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        GraphicsPath sh; ribbon::roundRect(sh, 1.5f, 3.5f, float(cardW - 3), float(cardH - 4), 12);
        SolidBrush shb(Color(62, 0, 0, 0)); g.FillPath(&shb, &sh);
        GraphicsPath card; ribbon::roundRect(card, 2, 1.5f, float(cardW - 4), float(cardH - 4.5f), 12);
        SolidBrush bg(Color(244, 13, 16, 22));
        g.FillPath(&bg, &card);
        Pen rim(Color(36, 255, 255, 255), 1.f);
        g.DrawPath(&rim, &card);
        Pen topHi(Color(22, 255, 255, 255), 1.f);
        g.DrawLine(&topHi, 14.f, 2.5f, float(cardW - 14), 2.5f);

        float textTop = 12.f;
        if (hasImg) {
            GraphicsPath iclip; ribbon::roundRect(iclip, 10, 10, 228, 110, 8);
            auto st = g.Save(); g.SetClip(&iclip);
            g.DrawImage(thumb, 10, 10, 228, 110);
            g.Restore(st);
            Pen irim(Color(34, 255, 255, 255), 1.f);
            g.DrawPath(&irim, &iclip);
            textTop = 128.f;
        }

        // Top-left video timestamp pill (if video ward)
        if (!videoBadge.empty() && hasImg) {
            GraphicsPath pill; ribbon::roundRect(pill, 16, 16, 62, 22, 6);
            SolidBrush pbg(Color(220, 11, 14, 20));
            g.FillPath(&pbg, &pill);
            Pen pb(Color(42, 255, 255, 255), 1.f);
            g.DrawPath(&pb, &pill);
            Font pf(L"Segoe UI", 11.5f, FontStyleBold, UnitPixel);
            SolidBrush pfg(rgb(0x7dd3fc, 1.f));
            StringFormat pfmt; pfmt.SetAlignment(StringAlignmentCenter); pfmt.SetLineAlignment(StringAlignmentCenter);
            g.DrawString(videoBadge.c_str(), -1, &pf, RectF(16.f, 16.f, 62.f, 22.f), &pfmt, &pfg);
        }

        // Short title
        Font tf(L"Microsoft YaHei UI", 13.f, FontStyleBold, UnitPixel);
        SolidBrush tfg(Color(246, 241, 245, 249));
        StringFormat tfmt; tfmt.SetTrimming(StringTrimmingEllipsisCharacter);
        tfmt.SetFormatFlags(StringFormatFlagsNoWrap);
        g.DrawString(w.name.c_str(), -1, &tf, RectF(12.f, textTop, float(cardW - 24), 22.f), &tfmt, &tfg);

        // Status dot + metadata line (video time + remaining time)
        castfx::Canvas c{g};
        c.oval(17.f, textTop + 34.f, 3.8f, 3.8f, accent, 1.f);
        wstring meta = videoBadge.empty() ? remainStr : (L"视频 " + videoBadge + L"  ·  " + remainStr);
        Font mf(L"Microsoft YaHei UI", 11.5f, FontStyleRegular, UnitPixel);
        SolidBrush mfg(Color(225, 148, 163, 184));
        StringFormat mfmt; mfmt.SetFormatFlags(StringFormatFlagsNoWrap);
        mfmt.SetTrimming(StringTrimmingEllipsisCharacter);
        g.DrawString(meta.c_str(), -1, &mf, RectF(26.f, textTop + 25.f, float(cardW - 38), 20.f), &mfmt, &mfg);
    });
    ShowWindow(mapPreview, SW_SHOWNA);
}

void display() {
    RECT r; SystemParametersInfo(SPI_GETWORKAREA, 0, &r, 0);
    int mode = cfg.value("map", 0);
    int n = (mode == 1 ? 66 : 188) * cfg.value("size", 100) / 100;
    int x = cfg.value("x", -32000), y = cfg.value("y", -32000);
    RECT b{x, y, x + n, y + n};
    if (!MonitorFromRect(&b, MONITOR_DEFAULTTONULL)) { x = r.right - n - 20; y = r.bottom - n - 20; }
    bool hideMap = (paused || mode == 2 || action);
    SetWindowPos(mapWin, HWND_TOPMOST, x, y, n, n, SWP_NOACTIVATE | (hideMap ? SWP_HIDEWINDOW : SWP_SHOWWINDOW));
    if (hideMap) hideMapPreview();
    else renderMapWin();
}

int hitMap(int x, int y) {
    if (cfg.value("map", 0) == 1) return -1;
    double k = 100. / cfg.value("size", 100);
    for (int i = 0; i < (int)recent.size(); i++)
        if (hypot(x * k - mapPoints[i].x, y * k - mapPoints[i].y) < 19) return i;
    return -1;
}

const double pi = 3.14159265;
int wheelSize = 440;
int sectorIndex(POINT p) {
    double scale = 440.0 / max(1, wheelSize);
    double x = (p.x - anchor.x) * scale, y = (p.y - anchor.y) * scale;
    // Inner deadzone only — NO outer cap, 5 spacious 72-degree sectors for effortless flicks!
    if (hypot(x, y) < 44.0) return -1;
    return int((atan2(y, x) + pi / 2 + pi / 5 + 2 * pi) / (2 * pi / 5)) % 5;
}

void renderWheelWin() {
    using namespace Gdiplus;
    using castfx::rgb;
    int S = wheelSize;
    presentLayered(layer, S, S, nullptr, 255, [&](Graphics& g) {
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.ScaleTransform(S / 440.f, S / 440.f);
        float cx = 220.f, cy = 220.f;
        int active = sectorIndex(cursor);
        const wchar_t* labels[] = {L"插假眼", L"真眼组", L"传送 TP", L"工作台", L"排眼"};
        unsigned colors[] = {0x34d399, 0xfb7185, 0xa855f7, 0x38bdf8, 0xf97316};
        int icons[] = {assets::WardGreen, assets::WardRed, assets::Teleport, 0, assets::PingClear};

        // Soft ambient radial backdrop
        castfx::Canvas c{g};
        c.halo(cx, cy, 206, 206, 0x05070c, .62f);

        for (int i = 0; i < 5; i++) {
            float midDeg = -90.f + i * 72.f;
            bool on = (i == active);
            float rOut = on ? 193.f : 182.f;
            float rIn = 55.f;
            float span = 68.f;

            GraphicsPath slice;
            slice.AddArc(cx - rOut, cy - rOut, rOut * 2, rOut * 2, midDeg - span / 2.f, span);
            slice.AddArc(cx - rIn, cy - rIn, rIn * 2, rIn * 2, midDeg + span / 2.f, -span);
            slice.CloseFigure();

            SolidBrush baseFill(Color(on ? 236 : 220, 13, 16, 22));
            g.FillPath(&baseFill, &slice);
            if (on) {
                SolidBrush tintFill(rgb(colors[i], .18f));
                g.FillPath(&tintFill, &slice);
            }
            Pen edge(on ? rgb(colors[i], .82f) : Color(32, 255, 255, 255), on ? 1.5f : 1.f);
            g.DrawPath(&edge, &slice);

            double rad = midDeg * pi / 180.0;
            float ix = cx + float(124.0 * cos(rad));
            float iy = cy + float(124.0 * sin(rad)) - 11.f;
            if (icons[i]) {
                if (auto* bm = assets::get(icons[i])) {
                    float isz = on ? 40.f : 35.f;
                    GraphicsPath iclip; ribbon::roundRect(iclip, ix - isz / 2, iy - isz / 2, isz, isz, 9);
                    auto st = g.Save(); g.SetClip(&iclip);
                    g.DrawImage(bm, RectF(ix - isz / 2, iy - isz / 2, isz, isz));
                    g.Restore(st);
                    Pen ib(on ? rgb(colors[i], .72f) : Color(38, 255, 255, 255), 1.f);
                    g.DrawPath(&ib, &iclip);
                }
            } else {
                // Crisp minimal Window + Diamond workbench emblem
                c.oval(ix, iy, 17, 17, 0x0e131d, .95f);
                Pen wb(on ? rgb(colors[i], .95f) : Color(200, 148, 163, 184), 1.7f);
                GraphicsPath wp; ribbon::roundRect(wp, ix - 9.5f, iy - 7.5f, 19.f, 15.f, 3.5f);
                g.DrawPath(&wb, &wp);
                c.poly(on ? colors[i] : 0xcbd5e1, {{ix, iy - 4.f}, {ix + 4.f, iy}, {ix, iy + 4.f}, {ix - 4.f, iy}}, .95f);
            }

            Font f(L"Microsoft YaHei UI", on ? 14.f : 13.f, on ? FontStyleBold : FontStyleRegular, UnitPixel);
            SolidBrush tb(on ? Color(255, 248, 250, 252) : Color(210, 186, 196, 212));
            StringFormat fmt; fmt.SetAlignment(StringAlignmentCenter); fmt.SetLineAlignment(StringAlignmentCenter);
            g.DrawString(labels[i], -1, &f, PointF(ix, iy + 31.f), &fmt, &tb);
        }

        // Refined thin directional indicator needle + cursor pip
        if (active >= 0) {
            float sc = 440.f / max(1, S);
            float dx = (cursor.x - anchor.x) * sc, dy = (cursor.y - anchor.y) * sc;
            float d = max(1.f, hypot(dx, dy));
            float len = min(d, 184.f);
            float tx = cx + dx / d * len, ty = cy + dy / d * len;
            Pen tether(rgb(colors[active], .52f), 1.5f);
            tether.SetStartCap(LineCapRound); tether.SetEndCap(LineCapRound);
            g.DrawLine(&tether, cx, cy, tx, ty);
            c.halo(tx, ty, 8.f, 8.f, colors[active], .45f);
            c.oval(tx, ty, 3.5f, 3.5f, colors[active], 1.f);
        }

        // Center Hub: Brand new CtrlWard App Logo at rest; clean active label when hovering a sector
        c.oval(cx, cy, 42, 42, 0x0d1016, .97f);
        Pen hubRim(active >= 0 ? rgb(colors[active], .82f) : Color(42, 255, 255, 255), active >= 0 ? 1.6f : 1.1f);
        g.DrawEllipse(&hubRim, cx - 41.f, cy - 41.f, 82.f, 82.f);
        if (active >= 0) {
            Font cf(L"Microsoft YaHei UI", 13.f, FontStyleBold, UnitPixel);
            SolidBrush cb(rgb(colors[active], 1.f));
            StringFormat fmt; fmt.SetAlignment(StringAlignmentCenter); fmt.SetLineAlignment(StringAlignmentCenter);
            g.DrawString(labels[active], -1, &cf, PointF(cx, cy), &fmt, &cb);
        } else if (auto* logo = assets::get(assets::AppLogo)) {
            float lsz = 36.f;
            GraphicsPath lclip; ribbon::roundRect(lclip, cx - lsz * 0.5f, cy - lsz * 0.5f, lsz, lsz, 9.f);
            auto st = g.Save(); g.SetClip(&lclip);
            g.DrawImage(logo, RectF(cx - lsz * 0.5f, cy - lsz * 0.5f, lsz, lsz));
            g.Restore(st);
        }
    });
}

void dismiss() {
    KillTimer(hub, 22);
    wheelHeld = false;
    action = 0;
    ShowWindow(layer, SW_HIDE);
    display();
}

void wheel() {
    if (busy || collecting || holding) return;
    if (action) { dismiss(); return; }
    action = 1; display();
    GetCursorPos(&castOrigin);
    castWindow = realWindowAtPoint(castOrigin, false);
    wheelOrigin = cfg.value("vfxOnly", false) ? CastOrigin{} : rememberOrigin(castWindow);
    MONITORINFO info{sizeof(info)};
    GetMonitorInfo(MonitorFromPoint(castOrigin, MONITOR_DEFAULTTONEAREST), &info);
    auto r = info.rcWork;
    int dpi = GetDpiForSystem();
    wheelSize = clamp(MulDiv(440, dpi, 96), 420, min(620, int(min(r.right - r.left, r.bottom - r.top) - 24)));
    int S = wheelSize;
    int x = max(r.left, min(castOrigin.x - S / 2, r.right - S));
    int y = max(r.top, min(castOrigin.y - S / 2, r.bottom - S));
    anchor = {S / 2, S / 2};
    cursor = anchor;
    SetWindowPos(layer, HWND_TOPMOST, x, y, S, S, SWP_SHOWWINDOW);
    renderWheelWin();
    SetForegroundWindow(layer);
    SetFocus(layer);
    wheelOpened = GetTickCount64();
    wheelHeld = true;
    SetTimer(hub, 22, 16, nullptr);
}

#include "casting.h"

// =========================================================================
// Per-Window Page-State Tracking + Event-Driven Tab-Switch Detection
//   - EVENT_OBJECT_NAMECHANGE strictly filtered to OBJID_WINDOW/CHILDID_SELF
//     retires existing wards when the window title changes. Selection events
//     trigger a fresh URL probe even if both tabs have the same title.
//   - Monotonic per-window version discards late async UIA probe results
//   - Strict exact URL matching (sameWebPageUrl) prevents /123 vs /1234 bugs
//   - Independent per-HWND state supports side-by-side multi-window workflows
// =========================================================================
HWINEVENTHOOK hookFg = nullptr, hookMin = nullptr, hookName = nullptr, hookSelection = nullptr;

bool hasAnyActiveWard() {
    for (auto& w : book) if (!w.removed) return true;
    return false;
}

bool hasAnyStayingWard() {
    for (const auto& w : book) if (!w.removed && w.stay) return true;
    return false;
}

void refreshPollTimer() {
    if (!hub) return;
    if (hasActiveBrowserTransient()) SetTimer(hub, 15, 220, nullptr);
    else if (hasAnyStayingWard()) SetTimer(hub, 15, 650, nullptr);
    else SetTimer(hub, 15, 1500, nullptr);
}

void scheduleWindowProbe(HWND h, bool force) {
    if (paused || action || testing || !h || !IsWindow(h) || !IsWindowVisible(h) || IsIconic(h) || isOwnWindow(h) || isDesktopWin(h) || isTaskbarWin(h))
        return;
    bool needPersistent = hasAnyStayingWard();
    bool needTransient = hasActiveBrowserTransient(h);
    if (!needPersistent && !needTransient) return;

    auto& st = winStates[h];
    ULONGLONG now = GetTickCount64();
    if (st.probeInFlight) {
        if (force || st.inflightVer != st.version) st.recheckNeeded = true;
        return;
    }
    ULONGLONG minGap = needTransient ? 200 : 580;
    if (!force && st.lastProbeMs && now - st.lastProbeMs < minGap) return;

    wstring snapTitle = getWindowTitle(h);
    if (!st.lastTitle.empty() && st.lastTitle != snapTitle) {
        st.lastTitle = snapTitle;
        st.version++;
        st.confirmedUrl.clear();
        st.activeTab.clear();
        st.urlKnown = false;
        hideWindowSavedWards(h, true);
    } else if (st.lastTitle.empty()) {
        st.lastTitle = snapTitle;
    }

    struct Cand { int idx; bool isTrue; Kind kind; wstring url, pageUrl, aumid, name; int relX, relY; string tabKey; int member=-1; };
    vector<Cand> cands;
    vector<pair<wstring,wstring>> boundPages;
    if (needPersistent) {
        for (int i = 0; i < (int)book.size(); i++) {
            if (book[i].removed || !book[i].stay) continue;
            if (book[i].kind == Group) {
                for (int member=0;member<int(book[i].items.size());++member) {
                    auto& m=book[i].items[member];
                    if(!m.tabKey.empty() || m.hasContentAnchor)boundPages.emplace_back(m.pageUrl,m.url);
                    if (m.hasContentAnchor) continue; // Content-anchored webpage wards are tracked live by content_tracker!
                    cands.push_back({i, true, m.kind, m.url, m.pageUrl, m.aumid, m.name, m.relX, m.relY, m.tabKey, member});
                }
            } else {
                if(!book[i].tabKey.empty() || book[i].hasContentAnchor)boundPages.emplace_back(book[i].pageUrl,book[i].url);
                if (book[i].hasContentAnchor) continue;
                cands.push_back({i, false, book[i].kind, book[i].url, book[i].pageUrl, book[i].aumid, book[i].name, book[i].relX, book[i].relY, book[i].tabKey});
            }
        }
    }

    uint64_t ver = st.version;
    st.probeInFlight = true;
    st.inflightVer = ver;
    st.recheckNeeded = false;
    st.lastProbeMs = now;

    thread([h, ver, snapTitle, revision = bookRevision, boundPages=move(boundPages), cands = move(cands)] {
        auto* res = new PersistentProbeResult();
        res->revision = revision;
        res->hwnd = h;
        res->ver = ver;
        res->snapTitle = snapTitle;
        if (startAX()) {
            bool edge = false; Document d;
            res->isBrowser = browser(h, edge);
            wstring url;
            if (res->isBrowser) {
                bool okRead = d.read(h, false);
                if (!okRead) { Sleep(45); okRead = d.read(h, false); }
                if (okRead && isweb(d.url)) {
                    url = d.url; res->url = d.url; res->urlKnown = true;
                    if(any_of(boundPages.begin(),boundPages.end(),[&](auto& p){return sameWebPageUrl(url,p.first,p.second);})){
                        auto selected=browsertabs::entries(h,true);
                        if(selected.size()==1)res->activeTab=selected[0].id;
                    }
                }
            } else {
                wchar_t cls[64]{};GetClassNameW(h,cls,64);
                if(!wcscmp(cls,L"CabinetWClass"))url = explorerPath(h, false);
                res->url = url;
                res->urlKnown = !url.empty();
            }
            wstring curExe, curAumid;
            realAppProcess(h, curExe, curAumid);
            RECT wr{}; GetWindowRect(h, &wr);
            if (!cands.empty() && wr.right > wr.left + 120 && wr.bottom > wr.top + 120) {
                for (auto& c : cands) {
                    bool ok = false;
                    if (res->isBrowser) {
                        if (res->urlKnown && (c.kind == Page || c.kind == Quote || c.kind == Movie))
                            ok = (c.tabKey.empty() || res->activeTab==c.tabKey) && sameWebPageUrl(url, c.pageUrl, c.url);
                    } else if (!url.empty()) {
                        if (c.kind == Folder)
                            ok = !_wcsicmp(url.c_str(), c.url.c_str());
                        else if (c.kind == File)
                            ok = !_wcsicmp(url.c_str(), fs::path(c.url).parent_path().wstring().c_str());
                    } else if (c.kind == AppWin) {
                        if (!curAumid.empty() && !c.aumid.empty() && !_wcsicmp(curAumid.c_str(), c.aumid.c_str())) ok = true;
                        else if (!curExe.empty() && !c.url.empty() && !_wcsicmp(curExe.c_str(), c.url.c_str())) ok = true;
                    }
                    if (c.kind == AppWin && trim(snapTitle) != c.name) ok = false;
                    if (ok) {
                        int rx = (c.relX >= 28 && c.relX < wr.right - wr.left - 28) ? c.relX : max(90, int((wr.right - wr.left) - 110));
                        int ry = (c.relY >= 48 && c.relY < wr.bottom - wr.top - 28) ? c.relY : max(130, int((wr.bottom - wr.top) - 120));
                        res->hits.push_back({h, {wr.left + rx, wr.top + ry}, c.isTrue, c.idx, true, c.member});
                        if (res->hits.size() >= 4) break;
                    }
                }
            }
            ax.Reset(); winrt::uninit_apartment();
        }
        if (!PostMessage(hub, WM_APP + 39, 0, (LPARAM)res)) delete res;
    }).detach();
}

void syncContentTracker() {
    if (testing) return;
    bool active = (hasAnyStayingWard() && !paused && !action);
    vector<TrackedWardSpec> wards;
    if (active) {
        for (int i = 0; i < (int)book.size(); i++) {
            const auto& w = book[i];
            if (w.removed || !w.stay) continue;
            if (w.kind == Group) {
                for (int j = 0; j < (int)w.items.size(); j++) {
                    const auto& m = w.items[j];
                    if (m.hasContentAnchor && (m.picture || !m.quote.empty())) {
                        wards.push_back({i, j, true, m.pageUrl, m.url, m.quote, m.anchorId, m.anchorAuthor, m.anchorContext,
                                         m.anchorOffX, m.anchorOffY, m.anchorW, m.anchorH,m.tabKey,m.picture});
                    }
                }
            } else if (w.hasContentAnchor && (w.picture || !w.quote.empty())) {
                wards.push_back({i, -1, false, w.pageUrl, w.url, w.quote, w.anchorId, w.anchorAuthor, w.anchorContext,
                                 w.anchorOffX, w.anchorOffY, w.anchorW, w.anchorH,w.tabKey,w.picture});
            }
        }
    }
    vector<TrackedWinSpec> wins;
    if (active && !wards.empty()) {
        for (HWND h = GetTopWindow(nullptr); h && wins.size() < 4; h = GetWindow(h, GW_HWNDNEXT)) {
            if (!IsWindowVisible(h) || IsIconic(h) || isOwnWindow(h) || isDesktopWin(h) || isTaskbarWin(h)) continue;
            LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
            if (ex & (WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW)) continue;
            DWORD cloaked = 0;
            DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
            if (cloaked) continue;
            bool edge = false;
            if (!browser(h, edge)) continue;
            auto& st = winStates[h];
            wstring title = getWindowTitle(h);
            if (st.lastTitle.empty()) st.lastTitle = title;
            st.nativePictures=any_of(wards.begin(),wards.end(),[&](const auto& w){
                return w.picture && (!st.urlKnown || sameWebPageUrl(st.confirmedUrl,w.pageUrl,w.tpUrl));
            });
            wins.push_back({h, st.version, title, !st.nativePictures && cfg.value("extension",false) ? st.lastExtTrackMs : 0,st.activeTab});
        }
    }
    bool enabled = active && !wards.empty() && !wins.empty();
    // Publish active content-anchored wards to shared memory so the optional browser extension can stream 60 FPS positions!
    if (!cfg.value("extension", false) && !labMode) {
        closeTrackTargetsSharedMem();
        for(auto& [_,st]:winStates) st.lastExtTrackMs=0;
    } else {
        J arr = J::array();
        for (const auto& w : wards) {
            if(w.picture)continue; // Native image anchors must never be replaced by extension text bounds.
            arr.push_back({
                {"uid",book[w.wardIdx].uid},{"wardIdx", w.wardIdx}, {"itemIdx", w.itemIdx}, {"isTrue", w.isTrue},
                {"pageUrl", u(w.pageUrl)}, {"url", u(w.tpUrl)}, {"quote", u(w.quote)},
                {"anchorId", u(w.anchorId)}, {"anchorAuthor", u(w.anchorAuthor)}, {"anchorContext", u(w.anchorContext)},
                {"anchorOffX", w.anchorOffX}, {"anchorOffY", w.anchorOffY}, {"anchorW", w.anchorW}, {"anchorH", w.anchorH}
            });
        }
        writeTrackTargetsSharedMem(J{{"revision", bookRevision}, {"enabled", active && !arr.empty()}, {"wards", arr}}.dump());
    }
    content_tracker::sync(bookRevision, enabled, move(wins), move(wards));
}

void onWindowTitleEvent(HWND h) {
    if (!h || !IsWindow(h) || isOwnWindow(h) || isDesktopWin(h) || isTaskbarWin(h)) return;
    // Only react if this window has active saved wards, is tracked, or mode==1 with wards
    bool tracked = winStates.count(h) > 0;
    bool hasWardOnWin = false;
    for (auto& s : fxPool) if (s.active() && !s.pureVfx && s.boundWin == h) { hasWardOnWin = true; break; }
    bool persistMode = hasAnyStayingWard();
    if (!tracked && !hasWardOnWin && !persistMode) return;

    wstring newTitle = getWindowTitle(h);
    auto& st = winStates[h];
    if (newTitle == st.lastTitle) return;
    st.lastTitle = newTitle;
    st.version++;
    st.confirmedUrl.clear();
    st.activeTab.clear();
    st.urlKnown = false;
    // Immediately clear BOTH transient animations and persistent wards + hitboxes belonging to old page!
    hideWindowSavedWards(h, true);
    if (persistMode && !paused && !testing && !action && IsWindowVisible(h) && !IsIconic(h)) {
        scheduleWindowProbe(h, true);
        syncContentTracker();
    }
    refreshPollTimer();
}

void pollVisibleWindows() {
    refreshPollTimer();
    if (paused || action || testing) return;

    // Clean up closed windows from winStates
    for (auto it = winStates.begin(); it != winStates.end();) {
        if (!IsWindow(it->first)) it = winStates.erase(it);
        else ++it;
    }

    // 1. If any transient browser ward is animating, keep its window checked for same-title tab switches!
    vector<HWND> targets;
    for (auto& s : fxPool) {
        if (s.active() && !s.persistent && !s.pureVfx && s.isBrowserBound && s.boundWin) {
            if (find(targets.begin(), targets.end(), s.boundWin) == targets.end()) targets.push_back(s.boundWin);
        }
    }

    // 2. If any ward has stay==true, independently check up to 4 visible non-iconic top-level windows!
    if (hasAnyStayingWard()) {
        for (HWND h = GetTopWindow(nullptr); h && targets.size() < 4; h = GetWindow(h, GW_HWNDNEXT)) {
            if (!IsWindowVisible(h) || IsIconic(h) || isOwnWindow(h) || isDesktopWin(h) || isTaskbarWin(h)) continue;
            LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
            if (ex & (WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW)) continue;
            DWORD cloaked = 0;
            DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
            if (cloaked) continue;
            RECT r{};
            if (!GetWindowRect(h, &r) || r.right - r.left < 120 || r.bottom - r.top < 120) continue;
            if (find(targets.begin(), targets.end(), h) == targets.end()) targets.push_back(h);
        }
    }

    for (HWND h : targets) scheduleWindowProbe(h, false);
    syncContentTracker();
}

void CALLBACK winEventProc(HWINEVENTHOOK, DWORD ev, HWND hwnd, LONG idObject, LONG idChild, DWORD, DWORD) {
    if (ev == EVENT_OBJECT_SELECTION) {
        // A tab can change without a window title change. Never infer a URL from a selection.
        HWND root = hwnd ? GetAncestor(hwnd, GA_ROOT) : nullptr;
        if (cueOwner && root == cueOwner) dismissCue();
        auto it = winStates.find(root);
        if (it == winStates.end() || paused || testing || action) return;
        auto now = GetTickCount64();
        if (now - it->second.lastSelectionMs < 90) return;
        bool edge;
        if (!browser(root, edge)) return;
        it->second.lastSelectionMs = now;
        scheduleWindowProbe(root, true);
        content_tracker::boost(600);
        return;
    }
    if (ev == EVENT_OBJECT_NAMECHANGE) {
        if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF || !hwnd || isOwnWindow(hwnd)) return;
        if (hwnd == cueOwner) dismissCue();
        onWindowTitleEvent(hwnd);
        return;
    }
    if (ev == EVENT_SYSTEM_FOREGROUND || ev == EVENT_SYSTEM_MINIMIZESTART || ev == EVENT_SYSTEM_MINIMIZEEND) {
        syncWindowVisibility();
        if ((ev == EVENT_SYSTEM_FOREGROUND || ev == EVENT_SYSTEM_MINIMIZEEND) && hwnd && !isOwnWindow(hwnd) && hasAnyStayingWard()) {
            scheduleWindowProbe(hwnd, false);
            syncContentTracker();
            content_tracker::boost(500);
        }
    }
}

void popup(bool remove) {
    auto m = CreatePopupMenu();
    for (int i : recent)
        AppendMenu(m, MF_STRING, 100 + i, ((remove ? L"排眼   " : L"TP   ") + label(book[i]).substr(0, 40)).c_str());
    if (!remove) {
        bool vfx = cfg.value("vfxOnly", false);
        AppendMenu(m, MF_SEPARATOR, 0, nullptr);
        AppendMenu(m, MF_STRING, 1, L"打开工作台");
        AppendMenu(m, MF_STRING | (vfx ? MF_CHECKED : 0), 5, L"纯特效模式（不记录眼位）");
        AppendMenu(m, MF_STRING, 6, L"清屏排掉屏幕眼位");
        AppendMenu(m, MF_STRING, 2, L"切换小地图 / 悬浮球");
        bool isMuted = !cfg.value("sound", true) || cfg.value("soundMode", "native") == "off";
        AppendMenu(m, MF_STRING, 4, isMuted ? L"开启音效" : L"静音");
        AppendMenu(m, MF_STRING, 3, L"退出 CtrlWard");
    }
    POINT p; GetCursorPos(&p); SetForegroundWindow(hub);
    int k = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, hub, nullptr);
    DestroyMenu(m);
    if (k >= 100 && (!busy || (!remove && tpBusy)) && !collecting) { if (remove) retire(k - 100); else go(k - 100); }
    if (k == 1) toggle();
    if (k == 5) {
        bool next = !cfg.value("vfxOnly", false);
        cfg["vfxOnly"] = next;
        commit();
        notifyUser(next ? L"纯特效模式已开启  ·  放眼仅播放动效，不记录" : L"已恢复正常模式", true, next ? 0x34d399 : 0x38bdf8);
    }
    if (k == 6) shatterAllScreenWards();
    if (k == 2) { cfg["map"] = cfg["map"] == 0 ? 1 : 0; commit(); }
    if (k == 4) {
        bool isMuted = !cfg.value("sound", true) || cfg.value("soundMode", "native") == "off";
        cfg["sound"] = isMuted;
        cfg["soundMode"] = isMuted ? "native" : "off";
        commit();
    }
    if (k == 3) PostQuitMessage(0);
}

HWND realWindowAtPoint(POINT p, bool skipPanel) {
    HWND hit = GetAncestor(WindowFromPoint(p), GA_ROOT);
    DWORD hitCloaked = 0;
    if (hit) DwmGetWindowAttribute(hit, DWMWA_CLOAKED, &hitCloaked, sizeof(hitCloaked));
    if (hit && !hitCloaked && !isOverlayWin(hit) && !(skipPanel && hit == panel)) return hit;
    for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT)) {
        if (!IsWindowVisible(h) || IsIconic(h) || isOverlayWin(h)) continue;
        if (skipPanel && h == panel) continue;
        LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
        if (ex & (WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW)) continue;
        DWORD cloaked = 0;
        DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
        if (cloaked) continue;
        RECT r{};
        if (GetWindowRect(h, &r) && PtInRect(&r, p)) return h;
    }
    return nullptr;
}

HWND pickTargetWindowAt(POINT p) {
    return realWindowAtPoint(p, false);
}

void sendPick(POINT p, int mode) {
    if (cfg.value("vfxOnly", false)) { spawnPoolFX(0, p, true, pickTargetWindowAt(p), true); return; }
    auto h = realWindowAtPoint(p, false);
    plant({h, p, mode}, collecting);
}

void executeWheelSector(int k) {
    POINT p = castOrigin;
    dismiss();
    if (cfg.value("vfxOnly", false)) {
        HWND tw = pickTargetWindowAt(p);
        if (k == 0) spawnPoolFX(0, p, true, tw, true);
        if (k == 1) spawnPoolFX(1, p, true, tw, true);
        if (k == 2) spawnPoolFX(2, p, true);
        if (k == 3) toggle();
        if (k == 4) shatterAllScreenWards();
        return;
    }
    if (k == 0) plant({realWindowAtPoint(p, false), p, 0}, false, wheelOrigin);
    if (k == 1) { selectMode(); plant({realWindowAtPoint(p, false), p, 0}, true, wheelOrigin); }
    if (k == 2) popup(false);
    if (k == 3) toggle();
    if (k == 4) popup(true);
}

LRESULT route(HWND h, UINT m, WPARAM a, LPARAM b) {
    POINT pt{(short)LOWORD(b), (short)HIWORD(b)};
    if (m == WM_CLOSE) { if (h == panel) closePanel(); if (h == layer) dismiss(); return 0; }
    if (h == panel) {
        if (m == WM_NCCALCSIZE && a) {
            auto* p = reinterpret_cast<NCCALCSIZE_PARAMS*>(b);
            UINT dpi = GetDpiForWindow(h);
            int fx = GetSystemMetricsForDpi(SM_CXFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
            int fy = GetSystemMetricsForDpi(SM_CYFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
            if (IsZoomed(h)) {
                p->rgrc[0].left   += fx;
                p->rgrc[0].right  -= fx;
                p->rgrc[0].top    += fy;
                p->rgrc[0].bottom -= fy;
            } else {
                p->rgrc[0].left   += fx;
                p->rgrc[0].right  -= fx;
                p->rgrc[0].bottom -= fy;
            }
            return 0;
        }
        if (m == WM_ACTIVATE) {
            MARGINS mg{0, 0, 1, 0};
            DwmExtendFrameIntoClientArea(h, &mg);
            if (web) send({{"winState", {{"maximized", (bool)IsZoomed(h)}, {"active", LOWORD(a) != WA_INACTIVE}}}});
        }
        if (m == WM_SIZE) {
            if (controller) { RECT r; GetClientRect(panel, &r); controller->put_Bounds(r); controller->put_IsVisible(a != SIZE_MINIMIZED); }
            if (web && (a == SIZE_MAXIMIZED || a == SIZE_RESTORED))
                send({{"winState", {{"maximized", a == SIZE_MAXIMIZED}, {"active", GetForegroundWindow() == panel}}}});
        }
        if (m == WM_APP + 50) {
            if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0) {
                ReleaseCapture();
                SendMessage(panel, WM_NCLBUTTONDOWN, a, 0);
            }
            return 0;
        }
        if (m == WM_APP + 51) {
            HMENU sys = GetSystemMenu(panel, FALSE);
            if (sys) {
                bool zoomed = IsZoomed(panel) != 0;
                EnableMenuItem(sys, SC_RESTORE, MF_BYCOMMAND | (zoomed ? MF_ENABLED : MF_GRAYED));
                EnableMenuItem(sys, SC_MOVE, MF_BYCOMMAND | (zoomed ? MF_GRAYED : MF_ENABLED));
                EnableMenuItem(sys, SC_SIZE, MF_BYCOMMAND | (zoomed ? MF_GRAYED : MF_ENABLED));
                EnableMenuItem(sys, SC_MAXIMIZE, MF_BYCOMMAND | (zoomed ? MF_GRAYED : MF_ENABLED));
                EnableMenuItem(sys, SC_MINIMIZE, MF_BYCOMMAND | MF_ENABLED);
                POINT cp{}; GetCursorPos(&cp);
                int cmd = TrackPopupMenu(sys, TPM_RETURNCMD | TPM_RIGHTBUTTON, cp.x, cp.y, 0, panel, nullptr);
                if (cmd) PostMessage(panel, WM_SYSCOMMAND, cmd, 0);
            }
            return 0;
        }
        if (m == WM_GETMINMAXINFO) {
            UINT dpi = GetDpiForWindow(h);
            int fx = GetSystemMetricsForDpi(SM_CXFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
            int fy = GetSystemMetricsForDpi(SM_CYFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
            POINT minimum{max(880L, (LONG)MulDiv(688, dpi, 96) + fx * 2), max(610L, (LONG)MulDiv(440, dpi, 96) + fy)};
            MONITORINFO monitor{sizeof(monitor)};
            if (GetMonitorInfo(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &monitor)) {
                minimum.x = min(minimum.x, monitor.rcWork.right - monitor.rcWork.left);
                minimum.y = min(minimum.y, monitor.rcWork.bottom - monitor.rcWork.top);
            }
            ((MINMAXINFO*)b)->ptMinTrackSize = minimum;
            return 0;
        }
        if (m == WM_SETFOCUS && controller) controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    }
    if (h == strip) return barEvent(h, m, a, b);
    if (h == wardPop) return handleWardPopMsg(h, m, a, b);
    if (int hitSlot = findSlotByHitHwnd(h); hitSlot >= 0) return handleWardHitMsg(hitSlot, h, m, a, b);
    if (h == layer && action) {
        if (m == WM_MOUSEMOVE) {
            if (abs(pt.x - cursor.x) + abs(pt.y - cursor.y) >= 2) { cursor = pt; renderWheelWin(); }
            return 0;
        }
        if (m == WM_RBUTTONDOWN || (m == WM_KEYDOWN && a == VK_ESCAPE) || (m == WM_ACTIVATE && LOWORD(a) == WA_INACTIVE)) { dismiss(); return 0; }
        if (m == WM_LBUTTONUP) { executeWheelSector(sectorIndex(pt)); return 0; }
    }
    if (h == mapWin) {
        if (m == WM_SETCURSOR) {
            POINT cp{}; GetCursorPos(&cp); ScreenToClient(h, &cp);
            if (!dragging && hitMap(cp.x, cp.y) >= 0) SetCursor(getWardSelectCursor(h));
            else SetCursor(LoadCursor(nullptr, IDC_ARROW));
            return TRUE;
        }
        if (m == WM_MOUSELEAVE) { hover = -1; renderMapWin(); hideMapPreview(); }
        if (m == WM_MOUSEMOVE) {
            if (dragging) {
                hideMapPreview();
                POINT p; GetCursorPos(&p); int x = p.x - dragStart.x, y = p.y - dragStart.y;
                if (abs(x) + abs(y) > 5) moved = true;
                if (moved) SetWindowPos(h, nullptr, mapStart.left + x, mapStart.top + y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER);
            } else {
                int i = hitMap(pt.x, pt.y);
                SetCursor(i >= 0 ? getWardSelectCursor(h) : LoadCursor(nullptr, IDC_ARROW));
                if (i != hover) {
                    hover = i; renderMapWin();
                    renderMapPreview(hover);
                }
                TRACKMOUSEEVENT te{sizeof(te), TME_LEAVE, h, 0}; TrackMouseEvent(&te);
            }
            return 0;
        }
        if (m == WM_CAPTURECHANGED) { dragging = false; moved = false; return 0; }
        if (m == WM_LBUTTONDOWN) { hideMapPreview(); SetCapture(h); dragging = true; moved = false; GetCursorPos(&dragStart); GetWindowRect(h, &mapStart); return 0; }
        if (m == WM_LBUTTONUP) {
            if (!dragging) return 0;
            dragging = false; ReleaseCapture();
            if (moved) { RECT r; GetWindowRect(h, &r); cfg["x"] = r.left; cfg["y"] = r.top; saveConfig(false, false, true); }
            else { int i = hitMap(pt.x, pt.y); hideMapPreview(); if (i >= 0) go(recent[i]); else toggle(); }
            return 0;
        }
        if (m == WM_RBUTTONUP && !collecting) {
            hideMapPreview();
            int i = hitMap(pt.x, pt.y);
            if (i < 0) popup(false); else if (!busy) retire(recent[i]);
            return 0;
        }
    }
    if (h == hub) switch (m) {
    case WM_CLOSE:
        flushPendingCfgWrite();
        PostQuitMessage(0);
        return 0;
    case WM_QUERYENDSESSION:
        return TRUE;
    case WM_ENDSESSION:
        if (a) {
            flushPendingCfgWrite();
            PostQuitMessage(0);
        }
        return 0;
    case stripworker::WM_STRIP_READY: onStripReady(uint64_t(b)); return 0;
    case WM_APP + 35: chooseFile(a != 0); return 0;
    case WM_APP + 36: if (importSkins(a != 0)) { rebindActiveWardSkins(); tickFX(); commit(); } return 0;
    case WM_APP + 37: if (!busy && !action) { int ix=wardIndex(pendingAppendUid); if(b>=0 && (ix<0 || book[ix].removed))return 0; closePanel(); selectMode(ix); } return 0;
    case WM_APP + 39: {
        unique_ptr<PersistentProbeResult> res((PersistentProbeResult*)b);
        if (!res || !res->hwnd) return 0;
        HWND wh = res->hwnd;
        auto it = winStates.find(wh);
        if (it == winStates.end() || !IsWindow(wh)) {
            if (!IsWindow(wh)) { hideWindowSavedWards(wh, true); winStates.erase(wh); }
            return 0;
        }
        auto& st = it->second;
        st.probeInFlight = false;
        bool needRecheck = st.recheckNeeded;
        st.recheckNeeded = false;

        wstring nowTitle = getWindowTitle(wh);
        // Drop late/stale probe results if window switched pages while probe was running!
        if (res->ver != st.version || nowTitle != res->snapTitle) {
            if (nowTitle != st.lastTitle) {
                st.lastTitle = nowTitle;
                st.version++;
                st.confirmedUrl.clear();
                st.activeTab.clear();
                st.urlKnown = false;
                hideWindowSavedWards(wh, true);
            }
            if ((needRecheck || nowTitle != res->snapTitle) && hasAnyStayingWard() && !paused && !action)
                scheduleWindowProbe(wh, true);
            return 0;
        }

        if (res->revision != bookRevision) {
            if (!paused && !action && !testing) scheduleWindowProbe(wh, true);
            return 0;
        }
        if (res->isBrowser) {
            if (!res->urlKnown) {
                // Page identity uncertain (e.g., loading / unreadable) -> hide saved wards, keep archive intact!
                st.urlKnown = false;
                st.confirmedUrl.clear();
                st.activeTab.clear();
                ++st.version;
                hideWindowSavedWards(wh, true);
                if (needRecheck) scheduleWindowProbe(wh, true);
                return 0;
            }
            bool tabChanged=!res->activeTab.empty() && st.activeTab!=res->activeTab;
            if(tabChanged)st.activeTab=res->activeTab;
            if (tabChanged || (st.urlKnown && normalizePageUrl(res->url) != normalizePageUrl(st.confirmedUrl))) {
                // A fresh cast on B may beat the first probe that notices A -> B.
                auto keep = pendingCastsForUrl(st, res->url);
                advancePage(st,keep);
                hideWindowSavedWards(wh, true, keep);
            }
            st.confirmedUrl = res->url;
            st.urlKnown = true;
            if(tabChanged){syncContentTracker();content_tracker::boost(600);}
        }

        if (!hasAnyStayingWard() || paused || action) {
            if (needRecheck) scheduleWindowProbe(wh, true);
            return 0;
        }

        // Hide any non-content-anchored persistent ward on `wh` that no longer belongs to this page!
        // (Content-anchored webpage wards are owned by WM_TRACK_UPDATE so they don't fight!)
        for (auto& s : fxPool) {
            if (s.active() && s.persistent && !s.pureVfx && !s.hasContentAnchor && s.boundWin == wh && s.savedWardIdx >= 0) {
                bool stillValid = any_of(res->hits.begin(), res->hits.end(), [&](const PersistentHit& hh) { return hh.idx == s.savedWardIdx && hh.member==s.savedItemIdx; });
                if (!stillValid) s.hide();
            }
        }
        if (IsWindowVisible(wh) && !IsIconic(wh)) {
            for (auto& hit : res->hits) {
                showArt(hit.isTrue, hit.hwnd, hit.pt, true, hit.idx, st.version, res->isBrowser, hit.member);
            }
        }
        if (needRecheck) scheduleWindowProbe(wh, true);
        return 0;
    }
    case content_tracker::WM_TRACK_UPDATE: {
        unique_ptr<ContentTrackUpdate> upd((ContentTrackUpdate*)b);
        if (!upd || !upd->hwnd) return 0;
        HWND wh = upd->hwnd;
        auto it = winStates.find(wh);
        if (it == winStates.end() || !IsWindow(wh)) {
            if (!IsWindow(wh)) { hideWindowSavedWards(wh, true); winStates.erase(wh); }
            return 0;
        }
        auto& st = it->second;
        wstring nowTitle = getWindowTitle(wh);
        if (upd->bookRevision != bookRevision || upd->winVer != st.version || nowTitle != upd->snapTitle) {
            if (nowTitle != st.lastTitle) onWindowTitleEvent(wh);
            else syncContentTracker();
            return 0;
        }
        if (!upd->urlKnown) {
            for (auto& s : fxPool)
                if (s.active() && s.persistent && !s.pureVfx && s.hasContentAnchor && s.boundWin == wh) s.hide();
            return 0;
        }
        if (st.urlKnown && normalizePageUrl(upd->url) != normalizePageUrl(st.confirmedUrl)) {
            auto keep = pendingCastsForUrl(st, upd->url);
            advancePage(st,keep);
            hideWindowSavedWards(wh, true, keep);
        }
        if (upd->docBox.right > upd->docBox.left && upd->docBox.bottom > upd->docBox.top) st.docBox = upd->docBox;
        st.confirmedUrl = upd->url;
        st.urlKnown = true;
        if (!hasAnyStayingWard() || paused || action) return 0;

        // If the 60 FPS browser extension bridge pushed fresh coordinates for this window within the heartbeat window,
        // let the extension drive live scroll coordinates so Chromium's ~500ms UIA throttle never causes jitter!
        const bool streaming=cfg.value("extension",false) && st.lastExtTrackMs && GetTickCount64() - st.lastExtTrackMs < 1800;

        // Hide content-anchored slots on this window that are no longer in the tracked page set
        for (int i = 0; i < FX_SLOTS; i++) {
            auto& s = fxPool[i];
            if (s.active() && s.persistent && !s.pureVfx && s.hasContentAnchor && s.boundWin == wh && s.savedWardIdx >= 0 && i != draggingWardSlot) {
                bool stillListed = any_of(upd->items.begin(), upd->items.end(), [&](const ContentTrackItem& ci) {
                    return ci.wardIdx == s.savedWardIdx && ci.itemIdx == s.savedItemIdx;
                });
                if (!stillListed) s.hide();
            }
        }
        bool learned=false;
        for (const auto& item : upd->items) {
            if(item.wardIdx<0 || item.wardIdx>=int(book.size()))continue;
            auto& saved=book[item.wardIdx];
            if(saved.kind==Group && (item.itemIdx<0 || item.itemIdx>=int(saved.items.size())))continue;
            auto& member=saved.kind==Group?saved.items[item.itemIdx]:saved;
            if(streaming && !member.picture)continue;
            if(!member.tabKey.empty() && member.tabKey!=st.activeTab)continue;
            // Legacy records can learn the source only from a verified, visible
            // comment on the saved page, never from a title or bare URL match.
            if(member.tabKey.empty() && item.visible && !st.activeTab.empty() &&
               !member.anchorId.empty() && sameWebPageUrl(upd->url,member.pageUrl,L"")){
                member.tabKey=st.activeTab;learned=true;
            }
            updateContentWardSlot(wh, st.version, item);
        }
        if(learned){advanceBookRevision();saveConfig(false,true,true);}
        return 0;
    }
    case WM_INPUT: {
        if (cueOwner || (!paused && !action && !testing && (tpwork::replyWindow.load() || hasAnyStayingWard()))) {
            UINT sz = sizeof(RAWINPUT);
            RAWINPUT ri{};
            if (GetRawInputData((HRAWINPUT)b, RID_INPUT, &ri, &sz, sizeof(RAWINPUTHEADER)) != (UINT)-1 &&
                ri.header.dwType == RIM_TYPEMOUSE) {
                USHORT flags = ri.data.mouse.usButtonFlags;
                const bool drag = (ri.data.mouse.lLastX || ri.data.mouse.lLastY) && (GetAsyncKeyState(VK_LBUTTON) & 0x8000);
                if (cueOwner && cueInterrupted(flags,drag)) dismissCue();
                if (drag || (flags & (RI_MOUSE_WHEEL | RI_MOUSE_HWHEEL | RI_MOUSE_LEFT_BUTTON_UP))) {
                    POINT p{};
                    HWND window = GetCursorPos(&p) ? realWindowAtPoint(p, false) : nullptr;
                    if(drag || (flags & (RI_MOUSE_WHEEL | RI_MOUSE_HWHEEL)))tpwork::userScroll(window);
                    if (window && winStates.contains(window)) {
                        const auto& state=winStates.at(window);
                        if(state.nativePictures || !state.lastExtTrackMs || GetTickCount64()-state.lastExtTrackMs>=1800)
                            content_tracker::scrolling(window, drag ? 250 : 650);
                    }
                }
            }
        }
        return 0;
    }
    case WM_APP + 40: chooseShotDir(); return 0;
    case updater::WM_UPDATE_STATE: {
        if (web) send({{"updateState", appUpdater.stateJson()}});
        if (appUpdater.isInstalling()) {
            flushPendingCfgWrite();
            PostQuitMessage(0);
        }
        return 0;
    }
    case fxvsync::WM_FX_VSYNC: fxvsync::pendingPost.store(false); tickFX(); return 0;
    case WM_COPYDATA: {
        auto msg = (COPYDATASTRUCT*)b;
        if (!msg || msg->cbData > 120000) return 0;
        if (msg->dwData == 513) {
            // 60 FPS live DOM coordinate stream from optional browser extension bridge!
            if (paused || action || !hasAnyStayingWard() || (!cfg.value("extension", false) && !labMode)) return 0;
            auto req = J::parse(string((char*)msg->lpData, msg->cbData));
            if (req.value<uint64_t>("rev", 0) != bookRevision) return 0;
            wstring url = wide(req.value("url", ""));
            if (!isweb(url)) return 0;
            // Match the visible browser window currently showing `url` with a known UIA docBox origin!
            HWND targetWin = nullptr;
            for (auto& [wh, st] : winStates) {
                if (!IsWindow(wh) || !IsWindowVisible(wh) || IsIconic(wh)) continue;
                if (st.docBox.right <= st.docBox.left || st.docBox.bottom <= st.docBox.top) continue;
                if (st.urlKnown && sameWebPageUrl(st.confirmedUrl, url, url)) {
                    if(targetWin) return 0; // Same page in two windows: use their independent UIA coordinates.
                    targetWin = wh;
                }
            }
            if (!targetWin) return 0;
            auto& st = winStates[targetWin];
            if(getWindowTitle(targetWin)!=st.lastTitle) return 0;
            RECT db = st.docBox;
            auto& items = req.at("items");
            for (auto& it : items) {
                int wIdx = it.value("wardIdx", -1);
                int iIdx = it.value("itemIdx", -1);
                if (wIdx < 0 || wIdx >= (int)book.size() || book[wIdx].removed) continue;
                if ((!labMode || it.contains("uid")) && it.value("uid","")!=book[wIdx].uid) continue;
                const Ward& srcW = (book[wIdx].kind == Group && iIdx >= 0 && iIdx < (int)book[wIdx].items.size())
                    ? book[wIdx].items[iIdx] : book[wIdx];
                if(!srcW.tabKey.empty() && srcW.tabKey!=st.activeTab)continue;
                if(srcW.picture || !srcW.hasContentAnchor || !sameWebPageUrl(url,srcW.pageUrl,srcW.url)) continue;
                if((book[wIdx].kind==Group) != (iIdx>=0)) continue;
                st.lastExtTrackMs = GetTickCount64();
                ContentTrackItem ci{};
                ci.wardIdx = wIdx;
                ci.itemIdx = iIdx;
                ci.isTrue = (book[wIdx].kind == Group);
                ci.anchorOffX = srcW.anchorOffX; ci.anchorOffY = srcW.anchorOffY;
                ci.anchorW = srcW.anchorW; ci.anchorH = srcW.anchorH;
                bool vis = it.value("vis", false);
                if (vis) {
                    ci.contentRect = {db.left + it.value("l", 0), db.top + it.value("t", 0),
                                      db.left + it.value("r", 0), db.top + it.value("b", 0)};
                    RECT cbox = {db.left + it.value("cl", 0), db.top + it.value("ct", 0),
                                 db.left + it.value("cr", int(db.right - db.left)), db.top + it.value("cb", int(db.bottom - db.top))};
                    IntersectRect(&ci.clipRect, &db, &cbox);
                    ci.pt = computeContentAnchorPoint(ci.contentRect, ci.anchorOffX, ci.anchorOffY, ci.anchorW, ci.anchorH, &ci.clipRect);
                    RECT inter{};
                    bool overlaps = (ci.contentRect.right > ci.contentRect.left && ci.contentRect.bottom > ci.contentRect.top) &&
                                    IntersectRect(&inter, &ci.clipRect, &ci.contentRect);
                    bool inClip = (ci.pt.y >= ci.clipRect.top + 4 && ci.pt.y <= ci.clipRect.bottom - 4 &&
                                   ci.pt.x >= ci.clipRect.left + 4 && ci.pt.x <= ci.clipRect.right - 4);
                    ci.visible = overlaps && inClip;
                }
                updateContentWardSlot(targetWin, st.version, ci);
            }
            return 1;
        }
        if (msg->dwData != 512 || busy || action || collecting || holding || !cfg["extension"].get<bool>()) return 0;
        auto req = J::parse(string((char*)msg->lpData, msg->cbData));
        Book items;
        for (auto& v : req.at("items")) {
            Ward w; w.url = wide(v.at("url")); w.pageUrl = wide(v.value("pageUrl", u(w.url))); if (!isweb(w.pageUrl) || w.pageUrl.size() > 12000) return 0; if (!isweb(w.url) || w.url.size() > 12000) return 0;
            w.name = wide(v.at("name")); w.quote = wide(v.value("quote", "")); w.edge = req.value("edge", false);
            w.at = v.value("at", 0.); w.duration = v.value("duration", 0.);
            w.hasContentAnchor = v.value("hasContentAnchor", false);
            w.anchorId = wide(v.value("anchorId", ""));
            w.anchorAuthor = wide(v.value("anchorAuthor", ""));
            w.anchorContext = wide(v.value("anchorContext", ""));
            w.viewY=clamp(v.value("viewY",-1),-1,10000);
            w.anchorOffX = v.value("anchorOffX", 0); w.anchorOffY = v.value("anchorOffY", 0);
            w.anchorW = v.value("anchorW", 0); w.anchorH = v.value("anchorH", 0);
            if (w.duration > 0 && w.at >= 0 && w.at <= w.duration) { w.kind = Movie; if (w.quote.empty()) w.quote = w.name; }
            else {
                if(w.hasContentAnchor)w.picture=decodePicture(v);
                if(w.picture && !xId(w.anchorId).empty())w.quote.clear();
                if(!w.quote.empty() || w.picture)w.kind=Quote;
            }
            items.push_back(w);
        }
        if (items.empty()) return 0;
        bool perm = req.value("permanent", false);
        castSound(perm);
        if (perm) insertWard(group(move(items))); else insertWard(items.front());
        return 1;
    }
    case WM_HOTKEY: {
        if (a == 88) { if (collecting) cancelBatch(); return 0; }
        if (action) { dismiss(); return 0; }
        POINT p; GetCursorPos(&p);
        if (a == 4) { toggle(); return 0; }
        if (a == 3) { wheel(); return 0; }
        if (cfg.value("vfxOnly", false)) {
            HWND tw = pickTargetWindowAt(p);
            if (a == 2) spawnPoolFX(1, p, true, tw, true);
            else spawnPoolFX(0, p, true, tw, true);
            return 0;
        }
        if (a == 2) trueDown(p);
        else sendPick(p, a == 5 ? 2 : a == 6 ? 3 : 0);
        return 0;
    }
    case finish: { unique_ptr<Result> result((Result*)b); complete(*result); return 0; }
    case iconMsg: if (b == WM_LBUTTONUP) toggle(); else if (b == WM_RBUTTONUP) popup(false); return 0;
    case WM_TIMER:
        if(a==33){
            KillTimer(hub,33);
            if(tpBusy && !tpwork::stop.load()){
                tpSelection.canCancel=true;
                notifyUser(L"正在定位，再点原眼位可取消",true,0x38bdf8);
            }
            return 0;
        }
        if (a == 21) { trueTick(); return 0; }
        if (a == 22 && action == 1 && wheelHeld) {
            // lolPing hold-drag-release wheel feel!
            int key = cfg["keys"][2].get<int>();
            bool down = (GetAsyncKeyState(key) & 0x8000) != 0;
            POINT p{}; GetCursorPos(&p); ScreenToClient(layer, &p);
            if (p.x != cursor.x || p.y != cursor.y) { cursor = p; renderWheelWin(); }
            if (!down) {
                wheelHeld = false;
                KillTimer(hub, 22);
                int k = sectorIndex(cursor);
                if (GetTickCount64() - wheelOpened >= 165 && k >= 0) executeWheelSector(k);
            }
            return 0;
        }
        if (a == 14) { tickFX(); return 0; }
        if (a == 15) { pollVisibleWindows(); return 0; }
        if (a == 16) { flushPendingCfgWrite(); return 0; }
        if (a == 9 && testing) {
            KillTimer(hub, 9);
            if (web) {
                Ptr<IStream> stream;
                SHCreateStreamOnFileEx((home() / L"preview.png").c_str(), STGM_CREATE | STGM_WRITE | STGM_SHARE_EXCLUSIVE, 0, TRUE, nullptr, &stream);
                web->CapturePreview(COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, stream.Get(),
                    Callback<ICoreWebView2CapturePreviewCompletedHandler>([stream](HRESULT) { SetTimer(hub, 10, 300, nullptr); return S_OK; }).Get());
            }
            return 0;
        }
        if (a == 10 && testing) { KillTimer(hub, 10); closePanel(); return 0; }
        if (a == 11 && testing) { PostQuitMessage(0); return 0; }
        if (a == 12) {
            KillTimer(hub, 12);
            if (!testing && !labMode && cfg.value("autoUpdateCheck", true)) appUpdater.checkNow(true);
            return 0;
        }
        if (a == 3) { checkCue(); return 0; }
        if (a == 2) { ShowWindow(tip, SW_HIDE); KillTimer(hub, a); return 0; }
        if (a == 4) {
            QUERY_USER_NOTIFICATION_STATE state{};
            SHQueryUserNotificationState(&state);
            bool stop = cfg.value("fullscreen", true) && (state == QUNS_RUNNING_D3D_FULL_SCREEN || state == QUNS_PRESENTATION_MODE);
            if (paused != stop) {
                paused = stop;
                if (paused) {
                    if (collecting) cancelBatch();
                    if (action) dismiss();
                    closeWardPop();
                    if (cueOwner) dismissCue();
                }
                display(); tickFX(); shortcuts(); syncContentTracker();
                if (!paused) pollVisibleWindows();
            }
        }
        if (a == 1 && !action && !busy && !paused && !collecting && !holding) {
            if (expire(book, time(nullptr))) {
                hideArt(); invalidateAllWindowStates();
                commit();
            }
        }
        return 0;
    }
    return DefWindowProc(h, m, a, b);
}

LRESULT CALLBACK handler(HWND h, UINT m, WPARAM a, LPARAM b) {
    try { return route(h, m, a, b); }
    catch (...) { if (tip) notifyUser(L"操作未完成", true, 0xfb7185); return 0; }
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR arg, int) {
    {
        int argc = 0;
        if (auto* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
            bool isApply = (argc >= 2 && wcscmp(argv[1], L"--apply-update") == 0);
            if (isApply) {
                int rc = updater::runApplyUpdate(argc, argv);
                LocalFree(argv);
                return rc;
            }
            LocalFree(argv);
        }
    }
    if (wstring(arg).find(origin) != wstring::npos) return bridge(wstring(arg).find(L"--lab-bridge") != wstring::npos);
    if (updater::applyingUpdate()) return ERROR_INSTALL_ALREADY_RUNNING;
    testing = wstring(arg) == L"--test";
    labMode = wstring(arg) == L"--lab";
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const wchar_t* hubCls = testing ? L"WayLab" : labMode ? L"WayLabRun" : L"WayHub";
    auto mutex = CreateMutex(nullptr, FALSE, testing ? L"Local\\WayLab" : labMode ? L"Local\\WayLabRun" : L"Local\\WayHub");
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        auto h = FindWindow(hubCls, nullptr);
        if (h && !testing) {
            bool sameBin = false;
            auto otherExe = exe(h);
            if (!otherExe.empty()) {
                error_code ec;
                sameBin = fs::equivalent(fs::path(otherExe), binary(), ec) && !ec;
                if (!sameBin) sameBin = (_wcsicmp(otherExe.c_str(), binary().c_str()) == 0);
            }
            if (!otherExe.empty() && !sameBin)
                MessageBox(nullptr, L"另一个位置的旧版程序正在运行。请先右击托盘图标退出旧版，再打开 CtrlWard。", L"CtrlWard", MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
            else PostMessage(h, iconMsg, 0, WM_LBUTTONUP);
        }
        return 0;
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Gdiplus::GdiplusStartupInput startupInfo; ULONG_PTR token;
    Gdiplus::GdiplusStartup(&token, &startupInfo, nullptr);
    try { readDB(); migrateLegacySkins(); if (expire(book, time(nullptr))) writeDB(); }
    catch (...) { MessageBox(nullptr, L"读取眼位失败，原文件已保留", L"CtrlWard", MB_OK); return 2; }

    if (!testing && !labMode) {
        // A renamed or moved executable invalidates both absolute paths.
        try { if (cfg.value("start",false)) startup(true); }
        catch (...) { OutputDebugStringW(L"CtrlWard: startup path update failed"); }
        try { if (cfg.value("extension",false)) extension(true); }
        catch (...) { OutputDebugStringW(L"CtrlWard: native host update failed"); }
    }
    WNDCLASS wc{}; wc.hInstance = inst; wc.lpfnWndProc = handler;
    wc.hIcon = LoadIcon(inst, MAKEINTRESOURCE(1));
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(cfg.value("theme", "dark") == "light" ? RGB(238, 240, 244) : RGB(9, 10, 13));
    auto create = [&](const wchar_t* name, DWORD ex, DWORD style, const wchar_t* title, int width = 0, int height = 0) {
        wc.lpszClassName = name; RegisterClass(&wc);
        return CreateWindowEx(ex, name, title, style, CW_USEDEFAULT, 0, width, height, nullptr, nullptr, inst, nullptr);
    };

    hub    = create(hubCls, WS_EX_TOOLWINDOW, WS_POPUP, L"");
    ChangeWindowMessageFilterEx(hub, iconMsg, MSGFLT_ALLOW, nullptr);
    panel  = create(L"WayDesk", 0, WS_OVERLAPPEDWINDOW, L"CtrlWard", min(1320, GetSystemMetrics(SM_CXSCREEN) - 60), min(860, GetSystemMetrics(SM_CYSCREEN) - 80));
    applyPanelTheme(cfg.value("theme", "dark") != "light");
    SetWindowPos(panel, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);

    DWORD pop = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED;
    strip  = create(L"WayStrip", pop | WS_EX_NOACTIVATE, WS_POPUP, L"真眼");
    wc.lpszClassName = L"WayFX"; RegisterClass(&wc);
    wc.lpszClassName = L"WayWardHit"; RegisterClass(&wc);
    initFxPool(inst);
    mapWin = create(L"WayMap",   pop | WS_EX_NOACTIVATE, WS_POPUP, L"CtrlWard Map");
    mapPreview = create(L"WayMapPreview", pop | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, WS_POPUP, L"");
    wardPop = create(L"WayWardPop", pop, WS_POPUP, L"");
    layer  = create(L"WayLayer", pop, WS_POPUP, L"CtrlWard Cast");
    tip    = create(L"WayTip",   pop | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, WS_POPUP, L"");
    flash  = create(L"WayFlash", pop | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT, WS_POPUP, L"");

    tray.hWnd = hub; tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP; tray.uID = 1;
    tray.hIcon = wc.hIcon; tray.uCallbackMessage = iconMsg;
    wcscpy_s(tray.szTip, L"CtrlWard");
    Shell_NotifyIcon(NIM_ADD, &tray);

    if (!testing) {
        hookFg   = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, winEventProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        hookMin  = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr, winEventProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        hookSelection = SetWinEventHook(EVENT_OBJECT_SELECTION, EVENT_OBJECT_SELECTION, nullptr, winEventProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        hookName = SetWinEventHook(EVENT_OBJECT_NAMECHANGE, EVENT_OBJECT_NAMECHANGE, nullptr, winEventProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        RAWINPUTDEVICE rid{0x01, 0x02, RIDEV_INPUTSINK, hub};
        RegisterRawInputDevices(&rid, 1, sizeof(rid));
        content_tracker::start(hub);
    }

    update(); shortcuts();
    syncContentTracker();
    appUpdater.init(hub, binary());
    if (!testing && !labMode) {
        thread([]() { updater::cleanupOldTempDirs(); }).detach();
        if (cfg.value("autoUpdateCheck", true)) SetTimer(hub, 12, 6000, nullptr);
    }
    SetTimer(hub, 1, 8000, nullptr);
    SetTimer(hub, 4, 2000, nullptr);
    refreshPollTimer();
    if (wstring(arg) != L"--tray" && !labMode) toggle();
    if (testing) { SetTimer(hub, 9, 3500, nullptr); SetTimer(hub, 11, 17000, nullptr); }

    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessage(&msg); }
    appUpdater.stop();
    if (!testing) content_tracker::stop();
    closeTrackTargetsSharedMem();
    if (hookFg)   UnhookWinEvent(hookFg);
    if (hookMin)  UnhookWinEvent(hookMin);
    if (hookSelection) UnhookWinEvent(hookSelection);
    if (hookName) UnhookWinEvent(hookName);
    closePanel();
    flushPendingCfgWrite();
    shutdownFxPool();
    uiSurfaces.clear();
    shutdownSfx();
    shutdownSkinCaches();
    previewShotCache.clear();
    assets::shutdown();
    Shell_NotifyIcon(NIM_DELETE, &tray);
    CloseHandle(mutex);
    Gdiplus::GdiplusShutdown(token);
    return 0;
}
