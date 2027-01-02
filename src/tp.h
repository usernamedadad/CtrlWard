#pragma once
#include "store.h"

inline bool matching(HWND h, const Ward& w, Document& d, bool retry = false) {
    bool edge = false;
    wstring bexe;
    if (!browser(h, edge, &bexe)) return false;
    if (!w.appName.empty() && fs::path(w.appName).extension() == L".exe") {
        if (_wcsicmp(fs::path(bexe).filename().c_str(), fs::path(w.appName).filename().c_str()) != 0) return false;
    } else if (w.edge != edge) {
        return false;
    }
    return d.read(h, retry) && browsertabs::linked(w,d.url);
}

#ifdef CTRLWARD_ISOLATED_FIXTURE
inline HWND fixtureWindow = nullptr;
#endif
inline HWND findWeb(const Ward& w, Document& d, bool allowRetry = false) {
    auto scan = [&]() -> HWND {
        for (auto h : topWindows()) {
#ifdef CTRLWARD_ISOLATED_FIXTURE
            if (h!=fixtureWindow) continue;
#endif
            Document candidate;
            if (matching(h, w, candidate, false)) { d = move(candidate); return h; }
#ifdef WARD_TEST
            wchar_t t[256]{}; GetWindowTextW(h, t, 256);
            if (wstring(t).starts_with(L"WardFixture")) {
                bool ed;
                fwprintf(stderr, L"browser %d edge %d node %d url=%ls expected=%ls\n", browser(h, ed), w.edge, !!candidate.e, candidate.url.c_str(), w.url.c_str());
            }
#endif
        }
        return nullptr;
    };
    if (HWND found = scan()) return found;
    if (allowRetry && tpwork::wait(65)) return scan();
    return nullptr;
}

inline bool openWeb(const Ward& w, const wstring& overrideUrl = L"") {
    if(tpwork::cancelled())return false;
#ifdef CTRLWARD_ISOLATED_FIXTURE
    return false; // The fixture owns the browser process. Never open a default profile.
#endif
    const wstring& targetUrl = overrideUrl.empty() ? w.url : overrideUrl;
    if (!isweb(targetUrl)) return false;
    // Open as a fast tab in the existing browser window instead of spawning a heavy new window.
    wstring args = L"\"" + targetUrl + L"\"";
    if (!w.appName.empty() && fs::path(w.appName).extension() == L".exe" && GetFileAttributesW(w.appName.c_str()) != INVALID_FILE_ATTRIBUTES) {
        return (INT_PTR)ShellExecuteW(nullptr, L"open", w.appName.c_str(), args.c_str(), nullptr, SW_SHOWNORMAL) > 32;
    }
    wstring sub = w.edge ? L"\\Microsoft\\Edge\\Application\\msedge.exe" : L"\\Google\\Chrome\\Application\\chrome.exe";
    for (auto var : {L"ProgramW6432", L"ProgramFiles(x86)", L"LocalAppData"}) {
        wchar_t root[4096]{};
        if (!GetEnvironmentVariableW(var, root, 4096)) continue;
        auto p = wstring(root) + sub;
        if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
#ifdef WARD_TEST
        args = L"--user-data-dir=\"" + fs::current_path().wstring() + (w.edge ? L"\\edge" : L"\\chrome") + L"\" --no-first-run --disable-extensions --autoplay-policy=no-user-gesture-required --app=" + targetUrl;
#endif
        return (INT_PTR)ShellExecuteW(nullptr, L"open", p.c_str(), args.c_str(), nullptr, SW_SHOWNORMAL) > 32;
    }
    return false;
}

