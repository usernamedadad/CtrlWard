#pragma once
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <atomic>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <json.hpp>

namespace updater {

constexpr const char* APP_VERSION = "1.0.5";
constexpr const wchar_t* REPO_OWNER = L"usernamedadad";
constexpr const wchar_t* REPO_NAME = L"CtrlWard";
constexpr const wchar_t* RELEASES_PAGE = L"https://github.com/usernamedadad/CtrlWard/releases";
constexpr const wchar_t* LATEST_API_URL = L"https://api.github.com/repos/usernamedadad/CtrlWard/releases/latest";
constexpr UINT WM_UPDATE_STATE = WM_APP + 43;

struct SemVer {
    int major = 0, minor = 0, patch = 0;
    bool valid = false;
};

inline SemVer parseSemVer(const std::string& raw) {
    size_t i = 0;
    while (i < raw.size() && std::isspace((unsigned char)raw[i])) ++i;
    if (i < raw.size() && (raw[i] == 'v' || raw[i] == 'V')) ++i;
    size_t end = raw.size();
    while (end > i && std::isspace((unsigned char)raw[end - 1])) --end;
    std::string s = raw.substr(i, end - i);
    if (s.empty() || s.find('-') != std::string::npos || s.find('+') != std::string::npos) return {};
    int parts[3] = {0, 0, 0};
    int idx = 0;
    size_t pos = 0;
    while (pos < s.size()) {
        if (idx >= 3) return {};
        size_t dot = s.find('.', pos);
        std::string tok = (dot == std::string::npos) ? s.substr(pos) : s.substr(pos, dot - pos);
        if (tok.empty() || tok.size() > 6) return {};
        for (char c : tok) if (!std::isdigit((unsigned char)c)) return {};
        parts[idx++] = std::stoi(tok);
        if (dot == std::string::npos) break;
        pos = dot + 1;
        if (pos == s.size()) return {};
    }
    if (idx < 2) return {};
    return {parts[0], parts[1], parts[2], true};
}

inline bool isNewerVersion(const std::string& current, const std::string& candidate) {
    auto a = parseSemVer(current), b = parseSemVer(candidate);
    if (!a.valid || !b.valid) return false;
    if (b.major != a.major) return b.major > a.major;
    if (b.minor != a.minor) return b.minor > a.minor;
    return b.patch > a.patch;
}

inline std::wstring lowerWide(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

inline std::string lowerAscii(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

inline bool isAllowedUpdateUrl(const std::wstring& url) {
    if (url.empty() || url.size() > 4096) return false;
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256]{};
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    if (!WinHttpCrackUrl(url.c_str(), (DWORD)url.size(), 0, &uc)) return false;
    if (uc.nScheme != INTERNET_SCHEME_HTTPS) return false;
    std::wstring h = lowerWide(std::wstring(host, uc.dwHostNameLength));
    if (h == L"github.com" || h == L"api.github.com") return true;
    const std::wstring suffix = L".githubusercontent.com";
    return h.size() > suffix.size() && h.compare(h.size() - suffix.size(), suffix.size(), suffix) == 0;
}

inline std::string parseSha256ForAsset(const std::string& shaText, const std::string& assetName) {
    std::string target = lowerAscii(assetName), result;
    size_t pos = 0;
    while (pos < shaText.size()) {
        size_t eol = shaText.find('\n', pos);
        std::string line = (eol == std::string::npos) ? shaText.substr(pos) : shaText.substr(pos, eol - pos);
        pos = (eol == std::string::npos) ? shaText.size() : eol + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        if (line.size() < 66 || (line[64] != ' ' && line[64] != '\t')) continue;
        std::string hash = line.substr(0, 64);
        bool hexOk = true;
        for (char c : hash) if (!std::isxdigit((unsigned char)c)) { hexOk = false; break; }
        if (!hexOk) continue;
        size_t namePos = 64;
        while (namePos < line.size() && (line[namePos] == ' ' || line[namePos] == '\t')) ++namePos;
        if (namePos < line.size() && line[namePos] == '*') ++namePos;
        std::string name = lowerAscii(line.substr(namePos));
        if (name != target) continue;
        if (!result.empty()) return {};
        result = lowerAscii(hash);
    }
    return result;
}

struct ReleaseInfo {
    std::string version;
    std::string tag;
    std::string htmlUrl;
    std::string notes;
    std::string msiUrl;
    std::string portableUrl;
    std::string shaUrl;
    int64_t msiSize = 0;
    int64_t portableSize = 0;
};

inline bool parseReleaseJson(const nlohmann::json& j, ReleaseInfo& out) {
    if (!j.is_object()) return false;
    if (j.value("draft", false) || j.value("prerelease", false)) return false;
    std::string tag = j.value("tag_name", "");
    auto sv = parseSemVer(tag);
    if (!sv.valid) return false;
    ReleaseInfo info;
    info.tag = tag;
    info.version = std::to_string(sv.major) + "." + std::to_string(sv.minor) + "." + std::to_string(sv.patch);
    info.htmlUrl = j.value("html_url", "");
    if (!info.htmlUrl.empty()) {
        std::wstring wurl(info.htmlUrl.begin(), info.htmlUrl.end());
        if (!isAllowedUpdateUrl(wurl)) info.htmlUrl.clear();
    }
    if (info.htmlUrl.empty()) info.htmlUrl = "https://github.com/usernamedadad/CtrlWard/releases";
    info.notes = j.value("body", "");
    if (info.notes.size() > 1600) info.notes.resize(1600);
    if (j.contains("assets") && j["assets"].is_array()) {
        for (const auto& a : j["assets"]) {
            if (!a.is_object()) continue;
            std::string name = lowerAscii(a.value("name", ""));
            std::string dl = a.value("browser_download_url", "");
            int64_t sz = a.value("size", (int64_t)0);
            if (dl.empty()) continue;
            std::wstring wdl(dl.begin(), dl.end());
            if (!isAllowedUpdateUrl(wdl)) continue;
            if (name == "ctrlward-x64.msi") { info.msiUrl = dl; info.msiSize = sz; }
            else if (name == "ctrlward-portable.zip") { info.portableUrl = dl; info.portableSize = sz; }
            else if (name == "sha256.txt") { info.shaUrl = dl; }
        }
    }
    out = std::move(info);
    return true;
}

inline std::filesystem::path msiInstallDir() {
    PWSTR p = nullptr;
    std::filesystem::path res;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) && p) {
        res = std::filesystem::path(p) / L"Programs" / L"CtrlWard";
        CoTaskMemFree(p);
    }
    return res;
}

