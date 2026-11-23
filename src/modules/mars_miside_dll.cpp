// MARS_MiSide.dll - MARS Obsidian Frosted Glass In-Game Dashboard for MiSide (Unity IL2CPP)
// Features:
//  - B1 Imperial Corona emblem + Obsidian Frosted Glass UI (920 x 580)
//  - 10 Theme Presets + Animated Chroma RGB Wave (Synced via %TEMP%\mars_theme.cfg)
//  - Ambient Floating Starfield + Adjustable Opacity & UI Scale + Hover Tooltips
//  - Full DXGI (DX11 + D3D11On12 DX12 fallback) + Unity HWND WndProc Hook
//  - GPU-batched 2D ESP Engine (Corner Boxes, Snaplines, Crisp Baked Segoe UI Glyph Atlas)
//  - Dynamic IL2CPP Multi-Assembly Reflection + PlayerMove::Update / Menu::Update Main-Thread Hook
//  - 5 Categories: Mita & AI, Player & World, Unlocks & Dev, Mini-Games, Config & Keys
//  - 5 Config Profile Slots (%TEMP%\mars_config_slot_N_miside.cfg) + Custom Any-Key Rebinds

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
    std::wstring path = GetMarsLogDir() + L"\\mars_miside.log";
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

static int   gThemeIdx  = 3; // Default Neon Magenta / Mita Pink if no mars_theme.cfg
static float gMenuAlpha = 0.86f;
static float gUiScale   = 1.25f;

// ============================================================================
// FEATURE STATE & TELEMETRY
// ============================================================================
static bool  gMenu = true;
static int   gTab  = 0; // 0=Mita&AI, 1=Player&World, 2=Unlocks&Dev, 3=MiniGames, 4=Config&Keys

// Tab 0: Mita & Threat Control
static bool  gGodMode         = false;
static bool  gFreezeMita      = false;
static bool  gEspMita         = true;
static bool  gEspThreats      = true;
static bool  gEspChibi        = false;
static bool  gEspSnaplines    = false;
static bool  gMitaLookAtMe    = false;
static bool  gMitaCustomSpeed = false;
static float gMitaSpeed       = 3.5f;
static float gEspMaxDist      = 40.0f;

// Tab 1: Player, Doors & World
static bool  gAutoUnlockDoors = false;
static bool  gEspDoors        = false;
static bool  gEspItems        = false;
static bool  gFreeMoveCutscene= false;
static bool  gPlayerNoclip    = false;
static bool  gLongReach       = false;
static bool  gPlayerSpeedOn   = false;
static float gPlayerSpeedMult = 1.8f;
static float gNoclipSpeed     = 10.0f;
static bool  gCustomFovOn     = false;
static float gCustomFov       = 85.0f;

// Tab 2: Outfits, Dev Console & World
static bool  gUnlockDevConsole= false;
static bool  gAlwaysPhotomode = false;
static bool  gAlwaysSkipDlg   = false;
static bool  gDisableCensor   = false;
static bool  gThemeHalloween  = false;
static bool  gThemeChristmas  = false;
static bool  gOverrideCloth   = false;
static int   gClothIdx        = 0;
static int   gClothVarIdx     = 0;
static bool  gTimeScaleOn     = false;
static float gTimeScaleVal    = 1.0f;

// Tab 3: Mini-Games & Achievements
static bool  gInfTamaEnergy   = false;
static bool  gGodCards        = false;
static bool  gReadyCassettes  = false;

// Keybinds
static int   gKeyMenu         = VK_INSERT;
static int   gKeyUnlockDoors  = VK_F6;
static int   gKeyFreezeMita   = VK_F7;
static int   gKeyTpMita       = VK_F8;
static int   gKeyNoclip       = VK_F9;
static int   gKeyUnload       = VK_END;
static int   gRebindingIdx    = -1; // -1 none, 0..5

// Config Slots
static int   gSelectedCfgSlot = 0;
static int   gStartupCfgSlot  = -1;
static std::wstring gCfgStatus = L"Select a profile slot to Save or Load";
static const wchar_t* kConfigSlotNames[5] = {
    L"Slot 1 — Story Helper + ESP",
    L"Slot 2 — Full Survival Immunity",
    L"Slot 3 — Explorer / Noclip / Doors",
    L"Slot 4 — Custom Profile A",
    L"Slot 5 — Custom Profile B"
};

// Action Queue (Executed safely on Unity main thread inside PlayerMove::Update / Menu::Update)
enum ActionKind {
    ACT_NONE = 0,
    ACT_TP_MITA_TO_ME,
    ACT_TP_ME_TO_MITA,
    ACT_DEACTIVATE_MANNEQUINS,
    ACT_CYCLE_MITA_EMOTION,
    ACT_UNLOCK_ALL_DOORS,
    ACT_OPEN_ALL_DOORS,
    ACT_BREAK_CUTSCENE,
    ACT_TOGGLE_BUILTIN_CAMFLY,
    ACT_UNLOCK_OUTFITS_PEACE,
    ACT_OPEN_PHOTOMODE,
    ACT_TOGGLE_DEV_TRIGGERS,
    ACT_TOGGLE_DEV_INFO,
    ACT_APPLY_CLOTH,
    ACT_ADD_TAMA_COINS,
    ACT_UNLOCK_ACHIEVEMENTS,
    ACT_STOP_TETRIS,
};

struct PendingAction {
    ActionKind kind;
    int iArg;
};

static std::mutex gActionMtx;
static std::vector<PendingAction> gActionQueue;

static void EnqueueAction(ActionKind kind, int iArg = 0)
{
    PendingAction pa{ kind, iArg };
    std::lock_guard<std::mutex> lk(gActionMtx);
    gActionQueue.push_back(pa);
}

// Live Telemetry (Updated cleanly on main thread, read by UI thread)
struct LiveTelemetry {
    bool inGame;
    char sceneName[64];
    int mitaCount;
    int mannequinCount;
    int doorCount;
    int lockedDoorCount;
    int itemCount;
    int outfitCount;
    int achievUnlocked;
    int achievTotal;
    float px, py, pz;
    float mitaDist;
    int emotionIdx;
};
static LiveTelemetry gStats{};

// Double-buffered projected 2D ESP items (projected on Unity main thread -> drawn lock-free on Present!)
enum EspCategory : uint8_t {
    ESP_MITA = 0,
    ESP_THREAT = 1,
    ESP_CHIBI = 2,
    ESP_DOOR_LOCKED = 3,
    ESP_DOOR_OPEN = 4,
    ESP_ITEM = 5
};

struct EspItem {
    EspCategory cat;
    bool hasBox;
    float x, y, w, h; // screen coords (pixels, top-left origin)
    float cx, cy;     // anchor center
    float dist;       // meters
    char label[48];
};

static std::mutex gEspMtx;
static std::vector<EspItem> gEspDrawList;

// Toast Status Banner
static std::wstring gToastText = L"MARS MiSide Injected — Press [INS] to Toggle";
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
    unsigned int seed = 0x517A900Du;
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
    return GetTempDirStr() + L"mars_config_slot_" + std::to_wstring(slot + 1) + L"_miside.cfg";
}

