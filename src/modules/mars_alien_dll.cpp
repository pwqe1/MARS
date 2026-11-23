// MARS_AlienIso.dll - MARS Obsidian Frosted Glass In-Game Dashboard for Alien: Isolation (32-bit x86 DX11)
// Features:
//  - B1 Imperial Corona emblem + Obsidian Frosted Glass UI (920 x 580)
//  - 10 Theme Presets + Animated Chroma RGB Wave (Synced via %TEMP%\mars_theme.cfg)
//  - Ambient Floating Starfield + Adjustable Opacity & UI Scale + Hover Tooltips
//  - Native 32-bit x86 Inline E9 Detours + DX11 IDXGISwapChain::Present/ResizeBuffers + Game IAT Cursor Unlock
//  - GPU-Batched 2D ESP + Motion Tracker Threat HUD (Corner Boxes, Snaplines, HP Bars, Offscreen Alien Arrow)
//  - 5 Categories: Ghost & Survival, Director & ESP, Fly & Waypoints, Gear & Camera, Config & Keys
//  - 5 Config Profile Slots (%TEMP%\mars_config_slot_N_alien.cfg) + Custom Any-Key Rebinds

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
#include <dxgi.h>
#include <d3dcompiler.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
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

// ============================================================================
// LOGGING & LIFECYCLE
// ============================================================================
static HMODULE gSelfModule = nullptr;
static uintptr_t gExeBase = 0;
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
    std::wstring path = GetMarsLogDir() + L"\\mars_alien.log";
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
// SAFE MEMORY HELPERS (No C++ unwinding inside leaf SEH wrappers)
// ============================================================================
template <typename T>
static bool SafeRead(uintptr_t addr, T& out)
{
    if (addr < 0x10000u || addr > 0xFFFEFFFFu) return false;
    __try {
        out = *(const volatile T*)addr;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

template <typename T>
static bool SafeWrite(uintptr_t addr, T val)
{
    if (addr < 0x10000u || addr > 0xFFFEFFFFu) return false;
    __try {
        *(volatile T*)addr = val;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool SafeReadBytes(uintptr_t addr, void* dst, size_t sz)
{
    if (addr < 0x10000u || addr > 0xFFFEFFFFu || !dst || sz == 0) return false;
    __try {
        const volatile uint8_t* src = (const volatile uint8_t*)addr;
        uint8_t* d = (uint8_t*)dst;
        for (size_t i = 0; i < sz; i++) d[i] = src[i];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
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

static int   gThemeIdx  = 4; // Tactical Emerald (Nostromo/Sevastopol aesthetic if no mars_theme.cfg)
static float gMenuAlpha = 0.86f;
static float gUiScale   = 1.25f;

// ============================================================================
// FEATURE STATE, TELEMETRY & ACTION QUEUE
// ============================================================================
static bool  gMenu = true;
static int   gTab  = 0; // 0=Ghost&Survival, 1=Director&ESP, 2=Fly&Waypoints, 3=Gear&Camera, 4=Config&Keys

// Tab 0: Ghost & Survival
static bool  gGhostMode      = false;
static bool  gSilentSteps    = false;
static bool  gNoAlienGrabs   = false;
static bool  gGodMode        = false;
static bool  gAutoHeal       = false;
static bool  gShowThreatHud  = true;

// Tab 1: Director & ESP
static bool  gEspAlien       = true;
static bool  gEspHostile     = true;
static bool  gEspFriendly    = false;
static bool  gEspObjective   = true;
static bool  gEspObjArrow    = true;
static bool  gEspSnaplines   = false;
static bool  gEspHpBars      = true;
static bool  gEspTrackerArrow= true;
static float gEspMaxDist     = 85.0f;
static bool  gZeroMenace     = false;
static bool  gCustomMenaceOn = false;
static float gCustomMenace   = 0.0f;

// Tab 2: Fly & Waypoints
static bool  gNoclip         = false;
static float gFlySpeed       = 12.0f;
static bool  gHasWaypoint    = false;
static float gWaypoint[3]    = { 0.0f, 0.0f, 0.0f };
static float gWaypointYaw    = 0.0f;

// Tab 3: Gear & Camera
static bool  gInfAmmo        = false;
static bool  gInfTorch       = false;
static bool  gInfItems       = false;
static bool  gFreeCraft      = false;
static bool  gCustomFovOn    = false;
static float gCustomFov      = 85.0f;
static bool  gNoCamShake     = false;

// Tab 4: Config & Keybinds
static int   gKeyMenu        = VK_INSERT;
static int   gKeyGhost       = VK_F1;
static int   gKeyNoclip      = VK_F2;
static int   gKeyRefillAll   = VK_F3;
static int   gKeyTeleportWp  = VK_F4;
static int   gKeyUnload      = VK_END;

static int   gSelectedCfgSlot = 0;
static int   gStartupCfgSlot  = -1;
static int   gRebindingIdx    = -1;
static std::wstring gCfgStatus = L"Select a profile slot to Save or Load";
static const wchar_t* kConfigSlotNames[5] = {
    L"Slot 1 — Ghost Stealth",
    L"Slot 2 — Explorer / Fly",
    L"Slot 3 — Combat / Ammo",
    L"Slot 4 — Visuals Only",
    L"Slot 5 — Custom"
};

enum ActionKind {
    ACT_NONE = 0,
    ACT_FULL_HEAL,
    ACT_REFILL_GEAR,
    ACT_SAVE_WP,
    ACT_LOAD_WP,
    ACT_BLINK_FWD,
    ACT_NUDGE_UP,
    ACT_RESET_MENACE_ONCE,
};

struct PendingAction {
    ActionKind kind;
};

static std::mutex gActionMtx;
static std::vector<PendingAction> gActionQueue;

static void EnqueueAction(ActionKind kind)
{
    std::lock_guard<std::mutex> lk(gActionMtx);
    gActionQueue.push_back({ kind });
}

// Runtime Engine Tracking
static std::atomic<uintptr_t> gAlienCharPtr{ 0 };
static std::atomic<uintptr_t> gMenaceMgrPtr{ 0 };
static std::atomic<uintptr_t> gLastWpnPtr{ 0 };
static std::atomic<float>     gLiveMenace{ -1.0f };

// Cached Objective Snapshot (updated safely on main simulation thread)
struct ObjMarker {
    float x, y, z;
    bool  isExit;
    bool  isActive;
    char  label[128];
};
struct ObjectiveSnapshot {
    char primaryTitle[128];
    char nearestLabel[128];
    std::vector<ObjMarker> markers;
};
static std::mutex gObjMtx;
static ObjectiveSnapshot gObjSnap{};

// State transition trackers for clean restore when toggled OFF
static bool  gGhostApplied    = false;
static bool  gSilentApplied   = false;
static bool  gNoclipApplied   = false;
static bool  gFlyPosInit      = false;
static float gFlyPos[3]       = { 0.0f, 0.0f, 0.0f };
static bool  gRestoringNoclip = false;
static thread_local int gInCraftDepth = 0;

struct LiveTelemetry {
    bool      inGame;
    uint16_t  hp;
    uint16_t  maxHp;
    float     px, py, pz;
    float     yaw;
    float     fovDeg;
    float     torchBat;
    int       clipAmmo;
    int       clipMax;
    int       npcCount;
    float     alienDist;
    bool      alienTracked;
    float     menaceVal;
};
static LiveTelemetry gStats{};

// Toast Status Banner
static std::wstring gToastText = L"MARS Alien: Isolation Injected — Press [INS] to Toggle";
static ULONGLONG gToastUntil = 0;

static void ShowToast(const std::wstring& msg, DWORD ms = 3200)
{
    gToastText = msg;
    gToastUntil = GetTickCount64() + ms;
}

// ============================================================================
// OVERLAY GEOMETRY, STARS, TOOLTIPS, THEME & CONFIG FILES
// ============================================================================
static double gWinX = 90.0;
static double gWinY = 70.0;
static constexpr int    kBaseW   = 920;
static constexpr int    kBaseH   = 580;
static constexpr double kSideW   = 200.0;
static constexpr double kTopBarH = 62.0;

static int    gViewportW     = 1920;
static int    gViewportH     = 1080;
static double gMouseX        = 400.0;
static double gMouseY        = 300.0;
static bool   gMouseDown     = false;
static bool   gPrevMouseDown = false;
static bool   gClickEdge     = false;
static bool   gDraggingWin   = false;
static double gDragOffX      = 0.0;
static double gDragOffY      = 0.0;
static int    gDraggingSlider = -1;
static std::atomic<bool> gUiDirty{ true };
static std::wstring gTooltipText;

struct StarParticle { double rx, ry, vx, vy, sz; float alpha; };
static StarParticle gStars[32];
static bool gStarsInit = false;

static void InitStars()
{
    if (gStarsInit) return;
    unsigned int seed = 0xA11E4279u;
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
    return GetTempDirStr() + L"mars_config_slot_" + std::to_wstring(slot + 1) + L"_alien.cfg";
}

static void SaveStartupPref()
{
    std::wstring path = GetTempDirStr() + L"mars_config_startup_alien.cfg";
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
    fprintf(f, "ghost=%d\n",         gGhostMode ? 1 : 0);
    fprintf(f, "silent=%d\n",        gSilentSteps ? 1 : 0);
    fprintf(f, "nograb=%d\n",        gNoAlienGrabs ? 1 : 0);
    fprintf(f, "god=%d\n",           gGodMode ? 1 : 0);
    fprintf(f, "autoheal=%d\n",      gAutoHeal ? 1 : 0);
    fprintf(f, "threathud=%d\n",     gShowThreatHud ? 1 : 0);
    fprintf(f, "espalien=%d\n",      gEspAlien ? 1 : 0);
    fprintf(f, "esphostile=%d\n",    gEspHostile ? 1 : 0);
    fprintf(f, "espfriendly=%d\n",   gEspFriendly ? 1 : 0);
    fprintf(f, "espobj=%d\n",        gEspObjective ? 1 : 0);
    fprintf(f, "espobjarrow=%d\n",   gEspObjArrow ? 1 : 0);
    fprintf(f, "espsnap=%d\n",       gEspSnaplines ? 1 : 0);
    fprintf(f, "esphp=%d\n",         gEspHpBars ? 1 : 0);
    fprintf(f, "esparrow=%d\n",      gEspTrackerArrow ? 1 : 0);
    fprintf(f, "espdist=%.1f\n",     gEspMaxDist);
    fprintf(f, "zeromenace=%d\n",    gZeroMenace ? 1 : 0);
    fprintf(f, "custmenaceon=%d\n",  gCustomMenaceOn ? 1 : 0);
    fprintf(f, "custmenace=%.3f\n",  gCustomMenace);
    fprintf(f, "flyspd=%.1f\n",      gFlySpeed);
    fprintf(f, "infammo=%d\n",       gInfAmmo ? 1 : 0);
    fprintf(f, "inftorch=%d\n",      gInfTorch ? 1 : 0);
    fprintf(f, "infitems=%d\n",      gInfItems ? 1 : 0);
    fprintf(f, "freecraft=%d\n",     gFreeCraft ? 1 : 0);
    fprintf(f, "fovon=%d\n",         gCustomFovOn ? 1 : 0);
    fprintf(f, "fov=%.1f\n",         gCustomFov);
    fprintf(f, "noshake=%d\n",       gNoCamShake ? 1 : 0);
    fprintf(f, "kmenu=%d\n",         gKeyMenu);
    fprintf(f, "kghost=%d\n",        gKeyGhost);
    fprintf(f, "knoclip=%d\n",       gKeyNoclip);
    fprintf(f, "krefill=%d\n",       gKeyRefillAll);
    fprintf(f, "ktp=%d\n",           gKeyTeleportWp);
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
        if      (sscanf_s(line, "theme=%d", &iv) == 1)         gThemeIdx = std::clamp(iv, 0, kNumThemes - 1);
        else if (sscanf_s(line, "alpha=%f", &fv) == 1)         gMenuAlpha = std::clamp(fv, 0.50f, 0.98f);
        else if (sscanf_s(line, "uiscale=%f", &fv) == 1)       gUiScale = std::clamp(fv, 0.80f, 1.50f);
        else if (sscanf_s(line, "ghost=%d", &iv) == 1)         gGhostMode = (iv != 0);
        else if (sscanf_s(line, "silent=%d", &iv) == 1)        gSilentSteps = (iv != 0);
        else if (sscanf_s(line, "nograb=%d", &iv) == 1)        gNoAlienGrabs = (iv != 0);
        else if (sscanf_s(line, "god=%d", &iv) == 1)           gGodMode = (iv != 0);
        else if (sscanf_s(line, "autoheal=%d", &iv) == 1)      gAutoHeal = (iv != 0);
        else if (sscanf_s(line, "threathud=%d", &iv) == 1)     gShowThreatHud = (iv != 0);
        else if (sscanf_s(line, "espalien=%d", &iv) == 1)      gEspAlien = (iv != 0);
        else if (sscanf_s(line, "esphostile=%d", &iv) == 1)    gEspHostile = (iv != 0);
        else if (sscanf_s(line, "espfriendly=%d", &iv) == 1)   gEspFriendly = (iv != 0);
        else if (sscanf_s(line, "espobj=%d", &iv) == 1)        gEspObjective = (iv != 0);
        else if (sscanf_s(line, "espobjarrow=%d", &iv) == 1)   gEspObjArrow = (iv != 0);
        else if (sscanf_s(line, "espsnap=%d", &iv) == 1)       gEspSnaplines = (iv != 0);
        else if (sscanf_s(line, "esphp=%d", &iv) == 1)         gEspHpBars = (iv != 0);
        else if (sscanf_s(line, "esparrow=%d", &iv) == 1)      gEspTrackerArrow = (iv != 0);
        else if (sscanf_s(line, "espdist=%f", &fv) == 1)       gEspMaxDist = std::clamp(fv, 15.0f, 150.0f);
        else if (sscanf_s(line, "zeromenace=%d", &iv) == 1)    gZeroMenace = (iv != 0);
        else if (sscanf_s(line, "custmenaceon=%d", &iv) == 1)  gCustomMenaceOn = (iv != 0);
        else if (sscanf_s(line, "custmenace=%f", &fv) == 1)    gCustomMenace = std::clamp(fv, 0.0f, 1.0f);
        else if (sscanf_s(line, "flyspd=%f", &fv) == 1)        gFlySpeed = std::clamp(fv, 2.0f, 45.0f);
        else if (sscanf_s(line, "infammo=%d", &iv) == 1)       gInfAmmo = (iv != 0);
        else if (sscanf_s(line, "inftorch=%d", &iv) == 1)      gInfTorch = (iv != 0);
        else if (sscanf_s(line, "infitems=%d", &iv) == 1)      gInfItems = (iv != 0);
        else if (sscanf_s(line, "freecraft=%d", &iv) == 1)     gFreeCraft = (iv != 0);
        else if (sscanf_s(line, "fovon=%d", &iv) == 1)         gCustomFovOn = (iv != 0);
        else if (sscanf_s(line, "fov=%f", &fv) == 1)           gCustomFov = std::clamp(fv, 47.0f, 105.0f);
        else if (sscanf_s(line, "noshake=%d", &iv) == 1)       gNoCamShake = (iv != 0);
        else if (sscanf_s(line, "kmenu=%d", &iv) == 1 && iv > 0)   gKeyMenu = iv;
        else if (sscanf_s(line, "kghost=%d", &iv) == 1 && iv > 0)  gKeyGhost = iv;
        else if (sscanf_s(line, "knoclip=%d", &iv) == 1 && iv > 0) gKeyNoclip = iv;
        else if (sscanf_s(line, "krefill=%d", &iv) == 1 && iv > 0) gKeyRefillAll = iv;
        else if (sscanf_s(line, "ktp=%d", &iv) == 1 && iv > 0)     gKeyTeleportWp = iv;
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
    FILE* f = _wfopen((GetTempDirStr() + L"mars_config_startup_alien.cfg").c_str(), L"r");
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
// 32-BIT X86 DETOUR, VTABLE & PE IAT HOOKING ENGINE
// ============================================================================
struct X86HookRecord {
    void*   target;
    void*   detour;
    void*   trampoline;
    uint8_t origBytes[16];
    size_t  origLen;
    bool    installed;
};

struct VTableSlotBackup {
    void** slot;
    void*  orig;
    void*  detour;
};

struct IATHookBackup {
    void** slot;
    void*  orig;
    void*  detour;
};

static std::mutex gHookMtx;
static std::vector<X86HookRecord*> gAllX86Hooks;
static std::vector<VTableSlotBackup> gVtHooks;
static std::vector<IATHookBackup> gIatHooks;
static uint8_t* gTrampPage = nullptr;
static size_t   gTrampUsed = 0;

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

static bool InstallIATHook(HMODULE mod, const char* dllName, const char* funcName, void* detour, void** origOut)
{
    if (!mod || !dllName || !funcName || !detour) return false;
    auto* dos = (IMAGE_DOS_HEADER*)mod;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto* nt = (IMAGE_NT_HEADERS32*)((uint8_t*)mod + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress || !dir.Size) return false;

    auto* imp = (IMAGE_IMPORT_DESCRIPTOR*)((uint8_t*)mod + dir.VirtualAddress);
    for (; imp->Name; imp++) {
        const char* modName = (const char*)((uint8_t*)mod + imp->Name);
        if (_stricmp(modName, dllName) != 0) continue;

        auto* origThunk = (IMAGE_THUNK_DATA32*)((uint8_t*)mod + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
        auto* iatThunk  = (IMAGE_THUNK_DATA32*)((uint8_t*)mod + imp->FirstThunk);
        for (; iatThunk->u1.Function; origThunk++, iatThunk++) {
            if (IMAGE_SNAP_BY_ORDINAL32(origThunk->u1.Ordinal)) continue;
            auto* byName = (IMAGE_IMPORT_BY_NAME*)((uint8_t*)mod + origThunk->u1.AddressOfData);
            if (strcmp((const char*)byName->Name, funcName) == 0) {
                std::lock_guard<std::mutex> lk(gHookMtx);
                void** slot = (void**)&iatThunk->u1.Function;
                DWORD oldProt = 0;
                if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProt)) return false;
                void* orig = *slot;
                if (origOut) *origOut = orig;
                InterlockedExchangePointer(slot, detour);
                VirtualProtect(slot, sizeof(void*), oldProt, &oldProt);
                gIatHooks.push_back({ slot, orig, detour });
                MarsLog("[IAT] Hooked %s!%s (%p -> %p)", dllName, funcName, orig, detour);
                return true;
            }
        }
    }
    return false;
}

static bool InstallX86Hook(const char* label, uintptr_t targetAddr,
                           const uint8_t* expectedPrefix, size_t prefixLen,
                           size_t patchLen, void* detour, void** origOut)
{
    if (!targetAddr || !detour || patchLen < 5 || patchLen > 16) return false;
    std::lock_guard<std::mutex> lk(gHookMtx);

    void* target = (void*)targetAddr;
    const uint8_t* code = (const uint8_t*)target;
    uint8_t probe[16]{};
    if (!SafeReadBytes(targetAddr, probe, patchLen)) {
        MarsLog("[X86Hook] %s unreadable target %p", label, target);
        return false;
    }
    if (expectedPrefix && prefixLen > 0 && memcmp(probe, expectedPrefix, prefixLen) != 0) {
        MarsLog("[X86Hook] %s prologue mismatch at %p (%02X %02X %02X %02X)",
            label, target, probe[0], probe[1], probe[2], probe[3]);
        return false;
    }

    if (!gTrampPage) {
        gTrampPage = (uint8_t*)VirtualAlloc(nullptr, 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (!gTrampPage) {
            MarsLog("[X86Hook] %s trampoline VirtualAlloc failed", label);
            return false;
        }
        gTrampUsed = 0;
    }
    if (gTrampUsed + 64 > 0x10000) return false;

    uint8_t* tramp = gTrampPage + gTrampUsed;
    memcpy(tramp, probe, patchLen);
    uintptr_t jmpBackFrom = (uintptr_t)(tramp + patchLen);
    uintptr_t jmpBackTo   = targetAddr + patchLen;
    tramp[patchLen] = 0xE9;
    *(int32_t*)(tramp + patchLen + 1) = (int32_t)(jmpBackTo - (jmpBackFrom + 5));
    gTrampUsed += ((patchLen + 5 + 15) & ~15u);

    auto* rec = new X86HookRecord{};
    rec->target = target;
    rec->detour = detour;
    rec->trampoline = tramp;
    rec->origLen = patchLen;
    memcpy(rec->origBytes, probe, patchLen);

    DWORD oldProt = 0;
    if (!VirtualProtect(target, patchLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
        delete rec;
        MarsLog("[X86Hook] %s VirtualProtect failed (%lu)", label, GetLastError());
        return false;
    }

    HANDLE frozen[256]{};
    int frozenCnt = SuspendOtherThreads(frozen, 256);
    uint8_t* dst = (uint8_t*)target;
    dst[0] = 0xE9;
    *(int32_t*)(dst + 1) = (int32_t)((uintptr_t)detour - (targetAddr + 5));
    for (size_t i = 5; i < patchLen; i++) dst[i] = 0x90;
    FlushInstructionCache(GetCurrentProcess(), target, patchLen);
    ResumeOtherThreads(frozen, frozenCnt);

    VirtualProtect(target, patchLen, oldProt, &oldProt);

    rec->installed = true;
    gAllX86Hooks.push_back(rec);
    if (origOut) *origOut = tramp;
    MarsLog("[X86Hook] Installed %s at %p (len=%zu, tramp=%p)", label, target, patchLen, tramp);
    return true;
}

static void RemoveAllHooks()
{
    std::lock_guard<std::mutex> lk(gHookMtx);
    for (auto it = gIatHooks.rbegin(); it != gIatHooks.rend(); ++it) {
        if (!it->slot) continue;
        DWORD oldProt = 0;
        if (VirtualProtect(it->slot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
            if (*it->slot == it->detour) InterlockedExchangePointer(it->slot, it->orig);
            VirtualProtect(it->slot, sizeof(void*), oldProt, &oldProt);
        }
    }
    gIatHooks.clear();

    for (auto it = gVtHooks.rbegin(); it != gVtHooks.rend(); ++it) {
        if (!it->slot) continue;
        DWORD oldProt = 0;
        if (VirtualProtect(it->slot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
            if (*it->slot == it->detour) InterlockedExchangePointer(it->slot, it->orig);
            VirtualProtect(it->slot, sizeof(void*), oldProt, &oldProt);
        }
    }
    gVtHooks.clear();

    for (auto it = gAllX86Hooks.rbegin(); it != gAllX86Hooks.rend(); ++it) {
        X86HookRecord* rec = *it;
        if (!rec || !rec->installed) { delete rec; continue; }
        DWORD oldProt = 0;
        if (VirtualProtect(rec->target, rec->origLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
            HANDLE frozen[256]{};
            int cnt = SuspendOtherThreads(frozen, 256);
            memcpy(rec->target, rec->origBytes, rec->origLen);
            FlushInstructionCache(GetCurrentProcess(), rec->target, rec->origLen);
            ResumeOtherThreads(frozen, cnt);
            VirtualProtect(rec->target, rec->origLen, oldProt, &oldProt);
        }
        delete rec;
    }
    gAllX86Hooks.clear();
}

// ============================================================================
// ALIEN: ISOLATION (AI.exe) RVAs, ENGINE HELPERS & HOOKS
// ImageBase = 0x00400000 -> RVA = VA - 0x00400000
// ============================================================================
namespace Offsets {
    // Global Singleton Pointers
    static constexpr uintptr_t gWorld        = 0x012F0C88; // -> CharMgr (+0x08), Alliance (+0x34), LevelMgr (+0x3C), EquipMgr (+0x44)
    static constexpr uintptr_t gCamMgr       = 0x01366A00; // -> CamList (+0x08), CamCount (+0x88)
    static constexpr uintptr_t gFovRenderA   = 0x01358130;
    static constexpr uintptr_t gFovRenderB   = 0x01358138;
    static constexpr uintptr_t gFovRenderC   = 0x0135813C;
    static constexpr uintptr_t gTextDb       = 0x01366A48; // Cathode localization string bank
    static constexpr uintptr_t ScrapStr      = 0x00E78B54; // "Scrap" slot token string

    // Hooked Method RVAs
    static constexpr uintptr_t VisMgr2       = 0x0031F3F0; // 6B: 55 8B EC 83 E4 F0
    static constexpr uintptr_t AlienAtkChk   = 0x002E3F20; // 6B: 81 EC AC 00 00 00
    static constexpr uintptr_t MenaceChk     = 0x002CEFA0; // 8B: F2 0F 10 05 ?? ?? ?? ??
    static constexpr uintptr_t StealthEval   = 0x00392960; // 6B: 56 8B F1 8B 46 10
    static constexpr uintptr_t MotionTracker = 0x004153E0; // 6B: 55 8B EC 83 E4 F0
    static constexpr uintptr_t IsTargetEnemy = 0x0037A800; // 6B: 8B 54 24 04 85 D2
    static constexpr uintptr_t WpnConsume    = 0x003A06F0; // 9B: 56 8B F1 8B 86 E0 00 00 00
    static constexpr uintptr_t InvConsume    = 0x0038DEA0; // 5B: 53 56 8B F1 57
    static constexpr uintptr_t SetTorchBat   = 0x00373C10; // 6B: F3 0F 10 44 24 04
    static constexpr uintptr_t CharDeath     = 0x0038AFD0; // 5B: 56 8B F1 8B 06
    static constexpr uintptr_t GetCamFOV     = 0x005B08C0; // 7B: F6 81 6B 03 00 00 80
    static constexpr uintptr_t CamShakeChar  = 0x0037A1A0; // 9B: 56 8B F1 8B 86 1C 03 00 00

    // Fly / Physics / Sim Hooks & Free Crafting Hooks
    static constexpr uintptr_t CharMgrTick     = 0x003CC080; // 7B: 6A FF 68 28 DE 12 01
    static constexpr uintptr_t CharUpdate      = 0x003C67B0; // 6B: 55 8B EC 83 E4 F0
    static constexpr uintptr_t CollisionStep   = 0x00292A10; // 6B: 55 8B EC 83 E4 F0
    static constexpr uintptr_t PhysToggle      = 0x00291B00; // 6B: 53 8A 5C 24 08 55
    static constexpr uintptr_t CanCraftRecipe     = 0x0039D130; // 6B: 51 A1 88 0C 6F 01
    static constexpr uintptr_t GetOwnedIng        = 0x003AAA40; // 6B: 56 8B 71 04 8B C6
    static constexpr uintptr_t AddCompToSlot      = 0x003AAAE0; // 5B: 53 56 8B D9 57
    static constexpr uintptr_t CraftBlueprint     = 0x003B3750; // 7B: 6A FF 68 48 EB 12 01
    static constexpr uintptr_t BuildPlayerCamMats = 0x00583A30; // 8B: 8B 44 24 0C 8B 54 24 04

    // Callable Engine Functions
    static constexpr uintptr_t CharPhys         = 0x00382870; // 6B: 53 8A 5C 24 08 56 | __thiscall void(void* loco, uint8_t collideOn)
    static constexpr uintptr_t CharSetPos       = 0x003C6330; // __thiscall void(void* chr, const float* pos3, float yaw, uint32_t flags)
    static constexpr uintptr_t CharMoveApplyPos = 0x003C2710; // __thiscall void(void* chr, const float* pos3, float yaw, uint8_t a3, uint8_t physOn)
    static constexpr uintptr_t GetLevelToken    = 0x0038BC20; // __thiscall uint32_t(void* levelMgr)
    static constexpr uintptr_t LocalizeString   = 0x005877A0; // __thiscall uint8_t(void* textDb, const char* key, char* outBuf, int maxLen)
}

static uintptr_t GetWorldPtr()
{
    uint32_t w = 0;
    if (!gExeBase || !SafeRead(gExeBase + Offsets::gWorld, w)) return 0;
    return (uintptr_t)w;
}

static uintptr_t GetCharMgrPtr()
{
    uintptr_t w = GetWorldPtr();
    if (!w) return 0;
    uint32_t cm = 0;
    SafeRead(w + 0x08, cm);
    return (uintptr_t)cm;
}

static uintptr_t GetEquipMgrPtr()
{
    uintptr_t w = GetWorldPtr();
    if (!w) return 0;
    uint32_t eq = 0;
    SafeRead(w + 0x44, eq);
    return (uintptr_t)eq;
}

static uintptr_t GetAllianceTablePtr()
{
    uintptr_t w = GetWorldPtr();
    if (!w) return 0;
    uint32_t tbl = 0;
    SafeRead(w + 0x34, tbl);
    return (uintptr_t)tbl;
}

static uintptr_t GetPlayerChar()
{
    uintptr_t cm = GetCharMgrPtr();
    if (!cm) return 0;
    uint32_t count = 0, arr = 0;
    if (!SafeRead(cm + 0x84, count) || count == 0 || count > 32) return 0;
    if (!SafeRead(cm + 0x80, arr) || !arr) return 0;
    uint32_t ply = 0;
    SafeRead((uintptr_t)arr, ply);
    return (uintptr_t)ply;
}

static uintptr_t GetPlayerInvMgr(uintptr_t ply)
{
    if (!ply) return 0;
    uint32_t comp31C = 0, invMgr = 0;
    if (!SafeRead(ply + 0x31C, comp31C) || !comp31C) return 0;
    SafeRead((uintptr_t)comp31C + 0x3C, invMgr);
    return (uintptr_t)invMgr;
}

static bool IsPlayerChar(uintptr_t chr)
{
    if (!chr) return false;
    if (chr == GetPlayerChar()) return true;
    uint32_t comp31C = 0;
    if (SafeRead(chr + 0x31C, comp31C) && comp31C) {
        uint8_t isPly = 0;
        if (SafeRead((uintptr_t)comp31C + 0x48, isPly) && isPly != 0) return true;
    }
    return false;
}

static uintptr_t GetActiveCameraPtr()
{
    if (!gExeBase) return 0;
    uint32_t camMgr = 0;
    if (!SafeRead(gExeBase + Offsets::gCamMgr, camMgr) || !camMgr) return 0;
    uint8_t cnt = 0;
    if (!SafeRead((uintptr_t)camMgr + 0x88, cnt) || cnt == 0 || cnt > 32) return 0;
    uintptr_t firstAny = 0, firstBit7 = 0;
    for (uint8_t i = 0; i < cnt; i++) {
        uint32_t cam = 0;
        if (!SafeRead((uintptr_t)camMgr + 0x08 + (uintptr_t)i * 4, cam) || !cam) continue;
        if (!firstAny) firstAny = (uintptr_t)cam;
        uint8_t flags = 0;
        if (SafeRead((uintptr_t)cam + 0x36B, flags)) {
            if ((flags & 0x81) == 0x81) return (uintptr_t)cam;
            if (!firstBit7 && (flags & 0x80) != 0) firstBit7 = (uintptr_t)cam;
        }
    }
    return firstBit7 ? firstBit7 : firstAny;
}

// Engine Calling Types (__thiscall)
typedef void(__thiscall* fnCharPhys)(void* loco, uint8_t collideOn);
typedef void(__thiscall* fnCharSetPos)(void* chr, const float* pos3, float yaw, uint32_t flags);
typedef void(__thiscall* fnCharMoveApplyPos)(void* chr, const float* pos3, float yaw, uint8_t a3, uint8_t physOn);
typedef void(__thiscall* fnPhysToggle)(void* physComp, uint8_t enableOn);
typedef uint32_t(__thiscall* fnGetLevelToken)(void* levelMgr);
typedef uint8_t(__thiscall* fnLocalizeString)(void* textDb, const char* key, char* outBuf, int maxLen);

// Hook Originals
typedef void(__thiscall* fnVisMgr2)(void* mgr, void* a1);
typedef uint8_t(__thiscall* fnAlienAtkChk)(void* mgr, void* outCtx, void* targetChr, float dist);
typedef uint8_t(__thiscall* fnIsTargetEnemy)(void* sub280, void* targetChr);
typedef uint8_t(__thiscall* fnMenaceChk)(void* menaceMgr);
typedef void(__thiscall* fnStealthEval)(void* st);
typedef void(__thiscall* fnMotionTracker)(void* mt, float* targetPos);
typedef void(__thiscall* fnWpnConsume)(void* wpn, int amount);
typedef uint8_t(__thiscall* fnInvConsume)(void* inv, void* itemId, int a2);
typedef void(__thiscall* fnSetTorchBat)(void* eqMgr, float val);
typedef void(__thiscall* fnCharDeath)(void* chr, int cause);
typedef float(__thiscall* fnGetCamFOV)(void* cam);
typedef void(__thiscall* fnCamShakeChar)(void* chr);
typedef void(__thiscall* fnCharMgrTick)(void* charMgr);
typedef void(__thiscall* fnCharUpdate)(void* chr, float dt);
typedef uint8_t(__thiscall* fnCollisionStep)(void* physCtrl, float* posVec4);
typedef uint8_t(__thiscall* fnCanCraftRecipe)(void* recipe);
typedef int(__thiscall* fnGetOwnedIng)(void* recipe, int slotIdx);
typedef uint8_t(__thiscall* fnAddCompToSlot)(void* bp, int slotIdx);
typedef uint8_t(__thiscall* fnCraftBlueprint)(void* bp);
typedef void*(__thiscall* fnBuildPlayerCamMats)(void* outBuf, const float* eye, const float* look, const float* up,
                                                 float zNear, float zFar, float fov1, float fov2);

static fnVisMgr2        oVisMgr2        = nullptr;
static fnAlienAtkChk    oAlienAtkChk    = nullptr;
static fnIsTargetEnemy  oIsTargetEnemy  = nullptr;
static fnMenaceChk      oMenaceChk      = nullptr;
static fnStealthEval    oStealthEval    = nullptr;
static fnMotionTracker  oMotionTracker  = nullptr;
static fnWpnConsume     oWpnConsume     = nullptr;
static fnInvConsume     oInvConsume     = nullptr;
static fnSetTorchBat    oSetTorchBat    = nullptr;
static fnCharDeath      oCharDeath      = nullptr;
static fnGetCamFOV      oGetCamFOV      = nullptr;
static fnCamShakeChar   oCamShakeChar   = nullptr;
static fnCharMgrTick    oCharMgrTick    = nullptr;
static fnCharUpdate     oCharUpdate     = nullptr;
static fnCollisionStep  oCollisionStep  = nullptr;
static fnPhysToggle     oPhysToggle     = nullptr;
static fnCharPhys       oCharPhys       = nullptr;
static fnCanCraftRecipe oCanCraftRecipe = nullptr;
static fnGetOwnedIng    oGetOwnedIng    = nullptr;
static fnAddCompToSlot      oAddCompToSlot      = nullptr;
static fnCraftBlueprint     oCraftBlueprint     = nullptr;
static fnBuildPlayerCamMats oBuildPlayerCamMats = nullptr;

// IAT cursor unlock hooks + synchronized Win32 cursor/clip restoration for Alien: Isolation
typedef BOOL(WINAPI* fnSetCursorPos)(int X, int Y);
typedef BOOL(WINAPI* fnClipCursor)(const RECT* lpRect);
typedef int(WINAPI* fnShowCursor)(BOOL bShow);
static fnSetCursorPos oSetCursorPos = nullptr;
static fnClipCursor   oClipCursor   = nullptr;
static fnShowCursor   oShowCursor   = nullptr;

static HWND    gGameHwnd = nullptr;
static WNDPROC oWndProc  = nullptr;

static constexpr UINT WM_MARS_SYNC_CURSOR = WM_APP + 0x4D;
static std::atomic<bool> gCursorSyncPending     { false };
static std::atomic<bool> gCursorBaselineChecked { false };
static std::atomic<bool> gGameWantsShowCursor   { true  };
static std::atomic<bool> gGameCursorStateKnown  { false };
static std::atomic<bool> gGameHasClipRect       { false };
static std::atomic<bool> gGameClipIsTinyLock    { false };
static std::atomic<bool> gGameClipStateKnown    { false };
static std::atomic<LONG> gGameClipL{ 0 }, gGameClipT{ 0 }, gGameClipR{ 0 }, gGameClipB{ 0 };

static bool ShouldHideGameCursor()
{
    return !gMenu && (!gGameWantsShowCursor.load() || gGameClipIsTinyLock.load());
}

static void ForceShowCursorTarget(bool visible)
{
    auto fn = oShowCursor ? oShowCursor : ShowCursor;
    int cnt = visible ? fn(TRUE) : fn(FALSE);
    if (visible) {
        // Keep exact count 0 so a single game ShowCursor(FALSE) hides the cursor cleanly.
        for (int i = 0; i < 32 && cnt < 0; ++i) cnt = fn(TRUE);
        for (int i = 0; i < 32 && cnt > 0; ++i) cnt = fn(FALSE);
        if (cnt < 0) fn(TRUE);
    } else {
        // Keep exact count -1 so a single game ShowCursor(TRUE) shows the cursor cleanly.
        for (int i = 0; i < 32 && cnt >= 0; ++i) cnt = fn(FALSE);
        for (int i = 0; i < 32 && cnt < -1; ++i) cnt = fn(TRUE);
        if (cnt >= 0) fn(FALSE);
    }
}

static void CaptureCursorBaselineIfNeeded()
{
    if (gCursorBaselineChecked.exchange(true)) return;
    if (!gGameCursorStateKnown.load()) {
        CURSORINFO ci{};
        ci.cbSize = sizeof(ci);
        if (GetCursorInfo(&ci)) {
            gGameWantsShowCursor.store((ci.flags & CURSOR_SHOWING) != 0);
            gGameCursorStateKnown.store(true);
        }
    }
    if (!gGameClipStateKnown.load()) {
        RECT curClip{};
        if (GetClipCursor(&curClip)) {
            int cw = curClip.right - curClip.left;
            int ch = curClip.bottom - curClip.top;
            if (cw > 0 && ch > 0 && cw <= 4 && ch <= 4) {
                gGameClipL.store(curClip.left);
                gGameClipT.store(curClip.top);
                gGameClipR.store(curClip.right);
                gGameClipB.store(curClip.bottom);
                gGameHasClipRect.store(true);
                gGameClipIsTinyLock.store(true);
                gGameClipStateKnown.store(true);
            }
        }
    }
}

static void ApplyCursorStateOnHwndThread(HWND hWnd)
{
    gCursorSyncPending.store(false);
    CaptureCursorBaselineIfNeeded();

    auto fnClip = oClipCursor   ? oClipCursor   : ClipCursor;
    auto fnPos  = oSetCursorPos ? oSetCursorPos : SetCursorPos;

    if (gMenu) {
        fnClip(nullptr);
        ForceShowCursorTarget(true);
        SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)));
        return;
    }

    const bool hide = ShouldHideGameCursor();
    ForceShowCursorTarget(!hide);
    if (hide) {
        SetCursor(nullptr);
    } else {
        SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)));
    }

    if (hWnd && GetForegroundWindow() == hWnd && !IsIconic(hWnd)) {
        if (gGameHasClipRect.load()) {
            RECT lockRc{};
            if (gGameClipIsTinyLock.load()) {
                RECT wndRc{};
                if (GetWindowRect(hWnd, &wndRc)) {
                    int cx = (wndRc.left + wndRc.right) / 2;
                    int cy = (wndRc.top + wndRc.bottom) / 2;
                    lockRc = RECT{ cx, cy, cx + 1, cy + 1 };
                } else {
                    lockRc = RECT{ gGameClipL.load(), gGameClipT.load(), gGameClipR.load(), gGameClipB.load() };
                }
            } else {
                lockRc = RECT{ gGameClipL.load(), gGameClipT.load(), gGameClipR.load(), gGameClipB.load() };
            }
            int cx = (lockRc.left + lockRc.right) / 2;
            int cy = (lockRc.top + lockRc.bottom) / 2;
            fnPos(cx, cy);
            fnClip(&lockRc);
        } else {
            fnClip(nullptr);
        }
    }
}

static void SetMarsMenuOpen(bool open)
{
    if (gMenu == open) return;
    gMenu = open;
    gUiDirty = true;
    if (!open) {
        gMouseDown = false;
        gDraggingWin = false;
        gDraggingSlider = -1;
    }
    if (gGameHwnd) {
        gCursorSyncPending.store(true);
        PostMessageW(gGameHwnd, WM_MARS_SYNC_CURSOR, 0, 0);
    }
}

static BOOL WINAPI hkSetCursorPos(int X, int Y)
{
    if (gMenu) return TRUE;
    return oSetCursorPos ? oSetCursorPos(X, Y) : SetCursorPos(X, Y);
}

static BOOL WINAPI hkClipCursor(const RECT* lpRect)
{
    if (lpRect != nullptr) {
        gGameClipL.store(lpRect->left);
        gGameClipT.store(lpRect->top);
        gGameClipR.store(lpRect->right);
        gGameClipB.store(lpRect->bottom);
        gGameHasClipRect.store(true);
        int cw = lpRect->right - lpRect->left;
        int ch = lpRect->bottom - lpRect->top;
        gGameClipIsTinyLock.store(cw > 0 && ch > 0 && cw <= 4 && ch <= 4);
    } else {
        gGameHasClipRect.store(false);
        gGameClipIsTinyLock.store(false);
    }
    gGameClipStateKnown.store(true);
    if (gMenu && lpRect != nullptr) return oClipCursor ? oClipCursor(nullptr) : ClipCursor(nullptr);
    return oClipCursor ? oClipCursor(lpRect) : ClipCursor(lpRect);
}

static int WINAPI hkShowCursor(BOOL bShow)
{
    bool show = (bShow != FALSE);
    gGameWantsShowCursor.store(show);
    gGameCursorStateKnown.store(true);
    if (gMenu) return show ? 0 : -1;
    return oShowCursor ? oShowCursor(bShow) : ShowCursor(bShow);
}

static void SetPlayerCollisionEnabled(uintptr_t ply, uint8_t on)
{
    if (!ply || !gExeBase) return;
    fnPhysToggle pPhysToggle = oPhysToggle ? oPhysToggle : (fnPhysToggle)(gExeBase + Offsets::PhysToggle);
    fnCharPhys   pCharPhys   = oCharPhys   ? oCharPhys   : (fnCharPhys)(gExeBase + Offsets::CharPhys);
    __try { pPhysToggle((void*)(ply + 0x3F0), on); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    uint32_t loco = 0;
    if (SafeRead(ply + 0x1100, loco) && loco) {
        __try { pCharPhys((void*)loco, on); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
}

static void RestoreGhostAndPhysicsOnPlayer(bool forceUnload)
{
    uintptr_t ply = GetPlayerChar();
    if (!ply) return;
    if (gGhostApplied && (!gGhostMode || forceUnload)) gGhostApplied = false;
    if (gSilentApplied && (!gSilentSteps || forceUnload)) gSilentApplied = false;
    if (gNoclipApplied && (!gNoclip || forceUnload)) {
        gRestoringNoclip = true;
        SetPlayerCollisionEnabled(ply, 1);
        gRestoringNoclip = false;
        gNoclipApplied = false;
        gFlyPosInit = false;
    }
}

static void SetPlayerPositionSafe(uintptr_t ply, const float pos[3], float yaw)
{
    if (!ply || !gExeBase) return;

    gFlyPos[0] = pos[0];
    gFlyPos[1] = pos[1];
    gFlyPos[2] = pos[2];
    gFlyPosInit = true;

    SafeWrite<float>(ply + 0x70, pos[0]);
    SafeWrite<float>(ply + 0x74, pos[1]);
    SafeWrite<float>(ply + 0x78, pos[2]);
    SafeWrite<float>(ply + 0xB0, pos[0]);
    SafeWrite<float>(ply + 0xB4, pos[1]);
    SafeWrite<float>(ply + 0xB8, pos[2]);
    SafeWrite<float>(ply + 0xC0, pos[0]);
    SafeWrite<float>(ply + 0xC4, pos[1]);
    SafeWrite<float>(ply + 0xC8, pos[2]);

    uint8_t old2FA = 1;
    SafeRead(ply + 0x2FA, old2FA);

    if (gNoclip) {
        SafeWrite<float>(ply + 0x174, yaw);
        return;
    }

    auto pApplyPos = (fnCharMoveApplyPos)(gExeBase + Offsets::CharMoveApplyPos);
    __try {
        pApplyPos((void*)ply, pos, yaw, 0, 1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        auto pSetPos = (fnCharSetPos)(gExeBase + Offsets::CharSetPos);
        __try { pSetPos((void*)ply, pos, yaw, 1); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    if (old2FA != 0) SafeWrite<uint8_t>(ply + 0x2FA, old2FA);
}

static void LocalizeKeyToAscii(const char* rawKey, char* outBuf, size_t outCap)
{
    if (!outBuf || outCap == 0) return;
    outBuf[0] = '\0';
    if (!rawKey || !rawKey[0]) return;

    char utf8Buf[256]{};
    if (gExeBase) {
        auto pLoc = (fnLocalizeString)(gExeBase + Offsets::LocalizeString);
        void* textDb = (void*)(gExeBase + Offsets::gTextDb);
        __try {
            pLoc(textDb, rawKey, utf8Buf, (int)sizeof(utf8Buf) - 1);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            utf8Buf[0] = '\0';
        }
    }
    const char* src = utf8Buf[0] ? utf8Buf : rawKey;
    size_t j = 0;
    for (size_t i = 0; src[i] != '\0' && j + 1 < outCap; i++) {
        uint8_t c = (uint8_t)src[i];
        if (c == '\r' || c == '\n' || c == '\t') c = ' ';
        if (c >= 32 && c < 127) {
            if (!(c == ' ' && (j == 0 || outBuf[j - 1] == ' '))) {
                outBuf[j++] = (char)c;
            }
        }
    }
    while (j > 0 && outBuf[j - 1] == ' ') j--;
    outBuf[j] = '\0';
}

static void UpdateObjectiveSnapshot(uintptr_t ply, ULONGLONG now)
{
    static ULONGLONG sLastObjPoll = 0;
    if (now - sLastObjPoll < 120) return;
    sLastObjPoll = now;

    if (!ply || (!gEspObjective && !gShowThreatHud)) {
        std::lock_guard<std::mutex> lk(gObjMtx);
        gObjSnap.primaryTitle[0] = '\0';
        gObjSnap.nearestLabel[0] = '\0';
        gObjSnap.markers.clear();
        return;
    }

    uintptr_t eq = GetEquipMgrPtr();
    if (!eq) return;

    uint32_t curLvlTok = 0;
    uintptr_t world = GetWorldPtr();
    if (world && gExeBase) {
        uint32_t lvlMgr = 0;
        if (SafeRead(world + 0x3C, lvlMgr) && lvlMgr) {
            auto pLvlTok = (fnGetLevelToken)(gExeBase + Offsets::GetLevelToken);
            __try { curLvlTok = pLvlTok((void*)lvlMgr); } __except (EXCEPTION_EXECUTE_HANDLER) { curLvlTok = 0; }
        }
    }

    ObjectiveSnapshot snap{};
    uint8_t primDone = 0;
    SafeRead(eq + 0x2F34, primDone);
    char primKey[96]{};
    if (!primDone && SafeReadBytes(eq + 0x2DB4, primKey, sizeof(primKey) - 1) && primKey[0]) {
        LocalizeKeyToAscii(primKey, snap.primaryTitle, sizeof(snap.primaryTitle));
    }

    std::vector<ObjMarker> activeMarkers;
    std::vector<ObjMarker> fallbackMarkers;

    uint8_t exitActive = 0;
    if (SafeRead(eq + 0x3B44, exitActive) && exitActive != 0) {
        float ex = 0.0f, ey = 0.0f, ez = 0.0f;
        if (SafeRead(eq + 0x3B28, ex) && SafeRead(eq + 0x3B2C, ey) && SafeRead(eq + 0x3B30, ez)) {
            if (fabsf(ex) > 0.05f || fabsf(ey) > 0.05f || fabsf(ez) > 0.05f) {
                ObjMarker m{ ex, ey, ez, true, true, {} };
                char eKey[64]{};
                if (SafeReadBytes(eq + 0x3A28, eKey, sizeof(eKey) - 1) && eKey[0]) {
                    LocalizeKeyToAscii(eKey, m.label, sizeof(m.label));
                }
                if (!m.label[0]) snprintf(m.label, sizeof(m.label), "%s", "EXIT");
                activeMarkers.push_back(m);
            }
        }
    }

    for (int i = 0; i < 10; i++) {
        uintptr_t slot = eq + 0x2F38 + (uintptr_t)i * 0x118;
        char tKey[64]{};
        if (!SafeReadBytes(slot + 0x00, tKey, sizeof(tKey) - 1) || !tKey[0]) continue;
        uint8_t done = 0, visFlag = 0;
        SafeRead(slot + 0x114, done);
        if (done != 0) continue;
        SafeRead(slot + 0x116, visFlag);

        uint32_t tok = 0;
        SafeRead(slot + 0x110, tok);
        if (curLvlTok != 0 && tok != 0 && tok != curLvlTok) continue;

        float wx = 0.0f, wy = 0.0f, wz = 0.0f;
        if (!SafeRead(slot + 0x100, wx) || !SafeRead(slot + 0x104, wy) || !SafeRead(slot + 0x108, wz)) continue;
        if (fabsf(wx) < 0.05f && fabsf(wy) < 0.05f && fabsf(wz) < 0.05f) continue;

        ObjMarker m{ wx, wy, wz, false, (visFlag != 0), {} };
        LocalizeKeyToAscii(tKey, m.label, sizeof(m.label));
        if (!m.label[0]) snprintf(m.label, sizeof(m.label), "OBJECTIVE %d", i + 1);
        if (visFlag != 0) activeMarkers.push_back(m);
        else fallbackMarkers.push_back(m);
    }

    if (!activeMarkers.empty()) snap.markers = std::move(activeMarkers);
    else snap.markers = std::move(fallbackMarkers);

    if (!snap.markers.empty()) {
        snprintf(snap.nearestLabel, sizeof(snap.nearestLabel), "%s", snap.markers[0].label);
    } else if (snap.primaryTitle[0]) {
        snprintf(snap.nearestLabel, sizeof(snap.nearestLabel), "%s", snap.primaryTitle);
    }

    std::lock_guard<std::mutex> lk(gObjMtx);
    gObjSnap = std::move(snap);
}

static bool ReadCameraBasis(uintptr_t cam, float right[3], float up[3], float fwd[3], float pos[3], float& m00, float& m11)
{
    if (!cam) return false;
    float M[16]{}, P[16]{};
    if (!SafeReadBytes(cam + 0x00, M, sizeof(M))) return false;
    if (!SafeReadBytes(cam + 0x40, P, sizeof(P))) return false;

    // cam+0x00 is D3DXMatrixLookAtLH (columns 0..2 are Right, Up, Forward in world space)
    right[0] = M[0]; right[1] = M[4]; right[2] = M[8];
    up[0]    = M[1]; up[1]    = M[5]; up[2]    = M[9];
    float zSign = (P[11] < -0.5f) ? -1.0f : 1.0f;
    fwd[0]   = M[2] * zSign; fwd[1] = M[6] * zSign; fwd[2] = M[10] * zSign;

    // Camera world position (-R^T * M[12..14], matches cam+0xC0 computed in engine)
    pos[0] = -(M[0] * M[12] + M[1] * M[13] + M[2]  * M[14]);
    pos[1] = -(M[4] * M[12] + M[5] * M[13] + M[6]  * M[14]);
    pos[2] = -(M[8] * M[12] + M[9] * M[13] + M[10] * M[14]);

    m00 = P[0];
    m11 = P[5];
    if (fabsf(m00) < 0.05f || fabsf(m11) < 0.05f) {
        float fovDeg = 75.0f, aspect = (gViewportH > 0) ? ((float)gViewportW / (float)gViewportH) : (16.0f / 9.0f);
        if (!SafeRead(cam + 0xE0, fovDeg) || fovDeg < 15.0f || fovDeg > 160.0f) {
            SafeRead(cam + 0x31C, fovDeg);
        }
        SafeRead(cam + 0xE4, aspect);
        fovDeg = std::clamp(fovDeg, 20.0f, 150.0f);
        if (aspect < 0.4f || aspect > 4.0f) aspect = 16.0f / 9.0f;
        float halfRad = fovDeg * 0.5f * 0.0174532925f;
        m11 = 1.0f / tanf(halfRad);
        m00 = m11 / aspect;
    }
    return true;
}

static std::mutex gSimTickMtx;

static void RunMainSimulationTick()
{
    std::lock_guard<std::mutex> simLk(gSimTickMtx);
    static ULONGLONG sLastTick = 0;
    ULONGLONG now = GetTickCount64();
    float dt = (sLastTick == 0) ? 0.016f : std::clamp((float)(now - sLastTick) * 0.001f, 0.001f, 0.08f);
    if (now - sLastTick < 4) return;
    sLastTick = now;

    uintptr_t ply = GetPlayerChar();
    if (!ply) {
        gGhostApplied = false;
        gSilentApplied = false;
        gNoclipApplied = false;
        gFlyPosInit = false;
        std::lock_guard<std::mutex> lk(gObjMtx);
        gObjSnap.primaryTitle[0] = '\0';
        gObjSnap.nearestLabel[0] = '\0';
        gObjSnap.markers.clear();
        return;
    }

    UpdateObjectiveSnapshot(ply, now);

    static bool sLoggedSimPly = false;
    if (!sLoggedSimPly) {
        sLoggedSimPly = true;
        MarsLog("[SimTick] First valid ply=%p world=%p cm=%p", (void*)ply, (void*)GetWorldPtr(), (void*)GetCharMgrPtr());
    }

    // Drain Action Queue cleanly on simulation thread
    std::vector<PendingAction> actions;
    {
        std::lock_guard<std::mutex> lk(gActionMtx);
        if (!gActionQueue.empty()) actions.swap(gActionQueue);
    }

    float px = 0.0f, py = 0.0f, pz = 0.0f, yaw = 0.0f;
    SafeRead(ply + 0x70, px);
    SafeRead(ply + 0x74, py);
    SafeRead(ply + 0x78, pz);
    SafeRead(ply + 0x174, yaw);

    for (const auto& act : actions) {
        if (act.kind == ACT_FULL_HEAL) {
            uint16_t maxHp = 100;
            SafeRead(ply + 0x33E, maxHp);
            if (maxHp == 0) maxHp = 100;
            SafeWrite<uint16_t>(ply + 0x33C, maxHp);
            SafeWrite<uint8_t>(ply + 0x2D9, 0);
            SafeWrite<uint8_t>(ply + 0x2DA, 0);
            SafeWrite<uint8_t>(ply + 0x2DB, 0);
            SafeWrite<uint8_t>(ply + 0x2DC, 0);
            ShowToast(L"Player Health Fully Restored");
        } else if (act.kind == ACT_REFILL_GEAR) {
            uintptr_t eq = GetEquipMgrPtr();
            if (eq) SafeWrite<float>(eq + 0x3D20, 1.0f);
            SafeWrite<uint8_t>(ply + 0x2BA, 0);
            uintptr_t wpn = gLastWpnPtr.load();
            if (wpn) {
                int maxClip = 0;
                if (SafeRead(wpn + 0xEC, maxClip) && maxClip > 0 && maxClip < 10000) {
                    SafeWrite<int>(wpn + 0xE0, maxClip);
                    int curRes = 0;
                    if (SafeRead(wpn + 0xDC, curRes) && curRes < maxClip * 2) {
                        SafeWrite<int>(wpn + 0xDC, maxClip * 2);
                    }
                }
            }
            ShowToast(L"Torch Recharged & Weapon Clip Refilled");
        } else if (act.kind == ACT_SAVE_WP) {
            gWaypoint[0] = px; gWaypoint[1] = py; gWaypoint[2] = pz;
            gWaypointYaw = yaw;
            gHasWaypoint = true;
            gUiDirty = true;
            ShowToast(L"Saved Waypoint!");
        } else if (act.kind == ACT_LOAD_WP) {
            if (gHasWaypoint) {
                SetPlayerPositionSafe(ply, gWaypoint, gWaypointYaw);
                ShowToast(L"Teleported to Saved Waypoint!");
            } else {
                ShowToast(L"No Waypoint Saved Yet!");
            }
        } else if (act.kind == ACT_BLINK_FWD) {
            uintptr_t cam = GetActiveCameraPtr();
            float r[3], u[3], fwd[3], cpos[3], m00, m11;
            if (ReadCameraBasis(cam, r, u, fwd, cpos, m00, m11)) {
                float len = std::max(0.001f, sqrtf(fwd[0]*fwd[0] + fwd[1]*fwd[1] + fwd[2]*fwd[2]));
                float dst[3] = {
                    px + (fwd[0] / len) * 3.5f,
                    py + (fwd[1] / len) * 3.5f + 0.1f,
                    pz + (fwd[2] / len) * 3.5f
                };
                SetPlayerPositionSafe(ply, dst, yaw);
                ShowToast(L"Blinked +3.5m Forward");
            }
        } else if (act.kind == ACT_NUDGE_UP) {
            float dst[3] = { px, py + 1.5f, pz };
            SetPlayerPositionSafe(ply, dst, yaw);
            ShowToast(L"Nudged +1.5m Up");
        } else if (act.kind == ACT_RESET_MENACE_ONCE) {
            uintptr_t mm = gMenaceMgrPtr.load();
            if (mm) {
                uint32_t gObj = 0;
                if (SafeRead(mm + 0x1E0, gObj) && gObj) SafeWrite<float>((uintptr_t)gObj + 0x6C, 0.0f);
            }
            ShowToast(L"Director Menace Gauge Reset to 0");
        }
    }

    // Track Ghost & Silent state without touching [ply + 0x2B0] (bIsCrouching — locking it forces crouch & blocks sprint/stand!)
    gGhostApplied  = gGhostMode;
    gSilentApplied = gSilentSteps;

    // God Mode / Auto-Heal
    if (gGodMode || gAutoHeal) {
        uint16_t maxHp = 100;
        SafeRead(ply + 0x33E, maxHp);
        if (maxHp > 0 && maxHp < 65000) SafeWrite<uint16_t>(ply + 0x33C, maxHp);
        if (gGodMode) {
            SafeWrite<uint8_t>(ply + 0x2D9, 0);
            SafeWrite<uint8_t>(ply + 0x2DA, 0);
            SafeWrite<uint8_t>(ply + 0x2DB, 0);
            SafeWrite<uint8_t>(ply + 0x2DC, 0);
        }
    }

    // Flashlight Battery Lock
    if (gInfTorch) {
        uintptr_t eq = GetEquipMgrPtr();
        if (eq) SafeWrite<float>(eq + 0x3D20, 1.0f);
        SafeWrite<uint8_t>(ply + 0x2BA, 0);
    }

    // Menace Continuous Override
    if (gZeroMenace || gCustomMenaceOn) {
        uintptr_t mm = gMenaceMgrPtr.load();
        if (mm) {
            uint32_t gObj = 0;
            if (SafeRead(mm + 0x1E0, gObj) && gObj) {
                float targetM = gZeroMenace ? 0.0f : gCustomMenace;
                SafeWrite<float>((uintptr_t)gObj + 0x6C, targetM);
                gLiveMenace.store(targetM);
            }
        }
    }

    // No-Clip & Camera-Relative Free-Fly (runs on simulation thread via hkCharMgrTick; enforced in hkCharUpdate/hkCollisionStep/hkPhysToggle)
    if (gNoclip) {
        if (!gNoclipApplied) {
            gFlyPos[0] = px; gFlyPos[1] = py; gFlyPos[2] = pz;
            gFlyPosInit = true;
            SetPlayerCollisionEnabled(ply, 0);
            gNoclipApplied = true;
        }
        if (!gMenu) {
            uintptr_t cam = GetActiveCameraPtr();
            float r[3]{}, u[3]{}, fwd[3]{}, cpos[3]{}, m00 = 0.0f, m11 = 0.0f;
            if (ReadCameraBasis(cam, r, u, fwd, cpos, m00, m11)) {
                float move[3] = { 0.0f, 0.0f, 0.0f };
                if (GetAsyncKeyState('W') & 0x8000) { move[0] += fwd[0]; move[1] += fwd[1]; move[2] += fwd[2]; }
                if (GetAsyncKeyState('S') & 0x8000) { move[0] -= fwd[0]; move[1] -= fwd[1]; move[2] -= fwd[2]; }
                if (GetAsyncKeyState('D') & 0x8000) { move[0] += r[0];   move[1] += r[1];   move[2] += r[2];   }
                if (GetAsyncKeyState('A') & 0x8000) { move[0] -= r[0];   move[1] -= r[1];   move[2] -= r[2];   }
                if (GetAsyncKeyState(VK_SPACE) & 0x8000) { move[1] += 1.0f; }
                if ((GetAsyncKeyState(VK_LCONTROL) & 0x8000) || (GetAsyncKeyState('C') & 0x8000)) { move[1] -= 1.0f; }

                float mag = sqrtf(move[0]*move[0] + move[1]*move[1] + move[2]*move[2]);
                if (mag > 0.001f) {
                    float mult = (GetAsyncKeyState(VK_SHIFT) & 0x8000) ? 2.5f : 1.0f;
                    float step = gFlySpeed * mult * dt;
                    gFlyPos[0] += (move[0] / mag) * step;
                    gFlyPos[1] += (move[1] / mag) * step;
                    gFlyPos[2] += (move[2] / mag) * step;
                }
            }
        }
        if (gFlyPosInit) {
            SafeWrite<float>(ply + 0x70, gFlyPos[0]);
            SafeWrite<float>(ply + 0x74, gFlyPos[1]);
            SafeWrite<float>(ply + 0x78, gFlyPos[2]);
            SafeWrite<float>(ply + 0xB0, gFlyPos[0]);
            SafeWrite<float>(ply + 0xB4, gFlyPos[1]);
            SafeWrite<float>(ply + 0xB8, gFlyPos[2]);
            SafeWrite<float>(ply + 0xC0, gFlyPos[0]);
            SafeWrite<float>(ply + 0xC4, gFlyPos[1]);
            SafeWrite<float>(ply + 0xC8, gFlyPos[2]);
        }
    } else if (gNoclipApplied) {
        uint8_t old2FA = 1;
        SafeRead(ply + 0x2FA, old2FA);
        gRestoringNoclip = true;
        SetPlayerCollisionEnabled(ply, 1);
        if (gFlyPosInit) {
            auto pApplyPos = (fnCharMoveApplyPos)(gExeBase + Offsets::CharMoveApplyPos);
            __try { pApplyPos((void*)ply, gFlyPos, yaw, 0, 1); } __except (EXCEPTION_EXECUTE_HANDLER) {}
            if (old2FA != 0) SafeWrite<uint8_t>(ply + 0x2FA, old2FA);
        }
        gRestoringNoclip = false;
        gNoclipApplied = false;
        gFlyPosInit = false;
    }
}

// ============================================================================
// DETOUR IMPLEMENTATIONS (x86 __thiscall hooked via __fastcall)
// ============================================================================
static std::atomic<ULONGLONG> gLastVisTick{ 0 };

static void __fastcall hkVisMgr2(void* mgr, void*, void* a1)
{
    static std::atomic<bool> sSeen{ false };
    if (!sSeen.exchange(true)) MarsLog("[Hook1st] hkVisMgr2 mgr=%p a1=%p", mgr, a1);
    gLastVisTick.store(GetTickCount64());

    if (gGhostMode) {
        return;
    }
    if (oVisMgr2) oVisMgr2(mgr, a1);
}

static uint8_t __fastcall hkAlienAtkChk(void* mgr, void*, void* outCtx, void* targetChr, float dist)
{
    static std::atomic<bool> sSeen{ false };
    if (!sSeen.exchange(true)) MarsLog("[Hook1st] hkAlienAtkChk mgr=%p outCtx=%p target=%p dist=%.2f", mgr, outCtx, targetChr, dist);
    if ((gNoAlienGrabs || gGhostMode) && IsPlayerChar((uintptr_t)targetChr)) {
        return 0;
    }
    return oAlienAtkChk ? oAlienAtkChk(mgr, outCtx, targetChr, dist) : 1;
}

static uint8_t __fastcall hkIsTargetEnemy(void* sub280, void*, void* targetChr)
{
    static std::atomic<bool> sSeen{ false };
    if (!sSeen.exchange(true)) MarsLog("[Hook1st] hkIsTargetEnemy sub280=%p target=%p", sub280, targetChr);
    if (gGhostMode && IsPlayerChar((uintptr_t)targetChr)) {
        return 0;
    }
    return oIsTargetEnemy ? oIsTargetEnemy(sub280, targetChr) : 0;
}

static uint8_t __fastcall hkMenaceChk(void* menaceMgr, void*)
{
    static std::atomic<bool> sSeen{ false };
    if (!sSeen.exchange(true)) MarsLog("[Hook1st] hkMenaceChk mgr=%p", menaceMgr);
    gMenaceMgrPtr.store((uintptr_t)menaceMgr);
    uint32_t alienChr = 0;
    if (SafeRead((uintptr_t)menaceMgr + 0x1D0, alienChr) && alienChr) {
        gAlienCharPtr.store((uintptr_t)alienChr);
    }

    uint32_t gObj = 0;
    if (SafeRead((uintptr_t)menaceMgr + 0x1E0, gObj) && gObj) {
        if (gZeroMenace) {
            SafeWrite<float>((uintptr_t)gObj + 0x6C, 0.0f);
            gLiveMenace.store(0.0f);
        } else if (gCustomMenaceOn) {
            SafeWrite<float>((uintptr_t)gObj + 0x6C, gCustomMenace);
            gLiveMenace.store(gCustomMenace);
        } else {
            float mVal = 0.0f;
            if (SafeRead((uintptr_t)gObj + 0x6C, mVal)) gLiveMenace.store(mVal);
        }
    }
    uint8_t res = oMenaceChk ? oMenaceChk(menaceMgr) : 0;
    if ((gZeroMenace || gCustomMenaceOn) && gObj) {
        float targetM = gZeroMenace ? 0.0f : gCustomMenace;
        SafeWrite<float>((uintptr_t)gObj + 0x6C, targetM);
    }
    return res;
}

static void __fastcall hkStealthEval(void* st, void*)
{
    static std::atomic<bool> sSeen{ false };
    if (!sSeen.exchange(true)) MarsLog("[Hook1st] hkStealthEval st=%p", st);
    if (GetTickCount64() - gLastVisTick.load() > 90) {
        RunMainSimulationTick();
    }
    if (oStealthEval) oStealthEval(st);

    uint32_t chr = 0;
    if (SafeRead((uintptr_t)st + 0x10, chr) && IsPlayerChar((uintptr_t)chr)) {
        if (gGhostMode || gSilentSteps) {
            SafeWrite<float>((uintptr_t)st + 0x3C, 0.0f);
        }
    }
}

static void __fastcall hkMotionTracker(void* mt, void*, float* targetPos)
{
    static std::atomic<bool> sSeen{ false };
    if (!sSeen.exchange(true)) MarsLog("[Hook1st] hkMotionTracker mt=%p targetPos=%p", mt, targetPos);
    if (oMotionTracker) oMotionTracker(mt, targetPos);
}

static void __fastcall hkWpnConsume(void* wpn, void*, int amount)
{
    uint32_t owner = 0;
    bool plyOwn = SafeRead((uintptr_t)wpn + 0x28, owner) && IsPlayerChar((uintptr_t)owner);
    if (plyOwn) gLastWpnPtr.store((uintptr_t)wpn);

    if (gInfAmmo && plyOwn) {
        int maxClip = 0;
        if (SafeRead((uintptr_t)wpn + 0xEC, maxClip) && maxClip > 0 && maxClip < 10000) {
            SafeWrite<int>((uintptr_t)wpn + 0xE0, maxClip);
        }
        return;
    }
    if (oWpnConsume) oWpnConsume(wpn, amount);
}

static uint8_t __fastcall hkInvConsume(void* inv, void*, void* itemId, int a2)
{
    if (gInfItems || (gFreeCraft && gInCraftDepth > 0)) {
        uintptr_t ply = GetPlayerChar();
        if (ply && (uintptr_t)inv == GetPlayerInvMgr(ply)) {
            return 1;
        }
    }
    return oInvConsume ? oInvConsume(inv, itemId, a2) : 0;
}

static void __fastcall hkSetTorchBat(void* eqMgr, void*, float val)
{
    static std::atomic<bool> sSeen{ false };
    if (!sSeen.exchange(true)) MarsLog("[Hook1st] hkSetTorchBat eqMgr=%p val=%.3f", eqMgr, val);
    if (gInfTorch) val = 1.0f;
    if (oSetTorchBat) oSetTorchBat(eqMgr, val);
}

static void __fastcall hkCharDeath(void* chr, void*, int cause)
{
    if (gGodMode && IsPlayerChar((uintptr_t)chr)) {
        uint16_t maxHp = 100;
        SafeRead((uintptr_t)chr + 0x33E, maxHp);
        if (maxHp == 0) maxHp = 100;
        SafeWrite<uint16_t>((uintptr_t)chr + 0x33C, maxHp);
        SafeWrite<uint8_t>((uintptr_t)chr + 0x2D9, 0);
        SafeWrite<uint8_t>((uintptr_t)chr + 0x2DA, 0);
        SafeWrite<uint8_t>((uintptr_t)chr + 0x2DB, 0);
        SafeWrite<uint8_t>((uintptr_t)chr + 0x2DC, 0);
        return;
    }
    if (oCharDeath) oCharDeath(chr, cause);
}

static float __fastcall hkGetCamFOV(void* cam, void*)
{
    static std::atomic<bool> sSeen{ false };
    if (!sSeen.exchange(true)) MarsLog("[Hook1st] hkGetCamFOV cam=%p", cam);
    return oGetCamFOV ? oGetCamFOV(cam) : 0.5f;
}

static void* __fastcall hkBuildPlayerCamMats(void* outBuf, void*, const float* eye, const float* look, const float* up,
                                             float zNear, float zFar, float fov1, float fov2)
{
    static std::atomic<bool> sSeen{ false };
    if (!sSeen.exchange(true)) {
        MarsLog("[Hook1st] hkBuildPlayerCamMats out=%p z=%.3f..%.1f fov1=%.2f fov2=%.2f", outBuf, zNear, zFar, fov1, fov2);
    }
    if (!gUnloading.load() && gCustomFovOn) {
        float targetFov = std::clamp(gCustomFov, 47.0f, 105.0f);
        if (fov1 > 1.0f && fabsf(fov2 - fov1) > 0.05f) {
            fov2 = std::clamp(targetFov * (fov2 / fov1), 15.0f, 105.0f);
        } else {
            fov2 = targetFov;
        }
        fov1 = targetFov;
        // Keep engine CPU frustum/portal culling FOV globals (0x01758130 / +4) matched to projection matrix
        if (gExeBase) {
            SafeWrite<float>(gExeBase + Offsets::gFovRenderA, targetFov);
            SafeWrite<float>(gExeBase + Offsets::gFovRenderA + 4, fov2);
        }
    }
    return oBuildPlayerCamMats ? oBuildPlayerCamMats(outBuf, eye, look, up, zNear, zFar, fov1, fov2) : outBuf;
}

static void __fastcall hkCamShakeChar(void* chr, void*)
{
    static std::atomic<bool> sSeen{ false };
    if (!sSeen.exchange(true)) MarsLog("[Hook1st] hkCamShakeChar chr=%p", chr);
    if (gNoCamShake && IsPlayerChar((uintptr_t)chr)) return;
    if (oCamShakeChar) oCamShakeChar(chr);
}

static void __fastcall hkCharMgrTick(void* charMgr, void*)
{
    static std::atomic<bool> sSeen{ false };
    if (!sSeen.exchange(true)) MarsLog("[Hook1st] hkCharMgrTick mgr=%p", charMgr);
    if (!gUnloading.load()) {
        gLastVisTick.store(GetTickCount64());
        RunMainSimulationTick();
    }
    if (oCharMgrTick) oCharMgrTick(charMgr);
}

static void __fastcall hkCharUpdate(void* chr, void*, float dt)
{
    static std::atomic<bool> sSeen{ false };
    if (!sSeen.exchange(true)) MarsLog("[Hook1st] hkCharUpdate chr=%p dt=%.4f", chr, dt);
    if (!gUnloading.load() && gNoclip && IsPlayerChar((uintptr_t)chr)) {
        uintptr_t ply = (uintptr_t)chr;
        if (!gFlyPosInit) {
            SafeRead(ply + 0x70, gFlyPos[0]);
            SafeRead(ply + 0x74, gFlyPos[1]);
            SafeRead(ply + 0x78, gFlyPos[2]);
            gFlyPosInit = true;
        }
        SafeWrite<float>(ply + 0x70, gFlyPos[0]);
        SafeWrite<float>(ply + 0x74, gFlyPos[1]);
        SafeWrite<float>(ply + 0x78, gFlyPos[2]);
        SafeWrite<float>(ply + 0xB0, gFlyPos[0]);
        SafeWrite<float>(ply + 0xB4, gFlyPos[1]);
        SafeWrite<float>(ply + 0xB8, gFlyPos[2]);
        SafeWrite<float>(ply + 0xC0, gFlyPos[0]);
        SafeWrite<float>(ply + 0xC4, gFlyPos[1]);
        SafeWrite<float>(ply + 0xC8, gFlyPos[2]);
        return;
    }
    if (oCharUpdate) oCharUpdate(chr, dt);
}

static uint8_t __fastcall hkCollisionStep(void* physCtrl, void*, float* posVec4)
{
    static std::atomic<bool> sSeen{ false };
    if (!sSeen.exchange(true)) MarsLog("[Hook1st] hkCollisionStep ctrl=%p", physCtrl);
    if (!gUnloading.load() && gNoclip) {
        uintptr_t ply = GetPlayerChar();
        uint32_t pCtrl = 0;
        if (ply && SafeRead(ply + 0x714, pCtrl) && pCtrl && (uintptr_t)physCtrl == (uintptr_t)pCtrl) {
            return 0;
        }
    }
    return oCollisionStep ? oCollisionStep(physCtrl, posVec4) : 0;
}

static void __fastcall hkPhysToggle(void* physComp, void*, uint8_t on)
{
    static std::atomic<bool> sSeen{ false };
    if (!sSeen.exchange(true)) MarsLog("[Hook1st] hkPhysToggle comp=%p on=%u", physComp, (unsigned)on);
    if (!gUnloading.load() && gNoclip && !gRestoringNoclip) {
        uintptr_t ply = GetPlayerChar();
        if (ply && (uintptr_t)physComp == ply + 0x3F0) {
            on = 0;
        }
    }
    if (oPhysToggle) oPhysToggle(physComp, on);
}

static void __fastcall hkCharPhys(void* loco, void*, uint8_t on)
{
    static std::atomic<bool> sSeen{ false };
    if (!sSeen.exchange(true)) MarsLog("[Hook1st] hkCharPhys loco=%p on=%u", loco, (unsigned)on);
    if (!gUnloading.load() && gNoclip && !gRestoringNoclip) {
        uintptr_t ply = GetPlayerChar();
        uint32_t plyLoco = 0;
        if (ply && SafeRead(ply + 0x1100, plyLoco) && plyLoco && (uintptr_t)loco == (uintptr_t)plyLoco) {
            on = 0;
        }
    }
    if (oCharPhys) oCharPhys(loco, on);
}

struct CraftDepthGuard {
    CraftDepthGuard()  { gInCraftDepth++; }
    ~CraftDepthGuard() { gInCraftDepth--; }
};

static uint8_t __fastcall hkCanCraftRecipe(void* recipe, void*)
{
    static std::atomic<bool> sSeen{ false };
    if (!sSeen.exchange(true)) MarsLog("[Hook1st] hkCanCraftRecipe recipe=%p", recipe);
    if (!gUnloading.load() && gFreeCraft) return 1;
    return oCanCraftRecipe ? oCanCraftRecipe(recipe) : 0;
}

static int __fastcall hkGetOwnedIng(void* recipe, void*, int slotIdx)
{
    static std::atomic<bool> sSeen{ false };
    if (!sSeen.exchange(true)) MarsLog("[Hook1st] hkGetOwnedIng recipe=%p slot=%d", recipe, slotIdx);
    int orig = oGetOwnedIng ? oGetOwnedIng(recipe, slotIdx) : 0;
    if (!gUnloading.load() && gFreeCraft) {
        return (orig < 99) ? 99 : orig;
    }
    return orig;
}

static uint8_t __fastcall hkAddCompToSlot(void* bp, void*, int slotIdx)
{
    static std::atomic<bool> sSeen{ false };
    if (!sSeen.exchange(true)) MarsLog("[Hook1st] hkAddCompToSlot bp=%p slot=%d", bp, slotIdx);
    CraftDepthGuard guard;
    return oAddCompToSlot ? oAddCompToSlot(bp, slotIdx) : 0;
}

static uint8_t __fastcall hkCraftBlueprint(void* bp, void*)
{
    static std::atomic<bool> sSeen{ false };
    if (!sSeen.exchange(true)) MarsLog("[Hook1st] hkCraftBlueprint bp=%p", bp);
    if (!gUnloading.load() && gFreeCraft && bp && gExeBase) {
        const char* scrapName = (const char*)(gExeBase + Offsets::ScrapStr);
        uintptr_t node = 0;
        uint32_t head32 = 0;
        if (SafeRead((uintptr_t)bp + 0x04, head32)) node = (uintptr_t)head32;
        for (int step = 0; node && step < 32; step++) {
            int req = 0, cur = 0;
            char tok[32]{};
            if (SafeRead(node + 0x00, req) && SafeRead(node + 0x04, cur)) {
                SafeReadBytes(node + 0x08, tok, sizeof(tok) - 1);
                if (req > 0 && cur < req && _stricmp(tok, scrapName) != 0) {
                    SafeWrite<int>(node + 0x04, req);
                }
            }
            uint32_t nxt32 = 0;
            if (!SafeRead(node + 0x2C, nxt32)) break;
            node = (uintptr_t)nxt32;
        }
    }
    CraftDepthGuard guard;
    return oCraftBlueprint ? oCraftBlueprint(bp) : 0;
}

// ============================================================================
// GDI+ DRAWING HELPERS & EMBEDDED MARS B1 LOGO RENDERER
// ============================================================================
struct DrawCtx {
    Graphics*   g;
    FontFamily* ff;
    Font*       fTitle;
    Font*       fSub;
    Font*       fSec;
    Font*       fBody;
    Font*       fSmall;
    Font*       fSmallB;
    Font*       fTiny;
    double      mx, my;
    bool        click;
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
        g->DrawImage(bmp, RectF(x, y, size, size), 0.0f, 0.0f, 128.0f, 128.0f, UnitPixel, &ia);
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

static void DrawCard(DrawCtx& dc, float x, float y, float w, float h, const std::wstring& title)
{
    FillRoundRect(dc.g, x, y, w, h, 12.0f, GpCol(0.055f, 0.058f, 0.095f, 0.88f), GpCol(1.f, 1.f, 1.f, 0.08f), 1.0f);
    SolidBrush stripe(GpAccent(0.85f));
    dc.g->FillRectangle(&stripe, x + 14.0f, y + 12.0f, 3.0f, 18.0f);
    DrawTxt(dc, title, x + 24.0f, y + 8.0f, w - 36.0f, 26.0f, dc.fSec, GpCol(0.95f, 0.97f, 1.00f));
    Pen sep(GpCol(1.f, 1.f, 1.f, 0.07f), 1.0f);
    dc.g->DrawLine(&sep, x + 12.0f, y + 38.0f, x + w - 12.0f, y + 38.0f);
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
                          const std::wstring& label, float& val, float minV, float maxV, const std::wstring& valStr,
                          const std::wstring& tip = L"")
{
    bool hov = InRect(dc.mx, dc.my, x, y, w, 40.0);
    TrackTooltip(dc.mx, dc.my, x, y, w, 40.0, tip);
    if (hov && dc.click) gDraggingSlider = sliderId;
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

// ============================================================================
// MAIN DASHBOARD CANVAS RENDERER (920x580 GDI+ Buffer)
// ============================================================================
static std::vector<uint8_t> gMenuPixels(kBaseW * kBaseH * 4, 0);

static void RenderMenuToBuffer(double lmx, double lmy)
{
    Bitmap bmp(kBaseW, kBaseH, kBaseW * 4, PixelFormat32bppARGB, gMenuPixels.data());
    Graphics g(&bmp);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.Clear(Color(0, 0, 0, 0));

    FontFamily ff(L"Segoe UI");
    Font fTitle(&ff, 16.0f, FontStyleBold, UnitPixel);
    Font fSub(&ff, 11.0f, FontStyleRegular, UnitPixel);
    Font fSec(&ff, 13.5f, FontStyleBold, UnitPixel);
    Font fBody(&ff, 13.0f, FontStyleRegular, UnitPixel);
    Font fSmall(&ff, 11.5f, FontStyleRegular, UnitPixel);
    Font fSmallB(&ff, 11.5f, FontStyleBold, UnitPixel);
    Font fTiny(&ff, 10.0f, FontStyleBold, UnitPixel);

    DrawCtx dc{ &g, &ff, &fTitle, &fSub, &fSec, &fBody, &fSmall, &fSmallB, &fTiny, lmx, lmy, gClickEdge };
    gTooltipText.clear();

    // Base Obsidian Frosted Glass Backdrop
    GraphicsPath winClip;
    AddRoundRectPath(winClip, 0.0f, 0.0f, (float)kBaseW - 1.0f, (float)kBaseH - 1.0f, 16.0f);
    g.SetClip(&winClip);

    SolidBrush bgBr(GpCol(0.025f, 0.028f, 0.048f, gMenuAlpha));
    g.FillRectangle(&bgBr, 0, 0, kBaseW, kBaseH);

    // Subtle Accent Radial Bloom top-right
    LinearGradientBrush sheen(Point(0, 0), Point(kBaseW, kBaseH),
        GpAccent(0.07f), GpCol(0.02f, 0.02f, 0.04f, 0.0f));
    g.FillRectangle(&sheen, 0, 0, kBaseW, kBaseH);

    // Animated Starfield in Content Area
    InitStars();
    for (int i = 0; i < 32; i++) {
        gStars[i].rx += gStars[i].vx;
        gStars[i].ry += gStars[i].vy;
        if (gStars[i].ry < kTopBarH + 4.0) gStars[i].ry = (double)kBaseH - 12.0;
        if (gStars[i].rx < kSideW + 6.0) gStars[i].rx = (double)kBaseW - 12.0;
        if (gStars[i].rx > kBaseW - 10.0) gStars[i].rx = kSideW + 8.0;
        SolidBrush sb(GpAccent(gStars[i].alpha * 0.70f, 1.2f));
        g.FillEllipse(&sb, (float)gStars[i].rx, (float)gStars[i].ry, (float)gStars[i].sz, (float)gStars[i].sz);
    }

    // Sidebar Rail
    SolidBrush sideBr(GpCol(0.020f, 0.022f, 0.038f, std::min(0.98f, gMenuAlpha + 0.05f)));
    g.FillRectangle(&sideBr, 0.0f, 0.0f, (float)kSideW, (float)kBaseH);
    Pen sideSep(GpCol(1.f, 1.f, 1.f, 0.08f), 1.0f);
    g.DrawLine(&sideSep, (float)kSideW, 0.0f, (float)kSideW, (float)kBaseH);

    // Top Header Bar
    SolidBrush topBr(GpCol(0.02f, 0.022f, 0.04f, 0.55f));
    g.FillRectangle(&topBr, (float)kSideW, 0.0f, (float)(kBaseW - kSideW), (float)kTopBarH);
    g.DrawLine(&sideSep, (float)kSideW, (float)kTopBarH, (float)kBaseW, (float)kTopBarH);

    // Brand + B1 Emblem
    DrawMarsB1Logo(&g, 36.0f, 34.0f, 44.0f);
    DrawTxt(dc, L"MARS", 62.0f, 16.0f, 128.0f, 22.0f, &fTitle, GpCol(1.f, 1.f, 1.f));
    DrawTxt(dc, L"ALIEN: ISOLATION", 62.0f, 36.0f, 130.0f, 16.0f, &fTiny, GpAccent(0.95f, 1.2f));

    // Sidebar Tabs
    const wchar_t* kTabNames[5] = {
        L"Ghost & Survival",
        L"Director & ESP",
        L"Fly & Waypoints",
        L"Gear & Camera",
        L"Config & Keys"
    };
    for (int t = 0; t < 5; t++) {
        float ty = 78.0f + t * 44.0f;
        bool active = (gTab == t);
        bool hov = InRect(lmx, lmy, 12.0, ty, kSideW - 24.0, 36.0);
        FillRoundRect(&g, 12.0f, ty, (float)kSideW - 24.0f, 36.0f, 9.0f,
            active ? GpAccent(0.22f) : (hov ? GpCol(1.f, 1.f, 1.f, 0.05f) : Color(0)),
            active ? GpAccent(0.75f) : Color(0), 1.0f);
        if (active) {
            SolidBrush ind(GpAccent(1.0f, 1.2f));
            g.FillRectangle(&ind, 14.0f, ty + 8.0f, 3.0f, 20.0f);
        }
        DrawTxt(dc, kTabNames[t], 26.0f, ty, (float)kSideW - 44.0f, 36.0f,
            active ? &fSmallB : &fBody, active ? GpCol(1.f, 1.f, 1.f) : GpCol(0.68f, 0.72f, 0.82f));
        if (hov && gClickEdge) { gTab = t; gUiDirty = true; }
    }

    // Sidebar Theme Palette Picker (10 Themes)
    float palY = 326.0f;
    DrawTxt(dc, L"THEME PRESETS", 18.0f, palY, 164.0f, 16.0f, &fTiny, GpCol(0.55f, 0.59f, 0.70f));
    for (int i = 0; i < kNumThemes; i++) {
        int col = i % 5, row = i / 5;
        float sx = 20.0f + col * 32.0f, sy = palY + 22.0f + row * 30.0f;
        bool sel = (gThemeIdx == i);
        bool hov = InRect(lmx, lmy, sx, sy, 22.0, 22.0);
        Color sw = (i == 9) ? GpAccent(1.0f) : GpCol(kThemes[i].r, kThemes[i].g, kThemes[i].b, 1.0f);
        FillRoundRect(&g, sx, sy, 22.0f, 22.0f, 6.0f, sw,
            sel ? GpCol(1.f, 1.f, 1.f, 0.98f) : (hov ? GpCol(1.f, 1.f, 1.f, 0.55f) : GpCol(0, 0, 0, 0.4f)),
            sel ? 2.0f : 1.0f);
        TrackTooltip(lmx, lmy, sx, sy, 22.0, 22.0, std::wstring(kThemes[i].name) + L" Theme (Synced across MARS)");
        if (hov && gClickEdge) {
            gThemeIdx = i;
            SaveThemeConfig();
            ShowToast(std::wstring(L"Theme: ") + kThemes[i].name);
        }
    }

    // Sidebar Live Status Telemetry Box
    float statY = 418.0f;
    FillRoundRect(&g, 12.0f, statY, (float)kSideW - 24.0f, 146.0f, 10.0f,
        GpCol(0.05f, 0.05f, 0.085f, 0.90f), GpCol(1.f, 1.f, 1.f, 0.08f), 1.0f);
    DrawTxt(dc, gStats.inGame ? L"IN SEVASTOPOL" : L"MENU / LOADING", 22.0f, statY + 8.0f, 156.0f, 16.0f,
        &fTiny, gStats.inGame ? GpAccent(1.0f, 1.2f) : GpCol(0.65f, 0.68f, 0.78f));

    wchar_t tBuf[128]{};
    _snwprintf_s(tBuf, _countof(tBuf), _TRUNCATE, L"HP: %u / %u", (unsigned)gStats.hp, (unsigned)gStats.maxHp);
    DrawTxt(dc, tBuf, 22.0f, statY + 28.0f, 156.0f, 18.0f, &fSmall, GpCol(0.86f, 0.89f, 0.96f));
    _snwprintf_s(tBuf, _countof(tBuf), _TRUNCATE, L"Alien: %s", gStats.alienTracked ? (std::to_wstring((int)lroundf(gStats.alienDist)) + L"m").c_str() : L"--");
    DrawTxt(dc, tBuf, 22.0f, statY + 48.0f, 156.0f, 18.0f, &fSmallB,
        (gStats.alienTracked && gStats.alienDist < 18.0f) ? GpCol(0.98f, 0.35f, 0.40f) : GpCol(0.86f, 0.89f, 0.96f));
    _snwprintf_s(tBuf, _countof(tBuf), _TRUNCATE, L"Menace: %s", (gStats.menaceVal >= 0.0f) ? (std::to_wstring((int)lroundf(gStats.menaceVal * 100.0f)) + L"%").c_str() : L"--");
    DrawTxt(dc, tBuf, 22.0f, statY + 68.0f, 156.0f, 18.0f, &fSmall, GpCol(0.75f, 0.79f, 0.89f));
    _snwprintf_s(tBuf, _countof(tBuf), _TRUNCATE, L"Torch: %d%% | FOV: %.0f°", (int)lroundf(gStats.torchBat * 100.0f), gStats.fovDeg);
    DrawTxt(dc, tBuf, 22.0f, statY + 88.0f, 156.0f, 18.0f, &fSmall, GpCol(0.75f, 0.79f, 0.89f));
    _snwprintf_s(tBuf, _countof(tBuf), _TRUNCATE, L"NPCs: %d | [%s] Hide", gStats.npcCount, VkToKeyName(gKeyMenu).c_str());
    DrawTxt(dc, tBuf, 22.0f, statY + 112.0f, 156.0f, 18.0f, &fTiny, GpCol(0.55f, 0.59f, 0.70f));

    // Header Title + Drag + Close Button
    DrawTxt(dc, kTabNames[gTab], (float)kSideW + 22.0f, 12.0f, 420.0f, 24.0f, &fTitle, GpCol(0.97f, 0.98f, 1.00f));
    DrawTxt(dc, L"MARS Native x86 Engine Suite  |  Drag header to move window", (float)kSideW + 22.0f, 36.0f, 440.0f, 16.0f, &fSub, GpCol(0.56f, 0.60f, 0.72f));

    if (DrawActionButton(dc, (float)kBaseW - 96.0f, 16.0f, 80.0f, 30.0f, L"Hide [" + VkToKeyName(gKeyMenu) + L"]", false, L"Hide dashboard (Toggle anytime with Menu key)")) {
        SetMarsMenuOpen(false);
    }

    // Two-Column Content Area
    float card1X = (float)kSideW + 20.0f;
    float cardW  = 330.0f;
    float card2X = card1X + cardW + 20.0f;
    float cY     = (float)kTopBarH + 18.0f;
    float cH     = 480.0f;

    if (gTab == 0) {
        // ---- TAB 0: Ghost & Survival ----
        DrawCard(dc, card1X, cY, cardW, cH, L"Ghost & AI Detection");
        float y = cY + 48.0f;
        if (DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f,
            L"True Ghost Mode [" + VkToKeyName(gKeyGhost) + L"]", gGhostMode,
            L"Skips VisibilityManager + zeroes StealthEval noise without touching camera flags")) {
            ShowToast(gGhostMode ? L"True Ghost: ON (Invisible to AI)" : L"True Ghost: OFF");
        }
        y += 36.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Silent Steps / Zero Noise Output", gSilentSteps,
            L"Zeroes AI stealth visibility evaluation (StealthEval) without altering crouch or movement speed"); y += 36.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Zero Xenomorph Grabs (Anti-Kill)", gNoAlienGrabs,
            L"Hooks Alien attack range/grab evaluation to return false against player"); y += 36.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Live Top-Center Threat HUD Banner", gShowThreatHud,
            L"Compact HUD overlay displaying Xenomorph distance & Director Menace % even while menu is closed"); y += 44.0f;

        FillRoundRect(&g, card1X + 14.0f, y, cardW - 28.0f, 84.0f, 8.0f,
            GpCol(0.04f, 0.04f, 0.07f, 0.9f), GpCol(1.f, 1.f, 1.f, 0.08f), 1.0f);
        DrawTxt(dc, L"Note on Scripted Sequences:", card1X + 24.0f, y + 8.0f, cardW - 48.0f, 18.0f, &fSmallB, GpAccent(0.95f));
        DrawTxt(dc, L"Scripted story animations still play normally.", card1X + 24.0f, y + 30.0f, cardW - 48.0f, 18.0f, &fSmall, GpCol(0.70f, 0.74f, 0.84f));
        DrawTxt(dc, L"Disable Ghost if you want Xenomorph chases.", card1X + 24.0f, y + 50.0f, cardW - 48.0f, 18.0f, &fSmall, GpCol(0.70f, 0.74f, 0.84f));

        // Right Card: Survival & God Mode
        DrawCard(dc, card2X, cY, cardW, cH, L"Health & Survival");
        float y2 = cY + 48.0f;
        if (DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"God Mode (Immortal / Block Death)", gGodMode,
            L"Hooks Character::Death (+0x38AFD0), locks HP to MaxHP, clears Downed/Dead flags")) {
            ShowToast(gGodMode ? L"God Mode: ACTIVE" : L"God Mode: OFF");
        }
        y2 += 36.0f;
        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"Auto-Restore Health Continuously", gAutoHeal,
            L"Refills Health back to MaxHP after every hit without blocking scripted events"); y2 += 46.0f;

        if (DrawActionButton(dc, card2X + 12.0f, y2, cardW - 24.0f, 36.0f, L"Instant Full Heal & Clear States", true,
            L"Sets player health to MaxHP and clears knockdown flags immediately")) {
            EnqueueAction(ACT_FULL_HEAL);
        }
        y2 += 48.0f;

        if (DrawActionButton(dc, card2X + 12.0f, y2, cardW - 24.0f, 34.0f, L"Full Refill Gear [" + VkToKeyName(gKeyRefillAll) + L"]", false,
            L"Restores Flashlight battery to 100% and refills active weapon magazine")) {
            EnqueueAction(ACT_REFILL_GEAR);
        }
        y2 += 56.0f;
        _snwprintf_s(tBuf, _countof(tBuf), _TRUNCATE, L"Player HP: %u / %u", (unsigned)gStats.hp, (unsigned)gStats.maxHp);
        DrawTxt(dc, tBuf, card2X + 16.0f, y2, cardW - 32.0f, 20.0f, &fSmallB, GpCol(0.88f, 0.91f, 0.98f));
        DrawTxt(dc, L"Tip: Combine Ghost + Zero Grabs for safe exploration.", card2X + 16.0f, y2 + 24.0f, cardW - 32.0f, 20.0f, &fSmall, GpCol(0.60f, 0.64f, 0.76f));
    }
    else if (gTab == 1) {
        // ---- TAB 1: Director & ESP ----
        DrawCard(dc, card1X, cY, cardW, cH, L"DX11 3D ESP Overlay");
        float y = cY + 48.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Xenomorph ESP (Live + Vent Tracker)", gEspAlien,
            L"Draws red corner box on Xenomorph and falls back to Motion Tracker signal when in vents"); y += 32.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Hostile NPCs ESP (Androids / Enemies)", gEspHostile,
            L"Draws amber/orange boxes on hostile entities based on game Alliance Matrix"); y += 32.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Neutral / Civilian NPC ESP", gEspFriendly,
            L"Draws cyan boxes on allied or non-hostile survivors"); y += 32.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Objective ESP (3D Marker + Mission HUD)", gEspObjective,
            L"Projects 3D diamond markers on active Objectives & Exit plus mission tracker on top HUD"); y += 32.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Off-Screen Objective Compass Arrow", gEspObjArrow,
            L"Shows directional compass indicator + up/down floor hint toward your nearest objective"); y += 32.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Draw Bottom Snaplines", gEspSnaplines,
            L"Draws screen-center lines to tracked threats"); y += 32.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Show Health Bars on Entities", gEspHpBars,
            L"Displays health percentage bar alongside ESP bounding boxes"); y += 32.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Off-Screen Xenomorph Edge Indicator", gEspTrackerArrow,
            L"Shows screen-edge directional indicator when the Xenomorph is behind or beside you"); y += 38.0f;

        _snwprintf_s(tBuf, _countof(tBuf), _TRUNCATE, L"%.0fm", gEspMaxDist);
        DrawSliderRow(dc, 1, card1X + 12.0f, y, cardW - 24.0f, L"Max ESP Draw Distance", gEspMaxDist, 15.0f, 150.0f, tBuf,
            L"Maximum distance in meters to project 3D boxes and labels");

        // Right Card: AI Director & Menace
        DrawCard(dc, card2X, cY, cardW, cH, L"AI Director & Menace Gauge");
        float y2 = cY + 48.0f;
        FillRoundRect(&g, card2X + 12.0f, y2, cardW - 24.0f, 68.0f, 8.0f,
            GpCol(0.04f, 0.04f, 0.07f, 0.9f), GpCol(1.f, 1.f, 1.f, 0.08f), 1.0f);
        _snwprintf_s(tBuf, _countof(tBuf), _TRUNCATE, L"Xenomorph: %s   |   Tracked NPCs: %d",
            gStats.alienTracked ? (std::to_wstring((int)lroundf(gStats.alienDist)) + L" meters").c_str() : L"Not Detected",
            gStats.npcCount);
        DrawTxt(dc, tBuf, card2X + 22.0f, y2 + 12.0f, cardW - 44.0f, 20.0f, &fSmallB, GpCol(0.95f, 0.97f, 1.00f));
        _snwprintf_s(tBuf, _countof(tBuf), _TRUNCATE, L"Director Menace Gauge: %s",
            (gStats.menaceVal >= 0.0f) ? (std::to_wstring((int)lroundf(gStats.menaceVal * 100.0f)) + L"%").c_str() : L"Waiting for AI...");
        DrawTxt(dc, tBuf, card2X + 22.0f, y2 + 38.0f, cardW - 44.0f, 20.0f, &fSmall, GpAccent(0.95f, 1.2f));
        y2 += 82.0f;

        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"Lock Menace Gauge to Zero", gZeroMenace,
            L"Keeps Director Menace gauge locked at 0.0 continuously"); y2 += 36.0f;
        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"Override Menace with Custom Slider", gCustomMenaceOn,
            L"Writes custom Menace gauge value (0.00 = calm, 1.00 = peak pressure)"); y2 += 42.0f;

        _snwprintf_s(tBuf, _countof(tBuf), _TRUNCATE, L"%.2f", gCustomMenace);
        DrawSliderRow(dc, 2, card2X + 12.0f, y2, cardW - 24.0f, L"Target Menace Value", gCustomMenace, 0.0f, 1.0f, tBuf,
            L"Custom Menace level applied when Override Menace is enabled"); y2 += 54.0f;

        if (DrawActionButton(dc, card2X + 12.0f, y2, cardW - 24.0f, 34.0f, L"Reset Menace Gauge Once", true,
            L"Immediately zeros [MenaceMgr+0x1E0]+0x6C")) {
            EnqueueAction(ACT_RESET_MENACE_ONCE);
        }
    }
    else if (gTab == 2) {
        // ---- TAB 2: Fly & Waypoints ----
        DrawCard(dc, card1X, cY, cardW, cH, L"No-Clip & Free-Fly Movement");
        float y = cY + 48.0f;
        if (DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f,
            L"No-Clip / Free-Fly [" + VkToKeyName(gKeyNoclip) + L"]", gNoclip,
            L"Disables Havok physics & CharUpdate gravity via PhysToggle/CollisionStep hooks for true wall-phasing flight")) {
            ShowToast(gNoclip ? L"No-Clip Fly: ON (Close menu to fly)" : L"No-Clip Fly: OFF (Collision restored)");
        }
        y += 42.0f;

        _snwprintf_s(tBuf, _countof(tBuf), _TRUNCATE, L"%.1f m/s", gFlySpeed);
        DrawSliderRow(dc, 3, card1X + 12.0f, y, cardW - 24.0f, L"Free-Fly Speed", gFlySpeed, 2.0f, 45.0f, tBuf,
            L"Movement speed while No-Clip is active (Hold SHIFT for 2.5x boost)"); y += 54.0f;

        if (DrawActionButton(dc, card1X + 12.0f, y, cardW - 24.0f, 34.0f, L"Blink Forward +3.5m (Phase Walls)", true,
            L"Teleports 3.5 meters in camera look direction to pass through locked doors/grates")) {
            EnqueueAction(ACT_BLINK_FWD);
        }
        y += 44.0f;
        if (DrawActionButton(dc, card1X + 12.0f, y, cardW - 24.0f, 34.0f, L"Unstuck Nudge +1.5m Up", false,
            L"Raises player +1.5m vertically to get out of geometry")) {
            EnqueueAction(ACT_NUDGE_UP);
        }
        y += 52.0f;

        FillRoundRect(&g, card1X + 12.0f, y, cardW - 24.0f, 76.0f, 8.0f,
            GpCol(0.04f, 0.04f, 0.07f, 0.9f), GpCol(1.f, 1.f, 1.f, 0.08f), 1.0f);
        DrawTxt(dc, L"Fly Controls (When Menu Hidden):", card1X + 22.0f, y + 8.0f, cardW - 44.0f, 18.0f, &fSmallB, GpAccent(0.95f));
        DrawTxt(dc, L"W / A / S / D  - Fly Camera-Relative", card1X + 22.0f, y + 30.0f, cardW - 44.0f, 16.0f, &fSmall, GpCol(0.75f, 0.79f, 0.89f));
        DrawTxt(dc, L"SPACE / CTRL / C - Ascend / Descend (SHIFT 2.5x)", card1X + 22.0f, y + 48.0f, cardW - 44.0f, 16.0f, &fSmall, GpCol(0.75f, 0.79f, 0.89f));

        // Right Card: Waypoints & Coordinates
        DrawCard(dc, card2X, cY, cardW, cH, L"Waypoints & Live Coordinates");
        float y2 = cY + 48.0f;
        FillRoundRect(&g, card2X + 12.0f, y2, cardW - 24.0f, 74.0f, 8.0f,
            GpCol(0.04f, 0.04f, 0.07f, 0.9f), GpCol(1.f, 1.f, 1.f, 0.08f), 1.0f);
        DrawTxt(dc, L"CURRENT PLAYER POSITION", card2X + 22.0f, y2 + 8.0f, cardW - 44.0f, 16.0f, &fTiny, GpCol(0.55f, 0.59f, 0.70f));
        _snwprintf_s(tBuf, _countof(tBuf), _TRUNCATE, L"X: %.2f   Y: %.2f   Z: %.2f", gStats.px, gStats.py, gStats.pz);
        DrawTxt(dc, tBuf, card2X + 22.0f, y2 + 28.0f, cardW - 44.0f, 20.0f, &fSmallB, GpCol(0.96f, 0.98f, 1.00f));
        _snwprintf_s(tBuf, _countof(tBuf), _TRUNCATE, L"Facing Yaw: %.2f rad", gStats.yaw);
        DrawTxt(dc, tBuf, card2X + 22.0f, y2 + 48.0f, cardW - 44.0f, 18.0f, &fSmall, GpCol(0.70f, 0.74f, 0.84f));
        y2 += 90.0f;

        if (DrawActionButton(dc, card2X + 12.0f, y2, cardW - 24.0f, 36.0f, L"Save Current Location as Waypoint", true,
            L"Stores current XYZ position & facing yaw in memory")) {
            EnqueueAction(ACT_SAVE_WP);
        }
        y2 += 46.0f;
        if (DrawActionButton(dc, card2X + 12.0f, y2, cardW - 24.0f, 36.0f,
            L"Teleport to Waypoint [" + VkToKeyName(gKeyTeleportWp) + L"]", false,
            L"Calls Character::SetPosition (+0x3C6330) to return to saved coordinates")) {
            EnqueueAction(ACT_LOAD_WP);
        }
        y2 += 52.0f;

        FillRoundRect(&g, card2X + 12.0f, y2, cardW - 24.0f, 54.0f, 8.0f,
            GpCol(0.04f, 0.04f, 0.07f, 0.9f), GpCol(1.f, 1.f, 1.f, 0.08f), 1.0f);
        DrawTxt(dc, L"SAVED WAYPOINT", card2X + 22.0f, y2 + 8.0f, cardW - 44.0f, 16.0f, &fTiny, GpCol(0.55f, 0.59f, 0.70f));
        if (gHasWaypoint) {
            _snwprintf_s(tBuf, _countof(tBuf), _TRUNCATE, L"%.2f, %.2f, %.2f", gWaypoint[0], gWaypoint[1], gWaypoint[2]);
            DrawTxt(dc, tBuf, card2X + 22.0f, y2 + 26.0f, cardW - 44.0f, 20.0f, &fSmallB, GpAccent(0.95f, 1.2f));
        } else {
            DrawTxt(dc, L"No waypoint saved yet", card2X + 22.0f, y2 + 26.0f, cardW - 44.0f, 20.0f, &fSmall, GpCol(0.60f, 0.64f, 0.74f));
        }
    }
    else if (gTab == 3) {
        // ---- TAB 3: Gear & Camera ----
        DrawCard(dc, card1X, cY, cardW, cH, L"Weapons, Torch & Inventory");
        float y = cY + 48.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Infinite Ammo & Flamethrower Fuel", gInfAmmo,
            L"Hooks WeaponConsumeAmmo (+0x3A06F0) and keeps active magazine full (no reload needed)"); y += 34.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Infinite Flashlight Battery & No Flicker", gInfTorch,
            L"Hooks SetTorchBattery (+0x373C10) locking battery to 100% and clearing flicker flag"); y += 34.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Unlimited Medkits & Throwables", gInfItems,
            L"Hooks player InvConsumeItem (+0x38DEA0) so flares, noisemakers, molotovs & medkits never deplete"); y += 34.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Free Crafting (Craft With 0 Items / Scrap)", gFreeCraft,
            L"Allows crafting & quick-crafting unlocked blueprints with 0 ingredients or Scrap without consuming items"); y += 44.0f;

        if (DrawActionButton(dc, card1X + 12.0f, y, cardW - 24.0f, 36.0f,
            L"Instant Recharge Torch & Clip [" + VkToKeyName(gKeyRefillAll) + L"]", true,
            L"Tops up flashlight battery and active weapon magazine immediately")) {
            EnqueueAction(ACT_REFILL_GEAR);
        }
        y += 54.0f;

        FillRoundRect(&g, card1X + 12.0f, y, cardW - 24.0f, 64.0f, 8.0f,
            GpCol(0.04f, 0.04f, 0.07f, 0.9f), GpCol(1.f, 1.f, 1.f, 0.08f), 1.0f);
        _snwprintf_s(tBuf, _countof(tBuf), _TRUNCATE, L"Flashlight Charge: %d%%", (int)lroundf(gStats.torchBat * 100.0f));
        DrawTxt(dc, tBuf, card1X + 22.0f, y + 10.0f, cardW - 44.0f, 20.0f, &fSmallB, GpCol(0.95f, 0.97f, 1.00f));
        _snwprintf_s(tBuf, _countof(tBuf), _TRUNCATE, L"Last Weapon Clip: %d / %d", gStats.clipAmmo, gStats.clipMax);
        DrawTxt(dc, tBuf, card1X + 22.0f, y + 34.0f, cardW - 44.0f, 20.0f, &fSmall, GpCol(0.75f, 0.79f, 0.89f));

        // Right Card: Camera & Visuals
        DrawCard(dc, card2X, cY, cardW, cH, L"Uncapped Camera & Stability");
        float y2 = cY + 48.0f;
        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"Uncapped Custom FOV Override", gCustomFovOn,
            L"Hooks player camera projection (+0x583A30) & syncs frustum culling FOV up to 105° vertical (~134° horiz)"); y2 += 42.0f;
        _snwprintf_s(tBuf, _countof(tBuf), _TRUNCATE, L"%.0f°", gCustomFov);
        DrawSliderRow(dc, 4, card2X + 12.0f, y2, cardW - 24.0f, L"Field of View (Degrees)", gCustomFov, 47.0f, 105.0f, tBuf,
            L"Adjust vertical camera Field of View (47 to 105 degrees)"); y2 += 50.0f;

        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"Zero Camera Shake / Stumble", gNoCamShake,
            L"Hooks CamShake (+0x02A600) and CamShake_Char (+0x37A1A0) removing explosion/footstep screen shake"); y2 += 48.0f;

        if (DrawActionButton(dc, card2X + 12.0f, y2, cardW - 24.0f, 32.0f, L"Reset FOV to 75° Default", false,
            L"Resets FOV slider to 75°")) {
            gCustomFov = 75.0f;
            gUiDirty = true;
        }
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
            { L"Toggle MARS Menu",         &gKeyMenu },
            { L"Toggle Ghost Mode",        &gKeyGhost },
            { L"Toggle No-Clip / Fly",     &gKeyNoclip },
            { L"Recharge Torch & Clip",    &gKeyRefillAll },
            { L"Teleport to Waypoint",     &gKeyTeleportWp },
            { L"Clean Unload DLL",         &gKeyUnload },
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
        _snwprintf_s(tBuf, _countof(tBuf), _TRUNCATE, L"%d%%", (int)lroundf(gMenuAlpha * 100.0f));
        DrawSliderRow(dc, 9, card2X + 12.0f, y2, cardW - 24.0f, L"Obsidian Glass Opacity", gMenuAlpha, 0.50f, 0.98f, tBuf); y2 += 44.0f;
        _snwprintf_s(tBuf, _countof(tBuf), _TRUNCATE, L"%.0f%%", gUiScale * 100.0f);
        DrawSliderRow(dc, 10, card2X + 12.0f, y2, cardW - 24.0f, L"Menu UI Scale", gUiScale, 0.80f, 1.50f, tBuf); y2 += 48.0f;

        if (DrawActionButton(dc, card2X + 12.0f, y2, cardW - 24.0f, 34.0f, L"Safely Unload MARS_AlienIso.dll", false,
            L"Restores all x86 detours, physics flags, WndProc, DXGI & ejects DLL cleanly")) {
            gUnloadRequested = true;
        }
    }

    // Tooltip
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

    // Toast
    if (GetTickCount64() < gToastUntil && !gToastText.empty()) {
        RectF tm;
        g.MeasureString(gToastText.c_str(), -1, &fSmallB, PointF(0, 0), &tm);
        float tw = std::min(460.0f, tm.Width + 28.0f);
        float tx = (float)kBaseW - tw - 20.0f;
        float ty = (float)kBaseH - 38.0f;
        FillRoundRect(&g, tx, ty, tw, 26.0f, 8.0f, GpAccent(0.28f), GpAccent(0.92f), 1.0f);
        DrawTxt(dc, gToastText, tx + 12.0f, ty, tw - 24.0f, 26.0f, &fSmallB, GpCol(1.f, 1.f, 1.f), StringAlignmentCenter);
    }

    // Crisp Software Cursor Arrow so mouse pointer is always visible over Raw Input games
    if (lmx >= 0.0 && lmy >= 0.0 && lmx <= kBaseW && lmy <= kBaseH) {
        float cx = (float)lmx, cy = (float)lmy;
        PointF pts[4] = {
            { cx, cy },
            { cx + 13.0f, cy + 8.0f },
            { cx + 5.5f,  cy + 9.0f },
            { cx + 2.0f,  cy + 15.5f }
        };
        SolidBrush curFill(GpCol(1.0f, 1.0f, 1.0f, 0.96f));
        Pen curPen(GpAccent(1.0f, 1.2f), 1.4f);
        g.FillPolygon(&curFill, pts, 4);
        g.DrawPolygon(&curPen, pts, 4);
    }

    g.ResetClip();
    Pen rim(GpCol(1.f, 1.f, 1.f, 0.14f), 1.2f);
    g.DrawPath(&rim, &winClip);
}

