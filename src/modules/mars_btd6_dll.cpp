// MARS_BTD6.dll - MARS Obsidian Frosted Glass In-Game Dashboard for Bloons TD 6 (Unity 6 IL2CPP)
// Features:
//  - B1 Imperial Corona emblem + Obsidian Frosted Glass UI (920 x 580)
//  - 10 Theme Presets + Animated Chroma RGB Wave (Synced via %TEMP%\mars_theme.cfg)
//  - Ambient Floating Starfield + Adjustable Opacity & UI Scale + Hover Tooltips
//  - Full DXGI (DX11 + D3D11On12 DX12 fallback) + Unity HWND WndProc Hook
//  - Dynamic IL2CPP reflection + Main-thread Game::Update execution + RIP-safe x64 detours
//  - 5 Categories: Match & Eco, Towers & Combat, Bloons & Waves, Account Unlocks, Config & Keys
//  - 5 Config Profile Slots (%TEMP%\mars_config_slot_N_btd6.cfg) + Custom Any-Key Rebinds

#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <Windows.h>
#include <TlHelp32.h>
#include <objidl.h>
#include <gdiplus.h>
#include <d3d11.h>
#include <d3d12.h>
#include <d3d11on12.h>
#include <dxgi1_4.h>
#include <d3dcompiler.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")

using namespace Gdiplus;

#ifndef D3D11_SDK_VERSION
#define D3D11_SDK_VERSION 7
#endif

// Type definitions for optional D3D11On12 / D3D12 dynamic loading
typedef HRESULT(WINAPI* PFN_D3D11ON12_CREATE_DEVICE)(
    IUnknown* pDevice, UINT Flags, CONST D3D_FEATURE_LEVEL* pFeatureLevels,
    UINT FeatureLevels, IUnknown* CONST* ppCommandQueues, UINT NumQueues,
    UINT NodeMask, ID3D11Device** ppDevice, ID3D11DeviceContext** ppImmediateContext,
    D3D_FEATURE_LEVEL* pChosenFeatureLevel);

typedef HRESULT(WINAPI* PFN_D3D12_CREATE_DEVICE)(
    IUnknown* pAdapter, D3D_FEATURE_LEVEL MinimumFeatureLevel, REFIID riid, void** ppDevice);

// ============================================================================
// LOGGING & LIFECYCLE
// ============================================================================
static HMODULE gSelfModule = nullptr;
static std::atomic<bool> gUnloading{ false };
static std::atomic<bool> gUnloadRequested{ false };
static CRITICAL_SECTION gLogCs;
static bool gLogCsInit = false;

