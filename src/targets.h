#pragma once
#include <windows.h>
#include <atomic>
// Only the TP worker observes cancellation. Capture and tracking workers stay independent.
namespace tpwork {
inline std::atomic<bool> stop{false};
inline thread_local bool active=false;
inline std::atomic<HWND> replyWindow{nullptr};
struct ReplyWatch {
    explicit ReplyWatch(HWND window){replyWindow.store(window);}
    ~ReplyWatch(){replyWindow.store(nullptr);}
};
inline void userScroll(HWND window){
    if(window && replyWindow.load()==window)stop.store(true);
}
inline bool cancelled(){return active && stop.load();}
inline bool wait(DWORD ms){
    while(ms && !cancelled()){DWORD part=ms>50?50:ms;Sleep(part);ms-=part;}
    return !cancelled();
}
}
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <exdisp.h>
#include <UIAutomation.h>
#include <dwmapi.h>
#include <appmodel.h>
#include <wrl/client.h>
#include <winrt/base.h>
#include <vector>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <cmath>
#include "media.h"
using namespace std;
template<class T> using Ptr = Microsoft::WRL::ComPtr<T>;
namespace fs = std::filesystem;
using Element = Ptr<IUIAutomationElement>;
using Range = Ptr<IUIAutomationTextRange>;
inline thread_local Ptr<IUIAutomation> ax; // isolated per worker thread (zero cross-thread COM race)

inline bool startAX() {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    if (FAILED(CoCreateInstance(CLSID_CUIAutomation8, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&ax)))) return false;
    Ptr<IUIAutomation2> opts;
    if (SUCCEEDED(ax.As(&opts))) { opts->put_ConnectionTimeout(1100); opts->put_TransactionTimeout(1800); }
    return true;
}

enum Kind { Page, Quote, Movie, File, Folder, Group, AppWin };

// An image is an attachment of a verified post, not its text or a saved screen coordinate.
struct Picture {
    int slot=0, count=0; // one-based, zero for text
    wstring name;
    // Some inline players expose only their comment. Frame that verified region.
    bool whole() const {return slot==-1 && count==0;}
    explicit operator bool() const { return whole() || (slot>0 && slot<=count && count<=24); }
    bool operator==(const Picture&) const = default;
};
struct Ward {
    Picture picture;
    string uid;
    string tabKey;
    wstring tabLabel;
    Kind kind = Page;
    wstring name, url, pageUrl, quote;
    bool edge = false;
    double at = 0, duration = 0;
    vector<Ward> items;
    long long expires = 0;
    long long removed = 0, created = 0;
    bool pinned = false;
    wstring note;
    string shot;
    RECT layout{};
    // Universal window anchor metadata (Ward Anything / Ward Your Window)
    wstring winClass, appName, aumid, mediaTitle, clientKey;
    int relX = -1, relY = -1;
    bool maximized = false;
    bool stay = false;
    // Webpage content / comment anchor metadata (live content-following)
    wstring anchorId, anchorAuthor, anchorContext;
    int anchorOffX = 0, anchorOffY = 0, anchorW = 0, anchorH = 0;
    bool hasContentAnchor = false;
    int viewY = -1; // Text top position in the original viewport, in ten-thousandths.
};

inline wstring trim(wstring s) {
    auto a = s.find_first_not_of(L" \t\r\n\u00a0");
    return a == wstring::npos ? L"" : s.substr(a, s.find_last_not_of(L" \t\r\n\u00a0") - a + 1);
}
inline wstring take(BSTR s) { wstring r = s ? s : L""; SysFreeString(s); return r; }
inline wstring prop(IUIAutomationElement* e, PROPERTYID p) {
    VARIANT val{}; wstring r;
    if (e && SUCCEEDED(e->GetCurrentPropertyValue(p, &val)) && val.vt == VT_BSTR && val.bstrVal) r = val.bstrVal;
    VariantClear(&val); return r;
}
inline wstring text(Range r, int n = 400) {
    BSTR b = nullptr; if (r) r->GetText(n, &b); return take(b);
}
inline wstring exeFromPid(DWORD pid, wstring* outAumid = nullptr) {
    HANDLE ph = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!ph) return {};
    wchar_t s[2048]{}; DWORD n = size(s);
    QueryFullProcessImageNameW(ph, 0, s, &n);
    if (outAumid) {
        UINT32 alen = 0;
        if (GetApplicationUserModelId(ph, &alen, nullptr) == ERROR_INSUFFICIENT_BUFFER && alen > 1 && alen < 512) {
            wstring buf(alen, L'\0');
            if (GetApplicationUserModelId(ph, &alen, buf.data()) == ERROR_SUCCESS) {
                while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
                *outAumid = buf;
            }
        }
    }
    CloseHandle(ph);
    return s;
}
inline wstring exe(HWND h) {
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    return exeFromPid(pid);
}
inline void realAppProcess(HWND h, wstring& exePath, wstring& aumid) {
    DWORD hostPid = 0; GetWindowThreadProcessId(h, &hostPid);
    exePath = exeFromPid(hostPid, &aumid);
    auto fn = fs::path(exePath).filename().wstring();
    if (!_wcsicmp(fn.c_str(), L"ApplicationFrameHost.exe")) {
        struct Probe { DWORD host; DWORD found; } pr{hostPid, 0};
        EnumChildWindows(h, [](HWND child, LPARAM lp) -> BOOL {
            auto* pr = (Probe*)lp;
            DWORD pid = 0; GetWindowThreadProcessId(child, &pid);
            if (pid && pid != pr->host) { pr->found = pid; return FALSE; }
            return TRUE;
        }, (LPARAM)&pr);
        if (pr.found) {
            wstring childAumid;
            wstring childExe = exeFromPid(pr.found, &childAumid);
            if (!childExe.empty()) exePath = childExe;
            if (!childAumid.empty()) aumid = childAumid;
        }
    }
}

inline wstring versionDescription(const wstring& path) {
    if (path.empty()) return {};
    DWORD dummy = 0, sz = GetFileVersionInfoSizeW(path.c_str(), &dummy);
    if (!sz || sz > 1024 * 1024) return {};
    vector<BYTE> buf(sz);
    if (!GetFileVersionInfoW(path.c_str(), 0, sz, buf.data())) return {};
    struct LangCP { WORD lang, cp; } *tr = nullptr;
    UINT tlen = 0;
    if (VerQueryValueW(buf.data(), L"\\VarFileInfo\\Translation", (void**)&tr, &tlen) && tr && tlen >= 4) {
        wchar_t key[96]{};
        for (auto field : {L"ProductName", L"FileDescription"}) {
            swprintf_s(key, L"\\StringFileInfo\\%04x%04x\\%s", tr[0].lang, tr[0].cp, field);
            wchar_t* val = nullptr; UINT vlen = 0;
            if (VerQueryValueW(buf.data(), key, (void**)&val, &vlen) && val && vlen > 1) {
                wstring s = trim(val);
                if (!s.empty() && s.size() <= 40 && s != L"Microsoft® Windows® Operating System") return s;
            }
        }
    }
    return {};
}

inline wstring friendlyAppName(const wstring& exePath) {
    auto stem = fs::path(exePath).stem().wstring();
    auto low = stem; transform(low.begin(), low.end(), low.begin(), ::towlower);
    if (low == L"code" || low == L"code - insiders") return L"VS Code";
    if (low == L"windowsterminal" || low == L"wt") return L"Windows Terminal";
    if (low == L"msedge") return L"Edge";
    if (low == L"chrome") return L"Chrome";
    if (low == L"firefox") return L"Firefox";
    if (low == L"brave") return L"Brave";
    if (low == L"arc") return L"Arc";
    if (low == L"winword") return L"Word";
    if (low == L"excel") return L"Excel";
    if (low == L"powerpnt") return L"PowerPoint";
    if (low == L"wechat" || low == L"weixin") return L"微信";
    if (low == L"qq") return L"QQ";
    if (low == L"cloudmusic") return L"网易云音乐";
    if (low == L"qqmusic") return L"QQ音乐";
    if (low == L"explorer") return L"资源管理器";
    if (low == L"哔哩哔哩" || low == L"bilibili") return L"哔哩哔哩";
    if (low == L"douyin") return L"抖音";
    if (low.starts_with(L"potplayer")) return L"PotPlayer";
    if (low == L"vlc") return L"VLC";
    if (low == L"spotify") return L"Spotify";
    auto desc = versionDescription(exePath);
    if (!desc.empty()) return desc;
    return stem.empty() ? L"桌面窗口" : stem;
}

inline bool isweb(const wstring& s) {
    return (s.starts_with(L"https://") || s.starts_with(L"http://")) && s.find_first_of(L"\"\r\n\t ") == wstring::npos;
}
inline bool isBrowserInternalOrLocalUrl(const wstring& s) {
    wstring low = trim(s);
    transform(low.begin(), low.end(), low.begin(), ::towlower);
    return low.starts_with(L"file://") || low.starts_with(L"edge://") || low.starts_with(L"chrome://") ||
           low.starts_with(L"about:") || low.starts_with(L"chrome-extension://") ||
           low.starts_with(L"extension://") || low.starts_with(L"devtools://") ||
           low.starts_with(L"moz-extension://") || low.starts_with(L"view-source:");
}
inline bool isVideoEmbedUrl(const wstring& rawUrl) {
    wstring low = trim(rawUrl);
    transform(low.begin(), low.end(), low.begin(), ::towlower);
    if (low.empty()) return false;
    // Never mistake comment/social/map/chat embed iframes (e.g. Disqus /embed/comments/, Giscus, X embeds) for video players!
    static const wchar_t* nonVideo[] = {
        L"comment", L"disqus", L"giscus", L"utteranc", L"tweet", L"recaptcha",
        L"captcha", L"map", L"calendar", L"chat", L"form", L"login", L"auth", L"oauth", L"ads"
    };
    for (auto bad : nonVideo) if (low.find(bad) != wstring::npos) return false;
    if (low.find(L"player.") != wstring::npos || low.find(L"/player") != wstring::npos) return true;
    if (low.find(L"/embed/") != wstring::npos) {
        static const wchar_t* videoHosts[] = {
            L"youtube", L"youtu.be", L"vimeo", L"bilibili", L"dailymotion", L"twitch",
            L"tiktok", L"douyin", L"iqiyi", L"youku", L"qq.com", L"video", L"stream", L"watch", L"media"
        };
        for (auto vh : videoHosts) if (low.find(vh) != wstring::npos) return true;
    }
    return false;
}

inline wstring normalizePageUrl(wstring u) {
    u = trim(u);
    auto schemeEnd = u.find(L"://");
    if (schemeEnd != wstring::npos) {
        auto hostEnd = u.find_first_of(L"/?#", schemeEnd + 3);
        size_t lim = (hostEnd == wstring::npos) ? u.size() : hostEnd;
        for (size_t i = 0; i < lim; i++) u[i] = towlower(u[i]);
    }
    if (u.size() > 8 && u.back() == L'/' && u.find(L'?') == wstring::npos && u.find(L'#') == wstring::npos)
        u.pop_back();
    return u;
}

inline wstring stripAnchorHash(wstring u) {
    auto hash = u.find(L'#');
    if (hash != wstring::npos && (hash + 1 >= u.size() || (u[hash + 1] != L'/' && u[hash + 1] != L'!')))
        u.erase(hash);
    if (u.size() > 8 && u.back() == L'/' && u.find(L'?') == wstring::npos && u.find(L'#') == wstring::npos)
        u.pop_back();
    return u;
}

