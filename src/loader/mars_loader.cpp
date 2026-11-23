// MARSLoader.exe - Smooth Anti-Aliased GDI+ Widescreen Loader (1020 x 660)
// Features:
//  - Smooth rounded corners everywhere via GDI+ (SmoothingModeAntiAlias)
//  - Clean vector icons for Minimize, Close, Logout, and circular Password Dots
//  - Pure User Loader (Owner Admin Panel is completely separate at http://127.0.0.1:17880/admin)
//  - Connects to MARSServer on dedicated port 17880
//  - HWID-locked accounts, License Key redemption, 4-step Pipeline, and Anti-Debug Auto-Ban

#define NOMINMAX
#include <Windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <winhttp.h>
#include <wincrypt.h>
#include <TlHelp32.h>
#include <commdlg.h>
#include <shellapi.h>
#include <string>
#include <vector>
#include <mutex>
#include <cstdio>
#include <ctime>
#include <cmath>
#include <algorithm>
#include <intrin.h>
#include "embedded_mars_dll.hpp"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")

using namespace Gdiplus;

// ---------------- Window Dimensions (Widescreen 1020 x 660) ----------------
static constexpr int kWinW = 1140;
static constexpr int kWinH = 730;
static float gUiScale = 1.50f;
static int   gActualW = 1710;
static int   gActualH = 1095;
static constexpr int kDefaultServerPort = 17880;
#if __has_include("loader_config.hpp")
#include "loader_config.hpp"
#else
#include "loader_config.example.hpp"
#endif

// ---------------- Customizable Color Themes (10 Presets + Chroma RGB Wave) ----------------
struct ThemeDef {
    const wchar_t* name;
    BYTE r, g, b;
};

static constexpr int kThemeCount = 10;
static const ThemeDef kThemes[kThemeCount] = {
    { L"MARS Violet",      139, 92,  246 }, // 0: #8b5cf6 (MARS Deep Violet)
    { L"Cyber Cyan",       34,  211, 238 }, // 1: #22d3ee
    { L"MARS Crimson",     244, 63,  94  }, // 2: #f43f5e
    { L"Neon Magenta",     236, 72,  153 }, // 3: #ec4899
    { L"Tactical Emerald", 16,  185, 129 }, // 4: #10b981
    { L"Solar Gold",       245, 158, 11  }, // 5: #f59e0b
    { L"Electric Blue",    59,  130, 246 }, // 6: #3b82f6
    { L"Blood Orange",     249, 115, 22  }, // 7: #f97316
    { L"Mint Frost",       45,  212, 191 }, // 8: #2dd4bf
    { L"Chroma RGB Wave",  168, 85,  247 }, // 9: Animated Rainbow Wave
};
static int gThemeIdx = 0;

static Color ThColor(BYTE alpha = 255)
{
    if (gThemeIdx == 9) {
        double t = (double)GetTickCount64() * 0.0022;
        BYTE r = (BYTE)(127.0 + 127.0 * sin(t));
        BYTE g = (BYTE)(127.0 + 127.0 * sin(t + 2.094395));
        BYTE b = (BYTE)(127.0 + 127.0 * sin(t + 4.188790));
        return Color(alpha, r, g, b);
    }
    const auto& t = kThemes[gThemeIdx % kThemeCount];
    return Color(alpha, t.r, t.g, t.b);
}

// ---------------- Ambient Floating Starfield Particles ----------------
struct LoaderStar {
    float x, y, vx, vy, size;
    BYTE alpha;
};
static LoaderStar gStars[32];
static bool gStarsInit = false;

static void UpdateLoaderStars()
{
    if (!gStarsInit) {
        uint32_t s = 0x9E3779B9u;
        for (int i = 0; i < 32; i++) {
            s = s * 1664525u + 1013904223u;
            gStars[i].x = (float)(s % kWinW);
            s = s * 1664525u + 1013904223u;
            gStars[i].y = (float)(s % kWinH);
            gStars[i].vx = ((int)(s % 15) - 7) * 0.04f;
            gStars[i].vy = -0.12f - (float)(s % 10) * 0.025f;
            gStars[i].size = 1.5f + (float)(i % 3) * 0.9f;
            gStars[i].alpha = (BYTE)(35 + (i * 5) % 85);
        }
        gStarsInit = true;
    }
    for (int i = 0; i < 32; i++) {
        gStars[i].x += gStars[i].vx;
        gStars[i].y += gStars[i].vy;
        if (gStars[i].y < 0.0f) gStars[i].y = (float)(kWinH - 2);
        if (gStars[i].x < 0.0f) gStars[i].x = (float)(kWinW - 2);
        if (gStars[i].x >= (float)kWinW) gStars[i].x = 1.0f;
    }
}

// ---------------- Saved Config Auto-Load Selector ----------------
static int gAutoLoadConfigSlot = -1; // -1 = None (Default), 0..4 = Slot 1..5
static const wchar_t* kConfigSlotNames[5] = {
    L"Slot 1: Legit Setup",
    L"Slot 2: Silent / Rage",
    L"Slot 3: ESP & Radar Only",
    L"Slot 4: Custom Profile A",
    L"Slot 5: Custom Profile B"
};

// ---------------- Data Structures ----------------
struct ProductInfo {
    std::wstring id;
    std::wstring name;
    std::wstring process;
    std::wstring remaining;
    std::wstring status;
};

enum class ScreenMode {
    Loading,
    Auth,
    Dashboard,
    Banned
};

static ScreenMode         gScreen          = ScreenMode::Loading;
static HWND               gMainHwnd        = nullptr;
static std::wstring       gServerHost      = L"127.0.0.1";
static int                gServerPort      = kDefaultServerPort;
static bool               gServerHttps     = false;
static bool               gIsHostDir       = false;
static std::mutex         gLoadingMu;
static std::wstring       gLoadingTitle    = L"Connecting to Server...";
static std::wstring       gLoadingSub      = L"Establishing secure connection...";
static float              gUpdateProgress  = -1.0f; // < 0 = indeterminate, 0..1 = determinate update progress
static std::wstring       gRemoteLoaderVer;
static std::wstring       gRemoteLoaderSha;
static unsigned long long gRemoteLoaderSize = 0;
static int                gAnimTickCounter = 0;

static void SetLoadingStatus(const std::wstring& title, const std::wstring& sub, float progress = -1.0f)
{
    std::lock_guard<std::mutex> lk(gLoadingMu);
    gLoadingTitle   = title;
    gLoadingSub     = sub;
    gUpdateProgress = progress;
}

static void GetLoadingStatus(std::wstring* outTitle, std::wstring* outSub, float* outProgress)
{
    std::lock_guard<std::mutex> lk(gLoadingMu);
    if (outTitle)    *outTitle    = gLoadingTitle;
    if (outSub)      *outSub      = gLoadingSub;
    if (outProgress) *outProgress = gUpdateProgress;
}

// Auth form state
static std::wstring gUsernameInput   = L"";
static std::wstring gPasswordInput   = L"";
static int          gFocusedField    = 0; // 0=username, 1=password, 2=license key
static std::wstring gAuthStatus      = L"Sign in to your account or create a new account below.";
static bool         gAuthStatusError = false;

// Logged-in session state
static std::wstring gLoggedUser      = L"";
static std::wstring gMachineHwid     = L"";
static std::wstring gMotherboardName = L"Motherboard SMBIOS";
static std::vector<ProductInfo> gProducts;
static int          gSelectedProd    = 0;

// Redeem key drawer
static bool         gShowRedeemBox   = false;
static std::wstring gRedeemKeyInput  = L"";

// Pipeline & injection state (0=pending, 1=verified/active, 2=error)
static int          gPipeHwid        = 1;
static int          gPipeLicence     = 1;
static int          gPipeDriverVer   = 0;
static int          gPipeInject      = 0;
static std::wstring gLoadBtnText     = L"LOAD";
static bool         gIsLoadingPipe   = false;
static int          gPipeAnimStep    = 0;
static bool         gWaitingForSteam = false;
static DWORD        gSteamWaitStart  = 0;

// Activity log lines
struct LogEntry {
    std::wstring timeStr;
    std::wstring text;
    bool isGood;
};
static std::vector<LogEntry> gActivityLogs;
static std::wstring gBanReason       = L"";

// ---------------- Utility & Time Helpers ----------------
static std::wstring GetOwnExePath()
{
    std::vector<wchar_t> buf(1024, L'\0');
    DWORD len = GetModuleFileNameW(nullptr, buf.data(), (DWORD)buf.size());
    return (len > 0) ? std::wstring(buf.data(), len) : L"MARSLoader.exe";
}

static std::wstring GetOwnDir()
{
    std::wstring s = GetOwnExePath();
    size_t pos = s.find_last_of(L"\\/");
    return (pos != std::wstring::npos) ? s.substr(0, pos) : L".";
}

static std::wstring GetLocalMarsDir()
{
    wchar_t appData[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", appData, MAX_PATH) > 0) {
        std::wstring dir = std::wstring(appData) + L"\\MARS";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir;
    }
    return GetOwnDir();
}

static std::wstring ComputeFileSha256Hex(const std::wstring& path)
{
    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return L"";

    HCRYPTPROV hProv = 0;
    HCRYPTHASH hHash = 0;
    if (!CryptAcquireContextW(&hProv, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT) ||
        !CryptCreateHash(hProv, CALG_SHA_256, 0, 0, &hHash)) {
        if (hHash) CryptDestroyHash(hHash);
        if (hProv) CryptReleaseContext(hProv, 0);
        CloseHandle(hFile);
        return L"";
    }

    BYTE buf[65536];
    DWORD read = 0;
    bool ok = true;
    while (ReadFile(hFile, buf, sizeof(buf), &read, nullptr) && read > 0) {
        if (!CryptHashData(hHash, buf, read, 0)) {
            ok = false;
            break;
        }
    }
    CloseHandle(hFile);

    std::wstring out;
    if (ok) {
        BYTE hash[32]{};
        DWORD hashLen = sizeof(hash);
        if (CryptGetHashParam(hHash, HP_HASHVAL, hash, &hashLen, 0) && hashLen == 32) {
            static const wchar_t kHex[] = L"0123456789abcdef";
            out.reserve(64);
            for (DWORD i = 0; i < hashLen; i++) {
                out.push_back(kHex[(hash[i] >> 4) & 0xF]);
                out.push_back(kHex[hash[i] & 0xF]);
            }
        }
    }
    CryptDestroyHash(hHash);
    CryptReleaseContext(hProv, 0);
    return out;
}

static bool FileExists(const std::wstring& p)
{
    DWORD a = GetFileAttributesW(p.c_str());
    return (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY));
}

static void SaveSyncedTheme()
{
    wchar_t tmp[MAX_PATH] = {};
    if (GetTempPathW(MAX_PATH, tmp) > 0) {
        std::wstring p = std::wstring(tmp) + L"mars_theme.cfg";
        FILE* f = _wfopen(p.c_str(), L"w");
        if (f) {
            fprintf(f, "%d\n", gThemeIdx);
            fclose(f);
        }
    }
}

static void LoadSyncedTheme()
{
    wchar_t tmp[MAX_PATH] = {};
    if (GetTempPathW(MAX_PATH, tmp) > 0) {
        std::wstring p = std::wstring(tmp) + L"mars_theme.cfg";
        FILE* f = _wfopen(p.c_str(), L"r");
        if (f) {
            int idx = 0;
            if (fscanf_s(f, "%d", &idx) == 1 && idx >= 0 && idx < kThemeCount) gThemeIdx = idx;
            fclose(f);
        }
    }
}

static bool DoesConfigSlotExist(int slot)
{
    if (slot < 0 || slot >= 5) return false;
    wchar_t tmp[MAX_PATH] = {};
    if (GetTempPathW(MAX_PATH, tmp) <= 0) return false;
    wchar_t path[MAX_PATH] = {};
    swprintf_s(path, L"%smars_config_slot_%d.cfg", tmp, slot + 1);
    return FileExists(path);
}

static void SaveAutoLoadConfigChoice()
{
    wchar_t tmp[MAX_PATH] = {};
    if (GetTempPathW(MAX_PATH, tmp) > 0) {
        std::wstring p = std::wstring(tmp) + L"mars_autoload_slot.cfg";
        FILE* f = _wfopen(p.c_str(), L"w");
        if (f) {
            fprintf(f, "%d\n", gAutoLoadConfigSlot);
            fclose(f);
        }
    }
}

static void LoadAutoLoadConfigChoice()
{
    wchar_t tmp[MAX_PATH] = {};
    if (GetTempPathW(MAX_PATH, tmp) > 0) {
        std::wstring p = std::wstring(tmp) + L"mars_autoload_slot.cfg";
        FILE* f = _wfopen(p.c_str(), L"r");
        if (f) {
            int slot = -1;
            if (fscanf_s(f, "%d", &slot) == 1 && slot >= -1 && slot < 5) {
                gAutoLoadConfigSlot = slot;
            }
            fclose(f);
        }
    }
}

static void AddActivity(const std::wstring& txt, bool good = true)
{
    time_t now = time(nullptr);
    struct tm lt{};
    localtime_s(&lt, &now);
    wchar_t tbuf[32];
    swprintf_s(tbuf, L"%02d:%02d:%02d", lt.tm_hour, lt.tm_min, lt.tm_sec);
    gActivityLogs.push_back({ tbuf, txt, good });
    if (gActivityLogs.size() > 30) {
        gActivityLogs.erase(gActivityLogs.begin());
    }
}

static std::wstring ReadClipboardText(HWND hwnd)
{
    std::wstring out;
    if (!OpenClipboard(hwnd)) return out;
    HANDLE hData = GetClipboardData(CF_UNICODETEXT);
    if (hData) {
        const wchar_t* ptr = static_cast<const wchar_t*>(GlobalLock(hData));
        if (ptr) {
            out = ptr;
            GlobalUnlock(hData);
        }
    }
    CloseClipboard();
    // Trim whitespace/newlines
    while (!out.empty() && (out.back() == L'\r' || out.back() == L'\n' || out.back() == L' ')) out.pop_back();
    return out;
}

// ---------------- String & Motherboard SMBIOS HWID Helpers ----------------
static std::string WideToUtf8(const std::wstring& w)
{
    if (w.empty()) return "";
    int sz = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(sz, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], sz, nullptr, nullptr);
    return s;
}

static std::wstring Utf8ToWide(const std::string& s)
{
    if (s.empty()) return L"";
    int sz = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(sz, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], sz);
    return w;
}

static uint32_t Fnv1aHash(const void* data, size_t len, uint32_t seed = 0x811C9DC5u)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint32_t h = seed;
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 0x01000193u;
    }
    return h;
}

static std::string GetSmbiosString(const uint8_t* structStart, uint8_t strIdx, const uint8_t* tableEnd)
{
    if (strIdx == 0) return "";
    uint8_t fmtLen = structStart[1];
    const char* p = reinterpret_cast<const char*>(structStart + fmtLen);
    const char* end = reinterpret_cast<const char*>(tableEnd);
    uint8_t cur = 1;
    while (p < end && *p != '\0') {
        if (cur == strIdx) return std::string(p);
        while (p < end && *p != '\0') p++;
        p++; // skip null terminator
        cur++;
    }
    return "";
}

static std::wstring ComputeMachineHWID()
{
    std::vector<uint8_t> hwSeed;
    std::string moboVendor, moboProduct, moboSerial, sysUuidHex;

    // 1. Read physical Motherboard SMBIOS Firmware Table ('RSMB') directly from BIOS
    DWORD smbiosSize = GetSystemFirmwareTable('RSMB', 0, nullptr, 0);
    if (smbiosSize > 8) {
        std::vector<uint8_t> smbiosBuf(smbiosSize);
        if (GetSystemFirmwareTable('RSMB', 0, smbiosBuf.data(), smbiosSize) == smbiosSize) {
            // RawSMBIOSData header is 8 bytes: Used20CallingMethod(1), Major(1), Minor(1), DmiRev(1), Length(4)
            const uint8_t* p = smbiosBuf.data() + 8;
            const uint8_t* end = smbiosBuf.data() + smbiosSize;

            while (p + 4 <= end) {
                uint8_t type = p[0];
                uint8_t len  = p[1];
                if (len < 4 || p + len > end) break;

                if (type == 1 && len >= 0x18) {
                    // SMBIOS Type 1: System Information (16-byte Hardware Motherboard UUID at +0x08)
                    hwSeed.insert(hwSeed.end(), p + 8, p + 24);
                    char ubuf[40];
                    sprintf_s(ubuf, "%02X%02X%02X%02X-%02X%02X", p[8], p[9], p[10], p[11], p[12], p[13]);
                    sysUuidHex = ubuf;
                } else if (type == 2 && len >= 8) {
                    // SMBIOS Type 2: BaseBoard (Physical Motherboard) Information
                    moboVendor  = GetSmbiosString(p, p[4], end);
                    moboProduct = GetSmbiosString(p, p[5], end);
                    moboSerial  = GetSmbiosString(p, p[7], end);
                }

                // Advance past formatted section + double-null-terminated string table
                const uint8_t* strPtr = p + len;
                while (strPtr + 1 < end && !(strPtr[0] == 0 && strPtr[1] == 0)) {
                    strPtr++;
                }
                p = strPtr + 2;
            }
        }
    }

    // 2. Also include persistent OS MachineGuid as fallback if SMBIOS is stripped
    wchar_t guidBuf[128] = {};
    DWORD guidSz = sizeof(guidBuf);
    RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography", L"MachineGuid", RRF_RT_REG_SZ, nullptr, guidBuf, &guidSz);
    std::string guidUtf8 = WideToUtf8(guidBuf);

    std::string combinedMobo = moboVendor + "|" + moboProduct + "|" + moboSerial + "|" + sysUuidHex + "|" + guidUtf8;
    hwSeed.insert(hwSeed.end(), combinedMobo.begin(), combinedMobo.end());

    if (!moboVendor.empty() || !moboProduct.empty()) {
        std::string label = moboVendor + " " + moboProduct;
        gMotherboardName = Utf8ToWide(label);
    }

    uint32_t h1 = Fnv1aHash(hwSeed.data(), hwSeed.size(), 0x811C9DC5u);
    uint32_t h2 = Fnv1aHash(hwSeed.data(), hwSeed.size(), h1 ^ 0x5A5A5A5Au);

    wchar_t out[64];
    swprintf_s(out, L"%04X-%04X-%04X-%04X",
               (h1 >> 16) & 0xFFFF, h1 & 0xFFFF,
               (h2 >> 16) & 0xFFFF, h2 & 0xFFFF);
    return out;
}