static void SaveStartupPref()
{
    std::wstring path = GetTempDirStr() + L"mars_config_startup_miside.cfg";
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
    fprintf(f, "theme=%d\n",       gThemeIdx);
    fprintf(f, "alpha=%.3f\n",     gMenuAlpha);
    fprintf(f, "uiscale=%.3f\n",   gUiScale);
    fprintf(f, "god=%d\n",         gGodMode ? 1 : 0);
    fprintf(f, "freeze=%d\n",      gFreezeMita ? 1 : 0);
    fprintf(f, "espmita=%d\n",     gEspMita ? 1 : 0);
    fprintf(f, "espthreat=%d\n",   gEspThreats ? 1 : 0);
    fprintf(f, "espchibi=%d\n",    gEspChibi ? 1 : 0);
    fprintf(f, "espsnap=%d\n",     gEspSnaplines ? 1 : 0);
    fprintf(f, "mitalook=%d\n",    gMitaLookAtMe ? 1 : 0);
    fprintf(f, "mitaspdon=%d\n",   gMitaCustomSpeed ? 1 : 0);
    fprintf(f, "mitaspd=%.2f\n",   gMitaSpeed);
    fprintf(f, "espdist=%.1f\n",   gEspMaxDist);
    fprintf(f, "autounlock=%d\n",  gAutoUnlockDoors ? 1 : 0);
    fprintf(f, "espdoors=%d\n",    gEspDoors ? 1 : 0);
    fprintf(f, "espitems=%d\n",    gEspItems ? 1 : 0);
    fprintf(f, "freemove=%d\n",    gFreeMoveCutscene ? 1 : 0);
    fprintf(f, "noclip=%d\n",      gPlayerNoclip ? 1 : 0);
    fprintf(f, "reach=%d\n",       gLongReach ? 1 : 0);
    fprintf(f, "pspdon=%d\n",      gPlayerSpeedOn ? 1 : 0);
    fprintf(f, "pspdmult=%.2f\n",  gPlayerSpeedMult);
    fprintf(f, "noclipspd=%.2f\n", gNoclipSpeed);
    fprintf(f, "fovon=%d\n",       gCustomFovOn ? 1 : 0);
    fprintf(f, "fov=%.1f\n",       gCustomFov);
    fprintf(f, "devcon=%d\n",      gUnlockDevConsole ? 1 : 0);
    fprintf(f, "photomode=%d\n",   gAlwaysPhotomode ? 1 : 0);
    fprintf(f, "skipdlg=%d\n",     gAlwaysSkipDlg ? 1 : 0);
    fprintf(f, "nocensor=%d\n",    gDisableCensor ? 1 : 0);
    fprintf(f, "tsclon=%d\n",      gTimeScaleOn ? 1 : 0);
    fprintf(f, "tsclval=%.2f\n",   gTimeScaleVal);
    fprintf(f, "tamaeng=%d\n",     gInfTamaEnergy ? 1 : 0);
    fprintf(f, "godcards=%d\n",    gGodCards ? 1 : 0);
    fprintf(f, "cassettes=%d\n",   gReadyCassettes ? 1 : 0);
    fprintf(f, "kmenu=%d\n",       gKeyMenu);
    fprintf(f, "kdoors=%d\n",      gKeyUnlockDoors);
    fprintf(f, "kfreeze=%d\n",     gKeyFreezeMita);
    fprintf(f, "ktpmita=%d\n",     gKeyTpMita);
    fprintf(f, "knoclip=%d\n",     gKeyNoclip);
    fprintf(f, "kunload=%d\n",     gKeyUnload);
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
        else if (sscanf_s(line, "god=%d", &iv) == 1)        gGodMode = (iv != 0);
        else if (sscanf_s(line, "freeze=%d", &iv) == 1)     gFreezeMita = (iv != 0);
        else if (sscanf_s(line, "espmita=%d", &iv) == 1)    gEspMita = (iv != 0);
        else if (sscanf_s(line, "espthreat=%d", &iv) == 1)  gEspThreats = (iv != 0);
        else if (sscanf_s(line, "espchibi=%d", &iv) == 1)   gEspChibi = (iv != 0);
        else if (sscanf_s(line, "espsnap=%d", &iv) == 1)    gEspSnaplines = (iv != 0);
        else if (sscanf_s(line, "mitalook=%d", &iv) == 1)   gMitaLookAtMe = (iv != 0);
        else if (sscanf_s(line, "mitaspdon=%d", &iv) == 1)  gMitaCustomSpeed = (iv != 0);
        else if (sscanf_s(line, "mitaspd=%f", &fv) == 1)    gMitaSpeed = std::clamp(fv, 0.0f, 15.0f);
        else if (sscanf_s(line, "espdist=%f", &fv) == 1)    gEspMaxDist = std::clamp(fv, 5.0f, 120.0f);
        else if (sscanf_s(line, "autounlock=%d", &iv) == 1) gAutoUnlockDoors = (iv != 0);
        else if (sscanf_s(line, "espdoors=%d", &iv) == 1)   gEspDoors = (iv != 0);
        else if (sscanf_s(line, "espitems=%d", &iv) == 1)   gEspItems = (iv != 0);
        else if (sscanf_s(line, "freemove=%d", &iv) == 1)   gFreeMoveCutscene = (iv != 0);
        else if (sscanf_s(line, "noclip=%d", &iv) == 1)     gPlayerNoclip = (iv != 0);
        else if (sscanf_s(line, "reach=%d", &iv) == 1)      gLongReach = (iv != 0);
        else if (sscanf_s(line, "pspdon=%d", &iv) == 1)     gPlayerSpeedOn = (iv != 0);
        else if (sscanf_s(line, "pspdmult=%f", &fv) == 1)   gPlayerSpeedMult = std::clamp(fv, 0.5f, 5.0f);
        else if (sscanf_s(line, "noclipspd=%f", &fv) == 1)  gNoclipSpeed = std::clamp(fv, 2.0f, 40.0f);
        else if (sscanf_s(line, "fovon=%d", &iv) == 1)      gCustomFovOn = (iv != 0);
        else if (sscanf_s(line, "fov=%f", &fv) == 1)        gCustomFov = std::clamp(fv, 50.0f, 120.0f);
        else if (sscanf_s(line, "devcon=%d", &iv) == 1)     gUnlockDevConsole = (iv != 0);
        else if (sscanf_s(line, "photomode=%d", &iv) == 1)  gAlwaysPhotomode = (iv != 0);
        else if (sscanf_s(line, "skipdlg=%d", &iv) == 1)    gAlwaysSkipDlg = (iv != 0);
        else if (sscanf_s(line, "nocensor=%d", &iv) == 1)   gDisableCensor = (iv != 0);
        else if (sscanf_s(line, "tsclon=%d", &iv) == 1)     gTimeScaleOn = (iv != 0);
        else if (sscanf_s(line, "tsclval=%f", &fv) == 1)    gTimeScaleVal = std::clamp(fv, 0.1f, 5.0f);
        else if (sscanf_s(line, "tamaeng=%d", &iv) == 1)    gInfTamaEnergy = (iv != 0);
        else if (sscanf_s(line, "godcards=%d", &iv) == 1)   gGodCards = (iv != 0);
        else if (sscanf_s(line, "cassettes=%d", &iv) == 1)  gReadyCassettes = (iv != 0);
        else if (sscanf_s(line, "kmenu=%d", &iv) == 1 && iv > 0)   gKeyMenu = iv;
        else if (sscanf_s(line, "kdoors=%d", &iv) == 1 && iv > 0)  gKeyUnlockDoors = iv;
        else if (sscanf_s(line, "kfreeze=%d", &iv) == 1 && iv > 0) gKeyFreezeMita = iv;
        else if (sscanf_s(line, "ktpmita=%d", &iv) == 1 && iv > 0) gKeyTpMita = iv;
        else if (sscanf_s(line, "knoclip=%d", &iv) == 1 && iv > 0) gKeyNoclip = iv;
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
    FILE* f = _wfopen((GetTempDirStr() + L"mars_config_startup_miside.cfg").c_str(), L"r");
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

static size_t CalcInsnLenX64(const uint8_t* p, int* outRipDispOffset, int* outImmSize)
{
    *outRipDispOffset = -1;
    *outImmSize = 0;
    const uint8_t* s = p;
    bool opSize66 = false;
    bool addrSize67 = false;
    uint8_t rex = 0;

    while (true) {
        uint8_t c = *p;
        if (c == 0x66) { opSize66 = true; p++; }
        else if (c == 0x67) { addrSize67 = true; p++; }
        else if (c == 0xF0 || c == 0xF2 || c == 0xF3 || c == 0x2E || c == 0x36 || c == 0x3E || c == 0x26 || c == 0x64 || c == 0x65) { p++; }
        else if ((c & 0xF0) == 0x40) { rex = c; p++; break; }
        else break;
    }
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
        if (mod != 3 && rm == 4 && !addrSize67) p++;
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

    // Skip if already hooked at same address
    for (auto* rec : gAllHooks) {
        if (rec && rec->target == target && rec->installed) {
            MarsLog("[Hook] %s shares address %p with existing hook, skipping duplicate", label, target);
            return false;
        }
    }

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
        tp += 16;
    }
    uint8_t* tramp = tp;

    for (const auto& pc : pieces) {
        const uint8_t* src = code + pc.off;
        if (src[0] == 0xE8 || src[0] == 0xE9) {
            int32_t rel = *(const int32_t*)(src + 1);
            uintptr_t dest = (uintptr_t)(src + 5 + rel);
            intptr_t newRel = (intptr_t)dest - (intptr_t)(tp + 5);
            if (newRel < INT32_MIN || newRel > INT32_MAX) return false;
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
                if (newDisp < INT32_MIN || newDisp > INT32_MAX) return false;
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
    MarsLog("[Hook] Installed %s at %p (mode=%s, origLen=%zu)", label, target, useNear5 ? "E9-5" : "Abs14", totalLen);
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
// IL2CPP REFLECTION API + VERIFIED MISIDE CLASSES & METHODS
// ============================================================================
struct Il2CppDomain;
struct Il2CppAssembly;
struct Il2CppImage;
struct Il2CppClass;
struct Il2CppType;
struct FieldInfo;
struct MethodInfo;
struct Il2CppObject { Il2CppClass* klass; void* monitor; };
struct Il2CppString { Il2CppObject obj; int32_t length; wchar_t chars[1]; };
struct Il2CppArray  { Il2CppObject obj; void* bounds; uintptr_t max_length; void* items[1]; };
struct Vec3 { float x, y, z; };

typedef Il2CppDomain*       (*fn_domain_get)();
typedef const Il2CppAssembly** (*fn_domain_get_assemblies)(const Il2CppDomain*, size_t*);
typedef Il2CppAssembly*     (*fn_domain_assembly_open)(Il2CppDomain*, const char*);
typedef const Il2CppImage*  (*fn_assembly_get_image)(const Il2CppAssembly*);
typedef Il2CppClass*        (*fn_class_from_name)(const Il2CppImage*, const char*, const char*);
typedef Il2CppClass*        (*fn_class_get_parent)(Il2CppClass*);
typedef const char*         (*fn_class_get_name)(Il2CppClass*);
typedef const Il2CppType*   (*fn_class_get_type)(Il2CppClass*);
typedef Il2CppObject*       (*fn_type_get_object)(const Il2CppType*);
typedef const char*         (*fn_type_get_name)(const Il2CppType*);
typedef Il2CppClass*        (*fn_class_from_type)(const Il2CppType*);
typedef const MethodInfo*   (*fn_class_get_method_from_name)(Il2CppClass*, const char*, int);
typedef const MethodInfo*   (*fn_class_get_methods)(Il2CppClass*, void**);
typedef const Il2CppType*   (*fn_method_get_param)(const MethodInfo*, uint32_t);
typedef bool                (*fn_method_is_generic)(const MethodInfo*);
typedef FieldInfo*          (*fn_class_get_field_from_name)(Il2CppClass*, const char*);
typedef size_t              (*fn_field_get_offset)(FieldInfo*);
typedef int                 (*fn_field_get_flags)(FieldInfo*);
typedef const Il2CppType*   (*fn_field_get_type)(FieldInfo*);
typedef void                (*fn_field_static_get_value)(FieldInfo*, void*);
typedef void                (*fn_field_static_set_value)(FieldInfo*, void*);
typedef Il2CppString*       (*fn_string_new)(const char*);
typedef void*               (*fn_thread_attach)(Il2CppDomain*);
typedef Il2CppObject*       (*fn_runtime_invoke)(const MethodInfo*, void*, void**, Il2CppObject**);

static struct Il2CppApi {
    fn_domain_get                 domain_get;
    fn_domain_get_assemblies      domain_get_assemblies;
    fn_domain_assembly_open       domain_assembly_open;
    fn_assembly_get_image         assembly_get_image;
    fn_class_from_name            class_from_name;
    fn_class_get_parent           class_get_parent;
    fn_class_get_name             class_get_name;
    fn_class_get_type             class_get_type;
    fn_type_get_object            type_get_object;
    fn_type_get_name              type_get_name;
    fn_class_from_type            class_from_type;
    fn_class_get_method_from_name class_get_method_from_name;
    fn_class_get_methods          class_get_methods;
    fn_method_get_param           method_get_param;
    fn_method_is_generic          method_is_generic;
    fn_class_get_field_from_name  class_get_field_from_name;
    fn_field_get_offset           field_get_offset;
    fn_field_get_flags            field_get_flags;
    fn_field_get_type             field_get_type;
    fn_field_static_get_value     field_static_get_value;
    fn_field_static_set_value     field_static_set_value;
    fn_string_new                 string_new;
    fn_thread_attach              thread_attach;
    fn_runtime_invoke             runtime_invoke;
} gIl2;

static bool gIl2Ready = false;
static Il2CppDomain* gDomain = nullptr;
static std::vector<const Il2CppImage*> gAllImages;

static void RefreshImageList()
{
    gAllImages.clear();
    if (!gDomain || !gIl2.domain_get_assemblies || !gIl2.assembly_get_image) return;
    size_t cnt = 0;
    const Il2CppAssembly** list = gIl2.domain_get_assemblies(gDomain, &cnt);
    if (list && cnt > 0) {
        for (size_t i = 0; i < cnt; i++) {
            const Il2CppImage* img = gIl2.assembly_get_image(list[i]);
            if (img) gAllImages.push_back(img);
        }
    }
}

static Il2CppClass* FindClassAny(const char* ns, const char* name)
{
    if (!gIl2.class_from_name) return nullptr;
    for (const Il2CppImage* img : gAllImages) {
        Il2CppClass* k = gIl2.class_from_name(img, ns, name);
        if (k) return k;
    }
    return nullptr;
}

static const MethodInfo* FindMethodWalk(Il2CppClass* k, const char* name, int argc)
{
    while (k && gIl2.class_get_method_from_name) {
        const MethodInfo* m = gIl2.class_get_method_from_name(k, name, argc);
        if (m) return m;
        k = gIl2.class_get_parent ? gIl2.class_get_parent(k) : nullptr;
    }
    return nullptr;
}

static FieldInfo* FindFieldInfoWalk(Il2CppClass* k, const char* name)
{
    while (k && gIl2.class_get_field_from_name) {
        FieldInfo* f = gIl2.class_get_field_from_name(k, name);
        if (f) return f;
        k = gIl2.class_get_parent ? gIl2.class_get_parent(k) : nullptr;
    }
    return nullptr;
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

// Unified static/instance field helpers using FIELD_ATTRIBUTE_STATIC (0x0010)
static constexpr int kFieldStaticFlag = 0x0010;

template <typename T>
static bool ReadField(Il2CppClass* k, void* obj, const char* name, T& outVal)
{
    FieldInfo* f = FindFieldInfoWalk(k, name);
    if (!f || !gIl2.field_get_flags) return false;
    int flags = gIl2.field_get_flags(f);
    if (flags & kFieldStaticFlag) {
        if (!gIl2.field_static_get_value) return false;
        gIl2.field_static_get_value(f, &outVal);
        return true;
    }
    if (!obj || !gIl2.field_get_offset) return false;
    size_t off = gIl2.field_get_offset(f);
    outVal = ReadMem<T>(obj, off);
    return true;
}

template <typename T>
static bool WriteField(Il2CppClass* k, void* obj, const char* name, const T& val)
{
    FieldInfo* f = FindFieldInfoWalk(k, name);
    if (!f || !gIl2.field_get_flags) return false;
    int flags = gIl2.field_get_flags(f);
    if (flags & kFieldStaticFlag) {
        if (!gIl2.field_static_set_value) return false;
        T copy = val;
        gIl2.field_static_set_value(f, &copy);
        return true;
    }
    if (!obj || !gIl2.field_get_offset) return false;
    size_t off = gIl2.field_get_offset(f);
    WriteMem<T>(obj, off, val);
    return true;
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

// ============================================================================
// RESOLVED MISIDE & UNITY REFERENCES
// ============================================================================
static struct MiSideRefs {
    // UnityEngine Core
    Il2CppClass* kObject       = nullptr;
    Il2CppClass* kGameObject   = nullptr;
    Il2CppClass* kComponent    = nullptr;
    Il2CppClass* kTransform    = nullptr;
    Il2CppClass* kCamera       = nullptr;
    Il2CppClass* kTime         = nullptr;
    Il2CppClass* kRigidbody    = nullptr;
    Il2CppClass* kCollider     = nullptr;
    Il2CppClass* kNavMeshAgent = nullptr;

    size_t oCachedPtr = 0x10;

    const MethodInfo* mObjFindAll2      = nullptr; // FindObjectsOfType(Type, bool)
    const MethodInfo* mObjGetName       = nullptr;
    const MethodInfo* mGoGetActive      = nullptr;
    const MethodInfo* mCompGetTransform = nullptr;
    const MethodInfo* mCompGetGo        = nullptr;
    const MethodInfo* mTrGetPos         = nullptr; // get_position_Injected(out Vec3)
    const MethodInfo* mTrSetPos         = nullptr; // set_position_Injected(in Vec3)
    const MethodInfo* mTrGetForward     = nullptr; // get_forward()
    const MethodInfo* mTrGetRight       = nullptr; // get_right()
    const MethodInfo* mTrGetUp          = nullptr; // get_up()
    const MethodInfo* mCamGetMain       = nullptr;
    const MethodInfo* mCamW2S           = nullptr; // WorldToScreenPoint_Injected(in Vec3, int eye, out Vec3)
    const MethodInfo* mCamGetW          = nullptr;
    const MethodInfo* mCamGetH          = nullptr;
    const MethodInfo* mTimeSetScale     = nullptr;
    const MethodInfo* mTimeGetDt        = nullptr;
    const MethodInfo* mTimeGetFrame     = nullptr;
    const MethodInfo* mRbSetGravity     = nullptr;
    const MethodInfo* mRbSetKinematic   = nullptr;
    const MethodInfo* mRbSetVelocity    = nullptr;
    const MethodInfo* mColSetEnabled    = nullptr;
    const MethodInfo* mNmaSetSpeed      = nullptr;
    const MethodInfo* mNmaSetStopped    = nullptr;
    const MethodInfo* mNmaWarp          = nullptr; // Warp_Injected(in Vec3)

    // MiSide Classes
    Il2CppClass* kGlobalGame        = nullptr;
    Il2CppClass* kPlayerMove        = nullptr;
    Il2CppClass* kGameController    = nullptr;
    Il2CppClass* kMitaPerson        = nullptr;
    Il2CppClass* kMobManeken        = nullptr;
    Il2CppClass* kMobChibiMita      = nullptr;
    Il2CppClass* kLoc6Killer        = nullptr;
    Il2CppClass* kLoc8Broke         = nullptr;
    Il2CppClass* kLoc8Slouch        = nullptr;
    Il2CppClass* kObjectDoor        = nullptr;
    Il2CppClass* kItemInteractive   = nullptr;
    Il2CppClass* kMenu              = nullptr;
    Il2CppClass* kMenuClothesCase   = nullptr;
    Il2CppClass* kConsoleMain       = nullptr;
    Il2CppClass* kConsoleCall       = nullptr;
    Il2CppClass* kTamaCartridge     = nullptr;
    Il2CppClass* kTamaMiniCase      = nullptr;
    Il2CppClass* kLoc4CardGame      = nullptr;
    Il2CppClass* kLoc4CardMemory    = nullptr;
    Il2CppClass* kAchievCtrl        = nullptr;
    Il2CppClass* kAchievValues      = nullptr;

    // Key Methods
    const MethodInfo* mPlayerUpdate     = nullptr;
    const MethodInfo* mMenuUpdate       = nullptr;
    const MethodInfo* mLoc6Kill         = nullptr;
    const MethodInfo* mLoc6PlayerLose   = nullptr;
    const MethodInfo* mManekenKill      = nullptr;
    const MethodInfo* mManekenBite      = nullptr;
    const MethodInfo* mManekenDeact     = nullptr;
    const MethodInfo* mManekenStop      = nullptr;
    const MethodInfo* mLoc8Molest       = nullptr;
    const MethodInfo* mMitaStop         = nullptr;
    const MethodInfo* mMitaEmotionFast  = nullptr;
    const MethodInfo* mMitaEmotion      = nullptr;
    const MethodInfo* mMitaTeleport     = nullptr;
    const MethodInfo* mPlayerReset      = nullptr;
    const MethodInfo* mPlayerTpVec      = nullptr;
    const MethodInfo* mGcCutsceneStop   = nullptr;
    const MethodInfo* mGcFirstPerson    = nullptr;
    const MethodInfo* mGcPhotomode      = nullptr;
    const MethodInfo* mGcTetrisStop     = nullptr;
    const MethodInfo* mDoorOpened       = nullptr;
    const MethodInfo* mDoorOpenAngle    = nullptr;
    const MethodInfo* mDoorLock         = nullptr;
    const MethodInfo* mClothOpen        = nullptr;
    const MethodInfo* mMenuHolidays     = nullptr;
    const MethodInfo* mConCamFly        = nullptr;
    const MethodInfo* mConShowTrig      = nullptr;
    const MethodInfo* mConShowInfo      = nullptr;
    const MethodInfo* mAchievComplete   = nullptr;
    const MethodInfo* mAchievSteamCheck = nullptr;
} gR;

static bool IsAliveUnityObj(void* obj)
{
    if (!obj) return false;
    return ReadMem<void*>(obj, gR.oCachedPtr) != nullptr;
}

static Vec3 GetTransformPos(void* tr)
{
    Vec3 p{};
    if (!IsAliveUnityObj(tr) || !MethodPtr(gR.mTrGetPos)) return p;
    ((void(__fastcall*)(void*, Vec3*, const MethodInfo*))MethodPtr(gR.mTrGetPos))(tr, &p, gR.mTrGetPos);
    return p;
}

static void SetTransformPos(void* tr, const Vec3& p)
{
    if (!IsAliveUnityObj(tr) || !MethodPtr(gR.mTrSetPos)) return;
    ((void(__fastcall*)(void*, const Vec3*, const MethodInfo*))MethodPtr(gR.mTrSetPos))(tr, &p, gR.mTrSetPos);
}

static Vec3 InvokeVec3Getter(void* tr, const MethodInfo* m, Vec3 fallback)
{
    if (!IsAliveUnityObj(tr) || !m || !gIl2.runtime_invoke) return fallback;
    Il2CppObject* exc = nullptr;
    Il2CppObject* ret = gIl2.runtime_invoke(m, tr, nullptr, &exc);
    if (exc || !ret) return fallback;
    return *(const Vec3*)((const uint8_t*)ret + sizeof(Il2CppObject));
}

static void* GetCompTransform(void* comp)
{
    if (!IsAliveUnityObj(comp) || !MethodPtr(gR.mCompGetTransform)) return nullptr;
    return ((void*(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mCompGetTransform))(comp, gR.mCompGetTransform);
}

static void* GetCompGameObject(void* comp)
{
    if (!IsAliveUnityObj(comp) || !MethodPtr(gR.mCompGetGo)) return nullptr;
    return ((void*(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mCompGetGo))(comp, gR.mCompGetGo);
}

static bool IsGameObjActive(void* go)
{
    if (!IsAliveUnityObj(go) || !MethodPtr(gR.mGoGetActive)) return false;
    return ((uint8_t(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mGoGetActive))(go, gR.mGoGetActive) != 0;
}

static std::string GetUnityObjName(void* obj)
{
    if (!IsAliveUnityObj(obj) || !MethodPtr(gR.mObjGetName)) return {};
    Il2CppString* s = ((Il2CppString*(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mObjGetName))(obj, gR.mObjGetName);
    return Il2StrToUtf8(s);
}

static std::vector<void*> FindObjectsOfClass(Il2CppClass* klass, bool includeInactive = false)
{
    std::vector<void*> res;
    if (!klass || !gR.mObjFindAll2 || !gIl2.class_get_type || !gIl2.type_get_object || !gIl2.runtime_invoke)
        return res;
    const Il2CppType* t = gIl2.class_get_type(klass);
    if (!t) return res;
    Il2CppObject* typeObj = gIl2.type_get_object(t);
    if (!typeObj) return res;

    uint8_t inc = includeInactive ? 1 : 0;
    void* params[2] = { typeObj, &inc };
    Il2CppObject* exc = nullptr;
    Il2CppArray* arr = (Il2CppArray*)gIl2.runtime_invoke(gR.mObjFindAll2, nullptr, params, &exc);
    if (exc || !arr) return res;

    res.reserve(arr->max_length);
    for (uintptr_t i = 0; i < arr->max_length; i++) {
        void* item = arr->items[i];
        if (IsAliveUnityObj(item)) res.push_back(item);
    }
    return res;
}

// ============================================================================
// CACHED OBJECT STATE & RESTORABLE MODIFIERS
// ============================================================================
struct MitaSpeedBackup { float nmaSpeed; };
struct PlayerSpeedBackup { float spd, animSpd, spdPlayer; };
struct OrigPhysicsBackup { bool valid, usedGravity, isKinematic, colEnabled; };

static std::unordered_map<void*, MitaSpeedBackup> gOrigMitaSpeeds;
static std::unordered_map<void*, PlayerSpeedBackup> gOrigPlayerSpeeds;
static std::unordered_map<void*, OrigPhysicsBackup> gOrigPlayerPhys;
static int gCurrentEmotionIdx = 0;

static void RestoreMiSideStateOnUnload()
{
    if (!gIl2Ready || !gDomain) return;
    if (gIl2.thread_attach) gIl2.thread_attach(gDomain);
    if (gTimeScaleOn && MethodPtr(gR.mTimeSetScale)) {
        ((void(__fastcall*)(float, const MethodInfo*))MethodPtr(gR.mTimeSetScale))(1.0f, gR.mTimeSetScale);
    }
    for (auto& kv : gOrigMitaSpeeds) {
        if (IsAliveUnityObj(kv.first)) {
            WriteField<float>(gR.kMitaPerson, kv.first, "nmaSpeed", kv.second.nmaSpeed);
            void* nma = nullptr;
            if (ReadField<void*>(gR.kMitaPerson, kv.first, "nma", nma) && IsAliveUnityObj(nma)) {
                if (MethodPtr(gR.mNmaSetStopped))
                    ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mNmaSetStopped))(nma, 0, gR.mNmaSetStopped);
                if (MethodPtr(gR.mNmaSetSpeed))
                    ((void(__fastcall*)(void*, float, const MethodInfo*))MethodPtr(gR.mNmaSetSpeed))(nma, kv.second.nmaSpeed, gR.mNmaSetSpeed);
            }
        }
    }
    for (auto& kv : gOrigPlayerSpeeds) {
        if (IsAliveUnityObj(kv.first)) {
            WriteField<float>(gR.kPlayerMove, kv.first, "speed", kv.second.spd);
            WriteField<float>(gR.kPlayerMove, kv.first, "speedAnim", kv.second.animSpd);
            WriteField<float>(gR.kPlayerMove, kv.first, "speedPlayer", kv.second.spdPlayer);
        }
    }
    for (auto& kv : gOrigPlayerPhys) {
        if (IsAliveUnityObj(kv.first) && kv.second.valid) {
            void* rb = nullptr;
            if (ReadField<void*>(gR.kPlayerMove, kv.first, "rb", rb) && IsAliveUnityObj(rb)) {
                if (MethodPtr(gR.mRbSetGravity))
                    ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mRbSetGravity))(rb, kv.second.usedGravity ? 1 : 0, gR.mRbSetGravity);
                if (MethodPtr(gR.mRbSetKinematic))
                    ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mRbSetKinematic))(rb, kv.second.isKinematic ? 1 : 0, gR.mRbSetKinematic);
            }
            void* cap = nullptr;
            if (ReadField<void*>(gR.kPlayerMove, kv.first, "capsule", cap) && IsAliveUnityObj(cap) && MethodPtr(gR.mColSetEnabled)) {
                ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mColSetEnabled))(cap, kv.second.colEnabled ? 1 : 0, gR.mColSetEnabled);
            }
        }
    }
    gOrigMitaSpeeds.clear();
    gOrigPlayerSpeeds.clear();
    gOrigPlayerPhys.clear();
}

// ============================================================================
// MAIN-THREAD GAME TICK & HOOKS
// ============================================================================
using fnVoidMethod_t = void(__fastcall*)(void*, const MethodInfo*);
static fnVoidMethod_t oPlayerUpdate   = nullptr;
static fnVoidMethod_t oMenuUpdate     = nullptr;
static fnVoidMethod_t oLoc6Kill       = nullptr;
static fnVoidMethod_t oLoc6PlayerLose = nullptr;
static fnVoidMethod_t oManekenKill    = nullptr;
static fnVoidMethod_t oManekenBite    = nullptr;
static fnVoidMethod_t oLoc8Molest     = nullptr;

struct CachedSceneObjects {
    int lastScanFrame = -1000;
    std::vector<void*> players;
    std::vector<void*> gameCtrls;
    std::vector<void*> menus;
    std::vector<void*> mitas;
    std::vector<void*> manekens;
    std::vector<void*> chibis;
    std::vector<void*> loc6s;
    std::vector<void*> loc8Brokes;
    std::vector<void*> loc8Slouches;
    std::vector<void*> doors;
    std::vector<void*> items;
    std::vector<void*> clothCases;
    std::vector<void*> conCalls;
    std::vector<void*> conMains;
    std::vector<void*> tamaCarts;
    std::vector<void*> tamaCases;
    std::vector<void*> cardGames;
    std::vector<void*> achievCtrls;
} gCache;

static void RefreshSceneCache(bool force)
{
    int curFrame = MethodPtr(gR.mTimeGetFrame)
        ? ((int(__fastcall*)(const MethodInfo*))MethodPtr(gR.mTimeGetFrame))(gR.mTimeGetFrame)
        : 0;
    if (!force && (curFrame - gCache.lastScanFrame) < 35) return;
    gCache.lastScanFrame = curFrame;

    gCache.players      = FindObjectsOfClass(gR.kPlayerMove, false);
    gCache.gameCtrls    = FindObjectsOfClass(gR.kGameController, false);
    gCache.menus        = FindObjectsOfClass(gR.kMenu, false);
    gCache.mitas        = FindObjectsOfClass(gR.kMitaPerson, false);
    gCache.manekens     = FindObjectsOfClass(gR.kMobManeken, false);
    gCache.chibis       = FindObjectsOfClass(gR.kMobChibiMita, false);
    gCache.loc6s        = FindObjectsOfClass(gR.kLoc6Killer, false);
    gCache.loc8Brokes   = FindObjectsOfClass(gR.kLoc8Broke, false);
    gCache.loc8Slouches = FindObjectsOfClass(gR.kLoc8Slouch, false);
    gCache.doors        = FindObjectsOfClass(gR.kObjectDoor, false);
    gCache.items        = FindObjectsOfClass(gR.kItemInteractive, false);
    gCache.clothCases   = FindObjectsOfClass(gR.kMenuClothesCase, true);
    gCache.conCalls     = FindObjectsOfClass(gR.kConsoleCall, true);
    gCache.conMains     = FindObjectsOfClass(gR.kConsoleMain, true);
    gCache.tamaCarts    = FindObjectsOfClass(gR.kTamaCartridge, false);
    gCache.tamaCases    = FindObjectsOfClass(gR.kTamaMiniCase, false);
    gCache.cardGames    = FindObjectsOfClass(gR.kLoc4CardGame, false);
    gCache.achievCtrls  = FindObjectsOfClass(gR.kAchievCtrl, true);
}

static bool ProjectWorldToScreen(void* cam, int camW, int camH, const Vec3& wp, float& outX, float& outY, float& outZ)
{
    if (!IsAliveUnityObj(cam) || !MethodPtr(gR.mCamW2S) || camW <= 0 || camH <= 0) return false;
    Vec3 res{};
    // WorldToScreenPoint_Injected(Camera* this, const Vec3* pos, int eye /*2=Mono*/, Vec3* ret)
    ((void(__fastcall*)(void*, const Vec3*, int, Vec3*, const MethodInfo*))MethodPtr(gR.mCamW2S))(cam, &wp, 2, &res, gR.mCamW2S);
    if (res.z <= 0.08f) return false;
    outX = res.x * ((float)gViewportW / (float)camW);
    outY = (float)gViewportH - res.y * ((float)gViewportH / (float)camH);
    outZ = res.z;
    return (outX > -200.0f && outX < (float)gViewportW + 200.0f && outY > -200.0f && outY < (float)gViewportH + 200.0f);
}

static void ExecuteActionOnMainThread(const PendingAction& act)
{
    RefreshSceneCache(true);

    void* player = (!gCache.players.empty() && IsAliveUnityObj(gCache.players[0])) ? gCache.players[0] : nullptr;
    void* gc     = (!gCache.gameCtrls.empty() && IsAliveUnityObj(gCache.gameCtrls[0])) ? gCache.gameCtrls[0] : nullptr;
    void* conCall= (!gCache.conCalls.empty() && IsAliveUnityObj(gCache.conCalls[0])) ? gCache.conCalls[0] : nullptr;

    switch (act.kind) {
    case ACT_TP_MITA_TO_ME: {
        if (!player) { ShowToast(L"Load into a chapter first!"); break; }
        void* pTr = GetCompTransform(player);
        Vec3 pPos = GetTransformPos(pTr);
        Vec3 fwd = InvokeVec3Getter(pTr, gR.mTrGetForward, { 0, 0, 1 });
        Vec3 dst{ pPos.x + fwd.x * 1.6f, pPos.y, pPos.z + fwd.z * 1.6f };
        int moved = 0;
        for (void* m : gCache.mitas) {
            if (!IsAliveUnityObj(m)) continue;
            void* mTr = GetCompTransform(m);
            SetTransformPos(mTr, dst);
            void* nma = nullptr;
            if (ReadField<void*>(gR.kMitaPerson, m, "nma", nma) && IsAliveUnityObj(nma) && MethodPtr(gR.mNmaWarp)) {
                uint8_t dummy = 0;
                ((uint8_t(__fastcall*)(void*, const Vec3*, const MethodInfo*))MethodPtr(gR.mNmaWarp))(nma, &dst, gR.mNmaWarp);
                (void)dummy;
            }
            if (gR.mMitaTeleport && gIl2.runtime_invoke) {
                // Check param0 type safely before invoking
                const Il2CppType* pt = gIl2.method_get_param ? gIl2.method_get_param(gR.mMitaTeleport, 0) : nullptr;
                const char* tn = (pt && gIl2.type_get_name) ? gIl2.type_get_name(pt) : nullptr;
                if (tn && strstr(tn, "Transform")) {
                    void* args[1] = { pTr };
                    Il2CppObject* exc = nullptr;
                    gIl2.runtime_invoke(gR.mMitaTeleport, m, args, &exc);
                }
            }
            moved++;
        }
        ShowToast(moved > 0 ? (L"Teleported " + std::to_wstring(moved) + L" Mita(s) to Player") : L"No Mita found in current scene");
        break;
    }
    case ACT_TP_ME_TO_MITA: {
        if (!player) { ShowToast(L"Load into a chapter first!"); break; }
        void* pTr = GetCompTransform(player);
        bool moved = false;
        for (void* m : gCache.mitas) {
            if (!IsAliveUnityObj(m)) continue;
            void* mTr = GetCompTransform(m);
            Vec3 mPos = GetTransformPos(mTr);
            Vec3 mFwd = InvokeVec3Getter(mTr, gR.mTrGetForward, { 0, 0, 1 });
            Vec3 dst{ mPos.x + mFwd.x * 1.4f, mPos.y + 0.1f, mPos.z + mFwd.z * 1.4f };
            SetTransformPos(pTr, dst);
            moved = true;
            break;
        }
        ShowToast(moved ? L"Teleported Player to Mita!" : L"No Mita found in current scene");
        break;
    }
    case ACT_DEACTIVATE_MANNEQUINS: {
        int cnt = 0;
        for (void* mk : gCache.manekens) {
            if (!IsAliveUnityObj(mk)) continue;
            WriteField<uint8_t>(gR.kMobManeken, mk, "dontKill", 1);
            WriteField<uint8_t>(gR.kMobManeken, mk, "stop", 1);
            WriteField<float>(gR.kMobManeken, mk, "speedNav", 0.0f);
            if (MethodPtr(gR.mManekenDeact)) {
                ((void(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mManekenDeact))(mk, gR.mManekenDeact);
            }
            cnt++;
        }
        ShowToast(cnt > 0 ? (L"Deactivated " + std::to_wstring(cnt) + L" Mannequins") : L"No Mannequins in current scene");
        break;
    }
    case ACT_CYCLE_MITA_EMOTION: {
        gCurrentEmotionIdx = (gCurrentEmotionIdx + 1) % 8;
        gStats.emotionIdx = gCurrentEmotionIdx;
        int cnt = 0;
        const MethodInfo* mf = gR.mMitaEmotionFast ? gR.mMitaEmotionFast : gR.mMitaEmotion;
        if (mf && gIl2.runtime_invoke) {
            const Il2CppType* pt = gIl2.method_get_param ? gIl2.method_get_param(mf, 0) : nullptr;
            const char* tn = (pt && gIl2.type_get_name) ? gIl2.type_get_name(pt) : nullptr;
            static const char* kEmoNames[8] = { "Smile", "Happy", "Angry", "Sad", "Shock", "Shy", "Crazy", "Idle" };
            for (void* m : gCache.mitas) {
                if (!IsAliveUnityObj(m)) continue;
                Il2CppObject* exc = nullptr;
                if (tn && strstr(tn, "String") && gIl2.string_new) {
                    void* args[1] = { gIl2.string_new(kEmoNames[gCurrentEmotionIdx]) };
                    gIl2.runtime_invoke(mf, m, args, &exc);
                } else {
                    int emo = gCurrentEmotionIdx;
                    void* args[1] = { &emo };
                    gIl2.runtime_invoke(mf, m, args, &exc);
                }
                cnt++;
            }
        }
        ShowToast(cnt > 0 ? (L"Mita Emotion -> #" + std::to_wstring(gCurrentEmotionIdx)) : L"No Mita in scene");
        break;
    }
    case ACT_UNLOCK_ALL_DOORS: {
        int cnt = 0;
        for (void* d : gCache.doors) {
            if (!IsAliveUnityObj(d)) continue;
            WriteField<uint8_t>(gR.kObjectDoor, d, "lockDoor", 0);
            if (MethodPtr(gR.mDoorLock))
                ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mDoorLock))(d, 0, gR.mDoorLock);
            cnt++;
        }
        ShowToast(L"Unlocked " + std::to_wstring(cnt) + L" Doors!");
        break;
    }
    case ACT_OPEN_ALL_DOORS: {
        int cnt = 0;
        for (void* d : gCache.doors) {
            if (!IsAliveUnityObj(d)) continue;
            WriteField<uint8_t>(gR.kObjectDoor, d, "lockDoor", 0);
            WriteField<uint8_t>(gR.kObjectDoor, d, "open", 1);
            if (MethodPtr(gR.mDoorLock))
                ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mDoorLock))(d, 0, gR.mDoorLock);
            if (MethodPtr(gR.mDoorOpened))
                ((void(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mDoorOpened))(d, gR.mDoorOpened);
            else if (MethodPtr(gR.mDoorOpenAngle))
                ((void(__fastcall*)(void*, float, const MethodInfo*))MethodPtr(gR.mDoorOpenAngle))(d, 95.0f, gR.mDoorOpenAngle);
            cnt++;
        }
        ShowToast(L"Opened & Unlocked " + std::to_wstring(cnt) + L" Doors!");
        break;
    }
    case ACT_BREAK_CUTSCENE: {
        if (gc) {
            if (MethodPtr(gR.mGcCutsceneStop))
                ((void(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mGcCutsceneStop))(gc, gR.mGcCutsceneStop);
            if (MethodPtr(gR.mGcFirstPerson))
                ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mGcFirstPerson))(gc, 1, gR.mGcFirstPerson);
            WriteField<uint8_t>(gR.kGameController, gc, "cutsceneRun", 0);
            WriteField<uint8_t>(gR.kGameController, gc, "canCastOff", 0);
        }
        if (player) {
            WriteField<uint8_t>(gR.kPlayerMove, player, "dontMove", 0);
            WriteField<uint8_t>(gR.kPlayerMove, player, "stopMouseMove", 0);
            WriteField<uint8_t>(gR.kPlayerMove, player, "blockInteractive", 0);
            if (MethodPtr(gR.mPlayerReset))
                ((void(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mPlayerReset))(player, gR.mPlayerReset);
        }
        ShowToast(L"Cleared Cutscene & Camera Lock!");
        break;
    }
    case ACT_TOGGLE_BUILTIN_CAMFLY: {
        static bool sCamFly = false;
        sCamFly = !sCamFly;
        if (conCall && MethodPtr(gR.mConCamFly)) {
            ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mConCamFly))(conCall, sCamFly ? 1 : 0, gR.mConCamFly);
            ShowToast(sCamFly ? L"Built-In Free Camera ON" : L"Built-In Free Camera OFF");
        } else {
            ShowToast(L"ConsoleCall not present in this scene");
        }
        break;
    }
    case ACT_UNLOCK_OUTFITS_PEACE: {
        int cnt = 0;
        for (void* cc : gCache.clothCases) {
            if (!IsAliveUnityObj(cc)) continue;
            WriteField<uint8_t>(gR.kMenuClothesCase, cc, "lockCloth", 0);
            WriteField<uint8_t>(gR.kMenuClothesCase, cc, "open", 1);
            if (MethodPtr(gR.mClothOpen))
                ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mClothOpen))(cc, 1, gR.mClothOpen);
            cnt++;
        }
        if (gR.kGlobalGame) {
            WriteField<uint8_t>(gR.kGlobalGame, nullptr, "showHintPeacemode", 0);
        }
        for (void* m : gCache.menus) {
            if (!IsAliveUnityObj(m)) continue;
            if (MethodPtr(gR.mMenuHolidays))
                ((void(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mMenuHolidays))(m, gR.mMenuHolidays);
        }
        ShowToast(L"Unlocked " + std::to_wstring(cnt) + L" Outfits & Peace Mode Flags!");
        break;
    }
    case ACT_OPEN_PHOTOMODE: {
        if (gR.kGlobalGame) WriteField<uint8_t>(gR.kGlobalGame, nullptr, "closePhotomode", 0);
        if (gc && MethodPtr(gR.mGcPhotomode)) {
            ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mGcPhotomode))(gc, 1, gR.mGcPhotomode);
            ShowToast(L"Activated Photo Mode!");
        } else {
            ShowToast(L"Load into gameplay to open Photo Mode");
        }
        break;
    }
    case ACT_TOGGLE_DEV_TRIGGERS: {
        if (conCall && MethodPtr(gR.mConShowTrig)) {
            ((void(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mConShowTrig))(conCall, gR.mConShowTrig);
            ShowToast(L"Toggled Collider / Trigger Overlay");
        } else {
            ShowToast(L"ConsoleCall not active in this scene");
        }
        break;
    }
    case ACT_TOGGLE_DEV_INFO: {
        if (conCall && MethodPtr(gR.mConShowInfo)) {
            ((void(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mConShowInfo))(conCall, gR.mConShowInfo);
            ShowToast(L"Toggled Dev Scene Info Overlay");
        } else {
            ShowToast(L"ConsoleCall not active in this scene");
        }
        break;
    }
    case ACT_APPLY_CLOTH: {
        if (gR.kGlobalGame) {
            WriteField<int32_t>(gR.kGlobalGame, nullptr, "clothMita", gClothIdx);
            WriteField<int32_t>(gR.kGlobalGame, nullptr, "clothVariantMita", gClothVarIdx);
            ShowToast(L"Set Cloth #" + std::to_wstring(gClothIdx) + L" Var #" + std::to_wstring(gClothVarIdx));
        }
        break;
    }
    case ACT_ADD_TAMA_COINS: {
        int added = 0;
        for (void* tc : gCache.tamaCarts) {
            if (!IsAliveUnityObj(tc)) continue;
            int32_t cur = 0;
            ReadField<int32_t>(gR.kTamaCartridge, tc, "moneyAdd", cur);
            WriteField<int32_t>(gR.kTamaCartridge, tc, "moneyAdd", cur + act.iArg);
            added++;
        }
        ShowToast(added > 0 ? (L"Added +" + std::to_wstring(act.iArg) + L" Tamagotchi Coins!") : L"Enter TV / Tamagotchi mini-game first!");
        break;
    }
    case ACT_UNLOCK_ACHIEVEMENTS: {
        int total = 0, unlocked = 0;
        for (void* ac : gCache.achievCtrls) {
            if (!IsAliveUnityObj(ac)) continue;
            void* dataObj = nullptr;
            if (!ReadField<void*>(gR.kAchievCtrl, ac, "dataAchievements", dataObj) || !dataObj) continue;
            // DataAchievements has field dataAchievements (array or List<DataAchievementsValues>)
            Il2CppObject* dObj = (Il2CppObject*)dataObj;
            void* listOrArr = nullptr;
            if (!ReadField<void*>(dObj->klass, dataObj, "dataAchievements", listOrArr) || !listOrArr) continue;

            // Support both Array and List<T>
            Il2CppArray* itemsArr = nullptr;
            int count = 0;
            FieldInfo* fSize = FindFieldInfoWalk(((Il2CppObject*)listOrArr)->klass, "_size");
            if (fSize) {
                count = ReadMem<int32_t>(listOrArr, 0x18);
                itemsArr = ReadMem<Il2CppArray*>(listOrArr, 0x10);
            } else {
                itemsArr = (Il2CppArray*)listOrArr;
                count = (int)itemsArr->max_length;
            }
            if (!itemsArr || count <= 0 || count > 200) continue;

            const Il2CppType* pt = (gR.mAchievComplete && gIl2.method_get_param) ? gIl2.method_get_param(gR.mAchievComplete, 0) : nullptr;
            const char* tn = (pt && gIl2.type_get_name) ? gIl2.type_get_name(pt) : nullptr;
            bool takesString = (tn && strstr(tn, "String"));

            for (int i = 0; i < count && (uintptr_t)i < itemsArr->max_length; i++) {
                void* val = itemsArr->items[i];
                if (!val) continue;
                total++;
                WriteField<uint8_t>(gR.kAchievValues ? gR.kAchievValues : ((Il2CppObject*)val)->klass, val, "get", 1);
                if (gR.mAchievComplete && gIl2.runtime_invoke) {
                    Il2CppObject* exc = nullptr;
                    if (takesString) {
                        Il2CppString* sid = nullptr;
                        ReadField<Il2CppString*>(((Il2CppObject*)val)->klass, val, "steamAchievement", sid);
                        if (sid) {
                            void* args[1] = { sid };
                            gIl2.runtime_invoke(gR.mAchievComplete, ac, args, &exc);
                        }
                    } else {
                        int idx = i;
                        void* args[1] = { &idx };
                        gIl2.runtime_invoke(gR.mAchievComplete, ac, args, &exc);
                    }
                }
                unlocked++;
            }
        }
        gStats.achievTotal = total;
        gStats.achievUnlocked = unlocked;
        ShowToast(unlocked > 0 ? (L"Unlocked All " + std::to_wstring(unlocked) + L" Achievements!") : L"Open Main Menu / Achievements screen first!");
        break;
    }
    case ACT_STOP_TETRIS: {
        if (gc && MethodPtr(gR.mGcTetrisStop)) {
            ((void(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mGcTetrisStop))(gc, gR.mGcTetrisStop);
            ShowToast(L"Stopped Tetris / Mini-Game Lock");
        }
        break;
    }
    default:
        break;
    }
}

static int gLastTickFrame = -1;

static void SafeMainThreadTick()
{
    if (!gIl2Ready || gUnloading.load()) return;

    int frame = MethodPtr(gR.mTimeGetFrame)
        ? ((int(__fastcall*)(const MethodInfo*))MethodPtr(gR.mTimeGetFrame))(gR.mTimeGetFrame)
        : 0;
    if (frame == gLastTickFrame) return;
    gLastTickFrame = frame;

    // 1. Drain Pending Actions
    std::vector<PendingAction> todo;
    {
        std::lock_guard<std::mutex> lk(gActionMtx);
        if (!gActionQueue.empty()) todo.swap(gActionQueue);
    }
    for (const auto& act : todo) {
        ExecuteActionOnMainThread(act);
    }

    // 2. Refresh Cached Scene Pointers (~0.5-1s)
    RefreshSceneCache(false);

    // 3. Apply Continuous GlobalGame & Console Flags
    if (gR.kGlobalGame) {
        if (gCustomFovOn)     WriteField<float>(gR.kGlobalGame, nullptr, "playerFov", gCustomFov);
        if (gAlwaysPhotomode) WriteField<uint8_t>(gR.kGlobalGame, nullptr, "closePhotomode", 0);
        if (gAlwaysSkipDlg)   WriteField<uint8_t>(gR.kGlobalGame, nullptr, "canSkipDialogue", 1);
        if (gDisableCensor)   WriteField<uint8_t>(gR.kGlobalGame, nullptr, "censor", 0);
        if (gThemeHalloween)  WriteField<uint8_t>(gR.kGlobalGame, nullptr, "halloween", 1);
        if (gThemeChristmas)  WriteField<uint8_t>(gR.kGlobalGame, nullptr, "christmas", 1);
        if (gOverrideCloth) {
            WriteField<int32_t>(gR.kGlobalGame, nullptr, "clothMita", gClothIdx);
            WriteField<int32_t>(gR.kGlobalGame, nullptr, "clothVariantMita", gClothVarIdx);
        }
        Il2CppString* scStr = nullptr;
        if (ReadField<Il2CppString*>(gR.kGlobalGame, nullptr, "nameLoadedScene", scStr) && scStr) {
            std::string u8 = Il2StrToUtf8(scStr);
            strncpy(gStats.sceneName, u8.c_str(), sizeof(gStats.sceneName) - 1);
        }
    }

    if (gUnlockDevConsole) {
        if (gR.kConsoleMain) {
            WriteField<uint8_t>(gR.kConsoleMain, nullptr, "dev", 1);
            WriteField<uint8_t>(gR.kConsoleMain, nullptr, "liteVersion", 0);
            for (void* cm : gCache.conMains) {
                if (!IsAliveUnityObj(cm)) continue;
                WriteField<uint8_t>(gR.kConsoleMain, cm, "dev", 1);
                WriteField<uint8_t>(gR.kConsoleMain, cm, "liteVersion", 0);
            }
        }
        for (void* cc : gCache.conCalls) {
            if (!IsAliveUnityObj(cc)) continue;
            WriteField<uint8_t>(gR.kConsoleCall, cc, "liteVersion", 0);
        }
    }

    if (MethodPtr(gR.mTimeSetScale)) {
        static bool sWasTs = false;
        if (gTimeScaleOn) {
            ((void(__fastcall*)(float, const MethodInfo*))MethodPtr(gR.mTimeSetScale))(gTimeScaleVal, gR.mTimeSetScale);
            sWasTs = true;
        } else if (sWasTs) {
            ((void(__fastcall*)(float, const MethodInfo*))MethodPtr(gR.mTimeSetScale))(1.0f, gR.mTimeSetScale);
            sWasTs = false;
        }
    }

    // 4. Player Controls (Speed, Cutscene Free Move, Reach, Noclip)
    void* player = (!gCache.players.empty() && IsAliveUnityObj(gCache.players[0])) ? gCache.players[0] : nullptr;
    gStats.inGame = (player != nullptr);
    Vec3 playerPos{};
    void* activeCam = nullptr;

    if (player) {
        void* pTr = GetCompTransform(player);
        playerPos = GetTransformPos(pTr);
        gStats.px = playerPos.x; gStats.py = playerPos.y; gStats.pz = playerPos.z;

        ReadField<void*>(gR.kPlayerMove, player, "mainCamera", activeCam);
        if (!IsAliveUnityObj(activeCam) && MethodPtr(gR.mCamGetMain)) {
            activeCam = ((void*(__fastcall*)(const MethodInfo*))MethodPtr(gR.mCamGetMain))(gR.mCamGetMain);
        }

        if (gFreeMoveCutscene) {
            WriteField<uint8_t>(gR.kPlayerMove, player, "dontMove", 0);
            WriteField<uint8_t>(gR.kPlayerMove, player, "stopMouseMove", 0);
            WriteField<uint8_t>(gR.kPlayerMove, player, "blockInteractive", 0);
            WriteField<uint8_t>(gR.kPlayerMove, player, "canRun", 1);
            WriteField<uint8_t>(gR.kPlayerMove, player, "canSit", 1);
        }
        if (gLongReach) {
            WriteField<float>(gR.kPlayerMove, player, "distanceCast", 25.0f);
        }

        // Player Speed Scaling with Clean Restore
        if (gOrigPlayerSpeeds.find(player) == gOrigPlayerSpeeds.end()) {
            PlayerSpeedBackup bk{};
            ReadField<float>(gR.kPlayerMove, player, "speed", bk.spd);
            ReadField<float>(gR.kPlayerMove, player, "speedAnim", bk.animSpd);
            ReadField<float>(gR.kPlayerMove, player, "speedPlayer", bk.spdPlayer);
            if (bk.spd > 0.01f) gOrigPlayerSpeeds[player] = bk;
        }
        auto itPs = gOrigPlayerSpeeds.find(player);
        if (itPs != gOrigPlayerSpeeds.end()) {
            if (gPlayerSpeedOn) {
                WriteField<float>(gR.kPlayerMove, player, "speed",       itPs->second.spd * gPlayerSpeedMult);
                WriteField<float>(gR.kPlayerMove, player, "speedAnim",   itPs->second.animSpd * std::min(3.0f, gPlayerSpeedMult));
                WriteField<float>(gR.kPlayerMove, player, "speedPlayer", itPs->second.spdPlayer * gPlayerSpeedMult);
            } else {
                // Only write once when toggled off? Safe if we compare or restore lazily; avoid overwriting game scripted speed changes when OFF!
            }
        }
        static bool sWasPlayerSpeed = false;
        if (sWasPlayerSpeed && !gPlayerSpeedOn && itPs != gOrigPlayerSpeeds.end()) {
            WriteField<float>(gR.kPlayerMove, player, "speed",       itPs->second.spd);
            WriteField<float>(gR.kPlayerMove, player, "speedAnim",   itPs->second.animSpd);
            WriteField<float>(gR.kPlayerMove, player, "speedPlayer", itPs->second.spdPlayer);
        }
        sWasPlayerSpeed = gPlayerSpeedOn;

        // Player Noclip / Free-Fly
        static bool sWasNoclip = false;
        void* rb = nullptr;
        void* cap = nullptr;
        ReadField<void*>(gR.kPlayerMove, player, "rb", rb);
        ReadField<void*>(gR.kPlayerMove, player, "capsule", cap);
        if (gPlayerNoclip) {
            if (!sWasNoclip) {
                OrigPhysicsBackup pb{};
                pb.valid = true; pb.usedGravity = true; pb.isKinematic = false; pb.colEnabled = true;
                gOrigPlayerPhys[player] = pb;
                sWasNoclip = true;
            }
            if (IsAliveUnityObj(rb)) {
                if (MethodPtr(gR.mRbSetGravity))   ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mRbSetGravity))(rb, 0, gR.mRbSetGravity);
                if (MethodPtr(gR.mRbSetKinematic)) ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mRbSetKinematic))(rb, 1, gR.mRbSetKinematic);
            }
            if (IsAliveUnityObj(cap) && MethodPtr(gR.mColSetEnabled)) {
                ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mColSetEnabled))(cap, 0, gR.mColSetEnabled);
            }
            float dt = MethodPtr(gR.mTimeGetDt)
                ? ((float(__fastcall*)(const MethodInfo*))MethodPtr(gR.mTimeGetDt))(gR.mTimeGetDt) : 0.016f;
            dt = std::clamp(dt, 0.001f, 0.05f);
            void* camTr = IsAliveUnityObj(activeCam) ? GetCompTransform(activeCam) : pTr;
            Vec3 fwd = InvokeVec3Getter(camTr, gR.mTrGetForward, { 0, 0, 1 });
            Vec3 right = InvokeVec3Getter(camTr, gR.mTrGetRight, { 1, 0, 0 });
            float spd = gNoclipSpeed * ((GetAsyncKeyState(VK_SHIFT) & 0x8000) ? 2.2f : 1.0f) * dt;
            Vec3 np = playerPos;
            bool moved = false;
            if (!gMenu) {
                if (GetAsyncKeyState('W') & 0x8000)        { np.x += fwd.x * spd;   np.y += fwd.y * spd;   np.z += fwd.z * spd;   moved = true; }
                if (GetAsyncKeyState('S') & 0x8000)        { np.x -= fwd.x * spd;   np.y -= fwd.y * spd;   np.z -= fwd.z * spd;   moved = true; }
                if (GetAsyncKeyState('D') & 0x8000)        { np.x += right.x * spd; np.y += right.y * spd; np.z += right.z * spd; moved = true; }
                if (GetAsyncKeyState('A') & 0x8000)        { np.x -= right.x * spd; np.y -= right.y * spd; np.z -= right.z * spd; moved = true; }
                if (GetAsyncKeyState(VK_SPACE) & 0x8000)   { np.y += spd; moved = true; }
                if (GetAsyncKeyState(VK_CONTROL) & 0x8000) { np.y -= spd; moved = true; }
            }
            if (moved) SetTransformPos(pTr, np);
        } else if (sWasNoclip) {
            if (IsAliveUnityObj(rb)) {
                if (MethodPtr(gR.mRbSetGravity))   ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mRbSetGravity))(rb, 1, gR.mRbSetGravity);
                if (MethodPtr(gR.mRbSetKinematic)) ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mRbSetKinematic))(rb, 0, gR.mRbSetKinematic);
            }
            if (IsAliveUnityObj(cap) && MethodPtr(gR.mColSetEnabled)) {
                ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mColSetEnabled))(cap, 1, gR.mColSetEnabled);
            }
            sWasNoclip = false;
        }
    }

    if (!IsAliveUnityObj(activeCam) && MethodPtr(gR.mCamGetMain)) {
        activeCam = ((void*(__fastcall*)(const MethodInfo*))MethodPtr(gR.mCamGetMain))(gR.mCamGetMain);
    }

    // 5. Mita & Threat AI Continuous Controls
    static bool sWasFreeze = false;
    for (void* m : gCache.mitas) {
        if (!IsAliveUnityObj(m)) continue;
        if (gOrigMitaSpeeds.find(m) == gOrigMitaSpeeds.end()) {
            float spd = 2.0f;
            ReadField<float>(gR.kMitaPerson, m, "nmaSpeed", spd);
            gOrigMitaSpeeds[m] = { spd };
        }
        if (gMitaLookAtMe) {
            WriteField<uint8_t>(gR.kMitaPerson, m, "lookLife", 1);
            WriteField<uint8_t>(gR.kMitaPerson, m, "canRotate", 1);
        }
        void* nma = nullptr;
        ReadField<void*>(gR.kMitaPerson, m, "nma", nma);
        if (gFreezeMita) {
            WriteField<float>(gR.kMitaPerson, m, "nmaSpeed", 0.0f);
            if (IsAliveUnityObj(nma)) {
                if (MethodPtr(gR.mNmaSetStopped)) ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mNmaSetStopped))(nma, 1, gR.mNmaSetStopped);
                if (MethodPtr(gR.mNmaSetSpeed))   ((void(__fastcall*)(void*, float, const MethodInfo*))MethodPtr(gR.mNmaSetSpeed))(nma, 0.0f, gR.mNmaSetSpeed);
            }
            if (MethodPtr(gR.mMitaStop)) ((void(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mMitaStop))(m, gR.mMitaStop);
        } else if (gMitaCustomSpeed) {
            WriteField<float>(gR.kMitaPerson, m, "nmaSpeed", gMitaSpeed);
            if (IsAliveUnityObj(nma)) {
                if (MethodPtr(gR.mNmaSetStopped)) ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mNmaSetStopped))(nma, 0, gR.mNmaSetStopped);
                if (MethodPtr(gR.mNmaSetSpeed))   ((void(__fastcall*)(void*, float, const MethodInfo*))MethodPtr(gR.mNmaSetSpeed))(nma, gMitaSpeed, gR.mNmaSetSpeed);
            }
        } else if (sWasFreeze) {
            float orig = gOrigMitaSpeeds[m].nmaSpeed;
            WriteField<float>(gR.kMitaPerson, m, "nmaSpeed", orig);
            if (IsAliveUnityObj(nma)) {
                if (MethodPtr(gR.mNmaSetStopped)) ((void(__fastcall*)(void*, uint8_t, const MethodInfo*))MethodPtr(gR.mNmaSetStopped))(nma, 0, gR.mNmaSetStopped);
                if (MethodPtr(gR.mNmaSetSpeed))   ((void(__fastcall*)(void*, float, const MethodInfo*))MethodPtr(gR.mNmaSetSpeed))(nma, orig, gR.mNmaSetSpeed);
            }
        }
    }
    sWasFreeze = gFreezeMita || gMitaCustomSpeed;

    for (void* mk : gCache.manekens) {
        if (!IsAliveUnityObj(mk)) continue;
        if (gGodMode) {
            WriteField<uint8_t>(gR.kMobManeken, mk, "dontKill", 1);
            WriteField<float>(gR.kMobManeken, mk, "timeCheckKill", 0.0f);
        }
        if (gFreezeMita) {
            WriteField<uint8_t>(gR.kMobManeken, mk, "stop", 1);
            WriteField<float>(gR.kMobManeken, mk, "speedNav", 0.0f);
            WriteField<float>(gR.kMobManeken, mk, "timeDontmove", 999.0f);
        }
    }
    for (void* lk : gCache.loc6s) {
        if (!IsAliveUnityObj(lk)) continue;
        if (gGodMode) WriteField<uint8_t>(gR.kLoc6Killer, lk, "killNow", 0);
    }
    for (void* lb : gCache.loc8Brokes) {
        if (!IsAliveUnityObj(lb)) continue;
        if (gGodMode) {
            WriteField<uint8_t>(gR.kLoc8Broke, lb, "molest", 0);
            WriteField<float>(gR.kLoc8Broke, lb, "timeDontMolest", 999.0f);
        }
        if (gFreezeMita) WriteField<uint8_t>(gR.kLoc8Broke, lb, "canWalk", 0);
    }

    // 6. Auto-Unlock Doors
    int lockedDoors = 0;
    for (void* d : gCache.doors) {
        if (!IsAliveUnityObj(d)) continue;
        if (gAutoUnlockDoors) {
            WriteField<uint8_t>(gR.kObjectDoor, d, "lockDoor", 0);
        }
        uint8_t lck = 0;
        ReadField<uint8_t>(gR.kObjectDoor, d, "lockDoor", lck);
        if (lck) lockedDoors++;
    }

    // 7. Mini-Game Overrides
    if (gInfTamaEnergy || gReadyCassettes) {
        for (void* tc : gCache.tamaCarts) {
            if (!IsAliveUnityObj(tc)) continue;
            if (gInfTamaEnergy) WriteField<float>(gR.kTamaCartridge, tc, "energy", 100.0f);
            if (gReadyCassettes) {
                WriteField<uint8_t>(gR.kTamaCartridge, tc, "cassette1Ready", 1);
                WriteField<uint8_t>(gR.kTamaCartridge, tc, "cassette2Ready", 1);
                WriteField<uint8_t>(gR.kTamaCartridge, tc, "cassette3Ready", 1);
            }
        }
        for (void* tmc : gCache.tamaCases) {
            if (!IsAliveUnityObj(tmc)) continue;
            if (gInfTamaEnergy) WriteField<float>(gR.kTamaMiniCase, tmc, "energy", 100.0f);
        }
    }
    if (gGodCards) {
        auto cards = FindObjectsOfClass(gR.kLoc4CardMemory, false);
        for (void* c : cards) {
            if (!IsAliveUnityObj(c)) continue;
            WriteField<int32_t>(gR.kLoc4CardMemory, c, "damage", 99);
            WriteField<int32_t>(gR.kLoc4CardMemory, c, "shield", 99);
            WriteField<int32_t>(gR.kLoc4CardMemory, c, "heart",  99);
        }
    }

    // 8. 2D Screen-Space ESP Projection (Runs on Unity Main Thread!)
    bool anyEsp = (gEspMita || gEspThreats || gEspChibi || gEspDoors || gEspItems);
    std::vector<EspItem> nextEsp;
    float closestMita = -1.0f;

    if (IsAliveUnityObj(activeCam) && MethodPtr(gR.mCamGetW) && MethodPtr(gR.mCamGetH)) {
        int camW = ((int(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mCamGetW))(activeCam, gR.mCamGetW);
        int camH = ((int(__fastcall*)(void*, const MethodInfo*))MethodPtr(gR.mCamGetH))(activeCam, gR.mCamGetH);

        auto Dist3 = [&](const Vec3& a, const Vec3& b) -> float {
            float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
            return sqrtf(dx * dx + dy * dy + dz * dz);
        };

        auto AddHumanoidEsp = [&](void* comp, EspCategory cat, const char* defName, float heightM) {
            if (!IsAliveUnityObj(comp)) return;
            void* tr = GetCompTransform(comp);
            if (!tr) return;
            Vec3 pos = GetTransformPos(tr);
            float dist = player ? Dist3(playerPos, pos) : 0.0f;
            if (cat == ESP_MITA && (closestMita < 0.0f || dist < closestMita)) closestMita = dist;
            if (!anyEsp || dist > gEspMaxDist) return;

            float sxF = 0, syF = 0, szF = 0, sxH = 0, syH = 0, szH = 0;
            Vec3 headPos{ pos.x, pos.y + heightM, pos.z };
            if (!ProjectWorldToScreen(activeCam, camW, camH, pos, sxF, syF, szF)) return;
            if (!ProjectWorldToScreen(activeCam, camW, camH, headPos, sxH, syH, szH)) {
                sxH = sxF; syH = syF - 60.0f;
            }
            float bh = std::clamp(fabsf(syF - syH), 18.0f, (float)gViewportH * 0.85f);
            float bw = bh * 0.50f;
            float topY = (std::min)(syF, syH);

            EspItem it{};
            it.cat = cat;
            it.hasBox = true;
            it.x = sxH - bw * 0.5f;
            it.y = topY;
            it.w = bw;
            it.h = bh;
            it.cx = sxH;
            it.cy = topY + bh * 0.5f;
            it.dist = dist;

            std::string nm = GetUnityObjName(comp);
            if (nm.empty()) nm = defName;
            snprintf(it.label, sizeof(it.label), "%s [%.1fm]", nm.c_str(), dist);
            nextEsp.push_back(it);
        };

        if (gEspMita || gCache.mitas.size() > 0) {
            for (void* m : gCache.mitas) AddHumanoidEsp(m, ESP_MITA, "Mita", 1.65f);
            if (!gEspMita) {
                nextEsp.erase(std::remove_if(nextEsp.begin(), nextEsp.end(), [](const EspItem& e) { return e.cat == ESP_MITA; }), nextEsp.end());
            }
        }
        if (gEspThreats) {
            for (void* mk : gCache.manekens)    AddHumanoidEsp(mk, ESP_THREAT, "Mannequin", 1.65f);
            for (void* lk : gCache.loc6s)       AddHumanoidEsp(lk, ESP_THREAT, "Killer Mita", 1.65f);
            for (void* lb : gCache.loc8Brokes)  AddHumanoidEsp(lb, ESP_THREAT, "Broke Mita", 1.65f);
            for (void* ls : gCache.loc8Slouches)AddHumanoidEsp(ls, ESP_THREAT, "Slouch", 1.65f);
        }
        if (gEspChibi) {
            for (void* cb : gCache.chibis) AddHumanoidEsp(cb, ESP_CHIBI, "Chibi Mita", 0.65f);
        }
        if (gEspDoors) {
            for (void* d : gCache.doors) {
                if (!IsAliveUnityObj(d)) continue;
                Vec3 pos = GetTransformPos(GetCompTransform(d));
                float dist = player ? Dist3(playerPos, pos) : 0.0f;
                if (dist > gEspMaxDist) continue;
                float sx = 0, sy = 0, sz = 0;
                if (!ProjectWorldToScreen(activeCam, camW, camH, { pos.x, pos.y + 1.0f, pos.z }, sx, sy, sz)) continue;
                uint8_t lck = 0;
                ReadField<uint8_t>(gR.kObjectDoor, d, "lockDoor", lck);
                EspItem it{};
                it.cat = lck ? ESP_DOOR_LOCKED : ESP_DOOR_OPEN;
                it.hasBox = false;
                it.cx = sx; it.cy = sy; it.dist = dist;
                snprintf(it.label, sizeof(it.label), "%s [%.1fm]", lck ? "LOCKED" : "DOOR", dist);
                nextEsp.push_back(it);
            }
        }
        if (gEspItems) {
            for (void* item : gCache.items) {
                if (!IsAliveUnityObj(item)) continue;
                void* go = GetCompGameObject(item);
                if (go && !IsGameObjActive(go)) continue;
                Vec3 pos = GetTransformPos(GetCompTransform(item));
                float dist = player ? Dist3(playerPos, pos) : 0.0f;
                if (dist > gEspMaxDist || dist < 0.2f) continue;
                float sx = 0, sy = 0, sz = 0;
                if (!ProjectWorldToScreen(activeCam, camW, camH, { pos.x, pos.y + 0.15f, pos.z }, sx, sy, sz)) continue;
                std::string nm = GetUnityObjName(go ? go : item);
                if (nm.empty()) nm = "Item";
                EspItem it{};
                it.cat = ESP_ITEM;
                it.hasBox = false;
                it.cx = sx; it.cy = sy; it.dist = dist;
                snprintf(it.label, sizeof(it.label), "%s [%.1fm]", nm.c_str(), dist);
                nextEsp.push_back(it);
            }
        }
    }

    {
        std::lock_guard<std::mutex> lk(gEspMtx);
        gEspDrawList.swap(nextEsp);
    }

    // 9. Update Telemetry Summary
    if ((frame % 8) == 0) {
        gStats.mitaCount       = (int)gCache.mitas.size();
        gStats.mannequinCount  = (int)gCache.manekens.size();
        gStats.doorCount       = (int)gCache.doors.size();
        gStats.lockedDoorCount = lockedDoors;
        gStats.itemCount       = (int)gCache.items.size();
        gStats.outfitCount     = (int)gCache.clothCases.size();
        gStats.mitaDist        = closestMita;
        if (gMenu) gUiDirty = true;
    }
}