inline wstring xStatus(wstring url) {
    url=normalizePageUrl(url.substr(0,url.find_first_of(L"?#")));
    if(!url.starts_with(L"https://x.com/"))return {};
    if(url.starts_with(L"https://x.com/i/web/status/"))url.erase(15,4);
    auto slash=url.find(L'/',14);
    if(slash==wstring::npos || slash==14 || url.substr(slash,8)!=L"/status/")return {};
    if(url.substr(14,slash-14).find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")!=wstring::npos)return {};
    auto id=url.substr(slash+8);
    return id.empty() || id.find_first_not_of(L"0123456789")!=wstring::npos ? L"" : url;
}
inline wstring xId(const wstring& link){
    auto url=xStatus(link);
    return url.empty()?L"":url.substr(url.rfind(L'/')+1);
}
inline bool sameReplyPage(const wstring& a,const wstring& b){
    auto id=xId(a);
    return !id.empty()?id==xId(b):normalizePageUrl(a)==normalizePageUrl(b);
}
inline wstring queryParamOf(const wstring& url, const wstring& key) {
    auto qpos = url.find(L'?');
    if (qpos == wstring::npos) return {};
    auto end = url.find(L'#', qpos);
    wstring q = url.substr(qpos + 1, end == wstring::npos ? wstring::npos : end - qpos - 1);
    wstring lowKey = key; transform(lowKey.begin(), lowKey.end(), lowKey.begin(), ::towlower);
    size_t pos = 0;
    while (pos <= q.size()) {
        auto amp = q.find(L'&', pos);
        wstring part = q.substr(pos, amp == wstring::npos ? wstring::npos : amp - pos);
        auto eq = part.find(L'=');
        if (eq != wstring::npos) {
            wstring k = part.substr(0, eq);
            transform(k.begin(), k.end(), k.begin(), ::towlower);
            if (k == lowKey) return part.substr(eq + 1);
        }
        if (amp == wstring::npos) break;
        pos = amp + 1;
    }
    return {};
}
inline bool urlHostAndPath(const wstring& raw, wstring& outHost, wstring& outPath) {
    wstring u = normalizePageUrl(raw);
    auto se = u.find(L"://");
    if (se == wstring::npos) return false;
    auto hs = se + 3;
    auto he = u.find_first_of(L"/?#", hs);
    outHost = u.substr(hs, he == wstring::npos ? wstring::npos : he - hs);
    if (he == wstring::npos || u[he] != L'/') outPath = L"/";
    else {
        auto pe = u.find_first_of(L"?#", he);
        outPath = u.substr(he, pe == wstring::npos ? wstring::npos : pe - he);
        while (outPath.size() > 1 && outPath.back() == L'/') outPath.pop_back();
    }
    return !outHost.empty();
}
inline bool isBilibiliVideoUrl(const wstring& raw) {
    wstring host, path;
    if (!urlHostAndPath(raw, host, path)) return false;
    if (host != L"www.bilibili.com" && host != L"bilibili.com" && host != L"m.bilibili.com") return false;
    return (path.starts_with(L"/video/") && path.size() > 7) ||
           (path.starts_with(L"/bangumi/play/") && path.size() > 14);
}
inline bool isYouTubeVideoUrl(const wstring& raw) {
    wstring host, path;
    if (!urlHostAndPath(raw, host, path)) return false;
    if (host == L"youtu.be") return path.size() > 1 && path.find(L'/', 1) == wstring::npos;
    if (host == L"www.youtube.com" || host == L"youtube.com" || host == L"m.youtube.com")
        return path == L"/watch" && !queryParamOf(raw, L"v").empty();
    return false;
}
inline bool isKnownVideoUrl(const wstring& raw) {
    return isBilibiliVideoUrl(raw) || isYouTubeVideoUrl(raw);
}
inline wstring canonicalVideoUrl(const wstring& raw) {
    if (!isweb(raw)) return {};
    wstring host, path;
    if (!urlHostAndPath(raw, host, path)) return {};
    if (isBilibiliVideoUrl(raw)) {
        wstring out = L"https://www.bilibili.com" + path;
        wstring p = queryParamOf(raw, L"p");
        if (!p.empty() && p != L"1") out += L"?p=" + p;
        return out;
    }
    if (isYouTubeVideoUrl(raw)) {
        wstring vid = (host == L"youtu.be") ? path.substr(1) : queryParamOf(raw, L"v");
        if (!vid.empty()) return L"https://www.youtube.com/watch?v=" + vid;
    }
    return {};
}
// Build a native timestamped URL when reopening a closed video tab (Bilibili ?t= / YouTube &t=Xs).
inline wstring videoUrlAtTime(const wstring& raw, double sec) {
    if (!isweb(raw) || sec < 1.0) return {};
    bool bili = isBilibiliVideoUrl(raw);
    bool yt = !bili && isYouTubeVideoUrl(raw);
    if (!bili && !yt) return {};
    int tSec = int(std::floor(sec));
    if (tSec < 1) return {};
    wstring clean = trim(raw);
    auto hashPos = clean.find(L'#');
    if (hashPos != wstring::npos) clean.erase(hashPos);
    auto qpos = clean.find(L'?');
    wstring base = qpos == wstring::npos ? clean : clean.substr(0, qpos);
    wstring kept;
    if (qpos != wstring::npos) {
        wstring q = clean.substr(qpos + 1);
        size_t pos = 0;
        while (pos <= q.size()) {
            auto amp = q.find(L'&', pos);
            wstring part = q.substr(pos, amp == wstring::npos ? wstring::npos : amp - pos);
            if (!part.empty()) {
                auto eq = part.find(L'=');
                wstring k = eq == wstring::npos ? part : part.substr(0, eq);
                transform(k.begin(), k.end(), k.begin(), ::towlower);
                if (k != L"t" && !(yt && k == L"start")) {
                    if (!kept.empty()) kept += L"&";
                    kept += part;
                }
            }
            if (amp == wstring::npos) break;
            pos = amp + 1;
        }
    }
    wstring tParam = L"t=" + to_wstring(tSec) + (yt ? L"s" : L"");
    if (!kept.empty()) kept += L"&";
    kept += tParam;
    return base + L"?" + kept;
}
inline bool isPlayerChromeText(const wstring& raw) {
    wstring s = trim(raw);
    if (s.empty() || s.size() > 36) return false;
    // Pure playback clock / ratio like "03:12", "03:12 / 15:40", "1:02:15 / 2:10:00"
    if (s.find(L':') != wstring::npos && s.find_first_not_of(L"0123456789:/ -") == wstring::npos) return true;
    wstring low = s; transform(low.begin(), low.end(), low.begin(), ::towlower);
    static const wstring chrome[] = {
        L"自动", L"倍速", L"全屏", L"退出全屏", L"清晰度", L"弹幕", L"选集", L"字幕",
        L"宽屏", L"网页全屏", L"画中画", L"播放", L"暂停", L"静音", L"音量",
        L"1080p", L"1080p60", L"1080p+", L"720p", L"480p", L"360p", L"4k", L"8k",
        L"0.5x", L"0.75x", L"1.0x", L"1.25x", L"1.5x", L"2.0x", L"play", L"pause", L"mute", L"fullscreen"
    };
    for (const auto& c : chrome) if (low == c) return true;
    return false;
}
inline bool sameWebPageUrl(const wstring& curUrl, const wstring& wardPageUrl, const wstring& wardTpUrl) {
    if (curUrl.empty()) return false;
    auto cur = normalizePageUrl(curUrl);
    auto curBase = stripAnchorHash(cur);
    if (!wardPageUrl.empty()) {
        auto p = normalizePageUrl(wardPageUrl);
        if (cur == p || curBase == stripAnchorHash(p)) return true;
    }
    if (!wardTpUrl.empty()) {
        auto t = normalizePageUrl(wardTpUrl);
        if (cur == t || curBase == stripAnchorHash(t)) return true;
    }
    if(cur.starts_with(L"https://x.com/")){
        auto id=xId(cur);
        return !id.empty() && (id==xId(wardPageUrl) || id==xId(wardTpUrl));
    }
    if (auto cv = canonicalVideoUrl(curUrl); !cv.empty()) {
        if (!wardPageUrl.empty() && cv == canonicalVideoUrl(wardPageUrl)) return true;
        if (!wardTpUrl.empty() && cv == canonicalVideoUrl(wardTpUrl)) return true;
    }
    return false;
}

inline bool browser(HWND h, bool& edge, wstring* browserExe = nullptr) {
    wchar_t cls[64]{}; GetClassNameW(h, cls, 64);
    bool isChrom = !wcscmp(cls, L"Chrome_WidgetWin_1");
    bool isGecko = !wcscmp(cls, L"MozillaWindowClass");
    if (!isChrom && !isGecko) return false;
    auto full = exe(h);
    auto e = fs::path(full).filename().wstring();
    edge = !_wcsicmp(e.c_str(), L"msedge.exe");
    bool ok = edge || !_wcsicmp(e.c_str(), L"chrome.exe") || !_wcsicmp(e.c_str(), L"brave.exe") ||
              !_wcsicmp(e.c_str(), L"arc.exe") || !_wcsicmp(e.c_str(), L"vivaldi.exe") ||
              !_wcsicmp(e.c_str(), L"opera.exe") || !_wcsicmp(e.c_str(), L"browser.exe") ||
              !_wcsicmp(e.c_str(), L"360chrome.exe") || !_wcsicmp(e.c_str(), L"360se.exe") ||
              !_wcsicmp(e.c_str(), L"qqbrowser.exe") ||
              (isGecko && (!_wcsicmp(e.c_str(), L"firefox.exe") || !_wcsicmp(e.c_str(), L"zen.exe") || !_wcsicmp(e.c_str(), L"floorp.exe")));
    if (ok && browserExe) *browserExe = full;
    return ok;
}

inline bool inside(RECT r, POINT p) { return PtInRect(&r, p) != 0; }
inline vector<RECT> bounds(Range r) {
    vector<RECT> out; SAFEARRAY* sa = nullptr;
    if (r && SUCCEEDED(r->GetBoundingRectangles(&sa)) && sa) {
        double* d = nullptr;
        if (SUCCEEDED(SafeArrayAccessData(sa, (void**)&d))) {
            for (ULONG i = 0; i + 3 < sa->rgsabound[0].cElements; i += 4)
                out.push_back({LONG(d[i]), LONG(d[i + 1]), LONG(d[i] + d[i + 2]), LONG(d[i + 1] + d[i + 3])});
            SafeArrayUnaccessData(sa);
        }
        SafeArrayDestroy(sa);
    }
    return out;
}

struct AnchorHit {
    Picture picture;
    bool skipMediaProbe=false;
    wstring quote, permalink, anchorId, anchorAuthor, anchorContext;
    RECT rect{};
    bool valid = false;
};

inline bool isGenericDomId(const wstring& id) {
    if (id.empty()) return true;
    auto low = id; transform(low.begin(), low.end(), low.begin(), ::towlower);
    static const wstring genericIds[] = {
        L"body", L"content", L"contents", L"main", L"header", L"footer", L"root", L"app",
        L"wrap", L"wrapper", L"container", L"inner", L"outer", L"box", L"text", L"title",
        L"user", L"author", L"avatar", L"name", L"user-name", L"username", L"reply", L"replies",
        L"comment", L"comments", L"item", L"list", L"card", L"panel", L"view", L"slot", L"ornament"
    };
    for (const auto& g : genericIds) if (low == g) return true;
    return false;
}

inline bool isCommentMetaNoise(const wstring& s) {
    if (s.empty()) return true;
    static const wstring noise[] = {
        L"显示翻译", L"回复", L"点赞", L"赞", L"踩", L"分享", L"举报", L"置顶",
        L"展开", L"收起", L"图片", L"查看图片", L"查看原图", L"转发", L"收藏",
        L"更多", L"翻译", L"...", L"·", L":", L"："
    };
    for (const auto& n : noise) if (s == n) return true;
    if (s.starts_with(L"IP属地") || s.starts_with(L"共") && s.ends_with(L"条回复") ||
        s.starts_with(L"展开") && s.ends_with(L"条回复")) return true;
    if (s.size() <= 24 && (s.find(L"分钟前") != wstring::npos || s.find(L"小时前") != wstring::npos ||
        s.find(L"天前") != wstring::npos || s.find(L"秒前") != wstring::npos ||
        (s.find_first_not_of(L"0123456789-: /.万千kKmM+") == wstring::npos))) return true;
    return false;
}

inline bool isInsideVideoPlayer(Element node, Element topDoc, wstring* outFrameTitle = nullptr, wstring* outFrameUrl = nullptr) {
    if (outFrameTitle) outFrameTitle->clear();
    if (outFrameUrl) outFrameUrl->clear();
    if (!node || !ax) return false;
    Ptr<IUIAutomationTreeWalker> walker;
    if (FAILED(ax->get_ControlViewWalker(&walker)) || !walker) return false;
    Element cur = node;
    bool inPlayer = false;
    for (int i = 0; i < 16 && cur; i++) {
        if (i > 0) {
            Element up;
            if (FAILED(walker->GetParentElement(cur.Get(), &up)) || !up) break;
            cur = up;
        }
        if (topDoc) {
            BOOL sameTop = FALSE;
            if (SUCCEEDED(ax->CompareElements(cur.Get(), topDoc.Get(), &sameTop)) && sameTop) break;
        }
        CONTROLTYPEID t{}; cur->get_CurrentControlType(&t);
        if (t == UIA_WindowControlTypeId) break;
        auto role = prop(cur.Get(), UIA_AriaRolePropertyId);
        if (role == L"article" || role == L"comment") return false;
        if (t == UIA_DocumentControlTypeId) {
            // Crossed an inner <iframe> Document: extract its own title & URL (crucial for embedded players
            // on search aggregators, blogs, courses, forums, etc. whose outer page title is generic!).
            auto fn = trim(prop(cur.Get(), UIA_NamePropertyId));
            auto fu = trim(prop(cur.Get(), UIA_ValueValuePropertyId));
            if (outFrameTitle && outFrameTitle->empty() && !fn.empty()) *outFrameTitle = fn;
            if (outFrameUrl && outFrameUrl->empty() && !fu.empty()) *outFrameUrl = fu;
            if (isVideoEmbedUrl(fu)) inPlayer = true;
            // Also check iframe wrapper AutomationId (e.g. "_ytplayer1610")
            auto aid = prop(cur.Get(), UIA_AutomationIdPropertyId);
            transform(aid.begin(), aid.end(), aid.begin(), ::towlower);
            if (aid.find(L"player") != wstring::npos || aid.find(L"video") != wstring::npos) inPlayer = true;
            continue;
        }
        auto loc = prop(cur.Get(), UIA_LocalizedControlTypePropertyId);
        if (loc == L"视频" || loc == L"video") inPlayer = true;
        auto cls = prop(cur.Get(), UIA_ClassNamePropertyId);
        auto aid = prop(cur.Get(), UIA_AutomationIdPropertyId);
        wstring combined = cls + L" " + aid;
        transform(combined.begin(), combined.end(), combined.begin(), ::towlower);
        static const wchar_t* playerHints[] = {
            L"player-", L"-player", L"_player", L"ytplayer", L"smtplayer", L"jwplayer",
            L"bpx-player", L"bilibili-player", L"movie_player", L"html5-video-player",
            L"html5-main-video", L"video-stream", L"ytp-", L"xgplayer", L"dplayer",
            L"vjs-", L"artplayer", L"danmaku", L"txp_player", L"iqp-player",
            L"jw-wrapper", L"jw-media", L"plyr", L"shaka-video", L"media-controls",
            L"video-box", L"video-wrap", L"video-player"
        };
        for (auto h : playerHints) {
            if (combined.find(h) != wstring::npos) { inPlayer = true; break; }
        }
        // Standard HTML5 <video> controls (play/pause/timeline/volume) on any arbitrary website
        if (i == 0 && (t == UIA_SliderControlTypeId || t == UIA_ToolBarControlTypeId)) {
            auto nm = prop(cur.Get(), UIA_NamePropertyId);
            transform(nm.begin(), nm.end(), nm.begin(), ::towlower);
            if (nm.find(L"video") != wstring::npos || nm.find(L"视频") != wstring::npos ||
                nm.find(L"time") != wstring::npos || nm.find(L"进度") != wstring::npos ||
                nm.find(L"scrubber") != wstring::npos || nm.find(L"seek") != wstring::npos)
                inPlayer = true;
        }
    }
    return inPlayer;
}

inline bool isCommentContainer(IUIAutomationElement* e, const wstring& pageUrl, wstring* outAid = nullptr) {
    if (!e) return false;
    CONTROLTYPEID type{}; e->get_CurrentControlType(&type);
    if (type == UIA_DocumentControlTypeId || type == UIA_WindowControlTypeId || type == UIA_PaneControlTypeId) return false;
    auto aid = trim(prop(e, UIA_AutomationIdPropertyId));
    if (outAid) *outAid = isGenericDomId(aid) ? L"" : aid;
    auto role = prop(e, UIA_AriaRolePropertyId);
    auto loc = prop(e, UIA_LocalizedControlTypePropertyId);
    if (type == UIA_ListItemControlTypeId || role == L"article" || role == L"comment" || role == L"listitem" || loc == L"文章")
        return true;
    if (!isGenericDomId(aid) && (type == UIA_GroupControlTypeId || type == UIA_CustomControlTypeId || type == UIA_DataItemControlTypeId)) {
        auto low = aid; transform(low.begin(), low.end(), low.begin(), ::towlower);
        if (low.find(L"comment") != wstring::npos || low.find(L"reply") != wstring::npos ||
            low.find(L"post") != wstring::npos || low.find(L"item") != wstring::npos ||
            low.find(L"msg") != wstring::npos || low.find(L"floor") != wstring::npos ||
            low.find(L"note") != wstring::npos || low.starts_with(L"c-") || low.starts_with(L"c_"))
            return true;
    }
    if (pageUrl.find(L"bilibili.com") != wstring::npos && (type == UIA_GroupControlTypeId || type == UIA_CustomControlTypeId)) {
        // Never treat scrollable feed wrappers or full-page shells as a single comment;
        // allow tall comments with images and nested replies!
        VARIANT sv{};
        if (SUCCEEDED(e->GetCurrentPropertyValue(UIA_IsScrollPatternAvailablePropertyId, &sv))) {
            bool isScroll = (sv.vt == VT_BOOL && sv.boolVal == VARIANT_TRUE);
            VariantClear(&sv);
            if (isScroll) return false;
        }
        RECT er{};
        if (FAILED(e->get_CurrentBoundingRectangle(&er)) || er.right <= er.left || er.bottom <= er.top ||
            (er.bottom - er.top) < 16 || (er.bottom - er.top) > 2600)
            return false;
        // Bilibili comment renderers are groups/custom blocks containing a space.bilibili.com profile link
        VARIANT v{}; v.vt = VT_I4; v.lVal = UIA_HyperlinkControlTypeId;
        Ptr<IUIAutomationCondition> cond; Ptr<IUIAutomationElementArray> links;
        if (SUCCEEDED(ax->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &cond)) &&
            SUCCEEDED(e->FindAll(TreeScope_Descendants, cond.Get(), &links)) && links) {
            int n = 0; links->get_Length(&n);
            int userLinks = 0;
            for (int j = 0; j < min(n, 32); j++) {
                Element lk; links->GetElement(j, &lk);
                auto u = prop(lk.Get(), UIA_ValueValuePropertyId);
                if (u.find(L"space.bilibili.com/") != wstring::npos) userLinks++;
            }
            if (userLinks >= 1 && userLinks <= 5 && n <= 32) return true;
        }
    }
    return false;
}

