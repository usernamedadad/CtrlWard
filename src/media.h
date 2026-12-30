#pragma once
#include <string>
#include <functional>
struct Playback {
    std::wstring title;
    double time = 0, duration = 0;
    bool seek = false;
    bool valid = false;
};
std::wstring normalizeMediaTitle(std::wstring s);
Playback media(bool edge, const std::wstring& page, const std::wstring& expected = {}, double seekTo = -1, double expectedDuration = 0);
Playback mediaForApp(const std::wstring& appHint, const std::wstring& page, const std::wstring& expected = {}, double seekTo = -1, double expectedDuration = 0, bool allowFallback = false,
                     const std::function<bool()>& stillCurrent = {}, bool (*cancelled)() = nullptr);