static std::wstring GetMarsLogDir()
{
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    std::wstring dir = (n > 0 && n < MAX_PATH - 16) ? buf : L"C:\\Temp";
    dir += L"\\MARS";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

static void MarsLog(const char* fmt, ...)
{
    if (!gLogCsInit) return;
    EnterCriticalSection(&gLogCs);
    std::wstring path = GetMarsLogDir() + L"\\mars_btd6.log";
    FILE* f = _wfopen(path.c_str(), L"a");
    if (f) {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        fprintf(f, "[%02d:%02d:%02d.%03d] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
        va_list ap;
        va_start(ap, fmt);
        vfprintf(f, fmt, ap);
        va_end(ap);
        fprintf(f, "\n");
        fclose(f);
    }
    LeaveCriticalSection(&gLogCs);
}

// ============================================================================
// 10 MARS THEMES (Synced with MARSLoader & Existing Game Builds)
// ============================================================================
struct MarsTheme {
    const wchar_t* name;
    float r, g, b;
};

static constexpr int kNumThemes = 10;
static constexpr MarsTheme kThemes[kNumThemes] = {
    { L"MARS Violet",      0.55f, 0.36f, 0.96f }, // 0: #8B5CF6
    { L"Cyber Cyan",       0.13f, 0.83f, 0.93f }, // 1: #22D3EE
    { L"MARS Crimson",     0.96f, 0.25f, 0.37f }, // 2: #F43F5E
    { L"Neon Magenta",     0.93f, 0.28f, 0.60f }, // 3: #EC4899
    { L"Tactical Emerald", 0.06f, 0.73f, 0.51f }, // 4: #10B981
    { L"Solar Gold",       0.96f, 0.62f, 0.04f }, // 5: #F59E0B
    { L"Electric Blue",    0.23f, 0.51f, 0.96f }, // 6: #3B82F6
    { L"Blood Orange",     0.98f, 0.45f, 0.09f }, // 7: #F97316
    { L"Mint Frost",       0.18f, 0.83f, 0.75f }, // 8: #2DD4BF
    { L"Chroma RGB Wave",  0.66f, 0.33f, 0.97f }, // 9: Animated Rainbow Wave
};

static int   gThemeIdx  = 0;
static float gMenuAlpha = 0.86f;
static float gUiScale   = 1.30f;

// ============================================================================
// FEATURE STATE & TELEMETRY
// ============================================================================
static bool  gMenu = true;
static int   gTab  = 0; // 0=Match&Eco, 1=Towers, 2=Bloons, 3=Unlocks, 4=Config

// Match & Eco
static bool  gInfCash        = false;
static float gTargetCash     = 250000.0f;
static bool  gGodMode        = false;
static bool  gAutoStart      = false;
static bool  gSpeedEnabled   = false;
static float gSpeedMult      = 5.0f;

// Towers & Combat
static bool  gInstantCooldowns = false;
static bool  gFreeTowers       = false;
static bool  gFreeUpgrades     = false;
static bool  gPlaceAnywhere    = false;
static bool  gRapidFire        = false;
static float gFireRateMult     = 4.0f;
static bool  gDmgBoost         = false;
static float gDmgMult          = 5.0f;
static bool  gOneShot          = false;
static bool  gInfRange         = false;
static bool  gPopAllTypes      = false; // Camo + Lead + Black + White + Purple + Frozen

// Bloons & Waves
static bool  gFreezeBloons     = false;
static bool  gSlowBloons       = false;
static float gSlowPct          = 0.65f; // 65% slow
static bool  gStripTraits      = false; // Strip Camo / Regrow / Fortified
static bool  gCashMultEnabled  = false;
static float gCashMult         = 3.0f;
static int   gSpawnCount       = 3;

// Keybinds
static int   gKeyMenu          = VK_INSERT;
static int   gKeyPopBloons     = VK_F6;
static int   gKeyAbilities     = VK_F7;
static int   gKeySpeedToggle   = VK_F8;
static int   gKeyAddCash       = VK_F9;
static int   gKeyUnload        = VK_END;
static int   gRebindingIdx     = -1; // -1 none, 0..5

// Config Slots
static int   gSelectedCfgSlot  = 0;
static int   gStartupCfgSlot   = -1;
static std::wstring gCfgStatus = L"Select a profile slot to Save or Load";
static const wchar_t* kConfigSlotNames[5] = {
    L"Slot 1 — Casual / Legit Helper",
    L"Slot 2 — Sandbox God Overdrive",
    L"Slot 3 — Fast XP & Cash Farm",
    L"Slot 4 — Custom Profile A",
    L"Slot 5 — Custom Profile B"
};

// Action Queue (Executed safely on Unity's main thread inside Game::Update)
enum ActionKind {
    ACT_NONE = 0,
    ACT_ADD_CASH,
    ACT_SET_LIVES_99K,
    ACT_SET_ROUND,
    ACT_DELTA_ROUND,
    ACT_START_ROUND,
    ACT_TOGGLE_SANDBOX,
    ACT_WIN_MATCH,
    ACT_DESTROY_BLOONS,
    ACT_ACTIVATE_ABILITIES,
    ACT_RESET_COOLDOWNS,
    ACT_SELL_ALL_TOWERS,
    ACT_SPAWN_BLOON,
    ACT_ADD_MONKEY_MONEY,
    ACT_ADD_TROPHIES,
    ACT_ADD_KNOWLEDGE,
    ACT_ADD_PLAYER_XP,
    ACT_ADD_ALL_TOWER_XP,
    ACT_UNLOCK_TOWERS_HEROES,
    ACT_UNLOCK_UPGRADES,
    ACT_UNLOCK_KNOWLEDGE,
    ACT_UNLOCK_MAPS,
    ACT_UNLOCK_ALL,
    ACT_SAVE_PROFILE,
};

struct PendingAction {
    ActionKind kind;
    int iArg;
    double dArg;
    char sArg[64];
};

static std::mutex gActionMtx;
static std::vector<PendingAction> gActionQueue;

static void EnqueueAction(ActionKind kind, int iArg = 0, double dArg = 0.0, const char* s = nullptr)
{
    PendingAction pa{};
    pa.kind = kind;
    pa.iArg = iArg;
    pa.dArg = dArg;
    if (s) strncpy(pa.sArg, s, sizeof(pa.sArg) - 1);
    std::lock_guard<std::mutex> lk(gActionMtx);
    gActionQueue.push_back(pa);
}

// Live Telemetry (Updated cleanly on main thread, read by UI thread)
struct LiveTelemetry {
    bool inMatch;
    double cash;
    float health;
    float shield;
    int round;
    int activeBloons;
    int towerCount;
    bool isSandbox;
    double monkeyMoney;
    double trophies;
    double knowledgePts;
};
static LiveTelemetry gStats{};

// Toast Status Banner
static std::wstring gToastText = L"MARS BTD6 Injected — Press [INS] to Toggle";
static ULONGLONG gToastUntil = 0;

static void ShowToast(const std::wstring& msg, DWORD ms = 3200)
{
    gToastText = msg;
    gToastUntil = GetTickCount64() + ms;
}

// ============================================================================
// WINDOW / OVERLAY GEOMETRY, STARS, TOOLTIPS, THEME & CONFIG FILES
// ============================================================================
static double gWinX = 90.0;
static double gWinY = 70.0;
static constexpr int kBaseW = 920;
static constexpr int kBaseH = 580;
static constexpr double kSideW   = 200.0;
static constexpr double kTopBarH = 62.0;

static int gViewportW = 1920;
static int gViewportH = 1080;
static double gMouseX = 0.0;
static double gMouseY = 0.0;
static bool gMouseDown = false;
static bool gPrevMouseDown = false;
static bool gClickEdge = false;
static bool gDraggingWin = false;
static double gDragOffX = 0.0;
static double gDragOffY = 0.0;
static int gDraggingSlider = -1;
static std::atomic<bool> gUiDirty{ true };
static std::wstring gTooltipText;

struct StarParticle { double rx, ry, vx, vy, sz; float alpha; };
static StarParticle gStars[32];
static bool gStarsInit = false;

static void InitStars()
{
    if (gStarsInit) return;
    unsigned int seed = 0xB7D61337u;
    for (int i = 0; i < 32; i++) {
        seed = seed * 1664525u + 1013904223u;
        gStars[i].rx = kSideW + 10.0 + (seed % (int)(kBaseW - kSideW - 24));
        seed = seed * 1664525u + 1013904223u;
        gStars[i].ry = kTopBarH + 10.0 + (seed % (int)(kBaseH - kTopBarH - 24));
        gStars[i].vx = ((int)(seed % 11) - 5) * 0.08;
        gStars[i].vy = -0.14 - (double)(seed % 8) * 0.025;
        gStars[i].sz = 1.6 + (double)(seed % 3) * 0.7;
        gStars[i].alpha = 0.20f + (float)(seed % 42) / 100.0f;
    }
    gStarsInit = true;
}

static std::wstring GetTempDirStr()
{
    wchar_t buf[MAX_PATH] = {};
    DWORD len = GetTempPathW(MAX_PATH, buf);
    if (len > 0 && len < MAX_PATH) return std::wstring(buf);
    return L"C:\\Windows\\Temp\\";
}

static void SaveThemeConfig()
{
    std::wstring path = GetTempDirStr() + L"mars_theme.cfg";
    FILE* f = _wfopen(path.c_str(), L"w");
    if (f) { fprintf(f, "%d\n", gThemeIdx); fclose(f); }
}

static void LoadThemeConfig()
{
    std::wstring path = GetTempDirStr() + L"mars_theme.cfg";
    FILE* f = _wfopen(path.c_str(), L"r");
    if (f) {
        int idx = 0;
        if (fscanf_s(f, "%d", &idx) == 1 && idx >= 0 && idx < kNumThemes) gThemeIdx = idx;
        fclose(f);
    }
}

static std::wstring GetConfigSlotPath(int slot)
{
    return GetTempDirStr() + L"mars_config_slot_" + std::to_wstring(slot + 1) + L"_btd6.cfg";
}

static void SaveStartupPref()
{
    std::wstring path = GetTempDirStr() + L"mars_config_startup_btd6.cfg";
    FILE* f = _wfopen(path.c_str(), L"w");
    if (f) { fprintf(f, "%d\n", gStartupCfgSlot); fclose(f); }
}

static bool ConfigSlotExists(int slot)
{
    FILE* f = _wfopen(GetConfigSlotPath(slot).c_str(), L"r");
    if (f) { fclose(f); return true; }
    return false;
}

static bool SaveConfigSlot(int slot)
{
    if (slot < 0 || slot >= 5) return false;
    FILE* f = _wfopen(GetConfigSlotPath(slot).c_str(), L"w");
    if (!f) return false;
    fprintf(f, "theme=%d\n",         gThemeIdx);
    fprintf(f, "alpha=%.3f\n",       gMenuAlpha);
    fprintf(f, "uiscale=%.3f\n",     gUiScale);
    fprintf(f, "infcash=%d\n",       gInfCash ? 1 : 0);
    fprintf(f, "targetcash=%.1f\n",  gTargetCash);
    fprintf(f, "god=%d\n",           gGodMode ? 1 : 0);
    fprintf(f, "autostart=%d\n",     gAutoStart ? 1 : 0);
    fprintf(f, "speed=%d\n",         gSpeedEnabled ? 1 : 0);
    fprintf(f, "speedmult=%.2f\n",   gSpeedMult);
    fprintf(f, "instcd=%d\n",        gInstantCooldowns ? 1 : 0);
    fprintf(f, "freetowers=%d\n",    gFreeTowers ? 1 : 0);
    fprintf(f, "freeupg=%d\n",       gFreeUpgrades ? 1 : 0);
    fprintf(f, "placeany=%d\n",      gPlaceAnywhere ? 1 : 0);
    fprintf(f, "rapid=%d\n",         gRapidFire ? 1 : 0);
    fprintf(f, "firerate=%.2f\n",    gFireRateMult);
    fprintf(f, "dmgboost=%d\n",      gDmgBoost ? 1 : 0);
    fprintf(f, "dmgmult=%.2f\n",     gDmgMult);
    fprintf(f, "oneshot=%d\n",       gOneShot ? 1 : 0);
    fprintf(f, "infrange=%d\n",      gInfRange ? 1 : 0);
    fprintf(f, "popall=%d\n",        gPopAllTypes ? 1 : 0);
    fprintf(f, "freeze=%d\n",        gFreezeBloons ? 1 : 0);
    fprintf(f, "slow=%d\n",          gSlowBloons ? 1 : 0);
    fprintf(f, "slowpct=%.2f\n",     gSlowPct);
    fprintf(f, "striptraits=%d\n",   gStripTraits ? 1 : 0);
    fprintf(f, "cashmulton=%d\n",    gCashMultEnabled ? 1 : 0);
    fprintf(f, "cashmult=%.2f\n",    gCashMult);
    fprintf(f, "spawncnt=%d\n",      gSpawnCount);
    fprintf(f, "kmenu=%d\n",         gKeyMenu);
    fprintf(f, "kpop=%d\n",          gKeyPopBloons);
    fprintf(f, "kabil=%d\n",         gKeyAbilities);
    fprintf(f, "kspeed=%d\n",        gKeySpeedToggle);
    fprintf(f, "kcash=%d\n",         gKeyAddCash);
    fprintf(f, "kunload=%d\n",       gKeyUnload);
    fclose(f);
    gCfgStatus = L"Saved profile to " + std::wstring(kConfigSlotNames[slot]);
    ShowToast(L"Saved " + std::wstring(kConfigSlotNames[slot]));
    return true;
}

static bool LoadConfigSlot(int slot)
{
    if (slot < 0 || slot >= 5) return false;
    FILE* f = _wfopen(GetConfigSlotPath(slot).c_str(), L"r");
    if (!f) {
        gCfgStatus = L"Slot " + std::to_wstring(slot + 1) + L" is empty — Click SAVE first";
        return false;
    }
    char line[128]{};
    while (fgets(line, sizeof(line), f)) {
        int iv = 0; float fv = 0.0f;
        if      (sscanf_s(line, "theme=%d", &iv) == 1)      gThemeIdx = std::clamp(iv, 0, kNumThemes - 1);
        else if (sscanf_s(line, "alpha=%f", &fv) == 1)      gMenuAlpha = std::clamp(fv, 0.50f, 0.98f);
        else if (sscanf_s(line, "uiscale=%f", &fv) == 1)    gUiScale = std::clamp(fv, 0.80f, 1.50f);
        else if (sscanf_s(line, "infcash=%d", &iv) == 1)    gInfCash = (iv != 0);
        else if (sscanf_s(line, "targetcash=%f", &fv) == 1) gTargetCash = std::clamp(fv, 10000.0f, 10000000.0f);
        else if (sscanf_s(line, "god=%d", &iv) == 1)        gGodMode = (iv != 0);
        else if (sscanf_s(line, "autostart=%d", &iv) == 1)  gAutoStart = (iv != 0);
        else if (sscanf_s(line, "speed=%d", &iv) == 1)      gSpeedEnabled = (iv != 0);
        else if (sscanf_s(line, "speedmult=%f", &fv) == 1)  gSpeedMult = std::clamp(fv, 1.0f, 25.0f);
        else if (sscanf_s(line, "instcd=%d", &iv) == 1)     gInstantCooldowns = (iv != 0);
        else if (sscanf_s(line, "freetowers=%d", &iv) == 1) gFreeTowers = (iv != 0);
        else if (sscanf_s(line, "freeupg=%d", &iv) == 1)    gFreeUpgrades = (iv != 0);
        else if (sscanf_s(line, "placeany=%d", &iv) == 1)   gPlaceAnywhere = (iv != 0);
        else if (sscanf_s(line, "rapid=%d", &iv) == 1)      gRapidFire = (iv != 0);
        else if (sscanf_s(line, "firerate=%f", &fv) == 1)   gFireRateMult = std::clamp(fv, 1.0f, 15.0f);
        else if (sscanf_s(line, "dmgboost=%d", &iv) == 1)   gDmgBoost = (iv != 0);
        else if (sscanf_s(line, "dmgmult=%f", &fv) == 1)    gDmgMult = std::clamp(fv, 1.0f, 50.0f);
        else if (sscanf_s(line, "oneshot=%d", &iv) == 1)    gOneShot = (iv != 0);
        else if (sscanf_s(line, "infrange=%d", &iv) == 1)   gInfRange = (iv != 0);
        else if (sscanf_s(line, "popall=%d", &iv) == 1)     gPopAllTypes = (iv != 0);
        else if (sscanf_s(line, "freeze=%d", &iv) == 1)     gFreezeBloons = (iv != 0);
        else if (sscanf_s(line, "slow=%d", &iv) == 1)       gSlowBloons = (iv != 0);
        else if (sscanf_s(line, "slowpct=%f", &fv) == 1)    gSlowPct = std::clamp(fv, 0.10f, 0.95f);
        else if (sscanf_s(line, "striptraits=%d", &iv) == 1)gStripTraits = (iv != 0);
        else if (sscanf_s(line, "cashmulton=%d", &iv) == 1) gCashMultEnabled = (iv != 0);
        else if (sscanf_s(line, "cashmult=%f", &fv) == 1)   gCashMult = std::clamp(fv, 1.0f, 20.0f);
        else if (sscanf_s(line, "spawncnt=%d", &iv) == 1)   gSpawnCount = std::clamp(iv, 1, 25);
        else if (sscanf_s(line, "kmenu=%d", &iv) == 1 && iv > 0)   gKeyMenu = iv;
        else if (sscanf_s(line, "kpop=%d", &iv) == 1 && iv > 0)    gKeyPopBloons = iv;
        else if (sscanf_s(line, "kabil=%d", &iv) == 1 && iv > 0)   gKeyAbilities = iv;
        else if (sscanf_s(line, "kspeed=%d", &iv) == 1 && iv > 0)  gKeySpeedToggle = iv;
        else if (sscanf_s(line, "kcash=%d", &iv) == 1 && iv > 0)   gKeyAddCash = iv;
        else if (sscanf_s(line, "kunload=%d", &iv) == 1 && iv > 0) gKeyUnload = iv;
    }
    fclose(f);
    SaveThemeConfig();
    gCfgStatus = L"Loaded " + std::wstring(kConfigSlotNames[slot]) + L"!";
    ShowToast(L"Loaded " + std::wstring(kConfigSlotNames[slot]));
    gUiDirty = true;
    return true;
}

static void AutoLoadStartupConfig()
{
    FILE* f = _wfopen((GetTempDirStr() + L"mars_config_startup_btd6.cfg").c_str(), L"r");
    if (f) {
        int slot = -1;
        if (fscanf_s(f, "%d", &slot) == 1 && slot >= 0 && slot < 5) {
            gStartupCfgSlot = slot;
            if (ConfigSlotExists(slot)) {
                gSelectedCfgSlot = slot;
                LoadConfigSlot(slot);
            }
        }
        fclose(f);
    }
}

static std::wstring VkToKeyName(int vk)
{
    switch (vk) {
    case VK_LBUTTON: return L"LMB";
    case VK_RBUTTON: return L"RMB";
    case VK_MBUTTON: return L"MMB";
    case VK_XBUTTON1: return L"X1";
    case VK_XBUTTON2: return L"X2";
    case VK_INSERT:  return L"INS";
    case VK_DELETE:  return L"DEL";
    case VK_HOME:    return L"HOME";
    case VK_END:     return L"END";
    case VK_PRIOR:   return L"PGUP";
    case VK_NEXT:    return L"PGDN";
    case VK_SPACE:   return L"SPACE";
    case VK_TAB:     return L"TAB";
    case VK_RETURN:  return L"ENTER";
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: return L"SHIFT";
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: return L"CTRL";
    case VK_MENU: case VK_LMENU: case VK_RMENU: return L"ALT";
    case VK_CAPITAL: return L"CAPS";
    case VK_BACK:    return L"BKSP";
    default: break;
    }
    if (vk >= VK_F1 && vk <= VK_F12) return L"F" + std::to_wstring(vk - VK_F1 + 1);
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) {
        wchar_t s[2] = { (wchar_t)vk, 0 };
        return s;
    }
    wchar_t nm[32]{};
    UINT sc = MapVirtualKeyW((UINT)vk, MAPVK_VK_TO_VSC);
    if (GetKeyNameTextW((LONG)(sc << 16), nm, 31) > 0) return nm;
    return L"KEY " + std::to_wstring(vk);
}

static void GetAccentRGB(float& outR, float& outG, float& outB)
{
    if (gThemeIdx == 9) {
        double t = (double)GetTickCount64() * 0.0014;
        double h = fmod(t, 6.0);
        float c = 0.85f, m = 0.15f;
        float x = c * (1.0f - (float)fabs(fmod(h, 2.0) - 1.0));
        if      (h < 1.0) { outR = c+m; outG = x+m; outB = m;   }
        else if (h < 2.0) { outR = x+m; outG = c+m; outB = m;   }
        else if (h < 3.0) { outR = m;   outG = c+m; outB = x+m; }
        else if (h < 4.0) { outR = m;   outG = x+m; outB = c+m; }
        else if (h < 5.0) { outR = x+m; outG = m;   outB = c+m; }
        else              { outR = c+m; outG = m;   outB = x+m; }
        return;
    }
    const auto& th = kThemes[gThemeIdx % kNumThemes];
    outR = th.r; outG = th.g; outB = th.b;
}

static Color GpCol(float r, float g, float b, float a = 1.0f)
{
    auto C = [](float v) -> BYTE { return (BYTE)std::clamp((int)lroundf(v * 255.0f), 0, 255); };
    return Color(C(a), C(r), C(g), C(b));
}

static Color GpAccent(float a = 1.0f, float boost = 1.0f)
{
    float r, g, b; GetAccentRGB(r, g, b);
    return GpCol(std::min(1.0f, r * boost), std::min(1.0f, g * boost), std::min(1.0f, b * boost), a);
}

// ============================================================================
// LIGHTWEIGHT X64 INLINE DETOUR ENGINE (Near-Trampoline + RIP Relocator)
// ============================================================================
struct HookRecord {
    void* target;
    void* detour;
    void* trampoline;
    uint8_t origBytes[32];
    size_t origLen;
    bool installed;
};

static std::mutex gHookMtx;
static std::vector<HookRecord*> gAllHooks;
static uint8_t* gTrampPage = nullptr;
static size_t gTrampUsed = 0;

struct VTableSlotBackup {
    void** slot;
    void*  orig;
    void*  detour;
};
static std::vector<VTableSlotBackup> gVtHooks;

// Freeze all other threads cleanly (stack-only: zero heap/CRT/log calls while frozen!)
static int SuspendOtherThreads(HANDLE* outHandles, int maxCount)
{
    int cnt = 0;
    DWORD selfPid = GetCurrentProcessId();
    DWORD selfTid = GetCurrentThreadId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;

    THREADENTRY32 te{};
    te.dwSize = sizeof(te);
    if (Thread32First(snap, &te)) {
        do {
            if (te.th32OwnerProcessID == selfPid && te.th32ThreadID != selfTid) {
                HANDLE hT = OpenThread(THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID);
                if (hT) {
                    if (SuspendThread(hT) != (DWORD)-1 && cnt < maxCount) {
                        outHandles[cnt++] = hT;
                    } else {
                        CloseHandle(hT);
                    }
                }
            }
        } while (Thread32Next(snap, &te));
    }
    CloseHandle(snap);
    return cnt;
}

static void ResumeOtherThreads(HANDLE* handles, int count)
{
    for (int i = 0; i < count; i++) {
        if (handles[i]) {
            ResumeThread(handles[i]);
            CloseHandle(handles[i]);
        }
    }
}

static bool InstallVTableHook(const char* label, void** vt, size_t index, void* detour, void** origOut)
{
    if (!vt || !detour) return false;
    std::lock_guard<std::mutex> lk(gHookMtx);
    DWORD oldProt = 0;
    if (!VirtualProtect(&vt[index], sizeof(void*), PAGE_READWRITE, &oldProt)) {
        MarsLog("[VTHook] %s VirtualProtect failed (err=%lu)", label, GetLastError());
        return false;
    }
    void* orig = vt[index];
    if (origOut) *origOut = orig;
    InterlockedExchangePointer(&vt[index], detour);
    VirtualProtect(&vt[index], sizeof(void*), oldProt, &oldProt);
    gVtHooks.push_back({ &vt[index], orig, detour });
    MarsLog("[VTHook] Installed %s vt[%zu] (%p -> %p)", label, index, orig, detour);
    return true;
}

static void* AllocNearPage(void* target)
{
    uintptr_t base = (uintptr_t)target;
    uintptr_t minAddr = (base > 0x70000000ULL) ? (base - 0x70000000ULL) : 0x10000ULL;
    uintptr_t maxAddr = base + 0x70000000ULL;
    MEMORY_BASIC_INFORMATION mbi{};
    for (uintptr_t p = minAddr; p < maxAddr; ) {
        if (!VirtualQuery((void*)p, &mbi, sizeof(mbi))) { p += 0x10000; continue; }
        if (mbi.State == MEM_FREE && mbi.RegionSize >= 0x1000) {
            uintptr_t aligned = ((uintptr_t)mbi.BaseAddress + 0xFFFFULL) & ~0xFFFFULL;
            if (aligned >= (uintptr_t)mbi.BaseAddress && aligned + 0x1000 <= (uintptr_t)mbi.BaseAddress + mbi.RegionSize) {
                void* res = VirtualAlloc((void*)aligned, 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
                if (res) return res;
            }
        }
        p = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
    }
    return VirtualAlloc(nullptr, 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
}

// Minimal x64 instruction length + RIP-displacement offset inspector
static size_t CalcInsnLenX64(const uint8_t* p, int* outRipDispOffset, int* outImmSize)
{
    *outRipDispOffset = -1;
    *outImmSize = 0;
    const uint8_t* s = p;
    bool opSize66 = false;
    bool addrSize67 = false;
    uint8_t rex = 0;

    // Prefixes
    while (true) {
        uint8_t c = *p;
        if (c == 0x66) { opSize66 = true; p++; }
        else if (c == 0x67) { addrSize67 = true; p++; }
        else if (c == 0xF0 || c == 0xF2 || c == 0xF3 || c == 0x2E || c == 0x36 || c == 0x3E || c == 0x26 || c == 0x64 || c == 0x65) { p++; }
        else if ((c & 0xF0) == 0x40) { rex = c; p++; break; }
        else break;
    }
    // Check if another prefix follows REX? (invalid usually, continue decode)
    uint8_t op = *p++;
    bool isTwoByte = false;
    bool isThreeByte = false;
    uint8_t op2 = 0;
    if (op == 0x0F) {
        isTwoByte = true;
        op2 = *p++;
        if (op2 == 0x38 || op2 == 0x3A) { isThreeByte = true; p++; }
    }

    auto hasModRM = [&]() -> bool {
        if (isTwoByte) {
            if (isThreeByte) return true;
            if ((op2 >= 0x80 && op2 <= 0x8F) || op2 == 0xA0 || op2 == 0xA1 || op2 == 0xA2 || op2 == 0xA8 || op2 == 0xA9 || op2 == 0xAA || (op2 >= 0xC8 && op2 <= 0xCF) || op2 == 0x05 || op2 == 0x07 || op2 == 0x31 || op2 == 0x77)
                return false;
            return true;
        }
        if ((op >= 0x40 && op <= 0x61) || (op >= 0x6A && op <= 0x6B && op == 0x6A) ||
            (op >= 0x70 && op <= 0x7F) || (op >= 0x90 && op <= 0xAF && op != 0xA4 && op != 0xA5) ||
            (op >= 0xB0 && op <= 0xBF) || (op >= 0xC2 && op <= 0xC3) ||
            (op >= 0xCC && op <= 0xCF) || (op >= 0xD4 && op <= 0xDF && op != 0xD8 && op != 0xD9 && op != 0xDA && op != 0xDB && op != 0xDC && op != 0xDD && op != 0xDE && op != 0xDF) ||
            (op >= 0xE0 && op <= 0xEF) || op == 0x04 || op == 0x05 || op == 0x0C || op == 0x0D ||
            op == 0x14 || op == 0x15 || op == 0x1C || op == 0x1D || op == 0x24 || op == 0x25 ||
            op == 0x2C || op == 0x2D || op == 0x34 || op == 0x35 || op == 0x3C || op == 0x3D ||
            op == 0x68 || op == 0x6A || op == 0xC8 || op == 0xC9 || op == 0xF4 || op == 0xF5 ||
            op == 0xF8 || op == 0xF9 || op == 0xFA || op == 0xFB || op == 0xFC || op == 0xFD)
            return false;
        if (op == 0xA0 || op == 0xA1 || op == 0xA2 || op == 0xA3) return false;
        if (op == 0x69 || op == 0x6B) return true;
        if (op >= 0x80 && op <= 0x8F) return true;
        if (op == 0xC0 || op == 0xC1 || op == 0xC6 || op == 0xC7 || op == 0xD0 || op == 0xD1 || op == 0xD2 || op == 0xD3 || op == 0xF6 || op == 0xF7 || op == 0xFE || op == 0xFF)
            return true;
        if (op <= 0x3B && (op & 7) < 4) return true;
        if (op == 0x63) return true;
        return false;
    };

    uint8_t modrm = 0, reg = 0;
    if (hasModRM()) {
        modrm = *p++;
        uint8_t mod = (modrm >> 6) & 3;
        reg = (modrm >> 3) & 7;
        uint8_t rm = modrm & 7;
        if (mod != 3 && rm == 4 && !addrSize67) p++; // SIB
        if (mod == 1) p += 1;
        else if (mod == 2) p += 4;
        else if (mod == 0 && rm == 5) {
            *outRipDispOffset = (int)(p - s);
            p += 4;
        }
    }

    int imm = 0;
    if (!isTwoByte) {
        if (op == 0x04 || op == 0x0C || op == 0x14 || op == 0x1C || op == 0x24 || op == 0x2C || op == 0x34 || op == 0x3C ||
            op == 0x6A || (op >= 0x70 && op <= 0x7F) || op == 0x80 || op == 0x82 || op == 0x83 ||
            (op >= 0xA8 && op <= 0xA9 && op == 0xA8) || (op >= 0xB0 && op <= 0xB7) ||
            op == 0xC0 || op == 0xC1 || op == 0xC6 || op == 0xCD || (op >= 0xE0 && op <= 0xE7) || op == 0xEB || op == 0x6B) {
            imm = 1;
        } else if (op == 0xC2 || op == 0xCA) {
            imm = 2;
        } else if (op == 0xC8) {
            imm = 3;
        } else if (op == 0x05 || op == 0x0D || op == 0x15 || op == 0x1D || op == 0x25 || op == 0x2D || op == 0x35 || op == 0x3D ||
                   op == 0x68 || op == 0x69 || op == 0x81 || op == 0xA9 || op == 0xC7 || op == 0xE8 || op == 0xE9) {
            imm = opSize66 ? 2 : 4;
        } else if (op >= 0xB8 && op <= 0xBF) {
            imm = (rex & 0x08) ? 8 : (opSize66 ? 2 : 4);
        } else if (op >= 0xA0 && op <= 0xA3) {
            imm = addrSize67 ? 4 : 8;
        } else if (op == 0xF6 && reg <= 1) {
            imm = 1;
        } else if (op == 0xF7 && reg <= 1) {
            imm = opSize66 ? 2 : 4;
        }
    } else {
        if (op2 >= 0x80 && op2 <= 0x8F) imm = 4;
        else if (isThreeByte || op2 == 0x70 || op2 == 0x71 || op2 == 0x72 || op2 == 0x73 || op2 == 0xA4 || op2 == 0xAC || op2 == 0xBA || op2 == 0xC2 || op2 == 0xC4 || op2 == 0xC5 || op2 == 0xC6)
            imm = 1;
    }

    *outImmSize = imm;
    p += imm;
    return (size_t)(p - s);
}

static void WriteAbsJmp14(uint8_t* dst, void* target)
{
    dst[0] = 0xFF; dst[1] = 0x25;
    *(uint32_t*)(dst + 2) = 0;
    *(uint64_t*)(dst + 6) = (uint64_t)target;
}

static bool InstallHook(const char* label, void* target, void* detour, void** origOut)
{
    if (!target || !detour) { MarsLog("[Hook] %s null target", label); return false; }
    std::lock_guard<std::mutex> lk(gHookMtx);

    // Ensure trampoline/relay page is within +-2GB of target so we can use a 5-byte near E9 hook!
    if (!gTrampPage || gTrampUsed + 128 > 0x10000 ||
        llabs((int64_t)(uintptr_t)gTrampPage - (int64_t)(uintptr_t)target) > 0x70000000LL) {
        gTrampPage = (uint8_t*)AllocNearPage(target);
        gTrampUsed = 0;
    }
    if (!gTrampPage) { MarsLog("[Hook] %s VirtualAlloc failed", label); return false; }

    uint8_t* relayStub = gTrampPage + gTrampUsed;
    intptr_t relayRel = (intptr_t)relayStub - (intptr_t)((uint8_t*)target + 5);
    bool useNear5 = (relayRel >= INT32_MIN && relayRel <= INT32_MAX);
    size_t minPatch = useNear5 ? 5 : 14;

    const uint8_t* code = (const uint8_t*)target;
    size_t totalLen = 0;
    struct Piece { size_t off, len; int ripOff, immSz; };
    std::vector<Piece> pieces;

    while (totalLen < minPatch) {
        const uint8_t* cur = code + totalLen;
        if (cur[0] == 0xCC || cur[0] == 0xC3 || cur[0] == 0xC2) {
            MarsLog("[Hook] %s too short (%zu bytes before ret/int3)", label, totalLen);
            return false;
        }
        int ripOff = -1, immSz = 0;
        size_t l = CalcInsnLenX64(cur, &ripOff, &immSz);
        if (l == 0 || l > 15 || totalLen + l > 30) {
            MarsLog("[Hook] %s unsupported insn at +%zu (byte=0x%02X)", label, totalLen, cur[0]);
            return false;
        }
        pieces.push_back({ totalLen, l, ripOff, immSz });
        totalLen += l;
    }

    uint8_t* tp = relayStub;
    if (useNear5) {
        WriteAbsJmp14(tp, detour);
        tp += 16; // Keep relay aligned
    }
    uint8_t* tramp = tp;

    // Copy & relocate instructions into near trampoline
    for (const auto& pc : pieces) {
        const uint8_t* src = code + pc.off;
        if (src[0] == 0xE8 || src[0] == 0xE9) {
            int32_t rel = *(const int32_t*)(src + 1);
            uintptr_t dest = (uintptr_t)(src + 5 + rel);
            intptr_t newRel = (intptr_t)dest - (intptr_t)(tp + 5);
            if (newRel < INT32_MIN || newRel > INT32_MAX) {
                MarsLog("[Hook] %s rel32 out of range", label);
                return false;
            }
            tp[0] = src[0];
            *(int32_t*)(tp + 1) = (int32_t)newRel;
            tp += 5;
        } else if (src[0] == 0x0F && (src[1] >= 0x80 && src[1] <= 0x8F) && pc.len == 6) {
            int32_t rel = *(const int32_t*)(src + 2);
            uintptr_t dest = (uintptr_t)(src + 6 + rel);
            intptr_t newRel = (intptr_t)dest - (intptr_t)(tp + 6);
            if (newRel < INT32_MIN || newRel > INT32_MAX) return false;
            tp[0] = 0x0F; tp[1] = src[1];
            *(int32_t*)(tp + 2) = (int32_t)newRel;
            tp += 6;
        } else if (src[0] == 0xEB || (src[0] >= 0x70 && src[0] <= 0x7F)) {
            int8_t rel8 = (int8_t)src[1];
            uintptr_t dest = (uintptr_t)(src + 2 + rel8);
            if (dest >= (uintptr_t)code && dest < (uintptr_t)(code + totalLen)) {
                memcpy(tp, src, pc.len); tp += pc.len;
            } else if (src[0] == 0xEB) {
                intptr_t newRel = (intptr_t)dest - (intptr_t)(tp + 5);
                if (newRel < INT32_MIN || newRel > INT32_MAX) return false;
                tp[0] = 0xE9; *(int32_t*)(tp + 1) = (int32_t)newRel; tp += 5;
            } else {
                intptr_t newRel = (intptr_t)dest - (intptr_t)(tp + 6);
                if (newRel < INT32_MIN || newRel > INT32_MAX) return false;
                tp[0] = 0x0F; tp[1] = 0x80 | (src[0] & 0x0F); *(int32_t*)(tp + 2) = (int32_t)newRel; tp += 6;
            }
        } else {
            memcpy(tp, src, pc.len);
            if (pc.ripOff >= 0) {
                int32_t disp = *(const int32_t*)(src + pc.ripOff);
                uintptr_t dataAddr = (uintptr_t)(src + pc.len + disp);
                intptr_t newDisp = (intptr_t)dataAddr - (intptr_t)(tp + pc.len);
                if (newDisp < INT32_MIN || newDisp > INT32_MAX) {
                    MarsLog("[Hook] %s RIP disp out of range", label);
                    return false;
                }
                *(int32_t*)(tp + pc.ripOff) = (int32_t)newDisp;
            }
            tp += pc.len;
        }
    }
    WriteAbsJmp14(tp, (uint8_t*)target + totalLen);
    tp += 14;
    gTrampUsed += ((size_t)(tp - relayStub) + 15) & ~15ULL;

    HookRecord* rec = new HookRecord{};
    rec->target = target;
    rec->detour = detour;
    rec->trampoline = tramp;
    rec->origLen = totalLen;
    memcpy(rec->origBytes, code, totalLen);

    DWORD oldProt = 0;
    if (!VirtualProtect(target, totalLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
        delete rec; return false;
    }

    HANDLE frozen[512]{};
    int frozenCnt = SuspendOtherThreads(frozen, 512);
    if (useNear5) {
        uint8_t* dst = (uint8_t*)target;
        dst[0] = 0xE9;
        *(int32_t*)(dst + 1) = (int32_t)relayRel;
        for (size_t i = 5; i < totalLen; i++) dst[i] = 0x90;
    } else {
        WriteAbsJmp14((uint8_t*)target, detour);
        for (size_t i = 14; i < totalLen; i++) ((uint8_t*)target)[i] = 0x90;
    }
    FlushInstructionCache(GetCurrentProcess(), target, totalLen);
    ResumeOtherThreads(frozen, frozenCnt);

    VirtualProtect(target, totalLen, oldProt, &oldProt);

    rec->installed = true;
    gAllHooks.push_back(rec);
    if (origOut) *origOut = tramp;
    MarsLog("[Hook] Installed %s at %p (mode=%s, origLen=%zu, tramp=%p)", label, target, useNear5 ? "E9-5" : "Abs14", totalLen, tramp);
    return true;
}

static void RemoveAllHooks()
{
    std::lock_guard<std::mutex> lk(gHookMtx);
    for (auto it = gVtHooks.rbegin(); it != gVtHooks.rend(); ++it) {
        if (!it->slot) continue;
        DWORD oldProt = 0;
        if (VirtualProtect(it->slot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
            if (*it->slot == it->detour) {
                InterlockedExchangePointer(it->slot, it->orig);
            }
            VirtualProtect(it->slot, sizeof(void*), oldProt, &oldProt);
        }
    }
    gVtHooks.clear();

    HANDLE frozen[512]{};
    int frozenCnt = SuspendOtherThreads(frozen, 512);
    for (auto* rec : gAllHooks) {
        if (!rec || !rec->installed || !rec->target) continue;
        DWORD oldProt = 0;
        if (VirtualProtect(rec->target, rec->origLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
            memcpy(rec->target, rec->origBytes, rec->origLen);
            VirtualProtect(rec->target, rec->origLen, oldProt, &oldProt);
            FlushInstructionCache(GetCurrentProcess(), rec->target, rec->origLen);
        }
        rec->installed = false;
    }
    ResumeOtherThreads(frozen, frozenCnt);
}

// ============================================================================
// IL2CPP REFLECTION API + VERIFIED BTD6 OFFSETS / METHODS
// ============================================================================
struct Il2CppDomain;
struct Il2CppAssembly;
struct Il2CppImage;
struct Il2CppClass;
struct FieldInfo;
struct MethodInfo;
struct Il2CppObject { Il2CppClass* klass; void* monitor; };
struct Il2CppString { Il2CppObject obj; int32_t length; wchar_t chars[1]; };
struct Il2CppArray  { Il2CppObject obj; void* bounds; uintptr_t max_length; void* items[1]; };

typedef Il2CppDomain*   (*fn_domain_get)();
typedef Il2CppAssembly* (*fn_domain_assembly_open)(Il2CppDomain*, const char*);
typedef const Il2CppImage* (*fn_assembly_get_image)(const Il2CppAssembly*);
typedef Il2CppClass*    (*fn_class_from_name)(const Il2CppImage*, const char*, const char*);
typedef Il2CppClass*    (*fn_class_get_parent)(Il2CppClass*);
typedef const char*     (*fn_class_get_name)(Il2CppClass*);
typedef const MethodInfo* (*fn_class_get_method_from_name)(Il2CppClass*, const char*, int);
typedef FieldInfo*      (*fn_class_get_field_from_name)(Il2CppClass*, const char*);
typedef size_t          (*fn_field_get_offset)(FieldInfo*);
typedef void            (*fn_field_static_get_value)(FieldInfo*, void*);
typedef void            (*fn_field_static_set_value)(FieldInfo*, void*);
typedef Il2CppString*   (*fn_string_new)(const char*);
typedef Il2CppObject*   (*fn_object_new)(Il2CppClass*);
typedef Il2CppArray*    (*fn_array_new)(Il2CppClass*, uintptr_t);
typedef void*           (*fn_thread_attach)(Il2CppDomain*);
typedef Il2CppObject*   (*fn_runtime_invoke)(const MethodInfo*, void*, void**, Il2CppObject**);

static struct Il2CppApi {
    fn_domain_get                 domain_get;
    fn_domain_assembly_open       domain_assembly_open;
    fn_assembly_get_image         assembly_get_image;
    fn_class_from_name            class_from_name;
    fn_class_get_parent           class_get_parent;
    fn_class_get_name             class_get_name;
    fn_class_get_method_from_name class_get_method_from_name;
    fn_class_get_field_from_name  class_get_field_from_name;
    fn_field_get_offset           field_get_offset;
    fn_field_static_get_value     field_static_get_value;
    fn_field_static_set_value     field_static_set_value;
    fn_string_new                 string_new;
    fn_object_new                 object_new;
    fn_array_new                  array_new;
    fn_thread_attach              thread_attach;
    fn_runtime_invoke             runtime_invoke;
} gIl2;

static bool gIl2Ready = false;
static const Il2CppImage* gAsmCSharp = nullptr;

// Resolved Classes, Methods, and Verified Dynamic Field Offsets
static struct Btd6Refs {
    Il2CppClass* kGame = nullptr;
    FieldInfo*   fGameInstance = nullptr;
    size_t       oGameModel = 0x20;
    const MethodInfo* mGameUpdate = nullptr;
    const MethodInfo* mGameGetPlayer = nullptr;

    Il2CppClass* kInGame = nullptr;
    FieldInfo*   fInGameInstance = nullptr;
    size_t       oInGameBridge = 0xC0;

    Il2CppClass* kUts = nullptr;
    size_t       oUtsSim = 0x28;
    size_t       oUtsTtss = 0x60;
    const MethodInfo* mUtsSetCash = nullptr;
    const MethodInfo* mUtsGetCash = nullptr;
    const MethodInfo* mUtsGetHealth = nullptr;
    const MethodInfo* mUtsGetShield = nullptr;
    const MethodInfo* mUtsGetCurrentRound = nullptr;
    const MethodInfo* mUtsSetRound = nullptr;
    const MethodInfo* mUtsStartRound = nullptr;
    const MethodInfo* mUtsDestroyAllBloons = nullptr;
    const MethodInfo* mUtsResetAbilityCooldowns = nullptr;
    const MethodInfo* mUtsGetAllAbilities = nullptr;
    const MethodInfo* mUtsSetAutoPlay = nullptr;
    const MethodInfo* mUtsSetFastForward = nullptr;
    const MethodInfo* mUtsSetSandbox = nullptr;
    const MethodInfo* mUtsSellAllTowers = nullptr;
    const MethodInfo* mUtsWin = nullptr;
    const MethodInfo* mUtsSpawnBloons = nullptr;

    Il2CppClass* kTts = nullptr;
    size_t       oTtsTower = 0x18;

    Il2CppClass* kAbilityToSim = nullptr;
    const MethodInfo* mAtosActivate = nullptr;
    size_t       oAtosAbility = 0x10;

    Il2CppClass* kAbility = nullptr;
    const MethodInfo* mAbilityClearCooldown = nullptr;

    Il2CppClass* kSim = nullptr;
    size_t       oSimInstantCooldowns = 0x42;
    size_t       oSimBloonManager = 0x68;
    size_t       oSimAutoPlay = 0x1DD;
    size_t       oSimSandbox = 0x2D0;
    const MethodInfo* mSimSetHealth = nullptr;
    const MethodInfo* mSimResetHealth = nullptr;
    const MethodInfo* mSimSetShieldIgnoreMax = nullptr;
    const MethodInfo* mSimTakeDamage = nullptr;
    const MethodInfo* mSimAddCash = nullptr;

    Il2CppClass* kBloonMgr = nullptr;
    size_t       oBmActiveBloonCount = 0x64;

    Il2CppClass* kTimeMgr = nullptr;
    const MethodInfo* mTmGetFFScale = nullptr;
    FieldInfo*        fTmFFActive = nullptr;
    FieldInfo*        fTmInBetween = nullptr;
    FieldInfo*        fTmReplayMult = nullptr;

    Il2CppClass* kMap = nullptr;
    const MethodInfo* mMapCanPlace = nullptr;

    Il2CppClass* kTowerMgr = nullptr;
    const MethodInfo* mTmGetTowerCost = nullptr;
    const MethodInfo* mTmGetTowerUpgradeCost = nullptr;
    const MethodInfo* mTmCanUpgradeTower = nullptr;
    const MethodInfo* mTmCanUpgradeParagon = nullptr;

    Il2CppClass* kTower = nullptr;
    size_t       oTowerCanTargetCamo = 0x196;
    size_t       oTowerModel = 0x1A0;
    size_t       oTowerModelBehaviors = 0x1A8;

    Il2CppClass* kAttack = nullptr;
    size_t       oAttackModel = 0x68;
    size_t       oAttackRange = 0x9C;
    size_t       oAttackCantTargetCamo = 0xA2;
    const MethodInfo* mAttackUpdateRange = nullptr;
    const MethodInfo* mAttackCalcCantTargetCamo = nullptr;
    const MethodInfo* mAttackFilterLOS = nullptr;

    Il2CppClass* kWeapon = nullptr;
    const MethodInfo* mWeaponGetRate = nullptr;

    Il2CppClass* kBloon = nullptr;
    const MethodInfo* mBloonGetTotalSpeedFrames = nullptr;
    const MethodInfo* mBloonGetModDamage = nullptr;
    const MethodInfo* mBloonInitialise = nullptr;

    Il2CppClass* kBloonModel = nullptr;
    size_t       oBmProps = 0x78;
    size_t       oBmCamo = 0x8A;
    size_t       oBmCamoBlocked = 0x8B;
    size_t       oBmGrow = 0x8C;
    size_t       oBmFortified = 0x8D;

    Il2CppClass* kBloonEmissionModel = nullptr;
    const MethodInfo* mBemCtor = nullptr;

    Il2CppClass* kGameModel = nullptr;
    size_t       oGmTowers = 0x108;
    size_t       oGmAllKnowledge = 0x128;
    size_t       oGmTowerSet = 0x140;
    size_t       oGmHeroSet = 0x148;

    Il2CppClass* kTowerModel = nullptr;
    size_t       oTmodBaseId = 0x28;
    size_t       oTmodRange = 0x5C;
    size_t       oTmodIgnoreBlockers = 0x60;
    size_t       oTmodIsGlobalRange = 0x61;
    size_t       oTmodUpgrades = 0xE0;

    Il2CppClass* kAttackModel = nullptr;
    size_t       oAmodRange = 0x38;
    size_t       oAmodThroughWalls = 0x54;

    Il2CppClass* kUpgradePathModel = nullptr;
    size_t       oUpmUpgrade = 0x30;

    Il2CppClass* kTowerDetailsModel = nullptr;
    size_t       oTdmTowerId = 0x28;

    Il2CppClass* kKnowledgeModel = nullptr;
    size_t       oModelName = 0x20;

    Il2CppClass* kGameData = nullptr;
    const MethodInfo* mGdGetInstance = nullptr;
    size_t       oGdMapSet = 0x88;

    Il2CppClass* kBtd6Player = nullptr;
    const MethodInfo* mBpGetData = nullptr;
    const MethodInfo* mBpGainMM = nullptr;
    const MethodInfo* mBpGainXP = nullptr;
    const MethodInfo* mBpAddTowerXP = nullptr;
    const MethodInfo* mBpAcquireKnowledge = nullptr;
    const MethodInfo* mBpAcquireUpgrade = nullptr;
    const MethodInfo* mBpUnlockHero = nullptr;
    const MethodInfo* mBpUnlockTower = nullptr;
    const MethodInfo* mBpUnlockAllMapsDiff = nullptr;
    const MethodInfo* mBpSaveNow = nullptr;

    Il2CppClass* kProfileModel = nullptr;
    size_t       oProfUnlockAllModes = 0xA8;
    size_t       oProfMonkeyMoney = 0x140;
    size_t       oProfTrophies = 0x170;
    size_t       oProfKnowledgePts = 0x188;

    Il2CppClass* kKonFuze = nullptr;
    const MethodInfo* mKfAdd = nullptr;
    const MethodInfo* mKfGetValue = nullptr;
    const MethodInfo* mKfSetValue = nullptr;
} gR;

static const MethodInfo* FindMethodWalk(Il2CppClass* k, const char* name, int argc)
{
    while (k && gIl2.class_get_method_from_name) {
        const MethodInfo* m = gIl2.class_get_method_from_name(k, name, argc);
        if (m) return m;
        k = gIl2.class_get_parent ? gIl2.class_get_parent(k) : nullptr;
    }
    return nullptr;
}

static size_t FindFieldOffsetWalk(Il2CppClass* k, const char* name, size_t fallback)
{
    Il2CppClass* cur = k;
    while (cur && gIl2.class_get_field_from_name) {
        FieldInfo* f = gIl2.class_get_field_from_name(cur, name);
        if (f && gIl2.field_get_offset) return gIl2.field_get_offset(f);
        cur = gIl2.class_get_parent ? gIl2.class_get_parent(cur) : nullptr;
    }
    return fallback;
}

static void* MethodPtr(const MethodInfo* m)
{
    return m ? *(void* const*)m : nullptr;
}

template <typename T>
static inline T ReadMem(const void* base, size_t off)
{
    return *(const T*)((const uint8_t*)base + off);
}

template <typename T>
static inline void WriteMem(void* base, size_t off, T val)
{
    *(T*)((uint8_t*)base + off) = val;
}

static std::string Il2StrToUtf8(const Il2CppString* s)
{
    if (!s || s->length <= 0 || s->length > 4096) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, s->chars, s->length, nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s->chars, s->length, out.data(), len, nullptr, nullptr);
    return out;
}

// List<T> helpers (il2cpp: _items @ 0x10, _size @ 0x18)
static inline int ListCount(const void* listObj)
{
    if (!listObj) return 0;
    return ReadMem<int32_t>(listObj, 0x18);
}

static inline void* ListGetItem(const void* listObj, int idx)
{
    if (!listObj) return nullptr;
    const Il2CppArray* arr = ReadMem<const Il2CppArray*>(listObj, 0x10);
    if (!arr || idx < 0 || (uintptr_t)idx >= arr->max_length) return nullptr;
    return arr->items[idx];
}

// Cached original models so disabling toggles cleanly restores original values!
struct BloonTraitCache { uint8_t camo, camoBlk, grow, fort; int32_t props; };
static std::unordered_map<void*, BloonTraitCache> gOrigBloonModels;
static std::unordered_map<void*, float> gOrigAttackRanges;

static void RestoreBloonModelsIfNeeded()
{
    if (gOrigBloonModels.empty()) return;
    for (auto& kv : gOrigBloonModels) {
        void* bm = kv.first;
        WriteMem<uint8_t>(bm, gR.oBmCamo, kv.second.camo);
        WriteMem<uint8_t>(bm, gR.oBmCamoBlocked, kv.second.camoBlk);
        WriteMem<uint8_t>(bm, gR.oBmGrow, kv.second.grow);
        WriteMem<uint8_t>(bm, gR.oBmFortified, kv.second.fort);
        WriteMem<int32_t>(bm, gR.oBmProps, kv.second.props);
    }
    gOrigBloonModels.clear();
}

// ============================================================================
// MAIN-THREAD GAME HOOKS
// ============================================================================
using fnGameUpdate_t     = void(__fastcall*)(void*, const MethodInfo*);
using fnTakeDamage_t     = void(__fastcall*)(void*, float, const MethodInfo*);
using fnAddCash_t        = double(__fastcall*)(void*, double, int, int, int, void*, uint8_t, const MethodInfo*);
using fnGetFFTimeScale_t = double(__fastcall*)(const MethodInfo*);
using fnCanPlace_t       = uint8_t(__fastcall*)(void*, uint64_t, void*, void*, void*, uint8_t, uint8_t, uint8_t, const MethodInfo*);
using fnGetTowerCost_t   = float(__fastcall*)(void*, void*, const void*, void*, int, const MethodInfo*);
using fnGetUpgCost_t     = float(__fastcall*)(void*, void*, int, int, float, uint8_t, const MethodInfo*);
using fnCanUpgTower_t    = uint8_t(__fastcall*)(void*, void*, int, int, int, float*, uint8_t, const MethodInfo*);
using fnCanUpgParagon_t  = uint8_t(__fastcall*)(void*, void*, int, float*, double, const MethodInfo*);
using fnWeaponGetRate_t  = float(__fastcall*)(void*, uint8_t, const MethodInfo*);
using fnUpdateRange_t    = void(__fastcall*)(void*, const MethodInfo*);
using fnCalcCantCamo_t   = uint8_t(__fastcall*)(void*, const MethodInfo*);
using fnFilterLOS_t      = uint8_t(__fastcall*)(void*, void*, const MethodInfo*);
using fnBloonSpeed_t     = float(__fastcall*)(void*, const MethodInfo*);
using fnBloonModDmg_t    = float(__fastcall*)(void*, int, int, void*, float, void*, const MethodInfo*);
using fnBloonInit_t      = void(__fastcall*)(void*, void*, void*, const MethodInfo*);

static fnGameUpdate_t     oGameUpdate     = nullptr;
static fnTakeDamage_t     oTakeDamage     = nullptr;
static fnAddCash_t        oAddCash        = nullptr;
static fnGetFFTimeScale_t oGetFFTimeScale = nullptr;
static fnCanPlace_t       oCanPlace       = nullptr;
static fnGetTowerCost_t   oGetTowerCost   = nullptr;
static fnGetUpgCost_t     oGetUpgCost     = nullptr;
static fnCanUpgTower_t    oCanUpgTower    = nullptr;
static fnCanUpgParagon_t  oCanUpgParagon  = nullptr;
static fnWeaponGetRate_t  oWeaponGetRate  = nullptr;
static fnUpdateRange_t    oUpdateRange    = nullptr;
static fnCalcCantCamo_t   oCalcCantCamo   = nullptr;
static fnFilterLOS_t      oFilterLOS      = nullptr;
static fnBloonSpeed_t     oBloonSpeed     = nullptr;
static fnBloonModDmg_t    oBloonModDmg    = nullptr;
static fnBloonInit_t      oBloonInit      = nullptr;

static bool IsSameClass(Il2CppClass* c, Il2CppClass* target)
{
    while (c) {
        if (c == target) return true;
        c = gIl2.class_get_parent ? gIl2.class_get_parent(c) : nullptr;
    }
    return false;
}

static void ExecuteActionOnMainThread(const PendingAction& act, void* uts, void* sim, void* player, void* gameInst)
{
    void* gameModel = gameInst ? ReadMem<void*>(gameInst, gR.oGameModel) : nullptr;
    void* profile   = (player && MethodPtr(gR.mBpGetData))
        ? ((void*(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mBpGetData))(player, gR.mBpGetData)
        : nullptr;

    switch (act.kind) {
    case ACT_ADD_CASH:
        if (uts && MethodPtr(gR.mUtsGetCash) && MethodPtr(gR.mUtsSetCash)) {
            double cur = ((double(__fastcall*)(void*, int, const MethodInfo*))MethodPtr(gR.mUtsGetCash))(uts, -1, gR.mUtsGetCash);
            ((void(__fastcall*)(void*, double, int, const MethodInfo*))MethodPtr(gR.mUtsSetCash))(uts, cur + act.dArg, -1, gR.mUtsSetCash);
            gStats.cash = cur + act.dArg;
            ShowToast(L"Added $" + std::to_wstring((long long)act.dArg) + L" Cash");
        }
        break;
    case ACT_SET_LIVES_99K:
        if (sim && MethodPtr(gR.mSimSetHealth)) {
            ((void(__fastcall*)(void*, float, uint8_t, const MethodInfo*))MethodPtr(gR.mSimSetHealth))(sim, 99999.0f, 1, gR.mSimSetHealth);
            if (MethodPtr(gR.mSimSetShieldIgnoreMax))
                ((void(__fastcall*)(void*, float, const MethodInfo*))MethodPtr(gR.mSimSetShieldIgnoreMax))(sim, 99999.0f, gR.mSimSetShieldIgnoreMax);
            ShowToast(L"Set 99,999 Lives & Shield");
        }
        break;
    case ACT_SET_ROUND:
        if (uts && MethodPtr(gR.mUtsSetRound)) {
            int r = (std::max)(0, act.iArg - 1); // BTD6 SetRound uses 0-indexed round (or 0=Round 1)
            ((void(__fastcall*)(void*, int, uint8_t, const MethodInfo*))MethodPtr(gR.mUtsSetRound))(uts, r, 0, gR.mUtsSetRound);
            ShowToast(L"Round Set to " + std::to_wstring(r + 1));
        }
        break;
    case ACT_DELTA_ROUND:
        if (uts && MethodPtr(gR.mUtsGetCurrentRound) && MethodPtr(gR.mUtsSetRound)) {
            int cur = ((int(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mUtsGetCurrentRound))(uts, gR.mUtsGetCurrentRound);
            int next = (std::max)(0, cur + act.iArg);
            ((void(__fastcall*)(void*, int, uint8_t, const MethodInfo*))MethodPtr(gR.mUtsSetRound))(uts, next, 0, gR.mUtsSetRound);
            ShowToast(L"Round -> " + std::to_wstring(next + 1));
        }
        break;
    case ACT_START_ROUND:
        if (uts && MethodPtr(gR.mUtsStartRound)) {
            ((void(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mUtsStartRound))(uts, gR.mUtsStartRound);
            ShowToast(L"Started Next Round");
        }
        break;
    case ACT_TOGGLE_SANDBOX:
        if (uts && sim && MethodPtr(gR.mUtsSetSandbox)) {
            bool curSb = ReadMem<uint8_t>(sim, gR.oSimSandbox) != 0;
            ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mUtsSetSandbox))(uts, curSb ? 0 : 1, gR.mUtsSetSandbox);
            ShowToast(curSb ? L"Sandbox Mode Disabled" : L"Sandbox Mode Enabled!");
        }
        break;
    case ACT_WIN_MATCH:
        if (uts && MethodPtr(gR.mUtsWin)) {
            ((void(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mUtsWin))(uts, gR.mUtsWin);
            ShowToast(L"Instant Victory Triggered!");
        }
        break;
    case ACT_DESTROY_BLOONS:
        if (uts && MethodPtr(gR.mUtsDestroyAllBloons)) {
            ((void(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mUtsDestroyAllBloons))(uts, gR.mUtsDestroyAllBloons);
            ShowToast(L"Destroyed All Active Bloons!");
        }
        break;
    case ACT_RESET_COOLDOWNS:
        if (uts && MethodPtr(gR.mUtsResetAbilityCooldowns)) {
            ((void(__fastcall*)(void*, int, uint8_t, uint8_t, const MethodInfo*))MethodPtr(gR.mUtsResetAbilityCooldowns))(uts, -1, 1, 1, gR.mUtsResetAbilityCooldowns);
            ShowToast(L"Reset All Ability Cooldowns!");
        }
        break;
    case ACT_ACTIVATE_ABILITIES:
        if (uts && MethodPtr(gR.mUtsGetAllAbilities) && MethodPtr(gR.mAtosActivate)) {
            if (MethodPtr(gR.mUtsResetAbilityCooldowns))
                ((void(__fastcall*)(void*, int, uint8_t, uint8_t, const MethodInfo*))MethodPtr(gR.mUtsResetAbilityCooldowns))(uts, -1, 1, 1, gR.mUtsResetAbilityCooldowns);
            void* abList = ((void*(__fastcall*)(void*, int, uint8_t, const MethodInfo*))MethodPtr(gR.mUtsGetAllAbilities))(uts, -1, 1, gR.mUtsGetAllAbilities);
            int cnt = ListCount(abList);
            int fired = 0;
            for (int i = 0; i < cnt; i++) {
                void* atos = ListGetItem(abList, i);
                if (!atos) continue;
                ((void(__fastcall*)(void*, int, const MethodInfo*))MethodPtr(gR.mAtosActivate))(atos, 0, gR.mAtosActivate);
                fired++;
            }
            ShowToast(L"Activated " + std::to_wstring(fired) + L" Abilities!");
        }
        break;
    case ACT_SELL_ALL_TOWERS:
        if (uts && MethodPtr(gR.mUtsSellAllTowers)) {
            ((void(__fastcall*)(void*, int, const MethodInfo*))MethodPtr(gR.mUtsSellAllTowers))(uts, -1, gR.mUtsSellAllTowers);
            ShowToast(L"Sold All Placed Towers");
        }
        break;
    case ACT_SPAWN_BLOON:
        if (uts && MethodPtr(gR.mUtsSpawnBloons) && gR.kBloonEmissionModel && MethodPtr(gR.mBemCtor) && gIl2.object_new && gIl2.array_new && gIl2.string_new) {
            int cnt = std::clamp(act.iArg, 1, 50);
            int curR = MethodPtr(gR.mUtsGetCurrentRound)
                ? ((int(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mUtsGetCurrentRound))(uts, gR.mUtsGetCurrentRound) : 1;
            Il2CppArray* arr = gIl2.array_new(gR.kBloonEmissionModel, (uintptr_t)cnt);
            if (arr) {
                Il2CppString* mName = gIl2.string_new("MARS_Spawn");
                Il2CppString* bName = gIl2.string_new(act.sArg);
                for (int i = 0; i < cnt; i++) {
                    Il2CppObject* bem = gIl2.object_new(gR.kBloonEmissionModel);
                    if (!bem) break;
                    ((void(__fastcall*)(void*, void*, float, void*, uint8_t, int, const MethodInfo*))MethodPtr(gR.mBemCtor))(
                        bem, mName, (float)(i * 3), bName, 0, 0, gR.mBemCtor);
                    arr->items[i] = bem;
                }
                ((void(__fastcall*)(void*, void*, int, int, const MethodInfo*))MethodPtr(gR.mUtsSpawnBloons))(uts, arr, curR, 0, gR.mUtsSpawnBloons);
                ShowToast(L"Spawned Bloons x" + std::to_wstring(cnt));
            }
        }
        break;
    case ACT_ADD_MONKEY_MONEY:
        if (player && MethodPtr(gR.mBpGainMM) && gIl2.string_new) {
            ((void(__fastcall*)(void*, int, void*, const MethodInfo*))MethodPtr(gR.mBpGainMM))(
                player, act.iArg, gIl2.string_new("Reward"), gR.mBpGainMM);
            ShowToast(L"Added +" + std::to_wstring(act.iArg) + L" Monkey Money");
        }
        break;
    case ACT_ADD_TROPHIES:
        if (profile && MethodPtr(gR.mKfAdd)) {
            void* kf = ReadMem<void*>(profile, gR.oProfTrophies);
            if (kf) {
                ((void(__fastcall*)(void*, double, const MethodInfo*))MethodPtr(gR.mKfAdd))(kf, (double)act.iArg, gR.mKfAdd);
                ShowToast(L"Added +" + std::to_wstring(act.iArg) + L" Trophies");
            }
        }
        break;
    case ACT_ADD_KNOWLEDGE:
        if (profile && MethodPtr(gR.mKfAdd)) {
            void* kf = ReadMem<void*>(profile, gR.oProfKnowledgePts);
            if (kf) {
                ((void(__fastcall*)(void*, double, const MethodInfo*))MethodPtr(gR.mKfAdd))(kf, (double)act.iArg, gR.mKfAdd);
                ShowToast(L"Added +" + std::to_wstring(act.iArg) + L" Knowledge Points");
            }
        }
        break;
    case ACT_ADD_PLAYER_XP:
        if (player && MethodPtr(gR.mBpGainXP)) {
            ((void(__fastcall*)(void*, float, const MethodInfo*))MethodPtr(gR.mBpGainXP))(player, (float)act.iArg, gR.mBpGainXP);
            ShowToast(L"Added +" + std::to_wstring(act.iArg) + L" Player XP");
        }
        break;
    case ACT_ADD_ALL_TOWER_XP:
        if (player && gameModel && MethodPtr(gR.mBpAddTowerXP)) {
            const Il2CppArray* tset = ReadMem<const Il2CppArray*>(gameModel, gR.oGmTowerSet);
            if (tset) {
                for (uintptr_t i = 0; i < tset->max_length; i++) {
                    void* tdm = tset->items[i];
                    if (!tdm) continue;
                    void* tid = ReadMem<void*>(tdm, gR.oTdmTowerId);
                    if (tid) ((void(__fastcall*)(void*, void*, float, const MethodInfo*))MethodPtr(gR.mBpAddTowerXP))(
                        player, tid, (float)act.iArg, gR.mBpAddTowerXP);
                }
            }
            const Il2CppArray* hset = ReadMem<const Il2CppArray*>(gameModel, gR.oGmHeroSet);
            if (hset) {
                for (uintptr_t i = 0; i < hset->max_length; i++) {
                    void* tdm = hset->items[i];
                    if (!tdm) continue;
                    void* tid = ReadMem<void*>(tdm, gR.oTdmTowerId);
                    if (tid) ((void(__fastcall*)(void*, void*, float, const MethodInfo*))MethodPtr(gR.mBpAddTowerXP))(
                        player, tid, (float)act.iArg, gR.mBpAddTowerXP);
                }
            }
            ShowToast(L"Added +" + std::to_wstring(act.iArg) + L" XP to All Towers!");
        }
        break;
    case ACT_UNLOCK_TOWERS_HEROES:
    case ACT_UNLOCK_UPGRADES:
    case ACT_UNLOCK_KNOWLEDGE:
    case ACT_UNLOCK_MAPS:
    case ACT_UNLOCK_ALL:
        if (player && gameModel) {
            bool doTowers = (act.kind == ACT_UNLOCK_TOWERS_HEROES || act.kind == ACT_UNLOCK_ALL);
            bool doUpgs   = (act.kind == ACT_UNLOCK_UPGRADES || act.kind == ACT_UNLOCK_ALL);
            bool doKnow   = (act.kind == ACT_UNLOCK_KNOWLEDGE || act.kind == ACT_UNLOCK_ALL);
            bool doMaps   = (act.kind == ACT_UNLOCK_MAPS || act.kind == ACT_UNLOCK_ALL);

            if (doTowers) {
                if (MethodPtr(gR.mBpUnlockTower)) {
                    const Il2CppArray* tset = ReadMem<const Il2CppArray*>(gameModel, gR.oGmTowerSet);
                    if (tset) for (uintptr_t i = 0; i < tset->max_length; i++) {
                        void* tdm = tset->items[i]; if (!tdm) continue;
                        void* tid = ReadMem<void*>(tdm, gR.oTdmTowerId);
                        if (tid) ((void(__fastcall*)(void*, void*, const MethodInfo*))MethodPtr(gR.mBpUnlockTower))(player, tid, gR.mBpUnlockTower);
                    }
                }
                if (MethodPtr(gR.mBpUnlockHero)) {
                    const Il2CppArray* hset = ReadMem<const Il2CppArray*>(gameModel, gR.oGmHeroSet);
                    if (hset) for (uintptr_t i = 0; i < hset->max_length; i++) {
                        void* tdm = hset->items[i]; if (!tdm) continue;
                        void* tid = ReadMem<void*>(tdm, gR.oTdmTowerId);
                        if (tid) ((void(__fastcall*)(void*, void*, const MethodInfo*))MethodPtr(gR.mBpUnlockHero))(player, tid, gR.mBpUnlockHero);
                    }
                }
            }
            if (doUpgs && MethodPtr(gR.mBpAcquireUpgrade)) {
                const Il2CppArray* towers = ReadMem<const Il2CppArray*>(gameModel, gR.oGmTowers);
                if (towers) {
                    std::unordered_set<std::string> seen;
                    for (uintptr_t i = 0; i < towers->max_length; i++) {
                        void* tm = towers->items[i]; if (!tm) continue;
                        Il2CppString* baseId = ReadMem<Il2CppString*>(tm, gR.oTmodBaseId);
                        const Il2CppArray* upgs = ReadMem<const Il2CppArray*>(tm, gR.oTmodUpgrades);
                        if (!baseId || !upgs) continue;
                        for (uintptr_t u = 0; u < upgs->max_length; u++) {
                            void* upm = upgs->items[u]; if (!upm) continue;
                            Il2CppString* upgId = ReadMem<Il2CppString*>(upm, gR.oUpmUpgrade);
                            if (!upgId) continue;
                            std::string key = Il2StrToUtf8(baseId) + ":" + Il2StrToUtf8(upgId);
                            if (seen.insert(key).second) {
                                ((void(__fastcall*)(void*, void*, void*, float, const MethodInfo*))MethodPtr(gR.mBpAcquireUpgrade))(
                                    player, baseId, upgId, 0.0f, gR.mBpAcquireUpgrade);
                            }
                        }
                    }
                }
            }
            if (doKnow && MethodPtr(gR.mBpAcquireKnowledge)) {
                const Il2CppArray* ks = ReadMem<const Il2CppArray*>(gameModel, gR.oGmAllKnowledge);
                if (ks) for (uintptr_t i = 0; i < ks->max_length; i++) {
                    void* km = ks->items[i]; if (!km) continue;
                    void* kn = ReadMem<void*>(km, gR.oModelName);
                    if (kn) ((void(__fastcall*)(void*, void*, const MethodInfo*))MethodPtr(gR.mBpAcquireKnowledge))(player, kn, gR.mBpAcquireKnowledge);
                }
            }
            if (doMaps) {
                if (MethodPtr(gR.mGdGetInstance) && MethodPtr(gR.mBpUnlockAllMapsDiff)) {
                    void* gd = ((void*(__fastcall*)(const MethodInfo*))MethodPtr(gR.mGdGetInstance))(gR.mGdGetInstance);
                    void* mapSet = gd ? ReadMem<void*>(gd, gR.oGdMapSet) : nullptr;
                    if (mapSet) {
                        for (int d = 0; d <= 3; d++)
                            ((uint8_t(__fastcall*)(void*, int, void*, const MethodInfo*))MethodPtr(gR.mBpUnlockAllMapsDiff))(
                                player, d, mapSet, gR.mBpUnlockAllMapsDiff);
                    }
                }
                if (profile && MethodPtr(gR.mKfSetValue)) {
                    void* kf = ReadMem<void*>(profile, gR.oProfUnlockAllModes);
                    if (kf) ((void(__fastcall*)(void*, double, const MethodInfo*))MethodPtr(gR.mKfSetValue))(kf, 1.0, gR.mKfSetValue);
                }
            }
            if (MethodPtr(gR.mBpSaveNow))
                ((void(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mBpSaveNow))(player, gR.mBpSaveNow);
            ShowToast(act.kind == ACT_UNLOCK_ALL ? L"Unlocked All Monkeys, Upgrades, Knowledge & Maps!" : L"Unlock Applied & Saved!");
        }
        break;
    case ACT_SAVE_PROFILE:
        if (player && MethodPtr(gR.mBpSaveNow)) {
            ((void(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mBpSaveNow))(player, gR.mBpSaveNow);
            ShowToast(L"Profile Saved to Disk!");
        }
        break;
    default:
        break;
    }
}

static bool  gWasGodMode = false;
static float gSavedPreGodHealth = 0.0f;
static bool  gWasSpeedEnabled = false;

static void SafeMainThreadTick(void* gameInst)
{
    static int sFrame = 0;
    sFrame++;

    void* inGameInst = nullptr;
    if (gR.fInGameInstance && gIl2.field_static_get_value)
        gIl2.field_static_get_value(gR.fInGameInstance, &inGameInst);

    void* uts = inGameInst ? ReadMem<void*>(inGameInst, gR.oInGameBridge) : nullptr;
    void* sim = uts ? ReadMem<void*>(uts, gR.oUtsSim) : nullptr;
    void* player = MethodPtr(gR.mGameGetPlayer)
        ? ((void*(__fastcall*)(const MethodInfo*))MethodPtr(gR.mGameGetPlayer))(gR.mGameGetPlayer) : nullptr;

    // 1. Drain Pending Actions safely on main thread
    std::vector<PendingAction> todo;
    {
        std::lock_guard<std::mutex> lk(gActionMtx);
        todo.swap(gActionQueue);
    }
    for (const auto& act : todo) {
        ExecuteActionOnMainThread(act, uts, sim, player, gameInst);
        gUiDirty = true;
    }

    // Restore modified BloonModels immediately if Strip Traits toggled OFF
    if (!gStripTraits && !gOrigBloonModels.empty()) {
        RestoreBloonModelsIfNeeded();
    }

    // 2. Live Match Continuous Cheats + Telemetry
    gStats.inMatch = (uts != nullptr && sim != nullptr);
    if (gStats.inMatch) {
        if (gInfCash && MethodPtr(gR.mUtsGetCash) && MethodPtr(gR.mUtsSetCash)) {
            double cur = ((double(__fastcall*)(void*, int, const MethodInfo*))MethodPtr(gR.mUtsGetCash))(uts, -1, gR.mUtsGetCash);
            if (cur < (double)gTargetCash) {
                ((void(__fastcall*)(void*, double, int, const MethodInfo*))MethodPtr(gR.mUtsSetCash))(uts, (double)gTargetCash, -1, gR.mUtsSetCash);
            }
        }
        if (gGodMode && MethodPtr(gR.mSimSetHealth)) {
            float curH = MethodPtr(gR.mUtsGetHealth)
                ? ((float(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mUtsGetHealth))(uts, gR.mUtsGetHealth) : 100.0f;
            if (curH > 0.0f && curH < 90000.0f) {
                gSavedPreGodHealth = curH;
            }
            if (curH < 99999.0f) {
                ((void(__fastcall*)(void*, float, uint8_t, const MethodInfo*))MethodPtr(gR.mSimSetHealth))(sim, 99999.0f, 1, gR.mSimSetHealth);
            }
            gWasGodMode = true;
        } else if (!gGodMode && gWasGodMode) {
            gWasGodMode = false;
            if (gSavedPreGodHealth > 0.0f && gSavedPreGodHealth < 90000.0f && MethodPtr(gR.mSimSetHealth)) {
                ((void(__fastcall*)(void*, float, uint8_t, const MethodInfo*))MethodPtr(gR.mSimSetHealth))(sim, gSavedPreGodHealth, 1, gR.mSimSetHealth);
                gStats.health = gSavedPreGodHealth;
            } else if (MethodPtr(gR.mSimResetHealth)) {
                ((void(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mSimResetHealth))(sim, gR.mSimResetHealth);
                float afterH = MethodPtr(gR.mUtsGetHealth)
                    ? ((float(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mUtsGetHealth))(uts, gR.mUtsGetHealth) : 0.0f;
                if ((afterH <= 0.0f || afterH >= 90000.0f) && MethodPtr(gR.mSimSetHealth)) {
                    ((void(__fastcall*)(void*, float, uint8_t, const MethodInfo*))MethodPtr(gR.mSimSetHealth))(sim, 150.0f, 1, gR.mSimSetHealth);
                }
            } else if (MethodPtr(gR.mSimSetHealth)) {
                ((void(__fastcall*)(void*, float, uint8_t, const MethodInfo*))MethodPtr(gR.mSimSetHealth))(sim, 150.0f, 1, gR.mSimSetHealth);
            }
            gSavedPreGodHealth = 0.0f;
            ShowToast(L"God Mode OFF — Normal Health Restored");
        }
        if (gInstantCooldowns) {
            WriteMem<uint8_t>(sim, gR.oSimInstantCooldowns, 1);
            if ((sFrame % 12) == 0 && MethodPtr(gR.mUtsResetAbilityCooldowns)) {
                ((void(__fastcall*)(void*, int, uint8_t, uint8_t, const MethodInfo*))MethodPtr(gR.mUtsResetAbilityCooldowns))(uts, -1, 1, 1, gR.mUtsResetAbilityCooldowns);
            }
        } else {
            WriteMem<uint8_t>(sim, gR.oSimInstantCooldowns, 0);
        }
        if (gAutoStart) {
            WriteMem<uint8_t>(sim, gR.oSimAutoPlay, 1);
        }
        if (gSpeedEnabled) {
            if (MethodPtr(gR.mUtsSetFastForward)) {
                ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mUtsSetFastForward))(uts, 1, gR.mUtsSetFastForward);
            }
            if (gR.fTmReplayMult && gIl2.field_static_set_value) {
                uint8_t ffActive = 1, inBetween = 0;
                if (gR.fTmFFActive && gIl2.field_static_get_value) gIl2.field_static_get_value(gR.fTmFFActive, &ffActive);
                if (gR.fTmInBetween && gIl2.field_static_get_value) gIl2.field_static_get_value(gR.fTmInBetween, &inBetween);
                double mult = (ffActive && !inBetween) ? ((double)gSpeedMult / 3.0) : (double)gSpeedMult;
                gIl2.field_static_set_value(gR.fTmReplayMult, &mult);
            }
            gWasSpeedEnabled = true;
        } else if (gWasSpeedEnabled) {
            gWasSpeedEnabled = false;
            if (gR.fTmReplayMult && gIl2.field_static_set_value) {
                double one = 1.0;
                gIl2.field_static_set_value(gR.fTmReplayMult, &one);
            }
            if (MethodPtr(gR.mUtsSetFastForward)) {
                ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mUtsSetFastForward))(uts, 0, gR.mUtsSetFastForward);
            }
        }

        // Per-tower buffs every ~10 frames (Infinite Range + Camo detection)
        if ((sFrame % 10) == 0) {
            void* ttss = ReadMem<void*>(uts, gR.oUtsTtss);
            int tCnt = ListCount(ttss);
            gStats.towerCount = tCnt;
            for (int i = 0; i < tCnt; i++) {
                void* tts = ListGetItem(ttss, i);
                void* tower = tts ? ReadMem<void*>(tts, gR.oTtsTower) : nullptr;
                if (!tower) continue;
                if (gPopAllTypes) {
                    WriteMem<uint8_t>(tower, gR.oTowerCanTargetCamo, 1);
                }
                void* tm = ReadMem<void*>(tower, gR.oTowerModel);
                if (tm) {
                    if (gInfRange) {
                        WriteMem<uint8_t>(tm, gR.oTmodIgnoreBlockers, 1);
                        WriteMem<uint8_t>(tm, gR.oTmodIsGlobalRange, 1);
                    }
                }
                void* behList = ReadMem<void*>(tower, gR.oTowerModelBehaviors);
                int bCnt = ListCount(behList);
                for (int b = 0; b < bCnt; b++) {
                    Il2CppObject* beh = (Il2CppObject*)ListGetItem(behList, b);
                    if (!beh || !beh->klass || !gR.kAttack) continue;
                    if (IsSameClass(beh->klass, gR.kAttack)) {
                        if (gPopAllTypes) WriteMem<uint8_t>(beh, gR.oAttackCantTargetCamo, 0);
                        void* am = ReadMem<void*>(beh, gR.oAttackModel);
                        if (gInfRange) {
                            if (gOrigAttackRanges.find(beh) == gOrigAttackRanges.end()) {
                                gOrigAttackRanges[beh] = ReadMem<float>(beh, gR.oAttackRange);
                            }
                            if (ReadMem<float>(beh, gR.oAttackRange) < 5000.0f) {
                                WriteMem<float>(beh, gR.oAttackRange, 9999.0f);
                                if (am) {
                                    WriteMem<float>(am, gR.oAmodRange, 9999.0f);
                                    WriteMem<uint8_t>(am, gR.oAmodThroughWalls, 1);
                                }
                            }
                        } else {
                            auto it = gOrigAttackRanges.find(beh);
                            if (it != gOrigAttackRanges.end()) {
                                WriteMem<float>(beh, gR.oAttackRange, it->second);
                                if (am) WriteMem<float>(am, gR.oAmodRange, it->second);
                                gOrigAttackRanges.erase(it);
                            }
                        }
                    }
                }
            }
        }
    } else {
        gStats.towerCount = 0;
        gOrigAttackRanges.clear();
        gWasGodMode = false;
        gSavedPreGodHealth = 0.0f;
        if (!gSpeedEnabled && gWasSpeedEnabled) {
            gWasSpeedEnabled = false;
            if (gR.fTmReplayMult && gIl2.field_static_set_value) {
                double one = 1.0;
                gIl2.field_static_set_value(gR.fTmReplayMult, &one);
            }
        }
    }

    // Refresh Telemetry ~5 times/sec
    if ((sFrame % 12) == 0) {
        if (gStats.inMatch) {
            if (MethodPtr(gR.mUtsGetCash))
                gStats.cash = ((double(__fastcall*)(void*, int, const MethodInfo*))MethodPtr(gR.mUtsGetCash))(uts, -1, gR.mUtsGetCash);
            if (MethodPtr(gR.mUtsGetHealth))
                gStats.health = ((float(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mUtsGetHealth))(uts, gR.mUtsGetHealth);
            if (MethodPtr(gR.mUtsGetShield))
                gStats.shield = ((float(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mUtsGetShield))(uts, gR.mUtsGetShield);
            if (MethodPtr(gR.mUtsGetCurrentRound))
                gStats.round = ((int(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mUtsGetCurrentRound))(uts, gR.mUtsGetCurrentRound) + 1;
            void* bm = ReadMem<void*>(sim, gR.oSimBloonManager);
            gStats.activeBloons = bm ? ReadMem<int32_t>(bm, gR.oBmActiveBloonCount) : 0;
            gStats.isSandbox = ReadMem<uint8_t>(sim, gR.oSimSandbox) != 0;
        }
        if (player && MethodPtr(gR.mBpGetData) && MethodPtr(gR.mKfGetValue)) {
            void* prof = ((void*(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mBpGetData))(player, gR.mBpGetData);
            if (prof) {
                void* kfMM = ReadMem<void*>(prof, gR.oProfMonkeyMoney);
                void* kfTr = ReadMem<void*>(prof, gR.oProfTrophies);
                void* kfKn = ReadMem<void*>(prof, gR.oProfKnowledgePts);
                if (kfMM) gStats.monkeyMoney  = ((double(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mKfGetValue))(kfMM, gR.mKfGetValue);
                if (kfTr) gStats.trophies     = ((double(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mKfGetValue))(kfTr, gR.mKfGetValue);
                if (kfKn) gStats.knowledgePts = ((double(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mKfGetValue))(kfKn, gR.mKfGetValue);
            }
        }
        if (gMenu) gUiDirty = true;
    }
}

static void __fastcall hkGameUpdate(void* __this, const MethodInfo* method)
{
    if (!gUnloading.load()) {
        __try {
            SafeMainThreadTick(__this);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            // Protect Unity main thread during level transitions
        }
    }
    if (oGameUpdate) oGameUpdate(__this, method);
}

static void __fastcall hkTakeDamage(void* __this, float damage, const MethodInfo* method)
{
    if (gGodMode && !gUnloading.load()) return;
    if (oTakeDamage) oTakeDamage(__this, damage, method);
}

static double __fastcall hkAddCash(void* __this, double c, int from, int cashIndex, int source, void* tower, uint8_t cashDoubleable, const MethodInfo* method)
{
    if (gCashMultEnabled && c > 0.0 && !gUnloading.load()) {
        c *= (double)gCashMult;
    }
    return oAddCash ? oAddCash(__this, c, from, cashIndex, source, tower, cashDoubleable, method) : c;
}

static double __fastcall hkGetFFTimeScale(const MethodInfo* method)
{
    double base = oGetFFTimeScale ? oGetFFTimeScale(method) : 3.0;
    if (gSpeedEnabled && !gUnloading.load()) return (double)gSpeedMult;
    return base;
}

static uint8_t __fastcall hkCanPlace(void* __this, uint64_t atVec2, void* tm, void* existing, void* retData, uint8_t checkOverlaps, uint8_t ignoreInput, uint8_t isTryPlacing, const MethodInfo* method)
{
    if (gPlaceAnywhere && !gUnloading.load()) return 1;
    return oCanPlace ? oCanPlace(__this, atVec2, tm, existing, retData, checkOverlaps, ignoreInput, isTryPlacing, method) : 1;
}

static float __fastcall hkGetTowerCost(void* __this, void* tower, const void* pos, void* ti, int owner, const MethodInfo* method)
{
    if (gFreeTowers && !gUnloading.load()) return 0.0f;
    return oGetTowerCost ? oGetTowerCost(__this, tower, pos, ti, owner, method) : 0.0f;
}

static float __fastcall hkGetUpgCost(void* __this, void* tower, int path, int tier, float overrideBase, uint8_t isParagon, const MethodInfo* method)
{
    if (gFreeUpgrades && !gUnloading.load()) return 0.0f;
    return oGetUpgCost ? oGetUpgCost(__this, tower, path, tier, overrideBase, isParagon, method) : 0.0f;
}

static uint8_t __fastcall hkCanUpgTower(void* __this, void* tower, int path, int tier, int inputIdx, float* cost, uint8_t ignoreCost, const MethodInfo* method)
{
    if (gFreeUpgrades && !gUnloading.load()) {
        ignoreCost = 1;
        uint8_t ok = oCanUpgTower ? oCanUpgTower(__this, tower, path, tier, inputIdx, cost, ignoreCost, method) : 1;
        if (cost) *cost = 0.0f;
        return ok;
    }
    return oCanUpgTower ? oCanUpgTower(__this, tower, path, tier, inputIdx, cost, ignoreCost, method) : 0;
}

static uint8_t __fastcall hkCanUpgParagon(void* __this, void* tower, int inputIdx, float* cost, double nonUpgInvest, const MethodInfo* method)
{
    uint8_t ok = oCanUpgParagon ? oCanUpgParagon(__this, tower, inputIdx, cost, nonUpgInvest, method) : 0;
    if (gFreeUpgrades && cost && !gUnloading.load()) *cost = 0.0f;
    return ok;
}

static float __fastcall hkWeaponGetRate(void* __this, uint8_t forceCalc, const MethodInfo* method)
{
    float r = oWeaponGetRate ? oWeaponGetRate(__this, forceCalc, method) : 1.0f;
    if (gRapidFire && gFireRateMult > 1.0f && !gUnloading.load()) {
        return (std::max)(0.015f, r / gFireRateMult);
    }
    return r;
}

static void __fastcall hkUpdateRange(void* __this, const MethodInfo* method)
{
    if (oUpdateRange) oUpdateRange(__this, method);
    if (gInfRange && __this && !gUnloading.load()) {
        if (gOrigAttackRanges.find(__this) == gOrigAttackRanges.end()) {
            gOrigAttackRanges[__this] = ReadMem<float>(__this, gR.oAttackRange);
        }
        WriteMem<float>(__this, gR.oAttackRange, 9999.0f);
    }
}

static uint8_t __fastcall hkCalcCantCamo(void* __this, const MethodInfo* method)
{
    if (gPopAllTypes && !gUnloading.load()) return 0;
    return oCalcCantCamo ? oCalcCantCamo(__this, method) : 0;
}

static uint8_t __fastcall hkFilterLOS(void* __this, void* bloon, const MethodInfo* method)
{
    if (gInfRange && !gUnloading.load()) return 1;
    return oFilterLOS ? oFilterLOS(__this, bloon, method) : 1;
}

static float __fastcall hkBloonSpeed(void* __this, const MethodInfo* method)
{
    if (gFreezeBloons && !gUnloading.load()) return 0.0f;
    float s = oBloonSpeed ? oBloonSpeed(__this, method) : 1.0f;
    if (gSlowBloons && !gUnloading.load()) return s * (1.0f - std::clamp(gSlowPct, 0.05f, 0.95f));
    return s;
}

static float __fastcall hkBloonModDmg(void* __this, int immune, int origImmune, void* bm, float amount, void* proj, const MethodInfo* method)
{
    if (gPopAllTypes && !gUnloading.load()) {
        immune = 0;
        origImmune = 0;
    }
    if (gOneShot && !gUnloading.load()) return 999999.0f;
    float res = oBloonModDmg ? oBloonModDmg(__this, immune, origImmune, bm, amount, proj, method) : amount;
    if (gDmgBoost && !gUnloading.load()) res *= gDmgMult;
    return res;
}

static void __fastcall hkBloonInit(void* __this, void* entity, void* modelToUse, const MethodInfo* method)
{
    if (gStripTraits && modelToUse && !gUnloading.load()) {
        if (gOrigBloonModels.find(modelToUse) == gOrigBloonModels.end()) {
            BloonTraitCache btc{};
            btc.camo    = ReadMem<uint8_t>(modelToUse, gR.oBmCamo);
            btc.camoBlk = ReadMem<uint8_t>(modelToUse, gR.oBmCamoBlocked);
            btc.grow    = ReadMem<uint8_t>(modelToUse, gR.oBmGrow);
            btc.fort    = ReadMem<uint8_t>(modelToUse, gR.oBmFortified);
            btc.props   = ReadMem<int32_t>(modelToUse, gR.oBmProps);
            gOrigBloonModels[modelToUse] = btc;
        }
        WriteMem<uint8_t>(modelToUse, gR.oBmCamo, 0);
        WriteMem<uint8_t>(modelToUse, gR.oBmCamoBlocked, 0);
        WriteMem<uint8_t>(modelToUse, gR.oBmGrow, 0);
        WriteMem<uint8_t>(modelToUse, gR.oBmFortified, 0);
        WriteMem<int32_t>(modelToUse, gR.oBmProps, 0);
    }
    if (oBloonInit) oBloonInit(__this, entity, modelToUse, method);
}

static bool InitIl2CppAndGameHooks()
{
    HMODULE hGA = nullptr;
    for (int i = 0; i < 120 && !gUnloading.load(); i++) {
        hGA = GetModuleHandleW(L"GameAssembly.dll");
        if (hGA) break;
        Sleep(200);
    }
    if (!hGA) { MarsLog("[IL2CPP] GameAssembly.dll timeout"); return false; }

    gIl2.domain_get                 = (fn_domain_get)GetProcAddress(hGA, "il2cpp_domain_get");
    gIl2.domain_assembly_open       = (fn_domain_assembly_open)GetProcAddress(hGA, "il2cpp_domain_assembly_open");
    gIl2.assembly_get_image         = (fn_assembly_get_image)GetProcAddress(hGA, "il2cpp_assembly_get_image");
    gIl2.class_from_name            = (fn_class_from_name)GetProcAddress(hGA, "il2cpp_class_from_name");
    gIl2.class_get_parent           = (fn_class_get_parent)GetProcAddress(hGA, "il2cpp_class_get_parent");
    gIl2.class_get_name             = (fn_class_get_name)GetProcAddress(hGA, "il2cpp_class_get_name");
    gIl2.class_get_method_from_name = (fn_class_get_method_from_name)GetProcAddress(hGA, "il2cpp_class_get_method_from_name");
    gIl2.class_get_field_from_name  = (fn_class_get_field_from_name)GetProcAddress(hGA, "il2cpp_class_get_field_from_name");
    gIl2.field_get_offset           = (fn_field_get_offset)GetProcAddress(hGA, "il2cpp_field_get_offset");
    gIl2.field_static_get_value     = (fn_field_static_get_value)GetProcAddress(hGA, "il2cpp_field_static_get_value");
    gIl2.field_static_set_value     = (fn_field_static_set_value)GetProcAddress(hGA, "il2cpp_field_static_set_value");
    gIl2.string_new                 = (fn_string_new)GetProcAddress(hGA, "il2cpp_string_new");
    gIl2.object_new                 = (fn_object_new)GetProcAddress(hGA, "il2cpp_object_new");
    gIl2.array_new                  = (fn_array_new)GetProcAddress(hGA, "il2cpp_array_new");
    gIl2.thread_attach              = (fn_thread_attach)GetProcAddress(hGA, "il2cpp_thread_attach");
    gIl2.runtime_invoke             = (fn_runtime_invoke)GetProcAddress(hGA, "il2cpp_runtime_invoke");

    if (!gIl2.domain_get || !gIl2.domain_assembly_open || !gIl2.assembly_get_image || !gIl2.class_from_name) {
        MarsLog("[IL2CPP] Missing required IL2CPP exports");
        return false;
    }

    Il2CppDomain* dom = nullptr;
    Il2CppAssembly* asmObj = nullptr;
    for (int i = 0; i < 120 && !gUnloading.load(); i++) {
        dom = gIl2.domain_get();
        if (dom) {
            if (gIl2.thread_attach) gIl2.thread_attach(dom);
            asmObj = gIl2.domain_assembly_open(dom, "Assembly-CSharp");
            if (asmObj) {
                gAsmCSharp = gIl2.assembly_get_image(asmObj);
                if (gAsmCSharp && gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Unity", "Game")) break;
            }
        }
        Sleep(250);
    }
    if (!gAsmCSharp) { MarsLog("[IL2CPP] Failed to open Assembly-CSharp"); return false; }
    MarsLog("[IL2CPP] Assembly-CSharp ready (%p)", gAsmCSharp);

    // Resolve Classes
    gR.kGame              = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Unity", "Game");
    gR.kInGame            = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Unity.UI_New.InGame", "InGame");
    gR.kUts               = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Unity.Bridge", "UnityToSimulation");
    gR.kTts               = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Unity.Bridge", "TowerToSimulation");
    gR.kAbilityToSim      = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Unity.Bridge", "AbilityToSimulation");
    gR.kAbility           = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Simulation.Towers.Behaviors.Abilities", "Ability");
    gR.kSim               = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Simulation", "Simulation");
    gR.kBloonMgr          = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Simulation.Bloons", "BloonManager");
    gR.kTimeMgr           = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Simulation", "TimeManager");
    gR.kMap               = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Simulation.Track", "Map");
    gR.kTowerMgr          = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Simulation.Towers", "TowerManager");
    gR.kTower             = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Simulation.Towers", "Tower");
    gR.kAttack            = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Simulation.Towers.Behaviors.Attack", "Attack");
    gR.kWeapon            = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Simulation.Towers.Weapons", "Weapon");
    gR.kBloon             = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Simulation.Bloons", "Bloon");
    gR.kBloonModel        = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Models.Bloons", "BloonModel");
    gR.kBloonEmissionModel= gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Models.Rounds", "BloonEmissionModel");
    gR.kGameModel         = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Models", "GameModel");
    gR.kTowerModel        = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Models.Towers", "TowerModel");
    gR.kAttackModel       = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Models.Towers.Behaviors.Attack", "AttackModel");
    gR.kUpgradePathModel  = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Models.Towers.Upgrades", "UpgradePathModel");
    gR.kTowerDetailsModel = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Models.TowerSets", "TowerDetailsModel");
    gR.kKnowledgeModel    = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Models.Knowledge", "KnowledgeModel");
    gR.kGameData          = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Data", "GameData");
    gR.kBtd6Player        = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Unity.Player", "Btd6Player");
    gR.kProfileModel      = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Models.Profile", "ProfileModel");
    gR.kKonFuze           = gIl2.class_from_name(gAsmCSharp, "Assets.Scripts.Utils", "KonFuze");

    // Resolve Fields
    gR.fGameInstance      = gR.kGame   ? gIl2.class_get_field_from_name(gR.kGame, "instance") : nullptr;
    gR.oGameModel         = FindFieldOffsetWalk(gR.kGame, "model", 0x20);
    gR.fInGameInstance    = gR.kInGame ? gIl2.class_get_field_from_name(gR.kInGame, "instance") : nullptr;
    gR.oInGameBridge      = FindFieldOffsetWalk(gR.kInGame, "bridge", 0xC0);

    gR.oUtsSim            = FindFieldOffsetWalk(gR.kUts, "simulation", 0x28);
    gR.oUtsTtss           = FindFieldOffsetWalk(gR.kUts, "ttss", 0x60);
    gR.oTtsTower          = FindFieldOffsetWalk(gR.kTts, "tower", 0x18);
    gR.oAtosAbility       = FindFieldOffsetWalk(gR.kAbilityToSim, "ability", 0x10);

    gR.oSimInstantCooldowns = FindFieldOffsetWalk(gR.kSim, "instantCooldowns", 0x42);
    gR.oSimBloonManager     = FindFieldOffsetWalk(gR.kSim, "bloonManager", 0x68);
    gR.oSimAutoPlay         = FindFieldOffsetWalk(gR.kSim, "autoPlay", 0x1DD);
    gR.oSimSandbox          = FindFieldOffsetWalk(gR.kSim, "sandbox", 0x2D0);
    gR.oBmActiveBloonCount  = FindFieldOffsetWalk(gR.kBloonMgr, "activeBloonCount", 0x64);
    gR.fTmFFActive          = gR.kTimeMgr ? gIl2.class_get_field_from_name(gR.kTimeMgr, "<FastForwardActive>k__BackingField") : nullptr;
    gR.fTmInBetween         = gR.kTimeMgr ? gIl2.class_get_field_from_name(gR.kTimeMgr, "inBetweenRounds") : nullptr;
    gR.fTmReplayMult        = gR.kTimeMgr ? gIl2.class_get_field_from_name(gR.kTimeMgr, "replayTimeScaleMultiplier") : nullptr;

    gR.oTowerCanTargetCamo  = FindFieldOffsetWalk(gR.kTower, "canTargetCamo", 0x196);
    gR.oTowerModel          = FindFieldOffsetWalk(gR.kTower, "towerModel", 0x1A0);
    gR.oTowerModelBehaviors = FindFieldOffsetWalk(gR.kTower, "modelBehaviors", 0x1A8);

    gR.oAttackModel         = FindFieldOffsetWalk(gR.kAttack, "attackModel", 0x68);
    gR.oAttackRange         = FindFieldOffsetWalk(gR.kAttack, "range", 0x9C);
    gR.oAttackCantTargetCamo= FindFieldOffsetWalk(gR.kAttack, "cantTargetCamo", 0xA2);

    gR.oBmProps             = FindFieldOffsetWalk(gR.kBloonModel, "bloonProperties", 0x78);
    gR.oBmCamo              = FindFieldOffsetWalk(gR.kBloonModel, "isCamo", 0x8A);
    gR.oBmCamoBlocked       = FindFieldOffsetWalk(gR.kBloonModel, "isCamoBlocked", 0x8B);
    gR.oBmGrow              = FindFieldOffsetWalk(gR.kBloonModel, "isGrow", 0x8C);
    gR.oBmFortified         = FindFieldOffsetWalk(gR.kBloonModel, "isFortified", 0x8D);

    gR.oGmTowers            = FindFieldOffsetWalk(gR.kGameModel, "towers", 0x108);
    gR.oGmAllKnowledge      = FindFieldOffsetWalk(gR.kGameModel, "allKnowledge", 0x128);
    gR.oGmTowerSet          = FindFieldOffsetWalk(gR.kGameModel, "towerSet", 0x140);
    gR.oGmHeroSet           = FindFieldOffsetWalk(gR.kGameModel, "heroSet", 0x148);

    gR.oTmodBaseId          = FindFieldOffsetWalk(gR.kTowerModel, "baseId", 0x28);
    gR.oTmodRange           = FindFieldOffsetWalk(gR.kTowerModel, "range", 0x5C);
    gR.oTmodIgnoreBlockers  = FindFieldOffsetWalk(gR.kTowerModel, "ignoreBlockers", 0x60);
    gR.oTmodIsGlobalRange   = FindFieldOffsetWalk(gR.kTowerModel, "isGlobalRange", 0x61);
    gR.oTmodUpgrades        = FindFieldOffsetWalk(gR.kTowerModel, "upgrades", 0xE0);
    gR.oAmodRange           = FindFieldOffsetWalk(gR.kAttackModel, "range", 0x38);
    gR.oAmodThroughWalls    = FindFieldOffsetWalk(gR.kAttackModel, "attackThroughWalls", 0x54);
    gR.oUpmUpgrade          = FindFieldOffsetWalk(gR.kUpgradePathModel, "upgrade", 0x30);
    gR.oTdmTowerId          = FindFieldOffsetWalk(gR.kTowerDetailsModel, "towerId", 0x28);
    gR.oModelName           = FindFieldOffsetWalk(gR.kKnowledgeModel, "_name", 0x20);
    gR.oGdMapSet            = FindFieldOffsetWalk(gR.kGameData, "mapSet", 0x88);

    gR.oProfUnlockAllModes  = FindFieldOffsetWalk(gR.kProfileModel, "UnlockAllModes", 0xA8);
    gR.oProfMonkeyMoney     = FindFieldOffsetWalk(gR.kProfileModel, "monkeyMoney", 0x140);
    gR.oProfTrophies        = FindFieldOffsetWalk(gR.kProfileModel, "trophies", 0x170);
    gR.oProfKnowledgePts    = FindFieldOffsetWalk(gR.kProfileModel, "knowledgePoints", 0x188);

    // Resolve Methods
    gR.mGameUpdate          = FindMethodWalk(gR.kGame, "Update", 0);
    gR.mGameGetPlayer       = FindMethodWalk(gR.kGame, "get_Player", 0);

    gR.mUtsSetCash          = FindMethodWalk(gR.kUts, "SetCash", 2);
    gR.mUtsGetCash          = FindMethodWalk(gR.kUts, "GetCash", 1);
    gR.mUtsGetHealth        = FindMethodWalk(gR.kUts, "GetHealth", 0);
    gR.mUtsGetShield        = FindMethodWalk(gR.kUts, "GetShield", 0);
    gR.mUtsGetCurrentRound  = FindMethodWalk(gR.kUts, "GetCurrentRound", 0);
    gR.mUtsSetRound         = FindMethodWalk(gR.kUts, "SetRound", 2);
    gR.mUtsStartRound       = FindMethodWalk(gR.kUts, "StartRound", 0);
    gR.mUtsDestroyAllBloons = FindMethodWalk(gR.kUts, "DestroyAllBloons", 0);
    gR.mUtsResetAbilityCooldowns = FindMethodWalk(gR.kUts, "ResetAbilityCooldowns", 3);
    gR.mUtsGetAllAbilities  = FindMethodWalk(gR.kUts, "GetAllAbilities", 2);
    gR.mUtsSetAutoPlay      = FindMethodWalk(gR.kUts, "SetAutoPlay", 1);
    gR.mUtsSetFastForward   = FindMethodWalk(gR.kUts, "SetFastForward", 1);
    gR.mUtsSetSandbox       = FindMethodWalk(gR.kUts, "SetSandbox", 1);
    gR.mUtsSellAllTowers    = FindMethodWalk(gR.kUts, "SellAllTowers", 1);
    gR.mUtsWin              = FindMethodWalk(gR.kUts, "Win", 0);
    gR.mUtsSpawnBloons      = FindMethodWalk(gR.kUts, "SpawnBloons", 3);

    gR.mAtosActivate        = FindMethodWalk(gR.kAbilityToSim, "Activate", 1);
    gR.mAbilityClearCooldown= FindMethodWalk(gR.kAbility, "ClearCooldown", 0);

    gR.mSimSetHealth        = FindMethodWalk(gR.kSim, "SetHealth", 2);
    gR.mSimResetHealth      = FindMethodWalk(gR.kSim, "ResetHealth", 0);
    gR.mSimSetShieldIgnoreMax= FindMethodWalk(gR.kSim, "SetShieldIgnoreMax", 1);
    gR.mSimTakeDamage       = FindMethodWalk(gR.kSim, "TakeDamage", 1);
    gR.mSimAddCash          = FindMethodWalk(gR.kSim, "AddCash", 6);

    gR.mTmGetFFScale        = FindMethodWalk(gR.kTimeMgr, "get_FastForwardTimeScale", 0);
    gR.mMapCanPlace         = FindMethodWalk(gR.kMap, "CanPlace", 7);

    gR.mTmGetTowerCost      = FindMethodWalk(gR.kTowerMgr, "GetTowerCost", 4);
    gR.mTmGetTowerUpgradeCost = FindMethodWalk(gR.kTowerMgr, "GetTowerUpgradeCost", 5);
    gR.mTmCanUpgradeTower   = FindMethodWalk(gR.kTowerMgr, "CanUpgradeTower", 6);
    gR.mTmCanUpgradeParagon = FindMethodWalk(gR.kTowerMgr, "CanUpgradeTowerParagon", 4);

    gR.mWeaponGetRate       = FindMethodWalk(gR.kWeapon, "GetRate", 1);
    gR.mAttackUpdateRange   = FindMethodWalk(gR.kAttack, "UpdateRange", 0);
    gR.mAttackCalcCantTargetCamo = FindMethodWalk(gR.kAttack, "CalcCantTargetCamo", 0);
    gR.mAttackFilterLOS     = FindMethodWalk(gR.kAttack, "FilterTargetWithLineOfSight", 1);

    gR.mBloonGetTotalSpeedFrames = FindMethodWalk(gR.kBloon, "get_TotalSpeedFrames", 0);
    gR.mBloonGetModDamage   = FindMethodWalk(gR.kBloon, "GetModifiedBloonDamage", 5);
    gR.mBloonInitialise     = FindMethodWalk(gR.kBloon, "Initialise", 2);
    gR.mBemCtor             = FindMethodWalk(gR.kBloonEmissionModel, ".ctor", 5);

    gR.mGdGetInstance       = FindMethodWalk(gR.kGameData, "get_Instance", 0);
    gR.mBpGetData           = FindMethodWalk(gR.kBtd6Player, "get_Data", 0);
    gR.mBpGainMM            = FindMethodWalk(gR.kBtd6Player, "GainMonkeyMoney", 2);
    gR.mBpGainXP            = FindMethodWalk(gR.kBtd6Player, "GainPlayerXP", 1);
    gR.mBpAddTowerXP        = FindMethodWalk(gR.kBtd6Player, "AddTowerXP", 2);
    gR.mBpAcquireKnowledge  = FindMethodWalk(gR.kBtd6Player, "AcquireKnowledge", 1);
    gR.mBpAcquireUpgrade    = FindMethodWalk(gR.kBtd6Player, "AcquireUpgrade", 3);
    gR.mBpUnlockHero        = FindMethodWalk(gR.kBtd6Player, "UnlockHero", 1);
    gR.mBpUnlockTower       = FindMethodWalk(gR.kBtd6Player, "UnlockTower", 1);
    gR.mBpUnlockAllMapsDiff = FindMethodWalk(gR.kBtd6Player, "UnlockAllMapsForMapDifficulty", 2);
    gR.mBpSaveNow           = FindMethodWalk(gR.kBtd6Player, "SaveNow", 0);

    gR.mKfAdd               = FindMethodWalk(gR.kKonFuze, "Add", 1);
    gR.mKfGetValue          = FindMethodWalk(gR.kKonFuze, "get_Value", 0);
    gR.mKfSetValue          = FindMethodWalk(gR.kKonFuze, "set_Value", 1);

    // Install IL2CPP Detours
    InstallHook("Game.Update",             MethodPtr(gR.mGameUpdate),              (void*)hkGameUpdate,     (void**)&oGameUpdate);
    InstallHook("Simulation.TakeDamage",   MethodPtr(gR.mSimTakeDamage),           (void*)hkTakeDamage,     (void**)&oTakeDamage);
    InstallHook("Simulation.AddCash",      MethodPtr(gR.mSimAddCash),              (void*)hkAddCash,        (void**)&oAddCash);
    InstallHook("TimeMgr.FastFwdScale",    MethodPtr(gR.mTmGetFFScale),            (void*)hkGetFFTimeScale, (void**)&oGetFFTimeScale);
    InstallHook("Map.CanPlace",            MethodPtr(gR.mMapCanPlace),             (void*)hkCanPlace,       (void**)&oCanPlace);
    InstallHook("TowerMgr.GetTowerCost",   MethodPtr(gR.mTmGetTowerCost),          (void*)hkGetTowerCost,   (void**)&oGetTowerCost);
    InstallHook("TowerMgr.GetUpgCost",     MethodPtr(gR.mTmGetTowerUpgradeCost),   (void*)hkGetUpgCost,     (void**)&oGetUpgCost);
    InstallHook("TowerMgr.CanUpgTower",    MethodPtr(gR.mTmCanUpgradeTower),       (void*)hkCanUpgTower,    (void**)&oCanUpgTower);
    InstallHook("TowerMgr.CanUpgParagon",  MethodPtr(gR.mTmCanUpgradeParagon),     (void*)hkCanUpgParagon,  (void**)&oCanUpgParagon);
    InstallHook("Weapon.GetRate",          MethodPtr(gR.mWeaponGetRate),           (void*)hkWeaponGetRate,  (void**)&oWeaponGetRate);
    InstallHook("Attack.UpdateRange",      MethodPtr(gR.mAttackUpdateRange),       (void*)hkUpdateRange,    (void**)&oUpdateRange);
    InstallHook("Attack.CalcCantCamo",     MethodPtr(gR.mAttackCalcCantTargetCamo),(void*)hkCalcCantCamo,   (void**)&oCalcCantCamo);
    InstallHook("Attack.FilterLOS",        MethodPtr(gR.mAttackFilterLOS),         (void*)hkFilterLOS,      (void**)&oFilterLOS);
    InstallHook("Bloon.TotalSpeedFrames",  MethodPtr(gR.mBloonGetTotalSpeedFrames),(void*)hkBloonSpeed,     (void**)&oBloonSpeed);
    InstallHook("Bloon.GetModDamage",      MethodPtr(gR.mBloonGetModDamage),       (void*)hkBloonModDmg,    (void**)&oBloonModDmg);
    InstallHook("Bloon.Initialise",        MethodPtr(gR.mBloonInitialise),         (void*)hkBloonInit,      (void**)&oBloonInit);

    gIl2Ready = true;
    return true;
}

// ============================================================================
// UI WIDGET TRACKING & GDI+ MARS RENDERER
// ============================================================================
static std::vector<uint32_t> gCanvasPixels;
static Gdiplus::Bitmap* gCanvasBmp = nullptr;
static ULONG_PTR gGdippToken = 0;

struct DrawCtx {
    Graphics* g;
    FontFamily* ff;
    Font* fTitle;
    Font* fSub;
    Font* fSec;
    Font* fBody;
    Font* fSmall;
    Font* fSmallB;
    Font* fTiny;
    double mx, my;
    bool click;
};

static bool InRect(double mx, double my, double x, double y, double w, double h)
{
    return mx >= x && mx <= x + w && my >= y && my <= y + h;
}

static void TrackTooltip(double mx, double my, double x, double y, double w, double h, const std::wstring& txt)
{
    if (!txt.empty() && InRect(mx, my, x, y, w, h)) gTooltipText = txt;
}

static void AddRoundRectPath(GraphicsPath& path, float x, float y, float w, float h, float r)
{
    float d = r * 2.0f;
    if (d > w) d = w;
    if (d > h) d = h;
    if (d < 1.0f) { path.AddRectangle(RectF(x, y, w, h)); return; }
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

static void FillRoundRect(Graphics* g, float x, float y, float w, float h, float r, Color fill, Color border, float bw = 1.0f)
{
    GraphicsPath path;
    AddRoundRectPath(path, x, y, w, h, r);
    if (fill.GetA() > 0) {
        SolidBrush br(fill);
        g->FillPath(&br, &path);
    }
    if (border.GetA() > 0 && bw > 0.0f) {
        Pen pen(border, bw);
        g->DrawPath(&pen, &path);
    }
}

static void DrawTxt(DrawCtx& dc, const std::wstring& s, float x, float y, float w, float h, Font* f, Color c,
                    StringAlignment align = StringAlignmentNear, StringAlignment valign = StringAlignmentCenter)
{
    StringFormat fmt;
    fmt.SetAlignment(align);
    fmt.SetLineAlignment(valign);
    fmt.SetTrimming(StringTrimmingEllipsisCharacter);
    fmt.SetFormatFlags(StringFormatFlagsNoWrap);
    SolidBrush br(c);
    dc.g->DrawString(s.c_str(), -1, f, RectF(x, y, w, h), &fmt, &br);
}

// Signature MARS Crescent + Orbit + Moon + Nova Star Emblem (1:1 Synced with MARSLoader.exe)
struct MarsLogoBitmaps {
    bool    baked     = false;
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
    constexpr int   kSz    = 128;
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
                    float v  = (py / (float)kSz) * 64.0f;
                    for (int sx = 0; sx < 2; sx++) {
                        float px = (float)x + (sx + 0.5f) * 0.5f;
                        float u  = (px / (float)kSz) * 64.0f;
                        float blur = 0.65f;

                        float dPlanet = std::hypot(u - 31.0f, v - 33.0f) - 20.0f;
                        float pa   = clampf(0.5f - dPlanet / blur);
                        float dVoid = std::hypot(u - 34.5f, v - 29.5f) - 15.8f;
                        float va   = clampf(0.5f - dVoid / blur);
                        float rimA = clampf(1.0f - std::fabs(dVoid) / (0.85f * blur)) * 0.38f;

                        float dx  = u - 32.0f, dy = v - 32.0f;
                        float rxp = dx * kCos25 - dy * kSin25;
                        float ryp = dx * kSin25 + dy * kCos25;
                        float q     = std::hypot(rxp / 27.0f, ryp / 9.0f);
                        float grad  = std::hypot(rxp / 729.0f, ryp / 81.0f);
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
                        float arcD   = std::hypot(rxp - aRad * std::cos(t), ryp - bRad * std::sin(t));
                        float frontA = clampf(1.0f - (arcD - 1.80f) / blur);
                        float moonA  = clampf(0.5f - (std::hypot(u - 13.8f, v - 16.8f) - 2.25f) / blur);

                        float stX = std::fabs(u - 47.0f) / 9.2f;
                        float stY = std::fabs(v - 17.0f) / 9.2f;
                        float starA = 0.0f;
                        if (stX <= 1.25f && stY <= 1.25f) {
                            float fStar = std::pow(stX, 0.56f) + std::pow(stY, 0.56f);
                            starA = clampf(0.5f - ((fStar - 1.0f) * 8.0f) / blur);
                        }

                        float aVal = 0.0f;
                        if (mode == 0) {
                            aVal = va;
                        } else if (mode == 1) {
                            float gGlow = clampf(1.0f - std::hypot(u - 30.0f, v - 34.0f) / 28.0f);
                            float glowA = (gGlow * gGlow) * 0.22f;
                            float cres  = pa * (1.0f - va);
                            aVal = clampf(std::max({ glowA, cres, rimA, backA }));
                        } else if (mode == 2) {
                            float gt    = 1.0f - clampf(((u - 11.0f) + (v - 13.0f)) / 62.0f);
                            float sheen = pa * (1.0f - va) * gt * 0.85f;
                            aVal = clampf(std::max({ sheen, frontA, moonA }));
                        } else {
                            aVal = starA;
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

static void DrawMarsB1Logo(Graphics* g, float cx, float cy, float size)
{
    EnsureMarsLogoBitmaps();
    float x = cx - size * 0.5f;
    float y = cy - size * 0.5f;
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
        g->DrawImage(bmp, dst, 0.0f, 0.0f, 128.0f, 128.0f, UnitPixel, &ia);
    };

    float ar, ag, ab; GetAccentRGB(ar, ag, ab);
    float lr = ar + (1.0f - ar) * 0.56f, lg = ag + (1.0f - ag) * 0.56f, lb = ab + (1.0f - ab) * 0.56f;

    InterpolationMode prevInterp = g->GetInterpolationMode();
    g->SetInterpolationMode(InterpolationModeHighQualityBicubic);
    if (gMarsLogo.voidBmp) g->DrawImage(gMarsLogo.voidBmp, RectF(x, y, size, size), 0.0f, 0.0f, 128.0f, 128.0f, UnitPixel);
    drawTinted(gMarsLogo.accentBmp, ar, ag, ab);
    drawTinted(gMarsLogo.lightBmp,  lr, lg, lb);
    if (gMarsLogo.starBmp) g->DrawImage(gMarsLogo.starBmp, RectF(x, y, size, size), 0.0f, 0.0f, 128.0f, 128.0f, UnitPixel);
    g->SetInterpolationMode(prevInterp);
}

static bool DrawToggleRow(DrawCtx& dc, float x, float y, float w, const std::wstring& label, bool& val, const std::wstring& tip = L"")
{
    bool hov = InRect(dc.mx, dc.my, x, y, w, 28.0);
    if (hov) {
        FillRoundRect(dc.g, x, y, w, 28.0f, 7.0f, GpCol(1.f, 1.f, 1.f, 0.045f), Color(0));
    }
    TrackTooltip(dc.mx, dc.my, x, y, w, 28.0, tip);

    Color tc = val ? GpCol(0.96f, 0.98f, 1.00f) : (hov ? GpCol(0.88f, 0.91f, 0.97f) : GpCol(0.68f, 0.72f, 0.82f));
    DrawTxt(dc, label, x + 8.0f, y, w - 58.0f, 28.0f, dc.fBody, tc);

    float px = x + w - 46.0f, py = y + 4.0f, pw = 38.0f, ph = 20.0f;
    Color pillFill = val ? GpAccent(0.85f) : GpCol(0.11f, 0.11f, 0.17f, 0.95f);
    Color pillBrd  = val ? GpAccent(1.00f, 1.2f) : GpCol(1.f, 1.f, 1.f, 0.14f);
    FillRoundRect(dc.g, px, py, pw, ph, ph * 0.5f, pillFill, pillBrd, 1.0f);

    float kx = val ? (px + pw - 16.0f) : (px + 2.5f);
    SolidBrush knob(GpCol(1.f, 1.f, 1.f, val ? 0.98f : 0.72f));
    dc.g->FillEllipse(&knob, kx, py + 2.5f, 15.0f, 15.0f);

    if (hov && dc.click) {
        val = !val;
        gUiDirty = true;
        return true;
    }
    return false;
}

static bool DrawActionButton(DrawCtx& dc, float x, float y, float w, float h, const std::wstring& label,
                             bool accentStyle = false, const std::wstring& tip = L"")
{
    bool hov = InRect(dc.mx, dc.my, x, y, w, h);
    TrackTooltip(dc.mx, dc.my, x, y, w, h, tip);

    Color fill = accentStyle
        ? (hov ? GpAccent(0.40f, 1.15f) : GpAccent(0.24f))
        : (hov ? GpCol(0.14f, 0.14f, 0.22f, 0.95f) : GpCol(0.08f, 0.08f, 0.13f, 0.92f));
    Color brd = accentStyle
        ? GpAccent(hov ? 1.00f : 0.72f)
        : (hov ? GpAccent(0.70f) : GpCol(1.f, 1.f, 1.f, 0.11f));

    FillRoundRect(dc.g, x, y, w, h, 8.0f, fill, brd, 1.0f);
    Color tc = (accentStyle || hov) ? GpCol(0.98f, 0.99f, 1.00f) : GpCol(0.84f, 0.87f, 0.95f);
    DrawTxt(dc, label, x + 6.0f, y, w - 12.0f, h, accentStyle ? dc.fSmallB : dc.fSmall, tc, StringAlignmentCenter);

    if (hov && dc.click) {
        gUiDirty = true;
        return true;
    }
    return false;
}

static void DrawSliderRow(DrawCtx& dc, int sliderId, float x, float y, float w,
                          const std::wstring& label, float& val, float minV, float maxV, const std::wstring& valStr)
{
    bool hov = InRect(dc.mx, dc.my, x, y, w, 40.0);
    if (hov && dc.click) {
        gDraggingSlider = sliderId;
    }
    if (gDraggingSlider == sliderId && gMouseDown) {
        float t = (float)std::clamp((dc.mx - (x + 8.0)) / (w - 16.0), 0.0, 1.0);
        val = minV + t * (maxV - minV);
        gUiDirty = true;
    }

    DrawTxt(dc, label, x + 8.0f, y, w - 110.0f, 20.0f, dc.fSmall, GpCol(0.75f, 0.79f, 0.88f));
    DrawTxt(dc, valStr, x + w - 108.0f, y, 100.0f, 20.0f, dc.fSmallB, GpAccent(0.98f, 1.15f), StringAlignmentFar);

    float tx = x + 8.0f, ty = y + 25.0f, tw = w - 16.0f, th = 6.0f;
    float frac = std::clamp((val - minV) / (maxV - minV), 0.0f, 1.0f);
    FillRoundRect(dc.g, tx, ty, tw, th, 3.0f, GpCol(0.11f, 0.11f, 0.17f, 0.95f), GpCol(1.f, 1.f, 1.f, 0.08f), 1.0f);
    if (tw * frac > 2.0f) {
        FillRoundRect(dc.g, tx, ty, tw * frac, th, 3.0f, GpAccent(0.92f), Color(0), 0.0f);
    }
    float kx = tx + tw * frac - 6.0f;
    SolidBrush knob(GpCol(1.f, 1.f, 1.f, (hov || gDraggingSlider == sliderId) ? 1.0f : 0.92f));
    dc.g->FillEllipse(&knob, kx, ty - 3.5f, 13.0f, 13.0f);
}

static void DrawCard(DrawCtx& dc, float x, float y, float w, float h, const std::wstring& title)
{
    FillRoundRect(dc.g, x, y, w, h, 14.0f, GpCol(0.062f, 0.058f, 0.105f, 0.86f), GpCol(1.f, 1.f, 1.f, 0.085f), 1.0f);
    FillRoundRect(dc.g, x + 16.0f, y + 13.0f, 3.0f, 16.0f, 1.5f, GpAccent(1.0f), Color(0), 0.0f);
    DrawTxt(dc, title, x + 26.0f, y + 10.0f, w - 38.0f, 22.0f, dc.fSec, GpCol(0.95f, 0.97f, 1.00f));
    Pen sep(GpCol(1.f, 1.f, 1.f, 0.06f), 1.0f);
    dc.g->DrawLine(&sep, x + 14.0f, y + 36.0f, x + w - 14.0f, y + 36.0f);
}

static void RenderMenuBitmap()
{
    if (!gCanvasBmp) {
        gCanvasPixels.assign((size_t)kBaseW * (size_t)kBaseH, 0);
        gCanvasBmp = new Bitmap(kBaseW, kBaseH, kBaseW * 4, PixelFormat32bppPARGB, (BYTE*)gCanvasPixels.data());
    }
    InitStars();

    Graphics g(gCanvasBmp);
    g.SetSmoothingMode(SmoothingModeHighQuality);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.Clear(Color(0, 0, 0, 0));

    // Local coordinates inside (0,0)-(kBaseW,kBaseH) mapped from screen mouse via scale
    double lmx = (gMouseX - gWinX) / (double)gUiScale;
    double lmy = (gMouseY - gWinY) / (double)gUiScale;
    if (!gMenu) { lmx = -9999.0; lmy = -9999.0; }

    gTooltipText.clear();

    FontFamily ff(L"Segoe UI");
    Font fTitle(&ff, 15.5f, FontStyleBold, UnitPixel);
    Font fSub(&ff, 11.0f, FontStyleRegular, UnitPixel);
    Font fSec(&ff, 13.0f, FontStyleBold, UnitPixel);
    Font fBody(&ff, 12.5f, FontStyleRegular, UnitPixel);
    Font fSmall(&ff, 11.5f, FontStyleRegular, UnitPixel);
    Font fSmallB(&ff, 11.5f, FontStyleBold, UnitPixel);
    Font fTiny(&ff, 9.8f, FontStyleBold, UnitPixel);

    DrawCtx dc{ &g, &ff, &fTitle, &fSub, &fSec, &fBody, &fSmall, &fSmallB, &fTiny, lmx, lmy, gClickEdge };

    // 1. Rounded Obsidian Frosted Glass Backdrop Clip
    GraphicsPath winClip;
    AddRoundRectPath(winClip, 1.0f, 1.0f, (float)kBaseW - 2.0f, (float)kBaseH - 2.0f, 18.0f);
    g.SetClip(&winClip);

    SolidBrush bgBr(GpCol(0.027f, 0.027f, 0.052f, gMenuAlpha));
    g.FillRectangle(&bgBr, 0, 0, kBaseW, kBaseH);

    // Subtle Accent Radial Aura Top-Left
    SolidBrush leftSideBr(GpCol(0.015f, 0.015f, 0.036f, std::min(0.96f, gMenuAlpha + 0.06f)));
    g.FillRectangle(&leftSideBr, 0.0f, 0.0f, (float)kSideW, (float)kBaseH);
    SolidBrush topBarBr(GpCol(0.035f, 0.035f, 0.068f, std::min(0.96f, gMenuAlpha + 0.05f)));
    g.FillRectangle(&topBarBr, (float)kSideW, 0.0f, (float)(kBaseW - kSideW), (float)kTopBarH);

    // 2. Animated Ambient Starfield
    float ar, ag, ab; GetAccentRGB(ar, ag, ab);
    for (int i = 0; i < 32; i++) {
        gStars[i].rx += gStars[i].vx;
        gStars[i].ry += gStars[i].vy;
        if (gStars[i].ry < kTopBarH + 8.0) gStars[i].ry = kBaseH - 12.0;
        if (gStars[i].rx < kSideW + 8.0)   gStars[i].rx = kBaseW - 12.0;
        if (gStars[i].rx > kBaseW - 12.0)  gStars[i].rx = kSideW + 8.0;
        Color sc = (i % 3 == 0) ? GpCol(ar, ag, ab, gStars[i].alpha) : GpCol(0.75f, 0.80f, 0.96f, gStars[i].alpha * 0.72f);
        SolidBrush sb(sc);
        g.FillEllipse(&sb, (float)gStars[i].rx, (float)gStars[i].ry, (float)gStars[i].sz * 1.5f, (float)gStars[i].sz * 1.5f);
    }

    // 3. Separators
    Pen divPen(GpCol(1.f, 1.f, 1.f, 0.075f), 1.0f);
    g.DrawLine(&divPen, (float)kSideW, 0.0f, (float)kSideW, (float)kBaseH);
    g.DrawLine(&divPen, 0.0f, (float)kTopBarH, (float)kBaseW, (float)kTopBarH);

    // 4. Top Bar: MARS Emblem (1:1 Loader Synced) + Brand + Tab Header + 10 Theme Swatches + Close
    DrawMarsB1Logo(&g, 35.0f, 31.0f, 44.0f);
    DrawTxt(dc, L"M A R S", 64.0f, 12.0f, 126.0f, 22.0f, &fTitle, GpCol(1.f, 1.f, 1.f));
    DrawTxt(dc, L"BLOONS TD 6", 64.0f, 35.0f, 126.0f, 16.0f, &fTiny, GpAccent(0.95f, 1.15f));

    static const wchar_t* kTabTitles[5] = {
        L"Match Economy & Pacing",
        L"Towers, Placement & Combat",
        L"Bloons, Slows & Custom Spawner",
        L"Account Currencies & Unlocks",
        L"Config Profiles & Keybinds"
    };
    DrawTxt(dc, kTabTitles[gTab], (float)kSideW + 22.0f, 11.0f, 340.0f, 24.0f, &fTitle, GpCol(0.96f, 0.98f, 1.00f));
    DrawTxt(dc, L"Unity 6 IL2CPP  |  Obsidian Build", (float)kSideW + 22.0f, 35.0f, 340.0f, 16.0f, &fSub, GpCol(0.54f, 0.58f, 0.72f));

    // Top-Right 10 Theme Swatches
    double swStartX = (double)kBaseW - 294.0;
    for (int i = 0; i < kNumThemes; i++) {
        float sx = (float)(swStartX + i * 24.0);
        float sy = 31.0f;
        bool sel = (gThemeIdx == i);
        Color sc = (i == 9) ? GpAccent(1.0f) : GpCol(kThemes[i].r, kThemes[i].g, kThemes[i].b, 1.0f);
        if (sel) {
            SolidBrush hg(GpCol(sc.GetR() / 255.f, sc.GetG() / 255.f, sc.GetB() / 255.f, 0.35f));
            g.FillEllipse(&hg, sx - 11.5f, sy - 11.5f, 23.0f, 23.0f);
            Pen rp(GpCol(1.f, 1.f, 1.f, 0.94f), 1.5f);
            g.DrawEllipse(&rp, sx - 9.0f, sy - 9.0f, 18.0f, 18.0f);
        }
        SolidBrush sb(sc);
        g.FillEllipse(&sb, sx - 6.8f, sy - 6.8f, 13.6f, 13.6f);
        TrackTooltip(lmx, lmy, sx - 10.0, sy - 11.0, 20.0, 22.0, kThemes[i].name);
        if (gClickEdge && InRect(lmx, lmy, sx - 10.0, sy - 11.0, 20.0, 22.0)) {
            gThemeIdx = i;
            SaveThemeConfig();
            ShowToast(L"Theme: " + std::wstring(kThemes[i].name));
        }
    }

    // Close [X] Button
    if (DrawActionButton(dc, (float)kBaseW - 44.0f, 17.0f, 28.0f, 28.0f, L"X", false, L"Hide Menu  (Press [" + VkToKeyName(gKeyMenu) + L"] to Reopen)")) {
        gMenu = false;
    }

    // Drag Top Header Bar
    if (gClickEdge && InRect(lmx, lmy, 0.0, 0.0, (double)kBaseW - 310.0, kTopBarH)) {
        gDraggingWin = true;
        gDragOffX = gMouseX - gWinX;
        gDragOffY = gMouseY - gWinY;
    }

    // 5. Left Sidebar Categories + Live Telemetry Card
    DrawTxt(dc, L"CATEGORIES", 22.0f, 80.0f, 150.0f, 16.0f, &fTiny, GpCol(0.45f, 0.49f, 0.63f));
    static const wchar_t* kSideTabs[5] = {
        L"Match & Eco", L"Towers & Combat", L"Bloons & Waves", L"Account Unlocks", L"Config & Keys"
    };
    for (int t = 0; t < 5; t++) {
        float ty = 104.0f + t * 42.0f;
        bool active = (gTab == t);
        bool hov = InRect(lmx, lmy, 12.0, ty, kSideW - 24.0, 36.0);
        if (active) {
            FillRoundRect(&g, 12.0f, ty, (float)kSideW - 24.0f, 36.0f, 9.0f, GpAccent(0.22f), GpAccent(0.72f), 1.0f);
            FillRoundRect(&g, 14.0f, ty + 8.0f, 3.0f, 20.0f, 1.5f, GpAccent(1.0f), Color(0), 0.0f);
            DrawTxt(dc, kSideTabs[t], 26.0f, ty, (float)kSideW - 42.0f, 36.0f, &fSmallB, GpCol(1.f, 1.f, 1.f));
        } else {
            if (hov) FillRoundRect(&g, 12.0f, ty, (float)kSideW - 24.0f, 36.0f, 9.0f, GpCol(1.f, 1.f, 1.f, 0.045f), Color(0), 0.0f);
            DrawTxt(dc, kSideTabs[t], 26.0f, ty, (float)kSideW - 42.0f, 36.0f, &fBody, hov ? GpCol(0.92f, 0.94f, 0.99f) : GpCol(0.60f, 0.64f, 0.76f));
        }
        if (hov && gClickEdge) { gTab = t; }
    }

    // Live Telemetry Box in Left Sidebar
    FillRoundRect(&g, 14.0f, 336.0f, (float)kSideW - 28.0f, 146.0f, 11.0f, GpCol(0.04f, 0.04f, 0.08f, 0.78f), GpCol(1.f, 1.f, 1.f, 0.075f), 1.0f);
    DrawTxt(dc, L"LIVE TELEMETRY", 24.0f, 344.0f, 150.0f, 16.0f, &fTiny, GpAccent(0.95f, 1.1f));
    wchar_t tBuf[96]{};
    swprintf_s(tBuf, L"State: %s", gStats.inMatch ? (gStats.isSandbox ? L"SANDBOX" : L"IN MATCH") : L"MAIN MENU");
    DrawTxt(dc, tBuf, 24.0f, 364.0f, 156.0f, 18.0f, &fSmallB, gStats.inMatch ? GpCol(0.28f, 0.92f, 0.62f) : GpCol(0.68f, 0.72f, 0.82f));
    if (gStats.inMatch) {
        swprintf_s(tBuf, L"Cash: $%.0f", gStats.cash);
        DrawTxt(dc, tBuf, 24.0f, 384.0f, 156.0f, 18.0f, &fSmall, GpCol(0.95f, 0.84f, 0.35f));
        swprintf_s(tBuf, L"Lives: %.0f (+%.0f)", gStats.health, gStats.shield);
        DrawTxt(dc, tBuf, 24.0f, 403.0f, 156.0f, 18.0f, &fSmall, GpCol(0.95f, 0.45f, 0.55f));
        swprintf_s(tBuf, L"Round: %d  |  Towers: %d", gStats.round, gStats.towerCount);
        DrawTxt(dc, tBuf, 24.0f, 422.0f, 156.0f, 18.0f, &fSmall, GpCol(0.80f, 0.84f, 0.94f));
        swprintf_s(tBuf, L"Bloons Active: %d", gStats.activeBloons);
        DrawTxt(dc, tBuf, 24.0f, 441.0f, 156.0f, 18.0f, &fSmall, GpCol(0.70f, 0.75f, 0.86f));
    } else {
        swprintf_s(tBuf, L"Monkey $: %.0f", gStats.monkeyMoney);
        DrawTxt(dc, tBuf, 24.0f, 386.0f, 156.0f, 18.0f, &fSmall, GpCol(0.95f, 0.84f, 0.35f));
        swprintf_s(tBuf, L"Trophies: %.0f", gStats.trophies);
        DrawTxt(dc, tBuf, 24.0f, 406.0f, 156.0f, 18.0f, &fSmall, GpCol(0.80f, 0.85f, 0.95f));
        swprintf_s(tBuf, L"Knowledge Pts: %.0f", gStats.knowledgePts);
        DrawTxt(dc, tBuf, 24.0f, 426.0f, 156.0f, 18.0f, &fSmall, GpCol(0.55f, 0.86f, 0.98f));
        DrawTxt(dc, L"Enter a map for match ops", 24.0f, 448.0f, 156.0f, 18.0f, &fTiny, GpCol(0.52f, 0.56f, 0.68f));
    }

    // Bottom Hotkey Summary Card
    FillRoundRect(&g, 14.0f, (float)kBaseH - 86.0f, (float)kSideW - 28.0f, 72.0f, 10.0f, GpCol(0.03f, 0.03f, 0.065f, 0.70f), GpCol(1.f, 1.f, 1.f, 0.065f), 1.0f);
    DrawTxt(dc, L"[" + VkToKeyName(gKeyMenu) + L"] Menu  |  [" + VkToKeyName(gKeySpeedToggle) + L"] FastFwd", 24.0f, (float)kBaseH - 78.0f, 156.0f, 18.0f, &fSmall, GpCol(0.64f, 0.68f, 0.80f));
    DrawTxt(dc, L"[" + VkToKeyName(gKeyPopBloons) + L"] Pop  |  [" + VkToKeyName(gKeyAbilities) + L"] Abil  |  [" + VkToKeyName(gKeyAddCash) + L"] $", 24.0f, (float)kBaseH - 59.0f, 156.0f, 18.0f, &fSmallB, GpAccent(0.95f, 1.1f));
    DrawTxt(dc, L"[" + VkToKeyName(gKeyUnload) + L"] Clean Unload DLL", 24.0f, (float)kBaseH - 40.0f, 156.0f, 18.0f, &fSmall, GpCol(0.64f, 0.68f, 0.80f));

    // 6. Content Area Two-Card Grid
    float cX = (float)kSideW + 18.0f;
    float cY = (float)kTopBarH + 16.0f;
    float cW = (float)kBaseW - cX - 18.0f;
    float cH = (float)kBaseH - cY - 18.0f;
    float cardW = (cW - 14.0f) * 0.5f;
    float card1X = cX;
    float card2X = cX + cardW + 14.0f;

    if (gTab == 0) {
        // ---- TAB 0: Match Economy & Pacing ----
        DrawCard(dc, card1X, cY, cardW, cH, L"Cash & Survival");
        float y = cY + 46.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Infinite Cash Lock", gInfCash,
            L"Continuously keeps in-match cash at or above your Target Cash floor"); y += 34.0f;
        swprintf_s(tBuf, L"$%.0f", gTargetCash);
        DrawSliderRow(dc, 1, card1X + 12.0f, y, cardW - 24.0f, L"Cash Floor Target", gTargetCash, 10000.0f, 10000000.0f, tBuf); y += 46.0f;

        float bw = (cardW - 36.0f) / 3.0f;
        if (DrawActionButton(dc, card1X + 12.0f, y, bw, 30.0f, L"+$10K", false, L"Inject $10,000 Cash immediately"))
            EnqueueAction(ACT_ADD_CASH, 0, 10000.0);
        if (DrawActionButton(dc, card1X + 18.0f + bw, y, bw, 30.0f, L"+$100K", true, L"Inject $100,000 Cash immediately"))
            EnqueueAction(ACT_ADD_CASH, 0, 100000.0);
        if (DrawActionButton(dc, card1X + 24.0f + bw * 2.0f, y, bw, 30.0f, L"+$1M", false, L"Inject $1,000,000 Cash immediately"))
            EnqueueAction(ACT_ADD_CASH, 0, 1000000.0);
        y += 44.0f;

        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"God Mode (Zero Damage Taken)", gGodMode,
            L"Hooks Simulation.TakeDamage so leaked Bloons never reduce Lives"); y += 34.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Force Auto-Start Rounds", gAutoStart,
            L"Keeps Auto-Start enabled continuously across rounds"); y += 42.0f;

        if (DrawActionButton(dc, card1X + 12.0f, y, cardW - 24.0f, 34.0f, L"Set 99,999 Lives & 99,999 Shield", true,
            L"Sets Lives and Mana Shield directly on the active simulation"))
            EnqueueAction(ACT_SET_LIVES_99K);
        y += 46.0f;
        DrawTxt(dc, L"Hotkey [" + VkToKeyName(gKeyAddCash) + L"] adds +$100K anywhere", card1X + 14.0f, y, cardW - 28.0f, 20.0f, &fSmall, GpCol(0.55f, 0.59f, 0.72f));

        // Right Card: Pacing & Rounds
        DrawCard(dc, card2X, cY, cardW, cH, L"Speed, Rounds & Match Modes");
        float y2 = cY + 46.0f;
        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f,
            L"Custom Fast-Forward [" + VkToKeyName(gKeySpeedToggle) + L"]", gSpeedEnabled,
            L"Overrides BTD6 default 3.0x Fast-Forward up to 25x (Toggle: [" + VkToKeyName(gKeySpeedToggle) + L"])"); y2 += 34.0f;
        swprintf_s(tBuf, L"%.1fx", gSpeedMult);
        DrawSliderRow(dc, 2, card2X + 12.0f, y2, cardW - 24.0f, L"Simulation Speed Multiplier", gSpeedMult, 1.0f, 25.0f, tBuf); y2 += 42.0f;

        DrawTxt(dc, L"Wave & Round Jump", card2X + 16.0f, y2, cardW - 32.0f, 18.0f, &fSmallB, GpCol(0.84f, 0.87f, 0.96f)); y2 += 24.0f;
        float rbw = (cardW - 42.0f) / 4.0f;
        if (DrawActionButton(dc, card2X + 12.0f, y2, rbw, 30.0f, L"-1")) EnqueueAction(ACT_DELTA_ROUND, -1);
        if (DrawActionButton(dc, card2X + 18.0f + rbw, y2, rbw, 30.0f, L"+1")) EnqueueAction(ACT_DELTA_ROUND, 1);
        if (DrawActionButton(dc, card2X + 24.0f + rbw * 2.f, y2, rbw, 30.0f, L"+10", true)) EnqueueAction(ACT_DELTA_ROUND, 10);
        if (DrawActionButton(dc, card2X + 30.0f + rbw * 3.f, y2, rbw, 30.0f, L"R100")) EnqueueAction(ACT_SET_ROUND, 100);
        y2 += 36.0f;

        float halfW = (cardW - 30.0f) * 0.5f;
        if (DrawActionButton(dc, card2X + 12.0f, y2, halfW, 32.0f, L"Jump to R140", false, L"Jump directly to Round 140"))
            EnqueueAction(ACT_SET_ROUND, 140);
        if (DrawActionButton(dc, card2X + 18.0f + halfW, y2, halfW, 32.0f, L"Send Next Round", false, L"Starts the next wave immediately"))
            EnqueueAction(ACT_START_ROUND);
        y2 += 40.0f;

        if (DrawActionButton(dc, card2X + 12.0f, y2, cardW - 24.0f, 34.0f,
            gStats.isSandbox ? L"Sandbox Mode: ACTIVE (Click to Disable)" : L"Enable Sandbox Mode in Current Match", false,
            L"Calls UnityToSimulation.SetSandbox to toggle sandbox features"))
            EnqueueAction(ACT_TOGGLE_SANDBOX);
        y2 += 40.0f;

        if (DrawActionButton(dc, card2X + 12.0f, y2, cardW - 24.0f, 36.0f, L"Instant Win Current Match", true,
            L"Triggers UnityToSimulation.Win() immediately"))
            EnqueueAction(ACT_WIN_MATCH);
        y2 += 42.0f;

        std::wstring spBindLbl = (gRebindingIdx == 3)
            ? L"Press any key for Fast-Forward... (ESC cancels)"
            : (L"Hotkey [" + VkToKeyName(gKeySpeedToggle) + L"] Fast-Fwd (Default: 3x) — Click Rebind");
        if (DrawActionButton(dc, card2X + 12.0f, y2, cardW - 24.0f, 26.0f, spBindLbl, gRebindingIdx == 3,
            L"Click to rebind the Custom Fast-Forward toggle hotkey right here")) {
            gRebindingIdx = (gRebindingIdx == 3) ? -1 : 3;
        }
    }
    else if (gTab == 1) {
        // ---- TAB 1: Towers & Combat ----
        DrawCard(dc, card1X, cY, cardW, cH, L"Placement, Cost & Abilities");
        float y = cY + 46.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Instant Ability Cooldowns", gInstantCooldowns,
            L"Zeroes all tower/hero ability cooldowns continuously"); y += 34.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Free Tower Placement ($0)", gFreeTowers,
            L"All monkeys and heroes cost $0 to place"); y += 34.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Free Upgrades & Path Bypass", gFreeUpgrades,
            L"All path & paragon upgrades cost $0 and ignore cost checks"); y += 34.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Place Anywhere (All Terrain)", gPlaceAnywhere,
            L"Hooks Map.CanPlace — place on water, land, obstacles, or stacked"); y += 44.0f;

        if (DrawActionButton(dc, card1X + 12.0f, y, cardW - 24.0f, 34.0f, L"Activate All Abilities Now", true,
            L"Resets cooldowns & fires every placed tower ability immediately"))
            EnqueueAction(ACT_ACTIVATE_ABILITIES);
        y += 42.0f;
        if (DrawActionButton(dc, card1X + 12.0f, y, cardW - 24.0f, 32.0f, L"Reset All Cooldowns Once", false,
            L"Clears current cooldown timers on all abilities"))
            EnqueueAction(ACT_RESET_COOLDOWNS);
        y += 42.0f;
        if (DrawActionButton(dc, card1X + 12.0f, y, cardW - 24.0f, 32.0f, L"Sell All Placed Towers", false,
            L"Sells every tower owned on the map"))
            EnqueueAction(ACT_SELL_ALL_TOWERS);

        // Right Card: Weapon & Attack Overdrive
        DrawCard(dc, card2X, cY, cardW, cH, L"Weapon Overdrive & Buffs");
        float y2 = cY + 46.0f;
        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"Rapid Fire (Hyper Attack Speed)", gRapidFire,
            L"Divides Weapon cooldown rate by multiplier across all towers"); y2 += 34.0f;
        swprintf_s(tBuf, L"%.1fx", gFireRateMult);
        DrawSliderRow(dc, 3, card2X + 12.0f, y2, cardW - 24.0f, L"Fire Rate Multiplier", gFireRateMult, 1.0f, 15.0f, tBuf); y2 += 46.0f;

        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"Damage Multiplier", gDmgBoost,
            L"Multiplies projectile & attack damage dealt to all Bloons"); y2 += 34.0f;
        swprintf_s(tBuf, L"%.1fx", gDmgMult);
        DrawSliderRow(dc, 4, card2X + 12.0f, y2, cardW - 24.0f, L"Damage Scale", gDmgMult, 1.0f, 50.0f, tBuf); y2 += 46.0f;

        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"One-Shot Instant Kill (999K Dmg)", gOneShot,
            L"Every hit deals massive damage destroying MOABs/BADs instantly"); y2 += 34.0f;
        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"Full-Map Infinite Range + Ignore Walls", gInfRange,
            L"Extends tower range across the whole map and shoots through blockers"); y2 += 34.0f;
        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"Pop All Types + Universal Camo", gPopAllTypes,
            L"Every tower sees Camo & ignores Lead/Black/White/Purple/Frozen immunities");
    }
    else if (gTab == 2) {
        // ---- TAB 2: Bloons & Waves ----
        DrawCard(dc, card1X, cY, cardW, cH, L"Bloon Control & Cash Echo");
        float y = cY + 46.0f;
        if (DrawActionButton(dc, card1X + 12.0f, y, cardW - 24.0f, 36.0f,
            L"Pop / Destroy All Bloons  [" + VkToKeyName(gKeyPopBloons) + L"]", true,
            L"Immediately clears all active Bloons and MOAB-class bloons"))
            EnqueueAction(ACT_DESTROY_BLOONS);
        y += 46.0f;

        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Freeze All Bloons (0% Speed)", gFreezeBloons,
            L"Halts all Bloon movement along every track"); y += 34.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Slow All Bloons", gSlowBloons,
            L"Reduces all Bloon speeds by percentage below"); y += 34.0f;
        swprintf_s(tBuf, L"%d%% Slow", (int)lroundf(gSlowPct * 100.0f));
        DrawSliderRow(dc, 5, card1X + 12.0f, y, cardW - 24.0f, L"Slow Intensity", gSlowPct, 0.10f, 0.95f, tBuf); y += 46.0f;

        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Strip Camo, Regrow & Fortified", gStripTraits,
            L"Clears Camo/Regrow/Fortified & properties on incoming Bloons (restorable)"); y += 36.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Cash Earned Multiplier", gCashMultEnabled,
            L"Multiplies cash gained from pops, farms, and end-of-round bonuses"); y += 34.0f;
        swprintf_s(tBuf, L"%.1fx", gCashMult);
        DrawSliderRow(dc, 6, card1X + 12.0f, y, cardW - 24.0f, L"Cash Multiplier", gCashMult, 1.0f, 20.0f, tBuf);

        // Right Card: Any-Mode Bloon Spawner
        DrawCard(dc, card2X, cY, cardW, cH, L"Test Bloon Spawner (Any Mode)");
        float y2 = cY + 46.0f;
        float fCnt = (float)gSpawnCount;
        swprintf_s(tBuf, L"%d Bloons", gSpawnCount);
        DrawSliderRow(dc, 7, card2X + 12.0f, y2, cardW - 24.0f, L"Spawn Batch Count", fCnt, 1.0f, 25.0f, tBuf);
        gSpawnCount = std::clamp((int)lroundf(fCnt), 1, 25);
        y2 += 50.0f;

        struct SpawnOpt { const wchar_t* label; const char* id; bool accent; };
        static const SpawnOpt kSpawns[8] = {
            { L"Red",             "Red",              false },
            { L"Camo Regrow Purp","PurpleRegrowCamo", false },
            { L"Ceramic",         "Ceramic",          false },
            { L"Fort. Ceramic",   "CeramicFortified", false },
            { L"MOAB",            "Moab",             true  },
            { L"BFB",             "Bfb",              true  },
            { L"ZOMG",            "Zomg",             true  },
            { L"BAD (Boss/Test)", "Bad",              true  },
        };
        float halfW = (cardW - 32.0f) * 0.5f;
        for (int i = 0; i < 8; i++) {
            int col = i % 2, row = i / 2;
            float bx = card2X + 12.0f + col * (halfW + 8.0f);
            float by = y2 + row * 42.0f;
            if (DrawActionButton(dc, bx, by, halfW, 34.0f, kSpawns[i].label, kSpawns[i].accent,
                L"Spawns " + std::wstring(kSpawns[i].label) + L" directly on track via Simulation.SpawnBloons")) {
                EnqueueAction(ACT_SPAWN_BLOON, gSpawnCount, 0.0, kSpawns[i].id);
            }
        }
        float by2 = y2 + 4 * 42.0f + 8.0f;
        if (DrawActionButton(dc, card2X + 12.0f, by2, halfW, 34.0f, L"DDT (Camo Lead)", true))
            EnqueueAction(ACT_SPAWN_BLOON, gSpawnCount, 0.0, "DdtCamo");
        if (DrawActionButton(dc, card2X + 20.0f + halfW, by2, halfW, 34.0f, L"Fortified BAD", true))
            EnqueueAction(ACT_SPAWN_BLOON, gSpawnCount, 0.0, "BadFortified");
    }
    else if (gTab == 3) {
        // ---- TAB 3: Account Unlocks & Currencies ----
        DrawCard(dc, card1X, cY, cardW, cH, L"Currencies & XP Boosters");
        float y = cY + 46.0f;
        DrawTxt(dc, L"Safe Local Save Modifiers (Best for Offline/Solo Profiles)", card1X + 14.0f, y, cardW - 28.0f, 18.0f, &fSmall, GpCol(0.95f, 0.78f, 0.34f)); y += 26.0f;

        float halfW = (cardW - 32.0f) * 0.5f;
        if (DrawActionButton(dc, card1X + 12.0f, y, halfW, 34.0f, L"+10,000 Monkey Money"))
            EnqueueAction(ACT_ADD_MONKEY_MONEY, 10000);
        if (DrawActionButton(dc, card1X + 20.0f + halfW, y, halfW, 34.0f, L"+100,000 Monkey $", true))
            EnqueueAction(ACT_ADD_MONKEY_MONEY, 100000);
        y += 42.0f;

        if (DrawActionButton(dc, card1X + 12.0f, y, halfW, 34.0f, L"+250 Trophies"))
            EnqueueAction(ACT_ADD_TROPHIES, 250);
        if (DrawActionButton(dc, card1X + 20.0f + halfW, y, halfW, 34.0f, L"+2,500 Trophies", true))
            EnqueueAction(ACT_ADD_TROPHIES, 2500);
        y += 42.0f;

        if (DrawActionButton(dc, card1X + 12.0f, y, halfW, 34.0f, L"+15 Knowledge Pts"))
            EnqueueAction(ACT_ADD_KNOWLEDGE, 15);
        if (DrawActionButton(dc, card1X + 20.0f + halfW, y, halfW, 34.0f, L"+50 Knowledge Pts", true))
            EnqueueAction(ACT_ADD_KNOWLEDGE, 50);
        y += 42.0f;

        if (DrawActionButton(dc, card1X + 12.0f, y, halfW, 34.0f, L"+500K Player XP"))
            EnqueueAction(ACT_ADD_PLAYER_XP, 500000);
        if (DrawActionButton(dc, card1X + 20.0f + halfW, y, halfW, 34.0f, L"+500K All Tower XP"))
            EnqueueAction(ACT_ADD_ALL_TOWER_XP, 500000);
        y += 50.0f;

        if (DrawActionButton(dc, card1X + 12.0f, y, cardW - 24.0f, 36.0f, L"Save Profile to Disk Now", false,
            L"Forces Btd6Player.SaveNow() to persist currency & unlock changes"))
            EnqueueAction(ACT_SAVE_PROFILE);

        // Right Card: Unlocks
        DrawCard(dc, card2X, cY, cardW, cH, L"One-Click Progression Unlocks");
        float y2 = cY + 46.0f;
        if (DrawActionButton(dc, card2X + 12.0f, y2, cardW - 24.0f, 38.0f, L"Unlock All Monkeys & Heroes", false,
            L"Unlocks every tower and hero in GameModel.towerSet & heroSet"))
            EnqueueAction(ACT_UNLOCK_TOWERS_HEROES);
        y2 += 48.0f;
        if (DrawActionButton(dc, card2X + 12.0f, y2, cardW - 24.0f, 38.0f, L"Unlock All Tower Upgrades & Paragons", false,
            L"Acquires all upgrades & paragon paths across every tower"))
            EnqueueAction(ACT_UNLOCK_UPGRADES);
        y2 += 48.0f;
        if (DrawActionButton(dc, card2X + 12.0f, y2, cardW - 24.0f, 38.0f, L"Unlock All Monkey Knowledge Nodes", false,
            L"Acquires every Monkey Knowledge tree node"))
            EnqueueAction(ACT_UNLOCK_KNOWLEDGE);
        y2 += 48.0f;
        if (DrawActionButton(dc, card2X + 12.0f, y2, cardW - 24.0f, 38.0f, L"Unlock All Maps & Game Modes", false,
            L"Unlocks Beginner through Expert maps & enables UnlockAllModes"))
            EnqueueAction(ACT_UNLOCK_MAPS);
        y2 += 56.0f;

        if (DrawActionButton(dc, card2X + 12.0f, y2, cardW - 24.0f, 46.0f, L"UNLOCK EVERYTHING (ALL-IN-ONE)", true,
            L"Unlocks all Towers, Heroes, Upgrades, Knowledge, Maps, Modes & saves"))
            EnqueueAction(ACT_UNLOCK_ALL);
    }
    else if (gTab == 4) {
        // ---- TAB 4: Config Profiles & Keybinds ----
        DrawCard(dc, card1X, cY, cardW, cH, L"5-Slot Profile Manager");
        float y = cY + 46.0f;
        for (int s = 0; s < 5; s++) {
            float sy = y + s * 36.0f;
            bool sel = (gSelectedCfgSlot == s);
            bool ex  = ConfigSlotExists(s);
            bool hov = InRect(lmx, lmy, card1X + 12.0f, sy, cardW - 24.0f, 31.0f);
            FillRoundRect(&g, card1X + 12.0f, sy, cardW - 24.0f, 31.0f, 7.0f,
                sel ? GpAccent(0.22f) : (hov ? GpCol(1.f, 1.f, 1.f, 0.05f) : GpCol(0.05f, 0.05f, 0.09f, 0.85f)),
                sel ? GpAccent(0.85f) : GpCol(1.f, 1.f, 1.f, 0.08f), 1.0f);
            DrawTxt(dc, kConfigSlotNames[s], card1X + 22.0f, sy, cardW - 92.0f, 31.0f, sel ? &fSmallB : &fBody, sel ? GpCol(1.f, 1.f, 1.f) : GpCol(0.78f, 0.82f, 0.91f));
            DrawTxt(dc, ex ? L"SAVED" : L"EMPTY", card1X + cardW - 70.0f, sy, 48.0f, 31.0f, &fTiny, ex ? GpAccent(0.95f) : GpCol(0.45f, 0.48f, 0.58f), StringAlignmentFar);
            if (hov && gClickEdge) gSelectedCfgSlot = s;
        }
        float yB = y + 5 * 36.0f + 10.0f;
        float halfW = (cardW - 32.0f) * 0.5f;
        if (DrawActionButton(dc, card1X + 12.0f, yB, halfW, 34.0f, L"Save Slot", true)) SaveConfigSlot(gSelectedCfgSlot);
        if (DrawActionButton(dc, card1X + 20.0f + halfW, yB, halfW, 34.0f, L"Load Slot", false)) LoadConfigSlot(gSelectedCfgSlot);
        yB += 44.0f;

        bool autoOn = (gStartupCfgSlot == gSelectedCfgSlot);
        if (DrawToggleRow(dc, card1X + 12.0f, yB, cardW - 24.0f, L"Auto-Load Selected Slot on Inject", autoOn)) {
            gStartupCfgSlot = autoOn ? gSelectedCfgSlot : -1;
            SaveStartupPref();
            gCfgStatus = (gStartupCfgSlot >= 0) ? (L"Auto-Load set to Slot " + std::to_wstring(gStartupCfgSlot + 1)) : L"Startup Auto-Load cleared";
        }
        DrawTxt(dc, gCfgStatus, card1X + 14.0f, yB + 36.0f, cardW - 28.0f, 20.0f, &fSmall, GpAccent(0.95f, 1.15f));

        // Right Card: Keybinds & Visuals
        DrawCard(dc, card2X, cY, cardW, cH, L"Keybinds & Glass Settings");
        float y2 = cY + 46.0f;
        struct KeyBindItem { const wchar_t* label; int* keyPtr; };
        KeyBindItem binds[6] = {
            { L"Toggle MARS Menu",       &gKeyMenu },
            { L"Pop All Active Bloons",  &gKeyPopBloons },
            { L"Activate All Abilities", &gKeyAbilities },
            { L"Toggle Speed Multiplier",&gKeySpeedToggle },
            { L"Add +$100,000 Cash",     &gKeyAddCash },
            { L"Clean Unload DLL",       &gKeyUnload },
        };
        for (int b = 0; b < 6; b++) {
            float by = y2 + b * 32.0f;
            DrawTxt(dc, binds[b].label, card2X + 14.0f, by, cardW - 125.0f, 28.0f, &fSmall, GpCol(0.84f, 0.88f, 0.96f));
            bool waiting = (gRebindingIdx == b);
            std::wstring bl = waiting ? L"[ PRESS KEY ]" : (L"[" + VkToKeyName(*binds[b].keyPtr) + L"]");
            if (DrawActionButton(dc, card2X + cardW - 108.0f, by + 1.0f, 94.0f, 26.0f, bl, waiting, L"Click then press any Key or Mouse button (ESC cancels)")) {
                gRebindingIdx = waiting ? -1 : b;
            }
        }
        y2 += 6 * 32.0f + 10.0f;
        swprintf_s(tBuf, L"%d%%", (int)lroundf(gMenuAlpha * 100.0f));
        DrawSliderRow(dc, 8, card2X + 12.0f, y2, cardW - 24.0f, L"Obsidian Glass Opacity", gMenuAlpha, 0.50f, 0.98f, tBuf); y2 += 44.0f;
        swprintf_s(tBuf, L"%.0f%%", gUiScale * 100.0f);
        DrawSliderRow(dc, 9, card2X + 12.0f, y2, cardW - 24.0f, L"Menu UI Scale", gUiScale, 0.80f, 1.50f, tBuf); y2 += 48.0f;

        if (DrawActionButton(dc, card2X + 12.0f, y2, cardW - 24.0f, 34.0f, L"Safely Unload MARS_BTD6.dll", false,
            L"Restores all hooks, WndProc, DXGI & ejects DLL cleanly")) {
            gUnloadRequested = true;
        }
    }

    // Tooltip Overlay
    if (!gTooltipText.empty()) {
        RectF measure;
        g.MeasureString(gTooltipText.c_str(), -1, &fSmall, PointF(0, 0), &measure);
        float tw = std::min((float)kBaseW - 40.0f, measure.Width + 22.0f);
        float th = 26.0f;
        float tx = (float)std::clamp(lmx + 14.0, 12.0, (double)kBaseW - tw - 12.0);
        float ty = (float)std::clamp(lmy - 32.0, 10.0, (double)kBaseH - th - 10.0);
        FillRoundRect(&g, tx, ty, tw, th, 7.0f, GpCol(0.02f, 0.02f, 0.05f, 0.96f), GpAccent(0.85f), 1.0f);
        DrawTxt(dc, gTooltipText, tx + 10.0f, ty, tw - 20.0f, th, &fSmall, GpCol(0.95f, 0.97f, 1.00f));
    }

    // Toast Notification Inside Bottom-Right Footer if active
    if (GetTickCount64() < gToastUntil && !gToastText.empty()) {
        RectF tm;
        g.MeasureString(gToastText.c_str(), -1, &fSmallB, PointF(0, 0), &tm);
        float tw = std::min(460.0f, tm.Width + 28.0f);
        float tx = (float)kBaseW - tw - 20.0f;
        float ty = (float)kBaseH - 38.0f;
        FillRoundRect(&g, tx, ty, tw, 26.0f, 8.0f, GpAccent(0.28f), GpAccent(0.92f), 1.0f);
        DrawTxt(dc, gToastText, tx + 12.0f, ty, tw - 24.0f, 26.0f, &fSmallB, GpCol(1.f, 1.f, 1.f), StringAlignmentCenter);
    }

    g.ResetClip();
    // Sharp outer 1px Obsidian Glass Accent Rim
    Pen rim(GpCol(1.f, 1.f, 1.f, 0.14f), 1.2f);
    g.DrawPath(&rim, &winClip);
}

// ============================================================================
// D3D11 + D3D11On12 OVERLAY ENGINE + DXGI SWAPCHAIN & WNDPROC HOOKS
// ============================================================================
static ID3D11Device*           gD3D11Dev = nullptr;
static ID3D11DeviceContext*    gD3D11Ctx = nullptr;
static ID3D11RenderTargetView* gMainRTV  = nullptr;
static ID3D11Texture2D*        gMenuTex  = nullptr;
static ID3D11ShaderResourceView* gMenuSRV = nullptr;
static ID3D11VertexShader*     gQuadVS   = nullptr;
static ID3D11PixelShader*      gQuadPS   = nullptr;
static ID3D11Buffer*           gQuadCB   = nullptr;
static ID3D11BlendState*       gBlendPma = nullptr;
static ID3D11RasterizerState*  gRastNoCull = nullptr;
static ID3D11DepthStencilState* gDepthOff = nullptr;
static ID3D11SamplerState*     gSamplerLin = nullptr;

// Optional D3D12 Path (via D3D11On12)
static bool                    gIsD3D12 = false;
static ID3D12CommandQueue*     gD3D12Queue = nullptr;
static ID3D11On12Device*       gD3D11On12Dev = nullptr;
static std::vector<ID3D11Resource*>         gWrappedBuffers;
static std::vector<ID3D11RenderTargetView*> gD3D12RTVs;

static IDXGISwapChain* gObservedSwapChain = nullptr;
static HWND    gGameHwnd = nullptr;
static WNDPROC oWndProc  = nullptr;

using fnPresent_t       = HRESULT(WINAPI*)(IDXGISwapChain*, UINT, UINT);
using fnResizeBuffers_t = HRESULT(WINAPI*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using fnExecCmdLists_t  = void(WINAPI*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);

static fnPresent_t       oPresent       = nullptr;
static fnResizeBuffers_t oResizeBuffers = nullptr;
static fnExecCmdLists_t  oExecCmdLists  = nullptr;

struct alignas(16) QuadCBuffer {
    float x, y, w, h;
    float sw, sh, pad0, pad1;
};

static const char* kQuadVsHlsl = R"(
cbuffer CB : register(b0) { float4 rect; float4 screen; };
struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
VSOut main(uint id : SV_VertexID) {
    float2 corner = float2(id & 1, (id >> 1) & 1);
    float2 px = rect.xy + corner * rect.zw;
    float2 ndc = float2((px.x / screen.x) * 2.0f - 1.0f, 1.0f - (px.y / screen.y) * 2.0f);
    VSOut o;
    o.pos = float4(ndc, 0.0f, 1.0f);
    o.uv = corner;
    return o;
}
)";

static const char* kQuadPsHlsl = R"(
Texture2D tex0 : register(t0);
SamplerState samp0 : register(s0);
struct PSIn { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
float4 main(PSIn i) : SV_Target {
    return tex0.Sample(samp0, i.uv);
}
)";

static void ReleaseRenderTargets()
{
    if (gMainRTV) { gMainRTV->Release(); gMainRTV = nullptr; }
    for (auto* rtv : gD3D12RTVs) if (rtv) rtv->Release();
    gD3D12RTVs.clear();
    for (auto* res : gWrappedBuffers) if (res) res->Release();
    gWrappedBuffers.clear();
}

static void ReleaseD3DObjects()
{
    ReleaseRenderTargets();
    if (gMenuSRV)    { gMenuSRV->Release(); gMenuSRV = nullptr; }
    if (gMenuTex)    { gMenuTex->Release(); gMenuTex = nullptr; }
    if (gQuadCB)     { gQuadCB->Release(); gQuadCB = nullptr; }
    if (gQuadVS)     { gQuadVS->Release(); gQuadVS = nullptr; }
    if (gQuadPS)     { gQuadPS->Release(); gQuadPS = nullptr; }
    if (gBlendPma)   { gBlendPma->Release(); gBlendPma = nullptr; }
    if (gRastNoCull) { gRastNoCull->Release(); gRastNoCull = nullptr; }
    if (gDepthOff)   { gDepthOff->Release(); gDepthOff = nullptr; }
    if (gSamplerLin) { gSamplerLin->Release(); gSamplerLin = nullptr; }
    if (gD3D11On12Dev) { gD3D11On12Dev->Release(); gD3D11On12Dev = nullptr; }
    if (gD3D11Ctx)   { gD3D11Ctx->Release(); gD3D11Ctx = nullptr; }
    if (gD3D11Dev)   { gD3D11Dev->Release(); gD3D11Dev = nullptr; }
}

static bool InitD3DPipelines()
{
    if (!gD3D11Dev || gQuadVS) return (gQuadVS != nullptr);

    ID3DBlob* vsBlob = nullptr, *psBlob = nullptr;
    if (FAILED(D3DCompile(kQuadVsHlsl, strlen(kQuadVsHlsl), nullptr, nullptr, nullptr, "main", "vs_4_0", 0, 0, &vsBlob, nullptr)))
        return false;
    if (FAILED(D3DCompile(kQuadPsHlsl, strlen(kQuadPsHlsl), nullptr, nullptr, nullptr, "main", "ps_4_0", 0, 0, &psBlob, nullptr))) {
        vsBlob->Release(); return false;
    }
    gD3D11Dev->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &gQuadVS);
    gD3D11Dev->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &gQuadPS);
    vsBlob->Release(); psBlob->Release();

    D3D11_BUFFER_DESC cbd{};
    cbd.ByteWidth = sizeof(QuadCBuffer);
    cbd.Usage = D3D11_USAGE_DYNAMIC;
    cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    gD3D11Dev->CreateBuffer(&cbd, nullptr, &gQuadCB);

    D3D11_TEXTURE2D_DESC td{};
    td.Width = kBaseW; td.Height = kBaseH; td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (SUCCEEDED(gD3D11Dev->CreateTexture2D(&td, nullptr, &gMenuTex)) && gMenuTex) {
        gD3D11Dev->CreateShaderResourceView(gMenuTex, nullptr, &gMenuSRV);
    }

    // Premultiplied Alpha Blend (matches PixelFormat32bppPARGB cleanly)
    D3D11_BLEND_DESC bd{};
    bd.RenderTarget[0].BlendEnable = TRUE;
    bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    gD3D11Dev->CreateBlendState(&bd, &gBlendPma);

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = FALSE;
    gD3D11Dev->CreateRasterizerState(&rd, &gRastNoCull);

    D3D11_DEPTH_STENCIL_DESC dsd{};
    dsd.DepthEnable = FALSE;
    dsd.StencilEnable = FALSE;
    gD3D11Dev->CreateDepthStencilState(&dsd, &gDepthOff);

    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    gD3D11Dev->CreateSamplerState(&sd, &gSamplerLin);

    return gQuadVS && gQuadPS && gMenuTex && gMenuSRV;
}

static bool EnsureSwapChainReady(IDXGISwapChain* sc)
{
    DXGI_SWAP_CHAIN_DESC desc{};
    sc->GetDesc(&desc);
    gViewportW = (int)(desc.BufferDesc.Width ? desc.BufferDesc.Width : 1920);
    gViewportH = (int)(desc.BufferDesc.Height ? desc.BufferDesc.Height : 1080);

    if (!gD3D11Dev) {
        if (SUCCEEDED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&gD3D11Dev)) && gD3D11Dev) {
            gD3D11Dev->GetImmediateContext(&gD3D11Ctx);
            gIsD3D12 = false;
            MarsLog("[GFX] Attached D3D11 Device %p (%dx%d)", gD3D11Dev, gViewportW, gViewportH);
        } else {
            ID3D12Device* dev12 = nullptr;
            if (SUCCEEDED(sc->GetDevice(__uuidof(ID3D12Device), (void**)&dev12)) && dev12) {
                if (gD3D12Queue) {
                    HMODULE hd11 = GetModuleHandleW(L"d3d11.dll");
                    if (!hd11) hd11 = LoadLibraryW(L"d3d11.dll");
                    auto p11on12 = hd11 ? (PFN_D3D11ON12_CREATE_DEVICE)GetProcAddress(hd11, "D3D11On12CreateDevice") : nullptr;
                    if (p11on12) {
                        IUnknown* q[1] = { gD3D12Queue };
                        if (SUCCEEDED(p11on12(dev12, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, q, 1, 0, &gD3D11Dev, &gD3D11Ctx, nullptr)) && gD3D11Dev) {
                            gD3D11Dev->QueryInterface(__uuidof(ID3D11On12Device), (void**)&gD3D11On12Dev);
                            gIsD3D12 = (gD3D11On12Dev != nullptr);
                            MarsLog("[GFX] Attached D3D11On12 over D3D12 Device %p (%dx%d)", dev12, gViewportW, gViewportH);
                        }
                    }
                }
                dev12->Release();
            }
        }
    }

    if (!gD3D11Dev || !gD3D11Ctx || !InitD3DPipelines()) return false;

    if (!gIsD3D12) {
        if (!gMainRTV) {
            ID3D11Texture2D* bb = nullptr;
            if (SUCCEEDED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb)) && bb) {
                gD3D11Dev->CreateRenderTargetView(bb, nullptr, &gMainRTV);
                bb->Release();
            }
        }
        return gMainRTV != nullptr;
    } else {
        if (gD3D12RTVs.empty() && gD3D11On12Dev) {
            UINT cnt = desc.BufferCount ? desc.BufferCount : 2;
            gWrappedBuffers.resize(cnt, nullptr);
            gD3D12RTVs.resize(cnt, nullptr);
            D3D11_RESOURCE_FLAGS flags{};
            flags.BindFlags = D3D11_BIND_RENDER_TARGET;
            for (UINT i = 0; i < cnt; i++) {
                ID3D12Resource* bb12 = nullptr;
                if (SUCCEEDED(sc->GetBuffer(i, __uuidof(ID3D12Resource), (void**)&bb12)) && bb12) {
                    if (SUCCEEDED(gD3D11On12Dev->CreateWrappedResource(bb12, &flags, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT,
                        __uuidof(ID3D11Resource), (void**)&gWrappedBuffers[i])) && gWrappedBuffers[i]) {
                        gD3D11Dev->CreateRenderTargetView(gWrappedBuffers[i], nullptr, &gD3D12RTVs[i]);
                    }
                    bb12->Release();
                }
            }
        }
        return !gD3D12RTVs.empty();
    }
}