inline wstring linkUrlOf(IUIAutomationElement* e) {
    auto u = prop(e, UIA_ValueValuePropertyId);
    if (u.empty()) u = prop(e, UIA_LegacyIAccessibleValuePropertyId);
    return trim(u);
}

inline bool isReplyPermalink(const wstring& u, const wstring& pageUrl) {
    if (!isweb(u)) return false;
    if (!xStatus(u).empty()) return true;
    if (u.find(L"#comment") != wstring::npos || u.find(L"#reply") != wstring::npos ||
        u.find(L"#c-") != wstring::npos || u.find(L"rpid=") != wstring::npos ||
        u.find(L"comment_id=") != wstring::npos) return true;
    auto hash = u.find(L'#');
    if (hash != wstring::npos && hash + 1 < u.size() && u[hash + 1] != L'/' &&
        stripAnchorHash(normalizePageUrl(u)) == stripAnchorHash(normalizePageUrl(pageUrl)))
        return true;
    return false;
}

inline void extractContainerMeta(IUIAutomationElement* container, const wstring& pageUrl,
                                 const wstring& bodyQuote, wstring& outPermalink,
                                 wstring& outAnchorId, wstring& outAuthor, wstring& outContext,
                                 wstring* outFallbackBody = nullptr, Element* outFallbackElem = nullptr) {
    if (!container || !ax) return;
    auto aid = trim(prop(container, UIA_AutomationIdPropertyId));
    if (!isGenericDomId(aid) && outAnchorId.empty()) outAnchorId = L"aid:" + aid;

    Ptr<IUIAutomationTreeWalker> walker;
    ax->get_ControlViewWalker(&walker);

    // 1. Inspect hyperlinks inside container (permalinks & author profile links)
    VARIANT v{}; v.vt = VT_I4; v.lVal = UIA_HyperlinkControlTypeId;
    Ptr<IUIAutomationCondition> cond; Ptr<IUIAutomationElementArray> links;
    if (SUCCEEDED(ax->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &cond)) &&
        SUCCEEDED(container->FindAll(TreeScope_Descendants, cond.Get(), &links)) && links) {
        int n = 0; links->get_Length(&n);
        for (int j = 0; j < min(n, 36); j++) {
            Element lk; links->GetElement(j, &lk); if (!lk) continue;
            auto u = linkUrlOf(lk.Get());
            auto nm = trim(prop(lk.Get(), UIA_NamePropertyId));
            if (outPermalink.empty() && isReplyPermalink(u, pageUrl)) {
                outPermalink = u;
                outAnchorId = u;
            }
            if (outAuthor.empty() && !nm.empty() && nm.size() <= 80 && nm != bodyQuote) {
                bool isUserLink = (u.find(L"space.bilibili.com/") != wstring::npos) ||
                    (u.starts_with(L"https://x.com/") && u.find(L"/status/") == wstring::npos && u.find(L"/hashtag/") == wstring::npos) ||
                    (u.find(L"/user/") != wstring::npos) || (u.find(L"/u/") != wstring::npos) ||
                    (nm.starts_with(L"@") && nm.size() >= 2);
                if (isUserLink) {
                    outAuthor = nm;
                    if (outAnchorId.empty() && u.find(L"space.bilibili.com/") != wstring::npos)
                        outAnchorId = u;
                }
            }
        }
    }

    // 2. Inspect text elements inside container (author fallback, secondary context, and body fallback)
    v.vt = VT_I4; v.lVal = UIA_TextControlTypeId;
    Ptr<IUIAutomationCondition> tcond; Ptr<IUIAutomationElementArray> lines;
    if (SUCCEEDED(ax->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &tcond)) &&
        SUCCEEDED(container->FindAll(TreeScope_Descendants, tcond.Get(), &lines)) && lines) {
        int n = 0; lines->get_Length(&n);
        wstring bestBody;
        Element bestBodyEl;
        vector<wstring> metaSnippets;
        for (int k = 0; k < min(n, 64); k++) {
            Element el; lines->GetElement(k, &el); if (!el) continue;
            auto q = trim(prop(el.Get(), UIA_NamePropertyId));
            if (q.empty() || q == L"显示翻译" || q == L"回复" || q == L"点赞" || q == L"赞" || q == L"踩" || q == L"分享")
                continue;
            CONTROLTYPEID ptype{};
            Element parent;
            if (walker && SUCCEEDED(walker->GetParentElement(el.Get(), &parent)) && parent)
                parent->get_CurrentControlType(&ptype);
            if (outFallbackBody && ptype != UIA_ButtonControlTypeId && ptype != UIA_HyperlinkControlTypeId &&
                !isCommentMetaNoise(q) && q.size() > bestBody.size() && q.size() <= 800 && q != outAuthor) {
                bestBody = q;
                bestBodyEl = el;
            }
            if (q == bodyQuote) continue;
            auto role = prop(el.Get(), UIA_AriaRolePropertyId);
            if (outAuthor.empty() && (q.starts_with(L"@") || role == L"heading" || (ptype == UIA_HyperlinkControlTypeId)) && q.size() <= 64) {
                outAuthor = q;
            } else if (metaSnippets.size() < 4 && q.size() <= 64 && q != outAuthor) {
                metaSnippets.push_back(q);
            }
        }
        // Fallback author: first short leading metadata text inside a comment item (e.g. "Alice" before comment body)
        if (outAuthor.empty() && !metaSnippets.empty() && metaSnippets[0].size() <= 40) {
            outAuthor = metaSnippets[0];
            metaSnippets.erase(metaSnippets.begin());
        }
        if (outContext.empty() && !metaSnippets.empty()) {
            for (size_t i = 0; i < min<size_t>(metaSnippets.size(), 3); i++) {
                if (!outContext.empty()) outContext += L" | ";
                outContext += metaSnippets[i];
            }
        }
        if (outFallbackBody && outFallbackBody->empty() && !bestBody.empty()) {
            *outFallbackBody = bestBody;
            if (outFallbackElem) *outFallbackElem = bestBodyEl;
        }
    }
}