static void __fastcall hkPlayerUpdate(void* __this, const MethodInfo* method)
{
    if (!gUnloading.load()) {
        __try { SafeMainThreadTick(); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    if (oPlayerUpdate) oPlayerUpdate(__this, method);
}

static void __fastcall hkMenuUpdate(void* __this, const MethodInfo* method)
{
    if (!gUnloading.load()) {
        __try { SafeMainThreadTick(); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    if (oMenuUpdate) oMenuUpdate(__this, method);
}

static void __fastcall hkLoc6Kill(void* __this, const MethodInfo* method)
{
    if (gGodMode && !gUnloading.load()) return;
    if (oLoc6Kill) oLoc6Kill(__this, method);
}

static void __fastcall hkLoc6PlayerLose(void* __this, const MethodInfo* method)
{
    if (gGodMode && !gUnloading.load()) return;
    if (oLoc6PlayerLose) oLoc6PlayerLose(__this, method);
}

static void __fastcall hkManekenKill(void* __this, const MethodInfo* method)
{
    if (gGodMode && !gUnloading.load()) return;
    if (oManekenKill) oManekenKill(__this, method);
}

static void __fastcall hkManekenBite(void* __this, const MethodInfo* method)
{
    if (gGodMode && !gUnloading.load()) return;
    if (oManekenBite) oManekenBite(__this, method);
}

static void __fastcall hkLoc8Molest(void* __this, const MethodInfo* method)
{
    if (gGodMode && !gUnloading.load()) return;
    if (oLoc8Molest) oLoc8Molest(__this, method);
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
    gIl2.domain_get_assemblies      = (fn_domain_get_assemblies)GetProcAddress(hGA, "il2cpp_domain_get_assemblies");
    gIl2.domain_assembly_open       = (fn_domain_assembly_open)GetProcAddress(hGA, "il2cpp_domain_assembly_open");
    gIl2.assembly_get_image         = (fn_assembly_get_image)GetProcAddress(hGA, "il2cpp_assembly_get_image");
    gIl2.class_from_name            = (fn_class_from_name)GetProcAddress(hGA, "il2cpp_class_from_name");
    gIl2.class_get_parent           = (fn_class_get_parent)GetProcAddress(hGA, "il2cpp_class_get_parent");
    gIl2.class_get_name             = (fn_class_get_name)GetProcAddress(hGA, "il2cpp_class_get_name");
    gIl2.class_get_type             = (fn_class_get_type)GetProcAddress(hGA, "il2cpp_class_get_type");
    gIl2.type_get_object            = (fn_type_get_object)GetProcAddress(hGA, "il2cpp_type_get_object");
    gIl2.type_get_name              = (fn_type_get_name)GetProcAddress(hGA, "il2cpp_type_get_name");
    gIl2.class_from_type            = (fn_class_from_type)GetProcAddress(hGA, "il2cpp_class_from_type");
    gIl2.class_get_method_from_name = (fn_class_get_method_from_name)GetProcAddress(hGA, "il2cpp_class_get_method_from_name");
    gIl2.class_get_methods          = (fn_class_get_methods)GetProcAddress(hGA, "il2cpp_class_get_methods");
    gIl2.method_get_param           = (fn_method_get_param)GetProcAddress(hGA, "il2cpp_method_get_param");
    gIl2.method_is_generic          = (fn_method_is_generic)GetProcAddress(hGA, "il2cpp_method_is_generic");
    gIl2.class_get_field_from_name  = (fn_class_get_field_from_name)GetProcAddress(hGA, "il2cpp_class_get_field_from_name");
    gIl2.field_get_offset           = (fn_field_get_offset)GetProcAddress(hGA, "il2cpp_field_get_offset");
    gIl2.field_get_flags            = (fn_field_get_flags)GetProcAddress(hGA, "il2cpp_field_get_flags");
    gIl2.field_get_type             = (fn_field_get_type)GetProcAddress(hGA, "il2cpp_field_get_type");
    gIl2.field_static_get_value     = (fn_field_static_get_value)GetProcAddress(hGA, "il2cpp_field_static_get_value");
    gIl2.field_static_set_value     = (fn_field_static_set_value)GetProcAddress(hGA, "il2cpp_field_static_set_value");
    gIl2.string_new                 = (fn_string_new)GetProcAddress(hGA, "il2cpp_string_new");
    gIl2.thread_attach              = (fn_thread_attach)GetProcAddress(hGA, "il2cpp_thread_attach");
    gIl2.runtime_invoke             = (fn_runtime_invoke)GetProcAddress(hGA, "il2cpp_runtime_invoke");

    if (!gIl2.domain_get || !gIl2.class_from_name) {
        MarsLog("[IL2CPP] Missing required IL2CPP exports");
        return false;
    }

    for (int i = 0; i < 120 && !gUnloading.load(); i++) {
        gDomain = gIl2.domain_get();
        if (gDomain) {
            if (gIl2.thread_attach) gIl2.thread_attach(gDomain);
            RefreshImageList();
            if (FindClassAny("", "PlayerMove") && FindClassAny("", "MitaPerson")) break;
        }
        Sleep(250);
    }

    gR.kObject        = FindClassAny("UnityEngine", "Object");
    gR.kGameObject    = FindClassAny("UnityEngine", "GameObject");
    gR.kComponent     = FindClassAny("UnityEngine", "Component");
    gR.kTransform     = FindClassAny("UnityEngine", "Transform");
    gR.kCamera        = FindClassAny("UnityEngine", "Camera");
    gR.kTime          = FindClassAny("UnityEngine", "Time");
    gR.kRigidbody     = FindClassAny("UnityEngine", "Rigidbody");
    gR.kCollider      = FindClassAny("UnityEngine", "Collider");
    gR.kNavMeshAgent  = FindClassAny("UnityEngine.AI", "NavMeshAgent");

    gR.kGlobalGame      = FindClassAny("", "GlobalGame");
    gR.kPlayerMove      = FindClassAny("", "PlayerMove");
    gR.kGameController  = FindClassAny("", "GameController");
    gR.kMitaPerson      = FindClassAny("", "MitaPerson");
    gR.kMobManeken      = FindClassAny("", "Mob_Maneken");
    gR.kMobChibiMita    = FindClassAny("", "Mob_ChibiMita");
    gR.kLoc6Killer      = FindClassAny("", "Location6_MitaKiller");
    gR.kLoc8Broke       = FindClassAny("", "Location8_MitaBrokeLife");
    gR.kLoc8Slouch      = FindClassAny("", "Location8_SlouchLife");
    gR.kObjectDoor      = FindClassAny("", "ObjectDoor");
    gR.kItemInteractive = FindClassAny("", "ItemInteractive");
    gR.kMenu            = FindClassAny("", "Menu");
    gR.kMenuClothesCase = FindClassAny("", "MenuClothes_Case");
    gR.kConsoleMain     = FindClassAny("", "ConsoleMain");
    gR.kConsoleCall     = FindClassAny("", "ConsoleCall");
    gR.kTamaCartridge   = FindClassAny("", "TamagotchiGame_Cartridge");
    gR.kTamaMiniCase    = FindClassAny("", "Tamagotchi_MiniGameCase");
    gR.kLoc4CardGame    = FindClassAny("", "Location4TableCardGame");
    gR.kLoc4CardMemory  = FindClassAny("", "Location4TableCardGame_CardMemory");
    gR.kAchievCtrl      = FindClassAny("", "AchievementsController");
    gR.kAchievValues    = FindClassAny("", "DataAchievementsValues");

    if (!gR.kPlayerMove || !gR.kObject) {
        MarsLog("[IL2CPP] Failed to resolve core MiSide classes");
        return false;
    }

    if (FieldInfo* fPtr = FindFieldInfoWalk(gR.kObject, "m_CachedPtr")) {
        gR.oCachedPtr = gIl2.field_get_offset(fPtr);
    }

    gR.mObjFindAll2      = FindMethodWalk(gR.kObject, "FindObjectsOfType", 2);
    gR.mObjGetName       = FindMethodWalk(gR.kObject, "get_name", 0);
    gR.mGoGetActive      = FindMethodWalk(gR.kGameObject, "get_activeInHierarchy", 0);
    gR.mCompGetTransform = FindMethodWalk(gR.kComponent, "get_transform", 0);
    gR.mCompGetGo        = FindMethodWalk(gR.kComponent, "get_gameObject", 0);
    gR.mTrGetPos         = FindMethodWalk(gR.kTransform, "get_position_Injected", 1);
    gR.mTrSetPos         = FindMethodWalk(gR.kTransform, "set_position_Injected", 1);
    gR.mTrGetForward     = FindMethodWalk(gR.kTransform, "get_forward", 0);
    gR.mTrGetRight       = FindMethodWalk(gR.kTransform, "get_right", 0);
    gR.mTrGetUp          = FindMethodWalk(gR.kTransform, "get_up", 0);
    gR.mCamGetMain       = FindMethodWalk(gR.kCamera, "get_main", 0);
    gR.mCamW2S           = FindMethodWalk(gR.kCamera, "WorldToScreenPoint_Injected", 3);
    gR.mCamGetW          = FindMethodWalk(gR.kCamera, "get_pixelWidth", 0);
    gR.mCamGetH          = FindMethodWalk(gR.kCamera, "get_pixelHeight", 0);
    gR.mTimeSetScale     = FindMethodWalk(gR.kTime, "set_timeScale", 1);
    gR.mTimeGetDt        = FindMethodWalk(gR.kTime, "get_deltaTime", 0);
    gR.mTimeGetFrame     = FindMethodWalk(gR.kTime, "get_frameCount", 0);
    gR.mRbSetGravity     = FindMethodWalk(gR.kRigidbody, "set_useGravity", 1);
    gR.mRbSetKinematic   = FindMethodWalk(gR.kRigidbody, "set_isKinematic", 1);
    gR.mRbSetVelocity    = FindMethodWalk(gR.kRigidbody, "set_velocity_Injected", 1);
    gR.mColSetEnabled    = FindMethodWalk(gR.kCollider, "set_enabled", 1);
    gR.mNmaSetSpeed      = FindMethodWalk(gR.kNavMeshAgent, "set_speed", 1);
    gR.mNmaSetStopped    = FindMethodWalk(gR.kNavMeshAgent, "set_isStopped", 1);
    gR.mNmaWarp          = FindMethodWalk(gR.kNavMeshAgent, "Warp_Injected", 1);

    gR.mPlayerUpdate     = FindMethodWalk(gR.kPlayerMove, "Update", 0);
    gR.mMenuUpdate       = FindMethodWalk(gR.kMenu, "Update", 0);
    gR.mLoc6Kill         = FindMethodWalk(gR.kLoc6Killer, "Kill", 0);
    gR.mLoc6PlayerLose   = FindMethodWalk(gR.kLoc6Killer, "PlayerLose", 0);
    gR.mManekenKill      = FindMethodWalk(gR.kMobManeken, "StartKillPlayer", 0);
    gR.mManekenBite      = FindMethodWalk(gR.kMobManeken, "BitePlayer", 0);
    gR.mManekenDeact     = FindMethodWalk(gR.kMobManeken, "DeactivationManeken", 0);
    gR.mManekenStop      = FindMethodWalk(gR.kMobManeken, "Stop", 1);
    gR.mLoc8Molest       = FindMethodWalk(gR.kLoc8Broke, "MolestStart", 0);
    gR.mMitaStop         = FindMethodWalk(gR.kMitaPerson, "AiShraplyStop", 0);
    gR.mMitaEmotionFast  = FindMethodWalk(gR.kMitaPerson, "FaceEmotionFast", 1);
    gR.mMitaEmotion      = FindMethodWalk(gR.kMitaPerson, "FaceEmotion", 1);
    gR.mMitaTeleport     = FindMethodWalk(gR.kMitaPerson, "MitaTeleport", 1);
    gR.mPlayerReset      = FindMethodWalk(gR.kPlayerMove, "ResetPlayer", 0);
    gR.mPlayerTpVec      = FindMethodWalk(gR.kPlayerMove, "TeleportPlayer", 1);
    gR.mGcCutsceneStop   = FindMethodWalk(gR.kGameController, "CutsceneStop", 0);
    gR.mGcFirstPerson    = FindMethodWalk(gR.kGameController, "FirstPersonPlay", 1);
    gR.mGcPhotomode      = FindMethodWalk(gR.kGameController, "PhotomodeActive", 1);
    gR.mGcTetrisStop     = FindMethodWalk(gR.kGameController, "TetrisStop", 0);
    gR.mDoorOpened       = FindMethodWalk(gR.kObjectDoor, "DoorOpened", 0);
    gR.mDoorOpenAngle    = FindMethodWalk(gR.kObjectDoor, "OpenAngle", 1);
    gR.mDoorLock         = FindMethodWalk(gR.kObjectDoor, "Lock", 1);
    gR.mClothOpen        = FindMethodWalk(gR.kMenuClothesCase, "Open", 1);
    gR.mMenuHolidays     = FindMethodWalk(gR.kMenu, "Holidays", 0);
    gR.mConCamFly        = FindMethodWalk(gR.kConsoleCall, "CameraFly", 1);
    gR.mConShowTrig      = FindMethodWalk(gR.kConsoleCall, "ShowTriggers", 0);
    gR.mConShowInfo      = FindMethodWalk(gR.kConsoleCall, "ShowInformation", 0);
    gR.mAchievComplete   = FindMethodWalk(gR.kAchievCtrl, "AchievementCompleted", 1);
    gR.mAchievSteamCheck = FindMethodWalk(gR.kAchievCtrl, "CheckAchievementsSteam", 0);

    InstallHook("PlayerMove.Update",          MethodPtr(gR.mPlayerUpdate),   (void*)hkPlayerUpdate,   (void**)&oPlayerUpdate);
    InstallHook("Menu.Update",                MethodPtr(gR.mMenuUpdate),     (void*)hkMenuUpdate,     (void**)&oMenuUpdate);
    InstallHook("Location6.Kill",             MethodPtr(gR.mLoc6Kill),       (void*)hkLoc6Kill,       (void**)&oLoc6Kill);
    InstallHook("Location6.PlayerLose",       MethodPtr(gR.mLoc6PlayerLose), (void*)hkLoc6PlayerLose, (void**)&oLoc6PlayerLose);
    InstallHook("Mob_Maneken.StartKillPlayer",MethodPtr(gR.mManekenKill),    (void*)hkManekenKill,    (void**)&oManekenKill);
    InstallHook("Mob_Maneken.BitePlayer",     MethodPtr(gR.mManekenBite),    (void*)hkManekenBite,    (void**)&oManekenBite);
    InstallHook("Loc8_MitaBroke.MolestStart", MethodPtr(gR.mLoc8Molest),     (void*)hkLoc8Molest,     (void**)&oLoc8Molest);

    gIl2Ready = true;
    MarsLog("[IL2CPP] MiSide hooks initialized successfully");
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

    GraphicsPath winClip;
    AddRoundRectPath(winClip, 1.0f, 1.0f, (float)kBaseW - 2.0f, (float)kBaseH - 2.0f, 18.0f);
    g.SetClip(&winClip);

    SolidBrush bgBr(GpCol(0.027f, 0.027f, 0.052f, gMenuAlpha));
    g.FillRectangle(&bgBr, 0, 0, kBaseW, kBaseH);

    SolidBrush leftSideBr(GpCol(0.015f, 0.015f, 0.036f, std::min(0.96f, gMenuAlpha + 0.06f)));
    g.FillRectangle(&leftSideBr, 0.0f, 0.0f, (float)kSideW, (float)kBaseH);
    SolidBrush topBarBr(GpCol(0.035f, 0.035f, 0.068f, std::min(0.96f, gMenuAlpha + 0.05f)));
    g.FillRectangle(&topBarBr, (float)kSideW, 0.0f, (float)(kBaseW - kSideW), (float)kTopBarH);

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

    Pen divPen(GpCol(1.f, 1.f, 1.f, 0.075f), 1.0f);
    g.DrawLine(&divPen, (float)kSideW, 0.0f, (float)kSideW, (float)kBaseH);
    g.DrawLine(&divPen, 0.0f, (float)kTopBarH, (float)kBaseW, (float)kTopBarH);

    DrawMarsB1Logo(&g, 35.0f, 31.0f, 44.0f);
    DrawTxt(dc, L"M A R S", 64.0f, 12.0f, 126.0f, 22.0f, &fTitle, GpCol(1.f, 1.f, 1.f));
    DrawTxt(dc, L"MISIDE", 64.0f, 35.0f, 126.0f, 16.0f, &fTiny, GpAccent(0.95f, 1.15f));

    static const wchar_t* kTabTitles[5] = {
        L"Mita, AI Threats & 2D ESP",
        L"Player, Doors, Noclip & Items",
        L"Outfits, Dev Console & World",
        L"Mini-Games & Achievements",
        L"Config Profiles & Keybinds"
    };
    DrawTxt(dc, kTabTitles[gTab], (float)kSideW + 22.0f, 11.0f, 340.0f, 24.0f, &fTitle, GpCol(0.96f, 0.98f, 1.00f));
    DrawTxt(dc, L"Unity IL2CPP  |  Obsidian Suite", (float)kSideW + 22.0f, 35.0f, 340.0f, 16.0f, &fSub, GpCol(0.54f, 0.58f, 0.72f));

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

    if (DrawActionButton(dc, (float)kBaseW - 44.0f, 17.0f, 28.0f, 28.0f, L"X", false, L"Hide Menu  (Press [" + VkToKeyName(gKeyMenu) + L"] to Reopen)")) {
        gMenu = false;
    }

    if (gClickEdge && InRect(lmx, lmy, 0.0, 0.0, (double)kBaseW - 310.0, kTopBarH)) {
        gDraggingWin = true;
        gDragOffX = gMouseX - gWinX;
        gDragOffY = gMouseY - gWinY;
    }

    DrawTxt(dc, L"CATEGORIES", 22.0f, 80.0f, 150.0f, 16.0f, &fTiny, GpCol(0.45f, 0.49f, 0.63f));
    static const wchar_t* kSideTabs[5] = {
        L"Mita & AI", L"Player & World", L"Unlocks & Dev", L"Mini-Games", L"Config & Keys"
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

    // Live Telemetry Box
    FillRoundRect(&g, 14.0f, 336.0f, (float)kSideW - 28.0f, 146.0f, 11.0f, GpCol(0.04f, 0.04f, 0.08f, 0.78f), GpCol(1.f, 1.f, 1.f, 0.075f), 1.0f);
    DrawTxt(dc, L"LIVE TELEMETRY", 24.0f, 344.0f, 150.0f, 16.0f, &fTiny, GpAccent(0.95f, 1.1f));
    wchar_t tBuf[96]{};
    swprintf_s(tBuf, L"State: %s", gStats.inGame ? L"IN CHAPTER" : L"MAIN MENU");
    DrawTxt(dc, tBuf, 24.0f, 364.0f, 156.0f, 18.0f, &fSmallB, gStats.inGame ? GpCol(0.28f, 0.92f, 0.62f) : GpCol(0.68f, 0.72f, 0.82f));
    if (gStats.inGame) {
        std::wstring scW(gStats.sceneName, gStats.sceneName + strlen(gStats.sceneName));
        if (scW.empty()) scW = L"Active";
        DrawTxt(dc, L"Scene: " + scW, 24.0f, 384.0f, 156.0f, 18.0f, &fSmall, GpCol(0.95f, 0.84f, 0.35f));
        swprintf_s(tBuf, L"Mitas: %d | Threats: %d", gStats.mitaCount, gStats.mannequinCount);
        DrawTxt(dc, tBuf, 24.0f, 403.0f, 156.0f, 18.0f, &fSmall, GpCol(0.96f, 0.48f, 0.68f));
        swprintf_s(tBuf, L"Doors: %d (%d Locked)", gStats.doorCount, gStats.lockedDoorCount);
        DrawTxt(dc, tBuf, 24.0f, 422.0f, 156.0f, 18.0f, &fSmall, GpCol(0.80f, 0.84f, 0.94f));
        if (gStats.mitaDist >= 0.0f) swprintf_s(tBuf, L"Closest Mita: %.1fm", gStats.mitaDist);
        else                         swprintf_s(tBuf, L"Pos: %.1f, %.1f, %.1f", gStats.px, gStats.py, gStats.pz);
        DrawTxt(dc, tBuf, 24.0f, 441.0f, 156.0f, 18.0f, &fSmall, GpCol(0.70f, 0.75f, 0.86f));
    } else {
        swprintf_s(tBuf, L"Outfits Loaded: %d", gStats.outfitCount);
        DrawTxt(dc, tBuf, 24.0f, 386.0f, 156.0f, 18.0f, &fSmall, GpCol(0.95f, 0.84f, 0.35f));
        swprintf_s(tBuf, L"Console: %s", gUnlockDevConsole ? L"UNLOCKED" : L"Standard");
        DrawTxt(dc, tBuf, 24.0f, 406.0f, 156.0f, 18.0f, &fSmall, GpCol(0.55f, 0.86f, 0.98f));
        DrawTxt(dc, L"Outfits/Achievements ready", 24.0f, 434.0f, 156.0f, 18.0f, &fTiny, GpCol(0.52f, 0.56f, 0.68f));
    }

    // Bottom Hotkey Summary
    FillRoundRect(&g, 14.0f, (float)kBaseH - 86.0f, (float)kSideW - 28.0f, 72.0f, 10.0f, GpCol(0.03f, 0.03f, 0.065f, 0.70f), GpCol(1.f, 1.f, 1.f, 0.065f), 1.0f);
    DrawTxt(dc, L"[" + VkToKeyName(gKeyMenu) + L"] Toggle Menu", 24.0f, (float)kBaseH - 78.0f, 156.0f, 18.0f, &fSmall, GpCol(0.64f, 0.68f, 0.80f));
    DrawTxt(dc, L"[" + VkToKeyName(gKeyUnlockDoors) + L"] Doors | [" + VkToKeyName(gKeyFreezeMita) + L"] Freeze", 24.0f, (float)kBaseH - 59.0f, 156.0f, 18.0f, &fSmallB, GpAccent(0.95f, 1.1f));
    DrawTxt(dc, L"[" + VkToKeyName(gKeyNoclip) + L"] Noclip | [" + VkToKeyName(gKeyUnload) + L"] Eject", 24.0f, (float)kBaseH - 40.0f, 156.0f, 18.0f, &fSmall, GpCol(0.64f, 0.68f, 0.80f));

    // Content Cards
    float cX = (float)kSideW + 18.0f;
    float cY = (float)kTopBarH + 16.0f;
    float cW = (float)kBaseW - cX - 18.0f;
    float cH = (float)kBaseH - cY - 18.0f;
    float cardW = (cW - 14.0f) * 0.5f;
    float card1X = cX;
    float card2X = cX + cardW + 14.0f;

    if (gTab == 0) {
        // ---- TAB 0: Mita & AI ----
        DrawCard(dc, card1X, cY, cardW, cH, L"Survival & AI Control");
        float y = cY + 46.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"God Mode (Never Get Killed)", gGodMode,
            L"Blocks Killer Mita, Mannequins & Broke Mita kill triggers (off for story scripted deaths)"); y += 34.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Freeze Mita & All Threats", gFreezeMita,
            L"Halts MitaPerson, NavMeshAgent & Mannequins completely"); y += 34.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Mita Always Looks at Player", gMitaLookAtMe,
            L"Forces MitaPerson.lookLife and head/body tracking toward player"); y += 34.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Override Mita Walk Speed", gMitaCustomSpeed,
            L"Applies custom NavMesh speed slider to all active Mitas"); y += 36.0f;
        swprintf_s(tBuf, L"%.1f m/s", gMitaSpeed);
        DrawSliderRow(dc, 1, card1X + 12.0f, y, cardW - 24.0f, L"Mita Speed Target", gMitaSpeed, 0.0f, 15.0f, tBuf); y += 50.0f;

        float halfW = (cardW - 30.0f) * 0.5f;
        if (DrawActionButton(dc, card1X + 12.0f, y, halfW, 34.0f, L"Teleport Mita -> Me", true,
            L"Warps closest/all Mitas directly in front of you"))
            EnqueueAction(ACT_TP_MITA_TO_ME);
        if (DrawActionButton(dc, card1X + 18.0f + halfW, y, halfW, 34.0f, L"Teleport Me -> Mita", false,
            L"Warps player directly to Mita's location"))
            EnqueueAction(ACT_TP_ME_TO_MITA);
        y += 44.0f;

        if (DrawActionButton(dc, card1X + 12.0f, y, cardW - 24.0f, 34.0f, L"Deactivate / Pacify All Mannequins", false,
            L"Permanently stops and pacifies all active Mob_Maneken enemies"))
            EnqueueAction(ACT_DEACTIVATE_MANNEQUINS);
        y += 42.0f;

        if (DrawActionButton(dc, card1X + 12.0f, y, cardW - 24.0f, 34.0f, L"Cycle Mita Face Emotion", false,
            L"Cycles Mita's facial expression animation (Smile/Happy/Angry/Crazy/Shock)"))
            EnqueueAction(ACT_CYCLE_MITA_EMOTION);

        // Right Card: 2D ESP
        DrawCard(dc, card2X, cY, cardW, cH, L"2D Screen-Space ESP");
        float y2 = cY + 46.0f;
        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"Mita ESP (Box + Name + Dist)", gEspMita,
            L"Shows 2D pink corner box and distance through walls for all Mitas"); y2 += 34.0f;
        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"Threat / Mannequin ESP", gEspThreats,
            L"Shows red threat boxes for Mannequins, Killer Mita & Slouch"); y2 += 34.0f;
        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"Chibi Mita ESP", gEspChibi,
            L"Highlights miniature Chibi Mitas in Cyan"); y2 += 34.0f;
        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"Bottom-Center Snaplines", gEspSnaplines,
            L"Draws tracer lines from bottom center of screen to Mita & Threats"); y2 += 38.0f;
        swprintf_s(tBuf, L"%.0fm", gEspMaxDist);
        DrawSliderRow(dc, 2, card2X + 12.0f, y2, cardW - 24.0f, L"Max ESP Render Distance", gEspMaxDist, 5.0f, 120.0f, tBuf); y2 += 56.0f;

        DrawTxt(dc, L"Tip: Door & Interactive Item ESP toggles live in Player & World tab.", card2X + 14.0f, y2, cardW - 28.0f, 22.0f, &fSmall, GpCol(0.60f, 0.65f, 0.78f));
        y2 += 26.0f;
        DrawTxt(dc, L"Hotkey [" + VkToKeyName(gKeyTpMita) + L"] teleports Mita to you anytime!", card2X + 14.0f, y2, cardW - 28.0f, 22.0f, &fSmallB, GpAccent(0.95f, 1.1f));
    }
    else if (gTab == 1) {
        // ---- TAB 1: Player, Doors & World ----
        DrawCard(dc, card1X, cY, cardW, cH, L"Doors & World Interactions");
        float y = cY + 46.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Auto-Unlock All Doors", gAutoUnlockDoors,
            L"Continuously sets ObjectDoor.lockDoor = false on every door in the scene"); y += 34.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Door ESP (Locked vs Unlocked)", gEspDoors,
            L"Marks locked doors in Amber and unlocked doors in Emerald"); y += 34.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Interactive Item / Key ESP", gEspItems,
            L"Shows active ItemInteractive objects, keys, batteries & cartridges"); y += 34.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Long Interaction Reach (25m)", gLongReach,
            L"Extends PlayerMove.distanceCast so you can grab/use items from afar"); y += 44.0f;

        if (DrawActionButton(dc, card1X + 12.0f, y, cardW - 24.0f, 36.0f, L"Unlock All Doors Now  [" + VkToKeyName(gKeyUnlockDoors) + L"]", true,
            L"Unlocks every ObjectDoor in the current chapter immediately"))
            EnqueueAction(ACT_UNLOCK_ALL_DOORS);
        y += 44.0f;
        if (DrawActionButton(dc, card1X + 12.0f, y, cardW - 24.0f, 34.0f, L"Open & Swing All Doors", false,
            L"Unlocks and swings open every door immediately"))
            EnqueueAction(ACT_OPEN_ALL_DOORS);
        y += 44.0f;
        if (DrawActionButton(dc, card1X + 12.0f, y, cardW - 24.0f, 34.0f, L"Break Cutscene / Camera Lock", false,
            L"Calls GameController.CutsceneStop() and frees player movement/mouse"))
            EnqueueAction(ACT_BREAK_CUTSCENE);

        // Right Card: Movement, Noclip & FOV
        DrawCard(dc, card2X, cY, cardW, cH, L"Movement, Noclip & Camera");
        float y2 = cY + 46.0f;
        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"Move Freely in Cutscenes", gFreeMoveCutscene,
            L"Clears dontMove / stopMouseMove / blockInteractive locks every frame"); y2 += 34.0f;
        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"Player Free-Fly / Noclip  [" + VkToKeyName(gKeyNoclip) + L"]", gPlayerNoclip,
            L"Fly through walls/doors with WASD + Space/Ctrl when menu is closed"); y2 += 34.0f;
        swprintf_s(tBuf, L"%.1f m/s", gNoclipSpeed);
        DrawSliderRow(dc, 3, card2X + 12.0f, y2, cardW - 24.0f, L"Noclip Fly Speed (Hold Shift = 2.2x)", gNoclipSpeed, 2.0f, 40.0f, tBuf); y2 += 46.0f;

        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"Walk / Run Speed Multiplier", gPlayerSpeedOn,
            L"Scales PlayerMove walk, run & animation speeds cleanly"); y2 += 34.0f;
        swprintf_s(tBuf, L"%.2fx", gPlayerSpeedMult);
        DrawSliderRow(dc, 4, card2X + 12.0f, y2, cardW - 24.0f, L"Player Speed Multiplier", gPlayerSpeedMult, 0.5f, 5.0f, tBuf); y2 += 46.0f;

        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"Custom Player FOV Override", gCustomFovOn,
            L"Overrides GlobalGame.playerFov continuously"); y2 += 34.0f;
        swprintf_s(tBuf, L"%.0f deg", gCustomFov);
        DrawSliderRow(dc, 5, card2X + 12.0f, y2, cardW - 24.0f, L"Camera Field of View", gCustomFov, 50.0f, 120.0f, tBuf); y2 += 46.0f;

        if (DrawActionButton(dc, card2X + 12.0f, y2, cardW - 24.0f, 32.0f, L"Toggle Game Built-In Free Camera", false,
            L"Calls MiSide's internal ConsoleCall.CameraFly"))
            EnqueueAction(ACT_TOGGLE_BUILTIN_CAMFLY);
    }
    else if (gTab == 2) {
        // ---- TAB 2: Outfits, Dev Console & World ----
        DrawCard(dc, card1X, cY, cardW, cH, L"Developer Console & QOL Flags");
        float y = cY + 46.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Unlock Built-In Dev Console", gUnlockDevConsole,
            L"Sets ConsoleMain.dev = true and disables liteVersion restrictions"); y += 34.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Always Allow Photo Mode", gAlwaysPhotomode,
            L"Clears GlobalGame.closePhotomode lock in every location"); y += 34.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Always Allow Dialogue Skip", gAlwaysSkipDlg,
            L"Sets GlobalGame.canSkipDialogue = true"); y += 34.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Disable Censor Filter", gDisableCensor,
            L"Forces GlobalGame.censor = false"); y += 44.0f;

        if (DrawActionButton(dc, card1X + 12.0f, y, cardW - 24.0f, 34.0f, L"Open Photo Mode Now", true,
            L"Forces GameController.PhotomodeActive(true) immediately"))
            EnqueueAction(ACT_OPEN_PHOTOMODE);
        y += 42.0f;
        if (DrawActionButton(dc, card1X + 12.0f, y, cardW - 24.0f, 34.0f, L"Toggle Collider / Event Triggers", false,
            L"Calls ConsoleCall.ShowTriggers() to draw invisible triggers in 3D"))
            EnqueueAction(ACT_TOGGLE_DEV_TRIGGERS);
        y += 42.0f;
        if (DrawActionButton(dc, card1X + 12.0f, y, cardW - 24.0f, 34.0f, L"Toggle Dev Scene Info Overlay", false,
            L"Calls ConsoleCall.ShowInformation()"))
            EnqueueAction(ACT_TOGGLE_DEV_INFO);

        // Right Card: Outfits, Holidays & TimeScale
        DrawCard(dc, card2X, cY, cardW, cH, L"Outfits, Themes & Game Speed");
        float y2 = cY + 46.0f;
        if (DrawActionButton(dc, card2X + 12.0f, y2, cardW - 24.0f, 38.0f, L"Unlock All Outfits & Peaceful Flags", true,
            L"Unlocks all MenuClothes_Case items & enables Peaceful Mode hints/holidays"))
            EnqueueAction(ACT_UNLOCK_OUTFITS_PEACE);
        y2 += 48.0f;

        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"Force Outfit / Variant Lock", gOverrideCloth,
            L"Continuously locks GlobalGame.clothMita & clothVariantMita"); y2 += 34.0f;
        float fC = (float)gClothIdx, fV = (float)gClothVarIdx;
        swprintf_s(tBuf, L"Outfit #%d", gClothIdx);
        DrawSliderRow(dc, 6, card2X + 12.0f, y2, cardW - 24.0f, L"Mita Outfit Index", fC, 0.0f, 12.0f, tBuf);
        gClothIdx = std::clamp((int)lroundf(fC), 0, 12); y2 += 42.0f;
        swprintf_s(tBuf, L"Variant #%d", gClothVarIdx);
        DrawSliderRow(dc, 7, card2X + 12.0f, y2, cardW - 24.0f, L"Outfit Color Variant", fV, 0.0f, 5.0f, tBuf);
        gClothVarIdx = std::clamp((int)lroundf(fV), 0, 5); y2 += 46.0f;

        float hw = (cardW - 30.0f) * 0.5f;
        DrawToggleRow(dc, card2X + 12.0f, y2, hw, L"Halloween Theme", gThemeHalloween);
        DrawToggleRow(dc, card2X + 18.0f + hw, y2, hw, L"Christmas Theme", gThemeChristmas); y2 += 38.0f;

        DrawToggleRow(dc, card2X + 12.0f, y2, cardW - 24.0f, L"Custom Unity TimeScale", gTimeScaleOn,
            L"Speeds up or slows down the entire game clock"); y2 += 32.0f;
        swprintf_s(tBuf, L"%.2fx", gTimeScaleVal);
        DrawSliderRow(dc, 8, card2X + 12.0f, y2, cardW - 24.0f, L"Game Speed Multiplier", gTimeScaleVal, 0.10f, 5.0f, tBuf);
    }
    else if (gTab == 3) {
        // ---- TAB 3: Mini-Games & Achievements ----
        DrawCard(dc, card1X, cY, cardW, cH, L"Tamagotchi & Card Mini-Games");
        float y = cY + 46.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Infinite Tamagotchi Energy (100%)", gInfTamaEnergy,
            L"Locks Tamagotchi energy at 100 across chores & mini-games"); y += 36.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"Instant Ready All Cassettes", gReadyCassettes,
            L"Marks cassette1/2/3 ready inside Tamagotchi cartridge mode"); y += 36.0f;
        DrawToggleRow(dc, card1X + 12.0f, y, cardW - 24.0f, L"God Cards in Table Card Game (99)", gGodCards,
            L"Sets Damage = 99, Shield = 99, Heart = 99 on all table cards"); y += 46.0f;

        float halfW = (cardW - 32.0f) * 0.5f;
        if (DrawActionButton(dc, card1X + 12.0f, y, halfW, 38.0f, L"+10,000 Coins"))
            EnqueueAction(ACT_ADD_TAMA_COINS, 10000);
        if (DrawActionButton(dc, card1X + 20.0f + halfW, y, halfW, 38.0f, L"+100,000 Coins", true))
            EnqueueAction(ACT_ADD_TAMA_COINS, 100000);
        y += 50.0f;

        if (DrawActionButton(dc, card1X + 12.0f, y, cardW - 24.0f, 36.0f, L"Stop Tetris / Mini-Game Lock", false,
            L"Cancels active Tetris lock via GameController.TetrisStop()"))
            EnqueueAction(ACT_STOP_TETRIS);

        // Right Card: Achievements & Quick Utilities
        DrawCard(dc, card2X, cY, cardW, cH, L"Achievements & Progression");
        float y2 = cY + 46.0f;
        DrawTxt(dc, L"Unlocks every entry inside AchievementsController & marks get=true.", card2X + 14.0f, y2, cardW - 28.0f, 20.0f, &fSmall, GpCol(0.75f, 0.79f, 0.88f));
        y2 += 34.0f;

        if (DrawActionButton(dc, card2X + 12.0f, y2, cardW - 24.0f, 44.0f, L"UNLOCK ALL ACHIEVEMENTS (1-CLICK)", true,
            L"Triggers AchievementsController.AchievementCompleted across all 26 achievements"))
            EnqueueAction(ACT_UNLOCK_ACHIEVEMENTS);
        y2 += 56.0f;

        if (gStats.achievTotal > 0) {
            swprintf_s(tBuf, L"Last Run: Unlocked %d / %d entries", gStats.achievUnlocked, gStats.achievTotal);
            DrawTxt(dc, tBuf, card2X + 14.0f, y2, cardW - 28.0f, 20.0f, &fSmallB, GpAccent(0.95f, 1.15f));
            y2 += 30.0f;
        }
        DrawTxt(dc, L"Best used in Main Menu or any loaded Chapter scene.", card2X + 14.0f, y2, cardW - 28.0f, 20.0f, &fSmall, GpCol(0.55f, 0.59f, 0.72f));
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
            { L"Unlock All Doors Now",     &gKeyUnlockDoors },
            { L"Toggle Freeze Mita / AI",  &gKeyFreezeMita },
            { L"Teleport Mita To Player",  &gKeyTpMita },
            { L"Toggle Player Noclip/Fly", &gKeyNoclip },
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
        swprintf_s(tBuf, L"%d%%", (int)lroundf(gMenuAlpha * 100.0f));
        DrawSliderRow(dc, 9, card2X + 12.0f, y2, cardW - 24.0f, L"Obsidian Glass Opacity", gMenuAlpha, 0.50f, 0.98f, tBuf); y2 += 44.0f;
        swprintf_s(tBuf, L"%.0f%%", gUiScale * 100.0f);
        DrawSliderRow(dc, 10, card2X + 12.0f, y2, cardW - 24.0f, L"Menu UI Scale", gUiScale, 0.80f, 1.50f, tBuf); y2 += 48.0f;

        if (DrawActionButton(dc, card2X + 12.0f, y2, cardW - 24.0f, 34.0f, L"Safely Unload MARS_MiSide.dll", false,
            L"Restores all hooks, WndProc, DXGI & ejects DLL cleanly")) {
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

    g.ResetClip();
    Pen rim(GpCol(1.f, 1.f, 1.f, 0.14f), 1.2f);
    g.DrawPath(&rim, &winClip);
}