// ============================================================================
// DX11 GPU-BATCHED OVERLAY, FONT ATLAS & 3D ESP PROJECTION
// ============================================================================
struct OverlayVertex {
    float x, y;
    float u, v;
    float r, g, b, a;
};

struct GlyphMetrics {
    float u0, v0, u1, v1;
    float w, h;
};

static constexpr int   kAtlasW    = 256;
static constexpr int   kAtlasH    = 128;
static constexpr float kWhiteU    = 253.5f / (float)kAtlasW;
static constexpr float kWhiteV    = 125.5f / (float)kAtlasH;
static constexpr size_t kMaxVerts = 12288;

static GlyphMetrics            gGlyphs[128]{};
static ID3D11Device*           gD3DDev    = nullptr;
static ID3D11DeviceContext*    gD3DCtx    = nullptr;
static ID3D11RenderTargetView* gMainRTV   = nullptr;
static ID3D11Texture2D*        gMainBB    = nullptr;
static ID3D11Texture2D*        gMenuTex   = nullptr;
static ID3D11ShaderResourceView* gMenuSRV = nullptr;
static ID3D11Texture2D*        gFontTex   = nullptr;
static ID3D11ShaderResourceView* gFontSRV = nullptr;
static ID3D11VertexShader*     gVS        = nullptr;
static ID3D11PixelShader*      gPS        = nullptr;
static ID3D11InputLayout*      gInputLay  = nullptr;
static ID3D11Buffer*           gDynVB     = nullptr;
static ID3D11SamplerState*     gSampler   = nullptr;
static ID3D11BlendState*       gBlendState= nullptr;
static ID3D11RasterizerState*  gRastState = nullptr;
static ID3D11DepthStencilState*gDepthState= nullptr;