inline bool isMsiInstalled(const std::filesystem::path& exePath) {
    DWORD installed = 0, sz = sizeof(installed);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\CtrlWard", L"Installed", RRF_RT_REG_DWORD, nullptr, &installed, &sz) != ERROR_SUCCESS || installed != 1)
        return false;
    if (lowerWide(exePath.filename().wstring()) != L"ctrlward.exe")
        return false;
    auto dir = msiInstallDir();
    if (dir.empty()) return false;
    std::error_code ec;
    auto normExeDir = lowerWide(std::filesystem::weakly_canonical(exePath.parent_path(), ec).wstring());
    auto normMsiDir = lowerWide(std::filesystem::weakly_canonical(dir, ec).wstring());
    return !normExeDir.empty() && normExeDir == normMsiDir;
}

inline std::string sha256FileHex(const std::filesystem::path& filePath) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0))) return {};
    DWORD objLen = 0, hashLen = 0, cb = 0;
    std::string hex;
    if (BCRYPT_SUCCESS(BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&objLen, sizeof(objLen), &cb, 0)) &&
        BCRYPT_SUCCESS(BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, (PUCHAR)&hashLen, sizeof(hashLen), &cb, 0))) {
        std::vector<UCHAR> obj(objLen), digest(hashLen);
        if (BCRYPT_SUCCESS(BCryptCreateHash(alg, &hash, obj.data(), objLen, nullptr, 0, 0))) {
            std::ifstream f(filePath, std::ios::binary);
            std::vector<char> buf(65536);
            bool ok = f.good();
            while (ok && f) {
                f.read(buf.data(), (std::streamsize)buf.size());
                auto got = f.gcount();
                if (got > 0 && !BCRYPT_SUCCESS(BCryptHashData(hash, (PUCHAR)buf.data(), (ULONG)got, 0))) ok = false;
            }
            if (ok && f.eof() && !f.bad() && BCRYPT_SUCCESS(BCryptFinishHash(hash, digest.data(), hashLen, 0))) {
                static const char* lut = "0123456789abcdef";
                hex.reserve(hashLen * 2);
                for (UCHAR b : digest) { hex.push_back(lut[b >> 4]); hex.push_back(lut[b & 0x0F]); }
            }
            BCryptDestroyHash(hash);
        }
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    return hex;
}