// ---------------- WinHTTP Client Helpers ----------------
static bool HttpRequest(const wchar_t* method, const std::wstring& path, const std::string& postBody, std::string* outResp)
{
    HINTERNET hSession = WinHttpOpen(L"MARSLoader/2.0", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, 3500, 3500, 5000, 5000);

    HINTERNET hConnect = WinHttpConnect(hSession, gServerHost.c_str(), (INTERNET_PORT)gServerPort, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD reqFlags = gServerHttps ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = WinHttpOpenRequest(hConnect, method, path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, reqFlags);
    if (!hReq) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    const wchar_t* hdrs = L"Content-Type: application/json\r\n";
    BOOL sent = WinHttpSendRequest(hReq, hdrs, (DWORD)-1L,
                                   postBody.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)postBody.data(),
                                   (DWORD)postBody.size(), (DWORD)postBody.size(), 0);
    if (!sent || !WinHttpReceiveResponse(hReq, nullptr)) {
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    std::string result;
    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
        std::vector<char> buf(avail);
        DWORD read = 0;
        if (WinHttpReadData(hReq, buf.data(), avail, &read) && read > 0) {
            result.append(buf.data(), read);
        }
    }

    if (outResp) *outResp = std::move(result);
    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return true;
}

static std::wstring JsonGetString(const std::string& json, const std::string& key)
{
    std::string pat = "\"" + key + "\":";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return L"";
    pos += pat.size();
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) pos++;
    if (pos >= json.size() || json[pos] != '"') return L"";
    pos++;
    std::string val;
    while (pos < json.size() && json[pos] != '"') {
        if (json[pos] == '\\' && pos + 1 < json.size()) pos++;
        val.push_back(json[pos++]);
    }
    return Utf8ToWide(val);
}

static bool JsonGetBool(const std::string& json, const std::string& key)
{
    std::string pat = "\"" + key + "\":";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return false;
    pos += pat.size();
    while (pos < json.size() && json[pos] == ' ') pos++;
    return (json.compare(pos, 4, "true") == 0);
}

static unsigned long long JsonGetUInt64(const std::string& json, const std::string& key)
{
    std::string pat = "\"" + key + "\":";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return 0;
    pos += pat.size();
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) pos++;
    unsigned long long val = 0;
    while (pos < json.size() && json[pos] >= '0' && json[pos] <= '9') {
        val = val * 10ULL + (unsigned long long)(json[pos] - '0');
        pos++;
    }
    return val;
}