static std::vector<OverlayVertex> gOverlayVerts;

static void ReleaseRenderTarget()
{
    if (gMainRTV) { gMainRTV->Release(); gMainRTV = nullptr; }
    if (gMainBB)  { gMainBB->Release();  gMainBB  = nullptr; }
}

static void ReleaseD3DResources()
{
    ReleaseRenderTarget();
    if (gDepthState){ gDepthState->Release(); gDepthState= nullptr; }
    if (gRastState) { gRastState->Release();  gRastState = nullptr; }
    if (gBlendState){ gBlendState->Release(); gBlendState= nullptr; }
    if (gSampler)   { gSampler->Release();    gSampler   = nullptr; }
    if (gDynVB)     { gDynVB->Release();      gDynVB     = nullptr; }
    if (gInputLay)  { gInputLay->Release();   gInputLay  = nullptr; }
    if (gPS)        { gPS->Release();         gPS        = nullptr; }
    if (gVS)        { gVS->Release();         gVS        = nullptr; }
    if (gFontSRV)   { gFontSRV->Release();    gFontSRV   = nullptr; }
    if (gFontTex)   { gFontTex->Release();    gFontTex   = nullptr; }
    if (gMenuSRV)   { gMenuSRV->Release();    gMenuSRV   = nullptr; }
    if (gMenuTex)   { gMenuTex->Release();    gMenuTex   = nullptr; }
    if (gD3DCtx)    { gD3DCtx->Release();     gD3DCtx    = nullptr; }
    if (gD3DDev)    { gD3DDev->Release();     gD3DDev    = nullptr; }
}

