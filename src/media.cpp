#include <windows.h>
#include "media.h"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <chrono>
#include <cmath>
#include <algorithm>
#include <vector>
using namespace winrt;
using namespace Windows::Media::Control;
using namespace std::chrono_literals;

static std::wstring lower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), ::towlower);
    return s;
}

static std::wstring trimMedia(std::wstring s) {
    auto a = s.find_first_not_of(L" \t\r\n\u00a0");
    if (a == std::wstring::npos) return {};
    return s.substr(a, s.find_last_not_of(L" \t\r\n\u00a0") - a + 1);
}

std::wstring normalizeMediaTitle(std::wstring s) {
    s = lower(trimMedia(std::move(s)));
    // Strip leading notification counters like "(3) " or "[12] "
    while (s.size() >= 4 && (s[0] == L'(' || s[0] == L'[')) {
        wchar_t closeCh = s[0] == L'(' ? L')' : L']';
        auto end = s.find(closeCh, 1);
        if (end == std::wstring::npos || end > 6) break;
        bool allDigits = true;
        for (size_t i = 1; i < end; ++i)
            if (s[i] < L'0' || s[i] > L'9') { allDigits = false; break; }
        if (!allDigits) break;
        s = trimMedia(s.substr(end + 1));
    }
    static const std::wstring suffixes[] = {
        L" - microsoft\u200b edge", L" - microsoft edge", L" - google chrome",
        L" - mozilla firefox", L" - brave", L" - vivaldi", L" - opera",
        L" - youtube", L"_哔哩哔哩_bilibili", L" - 哔哩哔哩", L" - bilibili",
        L" - potplayer", L" - vlc media player", L" - 哔哩哔哩弹幕视频网"
    };
    bool stripped = true;
    while (stripped) {
        stripped = false;
        for (const auto& suf : suffixes) {
            if (s.size() > suf.size() && s.ends_with(suf)) {
                s.erase(s.size() - suf.size());
                s = trimMedia(std::move(s));
                stripped = true;
                break;
            }
        }
    }
    std::wstring collapsed;
    collapsed.reserve(s.size());
    bool prevSpace = false;
    for (wchar_t c : s) {
        bool sp = (c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == L'\u00a0');
        if (sp) {
            if (!prevSpace && !collapsed.empty()) collapsed.push_back(L' ');
        } else {
            collapsed.push_back(c);
        }
        prevSpace = sp;
    }
    return trimMedia(std::move(collapsed));
}

static bool isBrowserHint(const std::wstring& hint) {
    static const wchar_t* browsers[] = {
        L"edge", L"chrome", L"firefox", L"brave", L"arc", L"vivaldi",
        L"opera", L"browser", L"360", L"qqbrowser", L"zen", L"floorp"
    };
    for (auto b : browsers) if (hint.find(b) != std::wstring::npos) return true;
    return false;
}

static bool appIdMatchesHint(const std::wstring& id, const std::wstring& hint) {
    if (hint.empty()) return true;
    if (id.find(hint) != std::wstring::npos) return true;
    if (hint == L"哔哩哔哩" || hint.find(L"bilibili") != std::wstring::npos)
        return id.find(L"bilibili") != std::wstring::npos || id.find(L"哔哩哔哩") != std::wstring::npos;
    if (hint.starts_with(L"potplayer"))
        return id.find(L"potplayer") != std::wstring::npos;
    if (hint == L"cloudmusic")
        return id.find(L"cloudmusic") != std::wstring::npos || id.find(L"netease") != std::wstring::npos;
    return false;
}

template<class T> static auto timed(T op) {
    if (op.wait_for(1500ms) != Windows::Foundation::AsyncStatus::Completed) throw 0;
    return op.GetResults();
}

static double pos(GlobalSystemMediaTransportControlsSession const& s) {
    auto tl = s.GetTimelineProperties();
    double p = tl.Position().count() / 1e7;
    auto info = s.GetPlaybackInfo();
    if (info.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing) {
        auto rate = info.PlaybackRate();
        double dt = (winrt::clock::now() - tl.LastUpdatedTime()).count() / 1e7;
        if (dt >= 0 && dt < 3600) p += dt * (rate ? rate.Value() : 1.0);
    }
    return std::clamp(p, 0., std::max(0., tl.EndTime().count() / 1e7));
}