static bool HttpDownloadFile(const std::wstring& path, const std::wstring& destPath, unsigned long long expectedSize, const std::wstring& subBase)
{
    HINTERNET hSession = WinHttpOpen(L"MARSLoader/2.0", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, 5000, 5000, 15000, 15000);

    HINTERNET hConnect = WinHttpConnect(hSession, gServerHost.c_str(), (INTERNET_PORT)gServerPort, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD reqFlags = gServerHttps ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = WinHttpOpenRequest(hConnect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, reqFlags);
    if (!hReq) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    BOOL sent = WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (!sent || !WinHttpReceiveResponse(hReq, nullptr)) {
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    DWORD statusCode = 0;
    DWORD scSize = sizeof(statusCode);
    if (!WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &scSize, WINHTTP_NO_HEADER_INDEX) ||
        statusCode != 200) {
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    unsigned long long totalBytes = expectedSize;
    wchar_t clBuf[64]{};
    DWORD clSize = sizeof(clBuf);
    if (WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, clBuf, &clSize, WINHTTP_NO_HEADER_INDEX)) {
        unsigned long long hdrLen = _wcstoui64(clBuf, nullptr, 10);
        if (hdrLen > 0) totalBytes = hdrLen;
    }

    HANDLE hOut = CreateFileW(destPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hOut == INVALID_HANDLE_VALUE) {
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    unsigned long long downloaded = 0;
    int lastPct = -1;
    bool writeOk = true;
    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
        std::vector<char> buf(avail);
        DWORD read = 0;
        if (!WinHttpReadData(hReq, buf.data(), avail, &read)) {
            writeOk = false;
            break;
        }
        if (read == 0) break;
        DWORD written = 0;
        if (!WriteFile(hOut, buf.data(), read, &written, nullptr) || written != read) {
            writeOk = false;
            break;
        }
        downloaded += written;
        if (totalBytes > 0) {
            int pct = (int)std::min<unsigned long long>(99ULL, (downloaded * 100ULL) / totalBytes);
            if (pct != lastPct) {
                lastPct = pct;
                float prog = std::min(0.99f, (float)downloaded / (float)totalBytes);
                SetLoadingStatus(L"Updating MARS Loader...", subBase + L" (" + std::to_wstring(pct) + L"%)", prog);
                if (gMainHwnd) InvalidateRect(gMainHwnd, nullptr, FALSE);
            }
        }
    }

    CloseHandle(hOut);
    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return writeOk && downloaded > 65536;
}

static bool IsValidExecutableFile(const std::wstring& path)
{
    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    bool ok = GetFileSizeEx(hFile, &sz) && sz.QuadPart > 65536;
    char hdr[2]{};
    DWORD rd = 0;
    if (ok) {
        ok = ReadFile(hFile, hdr, 2, &rd, nullptr) && rd == 2 && hdr[0] == 'M' && hdr[1] == 'Z';
    }
    CloseHandle(hFile);
    return ok;
}

static bool LaunchProcessWithFallback(const std::wstring& exePath, const std::wstring& args)
{
    std::wstring cmd = L"\"" + exePath + L"\" " + args;
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    STARTUPINFOW si{};
    PROCESS_INFORMATION pi{};
    si.cb = sizeof(si);
    if (CreateProcessW(exePath.c_str(), buf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return true;
    }
    if (GetLastError() == ERROR_ELEVATION_REQUIRED) {
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.lpVerb = L"runas";
        sei.lpFile = exePath.c_str();
        sei.lpParameters = args.c_str();
        sei.nShow = SW_SHOWNORMAL;
        return ShellExecuteExW(&sei) != FALSE;
    }
    return false;
}

static void ParseProductsFromJson(const std::string& json)
{
    gProducts.clear();
    size_t arrPos = json.find("\"products\":");
    if (arrPos == std::string::npos) return;
    size_t lb = json.find('[', arrPos);
    size_t rb = json.find(']', lb);
    if (lb == std::string::npos || rb == std::string::npos || rb <= lb) return;

    std::string arr = json.substr(lb + 1, rb - lb - 1);
    size_t cur = 0;
    while (true) {
        size_t ob = arr.find('{', cur);
        size_t cb = arr.find('}', ob);
        if (ob == std::string::npos || cb == std::string::npos) break;
        std::string item = arr.substr(ob, cb - ob + 1);

        ProductInfo p;
        p.id        = JsonGetString(item, "id");
        p.name      = JsonGetString(item, "name");
        p.process   = JsonGetString(item, "process");
        p.remaining = JsonGetString(item, "remaining");
        p.status    = JsonGetString(item, "status");
        if (!p.name.empty()) gProducts.push_back(p);
        cur = cb + 1;
    }
    if (gSelectedProd >= (int)gProducts.size()) gSelectedProd = 0;
}

static volatile LONG gServerState = 0; // 0 = Checking/Starting, 1 = Online, 2 = Offline
static volatile LONG gServerCheckBusy = 0;

static bool TryLaunchPythonServer(const std::wstring& cmdLine)
{
    STARTUPINFOW si{};
    PROCESS_INFORMATION pi{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(0);
    if (CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, GetOwnDir().c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return true;
    }
    return false;
}

static std::wstring ResolveLocalServerScript()
{
    std::wstring serverSub = GetOwnDir() + L"\\server\\mars_server.py";
    if (FileExists(serverSub)) return serverSub;
    std::wstring legacyRoot = GetOwnDir() + L"\\mars_server.py";
    if (FileExists(legacyRoot)) return legacyRoot;
    return L"";
}

static bool FetchRemoteTunnelHost(std::wstring* outHost)
{
    if (!outHost) return false;
    HINTERNET hSession = WinHttpOpen(L"MARSLoader/2.0", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, 3500, 3500, 4000, 4000);

    HINTERNET hConnect = WinHttpConnect(hSession, kGistHost, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return false;
    }

    std::wstring path = std::wstring(kGistRawPath) + L"?t=" + std::to_wstring(GetTickCount64());
    HINTERNET hReq = WinHttpOpenRequest(hConnect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hReq) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    BOOL sent = WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (!sent || !WinHttpReceiveResponse(hReq, nullptr)) {
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return false;
    }

    std::string raw;
    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
        std::vector<char> buf(avail);
        DWORD read = 0;
        if (WinHttpReadData(hReq, buf.data(), avail, &read) && read > 0) {
            raw.append(buf.data(), read);
        }
    }
    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);

    // Trim whitespace and optional https:// prefix
    while (!raw.empty() && (raw.back() == '\n' || raw.back() == '\r' || raw.back() == ' ' || raw.back() == '\t' || raw.back() == '/'))
        raw.pop_back();
    while (!raw.empty() && (raw.front() == ' ' || raw.front() == '\t' || raw.front() == '\r' || raw.front() == '\n'))
        raw.erase(raw.begin());
    if (raw.rfind("https://", 0) == 0) raw = raw.substr(8);
    if (raw.rfind("http://", 0) == 0)  raw = raw.substr(7);

    if (raw.empty() || raw.find(' ') != std::string::npos || raw.find('<') != std::string::npos || raw == "pending")
        return false;

    *outHost = Utf8ToWide(raw);
    return !outHost->empty();
}

static void ProcessStatusResponse(const std::string& resp)
{
    InterlockedExchange(&gServerState, 1);
    std::wstring ver = JsonGetString(resp, "loader_version");
    std::wstring sha = JsonGetString(resp, "loader_sha256");
    unsigned long long sz = JsonGetUInt64(resp, "loader_size");
    {
        std::lock_guard<std::mutex> lk(gLoadingMu);
        if (!ver.empty()) gRemoteLoaderVer = ver;
        if (!sha.empty()) gRemoteLoaderSha = sha;
        if (sz > 0)       gRemoteLoaderSize = sz;
    }
    if (JsonGetBool(resp, "banned")) {
        gScreen    = ScreenMode::Banned;
        gBanReason = JsonGetString(resp, "message");
    }
}

static bool EnsureServerRunning()
{
    std::string resp;
    gServerHost  = L"127.0.0.1";
    gServerPort  = kDefaultServerPort;
    gServerHttps = false;
    if (HttpRequest(L"GET", L"/api/status?hwid=" + gMachineHwid, "", &resp) && JsonGetBool(resp, "mars_server")) {
        ProcessStatusResponse(resp);
        return true;
    }

    // Try live Cloudflare HTTPS tunnel fetched from GitHub Gist (for friends' PCs)
    std::wstring liveHost;
    if (FetchRemoteTunnelHost(&liveHost)) {
        gServerHost  = liveHost;
        gServerPort  = kRemoteTunnelPort;
        gServerHttps = true;
        resp.clear();
        if (HttpRequest(L"GET", L"/api/status?hwid=" + gMachineHwid, "", &resp) && JsonGetBool(resp, "mars_server")) {
            ProcessStatusResponse(resp);
            return true;
        }
    }

    // Fallback: try last baked Cloudflare HTTPS tunnel
    gServerHost  = kRemoteTunnelHost;
    gServerPort  = kRemoteTunnelPort;
    gServerHttps = true;
    resp.clear();
    if (HttpRequest(L"GET", L"/api/status?hwid=" + gMachineHwid, "", &resp) && JsonGetBool(resp, "mars_server")) {
        ProcessStatusResponse(resp);
        return true;
    }

    InterlockedExchange(&gServerState, 0);

    // Auto-start mars_server.py on port 17880 if present in our folder
    std::wstring pyScript = ResolveLocalServerScript();
    if (!pyScript.empty()) {
        SetLoadingStatus(L"Starting Server...", L"Launching local MARS licensing server...", -1.0f);
        if (gMainHwnd) InvalidateRect(gMainHwnd, nullptr, FALSE);
        gServerHost  = L"127.0.0.1";
        gServerPort  = kDefaultServerPort;
        gServerHttps = false;
        bool started = TryLaunchPythonServer(L"python -B \"" + pyScript + L"\"");
        if (!started) {
            started = TryLaunchPythonServer(L"py -3 -B \"" + pyScript + L"\"");
        }
        if (started) {
            for (int retry = 0; retry < 16; retry++) {
                Sleep(250);
                if (HttpRequest(L"GET", L"/api/status?hwid=" + gMachineHwid, "", &resp) && JsonGetBool(resp, "mars_server")) {
                    ProcessStatusResponse(resp);
                    return true;
                }
            }
        }
    }
    InterlockedExchange(&gServerState, 2);
    return false;
}

static const UINT WM_MARS_AUTOLOGIN = WM_APP + 101;
static bool gAutoLoginAttempted = false;

static std::wstring GetSessionFilePath()
{
    return GetLocalMarsDir() + L"\\session.dat";
}

static unsigned long long GetUnixNowSec()
{
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER ui{};
    ui.LowPart = ft.dwLowDateTime;
    ui.HighPart = ft.dwHighDateTime;
    return (ui.QuadPart - 116444736000000000ULL) / 10000000ULL;
}

static std::string XorWithHwid(const std::string& data)
{
    std::string key = WideToUtf8(gMachineHwid);
    if (key.empty()) key = "MARS_KEY";
    std::string out = data;
    for (size_t i = 0; i < out.size(); i++) {
        out[i] ^= key[i % key.size()] ^ (char)(0x5A + (i & 0x1F));
    }
    return out;
}

static void SaveRememberedSession(const std::wstring& user, const std::wstring& pass)
{
    std::string plain = std::to_string(GetUnixNowSec()) + "\n" + WideToUtf8(user) + "\n" + WideToUtf8(pass);
    std::string enc = XorWithHwid(plain);
    HANDLE hFile = CreateFileW(GetSessionFilePath().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile != INVALID_HANDLE_VALUE) {
        DWORD w = 0;
        WriteFile(hFile, enc.data(), (DWORD)enc.size(), &w, nullptr);
        CloseHandle(hFile);
    }
}

static void ClearRememberedSession()
{
    DeleteFileW(GetSessionFilePath().c_str());
}

static bool TryLoadRememberedSession(std::wstring* outUser, std::wstring* outPass, bool* outExpired)
{
    if (outExpired) *outExpired = false;
    HANDLE hFile = CreateFileW(GetSessionFilePath().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;
    DWORD sz = GetFileSize(hFile, nullptr);
    if (sz == 0 || sz > 4096) { CloseHandle(hFile); return false; }
    std::string enc(sz, '\0');
    DWORD rd = 0;
    BOOL ok = ReadFile(hFile, &enc[0], sz, &rd, nullptr);
    CloseHandle(hFile);
    if (!ok || rd == 0) return false;
    enc.resize(rd);

    std::string plain = XorWithHwid(enc);
    size_t p1 = plain.find('\n');
    size_t p2 = (p1 == std::string::npos) ? std::string::npos : plain.find('\n', p1 + 1);
    if (p1 == std::string::npos || p2 == std::string::npos) return false;

    unsigned long long savedTs = 0;
    try { savedTs = std::stoull(plain.substr(0, p1)); } catch (...) { return false; }
    unsigned long long nowTs = GetUnixNowSec();
    const unsigned long long kSevenDays = 7ULL * 24ULL * 3600ULL;
    if (nowTs > savedTs && (nowTs - savedTs) >= kSevenDays) {
        if (outExpired) *outExpired = true;
        return false;
    }

    std::string u = plain.substr(p1 + 1, p2 - p1 - 1);
    std::string p = plain.substr(p2 + 1);
    if (u.empty() || p.empty()) return false;
    *outUser = std::wstring(u.begin(), u.end());
    *outPass = std::wstring(p.begin(), p.end());
    return true;
}

static bool TrySelfUpdateFromServer()
{
    if (gIsHostDir) return false;

    std::wstring remoteVer, remoteSha;
    unsigned long long remoteSize = 0;
    {
        std::lock_guard<std::mutex> lk(gLoadingMu);
        remoteVer  = gRemoteLoaderVer;
        remoteSha  = gRemoteLoaderSha;
        remoteSize = gRemoteLoaderSize;
    }
    if (remoteSha.size() != 64 || remoteSize <= 65536) return false;

    std::wstring ownExe = GetOwnExePath();
    std::wstring localSha = ComputeFileSha256Hex(ownExe);
    if (localSha.empty() || _wcsicmp(localSha.c_str(), remoteSha.c_str()) == 0) {
        return false;
    }

    std::wstring curVer = kLoaderVersion;
    std::wstring subBase;
    if (!remoteVer.empty() && _wcsicmp(remoteVer.c_str(), curVer.c_str()) != 0) {
        subBase = L"Updating from v" + curVer + L" to v" + remoteVer;
    } else {
        subBase = L"Updating v" + curVer + L" to latest build";
    }

    gScreen = ScreenMode::Loading;
    SetLoadingStatus(L"Updating MARS Loader...", subBase + L"...", 0.0f);
    if (gMainHwnd) InvalidateRect(gMainHwnd, nullptr, FALSE);

    std::wstring updateExe = GetLocalMarsDir() + L"\\MARSLoader_update.exe";
    DeleteFileW(updateExe.c_str());

    std::wstring dlPath = L"/api/loader/download?hwid=" + gMachineHwid + L"&cur=" + curVer;
    bool dlOk = HttpDownloadFile(dlPath, updateExe, remoteSize, subBase);
    if (dlOk && IsValidExecutableFile(updateExe)) {
        std::wstring dlSha = ComputeFileSha256Hex(updateExe);
        if (!dlSha.empty() && _wcsicmp(dlSha.c_str(), remoteSha.c_str()) == 0) {
            std::wstring targetVer = remoteVer.empty() ? curVer : remoteVer;
            SetLoadingStatus(L"Installing Update...", L"Relaunching MARS Loader v" + targetVer + L"...", 1.0f);
            if (gMainHwnd) InvalidateRect(gMainHwnd, nullptr, FALSE);
            Sleep(350);

            std::wstring finishArgs = L"--finish-update " + std::to_wstring(GetCurrentProcessId()) + L" \"" + ownExe + L"\"";
            if (LaunchProcessWithFallback(updateExe, finishArgs)) {
                if (gMainHwnd) PostMessageW(gMainHwnd, WM_CLOSE, 0, 0);
                return true;
            }
        }
    }

    DeleteFileW(updateExe.c_str());
    InterlockedExchange(&gServerState, 2);
    SetLoadingStatus(L"Update Failed", L"Could not install update — click Retry or Open Login.", -1.0f);
    if (gMainHwnd) InvalidateRect(gMainHwnd, nullptr, FALSE);
    return true;
}

static void SetOfflineLoadingStatus(bool manualRetry)
{
    SetLoadingStatus(
        L"Server Offline",
        gIsHostDir
            ? L"Waiting for MARSServer — start the server or click Retry."
            : (manualRetry
                ? L"Unable to reach MARS server — click Retry to check again."
                : L"Server is offline — retrying automatically..."),
        -1.0f);
}

static void HandleConnectedStartup()
{
    if (gAutoLoginAttempted) return;
    if (gScreen != ScreenMode::Loading && gScreen != ScreenMode::Auth) return;

    if (TrySelfUpdateFromServer()) return;

    gAutoLoginAttempted = true;
    std::wstring u, p;
    bool expired = false;
    if (TryLoadRememberedSession(&u, &p, &expired)) {
        gUsernameInput = u;
        gPasswordInput = p;
        SetLoadingStatus(L"Signing In...", L"Verifying saved session...", -1.0f);
        if (gMainHwnd) PostMessageW(gMainHwnd, WM_MARS_AUTOLOGIN, 0, 0);
    } else {
        if (expired) {
            gAuthStatus = L"Weekly verification check — please sign in again.";
            gAuthStatusError = false;
        }
        if (gScreen == ScreenMode::Loading) gScreen = ScreenMode::Auth;
    }
}

static DWORD WINAPI ServerRetryThread(LPVOID)
{
    if (InterlockedCompareExchange(&gServerCheckBusy, 1, 0) != 0) return 0;
    if (gScreen == ScreenMode::Loading) {
        SetLoadingStatus(L"Connecting to Server...", L"Establishing secure connection...", -1.0f);
        if (gMainHwnd) InvalidateRect(gMainHwnd, nullptr, FALSE);
    }
    bool up = EnsureServerRunning();
    if (up) {
        HandleConnectedStartup();
    } else if (gScreen == ScreenMode::Loading) {
        SetOfflineLoadingStatus(true);
    }
    if (gMainHwnd) InvalidateRect(gMainHwnd, nullptr, FALSE);
    InterlockedExchange(&gServerCheckBusy, 0);
    return 0;
}

static DWORD WINAPI ServerMonitorThread(LPVOID)
{
    if (InterlockedCompareExchange(&gServerCheckBusy, 1, 0) == 0) {
        SetLoadingStatus(L"Connecting to Server...", L"Establishing secure connection...", -1.0f);
        bool up = EnsureServerRunning();
        if (up) {
            HandleConnectedStartup();
        } else if (gScreen == ScreenMode::Loading) {
            SetOfflineLoadingStatus(false);
        }
        if (gMainHwnd) InvalidateRect(gMainHwnd, nullptr, FALSE);
        InterlockedExchange(&gServerCheckBusy, 0);
    }

    while (gMainHwnd && IsWindow(gMainHwnd)) {
        Sleep(4000);
        if (!gMainHwnd || !IsWindow(gMainHwnd)) break;
        if (InterlockedCompareExchange(&gServerCheckBusy, 1, 0) != 0) continue;
        bool up = false;
        if (gScreen == ScreenMode::Loading) {
            up = EnsureServerRunning();
        } else {
            std::string resp;
            up = (HttpRequest(L"GET", L"/api/status?hwid=" + gMachineHwid, "", &resp) && JsonGetBool(resp, "mars_server"));
            if (up) {
                ProcessStatusResponse(resp);
            } else {
                InterlockedExchange(&gServerState, 2);
            }
        }
        if (up) {
            HandleConnectedStartup();
        } else if (gScreen == ScreenMode::Loading) {
            SetOfflineLoadingStatus(false);
        }
        if (gMainHwnd) InvalidateRect(gMainHwnd, nullptr, FALSE);
        InterlockedExchange(&gServerCheckBusy, 0);
    }
    return 0;
}

// ============================================================================
// ANTI-DEBUG / ANTI-REVERSE-ENGINEERING WATCHDOG THREAD
// ============================================================================
static void TriggerSecurityBan(const std::wstring& reason)
{
    gBanReason = reason;
    gScreen    = ScreenMode::Banned;

    std::string body = "{\"username\":\"" + WideToUtf8(gLoggedUser) +
                       "\",\"hwid\":\"" + WideToUtf8(gMachineHwid) +
                       "\",\"reason\":\"" + WideToUtf8(reason) + "\"}";
    std::string resp;
    HttpRequest(L"POST", L"/api/ban_report", body, &resp);

    if (gMainHwnd) {
        InvalidateRect(gMainHwnd, nullptr, FALSE);
    }
}

static bool CheckHardwareBreakpoints()
{
    CONTEXT ctx{};
    ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    if (GetThreadContext(GetCurrentThread(), &ctx)) {
        if (ctx.Dr0 != 0 || ctx.Dr1 != 0 || ctx.Dr2 != 0 || ctx.Dr3 != 0) {
            return true;
        }
    }
    return false;
}

static std::wstring ScanBlacklistedProcesses()
{
    static const wchar_t* kBlockedExes[] = {
        L"ida.exe", L"ida64.exe", L"idag.exe", L"idag64.exe", L"idaw.exe",
        L"x64dbg.exe", L"x32dbg.exe", L"ollydbg.exe", L"windbg.exe",
        L"cheatengine-x86_64.exe", L"cheatengine-i386.exe", L"cheatengine.exe",
        L"ghidra.exe", L"dnspy.exe", L"binaryninja.exe",
        L"httpdebuggerui.exe", L"fiddler.exe"
    };

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return L"";

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    std::wstring caught;
    if (Process32FirstW(snap, &pe)) {
        do {
            for (const wchar_t* blk : kBlockedExes) {
                if (_wcsicmp(pe.szExeFile, blk) == 0) {
                    caught = std::wstring(L"Reverse-Engineering Tool Detected: ") + pe.szExeFile;
                    break;
                }
            }
            if (!caught.empty()) break;
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return caught;
}

static BOOL CALLBACK EnumWindowsCheckTitles(HWND hwnd, LPARAM lParam)
{
    if (!IsWindowVisible(hwnd)) return TRUE;
    wchar_t title[256] = {};
    if (GetWindowTextW(hwnd, title, 255) <= 0) return TRUE;

    static const wchar_t* kBlockedTitles[] = {
        L"IDA -", L"IDA Pro", L"x64dbg", L"x32dbg", L"Cheat Engine", L"OllyDbg", L"Ghidra"
    };
    for (const wchar_t* bt : kBlockedTitles) {
        if (wcsstr(title, bt) != nullptr) {
            auto* outStr = reinterpret_cast<std::wstring*>(lParam);
            *outStr = std::wstring(L"Debugger Window Detected: ") + bt;
            return FALSE;
        }
    }
    return TRUE;
}

static DWORD WINAPI SecurityWatchdogThread(LPVOID)
{
    while (true) {
        if (gScreen != ScreenMode::Banned) {
            BOOL remoteDbg = FALSE;
            CheckRemoteDebuggerPresent(GetCurrentProcess(), &remoteDbg);

            if (IsDebuggerPresent() || remoteDbg) {
                TriggerSecurityBan(L"Active Debugger Attached to MARSLoader.exe");
            } else if (CheckHardwareBreakpoints()) {
                TriggerSecurityBan(L"Hardware Debug Registers (DR0-DR3) Breakpoint Detected");
            } else {
                std::wstring procHit = ScanBlacklistedProcesses();
                if (!procHit.empty()) {
                    TriggerSecurityBan(procHit);
                } else {
                    std::wstring winHit;
                    EnumWindows(EnumWindowsCheckTitles, reinterpret_cast<LPARAM>(&winHit));
                    if (!winHit.empty()) {
                        TriggerSecurityBan(winHit);
                    }
                }
            }

            // Live Heartbeat Poll: Instant Ban / Account Delete / Subscription Sync while Loader is open!
            if (InterlockedCompareExchange(&gServerState, 0, 0) == 1 && gScreen != ScreenMode::Loading) {
                std::string hbResp;
                std::wstring hbUrl = L"/api/heartbeat?username=" + gLoggedUser + L"&hwid=" + gMachineHwid;
                if (HttpRequest(L"GET", hbUrl, "", &hbResp)) {
                    if (JsonGetBool(hbResp, "banned")) {
                        gBanReason = JsonGetString(hbResp, "message");
                        gScreen    = ScreenMode::Banned;
                        if (gMainHwnd) InvalidateRect(gMainHwnd, nullptr, FALSE);
                    } else if (gScreen == ScreenMode::Dashboard && JsonGetBool(hbResp, "deleted")) {
                        gLoggedUser.clear();
                        gProducts.clear();
                        gScreen          = ScreenMode::Auth;
                        gAuthStatus      = JsonGetString(hbResp, "message");
                        gAuthStatusError = true;
                        if (gMainHwnd) InvalidateRect(gMainHwnd, nullptr, FALSE);
                    } else if (gScreen == ScreenMode::Dashboard && JsonGetBool(hbResp, "ok")) {
                        size_t prevCount = gProducts.size();
                        ParseProductsFromJson(hbResp);
                        if (gProducts.size() != prevCount && gMainHwnd) {
                            InvalidateRect(gMainHwnd, nullptr, FALSE);
                        }
                    }
                }
            }
        }
        Sleep(1200);
    }
    return 0;
}

// ---------------- Game & Steam Process Helpers ----------------
static DWORD FindProcessPidByName(const wchar_t* exeName)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    DWORD foundPid = 0;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, exeName) == 0 && pe.cntThreads > 0) {
                foundPid = pe.th32ProcessID;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return foundPid;
}

static bool IsProcessRunningByName(const wchar_t* exeName)
{
    return FindProcessPidByName(exeName) != 0;
}

static std::wstring NormalizePathSlashes(std::wstring p)
{
    for (wchar_t& ch : p) {
        if (ch == L'/') ch = L'\\';
    }
    while (!p.empty() && p.back() == L'\\') p.pop_back();
    return p;
}

static bool ReadRegSz(HKEY root, const wchar_t* subKey, const wchar_t* valName, std::wstring& out)
{
    wchar_t buf[MAX_PATH] = {};
    DWORD sz = sizeof(buf);
    if (RegGetValueW(root, subKey, valName, RRF_RT_REG_SZ, nullptr, buf, &sz) == ERROR_SUCCESS && buf[0] != L'\0') {
        out = buf;
        return true;
    }
    return false;
}

static std::wstring FindSteamExePath()
{
    std::wstring val;
    if (ReadRegSz(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamExe", val)) {
        val = NormalizePathSlashes(val);
        if (FileExists(val)) return val;
    }
    if (ReadRegSz(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", val)) {
        std::wstring cand = NormalizePathSlashes(val) + L"\\steam.exe";
        if (FileExists(cand)) return cand;
    }
    if (ReadRegSz(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath", val)) {
        std::wstring cand = NormalizePathSlashes(val) + L"\\steam.exe";
        if (FileExists(cand)) return cand;
    }
    if (ReadRegSz(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath", val)) {
        std::wstring cand = NormalizePathSlashes(val) + L"\\steam.exe";
        if (FileExists(cand)) return cand;
    }

    static const wchar_t* kSteamFallbacks[] = {
        L"C:\\Program Files (x86)\\Steam\\steam.exe",
        L"C:\\Program Files\\Steam\\steam.exe",
        L"D:\\Steam\\steam.exe",
        L"E:\\Steam\\steam.exe",
    };
    for (const wchar_t* cand : kSteamFallbacks) {
        if (FileExists(cand)) return cand;
    }
    return L"";
}

static bool IsSteamReadyInBackground(DWORD elapsedMs)
{
    DWORD steamPid = FindProcessPidByName(L"steam.exe");
    if (steamPid == 0) return false;

    DWORD activePid = 0, activeUser = 0;
    DWORD sz1 = sizeof(activePid), sz2 = sizeof(activeUser);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam\\ActiveProcess", L"pid", RRF_RT_REG_DWORD, nullptr, &activePid, &sz1);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam\\ActiveProcess", L"ActiveUser", RRF_RT_REG_DWORD, nullptr, &activeUser, &sz2);

    if (activePid == steamPid && activeUser != 0) return true;
    if (activePid == steamPid && elapsedMs >= 3000) return true;
    if (FindProcessPidByName(L"steamwebhelper.exe") != 0 && elapsedMs >= 5000) return true;
    return false;
}

static bool EnsureSteamRunningForProduct(HWND hwnd, const std::wstring& prodName, bool* outLaunchedNow)
{
    if (outLaunchedNow) *outLaunchedNow = false;
    if (FindProcessPidByName(L"steam.exe") != 0) {
        AddActivity(L"Steam is already running.", true);
        return true;
    }

    std::wstring steamPath = FindSteamExePath();
    if (steamPath.empty()) {
        AddActivity(prodName + L" requires Steam, but steam.exe was not found.", false);
        return false;
    }

    std::wstring steamDir;
    size_t slash = steamPath.find_last_of(L'\\');
    if (slash != std::wstring::npos) steamDir = steamPath.substr(0, slash);

    HINSTANCE res = ShellExecuteW(
        hwnd,
        L"open",
        steamPath.c_str(),
        L"-silent",
        steamDir.empty() ? nullptr : steamDir.c_str(),
        SW_SHOWMINNOACTIVE);
    if ((INT_PTR)res > 32) {
        AddActivity(prodName + L" requires Steam — auto-launching Steam in background...", true);
        if (outLaunchedNow) *outLaunchedNow = true;
        return true;
    }

    AddActivity(L"Failed to auto-launch Steam — please open Steam manually.", false);
    return false;
}

static void GetSidebarCardLayout(size_t count, bool redeemOpen, float& outStartY, float& outStepY, float& outCardH)
{
    outStartY = 194.0f;
    if (count == 0) {
        outStepY = 72.0f;
        outCardH = 64.0f;
        return;
    }
    if (!redeemOpen && count <= 4) {
        outStepY = 72.0f;
        outCardH = 64.0f;
        return;
    }
    float availH = (redeemOpen ? 410.0f : 546.0f) - outStartY;
    float step = (float)(int)(availH / (float)count);
    if (step > 72.0f) step = 72.0f;
    if (step < 24.0f) step = 24.0f;
    float gap = (step >= 56.0f) ? 8.0f : (step >= 36.0f ? 4.0f : 3.0f);
    outStepY = step;
    outCardH = (std::max)(21.0f, step - gap);
}

static void EnableDebugPrivilege()
{
    HANDLE hTok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hTok)) return;
    TOKEN_PRIVILEGES tp{};
    if (LookupPrivilegeValueW(nullptr, L"SeDebugPrivilege", &tp.Privileges[0].Luid)) {
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        AdjustTokenPrivileges(hTok, FALSE, &tp, sizeof(tp), nullptr, nullptr);
    }
    CloseHandle(hTok);
}

static DWORD FindRunningGamePid(const std::wstring& prodId, std::wstring* outFullPath)
{
    DWORD foundPid = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            bool match = false;
            if (prodId == L"REPO") {
                match = (_wcsicmp(pe.szExeFile, L"REPO.exe") == 0);
            } else if (prodId == L"BTD6") {
                match = (_wcsicmp(pe.szExeFile, L"BloonsTD6.exe") == 0);
            } else if (prodId == L"MISIDE" || prodId == L"MSD") {
                match = (_wcsicmp(pe.szExeFile, L"MiSideFull.exe") == 0 ||
                         _wcsicmp(pe.szExeFile, L"MiSide.exe") == 0);
            } else if (prodId == L"HASTE") {
                match = (_wcsicmp(pe.szExeFile, L"Haste.exe") == 0);
            } else if (prodId == L"ALIEN" || prodId == L"ALIENISO") {
                match = (_wcsicmp(pe.szExeFile, L"AI.exe") == 0);
            } else {
                match = (_wcsicmp(pe.szExeFile, L"ReadyOrNotSteam-Win64-Shipping.exe") == 0 ||
                         _wcsicmp(pe.szExeFile, L"ReadyOrNot-Win64-Shipping.exe") == 0);
            }
            if (match) {
                // Skip dead/terminating 0-thread zombie processes left open in Windows's process table
                if (pe.cntThreads == 0) continue;

                HANDLE hProc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ, FALSE, pe.th32ProcessID);
                if (!hProc) continue;

                DWORD exitCode = 0;
                bool isAlive = (GetExitCodeProcess(hProc, &exitCode) && exitCode == STILL_ACTIVE);
                if (isAlive) {
                    foundPid = pe.th32ProcessID;
                    if (outFullPath) {
                        wchar_t pathBuf[MAX_PATH] = {};
                        DWORD sz = MAX_PATH;
                        if (QueryFullProcessImageNameW(hProc, 0, pathBuf, &sz)) {
                            *outFullPath = pathBuf;
                        }
                    }
                }
                CloseHandle(hProc);
                if (foundPid) break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return foundPid;
}

static std::wstring AutoFindGameExeOnDisk()
{
    static const wchar_t* kRelPaths[] = {
        L"Games\\Ready or Not\\ReadyOrNot\\Binaries\\Win64\\ReadyOrNotSteam-Win64-Shipping.exe",
        L"Program Files (x86)\\Steam\\steamapps\\common\\Ready Or Not\\ReadyOrNot\\Binaries\\Win64\\ReadyOrNotSteam-Win64-Shipping.exe",
        L"SteamLibrary\\steamapps\\common\\Ready Or Not\\ReadyOrNot\\Binaries\\Win64\\ReadyOrNotSteam-Win64-Shipping.exe",
    };
    DWORD drives = GetLogicalDrives();
    for (int d = 0; d < 26; d++) {
        if (!(drives & (1 << d))) continue;
        wchar_t root[4] = { (wchar_t)(L'A' + d), L':', L'\\', 0 };
        for (const wchar_t* rel : kRelPaths) {
            std::wstring candidate = std::wstring(root) + rel;
            if (FileExists(candidate)) return candidate;
        }
    }
    return L"";
}

static bool ReadPeFingerprint(const std::wstring& exePath, DWORD* outStamp, DWORD* outSize)
{
    HANDLE hFile = CreateFileW(exePath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;
    BYTE buf[4096] = {};
    DWORD bytesRead = 0;
    bool ok = ReadFile(hFile, buf, sizeof(buf), &bytesRead, nullptr) && bytesRead >= 0x400;
    CloseHandle(hFile);
    if (!ok) return false;

    auto* dos = reinterpret_cast<PIMAGE_DOS_HEADER>(buf);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto* nt = reinterpret_cast<PIMAGE_NT_HEADERS64>(buf + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

    *outStamp = nt->FileHeader.TimeDateStamp;
    *outSize  = nt->OptionalHeader.SizeOfImage;
    return true;
}

static bool IsModuleLoadedInProcess(DWORD pid, const wchar_t* dllName)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    bool found = false;
    if (Module32FirstW(snap, &me)) {
        do {
            if (_wcsicmp(me.szModule, dllName) == 0) {
                found = true;
                break;
            }
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    return found;
}

static void WriteLoaderLog(const char* fmt, ...);

static bool WriteEmbeddedFile(const std::wstring& path, const unsigned char* bytes, size_t sz)
{
    if (!bytes || sz == 0) return false;
    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(hFile, bytes, (DWORD)sz, &written, nullptr);
    CloseHandle(hFile);
    return ok && written == (DWORD)sz;
}

static bool FileMatchesBytes(const std::wstring& path, const unsigned char* bytes, size_t sz)
{
    if (!bytes || sz == 0) return false;
    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER fsz = {};
    if (!GetFileSizeEx(hFile, &fsz) || fsz.QuadPart < 0 || (ULONGLONG)fsz.QuadPart != (ULONGLONG)sz) {
        CloseHandle(hFile);
        return false;
    }

    unsigned char buf[16384];
    size_t offset = 0;
    while (offset < sz) {
        DWORD toRead = (DWORD)((sz - offset > sizeof(buf)) ? sizeof(buf) : (sz - offset));
        DWORD nRead = 0;
        if (!ReadFile(hFile, buf, toRead, &nRead, nullptr) || nRead == 0) {
            CloseHandle(hFile);
            return false;
        }
        for (DWORD i = 0; i < nRead; ++i) {
            if (buf[i] != bytes[offset + i]) {
                CloseHandle(hFile);
                return false;
            }
        }
        offset += nRead;
    }

    CloseHandle(hFile);
    return true;
}

static std::wstring ComputeFnv1aHex(const unsigned char* bytes, size_t sz)
{
    DWORD h = 2166136261u;
    for (size_t i = 0; i < sz; ++i) {
        h ^= (DWORD)bytes[i];
        h *= 16777619u;
    }
    static const wchar_t kHex[] = L"0123456789ABCDEF";
    wchar_t out[9] = {};
    for (int i = 7; i >= 0; --i) {
        out[i] = kHex[h & 0xFu];
        h >>= 4;
    }
    return std::wstring(out);
}

static void CleanupStaleTempVariants(const std::wstring& tmpDir, const std::wstring& baseName, const std::wstring& keepName)
{
    std::wstring pattern = tmpDir + baseName + L"_*.dll";
    WIN32_FIND_DATAW fd = {};
    HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) return;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 && keepName != fd.cFileName) {
            DeleteFileW((tmpDir + fd.cFileName).c_str());
        }
    } while (FindNextFileW(hFind, &fd));
    FindClose(hFind);
}

static std::wstring WritePayloadSmart(const std::wstring& tmpDir, const std::wstring& baseName, const unsigned char* bytes, size_t sz, std::wstring* outModName)
{
    std::wstring primaryName = baseName + L".dll";
    std::wstring primaryPath = tmpDir + primaryName;

    bool wrotePrimary = WriteEmbeddedFile(primaryPath, bytes, sz);
    DWORD writeErr = wrotePrimary ? 0 : GetLastError();
    if (wrotePrimary || FileMatchesBytes(primaryPath, bytes, sz)) {
        CleanupStaleTempVariants(tmpDir, baseName, primaryName);
        if (outModName) *outModName = primaryName;
        return primaryPath;
    }

    std::string primaryA;
    for (wchar_t ch : primaryName) primaryA.push_back((char)(ch & 0x7F));
    std::wstring hash = ComputeFnv1aHex(bytes, sz);

    for (int suffix = 0; suffix <= 16; ++suffix) {
        std::wstring candName = (suffix == 0)
            ? (baseName + L"_" + hash + L".dll")
            : (baseName + L"_" + hash + L"_" + std::to_wstring(suffix) + L".dll");
        std::wstring candPath = tmpDir + candName;
        if (WriteEmbeddedFile(candPath, bytes, sz) || FileMatchesBytes(candPath, bytes, sz)) {
            CleanupStaleTempVariants(tmpDir, baseName, candName);
            std::string candA;
            for (wchar_t ch : candName) candA.push_back((char)(ch & 0x7F));
            WriteLoaderLog("[Payload] %s locked with stale bytes (err=%lu); using %s", primaryA.c_str(), writeErr, candA.c_str());
            if (outModName) *outModName = candName;
            return candPath;
        }
    }

    WriteLoaderLog("[Payload] ERROR: failed to write %s (err=%lu) and hashed fallbacks", primaryA.c_str(), writeErr);
    if (outModName) *outModName = primaryName;
    return primaryPath;
}

static std::wstring FetchAndPrepareNativePayload(const std::wstring& tmpDir, const std::wstring& apiProduct, const std::wstring& modBase, std::wstring* outModName, const unsigned char* fallbackBytes, size_t fallbackSz)
{
    std::string serverBytes;
    std::wstring url = L"/api/payload?username=" + gLoggedUser + L"&hwid=" + gMachineHwid + L"&product=" + apiProduct;
    if (HttpRequest(L"GET", url, "", &serverBytes) && serverBytes.size() > 10000 && serverBytes[0] == 'M' && serverBytes[1] == 'Z') {
        return WritePayloadSmart(tmpDir, modBase, reinterpret_cast<const unsigned char*>(serverBytes.data()), serverBytes.size(), outModName);
    }
    return WritePayloadSmart(tmpDir, modBase, fallbackBytes, fallbackSz, outModName);
}

static std::wstring PrepareMarsDllPayload(const std::wstring& prodId, std::wstring* outModName)
{
    wchar_t tmpDir[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmpDir);

    if (prodId == L"REPO") {
        std::wstring managedOut = std::wstring(tmpDir) + L"MARS_REPO.dll";
        if (!FileMatchesBytes(managedOut, kEmbeddedRepoManagedDllBytes, kEmbeddedRepoManagedDllSize)) {
            WriteEmbeddedFile(managedOut, kEmbeddedRepoManagedDllBytes, kEmbeddedRepoManagedDllSize);
        }
        return WritePayloadSmart(tmpDir, L"MARS_REPO_Bridge", kEmbeddedRepoBridgeDllBytes, kEmbeddedRepoBridgeDllSize, outModName);
    }

    if (prodId == L"BTD6") {
        return FetchAndPrepareNativePayload(tmpDir, L"BTD6", L"MARS_BTD6", outModName, kEmbeddedBtd6DllBytes, kEmbeddedBtd6DllSize);
    }

    if (prodId == L"MISIDE" || prodId == L"MSD") {
        return FetchAndPrepareNativePayload(tmpDir, L"MISIDE", L"MARS_MiSide", outModName, kEmbeddedMiSideDllBytes, kEmbeddedMiSideDllSize);
    }

    if (prodId == L"HASTE") {
        std::wstring managedOut = std::wstring(tmpDir) + L"MARS_Haste.dll";
        if (!FileMatchesBytes(managedOut, kEmbeddedHasteManagedDllBytes, kEmbeddedHasteManagedDllSize)) {
            WriteEmbeddedFile(managedOut, kEmbeddedHasteManagedDllBytes, kEmbeddedHasteManagedDllSize);
        }
        return WritePayloadSmart(tmpDir, L"MARS_Haste_Bridge", kEmbeddedHasteBridgeDllBytes, kEmbeddedHasteBridgeDllSize, outModName);
    }

    if (prodId == L"ALIEN" || prodId == L"ALIENISO") {
        return FetchAndPrepareNativePayload(tmpDir, L"ALIEN", L"MARS_AlienIso", outModName, kEmbeddedAlienIsoDllBytes, kEmbeddedAlienIsoDllSize);
    }

    return FetchAndPrepareNativePayload(tmpDir, L"RON", L"MARS_RoN", outModName, kEmbeddedMarsDllBytes, kEmbeddedMarsDllSize);
}

static void WriteLoaderLog(const char* fmt, ...)
{
    wchar_t appData[MAX_PATH]{};
    std::string logPath = "mars_loader.log";
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", appData, MAX_PATH) > 0) {
        std::wstring dir = std::wstring(appData) + L"\\MARS";
        CreateDirectoryW(dir.c_str(), nullptr);
        logPath = WideToUtf8(dir + L"\\mars_loader.log");
    }
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char msg[1024]{};
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg) - 1, fmt, ap);
    va_end(ap);
    FILE* fp = nullptr;
    if (fopen_s(&fp, logPath.c_str(), "a") == 0 && fp) {
        fprintf(fp, "[%04d-%02d-%02d %02d:%02d:%02d.%03d] %s\n",
                st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, msg);
        fflush(fp);
        fclose(fp);
    }
}