static bool BuildFontAtlas(ID3D11Device* dev)
{
    std::vector<uint8_t> buf(kAtlasW * kAtlasH * 4, 0);
    // Fill transparent white so bilinear filtering produces zero dark halo
    for (int i = 0; i < kAtlasW * kAtlasH; i++) {
        buf[i * 4 + 0] = 255; buf[i * 4 + 1] = 255; buf[i * 4 + 2] = 255; buf[i * 4 + 3] = 0;
    }

    {
        Bitmap bmp(kAtlasW, kAtlasH, kAtlasW * 4, PixelFormat32bppARGB, buf.data());
        Graphics g(&bmp);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        FontFamily ff(L"Segoe UI");
        Font fnt(&ff, 13.0f, FontStyleBold, UnitPixel);
        SolidBrush white(Color(255, 255, 255, 255));
        StringFormat fmt;
        fmt.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsMeasureTrailingSpaces);

        float cx = 2.0f, cy = 2.0f, rowH = 16.0f;
        for (int ch = 32; ch < 127; ch++) {
            wchar_t ws[2] = { (wchar_t)ch, 0 };
            RectF box{};
            g.MeasureString(ws, 1, &fnt, PointF(0.0f, 0.0f), &fmt, &box);
            float gw = std::max(4.0f, box.Width);
            if (ch == ' ') gw = 4.5f;
            if (cx + gw + 2.0f >= kAtlasW - 10) {
                cx = 2.0f;
                cy += rowH;
            }
            if (cy + rowH >= kAtlasH) break;
            g.DrawString(ws, 1, &fnt, PointF(cx, cy), &fmt, &white);
            gGlyphs[ch].u0 = cx / (float)kAtlasW;
            gGlyphs[ch].v0 = cy / (float)kAtlasH;
            gGlyphs[ch].u1 = (cx + gw) / (float)kAtlasW;
            gGlyphs[ch].v1 = (cy + 15.0f) / (float)kAtlasH;
            gGlyphs[ch].w  = gw * 0.78f;
            gGlyphs[ch].h  = 15.0f;
            cx += ceilf(gw) + 2.0f;
        }
    }

    // Put solid 4x4 opaque white block at bottom-right for solid lines/rects
    for (int py = 123; py < 128; py++) {
        for (int px = 251; px < 256; px++) {
            size_t idx = ((size_t)py * kAtlasW + (size_t)px) * 4;
            buf[idx + 0] = 255; buf[idx + 1] = 255; buf[idx + 2] = 255; buf[idx + 3] = 255;
        }
    }

    D3D11_TEXTURE2D_DESC td{};
    td.Width = kAtlasW; td.Height = kAtlasH; td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{ buf.data(), (UINT)(kAtlasW * 4), 0 };
    if (FAILED(dev->CreateTexture2D(&td, &init, &gFontTex))) return false;
    if (FAILED(dev->CreateShaderResourceView(gFontTex, nullptr, &gFontSRV))) return false;
    return true;
}