inline Element findContainerForNode(Element node, const wstring& pageUrl, wstring* outAid = nullptr) {
    if (!node || !ax) return {};
    Ptr<IUIAutomationTreeWalker> walker;
    if (FAILED(ax->get_ControlViewWalker(&walker)) || !walker) return {};
    Element cur = node;
    for (int i = 0; i < 24 && cur; i++) {
        if (i > 0) {
            Element up;
            if (FAILED(walker->GetParentElement(cur.Get(), &up)) || !up) break;
            cur = up;
        }
        CONTROLTYPEID t{}; cur->get_CurrentControlType(&t);
        if (t == UIA_DocumentControlTypeId) break;
        if (isCommentContainer(cur.Get(), pageUrl, outAid)) return cur;
    }
    return {};
}

inline Element findScrollAncestor(Element node) {
    if (!node || !ax) return {};
    Ptr<IUIAutomationTreeWalker> walker;
    if (FAILED(ax->get_ControlViewWalker(&walker)) || !walker) return {};
    Element cur = node;
    for (int i = 0; i < 16 && cur; i++) {
        Element up;
        if (FAILED(walker->GetParentElement(cur.Get(), &up)) || !up) break;
        cur = up;
        CONTROLTYPEID t{}; cur->get_CurrentControlType(&t);
        if (t == UIA_DocumentControlTypeId || t == UIA_WindowControlTypeId) break;
        VARIANT v{};
        if (SUCCEEDED(cur->GetCurrentPropertyValue(UIA_IsScrollPatternAvailablePropertyId, &v))) {
            bool avail = (v.vt == VT_BOOL && v.boolVal == VARIANT_TRUE);
            VariantClear(&v);
            if (avail) return cur;
        }
    }
    return {};
}

inline bool verifyContainerMatch(IUIAutomationElement* container, const wstring& pageUrl,
                                 const wstring& quote, const wstring& anchorId,
                                 const wstring& anchorAuthor, const wstring& anchorContext) {
    if (anchorId.empty() && anchorAuthor.empty() && anchorContext.empty()) return true;
    if (!container) return false;
    wstring perm, aid, author, ctx;
    // The common automation-ID path only needs two exact properties.
    // Preserve full extraction for links, context matching and normalized display names.
    const bool simple = anchorId.starts_with(L"aid:");
    if (!simple) extractContainerMeta(container, pageUrl, quote, perm, aid, author, ctx);
    if (!anchorId.empty()) {
        if (anchorId.starts_with(L"aid:")) {
            auto curAid = trim(prop(container, UIA_AutomationIdPropertyId));
            if (curAid != anchorId.substr(4)) return false;
        } else if (isweb(anchorId)) {
            if (quote.empty() && !xId(anchorId).empty() && !sameReplyPage(anchorId,perm)) return false;
            if (!sameReplyPage(anchorId,perm) &&
                !sameReplyPage(anchorId,aid)) {
                // Also allow matching any hyperlink inside container with this exact URL
                VARIANT v{}; v.vt = VT_I4; v.lVal = UIA_HyperlinkControlTypeId;
                Ptr<IUIAutomationCondition> cond; Ptr<IUIAutomationElementArray> links;
                bool foundLink = false;
                if (SUCCEEDED(ax->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &cond)) &&
                    SUCCEEDED(container->FindAll(TreeScope_Descendants, cond.Get(), &links)) && links) {
                    int n = 0; links->get_Length(&n);
                    for (int j = 0; j < min(n, 24); j++) {
                        Element lk; links->GetElement(j, &lk);
                        if (lk && sameReplyPage(anchorId,linkUrlOf(lk.Get()))) { foundLink = true; break; }
                    }
                }
                // A reply displayed as the main post may omit its own timestamp link.
                if (!foundLink && !(perm.empty() && !xId(anchorId).empty() &&
                    sameReplyPage(anchorId,pageUrl) && !anchorAuthor.empty())) return false;
            }
        }
    }
    // A post's primary status ID survives display-name changes. A quoted
    // link elsewhere in the card must never override a different primary ID.
    if (!xId(anchorId).empty() && !xId(perm).empty()) return sameReplyPage(anchorId,perm);
    if (!anchorAuthor.empty()) {
        if (author != anchorAuthor) {
            // Check if any descendant element matches the exact author name (handles DOM structure changes)
            VARIANT v{}; v.vt = VT_BSTR; v.bstrVal = SysAllocString(anchorAuthor.c_str());
            Ptr<IUIAutomationCondition> cond;
            auto hr = ax->CreatePropertyCondition(UIA_NamePropertyId, v, &cond); VariantClear(&v);
            Element found;
            if (FAILED(hr) || !cond || FAILED(container->FindFirst(TreeScope_Descendants, cond.Get(), &found)) || !found) {
                if (!simple) return false;
                extractContainerMeta(container, pageUrl, quote, perm, aid, author, ctx);
                if (author != anchorAuthor) return false;
            }
        }
    }
    if (!anchorContext.empty() && anchorId.empty() && anchorAuthor.empty()) {
        if (ctx.empty() || (ctx.find(anchorContext) == wstring::npos && anchorContext.find(ctx) == wstring::npos))
            return false;
    }
    return true;
}

inline wstring xLink(Element node, wstring& body) {
    Ptr<IUIAutomationTreeWalker> walker;
    if (FAILED(ax->get_ControlViewWalker(&walker))) return {};
    for (int i = 0; i < 24 && node; i++) {
        if (i) { Element up; walker->GetParentElement(node.Get(), &up); node = up; }
        if (!node) break;
        CONTROLTYPEID type{}; node->get_CurrentControlType(&type);
        if (type == UIA_DocumentControlTypeId) break;
        if (type != UIA_ListItemControlTypeId && prop(node.Get(), UIA_LocalizedControlTypePropertyId) != L"文章" && prop(node.Get(), UIA_AriaRolePropertyId) != L"article") continue;
        VARIANT v{}; v.vt = VT_I4; v.lVal = UIA_HyperlinkControlTypeId;
        Ptr<IUIAutomationCondition> cond;
        Ptr<IUIAutomationElementArray> links;
        if (FAILED(ax->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &cond)) || FAILED(node->FindAll(TreeScope_Descendants, cond.Get(), &links)) || !links) break;
        int n = 0; links->get_Length(&n);
        for (int j = 0; j < n; j++) {
            Element link; links->GetElement(j, &link);
            auto url = linkUrlOf(link.Get());
            if (auto status=xStatus(url); !status.empty()) {
                Ptr<IUIAutomationCondition> texts; v.lVal = UIA_TextControlTypeId;
                Ptr<IUIAutomationElementArray> lines;
                if (SUCCEEDED(ax->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &texts)) &&
                    SUCCEEDED(node->FindAll(TreeScope_Descendants, texts.Get(), &lines)) && lines) {
                    int count = 0; lines->get_Length(&count);
                    for (int k = 0; k < count; k++) {
                        Element child; lines->GetElement(k, &child); Element parent;
                        if (!child || FAILED(walker->GetParentElement(child.Get(), &parent)) || !parent) continue;
                        CONTROLTYPEID kind{}; parent->get_CurrentControlType(&kind);
                        if (kind == UIA_HyperlinkControlTypeId || kind == UIA_ButtonControlTypeId) continue;
                        auto q = trim(prop(child.Get(), UIA_NamePropertyId));
                        if (!isCommentMetaNoise(q) && q.size() > body.size() && q.size() <= 800) body = q;
                    }
                }
                return status;
            }
        }
        break;
    }
    return {};
}

inline int capturedViewY(RECT view, RECT textBox) {
    if(view.bottom<=view.top || textBox.bottom<=textBox.top)return -1;
    return clamp(int(lround(10000.0*(textBox.top-view.top)/(view.bottom-view.top))),0,10000);
}
// Convert one measured pixel offset into UIA's percentage of the scrollable range.
// The scroll thumb reports viewport height as a percent of the full document.
inline double targetScrollPercent(double current,double size,int height,int delta) {
    if(!(current>=0 && current<=100 && size>0 && size<100) || height<=0)return -1;
    return clamp(current+100.0*delta*size/(height*(100.0-size)),0.0,100.0);
}
struct PictureNode { Element el; RECT rect; wstring name; };

