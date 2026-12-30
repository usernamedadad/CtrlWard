#pragma once
#include "targets.h"
#include <atomic>
#include <mutex>
#include <thread>
#include <unordered_map>

// =========================================================================
// Live Read-Only UIA Content-Following Engine (Zero ScrollIntoView / Focus)
//   - Single persistent worker thread with reusable IUIAutomation instance
//   - Cached IUIAutomationElement handles + BuildUpdatedCache (~1.5ms/tick)
//   - Adaptive tracking during scroll / DOM expansion, automatic idle backoff
//   - Nested scroll-container clipping + DOM virtualization / recycling guards
//   - Strict (bookRevision, winVer, snapTitle) fencing against stale updates
// =========================================================================

inline POINT computeContentAnchorPoint(const RECT& nr, int offX, int offY, int refW, int refH, const RECT* clipRect = nullptr) {
    int cw = max(1, int(nr.right - nr.left));
    int ch = max(1, int(nr.bottom - nr.top));
    int dx = offX;
    if (refW > 0 && abs(cw - refW) > 6) {
        if (offX > refW) dx = cw + (offX - refW); // placed in margin to the right of comment text
        else if (offX >= 0) dx = int(std::round(offX * std::clamp(float(cw) / float(refW), 0.5f, 2.2f)));
    }
    int dy = offY;
    if (refH > 0 && abs(ch - refH) > 6) {
        if (offY >= 0 && offY <= refH) dy = int(std::round(offY * std::clamp(float(ch) / float(refH), 0.5f, 2.2f)));
        else if (offY > refH) dy = ch + (offY - refH);
    }
    POINT pt{nr.left + dx, nr.top + dy};
    if (clipRect && clipRect->right > clipRect->left + 40 && nr.left < clipRect->right - 12 && pt.x > clipRect->right - 18) {
        pt.x = clipRect->right - 18;
    }
    return pt;
}

struct TrackedWinSpec {
    HWND hwnd = nullptr;
    uint64_t winVer = 0;
    wstring snapTitle;
    ULONGLONG extensionAt = 0;
    string activeTab;
};

struct TrackedWardSpec {
    int wardIdx = -1;
    int itemIdx = -1; // -1 for single Stealth ward, >=0 for Group item
    bool isTrue = false;
    wstring pageUrl, tpUrl, quote, anchorId, anchorAuthor, anchorContext;
    int anchorOffX = 0, anchorOffY = 0, anchorW = 0, anchorH = 0;
    string tabKey;
    Picture picture;
};

struct TrackerSnapshot {
    uint64_t bookRevision = 0;
    uint64_t seq = 0;
    bool enabled = false;
    vector<TrackedWinSpec> windows;
    vector<TrackedWardSpec> wards;
};

struct ContentTrackItem {
    int wardIdx = -1;
    int itemIdx = -1;
    bool isTrue = false;
    bool visible = false;
    RECT contentRect{};
    RECT clipRect{};
    POINT pt{};
    int anchorOffX = 0, anchorOffY = 0, anchorW = 0, anchorH = 0;
};

struct ContentTrackUpdate {
    uint64_t bookRevision = 0;
    HWND hwnd = nullptr;
    uint64_t winVer = 0;
    wstring snapTitle;
    wstring url;
    RECT docBox{};
    bool urlKnown = false;
    vector<ContentTrackItem> items;
};