static bool InitD3DOverlay(IDXGISwapChain* sc)
{
    if (gD3DDev) return true;
    if (!sc || FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&gD3DDev)) || !gD3DDev) return false;
    gD3DDev->GetImmediateContext(&gD3DCtx);
    if (!gD3DCtx) { ReleaseD3DResources(); return false; }

    static const char* kVS =
        "struct VS_IN { float2 pos : POSITION; float2 uv : TEXCOORD0; float4 col : COLOR0; };\n"
        "struct PS_IN { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; float4 col : COLOR0; };\n"
        "PS_IN main(VS_IN i) { PS_IN o; o.pos = float4(i.pos, 0.0f, 1.0f); o.uv = i.uv; o.col = i.col; return o; }\n";
    static const char* kPS =
        "Texture2D tex0 : register(t0);\n"
        "SamplerState smp0 : register(s0);\n"
        "struct PS_IN { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; float4 col : COLOR0; };\n"
        "float4 main(PS_IN i) : SV_Target { return tex0.Sample(smp0, i.uv) * i.col; }\n";

    ID3DBlob* vsBlob = nullptr; ID3DBlob* psBlob = nullptr; ID3DBlob* err = nullptr;
    if (FAILED(D3DCompile(kVS, strlen(kVS), nullptr, nullptr, nullptr, "main", "vs_4_0", 0, 0, &vsBlob, &err))) {
        if (err) { MarsLog("[DX11] VS Err: %s", (const char*)err->GetBufferPointer()); err->Release(); }
        ReleaseD3DResources(); return false;
    }
    if (FAILED(D3DCompile(kPS, strlen(kPS), nullptr, nullptr, nullptr, "main", "ps_4_0", 0, 0, &psBlob, &err))) {
        if (err) { MarsLog("[DX11] PS Err: %s", (const char*)err->GetBufferPointer()); err->Release(); }
        vsBlob->Release(); ReleaseD3DResources(); return false;
    }

    gD3DDev->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &gVS);
    gD3DDev->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &gPS);

    D3D11_INPUT_ELEMENT_DESC lay[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 8,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    gD3DDev->CreateInputLayout(lay, 3, vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &gInputLay);
    vsBlob->Release(); psBlob->Release();

    if (!gVS || !gPS || !gInputLay) { ReleaseD3DResources(); return false; }

    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = (UINT)(kMaxVerts * sizeof(OverlayVertex));
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(gD3DDev->CreateBuffer(&bd, nullptr, &gDynVB))) { ReleaseD3DResources(); return false; }

    D3D11_TEXTURE2D_DESC td{};
    td.Width = kBaseW; td.Height = kBaseH; td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DYNAMIC;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(gD3DDev->CreateTexture2D(&td, nullptr, &gMenuTex))) { ReleaseD3DResources(); return false; }
    if (FAILED(gD3DDev->CreateShaderResourceView(gMenuTex, nullptr, &gMenuSRV))) { ReleaseD3DResources(); return false; }

    if (!BuildFontAtlas(gD3DDev)) { ReleaseD3DResources(); return false; }

    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    gD3DDev->CreateSamplerState(&sd, &gSampler);

    D3D11_BLEND_DESC bld{};
    bld.RenderTarget[0].BlendEnable = TRUE;
    bld.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    bld.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bld.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bld.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bld.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bld.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bld.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    gD3DDev->CreateBlendState(&bld, &gBlendState);

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_NONE; rd.ScissorEnable = FALSE; rd.DepthClipEnable = TRUE;
    gD3DDev->CreateRasterizerState(&rd, &gRastState);

    D3D11_DEPTH_STENCIL_DESC dsd{};
    dsd.DepthEnable = FALSE; dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    gD3DDev->CreateDepthStencilState(&dsd, &gDepthState);

    return true;
}