static void RenderOverlayOnFrame(IDXGISwapChain* sc)
{
    if (!EnsureSwapChainReady(sc)) return;

    // Input Update & Keybinds (Works even when menu is closed)
    static bool prevKeys[256]{};
    auto JustPressed = [&](int vk) -> bool {
        if (vk <= 0 || vk >= 255) return false;
        bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
        bool edge = down && !prevKeys[vk];
        prevKeys[vk] = down;
        return edge;
    };

    if (gRebindingIdx < 0) {
        if (JustPressed(gKeyMenu))        { gMenu = !gMenu; gUiDirty = true; }
        if (JustPressed(gKeyPopBloons))   EnqueueAction(ACT_DESTROY_BLOONS);
        if (JustPressed(gKeyAbilities))   EnqueueAction(ACT_ACTIVATE_ABILITIES);
        if (JustPressed(gKeySpeedToggle)) {
            gSpeedEnabled = !gSpeedEnabled;
            wchar_t spBuf[96];
            if (gSpeedEnabled) swprintf_s(spBuf, L"Custom Fast-Forward ON (%.1fx)", gSpeedMult);
            else swprintf_s(spBuf, L"Custom Fast-Forward OFF (1.0x)");
            ShowToast(spBuf);
            gUiDirty = true;
        }
        if (JustPressed(gKeyAddCash))     EnqueueAction(ACT_ADD_CASH, 0, 100000.0);
        if (JustPressed(gKeyUnload))      gUnloadRequested = true;
    }

    if (!gMenu) {
        gPrevMouseDown = false;
        gClickEdge = false;
        gDraggingWin = false;
        gDraggingSlider = -1;
        return;
    }

    // Poll mouse position inside client window cleanly
    if (gGameHwnd) {
        POINT pt{};
        GetCursorPos(&pt);
        ScreenToClient(gGameHwnd, &pt);
        gMouseX = (double)pt.x;
        gMouseY = (double)pt.y;
    }
    bool md = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    gClickEdge = md && !gPrevMouseDown;
    gMouseDown = md;
    if (!md) { gDraggingWin = false; gDraggingSlider = -1; }
    if (gDraggingWin) {
        gWinX = std::clamp(gMouseX - gDragOffX, 0.0, (double)(std::max)(100, gViewportW - 120));
        gWinY = std::clamp(gMouseY - gDragOffY, 0.0, (double)(std::max)(100, gViewportH - 80));
    }

    // Clamp window bounds cleanly
    double scaledW = kBaseW * (double)gUiScale;
    double scaledH = kBaseH * (double)gUiScale;
    gWinX = std::clamp(gWinX, 0.0, (double)(std::max)(40.0, (double)gViewportW - scaledW * 0.4));
    gWinY = std::clamp(gWinY, 0.0, (double)(std::max)(40.0, (double)gViewportH - scaledH * 0.4));

    // Re-rasterize GDI+ Menu (~30Hz max when idle/starfield, immediate on interaction)
    static ULONGLONG lastDraw = 0;
    ULONGLONG now = GetTickCount64();
    if (gUiDirty.exchange(false) || gClickEdge || gMouseDown || gThemeIdx == 9 || (now - lastDraw) >= 33) {
        RenderMenuBitmap();
        lastDraw = now;
        gD3D11Ctx->UpdateSubresource(gMenuTex, 0, nullptr, gCanvasPixels.data(), kBaseW * 4, 0);
    }
    gPrevMouseDown = md;

    // Pick RTV (DX11 or DX12 active backbuffer)
    ID3D11RenderTargetView* targetRTV = gMainRTV;
    ID3D11Resource* d3d12Res = nullptr;
    if (gIsD3D12) {
        IDXGISwapChain3* sc3 = nullptr;
        UINT idx = 0;
        if (SUCCEEDED(sc->QueryInterface(__uuidof(IDXGISwapChain3), (void**)&sc3)) && sc3) {
            idx = sc3->GetCurrentBackBufferIndex();
            sc3->Release();
        }
        if (idx < gD3D12RTVs.size() && gD3D12RTVs[idx] && gWrappedBuffers[idx]) {
            d3d12Res = gWrappedBuffers[idx];
            targetRTV = gD3D12RTVs[idx];
            gD3D11On12Dev->AcquireWrappedResources(&d3d12Res, 1);
        } else {
            return;
        }
    }

    // Save full D3D11 pipeline state so UnityPlayer DX11/DX12 UI is untouched
    ID3D11RenderTargetView* oldRTV = nullptr;
    ID3D11DepthStencilView* oldDSV = nullptr;
    gD3D11Ctx->OMGetRenderTargets(1, &oldRTV, &oldDSV);

    UINT numVPs = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    D3D11_VIEWPORT oldVPs[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
    gD3D11Ctx->RSGetViewports(&numVPs, oldVPs);
    ID3D11RasterizerState* oldRS = nullptr;
    gD3D11Ctx->RSGetState(&oldRS);

    ID3D11DepthStencilState* oldDS = nullptr;
    UINT oldStencilRef = 0;
    gD3D11Ctx->OMGetDepthStencilState(&oldDS, &oldStencilRef);
    ID3D11BlendState* oldBS = nullptr;
    FLOAT oldBF[4]{};
    UINT oldSampleMask = 0xFFFFFFFF;
    gD3D11Ctx->OMGetBlendState(&oldBS, oldBF, &oldSampleMask);

    ID3D11InputLayout* oldIL = nullptr;
    D3D11_PRIMITIVE_TOPOLOGY oldTopo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    gD3D11Ctx->IAGetInputLayout(&oldIL);
    gD3D11Ctx->IAGetPrimitiveTopology(&oldTopo);

    ID3D11VertexShader* oldVS = nullptr;
    ID3D11ClassInstance* oldVSInst[8]{};
    UINT oldVSCnt = 8;
    gD3D11Ctx->VSGetShader(&oldVS, oldVSInst, &oldVSCnt);
    ID3D11Buffer* oldVSCB = nullptr;
    gD3D11Ctx->VSGetConstantBuffers(0, 1, &oldVSCB);

    ID3D11PixelShader* oldPS = nullptr;
    ID3D11ClassInstance* oldPSInst[8]{};
    UINT oldPSCnt = 8;
    gD3D11Ctx->PSGetShader(&oldPS, oldPSInst, &oldPSCnt);
    ID3D11ShaderResourceView* oldPSSRV = nullptr;
    gD3D11Ctx->PSGetShaderResources(0, 1, &oldPSSRV);
    ID3D11SamplerState* oldPSSamp = nullptr;
    gD3D11Ctx->PSGetSamplers(0, 1, &oldPSSamp);

    // Update Constant Buffer
    D3D11_MAPPED_SUBRESOURCE msr{};
    if (SUCCEEDED(gD3D11Ctx->Map(gQuadCB, 0, D3D11_MAP_WRITE_DISCARD, 0, &msr))) {
        auto* cb = (QuadCBuffer*)msr.pData;
        cb->x = (float)gWinX; cb->y = (float)gWinY;
        cb->w = (float)scaledW; cb->h = (float)scaledH;
        cb->sw = (float)gViewportW; cb->sh = (float)gViewportH;
        gD3D11Ctx->Unmap(gQuadCB, 0);
    }

    D3D11_VIEWPORT vp{ 0.0f, 0.0f, (float)gViewportW, (float)gViewportH, 0.0f, 1.0f };
    gD3D11Ctx->RSSetViewports(1, &vp);
    gD3D11Ctx->RSSetState(gRastNoCull);
    gD3D11Ctx->OMSetRenderTargets(1, &targetRTV, nullptr);
    gD3D11Ctx->OMSetDepthStencilState(gDepthOff, 0);
    float bf[4] = { 0, 0, 0, 0 };
    gD3D11Ctx->OMSetBlendState(gBlendPma, bf, 0xFFFFFFFF);
    gD3D11Ctx->IASetInputLayout(nullptr);
    gD3D11Ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    gD3D11Ctx->VSSetShader(gQuadVS, nullptr, 0);
    gD3D11Ctx->VSSetConstantBuffers(0, 1, &gQuadCB);
    gD3D11Ctx->PSSetShader(gQuadPS, nullptr, 0);
    gD3D11Ctx->PSSetShaderResources(0, 1, &gMenuSRV);
    gD3D11Ctx->PSSetSamplers(0, 1, &gSamplerLin);
    gD3D11Ctx->Draw(4, 0);

    // Restore D3D11 state & clear bindings
    gD3D11Ctx->PSSetSamplers(0, 1, &oldPSSamp);
    gD3D11Ctx->PSSetShaderResources(0, 1, &oldPSSRV);
    gD3D11Ctx->PSSetShader(oldPS, oldPSInst, oldPSCnt);
    gD3D11Ctx->VSSetConstantBuffers(0, 1, &oldVSCB);
    gD3D11Ctx->VSSetShader(oldVS, oldVSInst, oldVSCnt);
    gD3D11Ctx->IASetPrimitiveTopology(oldTopo);
    gD3D11Ctx->IASetInputLayout(oldIL);
    gD3D11Ctx->OMSetBlendState(oldBS, oldBF, oldSampleMask);
    gD3D11Ctx->OMSetDepthStencilState(oldDS, oldStencilRef);
    gD3D11Ctx->RSSetState(oldRS);
    gD3D11Ctx->RSSetViewports(numVPs, oldVPs);
    gD3D11Ctx->OMSetRenderTargets(1, &oldRTV, oldDSV);

    if (oldPSSamp) oldPSSamp->Release();
    if (oldPSSRV) oldPSSRV->Release();
    if (oldPS) oldPS->Release();
    for (UINT i = 0; i < oldPSCnt; i++) if (oldPSInst[i]) oldPSInst[i]->Release();
    if (oldVSCB) oldVSCB->Release();
    if (oldVS) oldVS->Release();
    for (UINT i = 0; i < oldVSCnt; i++) if (oldVSInst[i]) oldVSInst[i]->Release();
    if (oldIL) oldIL->Release();
    if (oldBS) oldBS->Release();
    if (oldDS) oldDS->Release();
    if (oldRS) oldRS->Release();
    if (oldRTV) oldRTV->Release();
    if (oldDSV) oldDSV->Release();

    if (gIsD3D12 && d3d12Res) {
        gD3D11On12Dev->ReleaseWrappedResources(&d3d12Res, 1);
        gD3D11Ctx->Flush();
    }
}

static LRESULT CALLBACK hkWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (!gUnloading.load()) {
        // Keybind Capture Active
        if (gRebindingIdx >= 0) {
            int cap = -1;
            if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) cap = (int)wParam;
            else if (msg == WM_LBUTTONDOWN) cap = VK_LBUTTON;
            else if (msg == WM_RBUTTONDOWN) cap = VK_RBUTTON;
            else if (msg == WM_MBUTTONDOWN) cap = VK_MBUTTON;
            else if (msg == WM_XBUTTONDOWN) cap = (GET_XBUTTON_WPARAM(wParam) == XBUTTON1) ? VK_XBUTTON1 : VK_XBUTTON2;

            if (cap != -1) {
                if (cap != VK_ESCAPE) {
                    int* ptrs[6] = { &gKeyMenu, &gKeyPopBloons, &gKeyAbilities, &gKeySpeedToggle, &gKeyAddCash, &gKeyUnload };
                    *ptrs[gRebindingIdx] = cap;
                    ShowToast(L"Rebound Key to [" + VkToKeyName(cap) + L"]");
                }
                gRebindingIdx = -1;
                gUiDirty = true;
                return 0;
            }
        }

        // Prevent clicks inside the MARS window from falling through to place/select towers on map
        if (gMenu) {
            if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP || msg == WM_MOUSEWHEEL) {
                int mx = (int)(short)LOWORD(lParam);
                int my = (int)(short)HIWORD(lParam);
                if (msg == WM_MOUSEWHEEL) {
                    POINT pt{ mx, my };
                    ScreenToClient(hWnd, &pt);
                    mx = pt.x; my = pt.y;
                }
                if (InRect(mx, my, gWinX, gWinY, kBaseW * gUiScale, kBaseH * gUiScale)) {
                    return 0;
                }
            }
        }
    }
    return CallWindowProcW(oWndProc, hWnd, msg, wParam, lParam);
}

