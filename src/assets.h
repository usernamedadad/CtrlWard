#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <shlwapi.h>
#include <wincrypt.h>
#include <wrl/client.h>
#include <json.hpp>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace assets {
using J = nlohmann::json;

enum Id : int {
    WardGreen        = 201,
    WardRed          = 202,
    WardBlue         = 203,
    Oracle           = 204,
    Teleport         = 205,
    MapRift          = 206,
    MiniGreen        = 207,
    MiniGreenLow     = 208,
    MiniPink         = 209,
    PingClear        = 210,
    SkinClassic      = 211,
    SkinBlood        = 212,
    SkinHextech      = 213,
    SkinNotWard      = 214,
    SkinBush         = 215,
    ControlWardFixed = 216,
    DefaultGreenWard = 217,
    WardGreenSpawn   = 218,
    WardRedSpawn     = 219,
    AppLogo          = 220,
    MapRiftFog       = 221,
    MapRiftGlass     = 222,
    CursorWardSelect = 223,
    SkinGamerPoro    = 224,
    SkinKitty        = 225,
    StripClassic     = 227,
    StripBlood       = 228,
    StripHextech     = 229,
    StripNotWard     = 230,
    StripBush        = 231,
    StripGamerPoro   = 232,
    StripKitty       = 233,
    SkinPizza        = 234,
    SkinPenguin      = 235,
    SkinHotdog       = 236,
    SkinKkoma        = 237,
    StripPizza       = 238,
    StripPenguin     = 239,
    StripHotdog      = 240,
    StripKkoma       = 241,
    DeathGreen       = 242,
    DeathRed         = 243,
    DeathClassic     = 244,
    DeathBlood       = 245,
    DeathHextech     = 246,
    DeathNotWard     = 247,
    DeathBush        = 248,
    DeathGamerPoro   = 249,
    DeathKitty       = 250,
    DeathPizza       = 251,
    DeathPenguin     = 252,
    DeathHotdog      = 253,
    DeathKkoma       = 254,

    SfxWardGreen     = 301,
    SfxWardRed       = 302,
    SfxTeleport      = 303,
    SfxScan          = 304,
    SfxClear         = 305,
    SfxSkinHextech   = 306,
    SfxSkinNotWard   = 307,
    SfxSkinBloodMoon = 308,
    SfxSkinKitty     = 309,
    SfxSkinBush      = 310,
    SfxSkinGamerPoro = 311,
    SfxSkinPizza     = 312,
    SfxSkinPenguin   = 313,
    SfxSkinHotdog    = 314,
    SfxSkinKkoma     = 315,
    SfxDeathHextech   = 316,
    SfxDeathNotWard   = 317,
    SfxDeathBloodMoon = 318,
    SfxDeathKitty     = 319,
    SfxDeathBush      = 320,
    SfxDeathGamerPoro = 321,
    SfxDeathPizza     = 322,
    SfxDeathPenguin   = 323,
    SfxDeathHotdog    = 324,
    SfxDeathKkoma     = 325
};

struct Entry {
    int id;
    const char* key;
    const wchar_t* file;
    bool isImage;
};