static inline void PxToNdc(float px, float py, float& nx, float& ny)
{
    nx = (px / (float)std::max(1, gViewportW)) * 2.0f - 1.0f;
    ny = 1.0f - (py / (float)std::max(1, gViewportH)) * 2.0f;
}

static void PushQuadUv(float x0, float y0, float x1, float y1,
                       float u0, float v0, float u1, float v1,
                       float r, float g, float b, float a)
{
    if (gOverlayVerts.size() + 6 > kMaxVerts) return;
    float nx0, ny0, nx1, ny1;
    PxToNdc(x0, y0, nx0, ny0);
    PxToNdc(x1, y1, nx1, ny1);
    gOverlayVerts.push_back({ nx0, ny0, u0, v0, r, g, b, a });
    gOverlayVerts.push_back({ nx1, ny0, u1, v0, r, g, b, a });
    gOverlayVerts.push_back({ nx0, ny1, u0, v1, r, g, b, a });
    gOverlayVerts.push_back({ nx1, ny0, u1, v0, r, g, b, a });
    gOverlayVerts.push_back({ nx1, ny1, u1, v1, r, g, b, a });
    gOverlayVerts.push_back({ nx0, ny1, u0, v1, r, g, b, a });
}

static void PushSolidRect(float x, float y, float w, float h, float r, float g, float b, float a)
{
    PushQuadUv(x, y, x + w, y + h, kWhiteU, kWhiteV, kWhiteU, kWhiteV, r, g, b, a);
}

static void PushLine(float x0, float y0, float x1, float y1, float thick, float r, float g, float b, float a)
{
    if (gOverlayVerts.size() + 6 > kMaxVerts) return;
    float dx = x1 - x0, dy = y1 - y0;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.5f) return;
    float px = (-dy / len) * (thick * 0.5f);
    float py = (dx / len) * (thick * 0.5f);

    float ax, ay, bx, by, cx, cy, ex, ey;
    PxToNdc(x0 + px, y0 + py, ax, ay);
    PxToNdc(x1 + px, y1 + py, bx, by);
    PxToNdc(x1 - px, y1 - py, cx, cy);
    PxToNdc(x0 - px, y0 - py, ex, ey);
    gOverlayVerts.push_back({ ax, ay, kWhiteU, kWhiteV, r, g, b, a });
    gOverlayVerts.push_back({ bx, by, kWhiteU, kWhiteV, r, g, b, a });
    gOverlayVerts.push_back({ cx, cy, kWhiteU, kWhiteV, r, g, b, a });
    gOverlayVerts.push_back({ ax, ay, kWhiteU, kWhiteV, r, g, b, a });
    gOverlayVerts.push_back({ cx, cy, kWhiteU, kWhiteV, r, g, b, a });
    gOverlayVerts.push_back({ ex, ey, kWhiteU, kWhiteV, r, g, b, a });
}

static float MeasureEspText(const char* txt)
{
    float w = 0.0f;
    for (const char* p = txt; p && *p; p++) {
        uint8_t c = (uint8_t)*p;
        if (c >= 32 && c < 127) w += gGlyphs[c].w;
    }
    return w;
}

static void PushEspText(float x, float y, const char* txt, float r, float g, float b, float a)
{
    float cur = x;
    for (const char* p = txt; p && *p; p++) {
        uint8_t c = (uint8_t)*p;
        if (c < 32 || c >= 127) continue;
        const auto& gm = gGlyphs[c];
        if (c != ' ') {
            PushQuadUv(cur + 1.0f, y + 1.0f, cur + gm.w + 1.0f, y + gm.h + 1.0f,
                gm.u0, gm.v0, gm.u1, gm.v1, 0.0f, 0.0f, 0.0f, a * 0.85f);
            PushQuadUv(cur, y, cur + gm.w, y + gm.h,
                gm.u0, gm.v0, gm.u1, gm.v1, r, g, b, a);
        }
        cur += gm.w;
    }
}

static void PushCornerBox(float x, float y, float w, float h, float r, float g, float b, float a)
{
    float cw = std::max(5.0f, w * 0.25f);
    float ch = std::max(5.0f, h * 0.22f);
    float t  = 1.8f;
    // Top-left
    PushSolidRect(x, y, cw, t, r, g, b, a);
    PushSolidRect(x, y, t, ch, r, g, b, a);
    // Top-right
    PushSolidRect(x + w - cw, y, cw, t, r, g, b, a);
    PushSolidRect(x + w - t, y, t, ch, r, g, b, a);
    // Bottom-left
    PushSolidRect(x, y + h - t, cw, t, r, g, b, a);
    PushSolidRect(x, y + h - ch, t, ch, r, g, b, a);
    // Bottom-right
    PushSolidRect(x + w - cw, y + h - t, cw, t, r, g, b, a);
    PushSolidRect(x + w - t, y + h - ch, t, ch, r, g, b, a);
}

static void PushEspDiamond(float cx, float cy, float sz, float r, float g, float b, float a)
{
    PushLine(cx, cy - sz, cx + sz, cy, 2.0f, r, g, b, a);
    PushLine(cx + sz, cy, cx, cy + sz, 2.0f, r, g, b, a);
    PushLine(cx, cy + sz, cx - sz, cy, 2.0f, r, g, b, a);
    PushLine(cx - sz, cy, cx, cy - sz, 2.0f, r, g, b, a);
    PushSolidRect(cx - 2.5f, cy - 2.5f, 5.0f, 5.0f, r, g, b, a);
}

static bool ProjectWorldToScreen(const float right[3], const float up[3], const float fwd[3], const float camPos[3],
                                 float m00, float m11, const float wp[3], float& sx, float& sy, float& outVx, float& outVz)
{
    float dx = wp[0] - camPos[0];
    float dy = wp[1] - camPos[1];
    float dz = wp[2] - camPos[2];

    float vx = dx * right[0] + dy * right[1] + dz * right[2];
    float vy = dx * up[0]    + dy * up[1]    + dz * up[2];
    float vz = dx * fwd[0]   + dy * fwd[1]   + dz * fwd[2];
    outVx = vx;
    outVz = vz;

    if (vz <= 0.10f) return false;
    float ndcX = (vx / vz) * m00;
    float ndcY = (vy / vz) * m11;
    sx = (ndcX * 0.5f + 0.5f) * (float)gViewportW;
    sy = (0.5f - ndcY * 0.5f) * (float)gViewportH;
    return true;
}

static void DrawOffscreenIndicator(const float right[3], const float up[3], const float fwd[3], const float cpos[3],
                                   float m00, float m11, const float targetPos[3],
                                   float rxFrac, float ryFrac, const char* label, float r, float g, float b)
{
    float dx = targetPos[0] - cpos[0];
    float dy = targetPos[1] - cpos[1];
    float dz = targetPos[2] - cpos[2];
    float vx = dx * right[0] + dy * right[1] + dz * right[2];
    float vy = dx * up[0]    + dy * up[1]    + dz * up[2];
    float vz = dx * fwd[0]   + dy * fwd[1]   + dz * fwd[2];

    float ux = 0.0f, uy = 0.0f;
    if (vz > 0.05f) {
        // Target is ahead of camera plane but outside screen bounds: align strictly with crosshair-to-target ray
        ux = (vx / vz) * m00;
        uy = -(vy / vz) * m11;
    } else {
        // Target is at side or behind camera: keep left/right exact and steer smoothly to bottom edge when behind
        ux = vx * std::max(m00, 0.5f);
        uy = (-vz) - vy * 0.25f;
        if (fabsf(ux) < 0.02f && fabsf(uy) < 0.02f) uy = 1.0f;
    }

    float mag = sqrtf(ux * ux + uy * uy);
    if (mag < 0.0001f) { ux = 0.0f; uy = 1.0f; mag = 1.0f; }
    ux /= mag;
    uy /= mag;

    float cx = (float)gViewportW * 0.5f;
    float cy = (float)gViewportH * 0.5f;
    float bw = std::max(88.0f, MeasureEspText(label) + 16.0f);
    float bh = 22.0f;
    float ix = std::clamp(cx + ux * (cx * rxFrac), bw * 0.5f + 16.0f, (float)gViewportW - bw * 0.5f - 16.0f);
    float iy = std::clamp(cy + uy * (cy * ryFrac), bh * 0.5f + 56.0f, (float)gViewportH - bh * 0.5f - 16.0f);

    float tipX = ix + ux * (bw * 0.5f + 8.0f) * fabsf(ux) + ux * 10.0f * (1.0f - fabsf(ux));
    float tipY = iy + uy * 18.0f;
    PushLine(ix + ux * 6.0f, iy + uy * 6.0f, tipX, tipY, 2.2f, r, g, b, 0.96f);

    PushSolidRect(ix - bw * 0.5f, iy - bh * 0.5f, bw, bh, r * 0.08f, g * 0.08f, b * 0.08f, 0.86f);
    PushSolidRect(ix - bw * 0.5f, iy - bh * 0.5f, bw, 2.0f, r, g, b, 0.96f);
    PushEspText(ix - MeasureEspText(label) * 0.5f, iy - 6.5f, label, r, g, b, 0.98f);
}