inline HWND findAppWindow(const Ward& w, bool& exactTitle) {
    exactTitle = false;
    HWND best = nullptr;
    int bestScore = 0;
    wstring targetExe = w.url.starts_with(L"uwp://") ? L"" : w.url;
    bool tied = false;
    wstring targetAumid = !w.aumid.empty() ? w.aumid : (w.url.starts_with(L"uwp://") ? w.url.substr(6) : L"");

    for (auto h : topWindows()) {
        BOOL cloaked = 0;
        DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
        if (cloaked) continue;
        RECT wr{}; GetWindowRect(h, &wr);
        if (!IsIconic(h) && (wr.right - wr.left < 80 || wr.bottom - wr.top < 60)) continue;

        wstring cExe, cAumid;
        realAppProcess(h, cExe, cAumid);
        int score = 0;
        if (!targetAumid.empty() && !cAumid.empty() && !_wcsicmp(targetAumid.c_str(), cAumid.c_str())) score += 110;
        else if (!targetExe.empty() && !cExe.empty() && !_wcsicmp(targetExe.c_str(), cExe.c_str())) score += 100;
        if (score == 0) continue;

        wchar_t cls[128]{}; GetClassNameW(h, cls, 128);
        if (!w.winClass.empty() && w.winClass == cls) score += 35;

        wchar_t tbuf[512]{}; GetWindowTextW(h, tbuf, 512);
        wstring title = trim(tbuf);
        bool ex = false;
        if (!w.name.empty() && !title.empty()) {
            if (title == w.name) { score += 120; ex = true; }
            else if (title.find(w.name) != wstring::npos || w.name.find(title) != wstring::npos) score += 60;
            else {
                // Match shared trailing workspace suffix (e.g. "- CtrlWard - Visual Studio Code")
                auto dashA = w.name.find(L" - "), dashB = title.find(L" - ");
                if (dashA != wstring::npos && dashB != wstring::npos && w.name.substr(dashA) == title.substr(dashB))
                    score += 55;
            }
        }
        if (score > bestScore) { bestScore = score; best = h; exactTitle = ex; tied = false; }
        else if (score == bestScore) tied = true;
    }
    if (tied) exactTitle = false;
    return bestScore >= 70 ? best : nullptr;
}

inline bool launchApp(const Ward& w) {
    wstring aumid = !w.aumid.empty() ? w.aumid : (w.url.starts_with(L"uwp://") ? w.url.substr(6) : L"");
    if (!aumid.empty()) {
        Ptr<IApplicationActivationManager> mgr;
        if (SUCCEEDED(CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&mgr)))) {
            DWORD pid = 0;
            if (SUCCEEDED(mgr->ActivateApplication(aumid.c_str(), nullptr, AO_NONE, &pid))) return true;
        }
    }
    if (!w.url.empty() && !w.url.starts_with(L"uwp://") && GetFileAttributesW(w.url.c_str()) != INVALID_FILE_ATTRIBUTES) {
        return (INT_PTR)ShellExecuteW(nullptr, L"open", w.url.c_str(), nullptr, nullptr, SW_SHOWNORMAL) > 32;
    }
    return false;
}

inline wstring windowTP(const Ward& w, RECT& mark, HWND preFound = nullptr, bool preExact = false) {
    bool exact = false;
    HWND h = nullptr;
    if (preFound && IsWindow(preFound) && IsWindowVisible(preFound)) {
        h = preFound;
        exact = preExact;
    }
    if (!h) h = findAppWindow(w, exact);
    if(tpwork::cancelled())return {};
    if (!h) {
        if (!launchApp(w)) return L"未找到目标窗口且无法重新启动应用";
        auto deadline = GetTickCount64() + 8000;
        while (!h && GetTickCount64() < deadline && tpwork::wait(200)) h = findAppWindow(w, exact);
    }
    if (!h) return L"应用已启动，但未检测到主窗口";
    if(tpwork::cancelled())return {};
    bool raised = focusWindow(h);
    mark = {};
    // Gracefully handle legacy closed-source client comment wards at reliable window level
    // without fragile 15-30s search-box RPA or 10,000-node UIA crawls.
    if (!w.clientKey.empty()) {
        if (w.maximized && !IsZoomed(h)) ShowWindow(h, SW_MAXIMIZE);
        if (!raised && GetForegroundWindow() != h) return L"已定位客户端窗口，请切换查看";
        return !w.shot.empty() ? L"已切回客户端窗口，可在工作台查看原评论截图" : L"已切回客户端窗口";
    }
    if (!exact) return L"已打开应用，未能唯一确认原窗口";
    if (w.maximized && !IsZoomed(h)) ShowWindow(h, SW_MAXIMIZE);

    // Older archives stored either a control name or the media title in quote.
    bool legacy = w.duration > 0 && w.mediaTitle.empty();
    if (w.duration > 0) {
        auto title = legacy ? w.quote : w.mediaTitle;
        auto stem = w.url.starts_with(L"uwp://") ? wstring{} : fs::path(w.url).stem().wstring();
        if (stem.empty() || title.empty() ||
            mediaForApp(stem, w.name, title, w.at, w.duration).title.empty())
            return L"已打开窗口，未确认原视频和时间点";
    }
    if (!legacy && !w.quote.empty()) {
        auto missing=L"已打开窗口，未找到原文或控件";
        Element root;
        if (!ax || FAILED(ax->ElementFromHandle(h, &root)) || !root) return missing;
        VARIANT v{}; v.vt = VT_BSTR; v.bstrVal = SysAllocString(w.quote.c_str());
        Ptr<IUIAutomationCondition> cond;
        auto hr=ax->CreatePropertyCondition(UIA_NamePropertyId, v, &cond);
        VariantClear(&v);
        if (FAILED(hr) || !cond) return missing;
        Ptr<IUIAutomationElementArray> matches;
        int count=0;
        if (FAILED(root->FindAll(TreeScope_Descendants, cond.Get(), &matches)) || !matches ||
            FAILED(matches->get_Length(&count)) || !count) return missing;
        if (count!=1) return L"已打开窗口，存在多处相同内容，无法唯一定位";
        Element node;
        if (FAILED(matches->GetElement(0,&node)) || !node) return missing;
        Ptr<IUIAutomationScrollItemPattern> sc;
        if (SUCCEEDED(node->GetCurrentPatternAs(UIA_ScrollItemPatternId, IID_PPV_ARGS(&sc))) && sc) {
            sc->ScrollIntoView();
            Sleep(80);
        }
        RECT wr{},nr{},visible{};
        BOOL off=TRUE;
        wchar_t title[512]{};GetWindowTextW(h,title,512);
        if (!GetWindowRect(h,&wr) || FAILED(node->get_CurrentIsOffscreen(&off)) || off ||
            FAILED(node->get_CurrentBoundingRectangle(&nr)) || !IntersectRect(&visible,&wr,&nr) ||
            trim(title)!=w.name || trim(prop(node.Get(),UIA_NamePropertyId))!=w.quote) return missing;
        if (GetForegroundWindow()==h) mark=visible;
    }
    if (!raised && GetForegroundWindow() != h) return L"已定位，请切换到目标窗口";
    return {};
}