inline constexpr Entry catalog[] = {
    {WardGreen,        "wardGreen",          L"assets/item_ward_green.png",         true},
    {WardRed,          "wardRed",            L"assets/item_ward_red.png",           true},
    {WardBlue,         "wardBlue",           L"assets/item_ward_blue.png",          true},
    {Oracle,           "oracle",             L"assets/item_oracle.png",             true},
    {Teleport,         "tp",                 L"assets/spell_tp.png",                true},
    {MapRift,          "mapRift",            L"assets/map_rift.png",                true},
    {MiniGreen,        "miniGreen",          L"assets/mini_green.png",              true},
    {MiniGreenLow,     "miniGreenLow",       L"assets/mini_green_low.png",          true},
    {MiniPink,         "miniPink",           L"assets/mini_pink.png",               true},
    {PingClear,        "pingClear",          L"assets/ping_clear.png",              true},
    {SkinClassic,      "skin_classic",       L"assets/skin_classic.png",            true},
    {SkinBlood,        "skin_bloodmoon",     L"assets/skin_bloodmoon.png",          true},
    {SkinHextech,      "skin_hextech",       L"assets/skin_hextech.png",            true},
    {SkinNotWard,      "skin_notward",       L"assets/skin_notward.png",            true},
    {SkinBush,         "skin_bush",          L"assets/skin_bush.png",               true},
    {SkinGamerPoro,    "skin_gamerporo",     L"assets/skin_gamerporo.png",          true},
    {SkinKitty,        "skin_kitty",         L"assets/skin_kitty.png",              true},
    {SkinPizza,        "skin_pizza",         L"assets/skin_pizza.png",              true},
    {SkinPenguin,      "skin_penguin",       L"assets/skin_penguin.png",            true},
    {SkinHotdog,       "skin_hotdog",        L"assets/skin_hotdog.png",             true},
    {SkinKkoma,        "skin_kkoma",         L"assets/skin_kkoma.png",              true},
    {ControlWardFixed, "control_fixed",      L"assets/ward_control_fixed.png",      true},
    {DefaultGreenWard, "ward_default_green", L"assets/ward_default_green.png",      true},
    {WardGreenSpawn,   nullptr,              L"assets/ward_green_spawn.png",        true},
    {WardRedSpawn,     nullptr,              L"assets/ward_red_spawn.png",          true},
    {StripClassic,     nullptr,              L"assets/ward_skin_classic_strip.png", true},
    {StripBlood,       nullptr,              L"assets/ward_skin_bloodmoon_strip.png", true},
    {StripHextech,     nullptr,              L"assets/ward_skin_hextech_strip.png", true},
    {StripNotWard,     nullptr,              L"assets/ward_skin_notward_strip.png", true},
    {StripBush,        nullptr,              L"assets/ward_skin_bush_strip.png",    true},
    {StripGamerPoro,   nullptr,              L"assets/ward_skin_gamerporo_strip.png", true},
    {StripKitty,       nullptr,              L"assets/ward_skin_kitty_strip.png",   true},
    {StripPizza,       nullptr,              L"assets/ward_skin_pizza_strip.png",   true},
    {StripPenguin,     nullptr,              L"assets/ward_skin_penguin_strip.png", true},
    {StripHotdog,      nullptr,              L"assets/ward_skin_hotdog_strip.png",  true},
    {StripKkoma,       nullptr,              L"assets/ward_skin_kkoma_strip.png",   true},
    {DeathGreen,       nullptr,              L"assets/ward_death_green_strip.png",  true},
    {DeathRed,         nullptr,              L"assets/ward_death_red_strip.png",    true},
    {DeathClassic,     nullptr,              L"assets/ward_death_classic_strip.png", true},
    {DeathBlood,       nullptr,              L"assets/ward_death_bloodmoon_strip.png", true},
    {DeathHextech,     nullptr,              L"assets/ward_death_hextech_strip.png", true},
    {DeathNotWard,     nullptr,              L"assets/ward_death_notward_strip.png", true},
    {DeathBush,        nullptr,              L"assets/ward_death_bush_strip.png",   true},
    {DeathGamerPoro,   nullptr,              L"assets/ward_death_gamerporo_strip.png", true},
    {DeathKitty,       nullptr,              L"assets/ward_death_kitty_strip.png",  true},
    {DeathPizza,       nullptr,              L"assets/ward_death_pizza_strip.png",  true},
    {DeathPenguin,     nullptr,              L"assets/ward_death_penguin_strip.png", true},
    {DeathHotdog,      nullptr,              L"assets/ward_death_hotdog_strip.png", true},
    {DeathKkoma,       nullptr,              L"assets/ward_death_kkoma_strip.png",  true},
    {AppLogo,          "appLogo",            L"assets/app_logo.png",                true},
    {MapRiftFog,       nullptr,              L"assets/map_rift_fog.png",            true},
    {MapRiftGlass,     nullptr,              L"assets/map_rift_glass.png",          true},
    {CursorWardSelect, nullptr,              L"assets/cursor_ward_select.png",      true},
    {SfxWardGreen,     nullptr,              L"assets/sfx_ward_green.wav",          false},
    {SfxWardRed,       nullptr,              L"assets/sfx_ward_red.wav",            false},
    {SfxTeleport,      nullptr,              L"assets/sfx_tp.wav",                  false},
    {SfxScan,          nullptr,              L"assets/sfx_scan.wav",                false},
    {SfxClear,         nullptr,              L"assets/sfx_clear.wav",               false},
    {SfxSkinHextech,   nullptr,              L"assets/sfx_skin_hextech.wav",        false},
    {SfxSkinNotWard,   nullptr,              L"assets/sfx_skin_notward.wav",        false},
    {SfxSkinBloodMoon, nullptr,              L"assets/sfx_skin_bloodmoon.wav",      false},
    {SfxSkinKitty,     nullptr,              L"assets/sfx_skin_kitty.wav",          false},
    {SfxSkinBush,      nullptr,              L"assets/sfx_skin_bush.wav",           false},
    {SfxSkinGamerPoro, nullptr,              L"assets/sfx_skin_gamerporo.wav",      false},
    {SfxSkinPizza,     nullptr,              L"assets/sfx_skin_pizza.wav",          false},
    {SfxSkinPenguin,   nullptr,              L"assets/sfx_skin_penguin.wav",        false},
    {SfxSkinHotdog,    nullptr,              L"assets/sfx_skin_hotdog.wav",         false},
    {SfxSkinKkoma,     nullptr,              L"assets/sfx_skin_kkoma.wav",          false},
    {SfxDeathHextech,   nullptr,             L"assets/sfx_death_hextech.wav",       false},
    {SfxDeathNotWard,   nullptr,             L"assets/sfx_death_notward.wav",       false},
    {SfxDeathBloodMoon, nullptr,             L"assets/sfx_death_bloodmoon.wav",     false},
    {SfxDeathKitty,     nullptr,             L"assets/sfx_death_kitty.wav",         false},
    {SfxDeathBush,      nullptr,             L"assets/sfx_death_bush.wav",          false},
    {SfxDeathGamerPoro, nullptr,             L"assets/sfx_death_gamerporo.wav",     false},
    {SfxDeathPizza,     nullptr,             L"assets/sfx_death_pizza.wav",         false},
    {SfxDeathPenguin,   nullptr,             L"assets/sfx_death_penguin.wav",       false},
    {SfxDeathHotdog,    nullptr,             L"assets/sfx_death_hotdog.wav",        false},
    {SfxDeathKkoma,     nullptr,             L"assets/sfx_death_kkoma.wav",         false},
};