static void GatherTelemetryAndBuildEspVerts()
{
    gOverlayVerts.clear();

    uintptr_t ply = GetPlayerChar();
    gStats.inGame = (ply != 0);
    gStats.menaceVal = gLiveMenace.load();

    if (ply) {
        SafeRead(ply + 0x70, gStats.px);
        SafeRead(ply + 0x74, gStats.py);
        SafeRead(ply + 0x78, gStats.pz);
        SafeRead(ply + 0x174, gStats.yaw);
        SafeRead(ply + 0x33C, gStats.hp);
        SafeRead(ply + 0x33E, gStats.maxHp);
    } else {
        gStats.hp = 0; gStats.maxHp = 0;
    }

    uintptr_t eq = GetEquipMgrPtr();
    if (eq) SafeRead(eq + 0x3D20, gStats.torchBat);

    uintptr_t wpn = gLastWpnPtr.load();
    if (wpn) {
        SafeRead(wpn + 0xE0, gStats.clipAmmo);
        SafeRead(wpn + 0xEC, gStats.clipMax);
    }

    uintptr_t cam = GetActiveCameraPtr();
    if (gExeBase) SafeRead(gExeBase + Offsets::gFovRenderA, gStats.fovDeg);
    else if (cam) SafeRead(cam + 0xE0, gStats.fovDeg);

    // Closest tracked Xenomorph (from live Character* list, including while withdrawn into vents)
    uintptr_t alienChar = gAlienCharPtr.load();
    float bestAlienDist = 9999.0f;
    bool  alienTracked  = false;
    float alienWorld[3]{};

    float right[3]{}, up[3]{}, fwd[3]{}, cpos[3]{}, m00 = 1.0f, m11 = 1.0f;
    bool camValid = ReadCameraBasis(cam, right, up, fwd, cpos, m00, m11);

    uintptr_t cm = GetCharMgrPtr();
    uintptr_t allyTbl = GetAllianceTablePtr();
    uint32_t plyAlly = 0;
    if (ply) SafeRead(ply + 0x2E4, plyAlly);

    int liveNpcs = 0;

    if (cm) {
        uint32_t npcsArr = 0, npcCnt = 0;
        if (SafeRead(cm + 0xD0, npcsArr) && SafeRead(cm + 0xD4, npcCnt) && npcsArr && npcCnt > 0 && npcCnt <= 256) {
            for (uint32_t i = 0; i < npcCnt; i++) {
                uint32_t npc = 0;
                if (!SafeRead((uintptr_t)npcsArr + (uintptr_t)i * 4, npc) || !npc) continue;
                if ((uintptr_t)npc == ply || IsPlayerChar((uintptr_t)npc)) continue;

                // CharacterClass (*(npc+0x64) + 4) from 0x004124C0:
                // 0=PLAYER, 1=ALIEN, 2=ANDROID, 3=CIVILIAN, 4=SECURITY, 5=FACEHUGGER, 6=INNOCENT, 7=ANDROID_HEAVY, 9=MELEE_HUMAN
                uint32_t typeInfo = 0, cat = 0;
                if (SafeRead((uintptr_t)npc + 0x64, typeInfo) && typeInfo) SafeRead((uintptr_t)typeInfo + 0x04, cat);

                bool isFacehugger = (cat == 5);
                bool isAndroid    = (cat == 2 || cat == 7);
                bool isAlien      = (cat == 1) || (!isAndroid && !isFacehugger && (cat == 0) && ((uintptr_t)npc == alienChar));

                uint8_t dead302 = 0, hidden2DA = 0;
                SafeRead((uintptr_t)npc + 0x302, dead302);
                SafeRead((uintptr_t)npc + 0x2DA, hidden2DA);
                if (dead302 != 0) continue;
                if (!isAlien && hidden2DA != 0) continue;

                float nx = 0.0f, ny = 0.0f, nz = 0.0f;
                if (!SafeRead((uintptr_t)npc + 0x70, nx) ||
                    !SafeRead((uintptr_t)npc + 0x74, ny) ||
                    !SafeRead((uintptr_t)npc + 0x78, nz)) continue;
                if (fabsf(nx) < 0.001f && fabsf(ny) < 0.001f && fabsf(nz) < 0.001f) continue;

                if (hidden2DA == 0) liveNpcs++;
                bool inVent = isAlien && (hidden2DA != 0);

                float dx = nx - gStats.px, dy = ny - gStats.py, dz = nz - gStats.pz;
                float dist = sqrtf(dx*dx + dy*dy + dz*dz);

                if (isAlien && dist < bestAlienDist) {
                    bestAlienDist = dist;
                    alienTracked = true;
                    alienWorld[0] = nx; alienWorld[1] = ny; alienWorld[2] = nz;
                }

                if (!camValid || dist > gEspMaxDist) continue;

                // Determine Hostility via AllianceTable matrix [allyTbl + npcAlly*4] & (1 << plyAlly)
                bool hostile = isFacehugger;
                if (!isAlien && !isFacehugger) {
                    uint32_t npcAlly = 0;
                    if (allyTbl && SafeRead((uintptr_t)npc + 0x2E4, npcAlly) && npcAlly < 32 && plyAlly < 32) {
                        uint32_t mask = 0;
                        if (SafeRead(allyTbl + (uintptr_t)npcAlly * 4, mask) && (mask & (1u << plyAlly)) != 0) {
                            hostile = true;
                        }
                    }
                }

                bool drawThis = isAlien ? gEspAlien : (hostile ? gEspHostile : gEspFriendly);
                if (!drawThis) continue;

                float foot[3] = { nx, ny, nz };
                float head[3] = { nx, ny + (isAlien ? 2.25f : 1.75f), nz };
                float fx = 0.0f, fy = 0.0f, hx = 0.0f, hy = 0.0f, vx = 0.0f, vz = 0.0f, hvx = 0.0f, hvz = 0.0f;
                if (!ProjectWorldToScreen(right, up, fwd, cpos, m00, m11, foot, fx, fy, vx, vz)) continue;
                if (!ProjectWorldToScreen(right, up, fwd, cpos, m00, m11, head, hx, hy, hvx, hvz)) continue;

                float boxH = std::max(24.0f, fabsf(fy - hy));
                float boxW = boxH * (isAlien ? 0.62f : 0.50f);
                float bx   = hx - boxW * 0.5f;
                float by   = std::min(hy, fy);

                float cr = isAlien ? 0.98f : (hostile ? 0.98f : 0.25f);
                float cg = isAlien ? 0.22f : (hostile ? 0.62f : 0.88f);
                float cb = isAlien ? 0.28f : (hostile ? 0.14f : 0.92f);
                float boxAlpha = inVent ? 0.72f : 0.95f;

                PushCornerBox(bx, by, boxW, boxH, cr, cg, cb, boxAlpha);

                if (gEspSnaplines) {
                    PushLine((float)gViewportW * 0.5f, (float)gViewportH, (bx + boxW * 0.5f), (by + boxH), 1.3f, cr, cg, cb, inVent ? 0.45f : 0.72f);
                }

                uint16_t hp = 100, mhp = 100;
                SafeRead((uintptr_t)npc + 0x33C, hp);
                SafeRead((uintptr_t)npc + 0x33E, mhp);
                if (gEspHpBars && mhp > 0) {
                    float frac = std::clamp((float)hp / (float)mhp, 0.0f, 1.0f);
                    PushSolidRect(bx - 6.0f, by, 3.0f, boxH, 0.04f, 0.04f, 0.06f, 0.85f);
                    PushSolidRect(bx - 6.0f, by + boxH * (1.0f - frac), 3.0f, boxH * frac, 1.0f - frac, frac * 0.9f, 0.2f, 0.95f);
                }

                char lbl[64]{};
                if (isAlien) snprintf(lbl, sizeof(lbl), inVent ? "XENOMORPH [VENT] [%.1fm]" : "XENOMORPH [%.1fm]", dist);
                else if (isFacehugger) snprintf(lbl, sizeof(lbl), "FACEHUGGER [%.1fm]", dist);
                else if (isAndroid) snprintf(lbl, sizeof(lbl), (cat == 7) ? "HEAVY JOE [%.1fm]" : "WORKING JOE [%.1fm]", dist);
                else if (hostile) snprintf(lbl, sizeof(lbl), "HOSTILE [%.1fm]", dist);
                else snprintf(lbl, sizeof(lbl), "NPC [%.1fm]", dist);
                float tw = MeasureEspText(lbl);
                PushEspText(bx + boxW * 0.5f - tw * 0.5f, by - 16.0f, lbl, cr, cg, cb, 0.98f);
            }
        }
    }
    gStats.npcCount = liveNpcs;

    gStats.alienTracked = alienTracked;
    gStats.alienDist    = alienTracked ? bestAlienDist : 0.0f;

    // Off-screen Directional Indicator for Xenomorph when enabled
    if (gEspTrackerArrow && alienTracked && camValid && ply) {
        float sx = 0.0f, sy = 0.0f, vx = 0.0f, vz = 0.0f;
        bool onScreen = ProjectWorldToScreen(right, up, fwd, cpos, m00, m11, alienWorld, sx, sy, vx, vz)
                     && sx >= 24.0f && sx <= (float)gViewportW - 24.0f
                     && sy >= 24.0f && sy <= (float)gViewportH - 24.0f;
        if (!onScreen) {
            float dyW = alienWorld[1] - gStats.py;
            const char* elev = (dyW > 1.8f) ? " ^" : ((dyW < -1.8f) ? " v" : "");
            char aBuf[48]{};
            snprintf(aBuf, sizeof(aBuf), "XENO %.0fm%s", bestAlienDist, elev);
            DrawOffscreenIndicator(right, up, fwd, cpos, m00, m11, alienWorld, 0.72f, 0.68f, aBuf, 0.98f, 0.25f, 0.32f);
        }
    }

    // Objective & Exit ESP + Directional Compass Arrow
    ObjectiveSnapshot objSnap{};
    {
        std::lock_guard<std::mutex> lk(gObjMtx);
        objSnap = gObjSnap;
    }

    const ObjMarker* nearestObj = nullptr;
    float nearestObjDist = 99999.0f;
    if (gEspObjective && camValid && ply && !objSnap.markers.empty()) {
        float objMaxDist = std::max(gEspMaxDist, 400.0f);
        for (const auto& m : objSnap.markers) {
            float dx = m.x - gStats.px, dy = m.y - gStats.py, dz = m.z - gStats.pz;
            float dist = sqrtf(dx * dx + dy * dy + dz * dz);
            if (dist < nearestObjDist) {
                nearestObjDist = dist;
                nearestObj = &m;
            }
            if (dist > objMaxDist) continue;

            float cr = m.isExit ? 1.00f : 0.20f;
            float cg = m.isExit ? 0.84f : 0.96f;
            float cb = m.isExit ? 0.22f : 0.72f;

            float wp[3] = { m.x, m.y, m.z };
            float sx = 0.0f, sy = 0.0f, vx = 0.0f, vz = 0.0f;
            if (ProjectWorldToScreen(right, up, fwd, cpos, m00, m11, wp, sx, sy, vx, vz)) {
                PushEspDiamond(sx, sy, 10.0f, cr, cg, cb, 0.96f);
                char tag[192]{};
                snprintf(tag, sizeof(tag), "[%s] %s [%.1fm]", m.isExit ? "EXIT" : "OBJ", m.label, dist);
                float tw = MeasureEspText(tag);
                PushSolidRect(sx - tw * 0.5f - 4.0f, sy - 27.0f, tw + 8.0f, 15.0f, 0.02f, 0.04f, 0.05f, 0.72f);
                PushEspText(sx - tw * 0.5f, sy - 25.0f, tag, cr, cg, cb, 0.98f);
            }
        }

        if (gEspObjArrow && nearestObj) {
            float wp[3] = { nearestObj->x, nearestObj->y, nearestObj->z };
            float sx = 0.0f, sy = 0.0f, vx = 0.0f, vz = 0.0f;
            bool onScreen = ProjectWorldToScreen(right, up, fwd, cpos, m00, m11, wp, sx, sy, vx, vz)
                         && sx >= 28.0f && sx <= (float)gViewportW - 28.0f
                         && sy >= 28.0f && sy <= (float)gViewportH - 28.0f;
            if (!onScreen) {
                float cr = nearestObj->isExit ? 1.00f : 0.20f;
                float cg = nearestObj->isExit ? 0.84f : 0.96f;
                float cb = nearestObj->isExit ? 0.22f : 0.72f;
                float dyW = nearestObj->y - gStats.py;
                const char* elev = (dyW > 1.8f) ? " ^" : ((dyW < -1.8f) ? " v" : "");
                char aBuf[48]{};
                snprintf(aBuf, sizeof(aBuf), "%s %.0fm%s", nearestObj->isExit ? "EXIT" : "OBJ", nearestObjDist, elev);
                DrawOffscreenIndicator(right, up, fwd, cpos, m00, m11, wp, 0.80f, 0.76f, aBuf, cr, cg, cb);
            }
        }
    }

    // Live Top-Center Threat HUD Banner (Visible in-game when enabled)
    if (gShowThreatHud && ply) {
        float ar, ag, ab; GetAccentRGB(ar, ag, ab);
        float bw = 390.0f, bh = 28.0f;
        float bx = ((float)gViewportW - bw) * 0.5f, by = 14.0f;
        bool danger = (alienTracked && bestAlienDist < 16.0f);
        PushSolidRect(bx, by, bw, bh, 0.03f, 0.03f, 0.06f, 0.78f);
        PushSolidRect(bx, by, bw, 2.0f, danger ? 0.98f : ar, danger ? 0.22f : ag, danger ? 0.28f : ab, 0.95f);

        char hudTxt[128]{};
        snprintf(hudTxt, sizeof(hudTxt), "MARS | XENO: %s | MENACE: %d%% | %s%s",
            alienTracked ? (std::to_string((int)lroundf(bestAlienDist)) + "m").c_str() : "SAFE",
            (gStats.menaceVal >= 0.0f) ? (int)lroundf(gStats.menaceVal * 100.0f) : 0,
            gGhostMode ? "GHOST " : "",
            gGodMode ? "GOD" : (gNoclip ? "FLY" : "ACTIVE"));
        PushEspText(bx + 12.0f, by + 6.0f, hudTxt,
            danger ? 1.0f : 0.92f, danger ? 0.40f : 0.95f, danger ? 0.45f : 0.98f, 0.98f);

        if (gEspObjective) {
            const char* objTitle = objSnap.primaryTitle[0] ? objSnap.primaryTitle
                : (nearestObj ? nearestObj->label : (objSnap.nearestLabel[0] ? objSnap.nearestLabel : ""));
            if (objTitle[0]) {
                char objHud[192]{};
                if (nearestObj) {
                    snprintf(objHud, sizeof(objHud), "%s: %s (%.1fm)",
                        nearestObj->isExit ? "EXIT" : "OBJ", objTitle, nearestObjDist);
                } else {
                    snprintf(objHud, sizeof(objHud), "OBJ: %s", objTitle);
                }
                float ow = std::clamp(MeasureEspText(objHud) + 24.0f, bw, 660.0f);
                float ox = ((float)gViewportW - ow) * 0.5f;
                float oy = by + bh + 3.0f;
                PushSolidRect(ox, oy, ow, 22.0f, 0.02f, 0.04f, 0.05f, 0.78f);
                PushSolidRect(ox, oy, ow, 2.0f, 0.20f, 0.96f, 0.72f, 0.95f);
                PushEspText(ox + (ow - MeasureEspText(objHud)) * 0.5f, oy + 4.0f, objHud, 0.32f, 0.98f, 0.78f, 0.98f);
            }
        }
    }
}

// ============================================================================
// DXGI PRESENT, RESIZEBUFFERS & WNDPROC HOOKS
// ============================================================================
typedef HRESULT(STDMETHODCALLTYPE* fnPresent)(IDXGISwapChain*, UINT, UINT);
typedef HRESULT(STDMETHODCALLTYPE* fnResizeBuffers)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);

static fnPresent       oPresent       = nullptr;
static fnResizeBuffers oResizeBuffers = nullptr;
static std::atomic<bool> gHudPresentSeen{ false };

static LRESULT CALLBACK hkWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_MARS_SYNC_CURSOR) {
        ApplyCursorStateOnHwndThread(hWnd);
        return 0;
    }
    if (gUnloading.load()) {
        return oWndProc ? CallWindowProcW(oWndProc, hWnd, msg, wParam, lParam) : DefWindowProcW(hWnd, msg, wParam, lParam);
    }
    if (gCursorSyncPending.load()) {
        ApplyCursorStateOnHwndThread(hWnd);
    }

    // Key Rebinding Capture
    if (gMenu && gRebindingIdx >= 0) {
        int capturedVk = 0;
        if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
            if (wParam == VK_ESCAPE) { gRebindingIdx = -1; gUiDirty = true; return 0; }
            capturedVk = (int)wParam;
        } else if (msg == WM_XBUTTONDOWN) {
            capturedVk = (GET_XBUTTON_WPARAM(wParam) == XBUTTON1) ? VK_XBUTTON1 : VK_XBUTTON2;
        } else if (msg == WM_MBUTTONDOWN) {
            capturedVk = VK_MBUTTON;
        }
        if (capturedVk > 0) {
            int* targets[6] = { &gKeyMenu, &gKeyGhost, &gKeyNoclip, &gKeyRefillAll, &gKeyTeleportWp, &gKeyUnload };
            if (gRebindingIdx < 6) *targets[gRebindingIdx] = capturedVk;
            gRebindingIdx = -1;
            gUiDirty = true;
            ShowToast(L"Bound hotkey -> [" + VkToKeyName(capturedVk) + L"]");
            return 0;
        }
    }

    if (gMenu) {
        switch (msg) {
        case WM_MOUSEMOVE: {
            RECT rc{};
            GetClientRect(hWnd, &rc);
            float sx = (rc.right > 0) ? ((float)gViewportW / (float)rc.right) : 1.0f;
            float sy = (rc.bottom > 0) ? ((float)gViewportH / (float)rc.bottom) : 1.0f;
            gMouseX = (double)((int)(short)LOWORD(lParam)) * sx;
            gMouseY = (double)((int)(short)HIWORD(lParam)) * sy;
            return 0;
        }
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
            gMouseDown = true;
            return 0;
        case WM_LBUTTONUP:
            gMouseDown = false;
            gDraggingWin = false;
            gDraggingSlider = -1;
            return 0;
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
        case WM_MOUSEWHEEL:
            return 0;
        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)));
            return TRUE;
        default:
            break;
        }
    } else if (msg == WM_SETCURSOR && LOWORD(lParam) == HTCLIENT && ShouldHideGameCursor()) {
        SetCursor(nullptr);
        return TRUE;
    }

    LRESULT res = oWndProc ? CallWindowProcW(oWndProc, hWnd, msg, wParam, lParam) : DefWindowProcW(hWnd, msg, wParam, lParam);
    if ((msg == WM_SETFOCUS || (msg == WM_ACTIVATE && LOWORD(wParam) != WA_INACTIVE)) && gMenu) {
        gCursorSyncPending.store(true);
        PostMessageW(hWnd, WM_MARS_SYNC_CURSOR, 0, 0);
    }
    return res;
}

static void HandleGlobalHotkeys()
{
    static bool sPrevMenu = false, sPrevGhost = false, sPrevNoclip = false, sPrevRefill = false, sPrevTp = false, sPrevUnload = false;
    auto edge = [](int vk, bool& prev) -> bool {
        bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
        bool triggered = (down && !prev);
        prev = down;
        return triggered;
    };

    if (gRebindingIdx >= 0) return;

    if (edge(gKeyMenu, sPrevMenu)) {
        SetMarsMenuOpen(!gMenu);
    }
    if (edge(gKeyGhost, sPrevGhost)) {
        gGhostMode = !gGhostMode;
        gUiDirty = true;
        ShowToast(gGhostMode ? L"True Ghost: ON" : L"True Ghost: OFF");
    }
    if (edge(gKeyNoclip, sPrevNoclip)) {
        gNoclip = !gNoclip;
        gUiDirty = true;
        ShowToast(gNoclip ? L"No-Clip Fly: ON" : L"No-Clip Fly: OFF");
    }
    if (edge(gKeyRefillAll, sPrevRefill)) EnqueueAction(ACT_REFILL_GEAR);
    if (edge(gKeyTeleportWp, sPrevTp))   EnqueueAction(ACT_LOAD_WP);
    if (edge(gKeyUnload, sPrevUnload))   gUnloadRequested = true;
}