// Query only the verified comment. Chromium exposes GIFs as images or video groups.
inline vector<PictureNode> pictures(Element post,const wstring& url){
    vector<PictureNode> results;
    if(!post || !ax)return results;
    Ptr<IUIAutomationCondition> match;
    auto add=[&](PROPERTYID id,VARIANT v){
        Ptr<IUIAutomationCondition> part,combined;
        if(FAILED(ax->CreatePropertyCondition(id,v,&part)))return;
        if(!match)match=part;
        else if(SUCCEEDED(ax->CreateOrCondition(match.Get(),part.Get(),&combined)))match=combined;
    };
    VARIANT v{};v.vt=VT_I4;v.lVal=UIA_ImageControlTypeId;add(UIA_ControlTypePropertyId,v);
    auto stringMatch=[&](PROPERTYID id,const wchar_t* value){
        VARIANT t{};t.vt=VT_BSTR;t.bstrVal=SysAllocString(value);add(id,t);VariantClear(&t);
    };
    stringMatch(UIA_AriaRolePropertyId,L"img");
    stringMatch(UIA_LocalizedControlTypePropertyId,L"video");
    stringMatch(UIA_LocalizedControlTypePropertyId,L"视频");
    stringMatch(UIA_NamePropertyId,L"GIF");
    Ptr<IUIAutomationElementArray> nodes;int n=0;
    if(!match || FAILED(post->FindAll(TreeScope_Descendants,match.Get(),&nodes)) || !nodes ||
       FAILED(nodes->get_Length(&n)) || n>48)return {};
    for(int i=0;i<n;i++){
        Element el;RECT r{};
        if(FAILED(nodes->GetElement(i,&el)) || !el || FAILED(el->get_CurrentBoundingRectangle(&r)))continue;
        // Ignore reaction icons, avatars and tiny play buttons.
        if(min(r.right-r.left,r.bottom-r.top)<32 || max(r.right-r.left,r.bottom-r.top)<72)continue;
        auto owner=findContainerForNode(el,url);
        BOOL same=FALSE;
        if(!owner || FAILED(ax->CompareElements(post.Get(),owner.Get(),&same)) || !same)continue;
        if(any_of(results.begin(),results.end(),[&](auto& x){return EqualRect(&x.rect,&r);}))continue;
        auto name=trim(prop(el.Get(),UIA_NamePropertyId));
        if(name.size()>160)name.clear();
        results.push_back({el,r,name});
        if(results.size()>24)return {};
    }
    return results;
}
inline Element resolvePicture(const vector<PictureNode>& list,const Picture& saved){
    if(!saved || saved.whole() || list.size()!=size_t(saved.count))return {};
    if(!saved.name.empty()){
        Element only;int matches=0;
        for(auto& item:list)if(item.name==saved.name){only=item.el;++matches;}
        if(matches==1)return only;
        if(!matches)return {};
    }
    auto& candidate=list[saved.slot-1];
    return candidate.name==saved.name?candidate.el:Element{};
}