namespace content_tracker {

constexpr UINT WM_TRACK_UPDATE = WM_APP + 42;

inline mutex mtx;
inline TrackerSnapshot sharedSnap;
inline atomic<bool> running{false};
inline atomic<ULONGLONG> boostUntilMs{0};
inline atomic<HWND> notifyHub{nullptr};
inline atomic<int> dbgDocMs{0}, dbgLoopMs{0}, dbgFastHits{0}, dbgReacqHits{0}, dbgTicks{0};
inline HANDLE wakeEvent = nullptr;
inline thread worker;

inline void boost(ULONGLONG durationMs = 950) {
    ULONGLONG target = GetTickCount64() + durationMs;
    ULONGLONG prev = boostUntilMs.load(memory_order_relaxed);
    while (target > prev && !boostUntilMs.compare_exchange_weak(prev, target, memory_order_relaxed)) {}
    if (wakeEvent) SetEvent(wakeEvent);
}

// Chromium can defer its accessibility geometry until the next hit test.
// Keep refreshes local to the scrolling window and yield to real captures.
inline atomic<HWND> scrollWindow{nullptr};
inline atomic<ULONGLONG> scrollUntil{0};
inline atomic<int> captures{0};
struct CaptureScope {
    CaptureScope() { ++captures; }
    ~CaptureScope() { --captures; }
};
inline void scrolling(HWND window, DWORD duration = 650) {
    if (!window) return;
    const auto now = GetTickCount64();
    const auto prev = scrollUntil.load();
    if (scrollWindow.load() == window && prev > now + duration - 40) return;
    scrollWindow.store(window);
    scrollUntil.store(now + duration);
    boost(duration);
}
inline void refreshGeometry(HWND window, RECT box, unsigned phase) {
    LONG width = box.right - box.left, height = box.bottom - box.top;
    if (width < 32 || height < 32 || captures.load()) return;
    for (LONG x : {min(120L,width/3), width/2, width-width/4}) {
        POINT p{box.left+x, box.top+min(150L,height/2)+LONG(phase%min(50L,height/3))};
        if (GetAncestor(WindowFromPoint(p),GA_ROOT) != window) continue;
        Element ignored;
        ax->ElementFromPoint(p,&ignored);
        break;
    }
}

inline void sync(uint64_t bookRev, bool enabled, vector<TrackedWinSpec> wins, vector<TrackedWardSpec> wards) {
    {
        lock_guard<mutex> lk(mtx);
        sharedSnap.bookRevision = bookRev;
        sharedSnap.enabled = enabled;
        sharedSnap.windows = move(wins);
        sharedSnap.wards = move(wards);
        sharedSnap.seq++;
    }
    if (wakeEvent) SetEvent(wakeEvent);
}

struct TargetCache {
    int wardIdx = -1;
    int itemIdx = -1;
    wstring identityKey;
    Element node;
    Element container;
    Element scrollBox;
    ULONGLONG lastReacquireMs = 0;
    unsigned misses=0;
    ULONGLONG lastMetaCheckMs = 0;
    RECT lastRect{};
    POINT lastPt{-32000, -32000};
    bool lastVis = false;
    bool everSent = false;
};

struct WinCache {
    uint64_t lastBookRev = 0;
    uint64_t lastWinVer = 0;
    Element docElem;
    wstring lastUrl;
    bool lastUrlKnown = false;
    bool sentOnce = false;
    ULONGLONG lastPost = 0;
    unsigned phase = 0;
    vector<TargetCache> targets;
    vector<size_t> pageIndices;
    uint64_t matchedSeq=0;
    wstring matchedUrl;