static void EnsureWndProcAttached(IDXGISwapChain* sc)
{
    if (gGameHwnd || !sc) return;
    DXGI_SWAP_CHAIN_DESC desc{};
    if (SUCCEEDED(sc->GetDesc(&desc)) && desc.OutputWindow && IsWindow(desc.OutputWindow)) {
        gGameHwnd = desc.OutputWindow;
        oWndProc = (WNDPROC)SetWindowLongPtrW(gGameHwnd, GWLP_WNDPROC, (LONG_PTR)hkWndProc);
        MarsLog("[HWND] Attached WndProc to %p", gGameHwnd);
    }
}

static HRESULT WINAPI hkPresent(IDXGISwapChain* sc, UINT SyncInterval, UINT Flags)
{
    gObservedSwapChain = sc;
    if (!gUnloading.load()) {
        EnsureWndProcAttached(sc);
        RenderOverlayOnFrame(sc);
    }
    return oPresent(sc, SyncInterval, Flags);
}

static HRESULT WINAPI hkResizeBuffers(IDXGISwapChain* sc, UINT BufferCount, UINT Width, UINT Height, DXGI_FORMAT NewFormat, UINT SwapChainFlags)
{
    ReleaseRenderTargets();
    return oResizeBuffers(sc, BufferCount, Width, Height, NewFormat, SwapChainFlags);
}