inline bool httpGetOnce(
    const std::wstring& startUrl,
    std::vector<unsigned char>* outBytes,
    const std::filesystem::path* outFile,
    std::function<void(int64_t, int64_t)> onProgress,
    const std::atomic<bool>& cancelled,
    std::string& errOut,
    bool& retryable)
{
    retryable = true;
    std::wstring url = startUrl;
    std::wstring ua = L"CtrlWard/" + std::wstring(APP_VERSION, APP_VERSION + std::char_traits<char>::length(APP_VERSION));
    HINTERNET session = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) session = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) { errOut = "网络初始化失败"; return false; }
    WinHttpSetTimeouts(session, 10000, 10000, 15000, 30000);

    bool success = false;
    for (int hop = 0; hop < 6 && !cancelled.load(); ++hop) {
        if (!isAllowedUpdateUrl(url)) { errOut = "更新地址不受信任"; retryable = false; break; }
        URL_COMPONENTS uc{};
        uc.dwStructSize = sizeof(uc);
        wchar_t host[256]{};
        std::vector<wchar_t> pathBuf(4096, L'\0');
        uc.lpszHostName = host; uc.dwHostNameLength = 256;
        uc.lpszUrlPath = pathBuf.data(); uc.dwUrlPathLength = (DWORD)pathBuf.size();
        if (!WinHttpCrackUrl(url.c_str(), (DWORD)url.size(), 0, &uc)) { errOut = "更新链接无效"; break; }
        std::wstring hostStr(host, uc.dwHostNameLength);
        std::wstring pathStr(pathBuf.data(), uc.dwUrlPathLength);
        if (pathStr.empty()) pathStr = L"/";

        HINTERNET conn = WinHttpConnect(session, hostStr.c_str(), uc.nPort ? uc.nPort : INTERNET_DEFAULT_HTTPS_PORT, 0);
        if (!conn) { errOut = "无法连接 GitHub，请检查网络或代理"; break; }
        HINTERNET req = WinHttpOpenRequest(conn, L"GET", pathStr.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (!req) { WinHttpCloseHandle(conn); errOut = "创建网络请求失败"; break; }

        DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));
        std::wstring headers = (lowerWide(hostStr) == L"api.github.com")
            ? L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n"
            : L"Accept: */*\r\n";
        bool sent = WinHttpSendRequest(req, headers.c_str(), (DWORD)headers.size(), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                    WinHttpReceiveResponse(req, nullptr);
        if (!sent) {
            WinHttpCloseHandle(req); WinHttpCloseHandle(conn);
            errOut = "连接 GitHub 超时，请检查网络或代理";
            break;
        }

        DWORD status = 0, stSz = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &stSz, WINHTTP_NO_HEADER_INDEX);

        if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
            DWORD locLen = 0;
            WinHttpQueryHeaders(req, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &locLen, WINHTTP_NO_HEADER_INDEX);
            std::wstring nextUrl;
            if (locLen > sizeof(wchar_t)) {
                nextUrl.resize(locLen / sizeof(wchar_t));
                if (WinHttpQueryHeaders(req, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, nextUrl.data(), &locLen, WINHTTP_NO_HEADER_INDEX)) {
                    while (!nextUrl.empty() && nextUrl.back() == L'\0') nextUrl.pop_back();
                } else nextUrl.clear();
            }
            WinHttpCloseHandle(req); WinHttpCloseHandle(conn);
            if (nextUrl.empty()) { errOut = "重定向地址为空"; break; }
            url = nextUrl;
            continue;
        }

        if (status != 200) {
            WinHttpCloseHandle(req); WinHttpCloseHandle(conn);
            if (status == 403 || status == 404 || status == 429) retryable = false;
            errOut = (status == 403 || status == 429) ? "GitHub 接口访问受限，请稍后重试" : "获取更新失败 (HTTP " + std::to_string(status) + ")";
            break;
        }

        int64_t total = 0;
        wchar_t clBuf[64]{}; DWORD clSz = sizeof(clBuf);
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, clBuf, &clSz, WINHTTP_NO_HEADER_INDEX)) {
            total = _wcstoi64(clBuf, nullptr, 10);
        }

        std::ofstream file;
        if (outFile) {
            file.open(*outFile, std::ios::binary | std::ios::trunc);
            if (!file) { WinHttpCloseHandle(req); WinHttpCloseHandle(conn); errOut = "无法写入临时更新文件"; break; }
        }
        if (outBytes) outBytes->clear();

        std::vector<unsigned char> buf(65536);
        int64_t done = 0;
        ULONGLONG lastTick = 0;
        bool readOk = true;
        while (!cancelled.load()) {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(req, &avail)) { readOk = false; break; }
            if (avail == 0) break;
            DWORD toRead = (avail < buf.size()) ? avail : (DWORD)buf.size();
            DWORD got = 0;
            if (!WinHttpReadData(req, buf.data(), toRead, &got)) { readOk = false; break; }
            if (got == 0) break;
            if (outFile) {
                file.write((const char*)buf.data(), got);
                if (!file) { readOk = false; break; }
            }
            if (outBytes) {
                if (outBytes->size() + got > 8 * 1024 * 1024) { readOk = false; break; }
                outBytes->insert(outBytes->end(), buf.begin(), buf.begin() + got);
            }
            done += got;
            ULONGLONG now = GetTickCount64();
            if (onProgress && (now - lastTick >= 80 || (total > 0 && done >= total))) {
                lastTick = now;
                onProgress(done, total);
            }
        }
        if (outFile) file.close();
        WinHttpCloseHandle(req); WinHttpCloseHandle(conn);
        if (cancelled.load()) { errOut = "更新已取消"; break; }
        if (!readOk || (total > 0 && done < total)) { errOut = "下载中断，请重试"; break; }
        success = true;
        break;
    }

    WinHttpCloseHandle(session);
    return success;
}