struct SkinAnimSpec {
    int stripResId = 0;
    int spawnFrames = 32;
    float spawnDur = 1.0f;
    float idlePeriod = 3.8f;
    float drawSz = 154.f;
    float groundFrac = 0.80f;
    float topYBase = -22.f;
    float topYRise = 62.f;
    float riseDur = 0.22f;
    int gridCols = 0;     // 0 = legacy 1D horizontal strip, >0 = 2D sprite grid (never hits GDI+ 32k width cap!)
    int totalFrames = 92; // exact frame count in strip/grid
    float hoverAmp = 0.f; // >0 = smooth 60 FPS C++ levitation bob for static-idle skins
};

inline bool isValidBuiltInSkin(const std::string& name, bool red) {
    if (name == "default" || name == "notward" || name == "bush" ||
        name == "gamerporo" || name == "kitty" || name == "hextech" ||
        name == "pizza" || name == "penguin" || name == "hotdog" || name == "kkoma")
        return true;
    return red ? (name == "bloodmoon") : (name == "classic");
}

// Per-skin official placement SFX lookup; classic, default, and user custom PNG/GIF skins cleanly fall back to default ward SFX.
inline int wardSfxResId(const std::string& preset, bool red) {
    if (preset == "hextech")   return SfxSkinHextech;
    if (preset == "notward")   return SfxSkinNotWard;
    if (preset == "bloodmoon") return SfxSkinBloodMoon;
    if (preset == "kitty")     return SfxSkinKitty;
    if (preset == "bush")      return SfxSkinBush;
    if (preset == "gamerporo") return SfxSkinGamerPoro;
    if (preset == "pizza")     return SfxSkinPizza;
    if (preset == "penguin")   return SfxSkinPenguin;
    if (preset == "hotdog")    return SfxSkinHotdog;
    if (preset == "kkoma")     return SfxSkinKkoma;
    return red ? SfxWardRed : SfxWardGreen;
}