// ============================================================================
// D3D11 + D3D11On12 OVERLAY + GPU-BATCHED 2D ESP RENDERER
// ============================================================================
static ID3D11Device*             gD3D11Dev   = nullptr;
static ID3D11DeviceContext*      gD3D11Ctx   = nullptr;
static ID3D11RenderTargetView*   gMainRTV    = nullptr;
static ID3D11Texture2D*          gMenuTex    = nullptr;
static ID3D11ShaderResourceView* gMenuSRV    = nullptr;
static ID3D11VertexShader*       gQuadVS     = nullptr;
static ID3D11PixelShader*        gQuadPS     = nullptr;
static ID3D11Buffer*             gQuadCB     = nullptr;
static ID3D11BlendState*         gBlendPma   = nullptr;
static ID3D11RasterizerState*    gRastNoCull = nullptr;
static ID3D11DepthStencilState*  gDepthOff   = nullptr;
static ID3D11SamplerState*       gSamplerLin = nullptr;

// GPU 2D ESP Pipeline & Font Atlas
static constexpr int kAtlasW = 256;
static constexpr int kAtlasH = 128;
static constexpr int kMaxEspVerts = 8192;

struct EspVertex {
    float x, y;
    float u, v;
    float r, g, b, a;
};

struct GlyphMetrics {
    float u0, v0, u1, v1;
    float w, h;
};
static GlyphMetrics gGlyphs[96]{};
static constexpr float kWhiteU = 252.0f / 256.0f;
static constexpr float kWhiteV = 124.0f / 128.0f;