static HRESULT STDMETHODCALLTYPE hkPresent(IDXGISwapChain* sc, UINT SyncInterval, UINT Flags)
{
    gHudPresentSeen.store(true);
    if (gUnloading.load() || (Flags & DXGI_PRESENT_TEST)) return oPresent(sc, SyncInterval, Flags);

    HandleGlobalHotkeys();

    static IDXGISwapChain* sLastSC = nullptr;
    if (sc != sLastSC) {
        ID3D11Device* frameDev = nullptr;
        if (SUCCEEDED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&frameDev)) && frameDev) {
            if (gD3DDev && frameDev != gD3DDev) {
                MarsLog("[DX11] Device/SwapChain changed (%p -> %p, oldDev=%p newDev=%p), reinitializing",
                    sLastSC, sc, gD3DDev, frameDev);
                ReleaseD3DResources();
            }
            frameDev->Release();
        }
        sLastSC = sc;
    }

    if (!InitD3DOverlay(sc)) return oPresent(sc, SyncInterval, Flags);

    DXGI_SWAP_CHAIN_DESC sd{};
    if (SUCCEEDED(sc->GetDesc(&sd))) {
        gViewportW = std::max(320, (int)sd.BufferDesc.Width);
        gViewportH = std::max(240, (int)sd.BufferDesc.Height);
        static bool sLoggedDesc = false;
        if (!sLoggedDesc) {
            sLoggedDesc = true;
            MarsLog("[DX11] First Present sc=%p dev=%p %dx%d fmt=%u cnt=%u samp=%u win=%d effect=%u flags=0x%X hwnd=%p",
                sc, gD3DDev, (int)sd.BufferDesc.Width, (int)sd.BufferDesc.Height,
                (unsigned)sd.BufferDesc.Format, (unsigned)sd.BufferCount,
                (unsigned)sd.SampleDesc.Count, sd.Windowed ? 1 : 0,
                (unsigned)sd.SwapEffect, (unsigned)sd.Flags, sd.OutputWindow);
        }
        if (!gGameHwnd && sd.OutputWindow) {
            gGameHwnd = sd.OutputWindow;
            oWndProc = (WNDPROC)SetWindowLongPtrW(gGameHwnd, GWLP_WNDPROC, (LONG_PTR)hkWndProc);
            MarsLog("[HWND] Subclassed game window %p", gGameHwnd);
            gCursorSyncPending.store(true);
            PostMessageW(gGameHwnd, WM_MARS_SYNC_CURSOR, 0, 0);
        }
    }

    // Ensure main RTV bound to current swapchain backbuffer
    ID3D11Texture2D* curBB = nullptr;
    if (SUCCEEDED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&curBB)) && curBB) {
        if (curBB != gMainBB) {
            ReleaseRenderTarget();
            gMainBB = curBB;
            HRESULT hrRtv = gD3DDev->CreateRenderTargetView(gMainBB, nullptr, &gMainRTV);
            static int sRtvChanges = 0;
            if (sRtvChanges < 8) {
                sRtvChanges++;
                MarsLog("[DX11] RTV update #%d sc=%p bb=%p rtv=%p hr=0x%08lX", sRtvChanges, sc, gMainBB, gMainRTV, hrRtv);
            }
        } else {
            curBB->Release();
        }
    }
    if (!gMainRTV) return oPresent(sc, SyncInterval, Flags);

    static bool sLoggedPlyPresent = false;
    if (!sLoggedPlyPresent && GetPlayerChar() != 0) {
        sLoggedPlyPresent = true;
        MarsLog("[Present] First frame with valid player: ply=%p cam=%p", (void*)GetPlayerChar(), (void*)GetActiveCameraPtr());
    }

    // Sync mouse position via GetCursorPos as fallback if game suppresses WM_MOUSEMOVE
    if (gMenu && gGameHwnd && GetForegroundWindow() == gGameHwnd) {
        POINT pt{};
        if (GetCursorPos(&pt) && ScreenToClient(gGameHwnd, &pt)) {
            RECT rc{}; GetClientRect(gGameHwnd, &rc);
            float sx = (rc.right > 0) ? ((float)gViewportW / (float)rc.right) : 1.0f;
            float sy = (rc.bottom > 0) ? ((float)gViewportH / (float)rc.bottom) : 1.0f;
            gMouseX = (double)pt.x * sx;
            gMouseY = (double)pt.y * sy;
        }
        bool btnNow = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        gMouseDown = btnNow;
    } else if (!gMenu) {
        gMouseDown = false;
        gDraggingWin = false;
        gDraggingSlider = -1;
    }

    gClickEdge = (gMouseDown && !gPrevMouseDown);
    gPrevMouseDown = gMouseDown;

    // Update menu drag & scale math
    double effScale = (double)gUiScale;
    double scaledW  = (double)kBaseW * effScale;
    double scaledH  = (double)kBaseH * effScale;
    double lmx = (gMouseX - gWinX) / effScale;
    double lmy = (gMouseY - gWinY) / effScale;

    if (gMenu) {
        if (gClickEdge && InRect(lmx, lmy, kSideW, 0.0, (double)kBaseW - kSideW - 105.0, kTopBarH)) {
            gDraggingWin = true;
            gDragOffX = gMouseX - gWinX;
            gDragOffY = gMouseY - gWinY;
        }
        if (gDraggingWin && gMouseDown) {
            gWinX = std::clamp(gMouseX - gDragOffX, 0.0, std::max(0.0, (double)gViewportW - 120.0));
            gWinY = std::clamp(gMouseY - gDragOffY, 0.0, std::max(0.0, (double)gViewportH - 60.0));
        }
        if (!gMouseDown) {
            gDraggingWin = false;
            gDraggingSlider = -1;
        }
        lmx = (gMouseX - gWinX) / effScale;
        lmy = (gMouseY - gWinY) / effScale;
    }

    // Gather ESP / Threat HUD geometry & optionally draw menu
    GatherTelemetryAndBuildEspVerts();

    if (gMenu) {
        RenderMenuToBuffer(lmx, lmy);
        D3D11_MAPPED_SUBRESOURCE msr{};
        if (SUCCEEDED(gD3DCtx->Map(gMenuTex, 0, D3D11_MAP_WRITE_DISCARD, 0, &msr))) {
            const uint8_t* src = gMenuPixels.data();
            uint8_t* dst = (uint8_t*)msr.pData;
            for (int row = 0; row < kBaseH; row++) {
                memcpy(dst + (size_t)row * msr.RowPitch, src + (size_t)row * kBaseW * 4, kBaseW * 4);
            }
            gD3DCtx->Unmap(gMenuTex, 0);
        }
    }

    if (!gOverlayVerts.empty() || gMenu) {
        // Backup D3D11 State
        ID3D11RenderTargetView* oldRTVs[8]{}; ID3D11DepthStencilView* oldDSV = nullptr;
        gD3DCtx->OMGetRenderTargets(8, oldRTVs, &oldDSV);
        UINT numVPs = 8; D3D11_VIEWPORT oldVPs[8]{};
        gD3DCtx->RSGetViewports(&numVPs, oldVPs);
        ID3D11RasterizerState* oldRS = nullptr; gD3DCtx->RSGetState(&oldRS);
        ID3D11BlendState* oldBS = nullptr; FLOAT oldBF[4]{}; UINT oldSM = 0xFFFFFFFF;
        gD3DCtx->OMGetBlendState(&oldBS, oldBF, &oldSM);
        ID3D11DepthStencilState* oldDSS = nullptr; UINT oldStencil = 0;
        gD3DCtx->OMGetDepthStencilState(&oldDSS, &oldStencil);
        ID3D11InputLayout* oldIL = nullptr; gD3DCtx->IAGetInputLayout(&oldIL);
        D3D11_PRIMITIVE_TOPOLOGY oldTopo{}; gD3DCtx->IAGetPrimitiveTopology(&oldTopo);
        ID3D11Buffer* oldVB = nullptr; UINT oldStride = 0, oldOff = 0;
        gD3DCtx->IAGetVertexBuffers(0, 1, &oldVB, &oldStride, &oldOff);
        ID3D11VertexShader* oldVS = nullptr; gD3DCtx->VSGetShader(&oldVS, nullptr, nullptr);
        ID3D11PixelShader*  oldPS = nullptr; gD3DCtx->PSGetShader(&oldPS, nullptr, nullptr);
        ID3D11GeometryShader* oldGS = nullptr; gD3DCtx->GSGetShader(&oldGS, nullptr, nullptr);
        ID3D11HullShader*     oldHS = nullptr; gD3DCtx->HSGetShader(&oldHS, nullptr, nullptr);
        ID3D11DomainShader*   oldDS = nullptr; gD3DCtx->DSGetShader(&oldDS, nullptr, nullptr);
        ID3D11ShaderResourceView* oldSRV = nullptr; gD3DCtx->PSGetShaderResources(0, 1, &oldSRV);
        ID3D11SamplerState* oldSmp = nullptr; gD3DCtx->PSGetSamplers(0, 1, &oldSmp);

        // Bind Overlay Pipeline
        D3D11_VIEWPORT vp{ 0.0f, 0.0f, (float)gViewportW, (float)gViewportH, 0.0f, 1.0f };
        gD3DCtx->RSSetViewports(1, &vp);
        gD3DCtx->OMSetRenderTargets(1, &gMainRTV, nullptr);
        gD3DCtx->RSSetState(gRastState);
        gD3DCtx->OMSetBlendState(gBlendState, nullptr, 0xFFFFFFFF);
        gD3DCtx->OMSetDepthStencilState(gDepthState, 0);
        gD3DCtx->IASetInputLayout(gInputLay);
        gD3DCtx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        gD3DCtx->VSSetShader(gVS, nullptr, 0);
        gD3DCtx->PSSetShader(gPS, nullptr, 0);
        gD3DCtx->GSSetShader(nullptr, nullptr, 0);
        gD3DCtx->HSSetShader(nullptr, nullptr, 0);
        gD3DCtx->DSSetShader(nullptr, nullptr, 0);
        gD3DCtx->PSSetSamplers(0, 1, &gSampler);

        UINT stride = sizeof(OverlayVertex), off = 0;

        // Pass 1: ESP + Threat HUD Geometry (Font Atlas)
        if (!gOverlayVerts.empty()) {
            D3D11_MAPPED_SUBRESOURCE vbMsr{};
            if (SUCCEEDED(gD3DCtx->Map(gDynVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &vbMsr))) {
                size_t cnt = std::min(gOverlayVerts.size(), kMaxVerts);
                memcpy(vbMsr.pData, gOverlayVerts.data(), cnt * sizeof(OverlayVertex));
                gD3DCtx->Unmap(gDynVB, 0);
                gD3DCtx->IASetVertexBuffers(0, 1, &gDynVB, &stride, &off);
                gD3DCtx->PSSetShaderResources(0, 1, &gFontSRV);
                gD3DCtx->Draw((UINT)cnt, 0);
            }
        }

        // Pass 2: GDI+ Obsidian Glass Menu Quad
        if (gMenu) {
            float x0 = (float)gWinX, y0 = (float)gWinY;
            float x1 = x0 + (float)scaledW, y1 = y0 + (float)scaledH;
            float nx0, ny0, nx1, ny1;
            PxToNdc(x0, y0, nx0, ny0);
            PxToNdc(x1, y1, nx1, ny1);
            OverlayVertex menuVerts[6] = {
                { nx0, ny0, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f },
                { nx1, ny0, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f },
                { nx0, ny1, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f },
                { nx1, ny0, 1.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f },
                { nx1, ny1, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f },
                { nx0, ny1, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f },
            };
            D3D11_MAPPED_SUBRESOURCE vbMsr{};
            if (SUCCEEDED(gD3DCtx->Map(gDynVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &vbMsr))) {
                memcpy(vbMsr.pData, menuVerts, sizeof(menuVerts));
                gD3DCtx->Unmap(gDynVB, 0);
                gD3DCtx->IASetVertexBuffers(0, 1, &gDynVB, &stride, &off);
                gD3DCtx->PSSetShaderResources(0, 1, &gMenuSRV);
                gD3DCtx->Draw(6, 0);
            }
        }

        // Restore D3D11 State
        gD3DCtx->OMSetRenderTargets(8, oldRTVs, oldDSV);
        for (int i = 0; i < 8; i++) if (oldRTVs[i]) oldRTVs[i]->Release();
        if (oldDSV) oldDSV->Release();
        if (numVPs > 0) gD3DCtx->RSSetViewports(numVPs, oldVPs);
        gD3DCtx->RSSetState(oldRS);       if (oldRS)  oldRS->Release();
        gD3DCtx->OMSetBlendState(oldBS, oldBF, oldSM); if (oldBS) oldBS->Release();
        gD3DCtx->OMSetDepthStencilState(oldDSS, oldStencil); if (oldDSS) oldDSS->Release();
        gD3DCtx->IASetInputLayout(oldIL);  if (oldIL)  oldIL->Release();
        gD3DCtx->IASetPrimitiveTopology(oldTopo);
        gD3DCtx->IASetVertexBuffers(0, 1, &oldVB, &oldStride, &oldOff); if (oldVB) oldVB->Release();
        gD3DCtx->VSSetShader(oldVS, nullptr, 0); if (oldVS) oldVS->Release();
        gD3DCtx->PSSetShader(oldPS, nullptr, 0); if (oldPS) oldPS->Release();
        gD3DCtx->GSSetShader(oldGS, nullptr, 0); if (oldGS) oldGS->Release();
        gD3DCtx->HSSetShader(oldHS, nullptr, 0); if (oldHS) oldHS->Release();
        gD3DCtx->DSSetShader(oldDS, nullptr, 0); if (oldDS) oldDS->Release();
        gD3DCtx->PSSetShaderResources(0, 1, &oldSRV); if (oldSRV) oldSRV->Release();
        gD3DCtx->PSSetSamplers(0, 1, &oldSmp); if (oldSmp) oldSmp->Release();
    }

    return oPresent(sc, SyncInterval, Flags);
}

static HRESULT STDMETHODCALLTYPE hkResizeBuffers(IDXGISwapChain* sc, UINT BufferCount, UINT Width, UINT Height,
                                                 DXGI_FORMAT NewFormat, UINT SwapChainFlags)
{
    MarsLog("[DX11] ResizeBuffers sc=%p cnt=%u %ux%u fmt=%u flags=0x%X", sc, BufferCount, Width, Height, (unsigned)NewFormat, SwapChainFlags);
    ReleaseRenderTarget();
    return oResizeBuffers(sc, BufferCount, Width, Height, NewFormat, SwapChainFlags);
}

static bool HookDxgiSwapChain()
{
    WNDCLASSEXW wc{ sizeof(wc), CS_CLASSDC, DefWindowProcW, 0, 0, GetModuleHandleW(nullptr),
                    nullptr, nullptr, nullptr, nullptr, L"MarsAlienDummyCls", nullptr };
    RegisterClassExW(&wc);
    HWND hDummy = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW,
                                  0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr);

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 1;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.Width = 100; sd.BufferDesc.Height = 100;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hDummy;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    IDXGISwapChain* sc = nullptr;
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    D3D_FEATURE_LEVEL fl{};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                                               nullptr, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, &fl, &ctx);
    bool ok = false;
    if (SUCCEEDED(hr) && sc) {
        void** vt = *(void***)sc;
        ok = InstallVTableHook("IDXGISwapChain::Present", vt, 8, (void*)hkPresent, (void**)&oPresent);
        InstallVTableHook("IDXGISwapChain::ResizeBuffers", vt, 13, (void*)hkResizeBuffers, (void**)&oResizeBuffers);
    } else {
        MarsLog("[DX11] Dummy CreateDeviceAndSwapChain failed (0x%08lX)", hr);
    }

    if (sc) sc->Release();
    if (ctx) ctx->Release();
    if (dev) dev->Release();
    if (hDummy) DestroyWindow(hDummy);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return ok;
}

static void InstallAllGameHooks()
{
    gExeBase = (uintptr_t)GetModuleHandleW(nullptr);
    if (!gExeBase) return;
    MarsLog("[Init] AI.exe base=%p", (void*)gExeBase);

    const uint8_t pVisMgr[6]    = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0 };
    const uint8_t pIsEnemy[6]   = { 0x8B, 0x54, 0x24, 0x04, 0x85, 0xD2 };
    const uint8_t pAlienAtk[6]  = { 0x81, 0xEC, 0xAC, 0x00, 0x00, 0x00 };
    const uint8_t pMenace[4]    = { 0xF2, 0x0F, 0x10, 0x05 }; // Prefix before relocated imm32
    const uint8_t pStealth[6]   = { 0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x10 };
    const uint8_t pMT[6]        = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0 };
    const uint8_t pWpn[9]       = { 0x56, 0x8B, 0xF1, 0x8B, 0x86, 0xE0, 0x00, 0x00, 0x00 };
    const uint8_t pInv[5]       = { 0x53, 0x56, 0x8B, 0xF1, 0x57 };
    const uint8_t pTorch[6]     = { 0xF3, 0x0F, 0x10, 0x44, 0x24, 0x04 };
    const uint8_t pDeath[5]     = { 0x56, 0x8B, 0xF1, 0x8B, 0x06 };
    const uint8_t pFov[7]         = { 0xF6, 0x81, 0x6B, 0x03, 0x00, 0x00, 0x80 };
    const uint8_t pShakeChr[9]    = { 0x56, 0x8B, 0xF1, 0x8B, 0x86, 0x1C, 0x03, 0x00, 0x00 };
    const uint8_t pCharMgrTick[3] = { 0x6A, 0xFF, 0x68 }; // Prefix before relocated SEH table
    const uint8_t pCharUpdate[6]  = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0 };
    const uint8_t pColStep[6]     = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0 };
    const uint8_t pPhysTog[6]     = { 0x53, 0x8A, 0x5C, 0x24, 0x08, 0x55 };
    const uint8_t pCharPhys[6]    = { 0x53, 0x8A, 0x5C, 0x24, 0x08, 0x56 };
    const uint8_t pCanCraft[2]    = { 0x51, 0xA1 }; // Prefix before relocated world ptr
    const uint8_t pOwnedIng[6]    = { 0x56, 0x8B, 0x71, 0x04, 0x8B, 0xC6 };
    const uint8_t pAddSlot[5]     = { 0x53, 0x56, 0x8B, 0xD9, 0x57 };
    const uint8_t pCraftBp[3]     = { 0x6A, 0xFF, 0x68 }; // Prefix before relocated SEH table
    const uint8_t pCamMats[8]     = { 0x8B, 0x44, 0x24, 0x0C, 0x8B, 0x54, 0x24, 0x04 };

    InstallX86Hook("vis_mgr_2",            gExeBase + Offsets::VisMgr2,        pVisMgr,      6, 6, (void*)hkVisMgr2,        (void**)&oVisMgr2);
    InstallX86Hook("IsTargetEnemy",        gExeBase + Offsets::IsTargetEnemy,  pIsEnemy,     6, 6, (void*)hkIsTargetEnemy,  (void**)&oIsTargetEnemy);
    InstallX86Hook("alien_atk_chk",        gExeBase + Offsets::AlienAtkChk,    pAlienAtk,    6, 6, (void*)hkAlienAtkChk,    (void**)&oAlienAtkChk);
    InstallX86Hook("menace_chk",           gExeBase + Offsets::MenaceChk,      pMenace,      4, 8, (void*)hkMenaceChk,      (void**)&oMenaceChk);
    InstallX86Hook("stealth_eval",         gExeBase + Offsets::StealthEval,    pStealth,     6, 6, (void*)hkStealthEval,    (void**)&oStealthEval);
    InstallX86Hook("MotionTrackerMonitor", gExeBase + Offsets::MotionTracker,  pMT,          6, 6, (void*)hkMotionTracker,  (void**)&oMotionTracker);
    InstallX86Hook("WeaponConsumeAmmo",    gExeBase + Offsets::WpnConsume,     pWpn,         9, 9, (void*)hkWpnConsume,     (void**)&oWpnConsume);
    InstallX86Hook("InvConsumeItem",       gExeBase + Offsets::InvConsume,     pInv,         5, 5, (void*)hkInvConsume,     (void**)&oInvConsume);
    InstallX86Hook("SetTorchBattery",      gExeBase + Offsets::SetTorchBat,    pTorch,       6, 6, (void*)hkSetTorchBat,    (void**)&oSetTorchBat);
    InstallX86Hook("CharDeath",            gExeBase + Offsets::CharDeath,      pDeath,       5, 5, (void*)hkCharDeath,      (void**)&oCharDeath);
    InstallX86Hook("GetCamFOV",            gExeBase + Offsets::GetCamFOV,      pFov,         7, 7, (void*)hkGetCamFOV,      (void**)&oGetCamFOV);
    InstallX86Hook("CamShake_Char",        gExeBase + Offsets::CamShakeChar,   pShakeChr,    9, 9, (void*)hkCamShakeChar,   (void**)&oCamShakeChar);
    InstallX86Hook("CharMgrTick",          gExeBase + Offsets::CharMgrTick,    pCharMgrTick, 3, 7, (void*)hkCharMgrTick,    (void**)&oCharMgrTick);
    InstallX86Hook("CharUpdate",           gExeBase + Offsets::CharUpdate,     pCharUpdate,  6, 6, (void*)hkCharUpdate,     (void**)&oCharUpdate);
    InstallX86Hook("CollisionStep",        gExeBase + Offsets::CollisionStep,  pColStep,     6, 6, (void*)hkCollisionStep,  (void**)&oCollisionStep);
    InstallX86Hook("PhysToggle",           gExeBase + Offsets::PhysToggle,     pPhysTog,     6, 6, (void*)hkPhysToggle,     (void**)&oPhysToggle);
    InstallX86Hook("CharPhys",             gExeBase + Offsets::CharPhys,       pCharPhys,    6, 6, (void*)hkCharPhys,       (void**)&oCharPhys);
    InstallX86Hook("CanCraftRecipe",       gExeBase + Offsets::CanCraftRecipe, pCanCraft,    2, 6, (void*)hkCanCraftRecipe, (void**)&oCanCraftRecipe);
    InstallX86Hook("GetOwnedIngredient",   gExeBase + Offsets::GetOwnedIng,    pOwnedIng,    6, 6, (void*)hkGetOwnedIng,    (void**)&oGetOwnedIng);
    InstallX86Hook("AddComponentToSlot",   gExeBase + Offsets::AddCompToSlot,  pAddSlot,     5, 5, (void*)hkAddCompToSlot,  (void**)&oAddCompToSlot);
    InstallX86Hook("CraftBlueprintItem",   gExeBase + Offsets::CraftBlueprint,     pCraftBp,     3, 7, (void*)hkCraftBlueprint,     (void**)&oCraftBlueprint);
    InstallX86Hook("BuildPlayerCamMats",   gExeBase + Offsets::BuildPlayerCamMats, pCamMats,     8, 8, (void*)hkBuildPlayerCamMats, (void**)&oBuildPlayerCamMats);

    HMODULE hExeMod = (HMODULE)gExeBase;
    InstallIATHook(hExeMod, "USER32.dll", "SetCursorPos", (void*)hkSetCursorPos, (void**)&oSetCursorPos);
    InstallIATHook(hExeMod, "USER32.dll", "ClipCursor",   (void*)hkClipCursor,   (void**)&oClipCursor);
    InstallIATHook(hExeMod, "USER32.dll", "ShowCursor",   (void*)hkShowCursor,   (void**)&oShowCursor);
}

// ============================================================================
// MAIN BACKGROUND WORKER & CLEAN UNLOAD
// ============================================================================
static DWORD WINAPI MainThread(LPVOID)
{
    InitializeCriticalSection(&gLogCs);
    gLogCsInit = true;
    MarsLog("=======================================================");
    MarsLog("[MARS] MARS_AlienIso.dll initializing inside AI.exe...");

    GdiplusStartupInput gsi{};
    ULONG_PTR gpToken = 0;
    GdiplusStartup(&gpToken, &gsi, nullptr);

    LoadThemeConfig();
    AutoLoadStartupConfig();

    // Wait briefly until AI.exe creates its DX11 / game window
    for (int i = 0; i < 60 && !gUnloading.load(); i++) {
        if (GetModuleHandleW(L"d3d11.dll") && GetModuleHandleW(L"dxgi.dll")) break;
        Sleep(200);
    }

    InstallAllGameHooks();
    if (!HookDxgiSwapChain()) {
        MarsLog("[DX11] Initial swapchain hook failed, retrying...");
        Sleep(1000);
        HookDxgiSwapChain();
    }

    ShowToast(L"MARS Alien: Isolation Ready — Press [" + VkToKeyName(gKeyMenu) + L"] to Toggle", 4200);

    // Wait loop until Clean Unload requested
    while (!gUnloadRequested.load() && !gUnloading.load()) {
        Sleep(50);
    }

    MarsLog("[MARS] Clean unload sequence started...");
    SetMarsMenuOpen(false);
    for (int i = 0; i < 20 && gCursorSyncPending.load(); ++i) Sleep(10);
    gUnloading.store(true);
    RestoreGhostAndPhysicsOnPlayer(true);
    Sleep(120);

    if (gGameHwnd && oWndProc) {
        SetWindowLongPtrW(gGameHwnd, GWLP_WNDPROC, (LONG_PTR)oWndProc);
        oWndProc = nullptr;
    }

    RemoveAllHooks();
    Sleep(150);

    ReleaseD3DResources();
    CleanupMarsLogoBitmaps();
    if (gpToken) GdiplusShutdown(gpToken);
    if (gTrampPage) { VirtualFree(gTrampPage, 0, MEM_RELEASE); gTrampPage = nullptr; }

    MarsLog("[MARS] Unloaded cleanly.");
    if (gLogCsInit) { DeleteCriticalSection(&gLogCs); gLogCsInit = false; }

    HMODULE hSelf = gSelfModule;
    FreeLibraryAndExitThread(hSelf, 0);
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        gSelfModule = hModule;
        DisableThreadLibraryCalls(hModule);
        HANDLE hT = CreateThread(nullptr, 0, MainThread, nullptr, 0, nullptr);
        if (hT) CloseHandle(hT);
    }
    return TRUE;
}