// Single source of truth for every built-in official Riot 3D ward skin animation strip!
inline SkinAnimSpec skinAnimSpec(const std::string& name, bool red = false) {
    if (name == "classic" && !red) return {StripClassic,   20, 0.55f, 2.60f, 152.f, 0.80f, -20.f, 56.f, 0.22f, 16,  20, 2.4f};
    if (name == "bloodmoon")       return {StripBlood,     42, 1.35f, 2.40f, 158.f, 0.80f, -24.f, 56.f, 0.36f, 16,  42, 2.8f};
    if (name == "notward")         return {StripNotWard,   36, 1.15f, 2.60f, 160.f, 0.82f, -24.f, 58.f, 0.34f, 16,  36, 2.2f};
    if (name == "bush")            return {StripBush,      36, 1.20f, 5.40f, 160.f, 0.82f, -24.f, 62.f, 0.30f, 16, 168, 0.0f};
    if (name == "gamerporo")       return {StripGamerPoro, 40, 1.35f, 5.33f, 168.f, 0.82f, -26.f, 68.f, 0.34f, 16, 170, 0.0f};
    if (name == "kitty")           return {StripKitty,     48, 1.70f, 3.83f, 164.f, 0.82f, -26.f, 66.f, 0.42f, 16, 144, 0.0f};
    if (name == "hextech")         return {StripHextech,   38, 1.35f, 5.00f, 156.f, 0.82f, -24.f, 60.f, 0.34f, 16, 158, 0.0f};
    if (name == "pizza")           return {StripPizza,     40, 1.58f, 5.00f, 172.f, 0.72f, -24.f, 64.f, 0.42f, 16, 160, 0.0f};
    if (name == "penguin")         return {StripPenguin,   62, 2.57f, 2.67f, 152.f, 0.84f, -26.f, 72.f, 0.36f, 16, 128, 0.0f};
    if (name == "hotdog")          return {StripHotdog,    42, 1.57f, 4.33f, 172.f, 0.75f, -24.f, 66.f, 0.40f, 16, 148, 0.0f};
    if (name == "kkoma")           return {StripKkoma,     48, 2.03f, 5.23f, 160.f, 0.80f, -26.f, 68.f, 0.38f, 16, 172, 0.0f};
    if (red)                       return {WardRedSpawn,   32, 0.8667f, 2.00f, 156.f, 0.80f, -24.f, 54.f, 0.24f,  0,  92, 0.0f};
    return                                {WardGreenSpawn, 32, 1.000f,  3.80f, 154.f, 0.80f, -22.f, 62.f, 0.22f,  0,  92, 0.0f};
}

inline std::vector<SkinAnimSpec> allBuiltInAnimSpecs() {
    return {
        skinAnimSpec("default", false), skinAnimSpec("default", true),
        skinAnimSpec("notward", false), skinAnimSpec("bush", false),
        skinAnimSpec("gamerporo", false), skinAnimSpec("kitty", false),
        skinAnimSpec("hextech", false), skinAnimSpec("pizza", false),
        skinAnimSpec("penguin", false), skinAnimSpec("hotdog", false),
        skinAnimSpec("kkoma", false),
        skinAnimSpec("classic", false), skinAnimSpec("bloodmoon", true)
    };
}