#include "xreply.h"

inline bool isXReplyTarget(const Ward& w) {
    if (w.kind == Page) return !xId(w.anchorId).empty() && sameReplyPage(w.anchorId,w.url);
    return w.kind == Quote && (w.pageUrl.starts_with(L"https://x.com/") || w.url.starts_with(L"https://x.com/"));
}
struct PreparedTarget {
    HWND hwnd = nullptr;
    bool exactApp = false;
    bool foundWeb = false;
    bool foundFile = false;
};

// Non-destructive read-only lookup run concurrently during the 560ms TP beam channel!
inline PreparedTarget prepareTeleport(const Ward& w) {
    PreparedTarget prep{};
    if (w.kind == File || w.kind == Folder) {
        auto a = GetFileAttributesW(w.url.c_str());
        prep.foundFile = (a != INVALID_FILE_ATTRIBUTES);
        if (prep.foundFile && w.kind == Folder) {
            for (auto h : topWindows()) {
                wchar_t c[64]{}; GetClassNameW(h, c, 64);
                if (!wcscmp(c, L"CabinetWClass") && explorerPath(h, false) == w.url) { prep.hwnd = h; break; }
            }
        }
        return prep;
    }
    if (w.kind == AppWin) {
        prep.hwnd = findAppWindow(w, prep.exactApp);
        return prep;
    }
    if(isXReplyTarget(w))return prep;
    if(!w.tabKey.empty())return prep;
    Document d;
    prep.hwnd = findWeb(w, d, false);
    prep.foundWeb = (prep.hwnd != nullptr);
    return prep;
}