struct Document {
    Element e;
    Ptr<IUIAutomationTextPattern> pattern;
    RECT box{};
    wstring url, title, permalink;
    bool read(HWND h, bool retry = true) {
        Element root;
        if (FAILED(ax->ElementFromHandle(h, &root)) || !root) return false;
        VARIANT v{}; v.vt = VT_I4; v.lVal = UIA_DocumentControlTypeId;
        Ptr<IUIAutomationCondition> cond;
        if (FAILED(ax->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &cond))) return false;
        for (int i = 0; i < (retry ? 7 : 1); i++) {
            e.Reset();
            if (SUCCEEDED(root->FindFirst(TreeScope_Descendants, cond.Get(), &e)) && e && isweb(prop(e.Get(), UIA_ValueValuePropertyId))) break;
            if (i == 0 && !IsIconic(h)) {
                RECT win{}; GetWindowRect(h, &win); POINT center{(win.left + win.right) / 2, (win.top + win.bottom) / 2};
                if (GetAncestor(WindowFromPoint(center), GA_ROOT) == h) { Element warm; ax->ElementFromPoint(center, &warm); }
            }
            if (retry) Sleep(65);
        }
        if (!e) return false;
        e->get_CurrentBoundingRectangle(&box);
        url = prop(e.Get(), UIA_ValueValuePropertyId); title = prop(e.Get(), UIA_NamePropertyId);
        e->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&pattern));
        return isweb(url);
    }
    static wstring readRawUrl(HWND h) {
        if (!ax || !h) return {};
        Element root, doc;
        if (FAILED(ax->ElementFromHandle(h, &root)) || !root) return {};
        VARIANT v{}; v.vt = VT_I4; v.lVal = UIA_DocumentControlTypeId;
        Ptr<IUIAutomationCondition> cond;
        if (FAILED(ax->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &cond)) ||
            FAILED(root->FindFirst(TreeScope_Descendants, cond.Get(), &doc)) || !doc) return {};
        return trim(prop(doc.Get(), UIA_ValueValuePropertyId));
    }
    vector<wstring> embeddedDocTitles() const {
        vector<wstring> out;
        if (!e || !ax) return out;
        VARIANT v{}; v.vt = VT_I4; v.lVal = UIA_DocumentControlTypeId;
        Ptr<IUIAutomationCondition> cond;
        Ptr<IUIAutomationElementArray> docs;
        if (FAILED(ax->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &cond)) ||
            FAILED(e->FindAll(TreeScope_Descendants, cond.Get(), &docs)) || !docs) return out;
        int n = 0; docs->get_Length(&n);
        for (int i = 0; i < min(n, 10); i++) {
            Element sub; docs->GetElement(i, &sub);
            if (!sub) continue;
            auto nm = trim(prop(sub.Get(), UIA_NamePropertyId));
            if (nm.empty() || nm == title) continue;
            if (find(out.begin(), out.end(), nm) == out.end()) out.push_back(move(nm));
        }
        return out;
    }
    wstring hit(POINT p, AnchorHit* outHit = nullptr, bool* outInVideo = nullptr, wstring* outFrameTitle = nullptr) {
        if (outHit) *outHit = {};
        if (outInVideo) *outInVideo = false;
        if (outFrameTitle) outFrameTitle->clear();
        permalink.clear();
        if (!inside(box, p)) return {};
        Element node; CONTROLTYPEID type = 0;
        if (FAILED(ax->ElementFromPoint(p, &node)) || !node) return {};
        node->get_CurrentControlType(&type);
        wstring q;
        Element anchorNode;
        Element container = findContainerForNode(node, url);

        // Guard against stale Chromium pre-scroll hit-test: the first ElementFromPoint right
        // after a scroll flushes Chromium's throttled AXTree while returning the old node; if the
        // returned element/container's live rect no longer covers cursor `p`, reject so capture() retries!
        {
            RECT checkRect{};
            // A whole article can span several screens. A stale text node must
            // match the cursor itself, not merely share an article with it.
            Element hitScope = type == UIA_TextControlTypeId || !container ? node : container;
            if (hitScope && SUCCEEDED(hitScope->get_CurrentBoundingRectangle(&checkRect)) &&
                checkRect.right > checkRect.left && checkRect.bottom > checkRect.top) {
                RECT tol{checkRect.left - 24, checkRect.top - 24, checkRect.right + 24, checkRect.bottom + 24};
                if (!PtInRect(&tol, p)) return {};
            }
        }

        // If hovering inside a video player or embedded video iframe (and NOT inside a comment/article),
        // extract the inner iframe title and let video timestamp capture win!
        wstring frameTitle, frameUrl;
        bool inPlayer = !container && isInsideVideoPlayer(node, e, &frameTitle, &frameUrl);
        if (outFrameTitle && !frameTitle.empty()) *outFrameTitle = frameTitle;
        if (inPlayer) {
            if (outInVideo) *outInVideo = true;
            return {};
        }

        if(outHit)outHit->skipMediaProbe=bool(container) || type==UIA_ImageControlTypeId;
        if(outHit && !container && type==UIA_ImageControlTypeId){
            RECT image{};
            if(FAILED(node->get_CurrentBoundingRectangle(&image)) || !PtInRect(&image,p))return {};
            auto id=trim(prop(node.Get(),UIA_AutomationIdPropertyId));
            auto name=trim(prop(node.Get(),UIA_NamePropertyId));
            if(name.size()>160)name.clear();
            if(!isGenericDomId(id) && id.size()<=160)outHit->anchorId=L"img:id:"+id;
            else if(name.size()>=4 && !isCommentMetaNoise(name) && name!=L"image" && name!=L"Image")
                outHit->anchorId=L"img:name:"+name;
            else return {};
            outHit->picture={-1,0,name};
            outHit->rect=image;outHit->valid=true;
            return {};
        }
        if (url.starts_with(L"https://x.com/")) {
            permalink = xLink(node, q);
        }
        if (q.empty() && type == UIA_TextControlTypeId) {
            auto raw = trim(prop(node.Get(), UIA_NamePropertyId));
            bool skipChrome = false;
            if (!container && isKnownVideoUrl(url)) {
                if (isPlayerChromeText(raw)) skipChrome = true;
                else {
                    Ptr<IUIAutomationTreeWalker> wlk; Element par; CONTROLTYPEID pt{};
                    if (SUCCEEDED(ax->get_ControlViewWalker(&wlk)) && wlk &&
                        SUCCEEDED(wlk->GetParentElement(node.Get(), &par)) && par &&
                        SUCCEEDED(par->get_CurrentControlType(&pt)) &&
                        (pt == UIA_ButtonControlTypeId || pt == UIA_SliderControlTypeId || pt == UIA_ToolBarControlTypeId))
                        skipChrome = true;
                }
            }
            if (!skipChrome && raw.size() >= (container ? 1u : 3u) && raw.size() <= 800) { q = raw; anchorNode = node; }
        }
        wstring perm, aid, author, ctx;
        if (container) {
            wstring fbBody; Element fbEl;
            extractContainerMeta(container.Get(), url, q, perm, aid, author, ctx, q.empty() ? &fbBody : nullptr, &fbEl);
            if (q.empty() && fbBody.size() >= 1 && fbBody.size() <= 800) {
                // Do not pick the longest paragraph in a long article when
                // Chromium has not resolved the text under the cursor yet.
                RECT card{}, body{};
                if (SUCCEEDED(container->get_CurrentBoundingRectangle(&card)) &&
                    card.bottom - card.top > box.bottom - box.top &&
                    (!fbEl || FAILED(fbEl->get_CurrentBoundingRectangle(&body)) || !PtInRect(&body, p)))
                    return {};
                q = fbBody;
                anchorNode = fbEl;
            }
            if (permalink.empty() && !perm.empty()) permalink = perm;
        }
        if(container && outHit && (type!=UIA_TextControlTypeId || prop(node.Get(),UIA_NamePropertyId)==L"GIF")){
            auto list=pictures(container,url);
            for(int i=0;i<int(list.size());++i){
                auto& media=list[i];
                if(!PtInRect(&media.rect,p))continue;
                auto id=!permalink.empty()?permalink:aid;
                // A profile URL alone does not identify a textless reply.
                if(q.empty() && permalink.empty() && !id.starts_with(L"aid:"))return {};
                if(!xId(id).empty())q.clear(); // The status, not an editable caption, identifies this image.
                outHit->picture={i+1,int(list.size()),media.name};
                outHit->anchorId=id; outHit->anchorAuthor=author;outHit->anchorContext=ctx;
                outHit->rect=media.rect;outHit->valid=true;
                outHit->quote=q;outHit->permalink=permalink;
                return q;
            }
            // A muted looping video without a label may have no UIA child at all.
            // A large non-text hit inside the card must not jump to its caption.
            RECT card{},area{};
            if((type==UIA_GroupControlTypeId || type==UIA_CustomControlTypeId || type==UIA_ImageControlTypeId ||
                type==UIA_ListItemControlTypeId) && SUCCEEDED(node->get_CurrentBoundingRectangle(&area)) &&
               area.bottom-area.top>=64 && PtInRect(&area,p) &&
               SUCCEEDED(container->get_CurrentBoundingRectangle(&card)) && PtInRect(&card,p) &&
               (!q.empty() || !permalink.empty() || aid.starts_with(L"aid:"))){
                outHit->anchorId=permalink.empty()?aid:permalink;
                outHit->anchorAuthor=author;outHit->anchorContext=ctx;
                outHit->picture={-1,0,{}};
                outHit->rect=card;outHit->valid=true;outHit->permalink=permalink;
                if(!xId(outHit->anchorId).empty())q.clear();
                outHit->quote=q;
                return q;
            }
        }
        // Preserve pure-image reply permalink (e.g. X reply containing only an image with no body text!)
        if (q.empty()) {
            if (outHit && !permalink.empty()) {
                Element boxEl = container ? container : node;
                RECT nr{};
                if (boxEl && SUCCEEDED(boxEl->get_CurrentBoundingRectangle(&nr)) && nr.right > nr.left && nr.bottom > nr.top) {
                    outHit->permalink = permalink;
                    outHit->anchorId = permalink;
                    outHit->anchorAuthor = author;
                    outHit->anchorContext = ctx;
                    outHit->rect = nr;
                    outHit->valid = true;
                }
            }
            return {};
        }

        // Resolve exact bounding rectangle of the anchored text node (or fallback to hovered node/container)
        if (!anchorNode && container) {
            VARIANT v{}; v.vt = VT_BSTR; v.bstrVal = SysAllocString(q.c_str());
            Ptr<IUIAutomationCondition> nc, tc, bc;
            auto hr = ax->CreatePropertyCondition(UIA_NamePropertyId, v, &nc); VariantClear(&v);
            v.vt = VT_I4; v.lVal = UIA_TextControlTypeId;
            if (SUCCEEDED(hr) && SUCCEEDED(ax->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &tc)) &&
                SUCCEEDED(ax->CreateAndCondition(nc.Get(), tc.Get(), &bc))) {
                container->FindFirst(TreeScope_Descendants, bc.Get(), &anchorNode);
            }
        }
        if (!anchorNode) anchorNode = (type == UIA_TextControlTypeId) ? node : (container ? container : node);

        if (outHit && anchorNode) {
            RECT nr{};
            if (SUCCEEDED(anchorNode->get_CurrentBoundingRectangle(&nr)) && nr.right > nr.left && nr.bottom > nr.top) {
                outHit->quote = q;
                outHit->permalink = permalink;
                outHit->anchorId = !permalink.empty() ? permalink : aid;
                outHit->anchorAuthor = author;
                outHit->anchorContext = ctx;
                outHit->rect = nr;
                outHit->valid = true;
            }
        }
        return q;
    }

    // Strictly READ-ONLY content locator for live scroll following. NEVER calls ScrollIntoView, focus, or selection!
    bool findAnchorReadOnly(const wstring& quote, const wstring& anchorId,
                            const wstring& anchorAuthor, const wstring& anchorContext,
                            Element& outNode, Element& outContainer, Element& outScroll,
                            int* outMatches = nullptr) {
        outNode.Reset(); outContainer.Reset(); outScroll.Reset();
        if (outMatches) *outMatches = 0;
        if (!e || !ax || (quote.empty() && anchorId.empty())) return false;

        if(anchorId.starts_with(L"img:")){
            const bool byId=anchorId.starts_with(L"img:id:");
            if(!byId && !anchorId.starts_with(L"img:name:"))return false;
            VARIANT v{};v.vt=VT_BSTR;v.bstrVal=SysAllocString(anchorId.c_str()+(byId?7:9));
            Ptr<IUIAutomationCondition> key,type,both;
            auto hr=ax->CreatePropertyCondition(byId?UIA_AutomationIdPropertyId:UIA_NamePropertyId,v,&key);
            VariantClear(&v);v.vt=VT_I4;v.lVal=UIA_ImageControlTypeId;
            Ptr<IUIAutomationElementArray> images;int count=0;
            if(FAILED(hr) || FAILED(ax->CreatePropertyCondition(UIA_ControlTypePropertyId,v,&type)) ||
               FAILED(ax->CreateAndCondition(key.Get(),type.Get(),&both)) ||
               FAILED(e->FindAll(TreeScope_Descendants,both.Get(),&images)) || !images ||
               FAILED(images->get_Length(&count)))return false;
            if(outMatches)*outMatches=count;
            if(count!=1 || FAILED(images->GetElement(0,&outNode)) || !outNode)return false;
            outScroll=findScrollAncestor(outNode);
            return true;
        }
        // An image-only reply has no text node. Locate its status link and
        // verify that the surrounding post owns it (not a quoted link).
        if (quote.empty() && isweb(anchorId)) {
            VARIANT v{}; v.vt = VT_BSTR; v.bstrVal = SysAllocString(anchorId.c_str());
            Ptr<IUIAutomationCondition> value, legacy, either;
            auto hr = ax->CreatePropertyCondition(UIA_ValueValuePropertyId,v,&value);
            auto hr2 = ax->CreatePropertyCondition(UIA_LegacyIAccessibleValuePropertyId,v,&legacy);
            VariantClear(&v);
            Ptr<IUIAutomationElementArray> links; int count=0;
            if (FAILED(hr) || FAILED(hr2) || FAILED(ax->CreateOrCondition(value.Get(),legacy.Get(),&either)))return false;
            // A shared /status/ URL may drop its query string on the detail page.
            auto canonical=xStatus(anchorId);
            if(!canonical.empty() && canonical!=anchorId){
                Ptr<IUIAutomationCondition> clean,combined;
                v.vt=VT_BSTR;v.bstrVal=SysAllocString(canonical.c_str());
                auto ok=ax->CreatePropertyCondition(UIA_ValueValuePropertyId,v,&clean);
                VariantClear(&v);
                if(SUCCEEDED(ok) && SUCCEEDED(ax->CreateOrCondition(either.Get(),clean.Get(),&combined)))either=combined;
            }
            if (FAILED(e->FindAll(TreeScope_Descendants,either.Get(),&links)) || !links ||
                FAILED(links->get_Length(&count))) return false;
            for (int i=0; i<count; ++i) {
                Element link; links->GetElement(i,&link);
                if (!link) continue;
                auto post = findContainerForNode(link,url);
                if (!post || !verifyContainerMatch(post.Get(),url,quote,anchorId,anchorAuthor,anchorContext)) continue;
                if (outNode) {
                    BOOL same=FALSE;
                    if (SUCCEEDED(ax->CompareElements(outNode.Get(),post.Get(),&same)) && same) continue;
                    if (outMatches) *outMatches=2;
                    return false;
                }
                outNode = outContainer = post;
            }
            if (!outNode) return false;
            if (outMatches) *outMatches=1;
            outScroll=findScrollAncestor(outNode);
            return true;
        }
        if(quote.empty() && !anchorId.starts_with(L"aid:"))return false;
        // Helper: find unique matching text node inside a given subtree
        auto findTextIn = [&](IUIAutomationElement* scope, Element& target) -> bool {
            if (!scope || quote.empty()) return false;
            VARIANT v{}; v.vt = VT_BSTR; v.bstrVal = SysAllocString(quote.c_str());
            Ptr<IUIAutomationCondition> nc, tc, bc;
            auto hr = ax->CreatePropertyCondition(UIA_NamePropertyId, v, &nc); VariantClear(&v);
            v.vt = VT_I4; v.lVal = UIA_TextControlTypeId;
            if (FAILED(hr) || FAILED(ax->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &tc)) ||
                FAILED(ax->CreateAndCondition(nc.Get(), tc.Get(), &bc))) return false;
            Ptr<IUIAutomationElementArray> arr; int cnt = 0;
            if (FAILED(scope->FindAll(TreeScope_Descendants, bc.Get(), &arr)) || !arr ||
                FAILED(arr->get_Length(&cnt)) || cnt != 1) return false;
            return SUCCEEDED(arr->GetElement(0, &target)) && target;
        };

        // Priority 1: Direct AutomationId lookup (`aid:<id>`) — O(1) fast path!
        if (anchorId.starts_with(L"aid:")) {
            auto rawId = anchorId.substr(4);
            VARIANT v{}; v.vt = VT_BSTR; v.bstrVal = SysAllocString(rawId.c_str());
            Ptr<IUIAutomationCondition> cond;
            auto hr = ax->CreatePropertyCondition(UIA_AutomationIdPropertyId, v, &cond); VariantClear(&v);
            Ptr<IUIAutomationElementArray> arr; int cnt = 0;
            if (SUCCEEDED(hr) && cond && SUCCEEDED(e->FindAll(TreeScope_Descendants, cond.Get(), &arr)) && arr &&
                SUCCEEDED(arr->get_Length(&cnt)) && cnt == 1) {
                Element cont;
                if (SUCCEEDED(arr->GetElement(0, &cont)) && cont) {
                    if (verifyContainerMatch(cont.Get(), url, quote, anchorId, anchorAuthor, anchorContext)) {
                        Element txt;
                        if (quote.empty() || findTextIn(cont.Get(), txt)) {
                            if(quote.empty())txt=cont;
                            outNode = txt; outContainer = cont; outScroll = findScrollAncestor(cont);
                            if (outMatches) *outMatches = 1;
                            return true;
                        }
                    }
                }
            }
        }

        // Priority 2: Find all text nodes matching exact `quote`, then disambiguate via container metadata!
        if (quote.empty()) return false;
        VARIANT v{}; v.vt = VT_BSTR; v.bstrVal = SysAllocString(quote.c_str());
        Ptr<IUIAutomationCondition> name, type, both;
        auto hr = ax->CreatePropertyCondition(UIA_NamePropertyId, v, &name); VariantClear(&v);
        v.vt = VT_I4; v.lVal = UIA_TextControlTypeId;
        if (FAILED(hr) || FAILED(ax->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &type)) ||
            FAILED(ax->CreateAndCondition(name.Get(), type.Get(), &both))) return false;
        Ptr<IUIAutomationElementArray> nodes; int count = 0;
        if (FAILED(e->FindAll(TreeScope_Descendants, both.Get(), &nodes)) || !nodes ||
            FAILED(nodes->get_Length(&count)) || !count) return false;

        vector<pair<Element, Element>> matched;
        if(count>40){if(outMatches)*outMatches=count;return false;} // never infer uniqueness from a truncated sample
        for (int i = 0; i < count; i++) {
            Element cand; nodes->GetElement(i, &cand); if (!cand) continue;
            Element cont = findContainerForNode(cand, url);
            if (!anchorId.empty() || !anchorAuthor.empty() || !anchorContext.empty()) {
                if (verifyContainerMatch(cont.Get(), url, quote, anchorId, anchorAuthor, anchorContext))
                    matched.push_back({cand, cont});
            } else if (count == 1) {
                matched.push_back({cand, cont});
            }
        }
        if (outMatches) *outMatches = int(matched.size());
        // Strict uniqueness rule: NEVER guess if 0 or 2+ candidates match!
        if (matched.size() != 1) return false;
        outNode = matched[0].first;
        outContainer = matched[0].second;
        outScroll = findScrollAncestor(outContainer ? outContainer : outNode);
        return true;
    }

    wstring locate(const wstring& q, RECT& where, const wstring& anchorId = L"",
                   const wstring& anchorAuthor = L"", const wstring& anchorContext = L"",
                   int viewY=-1,bool reframe=false,const Picture& picture={}) {
        // Flush stale Chromium geometry before resolving a textless post.
        if (picture || (q.empty() && !xId(anchorId).empty())) {
            Element discarded;
            ax->ElementFromPoint(POINT{(box.left+box.right)/2,(box.top+box.bottom)/2},&discarded);
        }
        Element node, cont;
        if (picture || !anchorId.empty() || !anchorAuthor.empty() || !anchorContext.empty()) {
            Element sc; int matches = 0;
            if (!findAnchorReadOnly(q, anchorId, anchorAuthor, anchorContext, node, cont, sc, &matches)) {
                return matches > 1 ? L"有重复原文，无法确认落点" : L"没找到原文";
            }
        } else {
            VARIANT v{}; v.vt = VT_BSTR; v.bstrVal = SysAllocString(q.c_str());
            Ptr<IUIAutomationCondition> name, type, both;
            auto hr = ax->CreatePropertyCondition(UIA_NamePropertyId, v, &name); VariantClear(&v);
            v.vt = VT_I4; v.lVal = UIA_TextControlTypeId;
            if (FAILED(hr) || FAILED(ax->CreatePropertyCondition(UIA_ControlTypePropertyId, v, &type)) ||
                FAILED(ax->CreateAndCondition(name.Get(), type.Get(), &both))) return L"无法检查原文";
            Ptr<IUIAutomationElementArray> nodes; int count = 0;
            if (FAILED(e->FindAll(TreeScope_Descendants, both.Get(), &nodes)) || !nodes ||
                FAILED(nodes->get_Length(&count)) || !count) return L"没找到原文";
            if (count != 1) return L"有重复原文，无法确认落点";
            nodes->GetElement(0, &node);
        }
        if (!node) return L"网页加载中";
        bool standalone=picture && anchorId.starts_with(L"img:");
        if(standalone && !picture.name.empty() && trim(prop(node.Get(),UIA_NamePropertyId))!=picture.name)
            return L"图片已变化";
        if(picture && !standalone){
            if(!cont)return L"没找到原评论";
            // Never highlight the body in place of a missing attachment.
            Element media;
            if(!picture.whole()){
                // Give a lazy-loaded attachment a short chance to replace its placeholder.
                for(int pass=0;pass<5;pass++){
                    media=resolvePicture(pictures(cont,url),picture);
                    if(media || pass==4)break;
                    if(!tpwork::wait(85))return L"已取消";
                }
            }
            node=media?media:cont;
        }
        auto sameHit=[&](POINT p,RECT visible){
            // Prefer an unobstructed point on this same attachment during TP.
            if(picture){
                auto covered=[](POINT pt){
                    HWND h=WindowFromPoint(pt);wchar_t cls[32]{};
                    if(!h || !GetClassNameW(h,cls,32))return false;
                    return wcscmp(cls,L"WayWardHit")==0;
                };
                if(covered(p)){
                    for(int percent:{15,85,35,65}){
                        POINT other{visible.left+MulDiv(visible.right-visible.left,percent,100),p.y};
                        if(!covered(other)){p=other;break;}
                    }
                }
            }
            Element hit; BOOL same=FALSE;
            ax->ElementFromPoint(p,&hit);
            auto expected=node;
            if(!standalone && (picture || q.empty())){
                hit=findContainerForNode(hit,url);
                expected=cont;
            }
            return hit && expected && SUCCEEDED(ax->CompareElements(expected.Get(),hit.Get(),&same)) && same;
        };
        auto textMatches=[&](){return picture || q.empty() || trim(prop(node.Get(),UIA_NamePropertyId))==q;};
        RECT now{};
        // Chromium may report old geometry immediately after scrolling. Confirm the
        // visible node with a live hit test before skipping the reveal operation.
        BOOL hidden=TRUE;
        node->get_CurrentIsOffscreen(&hidden);
        bool measured=SUCCEEDED(node->get_CurrentBoundingRectangle(&now)) && !IsRectEmpty(&now);
        if(reframe && measured){
            // X may insert the parent or reposition its main post after the body loads.
            // Wait for a quiet layout before one absolute scroll. Never chase the user.
            int stable=0;
            for(int pass=0;pass<7 && stable<3;pass++){
                if(!tpwork::wait(55))return L"已取消";
                RECT next{};
                if(FAILED(node->get_CurrentBoundingRectangle(&next)) || IsRectEmpty(&next))return L"网页加载中";
                stable=abs(now.top-next.top)<=2 ? stable+1 : 0;
                now=next;
            }
            if(stable<3 || !sameReplyPage(url,prop(e.Get(),UIA_ValueValuePropertyId)) ||
               !textMatches() ||
               (cont && !verifyContainerMatch(cont.Get(),url,q,anchorId,anchorAuthor,anchorContext)))return L"网页加载中";
            node->get_CurrentIsOffscreen(&hidden);
        }
        bool inView=measured && !hidden && now.top>=box.top && now.bottom<=box.bottom && IntersectRect(&where,&box,&now);
        bool aligned=false;
        bool inNestedScroll = findScrollAncestor(cont ? cont : node) != nullptr;
        if(measured && viewY>=0 && (reframe || (!inView && !inNestedScroll)) && box.bottom>box.top){
            int height=box.bottom-box.top;
            int desired=box.top+MulDiv(height,clamp(viewY,1000,8700),10000);
            int delta=now.top-desired;
            Ptr<IUIAutomationScrollPattern> sp;double cur=0,size=0;
            if(abs(delta)>12 && SUCCEEDED(e->GetCurrentPatternAs(UIA_ScrollPatternId,IID_PPV_ARGS(&sp))) && sp &&
               SUCCEEDED(sp->get_CurrentVerticalScrollPercent(&cur)) && SUCCEEDED(sp->get_CurrentVerticalViewSize(&size))){
                double to=targetScrollPercent(cur,size,height,delta);
                if(to>=0 && abs(to-cur)>0.0001 && !tpwork::cancelled())
                    aligned=SUCCEEDED(sp->SetScrollPercent(UIA_ScrollPatternNoScroll,to));
            }
        }
        if(inView && !aligned){
            if(reframe && !picture && !q.empty())return {};
            POINT p{picture?(where.left+where.right)/2:where.left+min(10L,(where.right-where.left)/2),
                    (where.top+where.bottom)/2};
            if(sameHit(p,where)){
                // ElementFromPoint flushes Chromium's throttled AXTree; re-check live bounds/offscreen
                // so a stale pre-scroll hit never skips ScrollIntoView!
                BOOL offNow=TRUE; RECT rNow{};
                if(SUCCEEDED(node->get_CurrentIsOffscreen(&offNow)) && !offNow &&
                   SUCCEEDED(node->get_CurrentBoundingRectangle(&rNow)) && IntersectRect(&where,&box,&rNow))
                    return {};
            }
        }
        Ptr<IUIAutomationScrollItemPattern> scroll;
        node->GetCurrentPatternAs(UIA_ScrollItemPatternId, IID_PPV_ARGS(&scroll));
        if (!scroll && cont) cont->GetCurrentPatternAs(UIA_ScrollItemPatternId, IID_PPV_ARGS(&scroll));
        if(tpwork::cancelled())return L"已取消";
        bool revealed=aligned || (scroll && SUCCEEDED(scroll->ScrollIntoView()));
        if (!revealed && pattern) {
            Range r; pattern->RangeFromChild(node.Get(), &r);
            if (r && !tpwork::cancelled()) r->ScrollIntoView(TRUE);
        }
        bool fallbackScrollDone = !aligned;
        for (int i = 0; i < 10; i++) {
            if(!tpwork::wait(65))return L"已取消"; RECT r{}; BOOL off = TRUE;
            node->get_CurrentIsOffscreen(&off); node->get_CurrentBoundingRectangle(&r);
            RECT visible{};
            if(aligned && i<3 && r.top==now.top)continue;
            if (!off && IntersectRect(&visible, &box, &r) && textMatches() &&
                (!cont || verifyContainerMatch(cont.Get(),url,q,anchorId,anchorAuthor,anchorContext))) {
                if ((picture || q.empty()) && !sameHit({(visible.left+visible.right)/2,(visible.top+visible.bottom)/2},visible)) continue;
                where=visible;
                return {};
            }
            if (!fallbackScrollDone && i == 3 && scroll && !tpwork::cancelled()) {
                fallbackScrollDone = true;
                scroll->ScrollIntoView();
            }
        }
        return L"未确认原文可见";
    }
};