struct SkinDeathSpec {
    int stripResId = 0;
    int totalFrames = 0;
    float dur = 1.0f;
    float drawSz = 160.f;
    float groundFrac = 0.80f;
    int gridCols = 16;
};

// Per-skin official ward-kill / clear SFX lookup; default, classic, and custom skins cleanly fall back to SfxClear.
inline int wardDeathSfxResId(const std::string& preset) {
    if (preset == "hextech")   return SfxDeathHextech;
    if (preset == "notward")   return SfxDeathNotWard;
    if (preset == "bloodmoon") return SfxDeathBloodMoon;
    if (preset == "kitty")     return SfxDeathKitty;
    if (preset == "bush")      return SfxDeathBush;
    if (preset == "gamerporo") return SfxDeathGamerPoro;
    if (preset == "pizza")     return SfxDeathPizza;
    if (preset == "penguin")   return SfxDeathPenguin;
    if (preset == "hotdog")    return SfxDeathHotdog;
    if (preset == "kkoma")     return SfxDeathKkoma;
    return SfxClear;
}

// Official Riot 3D ward death animation strips calibrated 1:1 to each skin's living ground anchor!
inline SkinDeathSpec skinDeathSpec(const std::string& name, bool red = false) {
    if (name == "classic" && !red) return {DeathClassic,   18, 0.72f, 152.f, 0.79f, 16};
    if (name == "bloodmoon")       return {DeathBlood,     22, 0.87f, 158.f, 0.87f, 16};
    if (name == "notward")         return {DeathNotWard,   20, 0.77f, 160.f, 0.81f, 16};
    if (name == "bush")            return {DeathBush,      26, 1.20f, 160.f, 0.82f, 16};
    if (name == "gamerporo")       return {DeathGamerPoro, 32, 1.70f, 168.f, 0.79f, 16};
    if (name == "kitty")           return {DeathKitty,     32, 1.65f, 164.f, 0.81f, 16};
    if (name == "hextech")         return {DeathHextech,   30, 1.55f, 156.f, 0.77f, 16};
    if (name == "pizza")           return {DeathPizza,     36, 1.95f, 172.f, 0.83f, 16};
    if (name == "penguin")         return {DeathPenguin,   28, 1.47f, 152.f, 0.84f, 16};
    if (name == "hotdog")          return {DeathHotdog,    40, 2.35f, 172.f, 0.69f, 16};
    if (name == "kkoma")           return {DeathKkoma,     38, 2.15f, 160.f, 0.74f, 16};
    if (red)                       return {DeathRed,       24, 1.17f, 156.f, 0.71f, 16};
    return                                {DeathGreen,     18, 0.65f, 138.f, 0.73f, 16};
}

inline int skinIdFromName(const std::string& name, bool red = false) {
    if (name == "classic" && !red) return SkinClassic;
    if (name == "bloodmoon") return SkinBlood;
    if (name == "hextech")   return SkinHextech;
    if (name == "notward")   return SkinNotWard;
    if (name == "bush")      return SkinBush;
    if (name == "gamerporo") return SkinGamerPoro;
    if (name == "kitty")     return SkinKitty;
    if (name == "pizza")     return SkinPizza;
    if (name == "penguin")   return SkinPenguin;
    if (name == "hotdog")    return SkinHotdog;
    if (name == "kkoma")     return SkinKkoma;
    if (name == "control")   return ControlWardFixed;
    return red ? ControlWardFixed : DefaultGreenWard;
}