inline bool httpGet(
    const std::wstring& startUrl,
    std::vector<unsigned char>* outBytes,
    const std::filesystem::path* outFile,
    std::function<void(int64_t, int64_t)> onProgress,
    const std::atomic<bool>& cancelled,
    std::string& errOut)
{
    for (int attempt = 0; attempt < 3 && !cancelled.load(); ++attempt) {
        bool retryable = false;
        if (httpGetOnce(startUrl, outBytes, outFile, onProgress, cancelled, errOut, retryable)) return true;
        if (!retryable || cancelled.load() || attempt == 2) return false;
        for (int s = 0; s < 15 && !cancelled.load(); ++s) Sleep(100);
    }
    return false;
}

inline bool extractZipNative(const std::filesystem::path& zipPath, const std::filesystem::path& destDir) {
    std::error_code ec;
    std::filesystem::create_directories(destDir, ec);
    wchar_t sysDir[MAX_PATH]{};
    GetSystemDirectoryW(sysDir, MAX_PATH);
    std::filesystem::path tarExe = std::filesystem::path(sysDir) / L"tar.exe";
    if (!std::filesystem::exists(tarExe, ec)) return false;
    std::wstring cmd = L"\"" + tarExe.wstring() + L"\" -xf \"" + zipPath.wstring() + L"\" -C \"" + destDir.wstring() + L"\"";
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');
    if (!CreateProcessW(tarExe.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        return false;
    DWORD waitRes = WaitForSingleObject(pi.hProcess, 60000);
    DWORD code = 1;
    if (waitRes == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    else TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0 && std::filesystem::exists(destDir / L"CtrlWard.exe", ec);
}

inline bool launchDetachedExe(const std::filesystem::path& exePath, const std::wstring& args = L"", HANDLE* outProc = nullptr) {
    if (outProc) *outProc = nullptr;
    std::wstring cmd = L"\"" + exePath.wstring() + L"\"";
    if (!args.empty()) cmd += L" " + args;
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');
    if (CreateProcessW(exePath.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP, nullptr, exePath.parent_path().c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        if (outProc) *outProc = pi.hProcess;
        else CloseHandle(pi.hProcess);
        return true;
    }
    return false;
}

// package.ps1 produces a flat portable archive. Stage beside the application so
// replacement and restoration are same-volume operations, even on a USB drive.
inline bool installPortable(const std::filesystem::path& payload, const std::filesystem::path& target) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const auto dir = target.parent_path();
    if (dir.empty() || !fs::is_regular_file(payload / L"CtrlWard.exe", ec) ||
        fs::file_size(payload / L"CtrlWard.exe", ec) == 0 || ec) return false;
    const auto stage = dir / (L".CtrlWard-update-" + std::to_wstring(GetCurrentProcessId()) +
                              L"-" + std::to_wstring(GetTickCount64()));
    if (!fs::create_directory(stage, ec)) return false;
    struct File { fs::path staged, dest, backup; bool existed; };
    std::vector<File> files;
    auto prepare = [&]() {
        fs::directory_iterator it(payload, ec), end;
        for (; !ec && it != end; it.increment(ec)) {
            if (!fs::is_regular_file(it->symlink_status(ec)) || ec) return false;
            const auto name = it->path().filename();
            auto dest = name == L"CtrlWard.exe" ? target : dir / name;
            bool existed = fs::exists(dest, ec);
            if (ec || (existed && !fs::is_regular_file(fs::symlink_status(dest, ec)))) return false;
            auto base = stage / std::to_wstring(files.size());
            File f{base, dest, base.wstring() + L".old", existed};
            if (!fs::copy_file(it->path(), f.staged, ec)) return false;
            if (existed && !fs::copy_file(dest, f.backup, ec)) return false;
            files.push_back(f);
        }
        return !ec && !files.empty();
    };
    if (!prepare()) { fs::remove_all(stage, ec); return false; }
    size_t done = 0;
    for (const auto& f : files) {
        for (int attempt = 0; attempt < 20; ++attempt) {
            fs::rename(f.staged, f.dest, ec);
            if (!ec || (ec.value() != ERROR_SHARING_VIOLATION && ec.value() != ERROR_ACCESS_DENIED)) break;
            Sleep(250);
        }
        if (ec) break;
        ++done;
    }
    const bool success = done == files.size();
    bool restored = true;
    if (!success) {
        while (done) {
            const auto& f = files[--done];
            if (f.existed) fs::rename(f.backup, f.dest, ec);
            else fs::remove(f.dest, ec);
            if (ec) restored = false;
        }
    }
    if (restored) fs::remove_all(stage, ec); // Keep backups if rollback failed.
    return success;
}

// Keep the gate alive from helper startup through the installer's exit.
// A competing helper must exit, never queue a second installation.
constexpr wchar_t applyGateName[] = L"Local\\CtrlWard.ApplyUpdate";
struct ApplyGate {
    HANDLE handle = nullptr;
    ApplyGate() {
        HANDLE h = CreateMutexW(nullptr, FALSE, applyGateName);
        if (h && GetLastError() == ERROR_ALREADY_EXISTS) CloseHandle(h);
        else handle = h;
    }
    ApplyGate(const ApplyGate&) = delete;
    ApplyGate& operator=(const ApplyGate&) = delete;
    void close() { if (handle) { CloseHandle(handle); handle = nullptr; } }
    ~ApplyGate() { close(); }
};

inline bool applyingUpdate() {
    HANDLE h = OpenMutexW(SYNCHRONIZE, FALSE, applyGateName);
    if (!h) return GetLastError() == ERROR_ACCESS_DENIED;
    CloseHandle(h);
    return true;
}

inline bool installedVersionMatches(const std::filesystem::path& exe, const SemVer& expected) {
    DWORD ignored = 0;
    DWORD size = GetFileVersionInfoSizeW(exe.c_str(), &ignored);
    if (!size || !expected.valid) return false;
    std::vector<BYTE> data(size);
    if (!GetFileVersionInfoW(exe.c_str(), 0, size, data.data())) return false;
    VS_FIXEDFILEINFO* info = nullptr;
    UINT len = 0;
    if (!VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &len) ||
        !info || len < sizeof(*info) || info->dwSignature != VS_FFI_SIGNATURE) return false;
    return HIWORD(info->dwProductVersionMS) == expected.major &&
           LOWORD(info->dwProductVersionMS) == expected.minor &&
           HIWORD(info->dwProductVersionLS) == expected.patch;
}

inline int runApplyUpdate(int argc, wchar_t** argv, const std::wstring& restartArgs = L"") {
    // --apply-update <pid> <msi|portable> <payloadPath> <targetExePath> <version>
    if (argc < 7) return ERROR_INVALID_PARAMETER;
    const std::wstring version = argv[6];
    std::string asciiVersion;
    for (wchar_t ch : version) {
        if (ch > 127) return ERROR_INVALID_PARAMETER;
        asciiVersion.push_back(static_cast<char>(ch));
    }
    const auto expected = parseSemVer(asciiVersion);
    if (!expected.valid) return ERROR_INVALID_PARAMETER;
    DWORD parentPid = (DWORD)wcstoul(argv[2], nullptr, 10);
    std::wstring mode = argv[3];
    std::filesystem::path payloadPath = argv[4];
    std::filesystem::path targetExe = argv[5];
    ApplyGate gate;
    if (!gate.handle) return ERROR_INSTALL_ALREADY_RUNNING;

    if (parentPid) {
        if (HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, parentPid)) {
            const auto wait = WaitForSingleObject(h, 25000);
            CloseHandle(h);
            if (wait != WAIT_OBJECT_0) {
                gate.close();
                MessageBoxW(nullptr, L"原程序仍在运行，更新已停止。请退出 CtrlWard 后重试。", L"CtrlWard", MB_ICONWARNING | MB_SETFOREGROUND);
                return 1;
            }
        } else if (GetLastError() != ERROR_INVALID_PARAMETER) {
            // A missing PID means the parent already exited. An inaccessible
            // process is not proof of exit.
            gate.close();
            MessageBoxW(nullptr, L"无法确认旧版已退出，更新已停止。", L"CtrlWard", MB_ICONWARNING | MB_SETFOREGROUND);
            return 1;
        }
    }
    Sleep(350);

    std::error_code ec;
    if (mode == L"msi") {
        wchar_t sysDir[MAX_PATH]{};
        GetSystemDirectoryW(sysDir, MAX_PATH);
        std::filesystem::path msiexec = std::filesystem::path(sysDir) / L"msiexec.exe";
        const auto log = payloadPath.parent_path() / L"install.log";
        std::wstring cmd = L"\"" + msiexec.wstring() + L"\" /i \"" + payloadPath.wstring() +
            L"\" /qn /norestart /L*v \"" + log.wstring() + L"\"";
        STARTUPINFOW si{sizeof(si)};
        PROCESS_INFORMATION pi{};
        DWORD code = ERROR_INSTALL_FAILURE;
        if (!CreateProcessW(msiexec.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                            CREATE_NO_WINDOW, nullptr, payloadPath.parent_path().c_str(), &si, &pi)) {
            code = GetLastError();
        } else {
            CloseHandle(pi.hThread);
            // An upgrade can legitimately take minutes. A timeout does not
            // cancel MSI and must never trigger another /i or a premature restart.
            if (WaitForSingleObject(pi.hProcess, INFINITE) != WAIT_OBJECT_0 ||
                !GetExitCodeProcess(pi.hProcess, &code)) code = GetLastError();
            CloseHandle(pi.hProcess);
        }
        if (code == ERROR_SUCCESS_REBOOT_REQUIRED || code == ERROR_SUCCESS_REBOOT_INITIATED) {
            gate.close();
            MessageBoxW(nullptr, L"更新需要重启 Windows。请重启后再打开 CtrlWard。", L"CtrlWard", MB_ICONINFORMATION | MB_SETFOREGROUND);
            return (int)code;
        }
        if (code != ERROR_SUCCESS) {
            std::wstring msg = code == ERROR_INSTALL_ALREADY_RUNNING
                ? L"Windows 正在执行其他安装。请等待完成后再打开 CtrlWard 重试。"
                : L"更新未完成。请检查安装日志后再重试。";
            msg += L"\n错误码 " + std::to_wstring(code) + L"\n" + log.wstring();
            gate.close();
            MessageBoxW(nullptr, msg.c_str(), L"CtrlWard", MB_ICONERROR | MB_SETFOREGROUND);
            return (int)code;
        }
        if (!installedVersionMatches(targetExe, expected)) {
            gate.close();
            MessageBoxW(nullptr, L"安装已结束，但未检测到目标版本。请检查安装目录。", L"CtrlWard", MB_ICONWARNING | MB_SETFOREGROUND);
            return ERROR_REVISION_MISMATCH;
        }
        gate.close();
        if (launchDetachedExe(targetExe, restartArgs)) return 0;
        MessageBoxW(nullptr, L"安装已完成，请手动启动 CtrlWard。", L"CtrlWard", MB_ICONWARNING | MB_SETFOREGROUND);
        return 1;
    }

    if (mode == L"portable") {
        if (!installPortable(payloadPath, targetExe)) {
            gate.close();
            MessageBoxW(nullptr, L"便携版更新失败。请检查目录写入权限和文件占用，或将新版解压至新文件夹。",
                        L"CtrlWard", MB_ICONERROR | MB_SETFOREGROUND);
            return 1;
        }
        gate.close();
        if (!launchDetachedExe(targetExe, restartArgs)) {
            MessageBoxW(nullptr, L"更新已完成，请手动启动 CtrlWard。", L"CtrlWard", MB_ICONWARNING | MB_SETFOREGROUND);
            return 1;
        }
        return 0;
    }
    return 1;
}

inline void cleanupOldTempDirs() {
    std::error_code ec;
    auto tmp = std::filesystem::temp_directory_path(ec);
    if (ec) return;
    auto now = std::filesystem::file_time_type::clock::now();
    for (auto& entry : std::filesystem::directory_iterator(tmp, ec)) {
        if (!entry.is_directory(ec)) continue;
        auto name = entry.path().filename().wstring();
        if (name.rfind(L"CtrlWard-update-", 0) != 0) continue;
        auto age = now - entry.last_write_time(ec);
        if (!ec && age > std::chrono::hours(24)) {
            std::filesystem::remove_all(entry.path(), ec);
        }
    }
}

class Manager {
    struct State {
        std::mutex mu;
        std::atomic<bool> cancelled{false};
        std::atomic<bool> busy{false};
        HWND notifyWnd = nullptr;
        std::string status = "idle"; // idle, checking, upToDate, available, downloading, verifying, installing, error
        std::string errorMsg;
        int progress = 0;
        int64_t downloadedBytes = 0;
        int64_t totalBytes = 0;
        bool silentCheck = false;
        bool msiMode = false;
        ReleaseInfo latest;

        void notify() {
            HWND h = nullptr;
            { std::lock_guard<std::mutex> lk(mu); h = notifyWnd; }
            if (h && IsWindow(h)) PostMessage(h, WM_UPDATE_STATE, 0, 0);
        }
    };

    std::shared_ptr<State> st = std::make_shared<State>();

public:
    void init(HWND hubWnd, const std::filesystem::path& exePath) {
        std::lock_guard<std::mutex> lk(st->mu);
        st->notifyWnd = hubWnd;
        st->msiMode = isMsiInstalled(exePath);
    }

    void stop() {
        st->cancelled.store(true);
        std::lock_guard<std::mutex> lk(st->mu);
        st->notifyWnd = nullptr;
    }

    bool isInstalling() {
        std::lock_guard<std::mutex> lk(st->mu);
        return st->status == "installing";
    }

    std::string releaseUrl() {
        std::lock_guard<std::mutex> lk(st->mu);
        return st->latest.htmlUrl.empty() ? "https://github.com/usernamedadad/CtrlWard/releases" : st->latest.htmlUrl;
    }

    nlohmann::json stateJson() {
        std::lock_guard<std::mutex> lk(st->mu);
        return {
            {"current", APP_VERSION},
            {"status", st->status},
            {"version", st->latest.version},
            {"tag", st->latest.tag},
            {"htmlUrl", st->latest.htmlUrl.empty() ? "https://github.com/usernamedadad/CtrlWard/releases" : st->latest.htmlUrl},
            {"notes", st->latest.notes},
            {"progress", st->progress},
            {"downloaded", st->downloadedBytes},
            {"total", st->totalBytes},
            {"error", st->errorMsg},
            {"mode", st->msiMode ? "msi" : "portable"},
            {"silent", st->silentCheck}
        };
    }

    void checkNow(bool silent = false) {
        auto s = st;
        bool expected = false;
        if (!s->busy.compare_exchange_strong(expected, true)) return;
        {
            std::lock_guard<std::mutex> lk(s->mu);
            s->silentCheck = silent;
            s->errorMsg.clear();
            if (!silent) s->status = "checking";
        }
        if (!silent) s->notify();

        std::thread([s, silent]() {
            std::vector<unsigned char> body;
            std::string err;
            bool ok = httpGet(LATEST_API_URL, &body, nullptr, nullptr, s->cancelled, err);
            if (!s->cancelled.load()) {
                if (!ok) {
                    std::lock_guard<std::mutex> lk(s->mu);
                    if (silent) {
                        s->status = "idle";
                    } else {
                        s->status = "error";
                        s->errorMsg = err;
                    }
                } else {
                    try {
                        auto j = nlohmann::json::parse(body.begin(), body.end());
                        ReleaseInfo info;
                        if (parseReleaseJson(j, info) && isNewerVersion(APP_VERSION, info.version)) {
                            std::lock_guard<std::mutex> lk(s->mu);
                            s->latest = std::move(info);
                            s->status = "available";
                            s->errorMsg.clear();
                        } else {
                            std::lock_guard<std::mutex> lk(s->mu);
                            s->status = silent ? "idle" : "upToDate";
                            s->errorMsg.clear();
                        }
                    } catch (...) {
                        std::lock_guard<std::mutex> lk(s->mu);
                        s->status = silent ? "idle" : "error";
                        s->errorMsg = silent ? "" : "解析版本信息失败";
                    }
                }
                s->notify();
            }
            s->busy.store(false);
        }).detach();
    }

    void startInstall(const std::filesystem::path& currentExe) {
        if (applyingUpdate()) return;
        auto s = st;
        bool expected = false;
        if (!s->busy.compare_exchange_strong(expected, true)) return;

        ReleaseInfo rel;
        bool useMsi = false;
        bool missingAsset = false;
        {
            std::lock_guard<std::mutex> lk(s->mu);
            if (s->latest.version.empty()) { s->busy.store(false); return; }
            rel = s->latest;
            useMsi = s->msiMode;
            if ((useMsi && rel.msiUrl.empty()) || (!useMsi && rel.portableUrl.empty())) {
                s->status = "error";
                s->errorMsg = useMsi
                    ? "该版本缺少对应的 MSI 安装包，请前往 Releases 手动下载"
                    : "该版本缺少对应的便携版压缩包，请前往 Releases 手动下载";
                s->silentCheck = false;
                missingAsset = true;
            }
            if (!missingAsset && rel.shaUrl.empty()) {
                s->status = "error";
                s->errorMsg = "该版本缺少可信的 SHA256.txt，已中止更新";
                s->silentCheck = false;
                missingAsset = true;
            }
            if (!missingAsset) {
                s->status = "downloading";
                s->progress = 0;
                s->downloadedBytes = 0;
                s->totalBytes = useMsi ? rel.msiSize : rel.portableSize;
                s->errorMsg.clear();
                s->silentCheck = false;
            }
        }
        if (missingAsset) {
            s->busy.store(false);
            s->notify();
            return;
        }
        s->notify();

        std::thread([s, rel, useMsi, currentExe]() {
            auto fail = [&](const std::string& msg) {
                if (!s->cancelled.load()) {
                    {
                        std::lock_guard<std::mutex> lk(s->mu);
                        s->status = "error";
                        s->errorMsg = msg;
                    }
                    s->notify();
                }
                s->busy.store(false);
            };

            std::error_code ec;
            auto tmpRoot = std::filesystem::temp_directory_path(ec) /
                (L"CtrlWard-update-" + std::wstring(rel.version.begin(), rel.version.end()) + L"-" + std::to_wstring(GetTickCount64()));
            std::filesystem::create_directories(tmpRoot, ec);
            if (ec) { fail("无法创建临时更新目录"); return; }

            std::string assetName = useMsi ? "CtrlWard-x64.msi" : "CtrlWard-portable.zip";
            std::string dlUrl = useMsi ? rel.msiUrl : rel.portableUrl;
            auto dlFile = tmpRoot / std::wstring(assetName.begin(), assetName.end());
            std::wstring wdlUrl(dlUrl.begin(), dlUrl.end());

            std::string err;
            bool ok = httpGet(wdlUrl, nullptr, &dlFile, [&](int64_t done, int64_t total) {
                int pct = (total > 0) ? (int)std::min<int64_t>(99, done * 100 / total) : 0;
                {
                    std::lock_guard<std::mutex> lk(s->mu);
                    s->downloadedBytes = done;
                    if (total > 0) s->totalBytes = total;
                    s->progress = pct;
                }
                s->notify();
            }, s->cancelled, err);
            if (!ok) { std::filesystem::remove_all(tmpRoot, ec); fail(err); return; }

            {
                std::lock_guard<std::mutex> lk(s->mu);
                s->status = "verifying";
                s->progress = 100;
            }
            s->notify();

            std::vector<unsigned char> shaBytes;
            std::wstring wshaUrl(rel.shaUrl.begin(), rel.shaUrl.end());
            std::string shaErr;
            if (!httpGet(wshaUrl, &shaBytes, nullptr, nullptr, s->cancelled, shaErr)) {
                std::filesystem::remove_all(tmpRoot, ec);
                fail("下载校验文件失败，已中止更新");
                return;
            }
            const std::string shaText(shaBytes.begin(), shaBytes.end());
            const auto expectedHash = parseSha256ForAsset(shaText, assetName);
            if (expectedHash.empty() || sha256FileHex(dlFile) != expectedHash) {
                std::filesystem::remove_all(tmpRoot, ec);
                fail(expectedHash.empty() ? "SHA256.txt 缺少唯一有效的更新包校验值，已中止更新"
                                          : "更新包 SHA-256 校验失败，已中止更新");
                return;
            }

            if (s->cancelled.load()) { std::filesystem::remove_all(tmpRoot, ec); s->busy.store(false); return; }
            std::filesystem::path payloadPath = dlFile;
            if (!useMsi) {
                auto extractDir = tmpRoot / L"extract";
                if (!extractZipNative(dlFile, extractDir)) {
                    std::filesystem::remove_all(tmpRoot, ec);
                    fail("解压更新包失败，请重试或手动下载");
                    return;
                }
                payloadPath = extractDir;
            }

            if (s->cancelled.load()) { std::filesystem::remove_all(tmpRoot, ec); s->busy.store(false); return; }
            // Copy current exe as standalone helper so it has zero lock on target directory
            auto helperExe = tmpRoot / L"CtrlWard-updater.exe";
            std::filesystem::copy_file(currentExe, helperExe, std::filesystem::copy_options::overwrite_existing, ec);
            if (ec) {
                std::filesystem::remove_all(tmpRoot, ec);
                fail("准备更新程序失败");
                return;
            }

            std::wstring args = L"--apply-update " + std::to_wstring(GetCurrentProcessId()) +
                L" " + (useMsi ? L"msi" : L"portable") +
                L" \"" + payloadPath.wstring() + L"\" \"" + currentExe.wstring() + L"\" " +
                std::wstring(rel.version.begin(), rel.version.end());

            if (s->cancelled.load()) { std::filesystem::remove_all(tmpRoot, ec); s->busy.store(false); return; }
            HANDLE helperProc = nullptr;
            if (!launchDetachedExe(helperExe, args, &helperProc)) {
                std::filesystem::remove_all(tmpRoot, ec);
                fail("无法启动更新程序，当前版本将继续运行。请重试或手动下载。");
                return;
            }

            // Wait until the helper acquires Local\CtrlWard.ApplyUpdate (gapless handoff) or fails early.
            bool helperReady = false;
            bool helperDied = false;
            for (int w = 0; w < 400; ++w) {
                if (applyingUpdate()) { helperReady = true; break; }
                if (helperProc && WaitForSingleObject(helperProc, 0) == WAIT_OBJECT_0) { helperDied = true; break; }
                if (s->cancelled.load()) break;
                Sleep(25);
            }
            if (helperProc) CloseHandle(helperProc);
            if (!helperReady) {
                if (helperDied) std::filesystem::remove_all(tmpRoot, ec);
                fail(helperDied
                    ? "更新程序启动后意外退出，当前版本将继续运行。请重试或手动下载。"
                    : "等待更新程序初始化超时，当前版本将继续运行。请重试或手动下载。");
                return;
            }

            {
                std::lock_guard<std::mutex> lk(s->mu);
                s->status = "installing";
            }
            // Stay busy until the UI exits, including while the notification is queued.
            s->notify();
        }).detach();
    }
};

} // namespace updater