static ID3D11Texture2D*          gFontTex = nullptr;
static ID3D11ShaderResourceView* gFontSRV = nullptr;
static ID3D11VertexShader*       gEspVS   = nullptr;
static ID3D11PixelShader*        gEspPS   = nullptr;
static ID3D11InputLayout*        gEspIL   = nullptr;
static ID3D11Buffer*             gEspVB   = nullptr;

// Optional D3D12 Path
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

static const char* kEspVsHlsl = R"(
cbuffer CB : register(b0) { float4 rect; float4 screen; };
struct VSIn { float2 pos : POSITION; float2 uv : TEXCOORD0; float4 col : COLOR0; };
struct VSOut { float4 pos : SV_Position; float4 col : COLOR0; float2 uv : TEXCOORD0; };
VSOut main(VSIn v) {
    VSOut o;
    o.pos = float4((v.pos.x / screen.x) * 2.0f - 1.0f, 1.0f - (v.pos.y / screen.y) * 2.0f, 0.0f, 1.0f);
    o.col = v.col;
    o.uv = v.uv;
    return o;
}
)";

static const char* kEspPsHlsl = R"(
Texture2D atlas : register(t0);
SamplerState samp0 : register(s0);
struct PSIn { float4 pos : SV_Position; float4 col : COLOR0; float2 uv : TEXCOORD0; };
float4 main(PSIn i) : SV_Target {
    float4 t = atlas.Sample(samp0, i.uv);
    float4 pmaCol = float4(i.col.rgb * i.col.a, i.col.a);
    return t * pmaCol;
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
    if (gEspVB)      { gEspVB->Release(); gEspVB = nullptr; }
    if (gEspIL)      { gEspIL->Release(); gEspIL = nullptr; }
    if (gEspVS)      { gEspVS->Release(); gEspVS = nullptr; }
    if (gEspPS)      { gEspPS->Release(); gEspPS = nullptr; }
    if (gFontSRV)    { gFontSRV->Release(); gFontSRV = nullptr; }
    if (gFontTex)    { gFontTex->Release(); gFontTex = nullptr; }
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

static void BuildEspFontAtlas()
{
    std::vector<uint32_t> px((size_t)kAtlasW * (size_t)kAtlasH, 0);
    Bitmap bmp(kAtlasW, kAtlasH, kAtlasW * 4, PixelFormat32bppPARGB, (BYTE*)px.data());
    {
        Graphics g(&bmp);
        g.SetSmoothingMode(SmoothingModeHighQuality);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g.Clear(Color(0, 0, 0, 0));

        FontFamily ff(L"Segoe UI");
        Font f(&ff, 12.5f, FontStyleBold, UnitPixel);
        SolidBrush white(Color(255, 255, 255, 255));
        const StringFormat* typo = StringFormat::GenericTypographic();

        for (int i = 0; i < 95; i++) {
            wchar_t ch[2] = { (wchar_t)(32 + i), 0 };
            int col = i % 16;
            int row = i / 16;
            float cx = (float)(col * 16 + 1);
            float cy = (float)(row * 20 + 1);
            RectF box{};
            g.MeasureString(ch, 1, &f, PointF(0, 0), typo, &box);
            float adv = (i == 0) ? 4.5f : std::clamp(box.Width + 0.5f, 3.5f, 14.0f);
            g.DrawString(ch, 1, &f, PointF(cx, cy), typo, &white);
            gGlyphs[i].u0 = cx / (float)kAtlasW;
            gGlyphs[i].v0 = cy / (float)kAtlasH;
            gGlyphs[i].u1 = (cx + adv) / (float)kAtlasW;
            gGlyphs[i].v1 = (cy + 16.0f) / (float)kAtlasH;
            gGlyphs[i].w  = adv;
            gGlyphs[i].h  = 16.0f;
        }
        // Solid opaque white block in bottom-right corner for textured/solid quad batching
        g.FillRectangle(&white, 248, 120, 8, 8);
    }

    D3D11_TEXTURE2D_DESC td{};
    td.Width = kAtlasW; td.Height = kAtlasH; td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA initData{ px.data(), kAtlasW * 4, 0 };
    if (SUCCEEDED(gD3D11Dev->CreateTexture2D(&td, &initData, &gFontTex)) && gFontTex) {
        gD3D11Dev->CreateShaderResourceView(gFontTex, nullptr, &gFontSRV);
    }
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

    // ESP shaders & input layout
    if (SUCCEEDED(D3DCompile(kEspVsHlsl, strlen(kEspVsHlsl), nullptr, nullptr, nullptr, "main", "vs_4_0", 0, 0, &vsBlob, nullptr))) {
        if (SUCCEEDED(D3DCompile(kEspPsHlsl, strlen(kEspPsHlsl), nullptr, nullptr, nullptr, "main", "ps_4_0", 0, 0, &psBlob, nullptr))) {
            gD3D11Dev->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &gEspVS);
            gD3D11Dev->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &gEspPS);
            D3D11_INPUT_ELEMENT_DESC ied[3] = {
                { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
                { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 8,  D3D11_INPUT_PER_VERTEX_DATA, 0 },
                { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            };
            gD3D11Dev->CreateInputLayout(ied, 3, vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), &gEspIL);
            psBlob->Release();
        }
        vsBlob->Release();
    }

    D3D11_BUFFER_DESC vbd{};
    vbd.ByteWidth = sizeof(EspVertex) * kMaxEspVerts;
    vbd.Usage = D3D11_USAGE_DYNAMIC;
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    vbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    gD3D11Dev->CreateBuffer(&vbd, nullptr, &gEspVB);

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

    BuildEspFontAtlas();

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

static void PushQuad(std::vector<EspVertex>& verts, float x, float y, float w, float h,
                     float u0, float v0, float u1, float v1, float r, float g, float b, float a)
{
    if (verts.size() + 6 > kMaxEspVerts) return;
    verts.push_back({ x,     y,     u0, v0, r, g, b, a });
    verts.push_back({ x + w, y,     u1, v0, r, g, b, a });
    verts.push_back({ x + w, y + h, u1, v1, r, g, b, a });
    verts.push_back({ x,     y,     u0, v0, r, g, b, a });
    verts.push_back({ x + w, y + h, u1, v1, r, g, b, a });
    verts.push_back({ x,     y + h, u0, v1, r, g, b, a });
}

static void PushSolidRect(std::vector<EspVertex>& verts, float x, float y, float w, float h, float r, float g, float b, float a)
{
    PushQuad(verts, x, y, w, h, kWhiteU, kWhiteV, kWhiteU, kWhiteV, r, g, b, a);
}

static void PushLine(std::vector<EspVertex>& verts, float x1, float y1, float x2, float y2, float thick, float r, float g, float b, float a)
{
    if (verts.size() + 6 > kMaxEspVerts) return;
    float dx = x2 - x1, dy = y2 - y1;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.5f) return;
    float nx = (-dy / len) * (thick * 0.5f);
    float ny = (dx / len)  * (thick * 0.5f);
    verts.push_back({ x1 + nx, y1 + ny, kWhiteU, kWhiteV, r, g, b, a });
    verts.push_back({ x2 + nx, y2 + ny, kWhiteU, kWhiteV, r, g, b, a });
    verts.push_back({ x2 - nx, y2 - ny, kWhiteU, kWhiteV, r, g, b, a });
    verts.push_back({ x1 + nx, y1 + ny, kWhiteU, kWhiteV, r, g, b, a });
    verts.push_back({ x2 - nx, y2 - ny, kWhiteU, kWhiteV, r, g, b, a });
    verts.push_back({ x1 - nx, y1 - ny, kWhiteU, kWhiteV, r, g, b, a });
}

