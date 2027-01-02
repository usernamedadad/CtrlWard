#pragma once
#include "castfx.h"
#include "assets.h"
#include <mmsystem.h>
#include <mutex>
#include <condition_variable>

HWND sprite{}, ownerWin{}, fxWin{};
bool confirmed = false;

// =========================================================================
// 1. Studio-Grade Single-Stream 48kHz Stereo Float Software Audio Mixer
//    - ONE single native Windows 48kHz/16-bit/Stereo HWAVEOUT stream
//      (ZERO OS 32kHz resampling hiss, ZERO multi-handle WASAPI crackle!)
//    - 32-bit float polyphonic mixing (up to 4 voices) + smooth tanh soft
//      limiter (ZERO digital clipping on rapid multi-ward casts!)
//    - 10ms cross-fade voice replacement for rapid skin previews (never mud!)
//    - 0.0% idle CPU: parks on condition_variable when silent & auto-closes
//      HWAVEOUT after 12s idle for seamless headphone hot-plugging.
// =========================================================================
namespace sfxmix {
constexpr int OUT_SR = 48000;
constexpr int BLOCK_FRAMES = 960; // 20ms per block @ 48kHz
constexpr int NUM_BUFS = 3;       // 60ms jitter-proof triple buffer

struct FloatClip {
    vector<float> lr; // interleaved stereo @ 48kHz (length = frames * 2)
    size_t frames() const { return lr.size() / 2; }
};

struct QueuedPlay {
    shared_ptr<const FloatClip> clip;
    int interruptGroup = 0; // non-zero fades out existing voices in same group (e.g. skin preview)
};

struct ActiveVoice {
    shared_ptr<const FloatClip> clip;
    size_t pos = 0;
    int group = 0;
    int fadeOutRem = -1; // >= 0 means fading out over 480 frames (10ms)
    int fadeOutTotal = 480;
};

inline mutex mtx;
inline condition_variable cv;
inline vector<QueuedPlay> pendingQueue;
inline unordered_map<int, shared_ptr<const FloatClip>> clipCache;
inline atomic<bool> running{false};
inline atomic<bool> stopReq{false};
inline atomic<uint64_t> playedCount{0};
inline atomic<uint64_t> errorCount{0};
inline atomic<HANDLE> wakeEvent{nullptr};
inline thread worker;

inline shared_ptr<const FloatClip> parseWavTo48k(const vector<unsigned char>& wav) {
    if (wav.size() < 44 || memcmp(wav.data(), "RIFF", 4) != 0) return {};
    WAVEFORMATEX wf{};
    size_t pos = 12, dataOff = 0, dataSz = 0;
    bool hasFmt = false;
    while (pos + 8 <= wav.size()) {
        uint32_t sz = 0; memcpy(&sz, wav.data() + pos + 4, 4);
        if (pos + 8 + sz > wav.size()) break;
        if (!memcmp(wav.data() + pos, "fmt ", 4) && sz >= 16) {
            memcpy(&wf, wav.data() + pos + 8, min<size_t>(sz, sizeof(WAVEFORMATEX)));
            hasFmt = true;
        } else if (!memcmp(wav.data() + pos, "data", 4)) {
            dataOff = pos + 8; dataSz = sz;
        }
        pos += 8 + sz + (sz & 1);
    }
    if (!hasFmt || !dataSz || wf.wFormatTag != WAVE_FORMAT_PCM || wf.wBitsPerSample != 16 ||
        (wf.nChannels != 1 && wf.nChannels != 2) || wf.nSamplesPerSec < 8000 || wf.nSamplesPerSec > 192000)
        return {};

    size_t inFrames = dataSz / (2 * wf.nChannels);
    if (!inFrames) return {};
    const int16_t* src = reinterpret_cast<const int16_t*>(wav.data() + dataOff);

    auto out = make_shared<FloatClip>();
    if (wf.nSamplesPerSec == OUT_SR) {
        out->lr.resize(inFrames * 2);
        if (wf.nChannels == 1) {
            for (size_t i = 0; i < inFrames; i++) {
                float v = src[i] * (1.f / 32768.f);
                out->lr[i * 2] = v;
                out->lr[i * 2 + 1] = v;
            }
        } else {
            for (size_t i = 0; i < inFrames * 2; i++) out->lr[i] = src[i] * (1.f / 32768.f);
        }
    } else {
        double ratio = double(wf.nSamplesPerSec) / double(OUT_SR);
        size_t outFrames = max<size_t>(1, size_t(double(inFrames) / ratio + 0.5));
        out->lr.resize(outFrames * 2);
        for (size_t i = 0; i < outFrames; i++) {
            double sp = i * ratio;
            size_t i0 = min(inFrames - 1, size_t(sp));
            size_t i1 = min(inFrames - 1, i0 + 1);
            float fr = float(sp - double(i0));
            if (wf.nChannels == 1) {
                float v = (src[i0] * (1.f - fr) + src[i1] * fr) * (1.f / 32768.f);
                out->lr[i * 2] = v;
                out->lr[i * 2 + 1] = v;
            } else {
                out->lr[i * 2]     = (src[i0 * 2]     * (1.f - fr) + src[i1 * 2]     * fr) * (1.f / 32768.f);
                out->lr[i * 2 + 1] = (src[i0 * 2 + 1] * (1.f - fr) + src[i1 * 2 + 1] * fr) * (1.f / 32768.f);
            }
        }
    }
    return out;
}

inline void audioThread() {
    HWAVEOUT hwo = nullptr;
    HANDLE doneEv = wakeEvent.load();
    WAVEFORMATEX outFmt{};
    outFmt.wFormatTag = WAVE_FORMAT_PCM;
    outFmt.nChannels = 2;
    outFmt.nSamplesPerSec = OUT_SR;
    outFmt.wBitsPerSample = 16;
    outFmt.nBlockAlign = 4;
    outFmt.nAvgBytesPerSec = OUT_SR * 4;

    int16_t bufs[NUM_BUFS][BLOCK_FRAMES * 2]{};
    WAVEHDR hdrs[NUM_BUFS]{};
    bool prepared[NUM_BUFS]{};

    auto closeDevice = [&]() {
        if (!hwo) return;
        waveOutReset(hwo);
        for (int i = 0; i < NUM_BUFS; i++) {
            if (prepared[i]) { waveOutUnprepareHeader(hwo, &hdrs[i], sizeof(WAVEHDR)); prepared[i] = false; }
        }
        waveOutClose(hwo);
        hwo = nullptr;
    };

    auto ensureDevice = [&]() -> bool {
        if (hwo) return true;
        if (waveOutOpen(&hwo, WAVE_MAPPER, &outFmt, (DWORD_PTR)doneEv, 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
            hwo = nullptr;
            return false;
        }
        for (int i = 0; i < NUM_BUFS; i++) {
            memset(&hdrs[i], 0, sizeof(WAVEHDR));
            hdrs[i].lpData = reinterpret_cast<LPSTR>(bufs[i]);
            hdrs[i].dwBufferLength = DWORD(sizeof(bufs[i]));
            if (waveOutPrepareHeader(hwo, &hdrs[i], sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
                closeDevice();
                return false;
            }
            hdrs[i].dwFlags |= WHDR_DONE;
            prepared[i] = true;
        }
        return true;
    };

    vector<ActiveVoice> voices;
    float mixBuf[BLOCK_FRAMES * 2]{};
    ULONGLONG lastActivity = GetTickCount64();
    int silentBlocksLeft = 0;

    auto drainQueue = [&]() {
        vector<QueuedPlay> batch;
        {
            lock_guard<mutex> lk(mtx);
            batch.swap(pendingQueue);
        }
        for (auto& q : batch) {
            if (!q.clip || !q.clip->frames()) continue;
            if (q.interruptGroup) {
                for (auto& v : voices) {
                    if (v.group == q.interruptGroup && v.fadeOutRem < 0) v.fadeOutRem = v.fadeOutTotal;
                }
            }
            if (voices.size() >= 4) voices.erase(voices.begin());
            voices.push_back({q.clip, 0, q.interruptGroup, -1, 480});
            playedCount.fetch_add(1);
            silentBlocksLeft = 2; // 40ms clean silent tail flush
            lastActivity = GetTickCount64();
        }
    };

    while (!stopReq.load()) {
        drainQueue();
        if (voices.empty() && silentBlocksLeft <= 0) {
            // Wait for all in-flight headers to finish before sleeping idle
            bool anyInFlight = false;
            if (hwo) {
                for (int i = 0; i < NUM_BUFS; i++)
                    if (prepared[i] && !(hdrs[i].dwFlags & WHDR_DONE)) anyInFlight = true;
            }
            if (anyInFlight) {
                WaitForSingleObject(doneEv, 25);
                continue;
            }
            unique_lock<mutex> lk(mtx);
            if (pendingQueue.empty()) {
                if (!hwo) {
                    cv.wait(lk, [] { return stopReq.load() || !pendingQueue.empty(); });
                } else {
                    cv.wait_for(lk, chrono::milliseconds(400), [] { return stopReq.load() || !pendingQueue.empty(); });
                }
            }
            if (stopReq.load()) break;
            if (pendingQueue.empty() && hwo && GetTickCount64() - lastActivity > 12000) {
                lk.unlock();
                closeDevice();
            }
            continue;
        }

        if (!ensureDevice()) {
            errorCount.fetch_add(1);
            voices.clear();
            silentBlocksLeft = 0;
            continue;
        }

        bool wroteAny = false;
        for (int bi = 0; bi < NUM_BUFS; bi++) {
            if (!(hdrs[bi].dwFlags & WHDR_DONE)) continue;
            drainQueue();
            if (voices.empty() && silentBlocksLeft <= 0) break;

            memset(mixBuf, 0, sizeof(mixBuf));
            if (!voices.empty()) {
                // Gentle polyphony gain scaling so overlapping multi-ward casts stay lush & never harsh
                float polyGain = (voices.size() <= 1) ? 1.f : (1.f / std::sqrt(float(voices.size()) * 0.72f + 0.28f));
                for (auto it = voices.begin(); it != voices.end();) {
                    const float* src = it->clip->lr.data();
                    size_t total = it->clip->frames();
                    size_t p = it->pos;
                    bool done = false;
                    for (int n = 0; n < BLOCK_FRAMES; n++) {
                        if (p >= total) { done = true; break; }
                        float g = polyGain;
                        if (it->fadeOutRem >= 0) {
                            if (it->fadeOutRem <= 0) { done = true; break; }
                            g *= float(it->fadeOutRem) / float(it->fadeOutTotal);
                            it->fadeOutRem--;
                        }
                        mixBuf[n * 2]     += src[p * 2]     * g;
                        mixBuf[n * 2 + 1] += src[p * 2 + 1] * g;
                        p++;
                    }
                    it->pos = p;
                    if (done || it->pos >= total) it = voices.erase(it);
                    else ++it;
                }
            } else {
                silentBlocksLeft--;
            }

            // Soft limiter (tanh) -> mathematically impossible to clip or distort!
            int16_t* dst = bufs[bi];
            for (int k = 0; k < BLOCK_FRAMES * 2; k++) {
                float v = mixBuf[k];
                if (std::fabs(v) > 0.85f) v = std::tanh(v * 0.92f) / 0.92f;
                int s = int(std::lround(std::clamp(v, -1.f, 1.f) * 32767.f));
                dst[k] = int16_t(clamp(s, -32767, 32767));
            }
            hdrs[bi].dwFlags &= ~WHDR_DONE;
            if (waveOutWrite(hwo, &hdrs[bi], sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
                errorCount.fetch_add(1);
                closeDevice();
                break;
            }
            wroteAny = true;
            lastActivity = GetTickCount64();
        }
        if (!wroteAny && hwo) WaitForSingleObject(doneEv, 18);
    }

    closeDevice();
    running.store(false);
}

inline void ensureStarted() {
    lock_guard<mutex> lk(mtx);
    if (running.load()) return;
    if (worker.joinable()) worker.join();
    if (!wakeEvent.load()) wakeEvent.store(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    stopReq.store(false);
    running.store(true);
    worker = thread(audioThread);
}

inline void playClip(int cacheKey, const vector<unsigned char>& wav, int interruptGroup = 0) {
    ensureStarted();
    lock_guard<mutex> lk(mtx);
    auto& slot = clipCache[cacheKey];
    if (!slot) slot = parseWavTo48k(wav);
    if (!slot || !slot->frames()) return;
    if (pendingQueue.size() < 6) pendingQueue.push_back({slot, interruptGroup});
    cv.notify_one();
    if (HANDLE ev = wakeEvent.load()) SetEvent(ev);
}

inline void shutdown() {
    HANDLE ev = nullptr;
    {
        lock_guard<mutex> lk(mtx);
        stopReq.store(true);
        ev = wakeEvent.load();
        if (ev) SetEvent(ev);
    }
    cv.notify_all();
    if (worker.joinable()) worker.join();
    lock_guard<mutex> lk(mtx);
    if (HANDLE oldEv = wakeEvent.exchange(nullptr)) CloseHandle(oldEv);
    pendingQueue.clear();
    clipCache.clear();
}
} // namespace sfxmix

void shutdownSfx() { sfxmix::shutdown(); }

void playSfx(int type, bool isPreview = false) {
    if (!cfg.value("sound", true)) return;
    string mode = cfg.value("soundMode", "native");
    if (mode == "off") return;
    int group = isPreview ? 1 : 0;
    if (mode != "synth") {
        int resId = assets::SfxWardGreen;
        if (type == 0) resId = assets::wardSfxResId(cfg.value("greenPreset", "default"), false);
        else if (type == 1) resId = assets::wardSfxResId(cfg.value("redPreset", "default"), true);
        else if (type == 2) resId = assets::SfxTeleport;
        else if (type == 3) resId = assets::SfxScan;
        else if (type == 4) resId = assets::SfxClear;
        const auto& raw = assets::soundBytes(resId);
        if (!raw.empty()) { sfxmix::playClip(resId, raw, group); return; }
        if (type == 0 || type == 1) {
            int fb = type == 1 ? assets::SfxWardRed : assets::SfxWardGreen;
            const auto& fbRaw = assets::soundBytes(fb);
            if (!fbRaw.empty()) { sfxmix::playClip(fb, fbRaw, group); return; }
        }
    }
    static const auto sGreen = castfx::sound(false);
    static const auto sRed   = castfx::sound(true);
    static const auto sTp    = castfx::teleportSound();
    static const auto sScan  = castfx::scanSound();
    static const auto sClear = castfx::clearSound();
    const auto* w = &sGreen;
    if (type == 1) w = &sRed;
    else if (type == 2) w = &sTp;
    else if (type == 3) w = &sScan;
    else if (type == 4) w = &sClear;
    sfxmix::playClip(1000 + type, *w, group);
}

void castSound(bool red) { playSfx(red ? 1 : 0, false); }

void playWardDeathSfx(const string& preset) {
    if (!cfg.value("sound", true)) return;
    string mode = cfg.value("soundMode", "native");
    if (mode == "off") return;
    if (mode != "synth") {
        int resId = assets::wardDeathSfxResId(preset);
        const auto& raw = assets::soundBytes(resId);
        if (!raw.empty()) { sfxmix::playClip(resId, raw, 0); return; }
        const auto& fb = assets::soundBytes(assets::SfxClear);
        if (!fb.empty()) { sfxmix::playClip(assets::SfxClear, fb, 0); return; }
    }
    static const auto sClear = castfx::clearSound();
    sfxmix::playClip(1004, sClear, 0);
}

// =========================================================================
// 2. Persistent Custom Skin Library + Decoded RAM Cache (0 disk I/O per cast!)
// =========================================================================
fs::path skinsDir() {
    auto d = home() / L"skins";
    fs::create_directories(d);
    return d;
}

struct CachedCustomSkin {
    vector<unique_ptr<Gdiplus::Bitmap>> frames;
    vector<UINT> delays;
};
unordered_map<string, CachedCustomSkin> customSkinMem;
unordered_map<string, string> customDataUriCache;

// High-resolution monotonic clock in milliseconds (sub-millisecond precision, eliminates 15.625ms GetTickCount64 stutter!)
inline double nowMsPrecise() {
    static double invFreqMs = []() {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return f.QuadPart > 0 ? (1000.0 / double(f.QuadPart)) : 0.0;
    }();
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    return invFreqMs > 0.0 ? (double(c.QuadPart) * invFreqMs) : double(GetTickCount64());
}

// Tight-cropped pre-scaled N-frame 3D spawn strips stored as raw PARGB pixels (ZERO GDI+ resample, ~0.04ms blit!)
// Keyed by composite (resId << 16 | targetFramePx) so multi-monitor mixed-DPI NEVER thrashes!
struct RawStripSource {
    int framePx = 0;
    int frameCount = 0;
    int cropX = 0, cropY = 0, cropW = 0, cropH = 0;
    vector<uint32_t> px; // stride = cropW * frameCount, height = cropH
};
struct RawStrip {
    int framePx = 0;
    int frameCount = 0;
    int offX = 0, offY = 0;
    int cropW = 0, cropH = 0;
    vector<uint32_t> px; // stride = cropW * frameCount, height = cropH
};
struct ScaledStripCache {
    struct ScaledEntry {
        int resId = 0;
        int framePx = 0;
        uint64_t useSeq = 0;
        shared_ptr<RawStrip> strip;
    };
    struct SourceEntry {
        uint64_t useSeq = 0;
        shared_ptr<RawStripSource> src;
    };
    static constexpr size_t MAX_SCALED = 3;
    static constexpr size_t MAX_SCALED_OPEN = 4;
    static constexpr size_t MAX_SOURCES = 2;
    static constexpr size_t MAX_SOURCES_OPEN = 2;
    static uint64_t makeKey(int resId, int px) { return (uint64_t(uint32_t(resId)) << 16) | uint64_t(uint32_t(px) & 0xFFFFu); }
    mutex mtx;
    uint64_t seq = 0;
    unordered_map<uint64_t, ScaledEntry> scaled;
    unordered_map<int, SourceEntry> sources;
    void releaseSources() { lock_guard<mutex> lk(mtx); sources.clear(); }
    void trimForBackground(int keepResA, int keepResB) {
        lock_guard<mutex> lk(mtx);
        sources.clear();
        // Keep only the most recently used size of each equipped skin.
        uint64_t a=0, b=0;
        for (auto& [_,entry] : scaled) {
            if (entry.resId == keepResA) a=max(a,entry.useSeq);
            if (entry.resId == keepResB) b=max(b,entry.useSeq);
        }
        erase_if(scaled,[&](const auto& pair) {
            auto seq=pair.second.useSeq;
            return seq!=a && seq!=b;
        });
    }
    shared_ptr<RawStrip> findCached(int resId, int targetFramePx) {
        targetFramePx = clamp(targetFramePx, 64, 320);
        uint64_t key = makeKey(resId, targetFramePx);
        lock_guard<mutex> lk(mtx);
        if (auto it = scaled.find(key); it != scaled.end() && it->second.strip) {
            it->second.useSeq = ++seq;
            return it->second.strip;
        }
        return {};
    }
    void clear() { lock_guard<mutex> lk(mtx); scaled.clear(); sources.clear(); seq = 0; }
};
ScaledStripCache scaledStrips;
atomic<uint64_t> prewarmGen{0};
unordered_map<int, HCURSOR> wardCursorCache;
unordered_map<string, unique_ptr<Gdiplus::Bitmap>> previewShotCache;

namespace stripworker {
constexpr UINT WM_STRIP_READY = WM_APP + 44;
struct Job {
    int resId = 0, targetPx = 128, gridCols = 0, totalFrames = 0;
    uint64_t gen = 0;
    bool isUrgent = false;
};
inline mutex mtx;
inline condition_variable cv;
inline bool stopReq = false, started = false, hasUrgent = false;
inline Job urgentJob{};
inline vector<Job> prewarmJobs;
inline thread worker;
inline atomic<uint64_t> previewReqGen{0};
struct PendingPreview {
    uint64_t gen = 0;
    int kind = 0;
    POINT pt{};
    int resId = 0, targetPx = 0;
};
inline PendingPreview pendingPreview{};
void runJob(const Job& j);
inline void loop() {
    while (true) {
        Job job{};
        {
            unique_lock<mutex> lk(mtx);
            cv.wait(lk, [] { return stopReq || hasUrgent || !prewarmJobs.empty(); });
            if (stopReq) break;
            if (hasUrgent) {
                job = urgentJob;
                hasUrgent = false;
            } else {
                job = prewarmJobs.front();
                prewarmJobs.erase(prewarmJobs.begin());
            }
        }
        SetThreadPriority(GetCurrentThread(), job.isUrgent ? THREAD_PRIORITY_NORMAL : THREAD_PRIORITY_BELOW_NORMAL);
        runJob(job);
    }
}
inline void ensureStarted() {
    lock_guard<mutex> lk(mtx);
    if (started) return;
    stopReq = false;
    started = true;
    worker = thread(loop);
}
inline void requestUrgent(const Job& j) {
    ensureStarted();
    {
        lock_guard<mutex> lk(mtx);
        urgentJob = j;
        hasUrgent = true;
    }
    cv.notify_one();
}
inline void setPrewarm(vector<Job> jobs) {
    ensureStarted();
    {
        lock_guard<mutex> lk(mtx);
        prewarmJobs = move(jobs);
    }
    cv.notify_one();
}
inline void clearPrewarm() {
    lock_guard<mutex> lk(mtx);
    prewarmJobs.clear();
    hasUrgent = false;
}
inline void shutdown() {
    {
        lock_guard<mutex> lk(mtx);
        stopReq = true;
        hasUrgent = false;
        prewarmJobs.clear();
    }
    cv.notify_all();
    if (worker.joinable()) worker.join();
    lock_guard<mutex> lk(mtx);
    started = false;
    stopReq = false;
}
} // namespace stripworker

void stopPrewarmThread() {
    prewarmGen.fetch_add(1);
    stripworker::previewReqGen.fetch_add(1);
    stripworker::clearPrewarm();
}

void releaseRawStripSources() {
    stopPrewarmThread();
    int gRes = assets::skinAnimSpec(cfg.value("greenPreset", "default"), false).stripResId;
    int rRes = assets::skinAnimSpec(cfg.value("redPreset", "default"), true).stripResId;
    scaledStrips.trimForBackground(gRes, rRes);
}

HCURSOR getWardSelectCursor(HWND refWin = nullptr) {
    UINT dpi = refWin ? GetDpiForWindow(refWin) : GetDpiForSystem();
    if (!dpi) dpi = 96;
    int sz = clamp(GetSystemMetricsForDpi(SM_CXCURSOR, dpi), 32, 96);
    if (auto it = wardCursorCache.find(sz); it != wardCursorCache.end() && it->second) return it->second;
    auto* src = assets::get(assets::CursorWardSelect);
    if (!src || !src->GetWidth() || !src->GetHeight()) return LoadCursor(nullptr, IDC_HAND);

    BITMAPINFO bi{}; auto& bh = bi.bmiHeader;
    bh.biSize = sizeof(bh); bh.biWidth = sz; bh.biHeight = -sz;
    bh.biPlanes = 1; bh.biBitCount = 32; bh.biCompression = BI_RGB;
    auto dc = GetDC(nullptr);
    void* bits = nullptr;
    HBITMAP hColor = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HBITMAP hMask = CreateBitmap(sz, sz, 1, 1, nullptr);
    HCURSOR cur = nullptr;
    if (hColor && bits && hMask) {
        memset(bits, 0, size_t(sz) * sz * 4);
        {
            Gdiplus::Bitmap surface(sz, sz, sz * 4, PixelFormat32bppPARGB, (BYTE*)bits);
            Gdiplus::Graphics g(&surface);
            g.Clear(Gdiplus::Color(0, 0, 0, 0));
            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
            g.DrawImage(src, Gdiplus::RectF(0.f, 0.f, float(sz), float(sz)),
                        0.f, 0.f, float(src->GetWidth()), float(src->GetHeight()), Gdiplus::UnitPixel);
        }
        // Un-premultiply RGB so Windows alpha cursor compositor renders crisp edges without darkening
        auto* p = static_cast<uint32_t*>(bits);
        for (int i = 0; i < sz * sz; i++) {
            uint32_t a = p[i] >> 24;
            if (a > 0 && a < 255) {
                uint32_t r = min(255u, (((p[i] >> 16) & 255u) * 255u + a / 2) / a);
                uint32_t g = min(255u, (((p[i] >> 8) & 255u) * 255u + a / 2) / a);
                uint32_t b = min(255u, ((p[i] & 255u) * 255u + a / 2) / a);
                p[i] = (a << 24) | (r << 16) | (g << 8) | b;
            }
        }
        // Bright silver blade tip sits at (9, 9) in the 128x128 Riot hover_ally_precise.png asset
        DWORD hot = DWORD(max(1, int(9.f * sz / 128.f + .5f)));
        ICONINFO ii{};
        ii.fIcon = FALSE;
        ii.xHotspot = hot;
        ii.yHotspot = hot;
        ii.hbmMask = hMask;
        ii.hbmColor = hColor;
        cur = CreateIconIndirect(&ii);
    }
    if (hColor) DeleteObject(hColor);
    if (hMask) DeleteObject(hMask);
    ReleaseDC(nullptr, dc);
    if (cur) { wardCursorCache[sz] = cur; return cur; }
    return LoadCursor(nullptr, IDC_HAND);
}

namespace fxvsync { inline void shutdown(); }
void shutdownSkinCaches() {
    fxvsync::shutdown();
    stopPrewarmThread();
    stripworker::shutdown();
    customSkinMem.clear();
    scaledStrips.clear();
    previewShotCache.clear();
    for (auto& [_, cur] : wardCursorCache) if (cur) DestroyCursor(cur);
    wardCursorCache.clear();
    castfx::shutdownGlowCache();
}

struct ResampleTap {
    int start = 0;
    int count = 0;
    int weightOff = 0;
};

inline void buildResampleTable(int srcFrame, int srcCropOff, int srcCropLen,
                               int dstFrame, int dstCropOff, int dstCropLen,
                               vector<ResampleTap>& taps, vector<uint32_t>& weights) {
    taps.resize(dstCropLen);
    weights.clear();
    weights.reserve(size_t(dstCropLen) * 4);
    double sc = double(dstFrame) / double(srcFrame);
    double invSc = double(srcFrame) / double(dstFrame);
    for (int i = 0; i < dstCropLen; i++) {
        int d = dstCropOff + i;
        ResampleTap tap{};
        tap.weightOff = int(weights.size());
        if (invSc > 1.0001) {
            // Exact 1D area-averaged box filter (anti-aliased downscaling, preserves premultiplied alpha!)
            double u0 = max(0.0, d * invSc - srcCropOff);
            double u1 = min(double(srcCropLen), (d + 1) * invSc - srcCropOff);
            if (u1 <= u0 + 1e-6) {
                int ix = clamp(int(std::floor(u0)), 0, srcCropLen - 1);
                tap.start = ix; tap.count = 1;
                weights.push_back(65536u);
            } else {
                int s0 = clamp(int(std::floor(u0)), 0, srcCropLen - 1);
                int s1 = clamp(int(std::ceil(u1)) - 1, s0, srcCropLen - 1);
                tap.start = s0;
                tap.count = s1 - s0 + 1;
                double sum = 0.0;
                double tmp[16];
                int n = min(16, tap.count);
                tap.count = n;
                for (int k = 0; k < n; k++) {
                    double ix = double(s0 + k);
                    double w = max(0.0, min(u1, ix + 1.0) - max(u0, ix));
                    tmp[k] = w; sum += w;
                }
                uint32_t acc = 0;
                for (int k = 0; k < n; k++) {
                    uint32_t q = (k + 1 == n) ? (65536u - acc) : uint32_t(tmp[k] / max(1e-9, sum) * 65536.0 + 0.5);
                    if (acc + q > 65536u) q = 65536u - acc;
                    acc += q;
                    weights.push_back(q);
                }
            }
        } else {
            // Exact 1D linear filter (crisp upscaling / 1:1)
            double uc = (d + 0.5) * invSc - 0.5 - srcCropOff;
            int s0 = clamp(int(std::floor(uc)), 0, srcCropLen - 1);
            int s1 = min(s0 + 1, srcCropLen - 1);
            double frac = clamp(uc - s0, 0.0, 1.0);
            if (s0 == s1 || frac < 1e-4) {
                tap.start = s0; tap.count = 1;
                weights.push_back(65536u);
            } else {
                uint32_t w1 = uint32_t(frac * 65536.0 + 0.5);
                tap.start = s0; tap.count = 2;
                weights.push_back(65536u - w1);
                weights.push_back(w1);
            }
        }
        taps[i] = tap;
    }
}

inline shared_ptr<RawStripSource> decodeRawStripSourceOffLock(int resId, int gridCols = 0, int totalFrames = 0) {
    auto fresh = assets::decodeBitmapFresh(resId);
    auto* src = fresh.bmp.get();
    if (!src || !src->GetWidth() || !src->GetHeight()) return {};
    int imgW = int(src->GetWidth()), imgH = int(src->GetHeight());
    int cols = 0, rows = 1, srcFrame = 0, nFrames = 0;
    if (gridCols > 0) {
        if (imgW < gridCols * 32) return {};
        cols = gridCols;
        srcFrame = imgW / cols;
        if (srcFrame <= 0 || imgH < srcFrame) return {};
        rows = imgH / srcFrame;
        nFrames = (totalFrames > 0) ? min(totalFrames, cols * rows) : (cols * rows);
    } else {
        if (imgW < imgH * 8) return {};
        srcFrame = imgH;
        cols = imgW / srcFrame;
        rows = 1;
        nFrames = cols;
    }
    if (nFrames <= 0) return {};

    Gdiplus::Rect rc(0, 0, imgW, imgH);
    Gdiplus::BitmapData bd{};
    if (src->LockBits(&rc, Gdiplus::ImageLockModeRead, PixelFormat32bppPARGB, &bd) != Gdiplus::Ok) return {};

    // Single fast scan to find exact non-transparent union bounding box across all frames (1D strip OR 2D grid!)
    int minX = srcFrame, minY = srcFrame, maxX = -1, maxY = -1;
    for (int f = 0; f < nFrames; f++) {
        int fc = f % cols, fr = f / cols;
        int fx0 = fc * srcFrame, fy0 = fr * srcFrame;
        for (int y = 0; y < srcFrame; y++) {
            const auto* row = reinterpret_cast<const uint32_t*>(static_cast<const BYTE*>(bd.Scan0) + (fy0 + y) * bd.Stride) + fx0;
            bool rowHas = false;
            for (int x = 0; x < srcFrame; x++) {
                if (row[x] >> 24) {
                    if (x < minX) minX = x;
                    if (x > maxX) maxX = x;
                    rowHas = true;
                }
            }
            if (rowHas) {
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
            }
        }
    }
    if (maxX < minX || maxY < minY) { src->UnlockBits(&bd); return {}; }
    minX = max(0, minX - 1); minY = max(0, minY - 1);
    maxX = min(srcFrame - 1, maxX + 1); maxY = min(srcFrame - 1, maxY + 1);
    int cw = maxX - minX + 1, ch = maxY - minY + 1;

    auto rs = make_shared<RawStripSource>();
    rs->framePx = srcFrame;
    rs->frameCount = nFrames;
    rs->cropX = minX; rs->cropY = minY;
    rs->cropW = cw; rs->cropH = ch;
    rs->px.resize(size_t(cw * nFrames) * ch);
    int outStride = cw * nFrames;
    for (int f = 0; f < nFrames; f++) {
        int fc = f % cols, fr = f / cols;
        int fx0 = fc * srcFrame + minX, fy0 = fr * srcFrame + minY;
        for (int y = 0; y < ch; y++) {
            const auto* srow = reinterpret_cast<const uint32_t*>(static_cast<const BYTE*>(bd.Scan0) + (fy0 + y) * bd.Stride) + fx0;
            uint32_t* drow = rs->px.data() + size_t(y) * outStride + size_t(f) * cw;
            memcpy(drow, srow, size_t(cw) * 4);
        }
    }
    src->UnlockBits(&bd);
    return rs;
}

inline shared_ptr<RawStripSource> ensureRawStripSourceByRes(int resId, bool panelOpen, int gridCols = 0, int totalFrames = 0) {
    {
        lock_guard<mutex> lk(scaledStrips.mtx);
        if (auto it = scaledStrips.sources.find(resId); it != scaledStrips.sources.end() && it->second.src) {
            it->second.useSeq = ++scaledStrips.seq;
            return it->second.src;
        }
    }
    auto rs = decodeRawStripSourceOffLock(resId, gridCols, totalFrames);
    if (!rs || rs->px.empty()) return {};
    size_t maxSrc = panelOpen ? ScaledStripCache::MAX_SOURCES_OPEN : ScaledStripCache::MAX_SOURCES;
    lock_guard<mutex> lk(scaledStrips.mtx);
    if (!scaledStrips.sources.count(resId)) {
        while (scaledStrips.sources.size() >= maxSrc) {
            auto victim = min_element(scaledStrips.sources.begin(), scaledStrips.sources.end(),
                                      [](const auto& a, const auto& b) { return a.second.useSeq < b.second.useSeq; });
            scaledStrips.sources.erase(victim);
        }
    }
    scaledStrips.sources[resId] = {++scaledStrips.seq, rs};
    return rs;
}

inline shared_ptr<RawStrip> resampleStripOffLock(const RawStripSource& rs, int targetFramePx) {
    int srcF = rs.framePx, nFrames = rs.frameCount;
    if (targetFramePx == srcF) {
        auto slot = make_shared<RawStrip>();
        slot->framePx = targetFramePx;
        slot->frameCount = nFrames;
        slot->offX = rs.cropX; slot->offY = rs.cropY;
        slot->cropW = rs.cropW; slot->cropH = rs.cropH;
        slot->px = rs.px;
        return slot;
    }
    double sc = double(targetFramePx) / double(srcF);
    int dx0 = clamp(int(std::floor(rs.cropX * sc)), 0, targetFramePx - 1);
    int dy0 = clamp(int(std::floor(rs.cropY * sc)), 0, targetFramePx - 1);
    int dx1 = clamp(int(std::ceil((rs.cropX + rs.cropW) * sc)), dx0 + 1, targetFramePx);
    int dy1 = clamp(int(std::ceil((rs.cropY + rs.cropH) * sc)), dy0 + 1, targetFramePx);
    int dw = dx1 - dx0, dh = dy1 - dy0;

    vector<ResampleTap> xTaps, yTaps;
    vector<uint32_t> xW, yW;
    buildResampleTable(srcF, rs.cropX, rs.cropW, targetFramePx, dx0, dw, xTaps, xW);
    buildResampleTable(srcF, rs.cropY, rs.cropH, targetFramePx, dy0, dh, yTaps, yW);

    auto slot = make_shared<RawStrip>();
    slot->framePx = targetFramePx;
    slot->frameCount = nFrames;
    slot->offX = dx0; slot->offY = dy0;
    slot->cropW = dw; slot->cropH = dh;
    int dstStride = dw * nFrames;
    slot->px.assign(size_t(dstStride) * dh, 0u);

    int srcStride = rs.cropW * nFrames;
    vector<uint32_t> horiz(size_t(dw) * rs.cropH);
    for (int f = 0; f < nFrames; f++) {
        int sOffX = f * rs.cropW;
        int dOffX = f * dw;
        for (int sy = 0; sy < rs.cropH; sy++) {
            const uint32_t* srow = rs.px.data() + size_t(sy) * srcStride + sOffX;
            uint32_t* hrow = horiz.data() + size_t(sy) * dw;
            for (int x = 0; x < dw; x++) {
                const auto& t = xTaps[x];
                if (t.count == 1) { hrow[x] = srow[t.start]; continue; }
                uint32_t sa = 0, sr = 0, sg = 0, sb = 0;
                const uint32_t* wp = xW.data() + t.weightOff;
                for (int k = 0; k < t.count; k++) {
                    uint32_t p = srow[t.start + k];
                    if (!p) continue;
                    uint32_t w = wp[k];
                    sa += (p >> 24) * w;
                    sr += ((p >> 16) & 255u) * w;
                    sg += ((p >> 8) & 255u) * w;
                    sb += (p & 255u) * w;
                }
                if (sa < 32768u) { hrow[x] = 0u; continue; }
                uint32_t a = min(255u, (sa + 32768u) >> 16);
                uint32_t r = min(a, (sr + 32768u) >> 16);
                uint32_t g = min(a, (sg + 32768u) >> 16);
                uint32_t b = min(a, (sb + 32768u) >> 16);
                hrow[x] = (a << 24) | (r << 16) | (g << 8) | b;
            }
        }
        for (int y = 0; y < dh; y++) {
            const auto& t = yTaps[y];
            uint32_t* drow = slot->px.data() + size_t(y) * dstStride + dOffX;
            if (t.count == 1) {
                memcpy(drow, horiz.data() + size_t(t.start) * dw, size_t(dw) * 4);
                continue;
            }
            const uint32_t* wp = yW.data() + t.weightOff;
            for (int x = 0; x < dw; x++) {
                uint32_t sa = 0, sr = 0, sg = 0, sb = 0;
                for (int k = 0; k < t.count; k++) {
                    uint32_t p = horiz[size_t(t.start + k) * dw + x];
                    if (!p) continue;
                    uint32_t w = wp[k];
                    sa += (p >> 24) * w;
                    sr += ((p >> 16) & 255u) * w;
                    sg += ((p >> 8) & 255u) * w;
                    sb += (p & 255u) * w;
                }
                if (sa < 32768u) { drow[x] = 0u; continue; }
                uint32_t a = min(255u, (sa + 32768u) >> 16);
                uint32_t r = min(a, (sr + 32768u) >> 16);
                uint32_t g = min(a, (sg + 32768u) >> 16);
                uint32_t b = min(a, (sb + 32768u) >> 16);
                drow[x] = (a << 24) | (r << 16) | (g << 8) | b;
            }
        }
    }
    return slot;
}

shared_ptr<RawStrip> getScaledStripByRes(int resId, int targetFramePx, bool forcePanelBudget = false, int gridCols = 0, int totalFrames = 0) {
    targetFramePx = clamp(targetFramePx, 64, 320);
    uint64_t key = ScaledStripCache::makeKey(resId, targetFramePx);
    {
        lock_guard<mutex> lk(scaledStrips.mtx);
        if (auto it = scaledStrips.scaled.find(key); it != scaledStrips.scaled.end() && it->second.strip) {
            it->second.useSeq = ++scaledStrips.seq;
            return it->second.strip;
        }
    }
    bool panelOpen = forcePanelBudget || (panel && IsWindowVisible(panel));
    auto rs = ensureRawStripSourceByRes(resId, panelOpen, gridCols, totalFrames);
    if (!rs || rs->px.empty()) return {};
    auto slot = resampleStripOffLock(*rs, targetFramePx);
    size_t maxSc = panelOpen ? ScaledStripCache::MAX_SCALED_OPEN : ScaledStripCache::MAX_SCALED;
    {
        lock_guard<mutex> lk(scaledStrips.mtx);
        if (!scaledStrips.scaled.count(key)) {
            while (scaledStrips.scaled.size() >= maxSc) {
                auto victim = min_element(scaledStrips.scaled.begin(), scaledStrips.scaled.end(),
                                          [](const auto& a, const auto& b) { return a.second.useSeq < b.second.useSeq; });
                scaledStrips.scaled.erase(victim);
            }
        }
        scaledStrips.scaled[key] = {resId, targetFramePx, ++scaledStrips.seq, slot};
    }
    if (!panelOpen) scaledStrips.releaseSources();
    return slot;
}

shared_ptr<RawStrip> getScaledStrip(bool red, int targetFramePx) {
    return getScaledStripByRes(red ? assets::WardRedSpawn : assets::WardGreenSpawn, targetFramePx);
}

inline void stripworker::runJob(const Job& j) {
    if (!j.isUrgent && prewarmGen.load() != j.gen) return;
    if (j.isUrgent && previewReqGen.load() != j.gen) return;
    int targetPx = clamp(j.targetPx, 64, 320);
    if (!scaledStrips.findCached(j.resId, targetPx)) {
        shared_ptr<RawStripSource> rs;
        {
            lock_guard<mutex> lk(scaledStrips.mtx);
            if (auto it = scaledStrips.sources.find(j.resId); it != scaledStrips.sources.end() && it->second.src) {
                it->second.useSeq = ++scaledStrips.seq;
                rs = it->second.src;
            }
        }
        if (!rs) {
            rs = decodeRawStripSourceOffLock(j.resId, j.gridCols, j.totalFrames);
            if (!rs || rs->px.empty()) return;
            lock_guard<mutex> lk(scaledStrips.mtx);
            if (!j.isUrgent && prewarmGen.load() != j.gen) return;
            if (j.isUrgent && previewReqGen.load() != j.gen) return;
            if (!scaledStrips.sources.count(j.resId)) {
                while (scaledStrips.sources.size() >= ScaledStripCache::MAX_SOURCES_OPEN) {
                    auto victim = min_element(scaledStrips.sources.begin(), scaledStrips.sources.end(),
                                              [](const auto& a, const auto& b) { return a.second.useSeq < b.second.useSeq; });
                    scaledStrips.sources.erase(victim);
                }
            }
            scaledStrips.sources[j.resId] = {++scaledStrips.seq, rs};
        }
        if (!j.isUrgent && prewarmGen.load() != j.gen) return;
        if (j.isUrgent && previewReqGen.load() != j.gen) return;
        auto slot = resampleStripOffLock(*rs, targetPx);
        uint64_t key = ScaledStripCache::makeKey(j.resId, targetPx);
        {
            lock_guard<mutex> lk(scaledStrips.mtx);
            if (!j.isUrgent && prewarmGen.load() != j.gen) return;
            if (j.isUrgent && previewReqGen.load() != j.gen) return;
            if (!scaledStrips.scaled.count(key)) {
                while (scaledStrips.scaled.size() >= ScaledStripCache::MAX_SCALED_OPEN) {
                    auto victim = min_element(scaledStrips.scaled.begin(), scaledStrips.scaled.end(),
                                              [](const auto& a, const auto& b) { return a.second.useSeq < b.second.useSeq; });
                    scaledStrips.scaled.erase(victim);
                }
            }
            scaledStrips.scaled[key] = {j.resId, targetPx, ++scaledStrips.seq, slot};
        }
    }
    if (j.isUrgent && previewReqGen.load() == j.gen && hub)
        PostMessageW(hub, WM_STRIP_READY, 0, LPARAM(j.gen));
}

int wardPixelSize(HWND refWin = nullptr);
void prewarmBuiltInStrips(HWND refWin) {
    int wPx = wardPixelSize(refWin);
    float devScale = wPx / 320.f;
    uint64_t myGen = prewarmGen.fetch_add(1) + 1;
    // Read settings on the UI thread; never join worker on UI thread!
    auto green = assets::skinAnimSpec(cfg.value("greenPreset","default"),false);
    auto red = assets::skinAnimSpec(cfg.value("redPreset","default"),true);
    vector<stripworker::Job> jobs;
    for (const auto& sp : {green, red}) {
        if (sp.stripResId)
            jobs.push_back({sp.stripResId, int(sp.drawSz * devScale + .5f), sp.gridCols, sp.totalFrames, myGen, false});
    }
    stripworker::setPrewarm(move(jobs));
}

string addSkinFileToLibrary(const fs::path& src, bool red) {
    if (PathIsUNC(src.c_str()) || !fs::exists(src)) return {};
    auto ext = src.extension().wstring();
    for (auto& ch : ext) ch = towlower(ch);
    if (ext != L".png" && ext != L".gif") return {};
    unique_ptr<Gdiplus::Image> testImg(Gdiplus::Image::FromFile(src.c_str()));
    if (!testImg || testImg->GetLastStatus() != Gdiplus::Ok || !testImg->GetWidth() || !testImg->GetHeight() || testImg->GetWidth() > 4096 || testImg->GetHeight() > 4096)
        return {};
    testImg.reset();

    static unsigned seq = 0;
    string id = "c" + to_string(GetTickCount64()) + "_" + to_string(++seq);
    wstring dstName = wide(id) + ext;
    fs::path dst = skinsDir() / dstName;
    error_code ec;
    fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
    if (ec) return {};

    string displayName = u(src.stem().wstring());
    if (displayName.size() > 36) displayName = displayName.substr(0, 36);
    if (!cfg.contains("customSkins") || !cfg["customSkins"].is_array()) cfg["customSkins"] = J::array();
    cfg["customSkins"].push_back({{"id", id}, {"name", displayName}, {"file", u(dstName)}, {"red", red}});
    return id;
}

void migrateLegacySkins() {
    bool changed = false;
    for (int r = 0; r <= 1; r++) {
        string key = r ? "redSkins" : "greenSkins";
        if (!cfg.contains(key) || !cfg[key].is_array() || cfg[key].empty()) continue;
        string lastId;
        for (auto& item : cfg[key]) {
            if (!item.is_string()) continue;
            string id = addSkinFileToLibrary(wide(item.get<string>()), r != 0);
            if (!id.empty()) lastId = id;
        }
        cfg[key] = J::array();
        if (!lastId.empty()) cfg[r ? "redPreset" : "greenPreset"] = "custom:" + lastId;
        changed = true;
    }
    if (changed) try { writeDB(); } catch (...) {}
}

fs::path findCustomSkinPath(const string& id) {
    if (!cfg.contains("customSkins") || !cfg["customSkins"].is_array()) return {};
    for (auto& s : cfg["customSkins"]) {
        if (s.value("id", "") == id) {
            auto p = skinsDir() / wide(s.value("file", ""));
            if (fs::exists(p)) return p;
        }
    }
    return {};
}

const CachedCustomSkin* getCustomSkinFrames(const string& id) {
    if (auto it = customSkinMem.find(id); it != customSkinMem.end())
        return it->second.frames.empty() ? nullptr : &it->second;
    auto file = findCustomSkinPath(id);
    if (file.empty()) return nullptr;
    unique_ptr<Gdiplus::Image> img(Gdiplus::Image::FromFile(file.c_str()));
    if (!img || img->GetLastStatus() != Gdiplus::Ok || !img->GetWidth() || !img->GetHeight()) return nullptr;
    UINT nFrames = clamp(img->GetFrameCount(&Gdiplus::FrameDimensionTime), 1u, 120u);
    CachedCustomSkin cs;
    cs.delays.assign(nFrames, 75);
    UINT propSz = img->GetPropertyItemSize(PropertyTagFrameDelay);
    if (propSz && nFrames > 1) {
        vector<BYTE> buf(propSz); auto item = (Gdiplus::PropertyItem*)buf.data();
        if (img->GetPropertyItem(PropertyTagFrameDelay, propSz, item) == Gdiplus::Ok && item->length >= nFrames * 4)
            for (UINT i = 0; i < nFrames; i++) cs.delays[i] = clamp(((UINT*)item->value)[i] * 10, 33u, 1000u);
    }
    // Pre-decode frames to crisp 160px max PARGB bitmaps ONCE!
    UINT w = img->GetWidth(), h = img->GetHeight();
    float sc = min(1.f, 160.f / max(1u, max(w, h)));
    int dw = max(1, int(w * sc + .5f)), dh = max(1, int(h * sc + .5f));
    for (UINT f = 0; f < nFrames; f++) {
        if (nFrames > 1) img->SelectActiveFrame(&Gdiplus::FrameDimensionTime, f);
        auto bm = make_unique<Gdiplus::Bitmap>(dw, dh, PixelFormat32bppPARGB);
        Gdiplus::Graphics g(bm.get());
        g.Clear(Gdiplus::Color(0, 0, 0, 0));
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.DrawImage(img.get(), 0, 0, dw, dh);
        cs.frames.push_back(move(bm));
    }
    auto [it, _] = customSkinMem.emplace(id, move(cs));
    return &it->second;
}

bool deleteCustomSkin(const string& id) {
    if (!cfg.contains("customSkins") || !cfg["customSkins"].is_array()) return false;
    auto& arr = cfg["customSkins"];
    for (auto it = arr.begin(); it != arr.end(); ++it) {
        if (it->value("id", "") == id) {
            auto p = skinsDir() / wide(it->value("file", ""));
            error_code ec; fs::remove(p, ec);
            arr.erase(it);
            customDataUriCache.erase(id);
            customSkinMem.erase(id);
            string tag = "custom:" + id;
            if (cfg.value("greenPreset", "") == tag) cfg["greenPreset"] = "default";
            if (cfg.value("redPreset", "") == tag) cfg["redPreset"] = "default";
            return true;
        }
    }
    return false;
}

J customSkinAssets() {
    J out = J::object();
    if (!cfg.contains("customSkins") || !cfg["customSkins"].is_array()) return out;
    for (auto& s : cfg["customSkins"]) {
        string id = s.value("id", "");
        if (id.empty()) continue;
        auto it = customDataUriCache.find(id);
        if (it != customDataUriCache.end()) { out[id] = it->second; continue; }
        auto p = skinsDir() / wide(s.value("file", ""));
        if (!fs::exists(p)) continue;
        ifstream f(p, ios::binary);
        vector<unsigned char> bytes((istreambuf_iterator<char>(f)), {});
        if (bytes.empty() || bytes.size() > 8 * 1024 * 1024) continue;
        auto ext = p.extension().wstring();
        for (auto& ch : ext) ch = towlower(ch);
        string mime = (ext == L".gif") ? "image/gif" : "image/png";
        string uri = "data:" + mime + ";base64," + assets::toBase64(bytes);
        customDataUriCache[id] = uri;
        out[id] = uri;
    }
    return out;
}

// =========================================================================
// 3. Persistent Pre-Allocated DIBSection Surface (ZERO per-frame kernel allocs!)
// =========================================================================
struct LayeredSurface {
    HDC mem = nullptr;
    HBITMAP bmp = nullptr, old = nullptr;
    void* bits = nullptr;
    int w = 0, h = 0;

    bool ensure(int nw, int nh) {
        if (nw <= 0 || nh <= 0) return false;
        if (mem && bmp && w == nw && h == nh) {
            memset(bits, 0, size_t(w) * h * 4);
            return true;
        }
        release();
        BITMAPINFO bi{}; auto& b = bi.bmiHeader;
        b.biSize = sizeof(b); b.biWidth = nw; b.biHeight = -nh;
        b.biPlanes = 1; b.biBitCount = 32; b.biCompression = BI_RGB;
        auto dc = GetDC(nullptr);
        mem = CreateCompatibleDC(dc);
        bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        ReleaseDC(nullptr, dc);
        if (!mem || !bmp || !bits) { release(); return false; }
        old = (HBITMAP)SelectObject(mem, bmp);
        w = nw; h = nh;
        memset(bits, 0, size_t(w) * h * 4);
        return true;
    }
    void present(HWND hwnd, POINT pos, BYTE alpha) {
        if (!mem || !hwnd) return;
        POINT from{}; SIZE sz{w, h};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA};
        UpdateLayeredWindow(hwnd, nullptr, &pos, &sz, mem, &from, 0, &blend, ULW_ALPHA);
    }
    void release() {
        if (mem && old) SelectObject(mem, old);
        if (bmp) DeleteObject(bmp);
        if (mem) DeleteDC(mem);
        mem = nullptr; bmp = nullptr; old = nullptr; bits = nullptr; w = h = 0;
    }
    ~LayeredSurface() { release(); }
};

inline UINT dpiForPoint(POINT p) {
    using Fn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static Fn fn = reinterpret_cast<Fn>(GetProcAddress(LoadLibraryW(L"shcore.dll"), "GetDpiForMonitor"));
    if (fn) {
        if (HMONITOR mon = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST)) {
            UINT dx = 0, dy = 0;
            if (SUCCEEDED(fn(mon, 0, &dx, &dy)) && dx > 0) return dx;
        }
    }
    UINT sys = GetDpiForSystem();
    return sys ? sys : 96;
}

int wardPixelSize(HWND refWin) {
    int dpi = refWin ? int(GetDpiForWindow(refWin)) : int(GetDpiForSystem());
    if (!dpi) dpi = int(GetDpiForSystem());
    if (!dpi) dpi = 96;
    int scalePct = clamp(cfg.value("wardScale", 100), 65, 150);
    // Calibrated default scale: 标准(100%) ≈ 89px @ 125% DPI, 小(75%) ≈ 67px (LOL 1080p), 大(130%) ≈ 116px
    return clamp(MulDiv(248 * scalePct / 100, dpi, 96), 150, 460);
}

void onWardMoved(int wardIdx, int relX, int relY,int member=-1);
void onWardOffsetMoved(int wardIdx, int itemIdx, int offX, int offY, int refW, int refH, int relX, int relY);
void onWardRightCleared(int wardIdx);
void onWardClicked(int slotIdx);
void closeWardPop();
bool hasAnyStayingWard();
bool isOwnWindow(HWND h);
bool isOverlayWin(HWND h);
bool isDesktopWin(HWND h);
HWND realWindowAtPoint(POINT p, bool skipPanel = false);

// =========================================================================
// 4. Unified 8-Slot High-Speed Desktop VFX & Window/Content-Anchored Ward Pool
//    kind: 0=Stealth, 1=Control, 2=TP, 3=3D Scan, 4=Vision Cleared
// =========================================================================
struct FxSlot {
    HWND hwnd = nullptr;
    HWND hitHwnd = nullptr; // Tight ward-body hitbox (~72x88px in 320-space; outer ripples stay 100% click-through!)
    LayeredSurface surf;
    int kind = -1;
    ULONGLONG started = 0, until = 0, nextFrame = 0, lastDraw = 0;
    double startedMs = 0.0, untilMs = 0.0, lastDrawMs = 0.0;
    POINT pos{}, center{};
    int w = 320, h = 320;

    // Window-anchored & content-anchored persistent/transient page-aware ward state
    HWND boundWin = nullptr;
    uint64_t pageVersion = 0, castId = 0;
    int relX = -1, relY = -1;
    int savedWardIdx = -1;
    int savedItemIdx = -1; // -1 for single Stealth ward, >=0 for Group item
    bool persistent = false;
    bool silentAttach = false;
    bool pureVfx = false;
    bool isPreview = false;
    bool isBrowserBound = false;
    bool savedPip = true;

    // Live webpage content-anchor tracking state
    bool hasContentAnchor = false;
    bool contentVisible = false;
    RECT contentRect{};
    RECT clipRect{};
    int anchorOffX = 0, anchorOffY = 0, anchorW = 0, anchorH = 0;

    // Smooth per-ward hover brightness transition (100ms, ONLY affects this single ward)
    bool hovered = false;
    float hoverGlow = 0.f;
    ULONGLONG hoverTickMs = 0;

    // Cached skin pointers (non-owning, zero allocation per cast!)
    const CachedCustomSkin* custom = nullptr;
    Gdiplus::Bitmap* preset = nullptr;
    assets::SkinAnimSpec animSpec{};
    assets::SkinDeathSpec deathSpec{};
    bool deathRed = true;
    bool use3dStrip = false;
    UINT frame = 0;

    bool active() const { return kind >= 0 && hwnd != nullptr; }
    void hideHit() {
        hovered = false; hoverGlow = 0.f; hoverTickMs = 0;
        if (hitHwnd && IsWindowVisible(hitHwnd)) ShowWindow(hitHwnd, SW_HIDE);
    }
    void hide() {
        if (hitHwnd && GetCapture() == hitHwnd) ReleaseCapture();
        kind = -1;
        started = until = nextFrame = lastDraw = 0;
        startedMs = untilMs = lastDrawMs = 0.0;
        relX = relY = -1;
        boundWin = nullptr;
        pageVersion = castId = 0;
        savedWardIdx = -1;
        savedItemIdx = -1;
        persistent = false;
        silentAttach = false;
        pureVfx = false;
        isPreview = false;
        isBrowserBound = false;
        hasContentAnchor = false;
        contentVisible = false;
        contentRect = {};
        clipRect = {};
        anchorOffX = anchorOffY = anchorW = anchorH = 0;
        hovered = false;
        hoverGlow = 0.f;
        hoverTickMs = 0;
        custom = nullptr;
        preset = nullptr;
        animSpec = {};
        deathSpec = {};
        deathRed = true;
        use3dStrip = false;
        if (hwnd) ShowWindow(hwnd, SW_HIDE);
        if (hitHwnd) ShowWindow(hitHwnd, SW_HIDE);
    }
};
constexpr int FX_SLOTS = 8;
FxSlot fxPool[FX_SLOTS];
int draggingWardSlot = -1;
POINT wardDragStartCursor{}, wardDragStartCenter{};
bool wardDragMoved = false;

void syncSlotHitBox(FxSlot& s, bool show) {
    if (!s.hitHwnd) return;
    if (!show || !s.active() || !s.persistent || s.kind > 1) {
        s.hideHit();
        return;
    }
    if(activeCasts)return;
    float sc = s.w / 320.f;
    int hw = max(46, int(72.f * sc + .5f));
    int hh = max(56, int(88.f * sc + .5f));
    int hx = s.center.x - hw / 2;
    int hy = s.center.y - int(80.f * sc + .5f);
    RECT current{};
    if (IsWindowVisible(s.hitHwnd) && GetWindowRect(s.hitHwnd,&current) &&
        current.left==hx && current.top==hy && current.right==hx+hw && current.bottom==hy+hh) return;
    SetWindowPos(s.hitHwnd, HWND_TOPMOST, hx, hy, hw, hh, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

int findSlotByHitHwnd(HWND h) {
    if (!h) return -1;
    for (int i = 0; i < FX_SLOTS; i++) if (fxPool[i].hitHwnd == h) return i;
    return -1;
}

void initFxPool(HINSTANCE inst) {
    DWORD ex = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT;
    DWORD hitEx = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_NOACTIVATE;
    for (int i = 0; i < FX_SLOTS; i++) {
        fxPool[i].hwnd = CreateWindowExW(ex, L"WayFX", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, inst, nullptr);
        fxPool[i].hitHwnd = CreateWindowExW(hitEx, L"WayWardHit", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, inst, nullptr);
        if (fxPool[i].hitHwnd) SetLayeredWindowAttributes(fxPool[i].hitHwnd, 0, 1, LWA_ALPHA);
    }
    fxWin = fxPool[0].hwnd;
    sprite = fxPool[0].hwnd;
}

// Hardware-VSync animation clock via DwmFlush():
// - 0.0% idle CPU (parks on condition_variable when no FX active; thread spawns lazily on first FX!)
// - Eliminates Win32 WM_TIMER 15.625ms/31.25ms aliasing -> dead-locked 60 FPS on 60/120/144/165Hz monitors!
namespace fxvsync {
constexpr UINT WM_FX_VSYNC = WM_APP + 41;
inline mutex mtx;
inline condition_variable cv;
inline atomic<bool> active{false}, stopReq{false}, pendingPost{false}, started{false};
inline atomic<ULONGLONG> lastPostMs{0};
inline atomic<HWND> targetHub{nullptr};
inline thread worker;

inline void loop() {
    while (!stopReq.load(memory_order_acquire)) {
        {
            unique_lock<mutex> lk(mtx);
            cv.wait(lk, [] { return stopReq.load(memory_order_relaxed) || active.load(memory_order_relaxed); });
            if (stopReq.load(memory_order_relaxed)) break;
        }
        if (FAILED(DwmFlush())) Sleep(16);
        if (!active.load(memory_order_acquire) || stopReq.load(memory_order_acquire)) continue;
        HWND h = targetHub.load(memory_order_relaxed);
        ULONGLONG now = GetTickCount64();
        if (pendingPost.load(memory_order_acquire) && now - lastPostMs.load(memory_order_relaxed) > 120)
            pendingPost.store(false, memory_order_release);
        if (h && !pendingPost.exchange(true)) {
            lastPostMs.store(now, memory_order_relaxed);
            if (!PostMessageW(h, WM_FX_VSYNC, 0, 0)) pendingPost.store(false);
        }
    }
}

inline void setActive(HWND h, bool on) {
    if (on && active.load(memory_order_acquire) && started.load(memory_order_acquire) && targetHub.load(memory_order_relaxed) == h)
        return;
    if (!on && !active.load(memory_order_acquire))
        return;
    bool notify = false;
    {
        lock_guard<mutex> lk(mtx);
        targetHub.store(h, memory_order_relaxed);
        bool prev = active.exchange(on, memory_order_release);
        if (on) {
            if (!started.load(memory_order_relaxed)) {
                stopReq.store(false, memory_order_relaxed);
                pendingPost.store(false, memory_order_relaxed);
                started.store(true, memory_order_release);
                worker = thread(loop);
            } else if (!prev) {
                pendingPost.store(false, memory_order_release);
            }
            notify = !prev;
        }
    }
    if (notify) cv.notify_one();
}

inline void shutdown() {
    {
        lock_guard<mutex> lk(mtx);
        active.store(false, memory_order_release);
        stopReq.store(true, memory_order_release);
    }
    cv.notify_all();
    if (worker.joinable()) worker.join();
    {
        lock_guard<mutex> lk(mtx);
        started.store(false, memory_order_release);
        stopReq.store(false, memory_order_release);
        pendingPost.store(false, memory_order_relaxed);
    }
}
} // namespace fxvsync

// Keep animation time continuous. Scroll tracking moves windows independently.
constexpr UINT idleWardMs = 50;
UINT fxTimerMs = 0;

void hideArt() {
    closeWardPop();
    for (auto& s : fxPool) if (s.active() && s.persistent && !s.pureVfx) s.hide();
    ownerWin = nullptr;
}

void hidePreviewFX() {
    stripworker::previewReqGen.fetch_add(1);
    for (auto& s : fxPool) if (s.active() && s.isPreview) s.hide();
}

void hideFX() {
    closeWardPop();
    KillTimer(hub, 14);
    fxTimerMs = 0;
    fxvsync::setActive(hub, false);
    for (auto& s : fxPool) s.hide();
    ownerWin = nullptr;
}

void shutdownFxPool() {
    hideFX();
    fxvsync::shutdown();
    for (auto& s : fxPool) s.surf.release();
}

void paintWardSlot(Gdiplus::Graphics& g, FxSlot& s, float t) {
    using namespace Gdiplus;
    bool red = (s.kind == 1);
    auto* rawBits = static_cast<uint32_t*>(s.surf.bits);
    castfx::renderWardGround(g, t, red, rawBits, s.w, s.h);

    float topY = -84.f;
    // Authentic LOL stealth fade (matched to 2026 gameplay f279..f285): stays solid during bloom & first breath (0..1.85s),
    // then turns softly translucent (~74%), while top vision orb & ground radar glow remain 100% luminous!
    float stealthBase = (!red && t > 1.85f) ? (1.f - 0.26f * castfx::smooth(1.85f, 2.35f, t)) : 1.f;
    float stealthAlpha = min(1.f, stealthBase + 0.14f * s.hoverGlow);
    float hoverLift = s.hoverGlow * 0.11f; // ~11% perceptual brightness lift across 100ms transition
    float devScale = s.w / 320.f;

    if (s.use3dStrip && s.animSpec.stripResId) {
        const auto& sp = s.animSpec;
        float drawSz = sp.drawSz;
        int targetPx = int(drawSz * devScale + .5f);
        if (auto strip = getScaledStripByRes(sp.stripResId, targetPx, false, sp.gridCols, sp.totalFrames)) {
            int fc = max(1, strip->frameCount);
            float spawnDur = max(0.05f, sp.spawnDur);
            int spawnCount = clamp(sp.spawnFrames, 1, fc);
            int fiA = 0, fiB = 0;
            float lerpFrac = 0.f;
            float bob = 0.f;
            if (t < spawnDur || fc <= spawnCount) {
                float pos = castfx::sat(t / spawnDur) * float(max(0, spawnCount - 1));
                fiA = clamp(int(std::floor(pos)), 0, spawnCount - 1);
                if (fiA >= min(4, spawnCount / 4) && t < spawnDur) {
                    lerpFrac = pos - float(fiA);
                    fiB = (fiA + 1 < spawnCount) ? (fiA + 1) : ((fc > spawnCount) ? spawnCount : fiA);
                } else {
                    fiB = fiA;
                }
                if (fc <= spawnCount && t >= spawnDur) {
                    // True 60 FPS smooth C++ harmonic levitation for static-idle hover skins (classic/notward/bloodmoon)!
                    float amp = (sp.hoverAmp > 0.f) ? sp.hoverAmp : 1.5f;
                    float easeIn = castfx::smooth(spawnDur, spawnDur + 0.35f, t);
                    bob = -amp * easeIn * std::sin((t - spawnDur) * (castfx::tau / max(0.5f, sp.idlePeriod)));
                }
            } else {
                // Full native 24-30 FPS Riot idle loop + sub-frame temporal interpolation for silky 60 FPS motion!
                int idleCount = fc - spawnCount;
                float idlePeriod = max(0.25f, sp.idlePeriod);
                float ip = std::fmod((t - spawnDur) / idlePeriod, 1.f);
                if (ip < 0.f) ip += 1.f;
                float pos = ip * float(idleCount);
                int idx0 = clamp(int(std::floor(pos)), 0, idleCount - 1);
                int idx1 = (idx0 + 1) % idleCount;
                fiA = spawnCount + idx0;
                fiB = spawnCount + idx1;
                lerpFrac = pos - float(idx0);
            }
            float x = 160.f - drawSz / 2.f;
            // Exact ground anchor alignment: base sits dead on (160, 212)!
            float y = 212.f - drawSz * sp.groundFrac + bob;
            float riseFrac = castfx::smooth(0.f, max(0.08f, sp.riseDur), t);
            topY = sp.topYBase - sp.topYRise * riseFrac + bob;

            float alpha = castfx::sat(t / .03f) * stealthAlpha;
            g.Flush(FlushIntentionSync);
            int cw = strip->cropW, ch = strip->cropH;
            castfx::pix::blitSpriteLerp(rawBits, s.w, s.h,
                                        strip->px.data(), cw * fc, fiA * cw, fiB * cw, 0, cw, ch,
                                        int(x * devScale + .5f) + strip->offX,
                                        int(y * devScale + .5f) + strip->offY, lerpFrac, alpha, hoverLift);
        }
    } else {
        Bitmap* bm = (s.custom && !s.custom->frames.empty())
            ? s.custom->frames[s.frame % s.custom->frames.size()].get()
            : s.preset;
        if (bm) {
            auto bw = bm->GetWidth(), bh = bm->GetHeight();
            float targetH = s.custom ? 116.f : 106.f;
            float scale = targetH / max(1u, max(bw, bh));
            float dw = bw * scale, dh = bh * scale;
            float emerge = castfx::smooth(0.f, .24f, t);
            float unfurl = castfx::smooth(.16f, .42f, t);
            float settle = (t > .24f) ? std::sin(22.f * (t - .24f)) * std::exp(-11.f * (t - .24f)) : 0.f;
            float sx = 0.22f + 0.42f * emerge + 0.36f * unfurl + 0.09f * settle;
            float sy = 0.14f + 1.06f * emerge - 0.20f * unfurl - 0.07f * settle;
            float drawW = max(4.f, dw * sx), drawH = max(4.f, dh * sy);
            float baseAnchorY = 212.f + dh * 0.12f;
            float x = 160.f - drawW / 2.f;
            float y = baseAnchorY - drawH;
            topY = (y - 212.f);

            float alpha = castfx::sat(t / .07f) * stealthAlpha;
            g.SetCompositingQuality(CompositingQualityHighSpeed);
            g.SetInterpolationMode(InterpolationModeBilinear);
            if (alpha < 0.99f || hoverLift > 0.002f) {
                float gain = 1.f + hoverLift;
                float bias = hoverLift * 0.22f;
                ColorMatrix cm = {
                    gain,0,0,0,0,
                    0,gain,0,0,0,
                    0,0,gain,0,0,
                    0,0,0,alpha,0,
                    bias,bias,bias,0,1
                };
                ImageAttributes ia;
                ia.SetColorMatrix(&cm, ColorMatrixFlagsDefault, ColorAdjustTypeBitmap);
                g.DrawImage(bm, RectF(x, y, drawW, drawH), 0.f, 0.f, float(bw), float(bh), UnitPixel, &ia);
            } else {
                g.DrawImage(bm, RectF(x, y, drawW, drawH));
            }
        }
    }

    // Route 1 unified white countdown bar semantics:
    // - Normal saved Stealth Wards (both 短暂显示 & 常驻窗口): ALWAYS reflects true remaining lifetime (starts at 100%, zero jump-back!)
    // - Pure-VFX transient & skin preview Stealth Wards: smoothly drains 100% -> 0% across the 2.5s visual display
    float remainFrac = 1.f;
    if (!red) {
        if (!s.pureVfx && !s.isPreview) {
            if (s.savedWardIdx >= 0 && s.savedWardIdx < (int)book.size()) {
                const auto& w = book[s.savedWardIdx];
                if (w.expires > 0 && w.created > 0 && w.expires > w.created) {
                    long long nowSec = time(nullptr);
                    long long left = max(0LL, w.expires - nowSec);
                    remainFrac = clamp(float(double(left) / double(w.expires - w.created)), 0.f, 1.f);
                }
            }
        } else if (!s.persistent && s.until > s.started && s.until < ULLONG_MAX) {
            ULONGLONG nowMs = GetTickCount64();
            ULONGLONG left = (s.until > nowMs) ? (s.until - nowMs) : 0;
            remainFrac = clamp(float(double(left) / double(s.until - s.started)), 0.f, 1.f);
        }
    }

    castfx::renderWardTop(g, t, red, s.savedPip, topY, rawBits, s.w, s.h, remainFrac);
}

void paintWardDeathSlot(Gdiplus::Graphics& g, FxSlot& s, float t) {
    using namespace Gdiplus;
    auto* rawBits = static_cast<uint32_t*>(s.surf.bits);
    float devScale = s.w / 320.f;
    const auto& sp = s.deathSpec;

    // Softly fading ground contact shadow as the ward collapses/vanishes
    float shFade = 1.f - castfx::smooth(0.f, min(0.55f, sp.dur * 0.65f), t);
    if (shFade > 0.02f && rawBits) {
        castfx::pix::fillHalo(rawBits, s.w, s.h, 160.f * devScale, 215.f * devScale,
                              30.f * devScale, 16.f * devScale, 0x05090e, 0.34f * shFade);
    }

    // Official Riot 3D ward death animation strip (sub-frame interpolated at 60 FPS!)
    if (sp.stripResId && t < sp.dur + 0.04f) {
        int targetPx = int(sp.drawSz * devScale + .5f);
        if (auto strip = getScaledStripByRes(sp.stripResId, targetPx, false, sp.gridCols, sp.totalFrames)) {
            int fc = max(1, strip->frameCount);
            float dur = max(0.10f, sp.dur);
            float pos = castfx::sat(t / dur) * float(max(0, fc - 1));
            int fiA = clamp(int(std::floor(pos)), 0, fc - 1);
            int fiB = min(fc - 1, fiA + 1);
            float lerpFrac = pos - float(fiA);
            float x = 160.f - sp.drawSz / 2.f;
            float y = 212.f - sp.drawSz * sp.groundFrac;
            g.Flush(FlushIntentionSync);
            int cw = strip->cropW, ch = strip->cropH;
            castfx::pix::blitSpriteLerp(rawBits, s.w, s.h,
                                        strip->px.data(), cw * fc, fiA * cw, fiB * cw, 0, cw, ch,
                                        int(x * devScale + .5f) + strip->offX,
                                        int(y * devScale + .5f) + strip->offY, lerpFrac, 1.f, 0.f);
        }
    }

    // Authentic League ward-kill starburst needles + tiny crystal specks (yellow-lime for Stealth, violet-purple for Control!)
    castfx::renderClearBurst(g, t, s.deathRed, rawBits, s.w, s.h);
}

// Instant zero-redraw window/content position sync when window moves or webpage scrolls!
bool updateSlotAnchorPos(FxSlot& s) {
    if (!s.boundWin) return true;
    if (!IsWindow(s.boundWin) || IsIconic(s.boundWin)) return false;
    if (isDesktopWin(s.boundWin)) {
        // Desktop wallpaper never moves/resizes — keep exact screen coordinates across multi-monitors!
        s.pos = {s.center.x - s.w / 2, s.center.y - s.h * 66 / 100};
        return true;
    }
    RECT wr{};
    if (!GetWindowRect(s.boundWin, &wr)) return false;
    if (s.hasContentAnchor) {
        if (!s.contentVisible) return false;
        POINT pt = computeContentAnchorPoint(s.contentRect, s.anchorOffX, s.anchorOffY, s.anchorW, s.anchorH,
                                             (s.clipRect.right > s.clipRect.left) ? &s.clipRect : &wr);
        const RECT& clip = (s.clipRect.right > s.clipRect.left && s.clipRect.bottom > s.clipRect.top) ? s.clipRect : wr;
        if (pt.y < clip.top + 4 || pt.y > clip.bottom - 4 || pt.x < clip.left + 4 || pt.x > clip.right - 4)
            return false;
        s.center = pt;
        s.pos = {s.center.x - s.w / 2, s.center.y - s.h * 66 / 100};
        return true;
    }
    int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    // Hide gracefully if window shrunk smaller than ward anchor so ward never floats outside window!
    if (s.relX < 12 || s.relY < 16 || s.relX > ww - 12 || s.relY > wh - 12) return false;
    s.center = {wr.left + s.relX, wr.top + s.relY};
    s.pos = {s.center.x - s.w / 2, s.center.y - s.h * 66 / 100};
    return true;
}

// True Z-order visibility check (~0.01ms): visible whenever boundWin isn't covered at `pt` by another opaque window!
// Works cleanly when Workbench is open, on split-screen / dual monitors, AND on open desktop wallpaper!
bool isAnchorVisibleOnScreen(HWND boundWin, POINT pt) {
    if (!boundWin) return true;
    if (!IsWindow(boundWin) || !IsWindowVisible(boundWin) || IsIconic(boundWin)) return false;
    for (HWND h = GetWindow(boundWin, GW_HWNDPREV); h; h = GetWindow(h, GW_HWNDPREV)) {
        if (!IsWindowVisible(h) || isOverlayWin(h) || IsIconic(h)) continue;
        RECT r{};
        if (!GetWindowRect(h,&r) || !PtInRect(&r,pt) || r.right-r.left<=40 || r.bottom-r.top<=40) continue;
        if (isDesktopWin(h)) continue;
        LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
        if (ex & (WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW)) continue;
        DWORD cloaked = 0;
        DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
        if (!cloaked) return false;
    }
    return true;
}

void tickFX();

void syncWindowMoved(HWND movedWin) {
    if (!movedWin) return;
    bool woke = false;
    for (int i = 0; i < FX_SLOTS; i++) {
        auto& s = fxPool[i];
        if (!s.active() || !s.persistent || s.boundWin != movedWin || i == draggingWardSlot) continue;
        if (!updateSlotAnchorPos(s) || !isAnchorVisibleOnScreen(s.boundWin, s.center)) {
            if (IsWindowVisible(s.hwnd)) ShowWindow(s.hwnd, SW_HIDE);
            s.hideHit();
            continue;
        }
        if (!IsWindowVisible(s.hwnd)) woke = true;
        SetWindowPos(s.hwnd, HWND_TOPMOST, s.pos.x, s.pos.y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        syncSlotHitBox(s, true);
    }
    if (woke) tickFX();
}

void syncWindowVisibility() {
    bool woke = false;
    for (int i = 0; i < FX_SLOTS; i++) {
        auto& s = fxPool[i];
        if (!s.active() || !s.persistent || !s.boundWin || i == draggingWardSlot) continue;
        if (!IsWindow(s.boundWin)) { s.hide(); continue; }
        bool show = (!paused && updateSlotAnchorPos(s) && isAnchorVisibleOnScreen(s.boundWin, s.center));
        if (!show) {
            if (IsWindowVisible(s.hwnd)) ShowWindow(s.hwnd, SW_HIDE);
            s.hideHit();
        } else {
            if (!IsWindowVisible(s.hwnd)) woke = true;
            SetWindowPos(s.hwnd, HWND_TOPMOST, s.pos.x, s.pos.y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
            syncSlotHitBox(s, true);
        }
    }
    if (woke) tickFX();
}

void bindSkinToSlot(FxSlot& s, bool red);

void refreshPersistentStyle() {
    for (auto& s : fxPool) {
        if (!s.active() || s.kind > 1) continue;
        s.w = s.h = wardPixelSize(s.boundWin ? s.boundWin : panel);
        if (s.boundWin && s.persistent) updateSlotAnchorPos(s);
        else s.pos = {s.center.x - s.w / 2, s.center.y - s.h * 66 / 100};
        s.lastDraw = 0; s.lastDrawMs = 0.0;
    }
}

void rebindActiveWardSkins(bool skipPreview = false) {
    for (auto& s : fxPool) {
        if (!s.active() || s.kind > 1) continue;
        if (skipPreview && s.isPreview) continue;
        bindSkinToSlot(s, s.kind == 1);
        s.nextFrame = GetTickCount64() + (s.custom && !s.custom->delays.empty() ? s.custom->delays[0] : 0);
        s.lastDraw = 0; s.lastDrawMs = 0.0;
    }
}

void tickFX() {
    auto now = GetTickCount64();
    double nowHi = nowMsPrecise();
    bool anyActive = false, anyDrawing = false, needVsync = false;
    using namespace Gdiplus;

    for (int i = 0; i < FX_SLOTS; i++) {
        auto& s = fxPool[i];
        if (!s.active()) continue;
        if (paused) { if (IsWindowVisible(s.hwnd)) ShowWindow(s.hwnd, SW_HIDE); s.hideHit(); anyActive = true; continue; }
        if (!s.persistent && ((s.untilMs > 0.0) ? (nowHi >= s.untilMs) : (now >= s.until))) { s.hide(); continue; }
        if (!s.persistent && !s.pureVfx && s.boundWin) {
            if (!IsWindow(s.boundWin) || IsIconic(s.boundWin) || !IsWindowVisible(s.boundWin)) { s.hide(); continue; }
        }
        if (s.persistent && s.boundWin && i != draggingWardSlot) {
            if (!IsWindow(s.boundWin)) { s.hide(); continue; }
            POINT oldPos = s.pos;
            bool visibleNow = updateSlotAnchorPos(s) && isAnchorVisibleOnScreen(s.boundWin, s.center);
            if (!visibleNow) {
                if (IsWindowVisible(s.hwnd)) ShowWindow(s.hwnd, SW_HIDE);
                s.hideHit();
                anyActive = true;
                continue;
            }
            if (oldPos.x != s.pos.x || oldPos.y != s.pos.y) {
                SetWindowPos(s.hwnd, HWND_TOPMOST, s.pos.x, s.pos.y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                syncSlotHitBox(s, true);
            }
        }
        anyActive = true;
        anyDrawing = true;
        // Smooth 100ms per-ward hover brightness transition (ONLY for hovered slot!)
        bool hoverAnim = false;
        float hoverTarget = s.hovered ? 1.f : 0.f;
        if (fabsf(s.hoverGlow - hoverTarget) > 0.002f) {
            ULONGLONG prev = s.hoverTickMs ? s.hoverTickMs : now;
            float dt = float(min<ULONGLONG>(60, max<ULONGLONG>(1, now - prev))) / 100.f;
            s.hoverTickMs = now;
            if (s.hovered) s.hoverGlow = min(1.f, s.hoverGlow + dt);
            else s.hoverGlow = max(0.f, s.hoverGlow - dt);
            hoverAnim = true;
        } else {
            s.hoverGlow = hoverTarget;
            s.hoverTickMs = 0;
        }

        float attachSkip = max(s.use3dStrip ? (s.animSpec.spawnDur + 0.05f) : 0.90f, (s.kind == 1) ? 0.90f : 2.40f);
        double elapsedMs = (s.startedMs > 0.0) ? max(0.0, nowHi - s.startedMs) : double(now - s.started);
        float t = float(elapsedMs / 1000.0) + (s.silentAttach ? attachSkip : 0.f);
        // Keep full 60 FPS across the ENTIRE spawn + first full idle cycle (so pop-out gags in bush/gamerporo never drop FPS!),
        // then suspend the display-rate worker when all visible slots are settled.
        float burstEnd = 2.80f;
        if (s.use3dStrip) {
            bool hasIdle = s.animSpec.totalFrames > s.animSpec.spawnFrames;
            burstEnd = max(2.80f, hasIdle ? (s.animSpec.spawnDur + s.animSpec.idlePeriod) : (s.animSpec.spawnDur + 1.60f));
        }
        bool inBurst = hoverAnim || (s.kind >= 2) || !s.persistent || (!s.silentAttach && t < burstEnd) ||
                       ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0 && s.persistent && s.boundWin && !isDesktopWin(s.boundWin));

        const bool animatedCustom = s.custom && s.custom->frames.size()>1;
        needVsync |= inBurst || animatedCustom;
        double minStep = inBurst ? 13.5 : (animatedCustom ? 28.0 : idleWardMs-5.0);
        if (!hoverAnim && s.lastDrawMs > 0.0 && (nowHi - s.lastDrawMs) < minStep) continue;
        s.lastDraw = now;
        s.lastDrawMs = nowHi;

        if (s.custom && s.custom->frames.size() > 1 && now >= s.nextFrame) {
            s.frame = (s.frame + 1) % UINT(s.custom->frames.size());
            s.nextFrame = now + s.custom->delays[s.frame];
        }

        if (s.surf.ensure(s.w, s.h)) {
            {
                Bitmap surface(s.w, s.h, s.w * 4, PixelFormat32bppPARGB, (BYTE*)s.surf.bits);
                Graphics g(&surface);
                auto* rawBits = static_cast<uint32_t*>(s.surf.bits);
                if (s.kind == 0 || s.kind == 1) {
                    g.ScaleTransform(s.w / 320.f, s.h / 320.f);
                    paintWardSlot(g, s, t);
                } else if (s.kind == 2) {
                    g.ScaleTransform(s.w / 260.f, s.h / 360.f);
                    castfx::renderTeleport(g, t, rawBits, s.w, s.h);
                } else if (s.kind == 3) {
                    g.ScaleTransform(s.w / 380.f, s.h / 340.f);
                    castfx::renderScan(g, t, rawBits, s.w, s.h);
                } else if (s.kind == 4) {
                    g.ScaleTransform(s.w / 320.f, s.h / 320.f);
                    if (s.deathSpec.stripResId) paintWardDeathSlot(g, s, t);
                    else castfx::renderClear(g, t, rawBits, s.w, s.h, s.deathRed);
                }
            }
            double leftMs = (s.untilMs > 0.0) ? max(0.0, s.untilMs - nowHi) : double(s.until > now ? s.until - now : 0);
            float fade = s.persistent ? 1.f : min(1.f, float(leftMs / 420.0));
            BYTE aByte = (s.kind <= 1) ? BYTE(clamp(cfg.value("skinAlpha", 96), 20, 100) * 2.55f * fade + .5f)
                       : (s.kind == 4 && s.deathSpec.stripResId) ? BYTE(clamp(cfg.value("skinAlpha", 96), 20, 100) * 2.55f + .5f)
                       : 255;
            s.surf.present(s.hwnd, s.pos, aByte);
            if (!IsWindowVisible(s.hwnd))
                SetWindowPos(s.hwnd, HWND_TOPMOST, s.pos.x, s.pos.y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
            if (s.persistent && i != draggingWardSlot) syncSlotHitBox(s, true);
        }
    }

    if (needVsync && hub) {
        if (fxTimerMs) { KillTimer(hub, 14); fxTimerMs = 0; }
        fxvsync::setActive(hub, true);
    } else if (anyActive && hub) {
        // One shared timer for all idle wards, regardless of display refresh rate.
        UINT slow = paused ? 1000 : (anyDrawing ? idleWardMs : 250);
        if (fxTimerMs != slow) {
            if (!SetTimer(hub,14,slow,nullptr)) { fxvsync::setActive(hub,true); return; }
            fxTimerMs = slow;
        }
        fxvsync::setActive(hub, false);
    } else {
        fxvsync::setActive(hub, false);
        if (fxTimerMs) {
            KillTimer(hub, 14);
            fxTimerMs = 0;
        }
    }
}

int allocFxSlot() {
    // 1. Prefer free slot
    for (int i = 0; i < FX_SLOTS; i++) if (!fxPool[i].active()) return i;
    // 2. Otherwise recycle oldest transient slot before touching persistent slots
    int idx = -1; ULONGLONG oldest = ULLONG_MAX;
    for (int i = 0; i < FX_SLOTS; i++) {
        if (!fxPool[i].persistent && fxPool[i].started < oldest) { oldest = fxPool[i].started; idx = i; }
    }
    if (idx >= 0) return idx;
    // 3. All persistent: recycle oldest slot
    for (int i = 0; i < FX_SLOTS; i++) {
        if (fxPool[i].started < oldest) { oldest = fxPool[i].started; idx = i; }
    }
    return idx;
}

void bindSkinToSlot(FxSlot& s, bool red) {
    s.custom = nullptr; s.preset = nullptr; s.animSpec = {}; s.use3dStrip = false; s.frame = 0;
    string skinName = cfg.value(red ? "redPreset" : "greenPreset", "default");
    if (skinName.starts_with("custom:")) {
        s.custom = getCustomSkinFrames(skinName.substr(7));
    }
    if (!s.custom) {
        string builtIn = skinName.starts_with("custom:") ? "default" : skinName;
        s.animSpec = assets::skinAnimSpec(builtIn, red);
        s.use3dStrip = (s.animSpec.stripResId != 0);
        s.preset = assets::get(assets::skinIdFromName(builtIn, red));
    }
}

int spawnWardSlot(bool red, HWND targetWin, POINT p, bool withSound, bool persistent,
                  bool silentAttach = false, bool pureVfx = false, int savedIdx = -1, bool showPip = true,
                  uint64_t pageVer = 0, bool isBrowser = false, bool isPreview = false, int member = -1) {
    // Avoid duplicating the exact same saved persistent ward on the same window
    if (savedIdx >= 0 && targetWin) {
        for (int i = 0; i < FX_SLOTS; i++) {
            if (fxPool[i].active() && fxPool[i].persistent && fxPool[i].boundWin == targetWin && fxPool[i].savedWardIdx == savedIdx && fxPool[i].savedItemIdx == member) {
                fxPool[i].pageVersion = pageVer;
                return i;
            }
        }
    }
    int idx = allocFxSlot();
    if (idx < 0 || !fxPool[idx].hwnd) return -1;

    auto& s = fxPool[idx];
    s.hide();
    s.kind = red ? 1 : 0;
    s.center = p;
    s.lastDraw = 0; s.lastDrawMs = 0.0;
    s.persistent = persistent;
    s.silentAttach = silentAttach;
    s.pureVfx = pureVfx;
    s.isPreview = isPreview;
    s.isBrowserBound = isBrowser;
    s.pageVersion = pageVer;
    s.savedWardIdx = savedIdx;
    s.savedItemIdx = member;
    s.savedPip = showPip;
    s.w = s.h = wardPixelSize(targetWin ? targetWin : panel);
    s.pos = {p.x - s.w / 2, p.y - s.h * 66 / 100};
    bindSkinToSlot(s, red);
    // Warm strip BEFORE stamping t=0 & playing audio so frame 0 starts dead-on 0.000s with zero spawn skip!
    if (s.use3dStrip && s.animSpec.stripResId) {
        int targetPx = int(s.animSpec.drawSz * (s.w / 320.f) + .5f);
        getScaledStripByRes(s.animSpec.stripResId, targetPx, false, s.animSpec.gridCols, s.animSpec.totalFrames);
    }
    s.started = GetTickCount64();
    s.startedMs = nowMsPrecise();
    if (persistent && targetWin && IsWindow(targetWin)) {
        RECT wr{}; GetWindowRect(targetWin, &wr);
        s.boundWin = targetWin;
        s.relX = int(p.x - wr.left);
        s.relY = int(p.y - wr.top);
        s.until = ULLONG_MAX;
        s.untilMs = 0.0;
    } else if (persistent && pureVfx) {
        // Pure-VFX persistent ward dropped on open wallpaper stays anchored freely on desktop!
        s.boundWin = nullptr;
        s.until = ULLONG_MAX;
        s.untilMs = 0.0;
    } else {
        s.persistent = false;
        // Track originating window on transient saved wards so tab-switch immediately ends stale animation!
        s.boundWin = (!pureVfx && targetWin && IsWindow(targetWin)) ? targetWin : nullptr;
        // Uniform crisp preview lifetime (2.8s) across all skins so every skin finishes spawn + idle beat cleanly without lingering!
        double durMs = isPreview ? 2800.0 : double(red ? 2750 : 2500);
        s.until = s.started + ULONGLONG(durMs);
        s.untilMs = s.startedMs + durMs;
    }
    s.nextFrame = s.started + (s.custom && !s.custom->delays.empty() ? s.custom->delays[0] : 0);
    if (withSound) playSfx(red ? 1 : 0, isPreview);
    tickFX();
    return idx;
}

void spawnPoolFX(int kind, POINT p, bool withSound = true, HWND anchorWin = nullptr, bool pureVfx = false, bool clearRed = true) {
    if (kind == 0 || kind == 1) {
        bool stay = (cfg.value("mode", 0) == 1) && (pureVfx || (anchorWin && IsWindow(anchorWin)));
        // Show authentic LOL pips + Stealth countdown bar in Pure-VFX mode too!
        spawnWardSlot(kind == 1, anchorWin, p, withSound, stay, false, pureVfx, -1, true);
        return;
    }
    int idx = allocFxSlot();
    if (idx < 0 || !fxPool[idx].hwnd) return;
    auto& s = fxPool[idx];
    s.hide();
    s.kind = kind;
    s.deathRed = clearRed;
    s.center = p;
    s.started = GetTickCount64();
    s.startedMs = nowMsPrecise();
    s.lastDraw = 0; s.lastDrawMs = 0.0;
    int dpi = GetDpiForSystem();
    double durMs = 850.0;
    if (kind == 2) {
        s.w = clamp(MulDiv(260, dpi, 96), 260, 400);
        s.h = clamp(MulDiv(360, dpi, 96), 360, 520);
        s.pos = {p.x - s.w / 2, p.y - s.h * 84 / 100};
        durMs = 920.0;
    } else if (kind == 3) {
        s.w = clamp(MulDiv(380, dpi, 96), 380, 560);
        s.h = clamp(MulDiv(340, dpi, 96), 340, 500);
        s.pos = {p.x - s.w / 2, p.y - s.h * 68 / 100};
        durMs = 1180.0;
    } else {
        s.w = s.h = clamp(MulDiv(300, dpi, 96), 280, 460);
        s.pos = {p.x - s.w / 2, p.y - s.h * 55 / 100};
        durMs = 850.0;
    }
    s.until = s.started + ULONGLONG(durMs);
    s.untilMs = s.startedMs + durMs;
    if (withSound) playSfx(kind);
    tickFX();
}

void spawnPreviewFX(int kind, POINT p) {
    // Async decode cold 3D skin strips off the UI thread so the previous preview stays 60 FPS smooth
    // until the new strip is ready, then swaps dead-on frame 0 with 0ms freeze!
    if (!testing && (kind == 0 || kind == 1)) {
        bool red = (kind == 1);
        string chosen = cfg.value(red ? "redPreset" : "greenPreset", "default");
        if (!chosen.starts_with("custom:")) {
            auto sp = assets::skinAnimSpec(chosen, red);
            if (sp.stripResId) {
                int wPx = wardPixelSize(panel);
                int targetPx = int(sp.drawSz * (wPx / 320.f) + .5f);
                if (!scaledStrips.findCached(sp.stripResId, targetPx)) {
                    uint64_t gId = stripworker::previewReqGen.fetch_add(1) + 1;
                    stripworker::pendingPreview = {gId, kind, p, sp.stripResId, targetPx};
                    stripworker::requestUrgent({sp.stripResId, targetPx, sp.gridCols, sp.totalFrames, gId, true});
                    return;
                }
            }
        }
    }
    // Single-slot replacement so clicking skin cards never stacks multiple overlapping preview wards!
    hidePreviewFX();
    if (kind == 0 || kind == 1) {
        spawnWardSlot(kind == 1, nullptr, p, true, false, false, true, -1, true, 0, false, true);
        return;
    }
    spawnPoolFX(kind, p, true, nullptr, true);
}

void onStripReady(uint64_t reqGen) {
    if (reqGen != stripworker::previewReqGen.load()) return;
    const auto& pp = stripworker::pendingPreview;
    if (pp.gen != reqGen || !panel || !IsWindowVisible(panel) || IsIconic(panel)) return;
    if (!scaledStrips.findCached(pp.resId, pp.targetPx)) return;
    spawnPreviewFX(pp.kind, pp.pt);
}

uint64_t nextCastId = 0;
uint64_t showArt(bool red, HWND target, POINT p, bool reattach = false, int wardIdx = -1, uint64_t pageVer = 0, bool isBrowser = false,int member=-1) {
    bool stay = reattach ? true : (cfg.value("mode", 0) == 1);
    int slot = spawnWardSlot(red, target, p, false, stay, reattach, false, wardIdx, true, pageVer, isBrowser,false,member);
    ownerWin = target;
    if (slot < 0 || reattach) return 0;
    return fxPool[slot].castId = ++nextCastId;
}

// Fast zero-redraw update or silent attach for a live content-anchored webpage ward!
void updateContentWardSlot(HWND targetWin, uint64_t pageVer, const ContentTrackItem& item) {
    if (!targetWin || !hasAnyStayingWard()) return;
    if (item.wardIdx < 0 || item.wardIdx >= (int)book.size() || book[item.wardIdx].removed || !book[item.wardIdx].stay) return;
    int existing = -1;
    for (int i = 0; i < FX_SLOTS; i++) {
        auto& s = fxPool[i];
        if (s.active() && s.persistent && !s.pureVfx && s.boundWin == targetWin &&
            s.savedWardIdx == item.wardIdx && s.savedItemIdx == item.itemIdx) {
            existing = i;
            break;
        }
    }
    if (!item.visible) {
        if (existing >= 0 && existing != draggingWardSlot) fxPool[existing].hide();
        return;
    }
    if (existing >= 0) {
        auto& s = fxPool[existing];
        s.hasContentAnchor = true;
        s.contentVisible = true;
        s.contentRect = item.contentRect;
        s.clipRect = item.clipRect;
        s.pageVersion = pageVer;
        if (existing == draggingWardSlot) return; // Never fight the user's cursor mid-drag!
        s.anchorOffX = item.anchorOffX;
        s.anchorOffY = item.anchorOffY;
        s.anchorW = item.anchorW;
        s.anchorH = item.anchorH;
        POINT oldPos = s.pos;
        if (!updateSlotAnchorPos(s) || !isAnchorVisibleOnScreen(s.boundWin, s.center)) {
            if (IsWindowVisible(s.hwnd)) ShowWindow(s.hwnd, SW_HIDE);
            s.hideHit();
            return;
        }
        if (oldPos.x != s.pos.x || oldPos.y != s.pos.y || !IsWindowVisible(s.hwnd)) {
            SetWindowPos(s.hwnd, HWND_TOPMOST, s.pos.x, s.pos.y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
            syncSlotHitBox(s, true);
        }
        return;
    }
    // Newly scrolled into view / returned to tab -> attach silently in settled idle state (no spawn replay, no sound)!
    if (!isAnchorVisibleOnScreen(targetWin, item.pt)) return;
    int idx = spawnWardSlot(item.isTrue, targetWin, item.pt, false, true, true, false, item.wardIdx, true, pageVer, true, false, item.itemIdx);
    if (idx >= 0) {
        auto& s = fxPool[idx];
        s.savedItemIdx = item.itemIdx;
        s.hasContentAnchor = true;
        s.contentVisible = true;
        s.contentRect = item.contentRect;
        s.clipRect = item.clipRect;
        s.anchorOffX = item.anchorOffX;
        s.anchorOffY = item.anchorOffY;
        s.anchorW = item.anchorW;
        s.anchorH = item.anchorH;
        updateSlotAnchorPos(s);
        SetWindowPos(s.hwnd, HWND_TOPMOST, s.pos.x, s.pos.y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        syncSlotHitBox(s, true);
    }
}

void hideWindowSavedWards(HWND h, bool includeTransient, const vector<uint64_t>& keepCasts) {
    if (!h) return;
    for (int i = 0; i < FX_SLOTS; i++) {
        auto& s = fxPool[i];
        if (!s.active() || s.pureVfx || s.boundWin != h) continue;
        if (!s.persistent && !includeTransient) continue;
        if (s.castId && find(keepCasts.begin(), keepCasts.end(), s.castId) != keepCasts.end()) continue;
        closeWardPop();
        s.hide();
    }
}
void hideWindowSavedWards(HWND h, bool includeTransient = true, uint64_t exceptCast = 0) {
    if (exceptCast) hideWindowSavedWards(h, includeTransient, vector<uint64_t>{exceptCast});
    else hideWindowSavedWards(h, includeTransient, vector<uint64_t>{});
}
bool hasActiveBrowserTransient(HWND h = nullptr) {
    for (auto& s : fxPool) {
        if (s.active() && !s.persistent && !s.pureVfx && s.isBrowserBound && s.boundWin && (!h || s.boundWin == h))
            return true;
    }
    return false;
}
// An animation may disappear or its slot may be recycled while UIA is running.
void finishCast(uint64_t id, bool saved, int index = -1, int itemIdx = -1, const Ward* anchorSource = nullptr, const RECT* anchorRect = nullptr) {
    if (!id) return;
    for (auto& s : fxPool) if (s.active() && s.castId == id) {
        if (!saved) s.hide();
        else {
            s.castId = 0;
            s.savedPip = true;
            s.savedWardIdx = index;
            s.savedItemIdx = itemIdx;
            if (anchorSource && anchorSource->hasContentAnchor) {
                s.hasContentAnchor = true;
                s.contentVisible = true;
                s.anchorOffX = anchorSource->anchorOffX;
                s.anchorOffY = anchorSource->anchorOffY;
                s.anchorW = anchorSource->anchorW;
                s.anchorH = anchorSource->anchorH;
                if (anchorRect && anchorRect->right > anchorRect->left) s.contentRect = *anchorRect;
            }
        }
        return;
    }
}

void showTeleportFX(POINT p) { spawnPoolFX(2, p, true); }
void showClearFX(POINT p, bool red = true) { spawnPoolFX(4, p, true, nullptr, false, red); }

// Seamlessly transition a living ward slot into its official 3D death animation + subtle purple clear burst + death SFX!
bool killWardSlot(int idx, bool withSound = true) {
    if (idx < 0 || idx >= FX_SLOTS) return false;
    auto& s = fxPool[idx];
    if (!s.active() || (s.kind != 0 && s.kind != 1)) return false;
    bool red = (s.kind == 1);
    string preset = cfg.value(red ? "redPreset" : "greenPreset", "default");
    assets::SkinDeathSpec dsp{};
    if (!s.custom && !preset.starts_with("custom:")) {
        dsp = assets::skinDeathSpec(preset, red);
    }
    if (s.hitHwnd && GetCapture() == s.hitHwnd) ReleaseCapture();
    s.hideHit();
    s.kind = 4;
    s.persistent = false;
    s.silentAttach = false;
    s.pureVfx = false;
    s.isPreview = false;
    s.isBrowserBound = false;
    s.boundWin = nullptr;
    s.savedWardIdx = -1;
    s.savedItemIdx = -1;
    s.hasContentAnchor = false;
    s.contentVisible = false;
    s.custom = nullptr;
    s.preset = nullptr;
    s.animSpec = {};
    s.use3dStrip = false;
    s.deathSpec = dsp;
    s.deathRed = red;
    if (s.w <= 0 || s.h <= 0) {
        s.w = s.h = wardPixelSize(panel);
        s.pos = {s.center.x - s.w / 2, s.center.y - s.h * 66 / 100};
    }
    // Pre-warm death strip BEFORE stamping t=0 so death animation starts dead-on frame 0 with zero lag!
    if (dsp.stripResId) {
        int targetPx = int(dsp.drawSz * (s.w / 320.f) + .5f);
        getScaledStripByRes(dsp.stripResId, targetPx, false, dsp.gridCols, dsp.totalFrames);
    }
    double durMs = dsp.stripResId ? max(850.0, double(dsp.dur * 1000.f) + 40.0) : 850.0;
    s.started = GetTickCount64();
    s.startedMs = nowMsPrecise();
    s.lastDraw = 0; s.lastDrawMs = 0.0;
    s.until = s.started + ULONGLONG(durMs);
    s.untilMs = s.startedMs + durMs;
    if (withSound) {
        if (dsp.stripResId) playWardDeathSfx(preset);
        else playSfx(4);
    }
    SetWindowPos(s.hwnd, HWND_TOPMOST, s.pos.x, s.pos.y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    tickFX();
    return true;
}

void shatterAllScreenWards() {
    closeWardPop();
    int killed = 0;
    for (int i = 0; i < FX_SLOTS; i++) {
        auto& s = fxPool[i];
        if (!s.active() || (s.kind != 0 && s.kind != 1)) continue;
        if (IsWindowVisible(s.hwnd)) {
            if (killWardSlot(i, killed == 0)) killed++;
        } else {
            s.hide();
        }
    }
    if (killed == 0) {
        POINT cur{}; GetCursorPos(&cur);
        showClearFX(cur);
    }
}

LRESULT handleWardHitMsg(int idx, HWND h, UINT m, WPARAM a, LPARAM b) {
    auto& s = fxPool[idx];
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (m == WM_SETCURSOR) {
        if (s.active() && s.persistent && IsWindowVisible(s.hwnd))
            SetCursor(getWardSelectCursor(h));
        else
            SetCursor(LoadCursor(nullptr, IDC_ARROW));
        return TRUE;
    }
    if (m == WM_MOUSELEAVE) {
        if (s.hovered) {
            s.hovered = false;
            s.hoverTickMs = GetTickCount64();
            tickFX();
        }
        return 0;
    }
    if (m == WM_RBUTTONUP) {
        if (!s.active() || !s.persistent) return 0;
        closeWardPop();
        POINT c = s.center;
        bool isRed = (s.kind == 1);
        int wardIdx = (!s.pureVfx && s.savedWardIdx >= 0) ? s.savedWardIdx : -1;
        // Persist removal BEFORE stamping death t=0 so synchronous writeDB() disk flush never swallows
        // the opening 0.00..0.55s starburst & 3D death animation frames!
        if (wardIdx >= 0) {
            s.savedWardIdx = -1;
            onWardRightCleared(wardIdx);
        }
        if (!killWardSlot(idx, true)) {
            s.hide();
            spawnPoolFX(4, c, true, nullptr, false, isRed);
        }
        return 0;
    }
    if (m == WM_LBUTTONDOWN) {
        closeWardPop();
        SetCapture(h);
        draggingWardSlot = idx;
        wardDragMoved = false;
        GetCursorPos(&wardDragStartCursor);
        wardDragStartCenter = s.center;
        return 0;
    }
    if (m == WM_MOUSEMOVE) {
        if (draggingWardSlot != idx) {
            if (!s.hovered && s.active() && s.persistent) {
                s.hovered = true;
                s.hoverTickMs = GetTickCount64();
                tickFX();
            }
            TRACKMOUSEEVENT te{sizeof(te), TME_LEAVE, h, 0};
            TrackMouseEvent(&te);
            return 0;
        }
        POINT cur{}; GetCursorPos(&cur);
        int dx = cur.x - wardDragStartCursor.x, dy = cur.y - wardDragStartCursor.y;
        if (abs(dx) + abs(dy) > 5) wardDragMoved = true;
        if (wardDragMoved) {
            POINT nc{wardDragStartCenter.x + dx, wardDragStartCenter.y + dy};
            if (!s.pureVfx && s.boundWin && IsWindow(s.boundWin)) {
                RECT wr{}; GetWindowRect(s.boundWin, &wr);
                nc.x = clamp(nc.x, wr.left + 26, max(wr.left + 26, wr.right - 26));
                nc.y = clamp(nc.y, wr.top + 48, max(wr.top + 48, wr.bottom - 20));
            }
            s.center = nc;
            s.pos = {nc.x - s.w / 2, nc.y - s.h * 66 / 100};
            SetWindowPos(s.hwnd, HWND_TOPMOST, s.pos.x, s.pos.y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
            syncSlotHitBox(s, true);
        }
        return 0;
    }
    if (m == WM_LBUTTONUP && draggingWardSlot == idx) {
        ReleaseCapture();
        draggingWardSlot = -1;
        if (wardDragMoved) {
            if (!s.pureVfx && s.boundWin && IsWindow(s.boundWin)) {
                RECT wr{}; GetWindowRect(s.boundWin, &wr);
                s.relX = int(s.center.x - wr.left);
                s.relY = int(s.center.y - wr.top);
                if (s.hasContentAnchor && s.contentRect.right > s.contentRect.left && s.contentRect.bottom > s.contentRect.top) {
                    s.anchorOffX = int(s.center.x - s.contentRect.left);
                    s.anchorOffY = int(s.center.y - s.contentRect.top);
                    s.anchorW = max(1, int(s.contentRect.right - s.contentRect.left));
                    s.anchorH = max(1, int(s.contentRect.bottom - s.contentRect.top));
                    if (s.savedWardIdx >= 0)
                        onWardOffsetMoved(s.savedWardIdx, s.savedItemIdx, s.anchorOffX, s.anchorOffY, s.anchorW, s.anchorH, s.relX, s.relY);
                } else if (s.savedWardIdx >= 0) {
                    onWardMoved(s.savedWardIdx, s.relX, s.relY,s.savedItemIdx);
                }
            } else if (s.pureVfx) {
                // Re-anchor pure-VFX ward to whatever window (or desktop wallpaper) sits under the drop point!
                ShowWindow(h, SW_HIDE);
                HWND under = realWindowAtPoint(s.center, false);
                if (under && IsWindow(under)) {
                    RECT wr{}; GetWindowRect(under, &wr);
                    s.boundWin = under;
                    s.relX = int(s.center.x - wr.left);
                    s.relY = int(s.center.y - wr.top);
                    if (!isDesktopWin(under)) {
                        int ww = max(1, int(wr.right - wr.left)), wh = max(1, int(wr.bottom - wr.top));
                        s.relX = clamp(s.relX, 12, max(12, ww - 12));
                        s.relY = clamp(s.relY, 16, max(16, wh - 16));
                        s.center = {wr.left + s.relX, wr.top + s.relY};
                        s.pos = {s.center.x - s.w / 2, s.center.y - s.h * 66 / 100};
                        SetWindowPos(s.hwnd, HWND_TOPMOST, s.pos.x, s.pos.y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
                    }
                } else {
                    s.boundWin = nullptr;
                }
                syncSlotHitBox(s, true);
            }
        } else if (s.active() && s.persistent) {
            // Left-click without drag -> open compact floating action popover (隐藏 / 详情 / 排眼)
            onWardClicked(idx);
        }
        return 0;
    }
    if (m == WM_MOUSEWHEEL || m == WM_MOUSEHWHEEL) {
        POINT cp{(short)LOWORD(b), (short)HIWORD(b)};
        HWND under = (s.boundWin && IsWindow(s.boundWin) && !isDesktopWin(s.boundWin)) ? s.boundWin : realWindowAtPoint(cp, false);
        if (under && !isOverlayWin(under)) PostMessageW(under, m, a, b);
        return 0;
    }
    if (m == WM_CAPTURECHANGED && draggingWardSlot == idx) {
        draggingWardSlot = -1;
        if (wardDragMoved && s.active() && s.persistent) {
            wardDragMoved = false;
            if (s.boundWin && !s.pureVfx) updateSlotAnchorPos(s);
            else {
                s.center = wardDragStartCenter;
                s.pos = {s.center.x - s.w / 2, s.center.y - s.h * 66 / 100};
            }
            SetWindowPos(s.hwnd, HWND_TOPMOST, s.pos.x, s.pos.y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
            syncSlotHitBox(s, true);
        }
        return 0;
    }
    return DefWindowProc(h, m, a, b);
}

bool importSkins(bool red) {
    vector<wchar_t> buf(64000);
    OPENFILENAME of{sizeof(of)};
    of.lpstrFilter = L"PNG / GIF\0*.png;*.gif\0\0";
    of.hwndOwner = panel;
    of.lpstrFile = buf.data();
    of.nMaxFile = DWORD(buf.size());
    wstring initDir;
    for (auto cand : {binary().parent_path() / L"sample-skins", binary().parent_path().parent_path().parent_path() / L"sample-skins", fs::current_path() / L"sample-skins"}) {
        if (fs::exists(cand) && fs::is_directory(cand)) { initDir = cand.wstring(); break; }
    }
    if (!initDir.empty()) of.lpstrInitialDir = initDir.c_str();
    of.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_ALLOWMULTISELECT | OFN_EXPLORER;
    if (!GetOpenFileName(&of) || PathIsUNC(buf.data())) return false;
    auto base = fs::path(buf.data());
    auto it = buf.data() + wcslen(buf.data()) + 1;
    string lastId;
    if (!*it) {
        lastId = addSkinFileToLibrary(base, red);
    } else {
        while (*it) {
            string id = addSkinFileToLibrary(base / it, red);
            if (!id.empty()) lastId = id;
            it += wcslen(it) + 1;
        }
    }
    if (!lastId.empty()) {
        cfg[red ? "redPreset" : "greenPreset"] = "custom:" + lastId;
        return true;
    }
    return false;
}