inline wstring explorerPath(HWND h, bool selected) {
    Ptr<IShellWindows> wins;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&wins)))) return {};
    long count = 0; wins->get_Count(&count);
    for (long i = 0; i < count; i++) {
        VARIANT k{}; k.vt = VT_I4; k.lVal = i;
        Ptr<IDispatch> disp; Ptr<IWebBrowser2> wb; SHANDLE_PTR hwnd = 0;
        if (FAILED(wins->Item(k, &disp)) || !disp || FAILED(disp.As(&wb)) || FAILED(wb->get_HWND(&hwnd)) || (HWND)hwnd != h) continue;
        Ptr<IDispatch> doc; Ptr<IShellFolderViewDual> view;
        if (FAILED(wb->get_Document(&doc)) || !doc || FAILED(doc.As(&view))) continue;
        Ptr<FolderItem> item;
        if (selected) {
            Ptr<FolderItems> items; long n = 0;
            if (SUCCEEDED(view->SelectedItems(&items)) && items && SUCCEEDED(items->get_Count(&n)) && n == 1) {
                VARIANT idx{}; idx.vt = VT_I4; idx.lVal = 0; items->Item(idx, &item);
            }
        }
        if (!item) {
            Ptr<struct Folder> folder; Ptr<Folder2> folder2;
            if (FAILED(view->get_Folder(&folder)) || !folder || FAILED(folder.As(&folder2))) continue;
            folder2->get_Self(&item);
        }
        BSTR path = nullptr;
        if (item && SUCCEEDED(item->get_Path(&path)) && path) return take(path);
    }
    return {};
}

inline Ward local(const wstring& path) {
    auto a = GetFileAttributesW(path.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) throw wstring(L"找不到文件");
    Ward w; w.kind = a & FILE_ATTRIBUTE_DIRECTORY ? Folder : File; w.url = path;
    w.name = fs::path(path).filename().wstring(); if (w.name.empty()) w.name = path;
    return w;
}