static void WINAPI hkExecCmdLists(ID3D12CommandQueue* q, UINT NumCommandLists, ID3D12CommandList* const* ppCommandLists)
{
    if (!gD3D12Queue && q) {
        D3D12_COMMAND_QUEUE_DESC d = q->GetDesc();
        if (d.Type == D3D12_COMMAND_LIST_TYPE_DIRECT) {
            gD3D12Queue = q;
            MarsLog("[GFX] Captured D3D12 DIRECT Queue %p", q);
        }
    }
    oExecCmdLists(q, NumCommandLists, ppCommandLists);
}

static bool InitDxgiHooks()
{
    WNDCLASSEXW wc{ sizeof(wc), CS_CLASSDC, DefWindowProcW, 0, 0, GetModuleHandleW(nullptr), nullptr, nullptr, nullptr, nullptr, L"MARS_TMP_DX", nullptr };
    RegisterClassExW(&wc);
    HWND tmpWnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr);

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 1;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = tmpWnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    IDXGISwapChain* tmpSC = nullptr;
    ID3D11Device* tmpDev = nullptr;
    ID3D11DeviceContext* tmpCtx = nullptr;
    D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &fl, 1, D3D11_SDK_VERSION, &sd, &tmpSC, &tmpDev, nullptr, &tmpCtx);

    void** scVT = nullptr;
    if (SUCCEEDED(hr) && tmpSC) {
        scVT = *(void***)tmpSC;
        tmpSC->Release();
    }
    if (tmpCtx) tmpCtx->Release();
    if (tmpDev) tmpDev->Release();
    if (tmpWnd) DestroyWindow(tmpWnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);

    if (!scVT || !scVT[8] || !scVT[13]) { MarsLog("[GFX] Failed to obtain IDXGISwapChain vtable"); return false; }

    // Optional D3D12 CommandQueue ExecuteCommandLists vtable hook (if d3d12.dll loaded in process)
    HMODULE hd12 = GetModuleHandleW(L"d3d12.dll");
    if (hd12) {
        auto pD12Create = (PFN_D3D12_CREATE_DEVICE)GetProcAddress(hd12, "D3D12CreateDevice");
        ID3D12Device* tmpD12 = nullptr;
        if (pD12Create && SUCCEEDED(pD12Create(nullptr, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), (void**)&tmpD12)) && tmpD12) {
            D3D12_COMMAND_QUEUE_DESC qd{}; qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
            ID3D12CommandQueue* tmpQ = nullptr;
            if (SUCCEEDED(tmpD12->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), (void**)&tmpQ)) && tmpQ) {
                void** qvt = *(void***)tmpQ;
                InstallVTableHook("ID3D12CommandQueue.ExecuteCommandLists", qvt, 10, (void*)hkExecCmdLists, (void**)&oExecCmdLists);
                tmpQ->Release();
            }
            tmpD12->Release();
        }
    }

    // Hook IDXGISwapChain COM vtable slots directly so Steam/Discord/NVIDIA inline hooks on dxgi!Present stay intact
    InstallVTableHook("IDXGISwapChain.Present",       scVT, 8,  (void*)hkPresent,       (void**)&oPresent);
    InstallVTableHook("IDXGISwapChain.ResizeBuffers", scVT, 13, (void*)hkResizeBuffers, (void**)&oResizeBuffers);
    return true;
}