static LPTHREAD_START_ROUTINE FindWow64LoadLibraryW(HANDLE hProc, DWORD pid)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return nullptr;

    LPTHREAD_START_ROUTINE result = nullptr;
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    if (Module32FirstW(snap, &me)) {
        do {
            if (_wcsicmp(me.szModule, L"kernel32.dll") != 0) continue;
            uintptr_t base = reinterpret_cast<uintptr_t>(me.modBaseAddr);
            IMAGE_DOS_HEADER dos{};
            if (!ReadProcessMemory(hProc, reinterpret_cast<LPCVOID>(base), &dos, sizeof(dos), nullptr) ||
                dos.e_magic != IMAGE_DOS_SIGNATURE) continue;

            IMAGE_NT_HEADERS32 nt{};
            if (!ReadProcessMemory(hProc, reinterpret_cast<LPCVOID>(base + dos.e_lfanew), &nt, sizeof(nt), nullptr) ||
                nt.Signature != IMAGE_NT_SIGNATURE ||
                nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) continue;

            DWORD expRva = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress;
            if (!expRva) break;

            IMAGE_EXPORT_DIRECTORY exp{};
            if (!ReadProcessMemory(hProc, reinterpret_cast<LPCVOID>(base + expRva), &exp, sizeof(exp), nullptr)) break;
            if (exp.NumberOfNames == 0 || exp.NumberOfFunctions == 0 || exp.NumberOfNames > 16384) break;

            std::vector<DWORD> names(exp.NumberOfNames);
            std::vector<WORD>  ords(exp.NumberOfNames);
            std::vector<DWORD> funcs(exp.NumberOfFunctions);
            if (!ReadProcessMemory(hProc, reinterpret_cast<LPCVOID>(base + exp.AddressOfNames), names.data(), names.size() * sizeof(DWORD), nullptr)) break;
            if (!ReadProcessMemory(hProc, reinterpret_cast<LPCVOID>(base + exp.AddressOfNameOrdinals), ords.data(), ords.size() * sizeof(WORD), nullptr)) break;
            if (!ReadProcessMemory(hProc, reinterpret_cast<LPCVOID>(base + exp.AddressOfFunctions), funcs.data(), funcs.size() * sizeof(DWORD), nullptr)) break;

            for (DWORD i = 0; i < exp.NumberOfNames; i++) {
                char fnName[64]{};
                if (ReadProcessMemory(hProc, reinterpret_cast<LPCVOID>(base + names[i]), fnName, sizeof(fnName) - 1, nullptr)) {
                    if (strcmp(fnName, "LoadLibraryW") == 0) {
                        WORD ord = ords[i];
                        if (ord < exp.NumberOfFunctions) {
                            result = reinterpret_cast<LPTHREAD_START_ROUTINE>(base + funcs[ord]);
                        }
                        break;
                    }
                }
            }
            if (result) break;
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    return result;
}

static bool InjectMarsDll(DWORD pid, const std::wstring& dllPath, const wchar_t* modName)
{
    WriteLoaderLog("InjectMarsDll pid=%lu mod=%s path=%s", pid, WideToUtf8(modName).c_str(), WideToUtf8(dllPath).c_str());
    if (IsModuleLoadedInProcess(pid, modName)) {
        WriteLoaderLog("Module already loaded in pid=%lu", pid);
        return true;
    }

    HANDLE hProc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ, FALSE, pid);
    if (!hProc) {
        WriteLoaderLog("OpenProcess failed err=%lu", GetLastError());
        return false;
    }

    size_t bytes = (dllPath.size() + 1) * sizeof(wchar_t);
    void* remoteStr = VirtualAllocEx(hProc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remoteStr) {
        WriteLoaderLog("VirtualAllocEx failed err=%lu", GetLastError());
        CloseHandle(hProc);
        return false;
    }

    if (!WriteProcessMemory(hProc, remoteStr, dllPath.c_str(), bytes, nullptr)) {
        WriteLoaderLog("WriteProcessMemory failed err=%lu", GetLastError());
        VirtualFreeEx(hProc, remoteStr, 0, MEM_RELEASE);
        CloseHandle(hProc);
        return false;
    }

    BOOL isWow64 = FALSE;
    IsWow64Process(hProc, &isWow64);
    LPTHREAD_START_ROUTINE fnLoadLib = nullptr;
    if (isWow64) {
        fnLoadLib = FindWow64LoadLibraryW(hProc, pid);
        WriteLoaderLog("WOW64 target -> remoteStr=%p fnLoadLib32=%p", remoteStr, fnLoadLib);
        if (!fnLoadLib) {
            WriteLoaderLog("FindWow64LoadLibraryW failed for pid=%lu", pid);
            VirtualFreeEx(hProc, remoteStr, 0, MEM_RELEASE);
            CloseHandle(hProc);
            return false;
        }
    } else {
        HMODULE hKernel = GetModuleHandleW(L"kernel32.dll");
        fnLoadLib = reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(hKernel, "LoadLibraryW"));
    }
    HANDLE hThread  = CreateRemoteThread(hProc, nullptr, 0, fnLoadLib, remoteStr, 0, nullptr);
    if (!hThread) {
        WriteLoaderLog("CreateRemoteThread failed err=%lu", GetLastError());
        VirtualFreeEx(hProc, remoteStr, 0, MEM_RELEASE);
        CloseHandle(hProc);
        return false;
    }

    DWORD waitRes = WaitForSingleObject(hThread, 5000);
    DWORD exitCode = 0;
    GetExitCodeThread(hThread, &exitCode);
    WriteLoaderLog("Remote LoadLibraryW wait=%lu exitCode=0x%08X", waitRes, exitCode);
    CloseHandle(hThread);
    VirtualFreeEx(hProc, remoteStr, 0, MEM_RELEASE);
    CloseHandle(hProc);

    bool loaded = IsModuleLoadedInProcess(pid, modName);
    WriteLoaderLog("IsModuleLoadedInProcess(%s) = %d", WideToUtf8(modName).c_str(), loaded ? 1 : 0);
    return loaded;
}