inline wstring teleport(const Ward& w, RECT& mark, const PreparedTarget* prep = nullptr,string* landing=nullptr) {
    if (w.kind == File || w.kind == Folder) {
        if (prep && prep->hwnd && IsWindow(prep->hwnd) && w.kind == Folder && explorerPath(prep->hwnd, false) == w.url) {
            focusWindow(prep->hwnd);
            return {};
        }
        return fileTP(w);
    }
    if (w.kind == AppWin) return windowTP(w, mark, prep ? prep->hwnd : nullptr, prep ? prep->exactApp : false);
    if(isXReplyTarget(w))
        return xReplyTP(w,mark,landing);
    Document d; HWND h = nullptr;
    auto source=browsertabs::recall(w,topWindows());
    if(!source.failure.empty())return source.failure;
    if(source.window){
        if(!matching(source.window,w,d,false) && !matching(source.window,w,d,true))return L"原标签页已切换";
        h=source.window;
    }
    // Re-verify any pre-found browser window right before activating/scrolling/seeking!
    if (!h && prep && prep->foundWeb && prep->hwnd && IsWindow(prep->hwnd) && matching(prep->hwnd, w, d, false)) {
        h = prep->hwnd;
    }
    if (!h) h = findWeb(w, d, true);
    bool reopened = false;
    bool reopenedWithTime = false;
    if (!h) {
        reopened = true;
        wstring timedUrl = (w.kind == Movie && w.at >= 1.0) ? videoUrlAtTime(w.url, w.at) : L"";
        reopenedWithTime = !timedUrl.empty();
        if (!openWeb(w, timedUrl)) return L"浏览器启动失败";
        if(!tpwork::wait(180))return {};
        auto deadline = GetTickCount64() + 11000;
        while (!h && GetTickCount64() < deadline) {
            h = findWeb(w, d, false);
            if (!h && !tpwork::wait(150)) return {};
        }
    }
    if(tpwork::cancelled())return {};
    if (!h) return L"无法确认原网址";
#ifdef CTRLWARD_ISOLATED_FIXTURE
    bool raised = false; // Never focus an integration test window.
#else
    bool raised = focusWindow(h);
#endif
    if (w.kind == Movie) {
        bool found = false;
        auto stem = (!w.appName.empty() && fs::path(w.appName).extension() == L".exe")
            ? fs::path(w.appName).stem().wstring()
            : (w.edge ? L"edge" : L"chrome");
        // Recheck the tab before any seek. Do not seek repeatedly while buffering.
        bool switched = false, attempted = false;
        auto current = [&]() {
            Document live;
            if (!matching(h,w,live,false)) return false;
            d.title = live.title;
            return true;
        };
        auto guard = [&]() { attempted = true; switched = !current(); return !switched; };
        auto deadline = GetTickCount64() + (reopened ? (reopenedWithTime ? 4500 : 7200) : 3600);
        for (;;) {
            if (tpwork::cancelled()) return {};
            auto m = mediaForApp(stem, d.title, w.quote, w.at, w.duration, false, guard, tpwork::cancelled);
            if (tpwork::cancelled()) return {};
            if (switched || (m.valid && !current())) return L"未能确认原视频页面";
            if (m.valid) { found = true; break; }
            if (attempted || GetTickCount64() >= deadline) break;
            if (!tpwork::wait(300)) return {};
            if (!current()) return L"未能确认原视频页面";
        }
        if (!found) {
            int sec = max(0, int(w.at));
            wstring ts = to_wstring(sec / 60) + L":" + (sec % 60 < 10 ? L"0" : L"") + to_wstring(sec % 60);
            return L"已打开视频页，未确认播放进度 " + ts;
        }
    }
    if (w.kind == Quote) {
        auto limit = GetTickCount64() + 9000;
        bool fresh = (d.e && browsertabs::linked(w, d.url));
        bool seen = false;
        for (;;) {
            // Re-verify document URL before scrolling/locating!
            if (!fresh && !matching(h, w, d, false)) return L"页面已切换，未能确认原网址";
            fresh = false;
            auto reason = d.locate(w.quote, mark, w.anchorId, w.anchorAuthor, w.anchorContext,-1,false,w.picture);
            if (reason.empty()) break;
            if (reason==L"未确认原文可见") {
                // Chromium can invalidate the text node as a background tab
                // becomes visible. Reacquire the document on the same tab.
                if (GetTickCount64() >= limit || w.picture)
                    return L"已找到原文，未能滚动到可见位置";
                if(!seen)limit=min(limit,GetTickCount64()+3200);
                seen = true;
                if (!tpwork::wait(120)) return {};
                if (source.window && !w.tabKey.empty()) {
                    auto active = browsertabs::entries(h, true);
                    if (active.size()!=1 || active.front().id!=w.tabKey) return L"原标签页已切换";
                }
                d = Document{};
                continue;
            }
            if (reason.starts_with(L"有重复")) return reason;
            if (GetTickCount64() >= limit)
                return seen ? L"已找到原文，页面更新后无法确认位置" : reason;
            if(!tpwork::wait(220))return {};
        }
    }
    if(!source.window)browsertabs::landing(h,w,landing);
    if (!raised && GetForegroundWindow() != h) return L"已定位，请切换到目标窗口";
    return {};
}