// ============================================================================
// MAIN WORKER THREAD & CLEAN SHUTDOWN
// ============================================================================
static DWORD WINAPI MainThread(LPVOID)
{
    InitializeCriticalSection(&gLogCs);
    gLogCsInit = true;
    MarsLog("==== MARS_BTD6.dll Starting ====");

    GdiplusStartupInput gsi{};
    GdiplusStartup(&gGdippToken, &gsi, nullptr);

    LoadThemeConfig();
    AutoLoadStartupConfig();

    InitDxgiHooks();
    InitIl2CppAndGameHooks();

    MarsLog("[MARS_BTD6] Fully Operational!");

    while (!gUnloading.load() && !gUnloadRequested.load()) {
        Sleep(50);
    }

    MarsLog("[MARS_BTD6] Clean Unload Initiated...");
    gUnloading = true;
    RestoreBloonModelsIfNeeded();
    if (gR.fTmReplayMult && gIl2.field_static_set_value) {
        double one = 1.0;
        gIl2.field_static_set_value(gR.fTmReplayMult, &one);
    }

    if (gGameHwnd && oWndProc) {
        SetWindowLongPtrW(gGameHwnd, GWLP_WNDPROC, (LONG_PTR)oWndProc);
        oWndProc = nullptr;
    }

    RemoveAllHooks();
    Sleep(120); // Let any in-flight hook calls exit cleanly

    ReleaseD3DObjects();
    CleanupMarsLogoBitmaps();
    if (gCanvasBmp) { delete gCanvasBmp; gCanvasBmp = nullptr; }
    if (gGdippToken) GdiplusShutdown(gGdippToken);

    MarsLog("==== MARS_BTD6.dll Unloaded Cleanly ====");
    DeleteCriticalSection(&gLogCs);
    gLogCsInit = false;

    FreeLibraryAndExitThread(gSelfModule, 0);
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hMod, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        gSelfModule = hMod;
        DisableThreadLibraryCalls(hMod);
        HANDLE hThread = CreateThread(nullptr, 0, MainThread, nullptr, 0, nullptr);
        if (hThread) CloseHandle(hThread);
    }
    return TRUE;
}