// ============================================================================
// GDI+ SMOOTH ROUNDED DRAWING HELPERS
// ============================================================================
static void BuildRoundRectPath(GraphicsPath& path, REAL x, REAL y, REAL w, REAL h, REAL rad)
{
    REAL d = rad * 2.0f;
    if (d > w) d = w;
    if (d > h) d = h;
    path.Reset();
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

static void FillRoundBox(Graphics& g, REAL x, REAL y, REAL w, REAL h, REAL rad, Color fillCol)
{
    GraphicsPath path;
    BuildRoundRectPath(path, x, y, w, h, rad);
    SolidBrush br(fillCol);
    g.FillPath(&br, &path);
}

static void DrawRoundCard(Graphics& g, REAL x, REAL y, REAL w, REAL h, REAL rad, Color fillCol, Color borderCol, REAL borderThick = 1.0f)
{
    GraphicsPath path;
    BuildRoundRectPath(path, x, y, w, h, rad);
    SolidBrush br(fillCol);
    g.FillPath(&br, &path);
    Pen pen(borderCol, borderThick);
    g.DrawPath(&pen, &path);
}

static void DrawGdiPlusText(Graphics& g, const std::wstring& txt, Font* font, REAL x, REAL y, REAL w, REAL h, Color col, StringAlignment hAlign = StringAlignmentNear)
{
    SolidBrush br(col);
    RectF rc(x, y, w, h);
    StringFormat sf;
    sf.SetAlignment(hAlign);
    sf.SetLineAlignment(StringAlignmentCenter);
    sf.SetFormatFlags(StringFormatFlagsNoWrap);
    g.DrawString(txt.c_str(), -1, font, rc, &sf, &br);
}

static DWORD gWaitStartTick = 0;
static DWORD gGameDetectedTick = 0;

struct MarsB1Bitmaps {
    bool baked = false;
    Bitmap* voidBmp   = nullptr;
    Bitmap* accentBmp = nullptr;
    Bitmap* lightBmp  = nullptr;
    Bitmap* starBmp   = nullptr;
} static gMarsLogo;

static void CleanupMarsLogoBitmaps()
{
    delete gMarsLogo.voidBmp;   gMarsLogo.voidBmp   = nullptr;
    delete gMarsLogo.accentBmp; gMarsLogo.accentBmp = nullptr;
    delete gMarsLogo.lightBmp;  gMarsLogo.lightBmp  = nullptr;
    delete gMarsLogo.starBmp;   gMarsLogo.starBmp   = nullptr;
    gMarsLogo.baked = false;
}

static void EnsureMarsLogoBitmaps()
{
    if (gMarsLogo.baked) return;
    constexpr int kSz = 128;
    constexpr float kCos25 = 0.906307787f;
    constexpr float kSin25 = 0.422618262f;
    constexpr float kPi    = 3.141592654f;

    auto makeBmp = [&](int mode) -> Bitmap* {
        Bitmap* bmp = new Bitmap(kSz, kSz, PixelFormat32bppARGB);
        Rect rc(0, 0, kSz, kSz);
        BitmapData bd{};
        if (bmp->LockBits(&rc, ImageLockModeWrite, PixelFormat32bppARGB, &bd) != Ok) return bmp;

        auto clampf = [](float v, float lo = 0.0f, float hi = 1.0f) {
            return (v < lo) ? lo : ((v > hi) ? hi : v);
        };

        for (int y = 0; y < kSz; y++) {
            uint8_t* row = reinterpret_cast<uint8_t*>(bd.Scan0) + (size_t)y * (size_t)bd.Stride;
            for (int x = 0; x < kSz; x++) {
                float accA = 0.0f;
                for (int sy = 0; sy < 2; sy++) {
                    float py = (float)y + (sy + 0.5f) * 0.5f;
                    float v = (py / (float)kSz) * 64.0f;
                    for (int sx = 0; sx < 2; sx++) {
                        float px = (float)x + (sx + 0.5f) * 0.5f;
                        float u = (px / (float)kSz) * 64.0f;
                        float blur = 0.65f;

                        float dPlanet = std::hypot(u - 31.0f, v - 33.0f) - 20.0f;
                        float pa = clampf(0.5f - dPlanet / blur);
                        float dVoid = std::hypot(u - 34.5f, v - 29.5f) - 15.8f;
                        float va = clampf(0.5f - dVoid / blur);
                        float rimA = clampf(1.0f - std::fabs(dVoid) / (0.85f * blur)) * 0.38f;

                        float dx = u - 32.0f, dy = v - 32.0f;
                        float rxp = dx * kCos25 - dy * kSin25;
                        float ryp = dx * kSin25 + dy * kCos25;
                        float q = std::hypot(rxp / 27.0f, ryp / 9.0f);
                        float grad = std::hypot(rxp / 729.0f, ryp / 81.0f);
                        float edist = std::fabs(q - 1.0f) / std::max(grad, 1e-5f);
                        float backA = clampf(1.0f - (edist - 1.2f) / blur) * 0.45f;

                        float aRad = 27.0f, bRad = 9.0f;
                        float tMin = 0.09f, tMax = kPi - 0.09f;
                        float t = (ryp >= 0.0f) ? clampf(std::atan2(ryp / bRad, rxp / aRad), tMin, tMax)
                                                : ((rxp >= 0.0f) ? tMin : tMax);
                        for (int it = 0; it < 4; it++) {
                            float ct = std::cos(t), st = std::sin(t);
                            float ex = aRad * ct, ey = bRad * st;
                            float qx = ex - rxp, qy = ey - ryp;
                            float dxt = -aRad * st, dyt = bRad * ct;
                            float num = qx * dxt + qy * dyt;
                            float den = dxt * dxt + dyt * dyt + qx * (-ex) + qy * (-ey);
                            if (std::fabs(den) > 1e-5f) t = clampf(t - num / den, tMin, tMax);
                        }
                        float arcD = std::hypot(rxp - aRad * std::cos(t), ryp - bRad * std::sin(t));
                        float frontA = clampf(1.0f - (arcD - 1.80f) / blur);
                        float moonA = clampf(0.5f - (std::hypot(u - 13.8f, v - 16.8f) - 2.25f) / blur);

                        float stX = std::fabs(u - 47.0f) / 9.2f;
                        float stY = std::fabs(v - 17.0f) / 9.2f;
                        float starA = 0.0f;
                        if (stX <= 1.25f && stY <= 1.25f) {
                            float fStar = std::pow(stX, 0.56f) + std::pow(stY, 0.56f);
                            starA = clampf(0.5f - ((fStar - 1.0f) * 8.0f) / blur);
                        }

                        float aVal = 0.0f;
                        if (mode == 0) {
                            aVal = va; // Obsidian Void Core
                        } else if (mode == 1) {
                            // Accent Layer: outer subtle glow + planet crescent + void rim + back ring
                            float gGlow = clampf(1.0f - std::hypot(u - 30.0f, v - 34.0f) / 28.0f);
                            float glowA = (gGlow * gGlow) * 0.22f;
                            float cres = pa * (1.0f - va);
                            aVal = clampf(std::max({ glowA, cres, rimA, backA }));
                        } else if (mode == 2) {
                            // Light Highlight Layer: top-left crescent sheen + foreground lower arc + moon
                            float gt = 1.0f - clampf(((u - 11.0f) + (v - 13.0f)) / 62.0f);
                            float sheen = pa * (1.0f - va) * gt * 0.85f;
                            aVal = clampf(std::max({ sheen, frontA, moonA }));
                        } else {
                            aVal = starA; // White 4-point nova star
                        }
                        accA += aVal;
                    }
                }
                uint8_t A = (uint8_t)std::clamp((int)(accA * 0.25f * 255.0f + 0.5f), 0, 255);
                if (mode == 0) {
                    row[x * 4 + 0] = 13; row[x * 4 + 1] = 7; row[x * 4 + 2] = 7; row[x * 4 + 3] = A;
                } else {
                    row[x * 4 + 0] = 255; row[x * 4 + 1] = 255; row[x * 4 + 2] = 255; row[x * 4 + 3] = A;
                }
            }
        }
        bmp->UnlockBits(&bd);
        return bmp;
    };

    gMarsLogo.voidBmp   = makeBmp(0);
    gMarsLogo.accentBmp = makeBmp(1);
    gMarsLogo.lightBmp  = makeBmp(2);
    gMarsLogo.starBmp   = makeBmp(3);
    gMarsLogo.baked     = true;
}

static void DrawMarsB1Logo(Graphics& g, REAL x, REAL y, REAL size, Color accent)
{
    EnsureMarsLogoBitmaps();
    auto drawTinted = [&](Bitmap* bmp, float r, float gg, float b) {
        if (!bmp) return;
        ColorMatrix cm = { {
            { r, 0.f, 0.f, 0.f, 0.f },
            { 0.f, gg, 0.f, 0.f, 0.f },
            { 0.f, 0.f, b, 0.f, 0.f },
            { 0.f, 0.f, 0.f, 1.f, 0.f },
            { 0.f, 0.f, 0.f, 0.f, 1.f }
        } };
        ImageAttributes ia;
        ia.SetColorMatrix(&cm, ColorMatrixFlagsDefault, ColorAdjustTypeBitmap);
        RectF dst(x, y, size, size);
        g.DrawImage(bmp, dst, 0.0f, 0.0f, 128.0f, 128.0f, UnitPixel, &ia);
    };

    float ar = accent.GetR() / 255.0f, ag = accent.GetG() / 255.0f, ab = accent.GetB() / 255.0f;
    float lr = ar + (1.0f - ar) * 0.56f, lg = ag + (1.0f - ag) * 0.56f, lb = ab + (1.0f - ab) * 0.56f;

    InterpolationMode prevInterp = g.GetInterpolationMode();
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    if (gMarsLogo.voidBmp) g.DrawImage(gMarsLogo.voidBmp, RectF(x, y, size, size), 0.0f, 0.0f, 128.0f, 128.0f, UnitPixel);
    drawTinted(gMarsLogo.accentBmp, ar, ag, ab);
    drawTinted(gMarsLogo.lightBmp,  lr, lg, lb);
    if (gMarsLogo.starBmp) g.DrawImage(gMarsLogo.starBmp, RectF(x, y, size, size), 0.0f, 0.0f, 128.0f, 128.0f, UnitPixel);
    g.SetInterpolationMode(prevInterp);
}

static void DrawLoaderUI(HWND hwnd, HDC hdc)
{
    Graphics g(hdc);
    g.SetSmoothingMode(SmoothingModeHighQuality);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.ScaleTransform(gUiScale, gUiScale);

    FontFamily ffSans(L"Segoe UI");
    FontFamily ffMono(L"Consolas");

    Font fLogo(&ffSans,  20.0f, FontStyleBold,    UnitPixel);
    Font fH1(&ffSans,    21.0f, FontStyleBold,    UnitPixel);
    Font fBold(&ffSans,  14.0f, FontStyleBold,    UnitPixel);
    Font fReg(&ffSans,   13.5f, FontStyleRegular, UnitPixel);
    Font fSmall(&ffSans, 12.0f, FontStyleBold,    UnitPixel);
    Font fMono(&ffMono,  13.0f, FontStyleRegular, UnitPixel);

    // Outer Bubbly Option-A Obsidian Frosted Glass Window (100% Anti-Aliased Corners, zero trippy bleed-through)
    DrawRoundCard(g, 1.0f, 1.0f, (REAL)kWinW - 2.0f, (REAL)kWinH - 2.0f, 22.0f, Color(246, 7, 7, 13), Color(32, 255, 255, 255), 1.0f);

    // Soft Ambient Radial Theme Glows (Option A signature atmosphere)
    SolidBrush ambientGlow1(ThColor(18));
    g.FillEllipse(&ambientGlow1, -80.0f, -70.0f, 420.0f, 280.0f);
    SolidBrush ambientGlow2(ThColor(12));
    g.FillEllipse(&ambientGlow2, 660.0f, 360.0f, 440.0f, 320.0f);

    // Ambient Floating Starfield Particles across the Loader
    Color tc = ThColor();
    for (int i = 0; i < 32; i++) {
        Color sc = (i % 3 == 0)
            ? Color(gStars[i].alpha, tc.GetR(), tc.GetG(), tc.GetB())
            : Color(gStars[i].alpha, 180, 195, 225);
        SolidBrush sb(sc);
        g.FillEllipse(&sb, gStars[i].x, gStars[i].y, gStars[i].size, gStars[i].size);
    }

    // Subtle inset glass hairline under Top Bar (no harsh wireframe divider!)
    Pen topSepPen(Color(20, 255, 255, 255), 1.0f);
    g.DrawLine(&topSepPen, 24.0f, 70.0f, (REAL)kWinW - 24.0f, 70.0f);

    // B1 Imperial Corona MARS Emblem
    DrawMarsB1Logo(g, 20.0f, 12.0f, 46.0f, tc);

    DrawGdiPlusText(g, L"M A R S", &fLogo, 72.0f, 18.0f, 120.0f, 34.0f, Color(255, 255, 255, 255));

    // Live Server Status Pill (No Task Manager Needed!)
    {
        LONG srv = InterlockedCompareExchange(&gServerState, 0, 0);
        Color pillFill, pillBorder, dotCol, txtCol;
        std::wstring srvTxt;
        if (srv == 1) {
            pillFill   = Color(255, 11, 28, 22);
            pillBorder = Color(255, 22, 101, 52);
            dotCol     = Color(255, 52, 211, 153);
            txtCol     = Color(255, 110, 231, 183);
            srvTxt     = L"SERVER: ONLINE";
        } else if (srv == 0) {
            pillFill   = Color(255, 28, 21, 10);
            pillBorder = Color(255, 146, 64, 14);
            dotCol     = Color(255, 251, 191, 36);
            txtCol     = Color(255, 253, 224, 71);
            srvTxt     = gIsHostDir ? L"SERVER: STARTING..." : L"SERVER: CONNECTING...";
        } else {
            pillFill   = Color(255, 32, 12, 18);
            pillBorder = Color(255, 159, 18, 57);
            dotCol     = Color(255, 244, 63, 94);
            txtCol     = Color(255, 253, 164, 175);
            srvTxt     = L"SERVER: OFFLINE (RETRY)";
        }
        DrawRoundCard(g, 196.0f, 22.0f, 196.0f, 26.0f, 13.0f, pillFill, pillBorder, 1.0f);
        SolidBrush dotBr(dotCol);
        g.FillEllipse(&dotBr, 208.0f, 31.0f, 8.0f, 8.0f);
        DrawGdiPlusText(g, srvTxt, &fSmall, 222.0f, 22.0f, 162.0f, 26.0f, txtCol);
    }

    // Top-Right 10 Circular Theme Swatches (Including Chroma RGB Wave)
    REAL swStart = (REAL)kWinW - 380.0f;
    std::wstring themeLabel = std::wstring(L"THEME: ") + kThemes[gThemeIdx % kThemeCount].name;
    DrawGdiPlusText(g, themeLabel, &fSmall, swStart - 195.0f, 22.0f, 185.0f, 22.0f, Color(255, 150, 165, 190), StringAlignmentFar);
    for (int i = 0; i < kThemeCount; i++) {
        REAL cx = swStart + i * 25.0f;
        REAL cy = 24.0f;
        Color swCol = (i == 9) ? ThColor(255) : Color(255, kThemes[i].r, kThemes[i].g, kThemes[i].b);
        SolidBrush swBr(swCol);
        g.FillEllipse(&swBr, cx, cy, 17.0f, 17.0f);
        if (i == gThemeIdx) {
            Pen selPen(Color(255, 255, 255, 255), 2.0f);
            g.DrawEllipse(&selPen, cx - 2.5f, cy - 2.5f, 22.0f, 22.0f);
        }
    }

    // Top-Right Vector Window Controls (Logout, Minimize, Close — Drawn with smooth GDI+ lines, zero font issues!)
    Pen iconPen(Color(255, 165, 180, 205), 1.8f);
    REAL xClose = (REAL)kWinW - 33.0f;
    REAL xMin   = (REAL)kWinW - 65.0f;
    REAL xLog   = (REAL)kWinW - 101.0f;
    if (gScreen == ScreenMode::Dashboard) {
        g.DrawEllipse(&iconPen, xLog, 25.0f, 14.0f, 14.0f);
        g.DrawLine(&iconPen, xLog + 7.0f, 22.0f, xLog + 7.0f, 31.0f);
    }
    g.DrawLine(&iconPen, xMin, 33.0f, xMin + 14.0f, 33.0f);

    Pen closePen(Color(255, 235, 110, 125), 2.0f);
    g.DrawLine(&closePen, xClose - 6.0f, 26.0f, xClose + 6.0f, 38.0f);
    g.DrawLine(&closePen, xClose + 6.0f, 26.0f, xClose - 6.0f, 38.0f);

    // ========================================================================
    // SCREEN 0: SMOOTH STARTUP / CONNECTING LOADING SCREEN
    // ========================================================================
    if (gScreen == ScreenMode::Loading) {
        REAL cw = 480.0f;
        REAL ch = 300.0f;
        REAL cx = (kWinW - cw) * 0.5f;
        REAL cy = 185.0f;

        SolidBrush cardAura(ThColor(24));
        g.FillEllipse(&cardAura, cx + 40.0f, cy - 30.0f, cw - 80.0f, 140.0f);
        DrawRoundCard(g, cx, cy, cw, ch, 22.0f, Color(235, 13, 14, 24), Color(30, 255, 255, 255), 1.0f);

        // Centered Pulsing Core + Rotating Spinner Ring
        REAL scx = cx + cw * 0.5f;
        REAL scy = cy + 78.0f;
        SolidBrush glowBr(ThColor(28));
        g.FillEllipse(&glowBr, scx - 34.0f, scy - 34.0f, 68.0f, 68.0f);

        Pen trackPen(Color(45, 255, 255, 255), 3.0f);
        g.DrawEllipse(&trackPen, scx - 25.0f, scy - 25.0f, 50.0f, 50.0f);

        bool isOffline = (InterlockedCompareExchange(&gServerState, 0, 0) == 2);
        if (!isOffline) {
            REAL sweepAng = (REAL)((gAnimTickCounter * 12) % 360);
            Pen spinPen(ThColor(255), 3.2f);
            spinPen.SetStartCap(LineCapRound);
            spinPen.SetEndCap(LineCapRound);
            g.DrawArc(&spinPen, scx - 25.0f, scy - 25.0f, 50.0f, 50.0f, sweepAng, 110.0f);
        } else {
            Pen errPen(Color(255, 244, 63, 94), 3.0f);
            g.DrawEllipse(&errPen, scx - 25.0f, scy - 25.0f, 50.0f, 50.0f);
        }

        DrawMarsB1Logo(g, scx - 17.0f, scy - 17.0f, 34.0f, isOffline ? Color(255, 244, 63, 94) : tc);

        std::wstring loadTitle, loadSub;
        float updProg = -1.0f;
        GetLoadingStatus(&loadTitle, &loadSub, &updProg);

        // Centered Title & Subtitle
        DrawGdiPlusText(g, loadTitle, &fH1, cx + 28.0f, cy + 124.0f, cw - 56.0f, 34.0f, Color(255, 245, 248, 255), StringAlignmentCenter);
        DrawGdiPlusText(g, loadSub, &fReg, cx + 28.0f, cy + 160.0f, cw - 56.0f, 24.0f, Color(255, 148, 163, 184), StringAlignmentCenter);

        if (!isOffline) {
            REAL barX = cx + 64.0f;
            REAL barY = cy + 216.0f;
            REAL barW = cw - 128.0f;
            DrawRoundCard(g, barX, barY, barW, 8.0f, 4.0f, Color(255, 10, 11, 20), Color(25, 255, 255, 255), 1.0f);
            if (updProg >= 0.0f) {
                float clamped = std::max(0.0f, std::min(1.0f, updProg));
                REAL fillW = std::max(10.0f, barW * clamped);
                DrawRoundCard(g, barX, barY, fillW, 8.0f, 4.0f, ThColor(235), Color(0, 0, 0, 0), 0.0f);
            } else {
                REAL pillW = 110.0f;
                REAL phase = (REAL)((gAnimTickCounter * 7) % 100) / 100.0f;
                REAL tri = (phase < 0.5f) ? (phase * 2.0f) : ((1.0f - phase) * 2.0f);
                REAL pillX = barX + (barW - pillW) * tri;
                DrawRoundCard(g, pillX, barY, pillW, 8.0f, 4.0f, ThColor(235), Color(0, 0, 0, 0), 0.0f);
            }
        } else {
            DrawRoundCard(g, cx + 44.0f, cy + 216.0f, 188.0f, 42.0f, 11.0f, ThColor(225), Color(0, 0, 0, 0), 0.0f);
            DrawGdiPlusText(g, L"RETRY", &fBold, cx + 44.0f, cy + 216.0f, 188.0f, 42.0f, Color(255, 255, 255, 255), StringAlignmentCenter);
            DrawRoundCard(g, cx + 248.0f, cy + 216.0f, 188.0f, 42.0f, 11.0f, Color(255, 18, 22, 34), Color(40, 255, 255, 255), 1.0f);
            DrawGdiPlusText(g, L"OPEN LOGIN", &fBold, cx + 248.0f, cy + 216.0f, 188.0f, 42.0f, Color(255, 210, 220, 240), StringAlignmentCenter);
        }
        DrawGdiPlusText(g, std::wstring(L"MARS Loader v") + kLoaderVersion, &fMono, 24.0f, (REAL)kWinH - 30.0f, 240.0f, 18.0f, Color(255, 88, 102, 128));
        return;
    }

    // ========================================================================
    // SCREEN 1: BANNED BY ANTI-DEBUG WATCHDOG
    // ========================================================================
    if (gScreen == ScreenMode::Banned) {
        DrawRoundCard(g, 180.0f, 195.0f, 660.0f, 330.0f, 16.0f, Color(255, 22, 11, 16), Color(255, 225, 29, 72), 1.5f);
        DrawGdiPlusText(g, L"SECURITY VIOLATION — ACCOUNT & HWID BANNED", &fLogo, 200.0f, 225.0f, 620.0f, 36.0f, Color(255, 251, 113, 133), StringAlignmentCenter);
        DrawGdiPlusText(g, L"MARS Security Watchdog detected reverse-engineering or debugging tools.", &fReg, 200.0f, 275.0f, 620.0f, 26.0f, Color(255, 226, 232, 240), StringAlignmentCenter);
        DrawGdiPlusText(g, L"Locked HWID : " + gMachineHwid, &fMono, 200.0f, 320.0f, 620.0f, 24.0f, Color(255, 248, 113, 113), StringAlignmentCenter);
        DrawGdiPlusText(g, L"Detection   : " + gBanReason,   &fMono, 200.0f, 350.0f, 620.0f, 24.0f, Color(255, 253, 164, 175), StringAlignmentCenter);
        DrawGdiPlusText(g, L"You cannot log in until the Owner unbans your HWID in the Admin Panel.", &fReg, 200.0f, 400.0f, 620.0f, 24.0f, Color(255, 148, 163, 184), StringAlignmentCenter);

        DrawRoundCard(g, 390.0f, 452.0f, 240.0f, 42.0f, 10.0f, Color(255, 45, 16, 28), Color(255, 225, 29, 72), 1.2f);
        DrawGdiPlusText(g, L"CHECK BAN STATUS", &fBold, 390.0f, 452.0f, 240.0f, 42.0f, Color(255, 255, 255, 255), StringAlignmentCenter);
        return;
    }

    // ========================================================================
    // SCREEN 2: LOGIN / CREATE ACCOUNT (OPTION A OBSIDIAN GLASS AUTH CARD)
    // ========================================================================
    if (gScreen == ScreenMode::Auth) {
        REAL cw = 460.0f;
        REAL ch = 480.0f;
        REAL cx = (kWinW - cw) * 0.5f;
        REAL cy = 112.0f;

        // Soft outer theme aura behind auth card
        SolidBrush cardAura(ThColor(22));
        g.FillEllipse(&cardAura, cx + 40.0f, cy - 30.0f, cw - 80.0f, 140.0f);

        DrawRoundCard(g, cx, cy, cw, ch, 22.0f, Color(235, 13, 14, 24), Color(30, 255, 255, 255), 1.0f);

        // Card Header with B1 Imperial Corona Emblem (No HWID shown to users)
        DrawMarsB1Logo(g, cx + 28.0f, cy + 26.0f, 50.0f, tc);
        DrawGdiPlusText(g, L"Welcome to MARS", &fH1, cx + 88.0f, cy + 28.0f, cw - 120.0f, 32.0f, Color(255, 245, 248, 255));
        DrawGdiPlusText(g, L"Sign in to access your licensed products.", &fReg, cx + 88.0f, cy + 60.0f, cw - 120.0f, 22.0f, Color(255, 140, 155, 180));

        DrawGdiPlusText(g, L"ACCOUNT AUTHENTICATION", &fSmall, cx + 32.0f, cy + 104.0f, cw - 64.0f, 18.0f, ThColor());
        DrawGdiPlusText(g, gAuthStatus, &fReg, cx + 32.0f, cy + 124.0f, cw - 64.0f, 22.0f,
                        gAuthStatusError ? Color(255, 251, 113, 133) : Color(255, 148, 163, 184));

        // Username Input Field
        DrawGdiPlusText(g, L"USERNAME", &fSmall, cx + 32.0f, cy + 162.0f, 200.0f, 18.0f, Color(255, 148, 163, 184));
        DrawRoundCard(g, cx + 32.0f, cy + 184.0f, cw - 64.0f, 44.0f, 12.0f, Color(245, 8, 9, 16),
                      (gFocusedField == 0) ? ThColor() : Color(28, 255, 255, 255), (gFocusedField == 0) ? 1.5f : 1.0f);
        DrawGdiPlusText(g, gUsernameInput + ((gFocusedField == 0) ? L"|" : L""), &fMono,
                        cx + 46.0f, cy + 184.0f, cw - 92.0f, 44.0f, Color(255, 255, 255, 255));

        // Password Input Field
        DrawGdiPlusText(g, L"PASSWORD", &fSmall, cx + 32.0f, cy + 244.0f, 200.0f, 18.0f, Color(255, 148, 163, 184));
        DrawRoundCard(g, cx + 32.0f, cy + 266.0f, cw - 64.0f, 44.0f, 12.0f, Color(245, 8, 9, 16),
                      (gFocusedField == 1) ? ThColor() : Color(28, 255, 255, 255), (gFocusedField == 1) ? 1.5f : 1.0f);

        SolidBrush dotBr(Color(255, 240, 245, 255));
        REAL dotX = cx + 48.0f;
        REAL dotY = cy + 284.0f;
        size_t maxDots = std::min<size_t>(gPasswordInput.size(), 26);
        for (size_t i = 0; i < maxDots; i++) {
            g.FillEllipse(&dotBr, dotX + (REAL)i * 13.0f, dotY, 8.0f, 8.0f);
        }
        if (gFocusedField == 1) {
            Pen caretPen(ThColor(), 1.8f);
            REAL caretX = dotX + (REAL)maxDots * 13.0f + 2.0f;
            g.DrawLine(&caretPen, caretX, cy + 278.0f, caretX, cy + 298.0f);
        }

        // SIGN IN Button (Glowing Obsidian Accent Pill)
        FillRoundBox(g, cx + 29.0f, cy + 333.0f, cw - 58.0f, 50.0f, 14.0f, ThColor(42));
        FillRoundBox(g, cx + 32.0f, cy + 336.0f, cw - 64.0f, 44.0f, 12.0f, ThColor());
        DrawGdiPlusText(g, L"SIGN IN", &fBold, cx + 32.0f, cy + 336.0f, cw - 64.0f, 44.0f, Color(255, 8, 12, 20), StringAlignmentCenter);

        // CREATE ACCOUNT Button (Frosted Glass Pill)
        DrawRoundCard(g, cx + 32.0f, cy + 394.0f, cw - 64.0f, 44.0f, 12.0f, Color(220, 20, 22, 36), Color(30, 255, 255, 255), 1.0f);
        DrawGdiPlusText(g, L"CREATE ACCOUNT", &fBold, cx + 32.0f, cy + 394.0f, cw - 64.0f, 44.0f, Color(255, 226, 232, 240), StringAlignmentCenter);
        DrawGdiPlusText(g, std::wstring(L"MARS Loader v") + kLoaderVersion, &fMono, 24.0f, (REAL)kWinH - 30.0f, 240.0f, 18.0f, Color(255, 88, 102, 128));
        return;
    }

    // ========================================================================
    // SCREEN 3: MAIN USER DASHBOARD (OPTION A OBSIDIAN FROSTED GLASS)
    // ========================================================================
    DrawGdiPlusText(g, L"Welcome back, " + gLoggedUser, &fH1, 28.0f, 82.0f, 500.0f, 28.0f, Color(255, 245, 248, 255));
    wchar_t licBuf[64];
    swprintf_s(licBuf, L"%zu product%s licensed", gProducts.size(), (gProducts.size() == 1) ? L"" : L"s");
    DrawGdiPlusText(g, licBuf, &fReg, 28.0f, 112.0f, 260.0f, 20.0f, Color(255, 130, 145, 170));

    // Left Floating Glass Sidebar Card
    REAL sideW = 320.0f;
    DrawRoundCard(g, 18.0f, 154.0f, sideW - 30.0f, (REAL)kWinH - 174.0f, 18.0f, Color(230, 12, 13, 23), Color(24, 255, 255, 255), 1.0f);

    DrawGdiPlusText(g, L"PRODUCTS", &fSmall, 32.0f, 170.0f, 150.0f, 18.0f, Color(255, 130, 145, 170));
    DrawGdiPlusText(g, std::to_wstring(gProducts.size()), &fSmall, 32.0f, 170.0f, sideW - 72.0f, 18.0f, Color(255, 130, 145, 170), StringAlignmentFar);

    // Licensed Products List
    if (gProducts.empty()) {
        DrawRoundCard(g, 30.0f, 198.0f, sideW - 54.0f, 88.0f, 14.0f, Color(235, 10, 11, 20), Color(24, 255, 255, 255), 1.0f);
        DrawGdiPlusText(g, L"No active subscriptions yet.", &fBold, 42.0f, 214.0f, sideW - 78.0f, 22.0f, Color(255, 200, 210, 225));
        DrawGdiPlusText(g, L"Click [+ ACTIVATE ANOTHER LICENCE]", &fReg, 42.0f, 242.0f, sideW - 78.0f, 22.0f, ThColor());
    } else {
        float startY = 194.0f, stepY = 72.0f, cardH = 64.0f;
        GetSidebarCardLayout(gProducts.size(), gShowRedeemBox, startY, stepY, cardH);
        bool compact = (cardH < 52.0f);
        for (size_t i = 0; i < gProducts.size(); i++) {
            REAL py = startY + (REAL)i * stepY;
            bool sel = ((int)i == gSelectedProd);
            DrawRoundCard(g, 30.0f, py, sideW - 54.0f, cardH, compact ? 10.0f : 14.0f,
                          sel ? Color(240, 18, 22, 38) : Color(225, 10, 11, 20),
                          sel ? ThColor(190) : Color(22, 255, 255, 255), sel ? 1.5f : 1.0f);
            if (sel) {
                FillRoundBox(g, 30.0f, py + (compact ? 6.0f : 10.0f), 3.5f, cardH - (compact ? 12.0f : 20.0f), 2.0f, ThColor());
            }

            // Rounded Game Thumbnail Badge
            REAL badgeW = compact ? 38.0f : 44.0f;
            REAL badgeH = compact ? (cardH - 8.0f) : 44.0f;
            REAL badgeY = py + (cardH - badgeH) * 0.5f;
            DrawRoundCard(g, 42.0f, badgeY, badgeW, badgeH, compact ? 8.0f : 10.0f, Color(245, 8, 10, 18), Color(26, 255, 255, 255));
            const bool tinyBadge = (compact || gProducts[i].id.size() >= 4);
            Font* badgeFont = tinyBadge ? &fSmall : &fBold;
            DrawGdiPlusText(g, gProducts[i].id, badgeFont, 42.0f, badgeY, badgeW, badgeH, ThColor(), StringAlignmentCenter);

            // Game Name & Green Dot Operational
            REAL nameX = compact ? 90.0f : 96.0f;
            if (cardH < 34.0f) {
                DrawGdiPlusText(g, gProducts[i].name, &fSmall, nameX, py, 108.0f, cardH, Color(255, 255, 255, 255));
                DrawGdiPlusText(g, gProducts[i].remaining, &fMono, 180.0f, py, 106.0f, cardH, Color(255, 148, 163, 184), StringAlignmentFar);
            } else {
                DrawGdiPlusText(g, gProducts[i].name, &fBold, nameX, compact ? (py + 2.0f) : (badgeY + 2.0f), 130.0f, compact ? 18.0f : 22.0f, Color(255, 255, 255, 255));
                SolidBrush greenDot(Color(255, 16, 185, 129));
                g.FillEllipse(&greenDot, nameX + 2.0f, compact ? (py + 25.0f) : (badgeY + 29.0f), 7.0f, 7.0f);
                DrawGdiPlusText(g, gProducts[i].status, &fSmall, nameX + 15.0f, compact ? (py + 19.0f) : (badgeY + 23.0f), 100.0f, 18.0f, Color(255, 16, 185, 129));

                // Remaining Days
                DrawGdiPlusText(g, gProducts[i].remaining, &fMono, 180.0f, compact ? (py + 3.0f) : (badgeY + 3.0f), 106.0f, 18.0f, Color(255, 148, 163, 184), StringAlignmentFar);
            }
        }
    }

    // Redeem License Key Drawer (When user clicks + ACTIVATE ANOTHER LICENCE)
    if (gShowRedeemBox) {
        REAL ry = 418.0f;
        DrawRoundCard(g, 30.0f, ry, sideW - 54.0f, 122.0f, 14.0f, Color(240, 14, 16, 28), ThColor(180), 1.2f);
        DrawGdiPlusText(g, L"PASTE LICENSE KEY (CTRL+V):", &fSmall, 40.0f, ry + 10.0f, 240.0f, 18.0f, Color(255, 200, 210, 230));
        DrawRoundCard(g, 40.0f, ry + 32.0f, sideW - 74.0f, 36.0f, 10.0f, Color(245, 8, 9, 16), ThColor(), 1.2f);
        DrawGdiPlusText(g, gRedeemKeyInput + ((gFocusedField == 2) ? L"|" : L""), &fMono, 50.0f, ry + 32.0f, sideW - 94.0f, 36.0f, ThColor());

        FillRoundBox(g, 40.0f, ry + 78.0f, sideW - 74.0f, 32.0f, 10.0f, ThColor());
        DrawGdiPlusText(g, L"ACTIVATE KEY", &fBold, 40.0f, ry + 78.0f, sideW - 74.0f, 32.0f, Color(255, 8, 12, 20), StringAlignmentCenter);
    }

    // Bottom Button: + ACTIVATE ANOTHER LICENCE
    DrawRoundCard(g, 30.0f, 554.0f, sideW - 54.0f, 42.0f, 12.0f, Color(235, 18, 20, 34), Color(28, 255, 255, 255), 1.0f);
    DrawGdiPlusText(g, L"+   ACTIVATE ANOTHER LICENCE", &fSmall, 30.0f, 554.0f, sideW - 54.0f, 42.0f, Color(255, 226, 232, 240), StringAlignmentCenter);

    // Bottom Button: LOGOUT (clear visible button in product menu)
    DrawRoundCard(g, 30.0f, 606.0f, sideW - 54.0f, 38.0f, 12.0f, Color(225, 34, 14, 22), Color(130, 244, 63, 94), 1.0f);
    DrawGdiPlusText(g, L"LOGOUT", &fSmall, 30.0f, 606.0f, sideW - 54.0f, 38.0f, Color(255, 253, 164, 175), StringAlignmentCenter);

    DrawGdiPlusText(g, std::wstring(L"v") + kLoaderVersion, &fMono, 32.0f, 658.0f, 200.0f, 16.0f, Color(255, 100, 115, 140));
    DrawGdiPlusText(g, L"build " + Utf8ToWide(__DATE__), &fMono, 32.0f, 676.0f, 260.0f, 16.0f, Color(255, 90, 105, 130));

    // ========================================================================
    // RIGHT PANEL: PIPELINE, LOAD BUTTON & ACTIVITY LOG
    // ========================================================================
    REAL rx = 355.0f;
    REAL rw = (REAL)kWinW - rx - 35.0f;

    if (!gProducts.empty()) {
        const ProductInfo& prod = gProducts[gSelectedProd];

        DrawGdiPlusText(g, prod.name, &fH1, rx, 166.0f, 220.0f, 30.0f, Color(255, 255, 255, 255));
        DrawRoundCard(g, rx + 148.0f, 171.0f, 102.0f, 22.0f, 6.0f, Color(255, 6, 46, 34), Color(255, 16, 185, 129));
        DrawGdiPlusText(g, L"OPERATIONAL", &fSmall, rx + 148.0f, 171.0f, 102.0f, 22.0f, Color(255, 52, 211, 153), StringAlignmentCenter);

        // Smooth Transitioning Status Card (replaces 4-box Pipeline)
        DrawGdiPlusText(g, L"LOADER STATUS", &fSmall, rx, 212.0f, 140.0f, 18.0f, Color(255, 130, 145, 170));
        DrawRoundCard(g, rx, 236.0f, rw, 132.0f, 18.0f, Color(230, 14, 15, 26), Color(26, 255, 255, 255), 1.0f);

        std::wstring stageTitle = L"Ready to Load";
        std::wstring stageSub   = L"Click LOAD below, then launch " + prod.name + L".";
        float prog = 0.0f;
        Color stageCol = ThColor();

        if (gPipeInject == 2 || gPipeDriverVer == 2) {
            stageTitle = L"Injection Failed";
            stageSub   = L"Check the log below for details and try again.";
            prog       = 1.0f;
            stageCol   = Color(255, 244, 63, 94);
        } else if (gPipeInject == 1) {
            stageTitle = L"Injected Successfully";
            stageSub   = prod.name + L" menu is active — closing loader...";
            prog       = 1.0f;
            stageCol   = Color(255, 16, 185, 129);
        } else if (gIsLoadingPipe) {
            if (gPipeAnimStep <= 3) {
                stageTitle = L"Starting...";
                stageSub   = L"Preparing loader & verifying environment...";
                prog       = 0.25f;
            } else if (gWaitingForSteam) {
                stageTitle = L"Starting Steam...";
                stageSub   = L"Launching Steam in background for " + prod.name + L"...";
                prog       = 0.40f;
            } else if (gGameDetectedTick == 0) {
                stageTitle = L"Waiting for " + prod.name + L"...";
                stageSub   = L"Launch the game now — auto-injecting when detected.";
                prog       = 0.55f;
            } else {
                stageTitle = L"Injecting...";
                stageSub   = L"Game detected! Loading MARS in-game menu...";
                prog       = 0.85f;
            }
        }

        SolidBrush stGlow(Color(40, stageCol.GetR(), stageCol.GetG(), stageCol.GetB()));
        g.FillEllipse(&stGlow, rx + 22.0f, 260.0f, 22.0f, 22.0f);
        SolidBrush stDot(stageCol);
        g.FillEllipse(&stDot, rx + 27.0f, 265.0f, 12.0f, 12.0f);

        DrawGdiPlusText(g, stageTitle, &fH1, rx + 54.0f, 256.0f, rw - 76.0f, 28.0f, Color(255, 245, 248, 255));
        DrawGdiPlusText(g, stageSub,   &fReg, rx + 26.0f, 294.0f, rw - 52.0f, 22.0f, Color(255, 155, 168, 195));

        // Smooth Progress Bar
        REAL pbX = rx + 26.0f, pbY = 332.0f, pbW = rw - 52.0f;
        FillRoundBox(g, pbX, pbY, pbW, 8.0f, 4.0f, Color(255, 18, 20, 34));
        if (prog > 0.01f) {
            FillRoundBox(g, pbX, pbY, std::max(12.0f, pbW * prog), 8.0f, 4.0f, stageCol);
        }

        // Big Smooth Rounded LOAD Button (y = 402..446)
        REAL loadX = rx + (rw - 260.0f) * 0.5f;
        REAL loadY = 402.0f;
        FillRoundBox(g, loadX - 4.0f, loadY - 4.0f, 268.0f, 52.0f, 14.0f, ThColor(45));
        FillRoundBox(g, loadX, loadY, 260.0f, 44.0f, 11.0f, ThColor());
        DrawGdiPlusText(g, gLoadBtnText, &fBold, loadX, loadY, 260.0f, 44.0f, Color(255, 8, 12, 20), StringAlignmentCenter);
    } else {
        // When user has 0 products licensed yet
        DrawRoundCard(g, rx, 210.0f, rw, 220.0f, 18.0f, Color(165, 16, 15, 26), Color(24, 255, 255, 255), 1.0f);
        DrawGdiPlusText(g, L"NO ACTIVE GAME SUBSCRIPTION", &fBold, rx + 20.0f, 265.0f, rw - 40.0f, 26.0f, ThColor(), StringAlignmentCenter);
        DrawGdiPlusText(g, L"Click [+ ACTIVATE ANOTHER LICENCE] on the bottom-left and enter your key", &fReg, rx + 20.0f, 300.0f, rw - 40.0f, 24.0f, Color(255, 160, 175, 200), StringAlignmentCenter);
        DrawGdiPlusText(g, L"to unlock your game product and start the loader pipeline.", &fReg, rx + 20.0f, 326.0f, rw - 40.0f, 24.0f, Color(255, 160, 175, 200), StringAlignmentCenter);
    }

    // ACTIVITY Console Card (Bottom Right)
    REAL actY = 486.0f;
    REAL actH = (REAL)kWinH - actY - 22.0f;
    DrawGdiPlusText(g, L"ACTIVITY", &fSmall, rx, actY - 22.0f, 100.0f, 18.0f, Color(255, 130, 145, 170));
    DrawGdiPlusText(g, std::to_wstring(gActivityLogs.size()) + L" lines", &fSmall, rx, actY - 22.0f, rw, 18.0f, Color(255, 110, 125, 150), StringAlignmentFar);

    DrawRoundCard(g, rx, actY, rw, actH, 16.0f, Color(230, 10, 11, 20), Color(24, 255, 255, 255), 1.0f);
    int maxLines = (int)(actH - 16.0f) / 22;
    int startIdx = std::max(0, (int)gActivityLogs.size() - maxLines);
    for (int i = startIdx; i < (int)gActivityLogs.size(); i++) {
        REAL ly = actY + 10.0f + (i - startIdx) * 22.0f;
        SolidBrush dotBr(gActivityLogs[i].isGood ? Color(255, 52, 211, 153) : Color(255, 244, 63, 94));
        g.FillEllipse(&dotBr, rx + 14.0f, ly + 6.0f, 6.0f, 6.0f);
        DrawGdiPlusText(g, gActivityLogs[i].timeStr, &fMono, rx + 28.0f, ly, 75.0f, 18.0f, Color(255, 100, 116, 139));
        DrawGdiPlusText(g, gActivityLogs[i].text,    &fMono, rx + 108.0f, ly, rw - 120.0f, 18.0f, Color(255, 215, 225, 240));
    }
}

// ---------------- Button Actions ----------------
static void DoAuthRequest(bool isRegister)
{
    if (gUsernameInput.empty() || gPasswordInput.empty()) {
        gAuthStatus      = L"Please enter both a username and password.";
        gAuthStatusError = true;
        return;
    }

    if (!EnsureServerRunning()) {
        gScreen          = ScreenMode::Auth;
        gAuthStatus      = L"Could not connect to MARSServer. Make sure server is online!";
        gAuthStatusError = true;
        return;
    }

    std::string body = "{\"username\":\"" + WideToUtf8(gUsernameInput) +
                       "\",\"password\":\"" + WideToUtf8(gPasswordInput) +
                       "\",\"hwid\":\"" + WideToUtf8(gMachineHwid) +
                       "\",\"mobo\":\"" + WideToUtf8(gMotherboardName) + "\"}";
    std::string resp;
    if (!HttpRequest(L"POST", isRegister ? L"/api/register" : L"/api/login", body, &resp)) {
        gScreen          = ScreenMode::Auth;
        gAuthStatus      = L"Connection to MARSServer failed.";
        gAuthStatusError = true;
        return;
    }

    if (JsonGetBool(resp, "banned")) {
        gScreen    = ScreenMode::Banned;
        gBanReason = JsonGetString(resp, "message");
        return;
    }

    if (!JsonGetBool(resp, "ok")) {
        gScreen          = ScreenMode::Auth;
        std::wstring msg = JsonGetString(resp, "message");
        gAuthStatus      = msg.empty() ? L"Authentication failed." : msg;
        gAuthStatusError = true;
        return;
    }

    gLoggedUser = JsonGetString(resp, "username");
    SaveRememberedSession(gLoggedUser, gPasswordInput);
    ParseProductsFromJson(resp);

    gScreen        = ScreenMode::Dashboard;
    gPipeHwid      = 1;
    gPipeLicence   = gProducts.empty() ? 0 : 1;
    gPipeDriverVer = 0;
    gPipeInject    = 0;
    gLoadBtnText   = L"LOAD";

    gActivityLogs.clear();
    AddActivity(L"Ready.", true);
}

static void DoRedeemKey()
{
    if (gRedeemKeyInput.empty()) return;
    std::string body = "{\"username\":\"" + WideToUtf8(gLoggedUser) +
                       "\",\"hwid\":\"" + WideToUtf8(gMachineHwid) +
                       "\",\"key\":\"" + WideToUtf8(gRedeemKeyInput) + "\"}";
    std::string resp;
    if (HttpRequest(L"POST", L"/api/redeem", body, &resp)) {
        std::wstring msg = JsonGetString(resp, "message");
        bool ok = JsonGetBool(resp, "ok");
        AddActivity(msg, ok);
        if (ok) {
            ParseProductsFromJson(resp);
            gPipeLicence   = 1;
            gShowRedeemBox = false;
            gRedeemKeyInput.clear();
        }
    }
}

static bool VerifyLicenseBeforeInject(const std::wstring& prodId, std::wstring* outErr)
{
    std::string resp;
    std::wstring url = L"/api/verify_inject?username=" + gLoggedUser + L"&hwid=" + gMachineHwid + L"&product=" + prodId;
    if (!HttpRequest(L"GET", url, "", &resp)) {
        if (outErr) *outErr = L"Cannot reach license server.";
        return false;
    }
    if (!JsonGetBool(resp, "ok")) {
        if (resp.find("\"products\":") != std::string::npos) {
            ParseProductsFromJson(resp);
        }
        std::wstring msg = JsonGetString(resp, "message");
        if (outErr) *outErr = msg.empty() ? L"License key is invalid or deleted." : msg;
        return false;
    }
    return true;
}

static void StartLoadPipeline(HWND hwnd)
{
    if (gProducts.empty() || gIsLoadingPipe) return;
    std::wstring errMsg;
    if (!VerifyLicenseBeforeInject(gProducts[gSelectedProd].id, &errMsg)) {
        gPipeInject  = 2;
        gLoadBtnText = L"LICENSE INVALID";
        AddActivity(errMsg, false);
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    gIsLoadingPipe    = true;
    gPipeAnimStep     = 1;
    gPipeDriverVer    = 0;
    gPipeInject       = 0;
    gWaitingForSteam  = false;
    gSteamWaitStart   = 0;
    gWaitStartTick    = 0;
    gGameDetectedTick = 0;
    gLoadBtnText      = L"STARTING...";
    InvalidateRect(hwnd, nullptr, FALSE);
}

static void OnPipelineTimer(HWND hwnd)
{
    if (!gIsLoadingPipe) return;
    gPipeAnimStep++;

    // Step 1: Check / Auto-Launch Steam & Mark Driver/Engine Step Ready
    if (gPipeAnimStep == 3) {
        const ProductInfo& prod = gProducts[gSelectedProd];
        bool launchedSteamNow = false;
        if (prod.id == L"RON" || prod.id == L"REPO" || prod.id == L"BTD6") {
            EnsureSteamRunningForProduct(hwnd, prod.name, &launchedSteamNow);
        }
        if (launchedSteamNow && FindRunningGamePid(prod.id, nullptr) == 0) {
            gWaitingForSteam  = true;
            gSteamWaitStart   = GetTickCount();
            gLoadBtnText      = L"STARTING STEAM...";
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        gPipeDriverVer    = 1;
        gWaitStartTick    = GetTickCount();
        gGameDetectedTick = 0;
        gLoadBtnText      = L"LAUNCH GAME NOW (60s)";
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    // Step 1b: Wait briefly for cold-launched Steam to finish initializing in background
    if (gPipeAnimStep > 3 && gWaitingForSteam) {
        const ProductInfo& prod = gProducts[gSelectedProd];
        DWORD steamElapsedMs = GetTickCount() - gSteamWaitStart;
        bool gameAlreadyUp = (FindRunningGamePid(prod.id, nullptr) != 0);
        bool steamReady = IsSteamReadyInBackground(steamElapsedMs);
        if (gameAlreadyUp || steamReady || steamElapsedMs >= 18000) {
            gWaitingForSteam  = false;
            gPipeDriverVer    = 1;
            gWaitStartTick    = GetTickCount();
            gGameDetectedTick = 0;
            if (!gameAlreadyUp) {
                if (steamReady) {
                    AddActivity(L"Steam is running in background — waiting for " + prod.name + L"...", true);
                } else {
                    AddActivity(L"Steam still starting — launch " + prod.name + L" once Steam is ready.", false);
                }
            }
            gLoadBtnText = L"LAUNCH GAME NOW (60s)";
            InvalidateRect(hwnd, nullptr, FALSE);
        } else {
            int sec = (int)(steamElapsedMs / 1000) + 1;
            wchar_t sBuf[64];
            swprintf_s(sBuf, L"STARTING STEAM (%ds)", sec);
            if (gLoadBtnText != sBuf) {
                gLoadBtnText = sBuf;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return;
    }

    // Step 2: 60-Second Countdown Waiting for User to Launch the Game (Never auto-launches game!)
    if (gPipeAnimStep > 3) {
        const ProductInfo& prod = gProducts[gSelectedProd];
        std::wstring gameExe;
        DWORD pid = FindRunningGamePid(prod.id, &gameExe);

        if (pid == 0) {
            DWORD elapsedSec = (GetTickCount() - gWaitStartTick) / 1000;
            if (elapsedSec >= 60) {
                gPipeInject    = 2;
                gLoadBtnText   = L"TIMED OUT (CLICK LOAD)";
                AddActivity(L"60s timer expired — " + prod.name + L" was not launched.", false);
                gIsLoadingPipe = false;
                InvalidateRect(hwnd, nullptr, FALSE);
                return;
            }
            int remSec = 60 - (int)elapsedSec;
            wchar_t btnBuf[64];
            swprintf_s(btnBuf, L"LAUNCH GAME NOW (%ds)", remSec);
            if (gLoadBtnText != btnBuf) {
                gLoadBtnText = btnBuf;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return;
        }

        // Game process detected! Verify version (for RoN) & wait ~3s for engine viewport if just started
        if (gGameDetectedTick == 0) {
            gGameDetectedTick = GetTickCount();
            if (prod.id == L"RON") {
                DWORD stamp = 0, sz = 0;
                if (!gameExe.empty() && ReadPeFingerprint(gameExe, &stamp, &sz)) {
                    if (stamp != 0xF22D401F || sz != 0x096E8000) {
                        gPipeDriverVer = 2;
                        gPipeInject    = 2;
                        gLoadBtnText   = L"VERSION MISMATCH";
                        AddActivity(L"Game version mismatch! Expected build 5.3.2 (0xF22D401F).", false);
                        gIsLoadingPipe = false;
                        InvalidateRect(hwnd, nullptr, FALSE);
                        return;
                    }
                }
            }
            gLoadBtnText = L"INJECTING...";
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }

        // Give the game 3 seconds to finish creating its window before injecting
        DWORD settleMs = 3000;
        if (GetTickCount() - gGameDetectedTick < settleMs) {
            return;
        }

        std::wstring licErr;
        if (!VerifyLicenseBeforeInject(prod.id, &licErr)) {
            gPipeInject    = 2;
            gLoadBtnText   = L"LICENSE INVALID";
            AddActivity(licErr, false);
            gIsLoadingPipe = false;
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }

        SaveAutoLoadConfigChoice();
        std::wstring modName;
        std::wstring dllPath = PrepareMarsDllPayload(prod.id, &modName);
        if (InjectMarsDll(pid, dllPath, modName.c_str())) {
            gPipeInject    = 1;
            gLoadBtnText   = L"INJECTED — CLOSING LOADER...";
            AddActivity(L"MARS In-Game Menu loaded! Auto-closing loader...", true);
            gIsLoadingPipe = false;
            InvalidateRect(hwnd, nullptr, FALSE);
            Sleep(550);
            PostQuitMessage(0);
            return;
        } else {
            gPipeInject    = 2;
            gLoadBtnText   = L"INJECT FAILED";
            AddActivity(L"Failed to inject into game process.", false);
        }
        gIsLoadingPipe = false;
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

// ---------------- Window Procedure ----------------
static bool PtInBox(POINT pt, int x, int y, int w, int h)
{
    return (pt.x >= x && pt.x <= x + w && pt.y >= y && pt.y <= y + h);
}

static void RenderLayeredFrame(HWND hwnd)
{
    if (!hwnd || !IsWindow(hwnd)) return;

    HDC hdcScreen = GetDC(nullptr);
    HDC memDC = CreateCompatibleDC(hdcScreen);

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = gActualW;
    bmi.bmiHeader.biHeight      = -gActualH; // top-down
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* pvBits = nullptr;
    HBITMAP dibBmp = CreateDIBSection(hdcScreen, &bmi, DIB_RGB_COLORS, &pvBits, nullptr, 0);
    if (dibBmp && pvBits) {
        ZeroMemory(pvBits, (size_t)gActualW * (size_t)gActualH * 4);
        HGDIOBJ oldBmp = SelectObject(memDC, dibBmp);

        DrawLoaderUI(hwnd, memDC);

        RECT rcWnd{};
        GetWindowRect(hwnd, &rcWnd);
        POINT ptDst = { rcWnd.left, rcWnd.top };
        SIZE  szWnd = { gActualW, gActualH };
        POINT ptSrc = { 0, 0 };
        BLENDFUNCTION bf{};
        bf.BlendOp             = AC_SRC_OVER;
        bf.SourceConstantAlpha = 255;
        bf.AlphaFormat         = AC_SRC_ALPHA;

        UpdateLayeredWindow(hwnd, hdcScreen, &ptDst, &szWnd, memDC, &ptSrc, 0, &bf, ULW_ALPHA);

        SelectObject(memDC, oldBmp);
        DeleteObject(dibBmp);
    }
    DeleteDC(memDC);
    ReleaseDC(nullptr, hdcScreen);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
        case WM_CREATE:
            SetTimer(hwnd, 1, 45, nullptr);
            RenderLayeredFrame(hwnd);
            return 0;

        case WM_TIMER:
            UpdateLoaderStars();
            gAnimTickCounter++;
            if (gAnimTickCounter % 4 == 0) {
                OnPipelineTimer(hwnd);
            }
            RenderLayeredFrame(hwnd);
            return 0;

        case WM_CHAR: {
            wchar_t ch = (wchar_t)wParam;
            if (ch == L'\r') {
                if (gScreen == ScreenMode::Auth) {
                    DoAuthRequest(false);
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else if (gScreen == ScreenMode::Dashboard && gShowRedeemBox) {
                    DoRedeemKey();
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            if (ch == L'\t') {
                if (gScreen == ScreenMode::Auth) {
                    gFocusedField = (gFocusedField == 0) ? 1 : 0;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            // Ctrl+V Paste
            if (ch == 22) {
                std::wstring clip = ReadClipboardText(hwnd);
                if (gScreen == ScreenMode::Dashboard && gFocusedField == 2) {
                    gRedeemKeyInput = clip;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }

            std::wstring* target = nullptr;
            if (gScreen == ScreenMode::Auth) {
                target = (gFocusedField == 0) ? &gUsernameInput : &gPasswordInput;
            } else if (gScreen == ScreenMode::Dashboard && gShowRedeemBox && gFocusedField == 2) {
                target = &gRedeemKeyInput;
            }

            if (target) {
                if (ch == L'\b') {
                    if (!target->empty()) target->pop_back();
                } else if (ch >= 32 && ch < 127 && target->size() < 40) {
                    target->push_back(ch);
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MARS_AUTOLOGIN: {
            if ((gScreen == ScreenMode::Loading || gScreen == ScreenMode::Auth) && !gUsernameInput.empty() && !gPasswordInput.empty()) {
                DoAuthRequest(false);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONDOWN: {
            POINT pt = {
                (LONG)((short)LOWORD(lParam) / gUiScale),
                (LONG)((short)HIWORD(lParam) / gUiScale)
            };

            // Top-Right Close / Minimize / Logout / 10 Theme Swatches
            if (PtInBox(pt, kWinW - 46, 18, 28, 28)) { PostQuitMessage(0); return 0; }
            if (PtInBox(pt, kWinW - 76, 18, 28, 28)) { ShowWindow(hwnd, SW_MINIMIZE); return 0; }
            if (PtInBox(pt, 196, 22, 196, 26)) {
                if (InterlockedCompareExchange(&gServerState, 0, 0) != 1) {
                    InterlockedExchange(&gServerState, 0);
                    CreateThread(nullptr, 0, ServerRetryThread, nullptr, 0, nullptr);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            if (gScreen == ScreenMode::Dashboard && PtInBox(pt, kWinW - 110, 18, 28, 28)) {
                ClearRememberedSession();
                gIsLoadingPipe = false;
                gWaitingForSteam = false;
                gLoadBtnText = L"LOAD";
                gScreen = ScreenMode::Auth;
                gPasswordInput.clear();
                gAuthStatus = L"Signed out.";
                gAuthStatusError = false;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            for (int i = 0; i < kThemeCount; i++) {
                if (PtInBox(pt, (kWinW - 382) + i * 25, 22, 22, 22)) {
                    gThemeIdx = i;
                    SaveSyncedTheme();
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
            }

            if (gScreen == ScreenMode::Loading) {
                int cw = 480, cx = (kWinW - cw) / 2, cy = 185;
                if (InterlockedCompareExchange(&gServerState, 0, 0) == 2) {
                    if (PtInBox(pt, cx + 44, cy + 216, 188, 42)) {
                        InterlockedExchange(&gServerState, 0);
                        SetLoadingStatus(L"Connecting to Server...", L"Establishing secure connection...", -1.0f);
                        CreateThread(nullptr, 0, ServerRetryThread, nullptr, 0, nullptr);
                        InvalidateRect(hwnd, nullptr, FALSE);
                        return 0;
                    }
                    if (PtInBox(pt, cx + 248, cy + 216, 188, 42)) {
                        gAutoLoginAttempted = true;
                        gScreen = ScreenMode::Auth;
                        InvalidateRect(hwnd, nullptr, FALSE);
                        return 0;
                    }
                }
            } else if (gScreen == ScreenMode::Banned) {
                if (PtInBox(pt, 390, 452, 240, 42)) {
                    std::string resp;
                    if (HttpRequest(L"GET", L"/api/status?hwid=" + gMachineHwid, "", &resp) && !JsonGetBool(resp, "banned")) {
                        gScreen = ScreenMode::Auth;
                        gAuthStatus = L"Your HWID has been unbanned! You may sign in now.";
                        gAuthStatusError = false;
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
            } else if (gScreen == ScreenMode::Auth) {
                int cw = 460;
                int cx = (kWinW - cw) / 2;
                int cy = 112;
                if (PtInBox(pt, cx + 32, cy + 184, cw - 64, 44)) { gFocusedField = 0; InvalidateRect(hwnd, nullptr, FALSE); return 0; }
                if (PtInBox(pt, cx + 32, cy + 266, cw - 64, 44)) { gFocusedField = 1; InvalidateRect(hwnd, nullptr, FALSE); return 0; }
                if (PtInBox(pt, cx + 32, cy + 336, cw - 64, 44)) { DoAuthRequest(false); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
                if (PtInBox(pt, cx + 32, cy + 394, cw - 64, 44)) { DoAuthRequest(true);  InvalidateRect(hwnd, nullptr, FALSE); return 0; }
            } else if (gScreen == ScreenMode::Dashboard) {
                float startY = 194.0f, stepY = 72.0f, cardH = 64.0f;
                GetSidebarCardLayout(gProducts.size(), gShowRedeemBox, startY, stepY, cardH);
                for (size_t i = 0; i < gProducts.size(); i++) {
                    if (PtInBox(pt, 30, (int)(startY + (float)i * stepY), 266, (int)cardH)) {
                        gSelectedProd = (int)i;
                        InvalidateRect(hwnd, nullptr, FALSE);
                        return 0;
                    }
                }
                if (PtInBox(pt, 30, 554, 266, 42)) {
                    gShowRedeemBox = !gShowRedeemBox;
                    if (gShowRedeemBox) gFocusedField = 2;
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                if (PtInBox(pt, 30, 606, 266, 38)) {
                    ClearRememberedSession();
                    gIsLoadingPipe = false;
                    gWaitingForSteam = false;
                    gLoadBtnText = L"LOAD";
                    gScreen = ScreenMode::Auth;
                    gPasswordInput.clear();
                    gAuthStatus = L"Signed out.";
                    gAuthStatusError = false;
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                if (gShowRedeemBox) {
                    if (PtInBox(pt, 40, 450, 246, 36)) { gFocusedField = 2; InvalidateRect(hwnd, nullptr, FALSE); return 0; }
                    if (PtInBox(pt, 40, 496, 246, 32)) { DoRedeemKey(); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
                }
                int rx = 355, rw = kWinW - rx - 35;
                if (!gProducts.empty()) {
                    // LOAD Button
                    int loadX = rx + (rw - 260) / 2;
                    if (PtInBox(pt, loadX, 402, 260, 44)) {
                        StartLoadPipeline(hwnd);
                        return 0;
                    }
                }
            }

            if (pt.y < 76) {
                ReleaseCapture();
                SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                return 0;
            }
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            ValidateRect(hwnd, nullptr);
            RenderLayeredFrame(hwnd);
            return 0;
        }

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nCmdShow)
{
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 4 && wcscmp(argv[1], L"--finish-update") == 0) {
        DWORD oldPid = (DWORD)_wtoi(argv[2]);
        std::wstring targetExe = argv[3];
        std::wstring selfExe = GetOwnExePath();
        LocalFree(argv);

        if (oldPid != 0 && oldPid != GetCurrentProcessId()) {
            HANDLE hOld = OpenProcess(SYNCHRONIZE, FALSE, oldPid);
            if (hOld) {
                WaitForSingleObject(hOld, 10000);
                CloseHandle(hOld);
            }
        }

        bool copied = false;
        for (int attempt = 0; attempt < 40; attempt++) {
            if (CopyFileW(selfExe.c_str(), targetExe.c_str(), FALSE)) {
                copied = true;
                break;
            }
            Sleep(100);
        }

        if (copied) {
            LaunchProcessWithFallback(targetExe, L"--cleanup-update \"" + selfExe + L"\"");
            return 0;
        }

        std::wstring msg = L"Failed to update MARSLoader.exe at:\n" + targetExe +
                           L"\n\nPlease close any open MARSLoader windows and replace it manually with:\n" + selfExe;
        MessageBoxW(nullptr, msg.c_str(), L"MARS Updater", MB_ICONERROR | MB_OK);
        return 1;
    }

    if (argv && argc >= 3 && wcscmp(argv[1], L"--cleanup-update") == 0) {
        std::wstring oldTemp = argv[2];
        for (int i = 0; i < 20; i++) {
            if (DeleteFileW(oldTemp.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND) break;
            Sleep(50);
        }
    }
    if (argv) LocalFree(argv);

    DeleteFileW((GetLocalMarsDir() + L"\\MARSLoader_update.exe").c_str());
    gIsHostDir = !ResolveLocalServerScript().empty();

    // Enable Per-Monitor DPI awareness so Windows DWM never blurs/upscales the layered window
    using fn_SetDpiCtx = BOOL(WINAPI*)(HANDLE);
    auto pSetDpiCtx = reinterpret_cast<fn_SetDpiCtx>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext"));
    if (pSetDpiCtx) {
        pSetDpiCtx(reinterpret_cast<HANDLE>(-4)); // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
    } else {
        SetProcessDPIAware();
    }

    ULONG_PTR gdiplusToken = 0;
    GdiplusStartupInput gdiplusStartupInput;
    GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, nullptr);

    gMachineHwid = ComputeMachineHWID();
    EnableDebugPrivilege();
    LoadSyncedTheme();
    SaveSyncedTheme();
    LoadAutoLoadConfigChoice();

    CreateThread(nullptr, 0, SecurityWatchdogThread, nullptr, 0, nullptr);

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.hIcon         = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    wc.hIconSm       = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR));
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"MARSLoaderMainWnd";
    RegisterClassExW(&wc);

    int scrW = GetSystemMetrics(SM_CXSCREEN);
    int scrH = GetSystemMetrics(SM_CYSCREEN);
    float maxScaleW = (scrW * 0.92f) / (float)kWinW;
    float maxScaleH = (scrH * 0.92f) / (float)kWinH;
    gUiScale = std::max(1.0f, std::min(1.50f, std::min(maxScaleW, maxScaleH)));
    gActualW = (int)(kWinW * gUiScale + 0.5f);
    gActualH = (int)(kWinH * gUiScale + 0.5f);
    gMainHwnd = CreateWindowExW(
        WS_EX_APPWINDOW | WS_EX_LAYERED,
        wc.lpszClassName,
        L"MARS Loader",
        WS_POPUP | WS_VISIBLE,
        (scrW - gActualW) / 2, (scrH - gActualH) / 2, gActualW, gActualH,
        nullptr, nullptr, hInst, nullptr);

    if (gMainHwnd) {
        if (wc.hIcon)   SendMessageW(gMainHwnd, WM_SETICON, ICON_BIG,   reinterpret_cast<LPARAM>(wc.hIcon));
        if (wc.hIconSm) SendMessageW(gMainHwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(wc.hIconSm));
    }

    // True Per-Pixel Anti-Aliased Translucent Black Glass (Zero Jagged Corners)
    RenderLayeredFrame(gMainHwnd);

    ShowWindow(gMainHwnd, nCmdShow);
    UpdateWindow(gMainHwnd);

    // Auto-check & auto-start MARSServer on launch + keep status pill live
    CreateThread(nullptr, 0, ServerMonitorThread, nullptr, 0, nullptr);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    CleanupMarsLogoBitmaps();
    GdiplusShutdown(gdiplusToken);
    return 0;
}