    void clearTargets() { targets.clear(); pageIndices.clear(); matchedUrl.clear(); }
    void clearAll() { docElem.Reset(); lastUrl.clear(); lastUrlKnown = false; clearTargets(); }
};

inline wstring makeIdentityKey(const TrackedWardSpec& w) {
    return to_wstring(w.picture.slot)+L"|"+to_wstring(w.picture.count)+L"|"+w.picture.name+L"|"+to_wstring(w.wardIdx) + L":" + to_wstring(w.itemIdx) + L"|" + w.anchorId + L"|" + w.anchorAuthor + L"|" + w.quote +
           L"|" + to_wstring(w.anchorOffX) + L"," + to_wstring(w.anchorOffY);
}

inline void workerMain() {
    if (!startAX()) return;

    Ptr<IUIAutomationCacheRequest> docReq, nodeReq;
    ax->CreateCacheRequest(&docReq);
    if (docReq) {
        docReq->AddProperty(UIA_ValueValuePropertyId);
        docReq->AddProperty(UIA_BoundingRectanglePropertyId);
    }
    ax->CreateCacheRequest(&nodeReq);
    if (nodeReq) {
        nodeReq->AddProperty(UIA_NamePropertyId);
        nodeReq->AddProperty(UIA_BoundingRectanglePropertyId);
        nodeReq->AddProperty(UIA_IsOffscreenPropertyId);
    }

    unordered_map<HWND, WinCache> caches;
    ULONGLONG lastMotionMs = 0;

    TrackerSnapshot snap;
    while (running.load(memory_order_acquire)) {
        {
            lock_guard<mutex> lk(mtx);
            if(snap.seq!=sharedSnap.seq)snap=sharedSnap;
        }

        if (!snap.enabled || snap.windows.empty() || snap.wards.empty()) {
            caches.clear();
            WaitForSingleObject(wakeEvent, INFINITE);
            continue;
        }

        ULONGLONG now = GetTickCount64();
        bool boosted = (now < boostUntilMs.load(memory_order_relaxed)) || (lastMotionMs && now - lastMotionMs < 550);
        bool anyMotion = false;
        bool anyVisible = false;

        // Prune windows no longer tracked
        for (auto it = caches.begin(); it != caches.end();) {
            bool keep = any_of(snap.windows.begin(), snap.windows.end(), [&](const TrackedWinSpec& ws) { return ws.hwnd == it->first; });
            if (!keep || !IsWindow(it->first)) it = caches.erase(it);
            else ++it;
        }

        for (const auto& ws : snap.windows) {
            if (!running.load(memory_order_acquire)) break;
            HWND wh = ws.hwnd;
            if (!wh || !IsWindow(wh) || !IsWindowVisible(wh) || IsIconic(wh)) continue;

            auto& wc = caches[wh];
            bool resetNeeded = (wc.lastBookRev != snap.bookRevision || wc.lastWinVer != ws.winVer);
            if (resetNeeded) {
                wc.lastBookRev = snap.bookRevision;
                if(wc.lastWinVer!=ws.winVer)wc.docElem.Reset();
                wc.lastWinVer = ws.winVer;
                wc.sentOnce = false;
                // Keep docElem if same window; clear stale target bindings on book revision change
                wc.clearTargets();
            }

            // 1. Read document URL and viewport bounding rectangle (fast cached COM call!)
            ULONGLONG tTick0 = GetTickCount64();
            wstring docUrl;
            RECT docBox{};
            bool docOk = false;
            if (wc.docElem && docReq) {
                Element updatedDoc;
                if (SUCCEEDED(wc.docElem->BuildUpdatedCache(docReq.Get(), &updatedDoc)) && updatedDoc) {
                    VARIANT v{};
                    if (SUCCEEDED(updatedDoc->GetCachedPropertyValue(UIA_ValueValuePropertyId, &v)) && v.vt == VT_BSTR && v.bstrVal)
                        docUrl = v.bstrVal;
                    VariantClear(&v);
                    updatedDoc->get_CachedBoundingRectangle(&docBox);
                    if (isweb(docUrl) && docBox.right > docBox.left && docBox.bottom > docBox.top) docOk = true;
                }
            }
            if (!docOk) {
                Document d;
                if (d.read(wh, false)) {
                    wc.docElem = d.e;
                    docUrl = d.url;
                    docBox = d.box;
                    docOk = isweb(docUrl) && docBox.right > docBox.left && docBox.bottom > docBox.top;
                } else {
                    wc.docElem.Reset();
                }
            }
            dbgDocMs.store(int(GetTickCount64() - tTick0), memory_order_relaxed);

            bool urlChanged = (docOk != wc.lastUrlKnown) || (docOk && docUrl!=wc.lastUrl && normalizePageUrl(docUrl) != normalizePageUrl(wc.lastUrl));
            if (urlChanged) {
                wc.clearTargets();
                wc.lastUrl = docOk ? docUrl : L"";
                wc.lastUrlKnown = docOk;
                wc.sentOnce = false;
            }

            if (!docOk) {
                if (urlChanged || !wc.sentOnce) {
                    wc.sentOnce = true;
                    if (HWND targetHub = notifyHub.load(memory_order_acquire)) {
                        auto* upd = new ContentTrackUpdate();
                        upd->bookRevision = snap.bookRevision;
                        upd->hwnd = wh;
                        upd->winVer = ws.winVer;
                        upd->snapTitle = ws.snapTitle;
                        upd->urlKnown = false;
                        if (!PostMessage(targetHub, WM_TRACK_UPDATE, 0, (LPARAM)upd)) delete upd;
                    }
                }
                continue;
            }

            // A snapshot is immutable. Keep indices (never pointers) until the
            // tab, ward snapshot or URL changes. Geometry still refreshes every tick.
            auto& page=wc.pageIndices;
            if(wc.matchedSeq!=snap.seq || wc.matchedUrl!=docUrl){
                page.clear();
                for(size_t i=0;i<snap.wards.size() && page.size()<6;++i){
                    const auto& w=snap.wards[i];
                    if(!w.tabKey.empty() && w.tabKey!=ws.activeTab)continue;
                    if(sameWebPageUrl(docUrl,w.pageUrl,w.tpUrl))page.push_back(i);
                }
                wc.targets.resize(page.size());
                for(size_t i=0;i<page.size();++i){
                    const auto& w=snap.wards[page[i]];
                    auto key=makeIdentityKey(w);
                    auto& tc=wc.targets[i];
                    if(tc.identityKey!=key){
                        tc=TargetCache{};
                        tc.wardIdx=w.wardIdx;
                        tc.itemIdx=w.itemIdx;
                        tc.identityKey=move(key);
                        wc.sentOnce=false;
                    }
                }
                wc.matchedSeq=snap.seq;
                wc.matchedUrl=docUrl;
            }

            const bool streaming = ws.extensionAt && now >= ws.extensionAt && now - ws.extensionAt < 1800;
            if (!streaming && !page.empty() && wh == scrollWindow.load() && now < scrollUntil.load())
                refreshGeometry(wh, docBox, wc.phase++);
            Document docWrap;
            docWrap.e = wc.docElem;
            docWrap.url = docUrl;
            docWrap.box = docBox;

            auto* upd = new ContentTrackUpdate();
            upd->bookRevision = snap.bookRevision;
            upd->hwnd = wh;
            upd->winVer = ws.winVer;
            upd->snapTitle = ws.snapTitle;
            upd->url = docUrl;
            upd->docBox = docBox;
            upd->urlKnown = true;

            bool needPost = !wc.sentOnce || urlChanged;

            for (size_t i = 0; i < page.size(); i++) {
                const auto& w = snap.wards[page[i]];
                auto& tc = wc.targets[i];
                bool vis = false;
                RECT nr{};
                RECT clipRect = docBox;
                POINT pt{};

                // Fast-path: read cached UIA element handle in 1 cross-process COM call!
                bool handleOk = false;
                BOOL offscreen = TRUE;
                if (tc.node && nodeReq) {
                    Element updated;
                    if (SUCCEEDED(tc.node->BuildUpdatedCache(nodeReq.Get(), &updated)) && updated) {
                        VARIANT vn{};
                        wstring curName;
                        if (SUCCEEDED(updated->GetCachedPropertyValue(UIA_NamePropertyId, &vn)) && vn.vt == VT_BSTR && vn.bstrVal)
                            curName = trim(vn.bstrVal);
                        VariantClear(&vn);
                        updated->get_CachedBoundingRectangle(&nr);
                        updated->get_CachedIsOffscreen(&offscreen);
                        const bool sameNode=w.picture ? (w.picture.whole() && tc.container) ||
                            (curName.size()>160?wstring():curName)==w.picture.name : curName==w.quote;
                        if (sameNode) {
                            handleOk = true;
                            dbgFastHits.fetch_add(1, memory_order_relaxed);
                            // Virtualized list safety: periodically re-verify author/anchorId on container if node jumped or aged
                            bool jumped = abs(nr.top - tc.lastRect.top) > 140 || abs(nr.left - tc.lastRect.left) > 140;
                            if (tc.container && (!w.anchorId.empty() || !w.anchorAuthor.empty() || !w.anchorContext.empty()) &&
                                (jumped || (now - tc.lastMetaCheckMs > (boosted ? 140 : 450)))) {
                                if (!verifyContainerMatch(tc.container.Get(), docUrl, w.quote, w.anchorId, w.anchorAuthor, w.anchorContext)) {
                                    handleOk = false;
                                } else {
                                    tc.lastMetaCheckMs = now;
                                }
                            }
                        }
                    }
                    if (!handleOk) {
                        tc.node.Reset();
                        tc.container.Reset();
                        tc.scrollBox.Reset();
                    }
                }

                // Slow re-acquire path (throttled so offscreen items don't burn CPU)
                if (!handleOk) {
                    // Do not keep scanning a dormant document for unloaded replies.
                    ULONGLONG gap = boosted ? 110 : min(1800u,340u*(1+tc.misses));
                    if (!tc.lastReacquireMs || now - tc.lastReacquireMs >= gap) {
                        tc.lastReacquireMs = now;
                        tc.misses=min(tc.misses+1,5u);
                        dbgReacqHits.fetch_add(1, memory_order_relaxed);
                        if (docWrap.findAnchorReadOnly(w.quote, w.anchorId, w.anchorAuthor, w.anchorContext, tc.node, tc.container, tc.scrollBox)) {
                            if(w.picture && tc.container)tc.node=w.picture.whole()?tc.container:
                                resolvePicture(pictures(tc.container,docUrl),w.picture);
                            tc.lastMetaCheckMs = now;
                            if (tc.node && nodeReq) {
                                tc.misses=0;
                                Element updated;
                                if (SUCCEEDED(tc.node->BuildUpdatedCache(nodeReq.Get(), &updated)) && updated) {
                                    updated->get_CachedBoundingRectangle(&nr);
                                    updated->get_CachedIsOffscreen(&offscreen);
                                    handleOk = true;
                                }
                            }
                        }
                    }
                }

                if (handleOk) {
                    if (tc.scrollBox) {
                        RECT scRect{};
                        if (SUCCEEDED(tc.scrollBox->get_CurrentBoundingRectangle(&scRect)) && scRect.right > scRect.left && scRect.bottom > scRect.top) {
                            IntersectRect(&clipRect, &clipRect, &scRect);
                        }
                    }
                    bool rectValid = (nr.right > nr.left && nr.bottom > nr.top);
                    RECT inter{};
                    bool overlaps = rectValid && IntersectRect(&inter, &clipRect, &nr);
                    pt = computeContentAnchorPoint(nr, w.anchorOffX, w.anchorOffY, w.anchorW, w.anchorH, &clipRect);
                    bool anchorInClip = (pt.y >= clipRect.top + 4 && pt.y <= clipRect.bottom - 4 &&
                                         pt.x >= clipRect.left + 4 && pt.x <= clipRect.right - 4);
                    // Wait: if the comment box is partially visible at top/bottom edge of viewport and ward was dropped
                    // near the middle of the comment, hide as soon as the anchor point itself exits clipRect!
                    vis = !offscreen && overlaps && anchorInClip;
                    if (vis) anyVisible = true;
                }

                bool moved = vis && tc.lastVis && (abs(pt.x - tc.lastPt.x) >= 1 || abs(pt.y - tc.lastPt.y) >= 1);
                bool rectMoved = handleOk && (nr.left != tc.lastRect.left || nr.top != tc.lastRect.top ||
                                              nr.right != tc.lastRect.right || nr.bottom != tc.lastRect.bottom);
                if (moved || rectMoved || vis != tc.lastVis) {
                    anyMotion = true;
                    lastMotionMs = now;
                }
                if (!tc.everSent || vis != tc.lastVis || moved || (vis && rectMoved)) {
                    needPost = true;
                }
                tc.everSent = true;
                tc.lastVis = vis;
                if (handleOk) tc.lastRect = nr;
                if (vis) tc.lastPt = pt;

                upd->items.push_back({w.wardIdx, w.itemIdx, w.isTrue, vis, nr, clipRect, pt,
                                      w.anchorOffX, w.anchorOffY, w.anchorW, w.anchorH});
            }

            // Reconcile even if the last UIA change was suppressed by an extension sample.
            if (needPost || now - wc.lastPost > 750) {
                wc.lastPost = now;
                wc.sentOnce = true;
                if (HWND targetHub = notifyHub.load(memory_order_acquire)) {
                    if (!PostMessage(targetHub, WM_TRACK_UPDATE, 0, (LPARAM)upd)) delete upd;
                } else {
                    delete upd;
                }
            } else {
                delete upd;
            }
            dbgLoopMs.store(int(GetTickCount64() - tTick0), memory_order_relaxed);
            dbgTicks.fetch_add(1, memory_order_relaxed);
        }

        ULONGLONG sleepMs = 240;
        if (anyMotion || (GetTickCount64() < boostUntilMs.load(memory_order_relaxed)) || (lastMotionMs && GetTickCount64() - lastMotionMs < 450))
            sleepMs = 14;
        else if (anyVisible)
            sleepMs = 110;
        WaitForSingleObject(wakeEvent, DWORD(sleepMs));
    }

    caches.clear();
    nodeReq.Reset();
    docReq.Reset();
    ax.Reset();
    winrt::uninit_apartment();
}

inline void start(HWND hubWin) {
    notifyHub.store(hubWin, memory_order_release);
    if (running.exchange(true)) return;
    wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    worker = thread(workerMain);
}

inline void stop() {
    if (!running.exchange(false)) return;
    if (wakeEvent) SetEvent(wakeEvent);
    if (worker.joinable()) worker.join();
    if (wakeEvent) { CloseHandle(wakeEvent); wakeEvent = nullptr; }
    notifyHub.store(nullptr, memory_order_release);
}

} // namespace content_tracker