Playback mediaForApp(const std::wstring& appHint, const std::wstring& page, const std::wstring& expected, double seekTo, double expectedDuration, bool allowFallback,
                     const std::function<bool()>& stillCurrent, bool (*cancelled)()) {
    try {
        auto mgr = timed(GlobalSystemMediaTransportControlsSessionManager::RequestAsync());
        std::wstring hint = lower(appHint);
        const bool browserApp = isBrowserHint(hint);
        const std::wstring normPage = normalizeMediaTitle(page);
        const std::wstring rawPage = lower(trimMedia(page));
        const std::wstring normExpected = normalizeMediaTitle(expected);

        struct Cand {
            GlobalSystemMediaTransportControlsSession session{nullptr};
            Playback pb;
            int score = 0;
            bool playing = false;
        };

        auto collect = [&](bool checkHint) {
            std::vector<Cand> out;
            for (auto const& s : mgr.GetSessions()) {
                std::wstring id = lower(s.SourceAppUserModelId().c_str());
                if (checkHint && !appIdMatchesHint(id, hint)) continue;
                auto props = timed(s.TryGetMediaPropertiesAsync());
                std::wstring title = props.Title().c_str();
#ifdef WARD_DIAGNOSTIC
                fwprintf(stderr, L"session %s %s\n", id.c_str(), title.c_str());
#endif
                auto t = s.GetTimelineProperties();
                double dur = t.EndTime().count() / 1e7;
                if (dur <= 0 || dur > 864000 || (expectedDuration > 0 && std::abs(dur - expectedDuration) > 1.5)) continue;

                auto info = s.GetPlaybackInfo();
                bool playing = (info.PlaybackStatus() == GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing);
                bool canSeek = info.Controls().IsPlaybackPositionEnabled();
                std::wstring normTitle = normalizeMediaTitle(title);
                std::wstring rawTitle = lower(trimMedia(title));

                // A duration or a generic page title is insufficient authority to move a browser player.
                if (seekTo >= 0 && browserApp) {
                    const auto& saved = expected.empty() ? normPage : normExpected;
                    if (saved.empty() || saved != normTitle) continue;
                }
                int score = 0;
                if (!expected.empty()) {
                    if (!title.empty() && title == expected) score = 100;
                    else if (!normExpected.empty() && !normTitle.empty() && normTitle == normExpected) score = 90;
                    else if (expectedDuration > 0 && !normPage.empty() && !normTitle.empty() &&
                             (normTitle == normPage ||
                              (normTitle.size() >= 2 && normPage.size() >= 2 &&
                               (normPage.find(normTitle) != std::wstring::npos || normTitle.find(normPage) != std::wstring::npos))))
                        score = 75;
                    else if (allowFallback && expectedDuration > 0 && canSeek)
                        score = 40; // Embedded/iframe video whose SMTC title changed or is empty, matched by exact duration
                    else continue;
                } else if (!page.empty()) {
                    if (!title.empty() && !normPage.empty() && normTitle == normPage) score = 100;
                    else if (!title.empty() &&
                             ((!rawTitle.empty() && (rawPage.find(rawTitle) != std::wstring::npos || rawTitle.find(rawPage) != std::wstring::npos)) ||
                              (normTitle.size() >= 2 && normPage.size() >= 2 &&
                               (normPage.find(normTitle) != std::wstring::npos || normTitle.find(normPage) != std::wstring::npos))))
                        score = 80;
                    else if (!browserApp)
                        score = 30; // Unambiguous single desktop player session (PotPlayer / VLC / etc.)
                    else if (allowFallback && expectedDuration > 0 && canSeek)
                        score = 45; // Re-seeking a saved duration-matched generic video whose SMTC title was empty
                    else if (allowFallback && playing && canSeek)
                        score = 35; // Sole actively playing video in browser (e.g., cross-origin iframe / generic search video page)
                    else
                        continue;
                } else {
                    if (title.empty() && !allowFallback) continue;
                    score = 50;
                }
                out.push_back({s, {title, pos(s), dur, canSeek, true}, score, playing});
            }
            return out;
        };

        auto cands = collect(true);
        // Fallback for browsers whose Windows AUMID is an opaque hash (e.g. Firefox/Zen) when title/duration matches unambiguously
        if (cands.empty() && !hint.empty() && (!expected.empty() || !normPage.empty())) {
            int minScore = (seekTo < 0) ? 75 : 90;
            if (seekTo < 0 || (!expected.empty() && expectedDuration > 0)) {
                auto any = collect(false);
                for (auto& c : any) if (c.score >= minScore) cands.push_back(std::move(c));
            }
        }
        if (cands.empty()) return {};

        int bestScore = 0;
        for (const auto& c : cands) bestScore = std::max(bestScore, c.score);
        std::vector<const Cand*> top;
        for (const auto& c : cands) if (c.score == bestScore) top.push_back(&c);
        const Cand* pick = nullptr;
        if (top.size() == 1) {
            pick = top[0];
        } else if (expected.empty() && seekTo < 0) {
            // If multiple tabs share a title, prefer the sole actively Playing one; if still tied, never guess.
            const Cand* activeOne = nullptr;
            int activeCount = 0;
            for (auto* c : top) if (c->playing) { activeOne = c; ++activeCount; }
            if (activeCount == 1) pick = activeOne;
        }
        if (!pick) return {};

        auto chosen = pick->session;
        Playback result = pick->pb;
        if (seekTo >= 0) {
            if (cancelled && cancelled()) return {};
            // Already landed on target (e.g. reopened directly via ?t=): skip needless re-buffer seek!
            if (std::abs(result.time - seekTo) <= 1.2) {
                if (stillCurrent && !stillCurrent()) return {};
                return result;
            }
            // Check seekability BEFORE invoking stillCurrent() so unseekable buffering samples don't prematurely abort retries!
            if (!result.seek || seekTo > result.duration) return {};
            if (stillCurrent && !stillCurrent()) return {};
            if (!timed(chosen.TryChangePlaybackPositionAsync((int64_t)(seekTo * 1e7)))) return {};
            // Allow up to 3.2s for real-internet DASH/HLS buffering to settle on the target keyframe.
            for (int i = 0; i < 32; i++) {
                Sleep(100);
                if (cancelled && cancelled()) return {};
                result.time = pos(chosen);
                if (std::abs(result.time - seekTo) <= 1.5) return result;
            }
            return {};
        }
        return result;
    } catch (...) { return {}; }
}

Playback media(bool edge, const std::wstring& page, const std::wstring& expected, double seekTo, double expectedDuration) {
    return mediaForApp(edge ? L"edge" : L"chrome", page, expected, seekTo, expectedDuration, false);
}