inline std::vector<unsigned char> loadBytes(int id) {
    if (auto res = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA)) {
        if (auto h = LoadResource(nullptr, res)) {
            auto n = SizeofResource(nullptr, res);
            if (auto p = static_cast<const unsigned char*>(LockResource(h)); p && n > 0)
                return {p, p + n};
        }
    }
    wchar_t modPath[MAX_PATH]{};
    std::filesystem::path exeDir;
    if (GetModuleFileNameW(nullptr, modPath, MAX_PATH)) exeDir = std::filesystem::path(modPath).parent_path();
    for (auto& e : catalog) {
        if (e.id != id) continue;
        std::filesystem::path rel(e.file);
        for (const auto& base : {std::filesystem::current_path(), std::filesystem::current_path().parent_path(), exeDir, exeDir.parent_path()}) {
            if (base.empty()) continue;
            auto p = base / rel;
            if (std::filesystem::exists(p)) {
                std::ifstream f(p, std::ios::binary);
                return std::vector<unsigned char>((std::istreambuf_iterator<char>(f)), {});
            }
        }
    }
    return {};
}

inline const std::vector<unsigned char>& soundBytes(int id) {
    static std::unordered_map<int, std::vector<unsigned char>> sm;
    auto& buf = sm[id];
    if (buf.empty()) buf = loadBytes(id);
    return buf;
}

struct CachedBitmap {
    Microsoft::WRL::ComPtr<IStream> stream;
    std::unique_ptr<Gdiplus::Bitmap> bmp;
};

inline std::unordered_map<int, CachedBitmap>& cache() {
    static std::unordered_map<int, CachedBitmap> m;
    return m;
}

inline void shutdown() {
    cache().clear();
}

inline void evict(int id) {
    cache().erase(id);
}

// Thread-safe standalone GDI+ decode (does not touch shared UI bitmap cache — safe for background strip prewarming!)
inline CachedBitmap decodeBitmapFresh(int id) {
    CachedBitmap out{};
    if (auto res = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA)) {
        if (auto h = LoadResource(nullptr, res)) {
            auto n = SizeofResource(nullptr, res);
            if (auto p = static_cast<const BYTE*>(LockResource(h)); p && n > 0) {
                out.stream.Attach(SHCreateMemStream(p, UINT(n)));
            }
        }
    }
    if (!out.stream) {
        auto bytes = loadBytes(id);
        if (bytes.empty()) return out;
        out.stream.Attach(SHCreateMemStream(bytes.data(), UINT(bytes.size())));
        if (!out.stream) return {};
    }
    out.bmp.reset(Gdiplus::Bitmap::FromStream(out.stream.Get(), FALSE));
    if (!out.bmp || out.bmp->GetLastStatus() != Gdiplus::Ok || !out.bmp->GetWidth()) return {};
    return out;
}

inline Gdiplus::Bitmap* get(int id) {
    auto& m = cache();
    if (auto it = m.find(id); it != m.end()) return it->second.bmp.get();
    auto bytes = loadBytes(id);
    if (bytes.empty()) return nullptr;
    Microsoft::WRL::ComPtr<IStream> st;
    st.Attach(SHCreateMemStream(bytes.data(), UINT(bytes.size())));
    if (!st) return nullptr;
    std::unique_ptr<Gdiplus::Bitmap> bmp(Gdiplus::Bitmap::FromStream(st.Get(), FALSE));
    if (!bmp || bmp->GetLastStatus() != Gdiplus::Ok || !bmp->GetWidth()) return nullptr;
    auto* raw = bmp.get();
    m[id] = {st, std::move(bmp)};
    return raw;
}

inline std::string toBase64(const std::vector<unsigned char>& data) {
    if (data.empty()) return {};
    DWORD n = 0;
    DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    CryptBinaryToStringA(data.data(), DWORD(data.size()), flags, nullptr, &n);
    std::string out(n, '\0');
    CryptBinaryToStringA(data.data(), DWORD(data.size()), flags, out.data(), &n);
    out.resize(n);
    return out;
}

inline J webAssets() {
    static J cached;
    if (!cached.is_object()) {
        cached = J::object();
        for (auto& e : catalog) {
            if (!e.isImage || !e.key) continue;
            auto b = loadBytes(e.id);
            if (!b.empty()) cached[e.key] = "data:image/png;base64," + toBase64(b);
        }
    }
    return cached;
}

} // namespace assets