static float MeasureEspTextW(const char* txt)
{
    float w = 0.0f;
    for (const char* p = txt; *p; p++) {
        int idx = (unsigned char)*p - 32;
        if (idx < 0 || idx >= 95) idx = 0;
        w += gGlyphs[idx].w;
    }
    return w;
}

static void PushEspText(std::vector<EspVertex>& verts, float x, float y, const char* txt, float r, float g, float b, float a)
{
    float cx = x;
    for (const char* p = txt; *p; p++) {
        int idx = (unsigned char)*p - 32;
        if (idx < 0 || idx >= 95) idx = 0;
        const auto& gm = gGlyphs[idx];
        if (idx > 0) {
            PushQuad(verts, cx + 1.0f, y + 1.0f, gm.w, gm.h, gm.u0, gm.v0, gm.u1, gm.v1, 0.0f, 0.0f, 0.0f, a * 0.85f);
            PushQuad(verts, cx, y, gm.w, gm.h, gm.u0, gm.v0, gm.u1, gm.v1, r, g, b, a);
        }
        cx += gm.w;
    }
}

static void BuildEspVertices(std::vector<EspVertex>& verts)
{
    verts.clear();
    std::vector<EspItem> items;
    {
        std::lock_guard<std::mutex> lk(gEspMtx);
        items = gEspDrawList;
    }
    if (items.empty()) return;

    for (const auto& it : items) {
        float cr = 1.0f, cg = 1.0f, cb = 1.0f;
        switch (it.cat) {
        case ESP_MITA:        cr = 0.98f; cg = 0.30f; cb = 0.60f; break; // Mita Neon Pink
        case ESP_THREAT:      cr = 1.00f; cg = 0.22f; cb = 0.28f; break; // Crimson
        case ESP_CHIBI:       cr = 0.22f; cg = 0.80f; cb = 0.98f; break; // Cyan
        case ESP_DOOR_LOCKED: cr = 0.98f; cg = 0.65f; cb = 0.12f; break; // Amber
        case ESP_DOOR_OPEN:   cr = 0.15f; cg = 0.86f; cb = 0.55f; break; // Emerald
        case ESP_ITEM:        cr = 0.72f; cg = 0.48f; cb = 0.98f; break; // Violet
        }

        if (it.hasBox) {
            // Subtle dark outline + colored corner brackets
            float cl = std::clamp(it.w * 0.28f, 6.0f, 18.0f);
            float t = 2.0f;
            float x = it.x, y = it.y, w = it.w, h = it.h;
            PushSolidRect(verts, x, y, w, h, cr, cg, cb, 0.08f);
            // Top-Left
            PushSolidRect(verts, x, y, cl, t, cr, cg, cb, 0.95f);
            PushSolidRect(verts, x, y, t, cl, cr, cg, cb, 0.95f);
            // Top-Right
            PushSolidRect(verts, x + w - cl, y, cl, t, cr, cg, cb, 0.95f);
            PushSolidRect(verts, x + w - t, y, t, cl, cr, cg, cb, 0.95f);
            // Bottom-Left
            PushSolidRect(verts, x, y + h - t, cl, t, cr, cg, cb, 0.95f);
            PushSolidRect(verts, x, y + h - cl, t, cl, cr, cg, cb, 0.95f);
            // Bottom-Right
            PushSolidRect(verts, x + w - cl, y + h - t, cl, t, cr, cg, cb, 0.95f);
            PushSolidRect(verts, x + w - t, y + h - cl, t, cl, cr, cg, cb, 0.95f);

            if (gEspSnaplines && (it.cat == ESP_MITA || it.cat == ESP_THREAT)) {
                PushLine(verts, (float)gViewportW * 0.5f, (float)gViewportH, it.x + w * 0.5f, y + h, 1.4f, cr, cg, cb, 0.55f);
            }
        } else {
            PushSolidRect(verts, it.cx - 3.0f, it.cy - 3.0f, 6.0f, 6.0f, cr, cg, cb, 0.95f);
        }

        float tw = MeasureEspTextW(it.label);
        float lx = (it.hasBox ? it.cx : it.cx) - tw * 0.5f;
        float ly = it.hasBox ? (it.y - 19.0f) : (it.cy + 6.0f);
        PushSolidRect(verts, lx - 5.0f, ly - 1.0f, tw + 10.0f, 17.0f, 0.03f, 0.03f, 0.06f, 0.72f);
        PushSolidRect(verts, lx - 5.0f, ly + 15.0f, tw + 10.0f, 1.5f, cr, cg, cb, 0.85f);
        PushEspText(verts, lx, ly, it.label, 0.97f, 0.98f, 1.0f, 0.98f);
    }
}