inline vector<HWND> topWindows();
inline bool focusWindow(HWND h);
inline Ward captureWindow(HWND h, POINT p) {
    wchar_t cls[128]{}; GetClassNameW(h, cls, 128);
    if (!wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Shell_SecondaryTrayWnd") ||
        !wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW"))
        throw wstring(L"请将鼠标移到具体应用窗口上");

    wstring exePath, aumid;
    realAppProcess(h, exePath, aumid);
    if (exePath.empty() && aumid.empty()) throw wstring(L"无法识别当前窗口进程");

    wchar_t titleBuf[512]{}; GetWindowTextW(h, titleBuf, 512);
    wstring title = trim(titleBuf);

    Ward w;
    w.kind = AppWin;
    w.winClass = cls;
    w.aumid = aumid;
    w.appName = friendlyAppName(exePath);
    w.url = !exePath.empty() ? exePath : (L"uwp://" + aumid);
    w.name = title.empty() ? w.appName : title;
    GetWindowRect(h, &w.layout);
    w.maximized = IsZoomed(h) != 0;
    w.relX = max(0L, p.x - w.layout.left);
    w.relY = max(0L, p.y - w.layout.top);

    // Probe Windows SMTC media session first for desktop players (PotPlayer, VLC, Spotify, Bilibili desktop, etc.)
    // so media progress wards are never broken by random UI button labels in w.quote.
    auto stem = fs::path(exePath).stem().wstring();
    if (!stem.empty()) {
        auto m = mediaForApp(stem, title);
        if (!m.title.empty() && m.duration > 0 && m.seek) {
            w.at = m.time;
            w.duration = m.duration;
            w.mediaTitle = m.title;
        }
    }

    // For non-media desktop apps, extract lightweight readable UIA text at cursor (zero full-tree crawls).
    if (ax && w.duration <= 0) {
        Element node;
        if (SUCCEEDED(ax->ElementFromPoint(p, &node)) && node) {
            BOOL password=TRUE;
            Element root;
            if (SUCCEEDED(node->get_CurrentIsPassword(&password)) && !password &&
                SUCCEEDED(ax->ElementFromHandle(h, &root)) && root) {
                // Keep only names that belong to the target window. An overlay can appear during capture.
                Ptr<IUIAutomationTreeWalker> walker;
                ax->get_RawViewWalker(&walker);
                Element cur=node;
                for (int depth=0; walker && cur && depth<48; ++depth) {
                    BOOL same=FALSE;
                    if (SUCCEEDED(ax->CompareElements(cur.Get(),root.Get(),&same)) && same) {
                        auto q = trim(prop(node.Get(), UIA_NamePropertyId));
                        if (q.size() >= 3 && q.size() <= 400 && q != title) w.quote = q;
                        break;
                    }
                    Element parent;
                    if (FAILED(walker->GetParentElement(cur.Get(), &parent))) break;
                    cur=move(parent);
                }
            }
        }
    }
    return w;
}

#include "browsertabs.h"

inline Playback probeBrowserMedia(const wstring& stem, Document& d, const wstring& hoveredFrameTitle, bool allowSoleFallback) {
    if (!hoveredFrameTitle.empty()) {
        auto m = mediaForApp(stem, hoveredFrameTitle, {}, -1, 0, false);
        if (m.valid && m.duration > 0) return m;
    }
    if (!d.title.empty()) {
        auto m = mediaForApp(stem, d.title, {}, -1, 0, false);
        if (m.valid && m.duration > 0) return m;
    }
    // Check embedded <iframe> document titles (works on Bing Video, blogs, courses, forums, etc. — Playing OR Paused!)
    for (const auto& ft : d.embeddedDocTitles()) {
        if (ft == hoveredFrameTitle) continue;
        auto m = mediaForApp(stem, ft, {}, -1, 0, false);
        if (m.valid && m.duration > 0) return m;
    }
    if (allowSoleFallback) {
        auto m = mediaForApp(stem, !hoveredFrameTitle.empty() ? hoveredFrameTitle : d.title, {}, -1, 0, true);
        if (m.valid && m.duration > 0) return m;
    }
    return {};
}

inline void applyMovieCapture(Ward& w, const Playback& m) {
    w.kind = Movie;
    w.at = m.time;
    w.duration = m.duration;
    w.quote = m.title;
    if (!m.title.empty() && normalizeMediaTitle(m.title) != normalizeMediaTitle(w.name)) {
        w.name = m.title + (w.name.empty() ? L"" : (L" · " + w.name));
    }
}

inline Ward capture(HWND h, POINT p, bool video, bool pageOnly = false, Document* preDoc = nullptr) {
    Ward w;
    wstring browserExe;
    if (browser(h, w.edge, &browserExe)) {
        Document localDoc;
        Document* dp = (preDoc && preDoc->e && isweb(preDoc->url)) ? preDoc : &localDoc;
        bool hasDoc = (dp == preDoc) || dp->read(h, false) || dp->read(h, true);
        if (hasDoc) {
            Document& d = *dp;
            w.url = d.url;
            w.pageUrl = d.url;
            w.name = d.title.empty() ? d.url : d.title;
            w.appName = browserExe;
            browsertabs::remember(h,w);
            auto stem = fs::path(browserExe).stem().wstring();
            if (video) {
                wstring frameTitle;
                if (inside(d.box, p)) {
                    Element ptNode;
                    if (SUCCEEDED(ax->ElementFromPoint(p, &ptNode)) && ptNode)
                        isInsideVideoPlayer(ptNode, d.e, &frameTitle);
                }
                auto m = probeBrowserMedia(stem, d, frameTitle, true);
                if (!m.valid || m.duration <= 0 || (!m.seek && !isKnownVideoUrl(d.url)))
                    throw wstring(L"无法确认同名且可跳转的视频，请先播放正片");
                applyMovieCapture(w, m);
            } else if (!pageOnly) {
                AnchorHit ah{};
                bool inVideo = false;
                wstring frameTitle;
                // Keep full 5-pass lazy-UIA warmup for comments/text; exit immediately only when
                // quote/permalink is captured OR cursor is directly inside a video player!
                for (int i = 0; i < 5; i++) {
                    HWND topH = GetAncestor(WindowFromPoint(p), GA_ROOT);
                    DWORD topCloaked = 0;
                    if (topH) DwmGetWindowAttribute(topH, DWMWA_CLOAKED, &topCloaked, sizeof(topCloaked));
                    wchar_t topCls[32]{}; if (topH) GetClassNameW(topH, topCls, 32);
                    bool ownOv = topH && (!wcscmp(topCls, L"WayWardHit") || !wcscmp(topCls, L"WayFX") || !wcscmp(topCls, L"WayMap") || !wcscmp(topCls, L"WayMapPreview"));
                    if (topH != h && (topCloaked || ownOv)) {
                        HWND resolved = nullptr;
                        for (HWND wnd = GetTopWindow(nullptr); wnd; wnd = GetWindow(wnd, GW_HWNDNEXT)) {
                            if (!IsWindowVisible(wnd) || IsIconic(wnd)) continue;
                            DWORD c2 = 0; DwmGetWindowAttribute(wnd, DWMWA_CLOAKED, &c2, sizeof(c2));
                            if (c2) continue;
                            wchar_t cls2[32]{}; GetClassNameW(wnd, cls2, 32);
                            if (!wcscmp(cls2, L"WayWardHit") || !wcscmp(cls2, L"WayFX") || !wcscmp(cls2, L"WayMap") || !wcscmp(cls2, L"WayMapPreview") || !wcscmp(cls2, L"WayTip") || !wcscmp(cls2, L"WayFlash")) continue;
                            RECT wr{}; if (GetWindowRect(wnd, &wr) && PtInRect(&wr, p)) { resolved = wnd; break; }
                        }
                        if (resolved) topH = resolved;
                    }
                    if (topH != h && !ownOv) throw wstring(L"目标被遮挡，请重新插眼");
                    inVideo = false;
                    frameTitle.clear();
                    ah={};
                    w.quote = d.hit(p, &ah, &inVideo, &frameTitle);
                    if (!w.quote.empty() || !d.permalink.empty() || ah.picture || inVideo) break;
                    if (i < 4) Sleep(40);
                }
                // Verify the document didn't switch mid-capture!
                wstring curDocUrl = prop(d.e.Get(), UIA_ValueValuePropertyId);
                if (!curDocUrl.empty() && normalizePageUrl(curDocUrl) != normalizePageUrl(w.pageUrl))
                    throw wstring(L"页面已切换，未能确认原页面");
                if (!w.quote.empty() || ah.picture) {
                    w.picture=ah.picture;
                    w.kind = Quote;
                    w.name = w.quote.substr(0, 70);
                    if(w.picture){
                        if(ah.anchorId.starts_with(L"img:"))w.name=w.picture.name.empty()?L"图片":w.picture.name;
                        else w.name=(ah.anchorAuthor.empty()?wstring():ah.anchorAuthor+L" 的")+
                            (w.picture.whole()?L"评论":L"图片回复");
                    }
                    if (!d.permalink.empty()) w.url = d.permalink;
                    if (ah.valid) {
                        w.anchorId = ah.anchorId;
                        w.anchorAuthor = ah.anchorAuthor;
                        w.anchorContext = ah.anchorContext;
                        w.anchorOffX = int(p.x - ah.rect.left);
                        w.anchorOffY = int(p.y - ah.rect.top);
                        w.anchorW = max(1, int(ah.rect.right - ah.rect.left));
                        w.anchorH = max(1, int(ah.rect.bottom - ah.rect.top));
                        if (!xId(w.anchorId).empty()) w.viewY = capturedViewY(d.box, ah.rect);
                        w.hasContentAnchor = true;
                    }
                } else if (!d.permalink.empty()) {
                    // Pure-image reply with a direct permalink (e.g. X photo-only reply)
                    w.kind = Page;
                    w.url = d.permalink;
                    w.anchorId = ah.anchorId;
                    w.anchorAuthor = ah.anchorAuthor;
                    if (ah.valid && !xId(w.anchorId).empty()) w.viewY = capturedViewY(d.box, ah.rect);
                    w.name = ah.anchorAuthor.empty() ? L"图片回复" : (ah.anchorAuthor + L" 的图片回复");
                } else if(!ah.skipMediaProbe) {
                    // Non-text target on a webpage: check if this page (or any embedded video iframe on it!)
                    // matches an active Windows SMTC media session (Playing or Paused).
                    auto m = probeBrowserMedia(stem, d, frameTitle, inVideo);
                    if (m.valid && m.duration > 0 && (m.seek || isKnownVideoUrl(d.url))) {
                        applyMovieCapture(w, m);
                    }
                }
            }
            if(!w.pageUrl.starts_with(L"https://x.com/") && xId(w.anchorId).empty())w.tabLabel.clear();
            else if(w.tabLabel.empty())w.tabLabel=trim(d.title);
            return w;
        }
        if (video) throw wstring(L"未检测到可跳转的网页视频");
        return captureWindow(h, p);
    }

    wchar_t cls[64]{}; GetClassNameW(h, cls, 64);
    if (!wcscmp(cls, L"CabinetWClass") && !video) {
        auto path = explorerPath(h, !pageOnly);
        if (!path.empty()) return local(path);
    }

    // Universal Ward Anything: capture ANY Windows application window!
    return captureWindow(h, p);
}

inline vector<HWND> topWindows() {
    vector<HWND> v;
    EnumWindows([](HWND h, LPARAM p) -> BOOL {
        if (IsWindowVisible(h) && !GetWindow(h, GW_OWNER)) ((vector<HWND>*)p)->push_back(h);
        return TRUE;
    }, (LPARAM)&v);
    return v;
}

inline bool focusWindow(HWND h) {
    if (tpwork::cancelled() || !IsWindow(h)) return false;
    if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
    if (GetForegroundWindow() == h) return true;
    DWORD fgTid = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
    DWORD myTid = GetCurrentThreadId();
    bool attached = fgTid && fgTid != myTid && AttachThreadInput(fgTid, myTid, TRUE);
    BringWindowToTop(h);
    SetForegroundWindow(h);
    if (attached) AttachThreadInput(fgTid, myTid, FALSE);
    return GetForegroundWindow() == h;
}

inline wstring fileTP(const Ward& w) {
    auto a = GetFileAttributesW(w.url.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) return L"原路径已失效";
    if (w.kind == Folder) {
        if (!(a & FILE_ATTRIBUTE_DIRECTORY)) return L"原目录已失效";
        for (auto h : topWindows()) {
            wchar_t c[64]{}; GetClassNameW(h, c, 64);
            if (!wcscmp(c, L"CabinetWClass") && explorerPath(h, false) == w.url) {
                focusWindow(h); return {};
            }
        }
        if ((INT_PTR)ShellExecuteW(nullptr, L"open", w.url.c_str(), nullptr, nullptr, SW_NORMAL) <= 32) return L"目录打开失败";
    } else {
        PIDLIST_ABSOLUTE id = ILCreateFromPathW(w.url.c_str());
        if (!id) return L"文件路径已失效";
        auto hr = SHOpenFolderAndSelectItems(id, 0, nullptr, 0); ILFree(id);
        if (FAILED(hr)) return L"打开目录失败";
    }
    return {};
}