static void RenderOverlayOnFrame(IDXGISwapChain* sc)
{
    if (!EnsureSwapChainReady(sc)) return;

    // Input Update & Hotkeys (Work even when menu is hidden)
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
        if (JustPressed(gKeyUnlockDoors)) EnqueueAction(ACT_UNLOCK_ALL_DOORS);
        if (JustPressed(gKeyFreezeMita))  { gFreezeMita = !gFreezeMita; ShowToast(gFreezeMita ? L"Mita & Threats FROZEN" : L"Mita & Threats Unfrozen"); gUiDirty = true; }
        if (JustPressed(gKeyTpMita))      EnqueueAction(ACT_TP_MITA_TO_ME);
        if (JustPressed(gKeyNoclip))      { gPlayerNoclip = !gPlayerNoclip; ShowToast(gPlayerNoclip ? L"Player Noclip ON" : L"Player Noclip OFF"); gUiDirty = true; }
        if (JustPressed(gKeyUnload))      gUnloadRequested = true;
    }

    static std::vector<EspVertex> espVerts;
    BuildEspVertices(espVerts);
    bool drawEsp  = !espVerts.empty() && gEspVS && gEspPS && gEspIL && gEspVB && gFontSRV;
    bool drawMenu = gMenu;

    if (!drawEsp && !drawMenu) {
        gPrevMouseDown = false;
        gClickEdge = false;
        gDraggingWin = false;
        gDraggingSlider = -1;
        return;
    }

    double scaledW = kBaseW * (double)gUiScale;
    double scaledH = kBaseH * (double)gUiScale;

    if (drawMenu) {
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

        gWinX = std::clamp(gWinX, 0.0, (double)(std::max)(40.0, (double)gViewportW - scaledW * 0.4));
        gWinY = std::clamp(gWinY, 0.0, (double)(std::max)(40.0, (double)gViewportH - scaledH * 0.4));

        static ULONGLONG lastDraw = 0;
        ULONGLONG now = GetTickCount64();
        if (gUiDirty.exchange(false) || gClickEdge || gMouseDown || gThemeIdx == 9 || (now - lastDraw) >= 33) {
            RenderMenuBitmap();
            lastDraw = now;
            gD3D11Ctx->UpdateSubresource(gMenuTex, 0, nullptr, gCanvasPixels.data(), kBaseW * 4, 0);
        }
        gPrevMouseDown = md;
    } else {
        gPrevMouseDown = false;
        gClickEdge = false;
        gDraggingWin = false;
        gDraggingSlider = -1;
    }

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

    // Save full D3D11 pipeline state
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

    ID3D11Buffer* oldVB = nullptr;
    UINT oldStride = 0, oldOffset = 0;
    gD3D11Ctx->IAGetVertexBuffers(0, 1, &oldVB, &oldStride, &oldOffset);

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
    gD3D11Ctx->PSSetSamplers(0, 1, &gSamplerLin);
    gD3D11Ctx->VSSetConstantBuffers(0, 1, &gQuadCB);

    // 1. Render 2D ESP Layer first (behind menu)
    if (drawEsp) {
        if (SUCCEEDED(gD3D11Ctx->Map(gEspVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &msr))) {
            size_t copyVerts = (std::min)(espVerts.size(), (size_t)kMaxEspVerts);
            memcpy(msr.pData, espVerts.data(), copyVerts * sizeof(EspVertex));
            gD3D11Ctx->Unmap(gEspVB, 0);

            UINT stride = sizeof(EspVertex), off = 0;
            gD3D11Ctx->IASetInputLayout(gEspIL);
            gD3D11Ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            gD3D11Ctx->IASetVertexBuffers(0, 1, &gEspVB, &stride, &off);
            gD3D11Ctx->VSSetShader(gEspVS, nullptr, 0);
            gD3D11Ctx->PSSetShader(gEspPS, nullptr, 0);
            gD3D11Ctx->PSSetShaderResources(0, 1, &gFontSRV);
            gD3D11Ctx->Draw((UINT)copyVerts, 0);
        }
    }

    // 2. Render MARS Menu Window on top
    if (drawMenu) {
        gD3D11Ctx->IASetInputLayout(nullptr);
        gD3D11Ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        gD3D11Ctx->VSSetShader(gQuadVS, nullptr, 0);
        gD3D11Ctx->PSSetShader(gQuadPS, nullptr, 0);
        gD3D11Ctx->PSSetShaderResources(0, 1, &gMenuSRV);
        gD3D11Ctx->Draw(4, 0);
    }

    // Restore D3D11 state
    gD3D11Ctx->PSSetSamplers(0, 1, &oldPSSamp);
    gD3D11Ctx->PSSetShaderResources(0, 1, &oldPSSRV);
    gD3D11Ctx->PSSetShader(oldPS, oldPSInst, oldPSCnt);
    gD3D11Ctx->VSSetConstantBuffers(0, 1, &oldVSCB);
    gD3D11Ctx->VSSetShader(oldVS, oldVSInst, oldVSCnt);
    gD3D11Ctx->IASetVertexBuffers(0, 1, &oldVB, &oldStride, &oldOffset);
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
    if (oldVB) oldVB->Release();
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
        if (gRebindingIdx >= 0) {
            int cap = -1;
            if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) cap = (int)wParam;
            else if (msg == WM_LBUTTONDOWN) cap = VK_LBUTTON;
            else if (msg == WM_RBUTTONDOWN) cap = VK_RBUTTON;
            else if (msg == WM_MBUTTONDOWN) cap = VK_MBUTTON;
            else if (msg == WM_XBUTTONDOWN) cap = (GET_XBUTTON_WPARAM(wParam) == XBUTTON1) ? VK_XBUTTON1 : VK_XBUTTON2;

            if (cap != -1) {
                if (cap != VK_ESCAPE) {
                    int* ptrs[6] = { &gKeyMenu, &gKeyUnlockDoors, &gKeyFreezeMita, &gKeyTpMita, &gKeyNoclip, &gKeyUnload };
                    *ptrs[gRebindingIdx] = cap;
                    ShowToast(L"Rebound Key to [" + VkToKeyName(cap) + L"]");
                }
                gRebindingIdx = -1;
                gUiDirty = true;
                return 0;
            }
        }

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
    WNDCLASSEXW wc{ sizeof(wc), CS_CLASSDC, DefWindowProcW, 0, 0, GetModuleHandleW(nullptr), nullptr, nullptr, nullptr, nullptr, L"MARS_MISIDE_DX", nullptr };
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
    MarsLog("==== MARS_MiSide.dll Starting ====");

    GdiplusStartupInput gsi{};
    GdiplusStartup(&gGdippToken, &gsi, nullptr);

    LoadThemeConfig();
    AutoLoadStartupConfig();

    InitDxgiHooks();
    InitIl2CppAndGameHooks();

    MarsLog("[MARS_MiSide] Fully Operational!");

    while (!gUnloading.load() && !gUnloadRequested.load()) {
        Sleep(50);
    }

    MarsLog("[MARS_MiSide] Clean Unload Initiated...");
    gUnloading = true;
    RestoreMiSideStateOnUnload();

    if (gGameHwnd && oWndProc) {
        SetWindowLongPtrW(gGameHwnd, GWLP_WNDPROC, (LONG_PTR)oWndProc);
        oWndProc = nullptr;
    }

    RemoveAllHooks();
    Sleep(120);

    ReleaseD3DObjects();
    CleanupMarsLogoBitmaps();
    if (gCanvasBmp) { delete gCanvasBmp; gCanvasBmp = nullptr; }
    if (gGdippToken) GdiplusShutdown(gGdippToken);

    MarsLog("==== MARS_MiSide.dll Unloaded Cleanly ====");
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
