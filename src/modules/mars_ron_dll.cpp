// MARS_RoN.dll - MARS In-Game Tactical Dashboard for Ready or Not (UE 5.3.2)
// Features:
//  - Smooth Rounded Argus-Style Glass UI (920 x 580) matching MARSLoader.exe
//  - Top-Right 10 Circular Theme Swatches (including Animated Chroma RGB Wave)
//  - Ambient Floating Starfield Particles + Adjustable Glass Opacity Slider
//  - 6 Categories: Aim, ESP, Player (Movement/Immunity/FOV), Combat (Weapons/OPK), Exploits, Config
//  - In-Game 5-Slot Config Manager (saves/loads ALL features + optional Auto-Load on Inject)

#define NOMINMAX
#include <Windows.h>
#include <string>
#include <cmath>
#include <cstdio>
#include <algorithm>

#include "SDK/Basic.hpp"
#include "SDK/CoreUObject_classes.hpp"
#include "SDK/Engine_classes.hpp"
#include "SDK/ReadyOrNot_classes.hpp"

using namespace SDK;

// ---------------- 10 Theme Presets (Synced with MARSLoader.exe) ----------------
struct MarsTheme {
    const wchar_t* name;
    float r, g, b;
};

static constexpr int kNumThemes = 10;
static constexpr MarsTheme kThemes[kNumThemes] = {
    { L"MARS Violet",      0.55f, 0.36f, 0.96f }, // 0: #8B5CF6 (MARS Deep Violet)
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

static int    gThemeIdx     = 0;
static float  gMenuAlpha    = 0.80f;      // 0.50 .. 0.98 translucent black glass opacity

// ---------------- Menu & Feature State ----------------
static bool   gMenu         = true;
static int    gTab          = 0;          // 0=Aim, 1=ESP, 2=Player, 3=Combat, 4=Exploits, 5=Config

// Tab 0: Aim & Silent
static bool   gAimEnabled   = false;
static int    gAimMode      = 0;          // 0 = Camera Aimbot, 1 = Silent Aim (Bullet Redirection)
static float  gSmoothness   = 5.0f;       // 1.0 .. 20.0
static int    gAimBone      = 0;          // 0 = Head, 1 = Neck, 2 = Torso, 3 = Pelvis
static bool   gUseAimKey    = true;
static int    gAimKey       = VK_RBUTTON;
static bool   gFovCircle    = false;
static float  gFovRadius    = 150.0f;     // 30.0 .. 500.0

// Tab 1: ESP & World
static bool   gEsp          = false;
static bool   gShowDist     = true;
static bool   gShowDead     = false;
static bool   gObjEsp       = false;

// Tab 2: Player & Movement
static bool   gSpeedHack    = false;
static float  gSpeedMult    = 2.2f;       // 1.0x .. 6.0x
static bool   gNoclip       = false;
static float  gNoclipSpeed  = 12.0f;      // 4.0 .. 35.0 m/s
static bool   gNoStunGas    = false;      // Flashbang / Stinger / CS Gas / Taser Immunity
static bool   gNoLowReady   = false;      // Never lower gun near walls/doors/teammates
static bool   gCustomFov    = false;
static float  gPlayerFov    = 110.0f;     // 75.0 .. 135.0 deg
static bool   gThirdPerson  = false;

// Tab 3: Combat & Weapons
static bool   gGodMode        = false;
static bool   gInfClip        = false;
static bool   gNoRecoilSpread = false;    // 100% Laser Zero Recoil + Zero Spread + Zero Bob
static bool   gRapidFire      = false;    // Force Full-Auto + Fire Rate Multiplier
static float  gFireRateMult   = 3.5f;     // 1.0x .. 12.0x
static bool   gFastReloadAds  = false;    // Instant ADS & Instant Reload
static bool   gDamageBoost    = false;    // Damage & Armor Penetration Multiplier
static float  gDamageMult     = 5.0f;     // 1.0x .. 10.0x
static bool   gOpkEnabled     = false;    // OPK (Pull Enemies to Crosshair)
static bool   gOpkHoldKey     = true;     // Hold [T] key for OPK
static float  gOpkDist        = 4.5f;     // 2.0m .. 12.0m

// Tab 4: World & AI Exploits
static bool   gKillAura       = false;    // Auto-Neutralize all suspects in range
static std::wstring gExploitStatus = L"Ready — Click any World Exploit below";
static bool   gTrigMassSurrender   = false;
static bool   gTrigOneHpAll        = false;
static bool   gTrigPullEvidence    = false;
static bool   gTrigAutoReportAll   = false;

// Tab 5: In-Game Config System (5 Named Slots)
static int    gSelectedCfgSlot = 0;       // 0..4
static int    gStartupCfgSlot  = -1;      // -1 = None, 0..4 = Auto-load when game starts
static std::wstring gCfgStatus = L"Select a Config Profile below to Save or Load";
static const wchar_t* kConfigSlotNames[5] = {
    L"Slot 1 — Legit / Tactical",
    L"Slot 2 — Silent Aim / Rage",
    L"Slot 3 — ESP & Visuals Only",
    L"Slot 4 — Custom Profile A",
    L"Slot 5 — Custom Profile B"
};

static bool   gWaitingKey    = false;
static bool   gWasGodMode    = false;
static bool   gWasNoclip     = false;
static bool   gWasSpeedHack  = false;
static bool   gWasThirdPers  = false;
static volatile bool gUnload = false;

// Silent aim target state
static bool    gHasSilentTarget = false;
static FVector gSilentBonePos{0.0, 0.0, 0.0};

// Large Widescreen Argus-Style Dashboard Geometry (920 x 580)
static double gWinX         = 90.0;
static double gWinY         = 70.0;
static constexpr double kWinW     = 920.0;
static constexpr double kWinH     = 580.0;
static constexpr double kSideW    = 200.0;
static constexpr double kTopBarH  = 62.0;

static bool   gDraggingWin    = false;
static double gDragOffX       = 0.0;
static double gDragOffY       = 0.0;
static int    gDraggingSlider = -1;
static float  gUiScale        = 1.40f;
static double gMenuDrawScale  = 1.0;
// Sliders:
//  1 = Aim Smoothness, 2 = FOV Radius, 3 = Menu Opacity
//  4 = Speed Multiplier, 5 = Noclip Speed, 6 = Camera FOV
//  7 = Rapid Fire Mult, 8 = Damage Mult, 9 = OPK Distance
static bool   gPrevMouseDown  = false;

// Ambient background starfield particles inside the menu
struct StarParticle {
    double rx, ry;
    double vx, vy;
    float alpha;
};
static StarParticle gStars[32];
static bool gStarsInit = false;

static void InitStars()
{
    if (gStarsInit) return;
    unsigned int seed = 0x1337BEEF;
    for (int i = 0; i < 32; i++) {
        seed = seed * 1664525u + 1013904223u;
        gStars[i].rx = kSideW + 10.0 + (seed % (int)(kWinW - kSideW - 20.0));
        seed = seed * 1664525u + 1013904223u;
        gStars[i].ry = kTopBarH + 10.0 + (seed % (int)(kWinH - kTopBarH - 20.0));
        gStars[i].vx = ((int)(seed % 11) - 5) * 0.05;
        gStars[i].vy = -0.08 - (double)(seed % 8) * 0.015;
        gStars[i].alpha = 0.16f + (float)(seed % 38) / 100.0f;
    }
    gStarsInit = true;
}

// ---------------- Hooks ----------------
using PostRender_t = void(__fastcall*)(UGameViewportClient*, UCanvas*);
static PostRender_t oPostRender = nullptr;
static void** gFakeVPTable = nullptr;
static void** gRealVPTable = nullptr;
static UGameViewportClient* gHookedVP = nullptr;
static constexpr int kPostRenderIdx = 0x71;
static constexpr int kVTableSize    = 0x200;

using OnFire_t = void(__fastcall*)(ABaseMagazineWeapon*, FRotator*, FVector*);
static OnFire_t oWeaponOnFire = nullptr;
static void** gFakeWepTable = nullptr;
static void** gRealWepTable = nullptr;
static ABaseMagazineWeapon* gHookedWeapon = nullptr;
static constexpr int kWeaponOnFireIdx = 0x121;
static constexpr int kWepVTableSize   = 0x260;

// ---------------- Config & Theme Persistence ----------------
static std::wstring GetTempDirStr()
{
    wchar_t tmp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp);
    return std::wstring(tmp);
}

static void SaveSyncedTheme()
{
    std::wstring p = GetTempDirStr() + L"mars_theme.cfg";
    FILE* f = _wfopen(p.c_str(), L"w");
    if (f) {
        fprintf(f, "%d\n", gThemeIdx);
        fclose(f);
    }
}

static void LoadSyncedTheme()
{
    std::wstring p = GetTempDirStr() + L"mars_theme.cfg";
    FILE* f = _wfopen(p.c_str(), L"r");
    if (f) {
        int idx = 0;
        if (fscanf_s(f, "%d", &idx) == 1 && idx >= 0 && idx < kNumThemes) {
            gThemeIdx = idx;
        }
        fclose(f);
    }
}

static std::wstring GetConfigFilePath(int slot)
{
    return GetTempDirStr() + L"mars_config_slot_" + std::to_wstring(slot + 1) + L".cfg";
}

static void SaveStartupConfigPreference()
{
    std::wstring p = GetTempDirStr() + L"mars_autoload_slot.cfg";
    FILE* f = _wfopen(p.c_str(), L"w");
    if (f) {
        fprintf(f, "%d\n", gStartupCfgSlot);
        fclose(f);
    }
}

static bool SaveConfigSlot(int slot)
{
    std::wstring p = GetConfigFilePath(slot);
    FILE* f = _wfopen(p.c_str(), L"w");
    if (!f) return false;
    fprintf(f, "esp=%d\n",        gEsp ? 1 : 0);
    fprintf(f, "show_dist=%d\n",  gShowDist ? 1 : 0);
    fprintf(f, "show_dead=%d\n",  gShowDead ? 1 : 0);
    fprintf(f, "obj_esp=%d\n",    gObjEsp ? 1 : 0);
    fprintf(f, "god_mode=%d\n",   gGodMode ? 1 : 0);
    fprintf(f, "inf_clip=%d\n",   gInfClip ? 1 : 0);
    fprintf(f, "no_recoil=%d\n",  gNoRecoilSpread ? 1 : 0);
    fprintf(f, "rapid_fire=%d\n", gRapidFire ? 1 : 0);
    fprintf(f, "fire_rate=%.2f\n",gFireRateMult);
    fprintf(f, "fast_rel=%d\n",   gFastReloadAds ? 1 : 0);
    fprintf(f, "dmg_boost=%d\n",  gDamageBoost ? 1 : 0);
    fprintf(f, "dmg_mult=%.2f\n", gDamageMult);
    fprintf(f, "opk_en=%d\n",     gOpkEnabled ? 1 : 0);
    fprintf(f, "opk_key=%d\n",    gOpkHoldKey ? 1 : 0);
    fprintf(f, "opk_dist=%.2f\n", gOpkDist);
    fprintf(f, "speed_hack=%d\n", gSpeedHack ? 1 : 0);
    fprintf(f, "speed_mult=%.2f\n",gSpeedMult);
    fprintf(f, "noclip=%d\n",     gNoclip ? 1 : 0);
    fprintf(f, "noclip_spd=%.2f\n",gNoclipSpeed);
    fprintf(f, "no_stun=%d\n",    gNoStunGas ? 1 : 0);
    fprintf(f, "no_lowrdy=%d\n",  gNoLowReady ? 1 : 0);
    fprintf(f, "cust_fov=%d\n",   gCustomFov ? 1 : 0);
    fprintf(f, "plr_fov=%.2f\n",  gPlayerFov);
    fprintf(f, "third_p=%d\n",    gThirdPerson ? 1 : 0);
    fprintf(f, "aim_en=%d\n",     gAimEnabled ? 1 : 0);
    fprintf(f, "aim_mode=%d\n",   gAimMode);
    fprintf(f, "smooth=%.2f\n",   gSmoothness);
    fprintf(f, "aim_bone=%d\n",   gAimBone);
    fprintf(f, "use_key=%d\n",    gUseAimKey ? 1 : 0);
    fprintf(f, "aim_key=%d\n",    gAimKey);
    fprintf(f, "fov_circle=%d\n", gFovCircle ? 1 : 0);
    fprintf(f, "fov_rad=%.2f\n",  gFovRadius);
    fprintf(f, "theme=%d\n",      gThemeIdx);
    fprintf(f, "opacity=%.2f\n",  gMenuAlpha);
    fprintf(f, "ui_scale=%.2f\n", gUiScale);
    fclose(f);
    SaveSyncedTheme();
    gCfgStatus = L"Saved all settings to " + std::wstring(kConfigSlotNames[slot]);
    return true;
}

static bool LoadConfigSlot(int slot)
{
    std::wstring p = GetConfigFilePath(slot);
    FILE* f = _wfopen(p.c_str(), L"r");
    if (!f) {
        gCfgStatus = L"Slot " + std::to_wstring(slot + 1) + L" is empty — Click SAVE first!";
        return false;
    }
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        int iv = 0;
        float fv = 0.0f;
        if (sscanf_s(line, "esp=%d", &iv) == 1)             gEsp = (iv != 0);
        else if (sscanf_s(line, "show_dist=%d", &iv) == 1)  gShowDist = (iv != 0);
        else if (sscanf_s(line, "show_dead=%d", &iv) == 1)  gShowDead = (iv != 0);
        else if (sscanf_s(line, "obj_esp=%d", &iv) == 1)    gObjEsp = (iv != 0);
        else if (sscanf_s(line, "god_mode=%d", &iv) == 1)   gGodMode = (iv != 0);
        else if (sscanf_s(line, "inf_clip=%d", &iv) == 1)   gInfClip = (iv != 0);
        else if (sscanf_s(line, "no_recoil=%d", &iv) == 1)  gNoRecoilSpread = (iv != 0);
        else if (sscanf_s(line, "rapid_fire=%d", &iv) == 1) gRapidFire = (iv != 0);
        else if (sscanf_s(line, "fire_rate=%f", &fv) == 1)  gFireRateMult = std::clamp(fv, 1.0f, 12.0f);
        else if (sscanf_s(line, "fast_rel=%d", &iv) == 1)   gFastReloadAds = (iv != 0);
        else if (sscanf_s(line, "dmg_boost=%d", &iv) == 1)  gDamageBoost = (iv != 0);
        else if (sscanf_s(line, "dmg_mult=%f", &fv) == 1)   gDamageMult = std::clamp(fv, 1.0f, 10.0f);
        else if (sscanf_s(line, "opk_en=%d", &iv) == 1)     gOpkEnabled = (iv != 0);
        else if (sscanf_s(line, "opk_key=%d", &iv) == 1)    gOpkHoldKey = (iv != 0);
        else if (sscanf_s(line, "opk_dist=%f", &fv) == 1)   gOpkDist = std::clamp(fv, 2.0f, 12.0f);
        else if (sscanf_s(line, "speed_hack=%d", &iv) == 1) gSpeedHack = (iv != 0);
        else if (sscanf_s(line, "speed_mult=%f", &fv) == 1) gSpeedMult = std::clamp(fv, 1.0f, 6.0f);
        else if (sscanf_s(line, "noclip=%d", &iv) == 1)     gNoclip = (iv != 0);
        else if (sscanf_s(line, "noclip_spd=%f", &fv) == 1) gNoclipSpeed = std::clamp(fv, 4.0f, 35.0f);
        else if (sscanf_s(line, "no_stun=%d", &iv) == 1)    gNoStunGas = (iv != 0);
        else if (sscanf_s(line, "no_lowrdy=%d", &iv) == 1)  gNoLowReady = (iv != 0);
        else if (sscanf_s(line, "cust_fov=%d", &iv) == 1)   gCustomFov = (iv != 0);
        else if (sscanf_s(line, "plr_fov=%f", &fv) == 1)    gPlayerFov = std::clamp(fv, 75.0f, 135.0f);
        else if (sscanf_s(line, "third_p=%d", &iv) == 1)    gThirdPerson = (iv != 0);
        else if (sscanf_s(line, "aim_en=%d", &iv) == 1)     gAimEnabled = (iv != 0);
        else if (sscanf_s(line, "aim_mode=%d", &iv) == 1)   gAimMode = std::clamp(iv, 0, 1);
        else if (sscanf_s(line, "smooth=%f", &fv) == 1)     gSmoothness = std::clamp(fv, 1.0f, 20.0f);
        else if (sscanf_s(line, "aim_bone=%d", &iv) == 1)   gAimBone = std::clamp(iv, 0, 3);
        else if (sscanf_s(line, "use_key=%d", &iv) == 1)    gUseAimKey = (iv != 0);
        else if (sscanf_s(line, "aim_key=%d", &iv) == 1)    gAimKey = iv;
        else if (sscanf_s(line, "fov_circle=%d", &iv) == 1) gFovCircle = (iv != 0);
        else if (sscanf_s(line, "fov_rad=%f", &fv) == 1)    gFovRadius = std::clamp(fv, 30.0f, 500.0f);
        else if (sscanf_s(line, "theme=%d", &iv) == 1)      gThemeIdx = std::clamp(iv, 0, kNumThemes - 1);
        else if (sscanf_s(line, "opacity=%f", &fv) == 1)    gMenuAlpha = std::clamp(fv, 0.50f, 0.98f);
        else if (sscanf_s(line, "ui_scale=%f", &fv) == 1)   gUiScale = std::clamp(fv, 0.70f, 1.50f);
    }
    fclose(f);
    SaveSyncedTheme();
    gCfgStatus = L"Loaded " + std::wstring(kConfigSlotNames[slot]) + L"!";
    return true;
}

static bool ConfigSlotExists(int slot)
{
    std::wstring p = GetConfigFilePath(slot);
    DWORD a = GetFileAttributesW(p.c_str());
    return (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY));
}

static void CheckStartupConfig()
{
    std::wstring p = GetTempDirStr() + L"mars_autoload_slot.cfg";
    FILE* f = _wfopen(p.c_str(), L"r");
    if (f) {
        int slot = -1;
        if (fscanf_s(f, "%d", &slot) == 1 && slot >= -1 && slot < 5) {
            gStartupCfgSlot = slot;
            if (slot >= 0) {
                gSelectedCfgSlot = slot;
                LoadConfigSlot(slot);
            }
        }
        fclose(f);
    }
}

static unsigned int MarsCrc32(const unsigned char* data, size_t len)
{
    unsigned int crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= (unsigned int)data[i];
        for (int b = 0; b < 8; ++b)
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
    }
    return crc ^ 0xFFFFFFFFu;
}

static void WriteBE32(unsigned char* p, unsigned int v)
{
    p[0] = (unsigned char)((v >> 24) & 0xFFu);
    p[1] = (unsigned char)((v >> 16) & 0xFFu);
    p[2] = (unsigned char)((v >> 8) & 0xFFu);
    p[3] = (unsigned char)(v & 0xFFu);
}

static double ClampD(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }
static double SmoothCov(double d, double feather) { return ClampD(0.5 - d / feather, 0.0, 1.0); }

static double EllipseFullDist(double lx, double ly, double rx, double ry)
{
    double t = std::atan2(ly * rx, lx * ry);
    for (int it = 0; it < 4; ++it) {
        double ct = std::cos(t), st = std::sin(t);
        double ex = rx * ct - lx, ey = ry * st - ly;
        double qx = -rx * st, qy = ry * ct;
        double fp = ex * qx + ey * qy;
        double fpp = qx * qx + qy * qy + (ex * (-rx * ct) + ey * (-ry * st));
        if (std::abs(fpp) > 1e-5) t -= ClampD(fp / fpp, -0.4, 0.4);
    }
    double dx = lx - rx * std::cos(t), dy = ly - ry * std::sin(t);
    return std::sqrt(dx * dx + dy * dy);
}

static double EllipseArcDist(double lx, double ly, double rx, double ry, double tMin, double tMax)
{
    double t = std::atan2(ly * rx, lx * ry);
    if (t < tMin || t > tMax) {
        double dx0 = lx - rx * std::cos(tMin), dy0 = ly - ry * std::sin(tMin);
        double dx1 = lx - rx * std::cos(tMax), dy1 = ly - ry * std::sin(tMax);
        t = (dx0 * dx0 + dy0 * dy0 < dx1 * dx1 + dy1 * dy1) ? tMin : tMax;
    }
    for (int it = 0; it < 4; ++it) {
        double ct = std::cos(t), st = std::sin(t);
        double ex = rx * ct - lx, ey = ry * st - ly;
        double qx = -rx * st, qy = ry * ct;
        double fp = ex * qx + ey * qy;
        double fpp = qx * qx + qy * qy + (ex * (-rx * ct) + ey * (-ry * st));
        if (std::abs(fpp) > 1e-5) t = ClampD(t - ClampD(fp / fpp, -0.4, 0.4), tMin, tMax);
    }
    double dx = lx - rx * std::cos(t), dy = ly - ry * std::sin(t);
    return std::sqrt(dx * dx + dy * dy);
}

static UTexture2D* gLogoTex[4] = { nullptr, nullptr, nullptr, nullptr };
static int32 gLogoTexIdx[4] = { -1, -1, -1, -1 };
static ULONGLONG gLogoRetryTick = 0;

static bool IsRoNLogoTexAlive(int layer)
{
    UTexture2D* tex = gLogoTex[layer];
    int32 idx = gLogoTexIdx[layer];
    if (!tex || idx < 0 || !UObject::GObjects || idx >= UObject::GObjects->Num()) return false;
    if (UObject::GObjects->GetByIndex(idx) != (UObject*)tex) return false;
    return UKismetSystemLibrary::IsValid(tex) && tex->IsA(UTexture2D::StaticClass());
}

static UTexture2D* CreateRoNB1LogoLayer(UObject* ctx, int layer)
{
    const int S = 128;
    const size_t blockRows = 64;
    const size_t blockBytes = blockRows * (size_t)(1 + S * 4); // 32,832 <= 65535 per stored block
    const size_t idatDataSize = 2 + 2 * (5 + blockBytes) + 4;
    const size_t totalPng = 8 + 25 + 12 + idatDataSize + 12;
    unsigned char* png = new unsigned char[totalPng];
    size_t pos = 0;

    static const unsigned char kPngSig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    for (int i = 0; i < 8; ++i) png[pos++] = kPngSig[i];

    // IHDR chunk
    WriteBE32(png + pos, 13u); pos += 4;
    unsigned char* ihdrType = png + pos;
    png[pos++] = 'I'; png[pos++] = 'H'; png[pos++] = 'D'; png[pos++] = 'R';
    WriteBE32(png + pos, (unsigned int)S); pos += 4;
    WriteBE32(png + pos, (unsigned int)S); pos += 4;
    png[pos++] = 8; // bit depth
    png[pos++] = 6; // RGBA
    png[pos++] = 0; // compression
    png[pos++] = 0; // filter
    png[pos++] = 0; // interlace
    WriteBE32(png + pos, MarsCrc32(ihdrType, 17)); pos += 4;

    // IDAT chunk
    WriteBE32(png + pos, (unsigned int)idatDataSize); pos += 4;
    unsigned char* idatType = png + pos;
    png[pos++] = 'I'; png[pos++] = 'D'; png[pos++] = 'A'; png[pos++] = 'T';
    png[pos++] = 0x78; png[pos++] = 0x01; // zlib header (no compression)

    constexpr double kCos25 = 0.9063077870366499;
    constexpr double kSin25 = 0.42261826174069944;
    constexpr double kPi    = 3.14159265358979323846;
    unsigned int s1 = 1u, s2 = 0u;

    for (int blk = 0; blk < 2; ++blk) {
        png[pos++] = (blk == 1) ? 0x01 : 0x00; // BFINAL on second block, BTYPE=00 stored
        unsigned int len = (unsigned int)blockBytes, nlen = (~len) & 0xFFFFu;
        png[pos++] = (unsigned char)(len & 0xFFu);
        png[pos++] = (unsigned char)((len >> 8) & 0xFFu);
        png[pos++] = (unsigned char)(nlen & 0xFFu);
        png[pos++] = (unsigned char)((nlen >> 8) & 0xFFu);

        for (size_t rowInBlk = 0; rowInBlk < blockRows; ++rowInBlk) {
            int py = blk * (int)blockRows + (int)rowInBlk;
            png[pos++] = 0; // filter type None
            s1 = (s1 + 0u) % 65521u; s2 = (s2 + s1) % 65521u;
            for (int pxx = 0; pxx < S; ++pxx) {
                double accA = 0.0;
                for (int sy = 0; sy < 2; ++sy) {
                    double v = (((double)py + ((double)sy + 0.5) * 0.5) / (double)S) * 64.0;
                    for (int sx = 0; sx < 2; ++sx) {
                        double u = (((double)pxx + ((double)sx + 0.5) * 0.5) / (double)S) * 64.0;
                        double blur = 0.65;

                        double dPlanet = std::hypot(u - 31.0, v - 33.0) - 20.0;
                        double pa   = ClampD(0.5 - dPlanet / blur, 0.0, 1.0);
                        double dVoid = std::hypot(u - 34.5, v - 29.5) - 15.8;
                        double va   = ClampD(0.5 - dVoid / blur, 0.0, 1.0);
                        double rimA = ClampD(1.0 - std::abs(dVoid) / (0.85 * blur), 0.0, 1.0) * 0.38;

                        double dx = u - 32.0, dy = v - 32.0;
                        double rxp = dx * kCos25 - dy * kSin25;
                        double ryp = dx * kSin25 + dy * kCos25;
                        double q     = std::hypot(rxp / 27.0, ryp / 9.0);
                        double grad  = std::hypot(rxp / 729.0, ryp / 81.0);
                        double edist = std::abs(q - 1.0) / std::max(grad, 1e-5);
                        double backA = ClampD(1.0 - (edist - 1.2) / blur, 0.0, 1.0) * 0.45;

                        double aRad = 27.0, bRad = 9.0;
                        double tMin = 0.09, tMax = kPi - 0.09;
                        double t = (ryp >= 0.0) ? ClampD(std::atan2(ryp / bRad, rxp / aRad), tMin, tMax)
                                                : ((rxp >= 0.0) ? tMin : tMax);
                        for (int it = 0; it < 4; ++it) {
                            double ct = std::cos(t), st = std::sin(t);
                            double ex = aRad * ct, ey = bRad * st;
                            double qx = ex - rxp, qy = ey - ryp;
                            double dxt = -aRad * st, dyt = bRad * ct;
                            double num = qx * dxt + qy * dyt;
                            double den = dxt * dxt + dyt * dyt + qx * (-ex) + qy * (-ey);
                            if (std::abs(den) > 1e-5) t = ClampD(t - num / den, tMin, tMax);
                        }
                        double arcD   = std::hypot(rxp - aRad * std::cos(t), ryp - bRad * std::sin(t));
                        double frontA = ClampD(1.0 - (arcD - 1.80) / blur, 0.0, 1.0);
                        double moonA  = ClampD(0.5 - (std::hypot(u - 13.8, v - 16.8) - 2.25) / blur, 0.0, 1.0);

                        double stX = std::abs(u - 47.0) / 9.2;
                        double stY = std::abs(v - 17.0) / 9.2;
                        double starA = 0.0;
                        if (stX <= 1.25 && stY <= 1.25) {
                            double fStar = std::pow(stX, 0.56) + std::pow(stY, 0.56);
                            starA = ClampD(0.5 - ((fStar - 1.0) * 8.0) / blur, 0.0, 1.0);
                        }

                        double aVal = 0.0;
                        if (layer == 0) {
                            aVal = va;
                        } else if (layer == 1) {
                            double gGlow = ClampD(1.0 - std::hypot(u - 30.0, v - 34.0) / 28.0, 0.0, 1.0);
                            double glowA = (gGlow * gGlow) * 0.22;
                            double cres  = pa * (1.0 - va);
                            aVal = std::max(std::max(glowA, cres), std::max(rimA, backA));
                        } else if (layer == 2) {
                            double gt    = 1.0 - ClampD(((u - 11.0) + (v - 13.0)) / 62.0, 0.0, 1.0);
                            double sheen = pa * (1.0 - va) * gt * 0.85;
                            aVal = std::max(sheen, std::max(frontA, moonA));
                        } else {
                            aVal = starA;
                        }
                        accA += aVal;
                    }
                }

                unsigned char aByte = (unsigned char)ClampD(accA * 0.25 * 255.0 + 0.5, 0.0, 255.0);
                unsigned char rgba[4] = { 255, 255, 255, aByte };
                for (int ch = 0; ch < 4; ++ch) {
                    png[pos++] = rgba[ch];
                    s1 = (s1 + (unsigned int)rgba[ch]) % 65521u;
                    s2 = (s2 + s1) % 65521u;
                }
            }
        }
    }
    WriteBE32(png + pos, (s2 << 16) | s1); pos += 4;
    WriteBE32(png + pos, MarsCrc32(idatType, 4 + idatDataSize)); pos += 4;

    // IEND chunk
    WriteBE32(png + pos, 0u); pos += 4;
    unsigned char* iendType = png + pos;
    png[pos++] = 'I'; png[pos++] = 'E'; png[pos++] = 'N'; png[pos++] = 'D';
    WriteBE32(png + pos, MarsCrc32(iendType, 4)); pos += 4;

    TArray<uint8> buf((uint8*)png, (int32)pos, (int32)pos);
    UTexture2D* tex = UKismetRenderingLibrary::GetDefaultObj()->ImportBufferAsTexture2D(ctx, buf);
    delete[] png;
    if (tex) tex->Filter = ETextureFilter::TF_Bilinear;
    return tex;
}

static bool EnsureRoNLogoTextures(UCanvas* c)
{
    bool allAlive = true;
    for (int i = 0; i < 4; ++i) {
        if (!IsRoNLogoTexAlive(i)) { allAlive = false; break; }
    }
    if (allAlive) return true;

    ULONGLONG now = GetTickCount64();
    if (gLogoRetryTick != 0 && (now - gLogoRetryTick) < 1000) return false;
    gLogoRetryTick = now;

    UObject* ctx = (UObject*)UWorld::GetWorld();
    if (!ctx) ctx = (UObject*)c;
    if (!ctx) return false;

    for (int i = 0; i < 4; ++i) {
        if (!IsRoNLogoTexAlive(i)) {
            UTexture2D* tex = CreateRoNB1LogoLayer(ctx, i);
            gLogoTex[i] = tex;
            gLogoTexIdx[i] = tex ? tex->Index : -1;
        }
    }
    for (int i = 0; i < 4; ++i) {
        if (!IsRoNLogoTexAlive(i)) return false;
    }
    return true;
}

// ---------------- Smooth Rounded Drawing Helpers ----------------
static FLinearColor Col(float r, float g, float b, float a = 1.f)
{
    FLinearColor c;
    c.R = r; c.G = g; c.B = b; c.A = a;
    return c;
}

static FLinearColor Accent(float alpha = 1.0f)
{
    if (gThemeIdx == 9) {
        double t = (double)GetTickCount64() * 0.0022;
        float r = (float)(std::sin(t) * 0.5 + 0.5);
        float g = (float)(std::sin(t + 2.094395) * 0.5 + 0.5);
        float b = (float)(std::sin(t + 4.188790) * 0.5 + 0.5);
        return Col(r, g, b, alpha);
    }
    const auto& t = kThemes[gThemeIdx % kNumThemes];
    return Col(t.r, t.g, t.b, alpha);
}

static FLinearColor LightAccent(float alpha = 1.0f)
{
    FLinearColor a = Accent(alpha);
    return Col(
        a.R + (1.0f - a.R) * 0.56f,
        a.G + (1.0f - a.G) * 0.56f,
        a.B + (1.0f - a.B) * 0.56f,
        alpha);
}

static FVector2D V2(double x, double y)
{
    FVector2D v;
    v.X = x; v.Y = y;
    return v;
}

static void FillRect(UCanvas* c, double x, double y, double w, double h, FLinearColor col)
{
    if (!c || w <= 0.0 || h <= 0.0) return;
    double sx = x * gMenuDrawScale, sy = y * gMenuDrawScale, sw = w * gMenuDrawScale, sh = h * gMenuDrawScale;
    if (c->DefaultTexture) {
        c->K2_DrawTexture(c->DefaultTexture, V2(sx, sy), V2(sw, sh), V2(0, 0), V2(1, 1), col, EBlendMode::BLEND_Translucent, 0.f, V2(0, 0));
    } else {
        c->K2_DrawLine(V2(sx, sy + sh * 0.5), V2(sx + sw, sy + sh * 0.5), (float)sh, col);
    }
}

// Pixel-Perfect Smooth Rounded Rectangle (1px exact scanlines, zero stair-step or overlap stripes)
static void FillRoundRect(UCanvas* c, double x, double y, double w, double h, double rad, FLinearColor col)
{
    if (w <= 0.0 || h <= 0.0) return;
    if (rad <= 1.0) {
        FillRect(c, x, y, w, h, col);
        return;
    }
    if (rad > h * 0.5) rad = h * 0.5;
    if (rad > w * 0.5) rad = w * 0.5;

    int steps = std::max(1, (int)std::ceil(rad));
    double midH = h - (double)steps * 2.0;
    if (midH > 0.0) {
        FillRect(c, x, y + (double)steps, w, midH, col);
    }
    for (int i = 0; i < steps; i++) {
        double dy = rad - ((double)i + 0.5);
        double norm = dy / rad;
        double inset = rad * (1.0 - std::sqrt(std::max(0.0, 1.0 - norm * norm)));
        double rowW = w - inset * 2.0;
        if (rowW > 0.5) {
            FillRect(c, x + inset, y + (double)i, rowW, 1.0, col);
            FillRect(c, x + inset, y + h - 1.0 - (double)i, rowW, 1.0, col);
        }
    }
}

// Smooth Anti-Aliased Glass Box (Uses 1px scanline FillRoundRect border — ZERO jagged K2_DrawLine!)
static void DrawGlassBox(UCanvas* c, double x, double y, double w, double h, double rad, FLinearColor fill, FLinearColor border)
{
    if (border.A > 0.005f) {
        FillRoundRect(c, x - 1.0, y - 1.0, w + 2.0, h + 2.0, rad + 1.0, border);
    }
    FillRoundRect(c, x, y, w, h, rad, fill);
}

static void DrawRoundBorder(UCanvas* c, double x, double y, double w, double h, double rad, float thick, FLinearColor col)
{
    if (rad > h * 0.5) rad = h * 0.5;
    if (rad > w * 0.5) rad = w * 0.5;
    double sc = gMenuDrawScale;
    x *= sc; y *= sc; w *= sc; h *= sc; rad *= sc; thick *= (float)sc;

    c->K2_DrawLine(V2(x + rad, y),         V2(x + w - rad, y),         thick, col);
    c->K2_DrawLine(V2(x + rad, y + h),     V2(x + w - rad, y + h),     thick, col);
    c->K2_DrawLine(V2(x, y + rad),         V2(x, y + h - rad),         thick, col);
    c->K2_DrawLine(V2(x + w, y + rad),     V2(x + w, y + h - rad),     thick, col);

    constexpr int kSegs = 16;
    constexpr double kHalfPi = 1.5707963267948966;
    double centersX[4] = { x + w - rad, x + rad,     x + rad,     x + w - rad };
    double centersY[4] = { y + h - rad, y + h - rad, y + rad,     y + rad     };
    double startAng[4] = { 0.0,         kHalfPi,     kHalfPi*2.0, kHalfPi*3.0 };

    for (int corner = 0; corner < 4; corner++) {
        double cx = centersX[corner];
        double cy = centersY[corner];
        double a0 = startAng[corner];
        FVector2D prev = V2(cx + std::cos(a0) * rad, cy + std::sin(a0) * rad);
        for (int s = 1; s <= kSegs; s++) {
            double ang = a0 + (kHalfPi * s) / (double)kSegs;
            FVector2D cur = V2(cx + std::cos(ang) * rad, cy + std::sin(ang) * rad);
            c->K2_DrawLine(prev, cur, thick, col);
            prev = cur;
        }
    }
}

static void Text(UCanvas* c, const wchar_t* s, double x, double y, FLinearColor col, bool centerX = false, double scale = 1.0)
{
    UFont* font = UEngine::GetEngine() ? UEngine::GetEngine()->SmallFont : nullptr;
    if (!font) return;
    double sc = scale * gMenuDrawScale;
    c->K2_DrawText(font, FString(s), V2(x * gMenuDrawScale, y * gMenuDrawScale), V2(sc, sc), col, 0.f, Col(0, 0, 0, 0.35f), V2(1, 1), centerX, false, false, Col(0, 0, 0, 0.f));
}

static void DrawCircle(UCanvas* c, double cx, double cy, double radius, int segments, float thick, FLinearColor col)
{
    constexpr double kTwoPi = 6.283185307179586;
    double step = kTwoPi / (double)segments;
    double sc = gMenuDrawScale;
    double scx = cx * sc, scy = cy * sc, srad = radius * sc;
    float sthick = thick * (float)sc;
    FVector2D prev = V2(scx + srad, scy);
    for (int i = 1; i <= segments; i++) {
        double ang = step * (double)i;
        FVector2D cur = V2(scx + std::cos(ang) * srad, scy + std::sin(ang) * srad);
        c->K2_DrawLine(prev, cur, sthick, col);
        prev = cur;
    }
}

static void FillCircleDot(UCanvas* c, double cx, double cy, double r, FLinearColor col)
{
    FillRoundRect(c, cx - r, cy - r, r * 2.0, r * 2.0, r, col);
}

static void DrawMarsB1Logo(UCanvas* c, double cx, double cy, double size)
{
    if (!c) return;
    if (EnsureRoNLogoTextures(c)) {
        FVector2D pos = V2((cx - size * 0.5) * gMenuDrawScale, (cy - size * 0.5) * gMenuDrawScale);
        FVector2D dim = V2(size * gMenuDrawScale, size * gMenuDrawScale);
        FLinearColor layerCols[4] = {
            Col(0.027f, 0.027f, 0.051f, 1.0f),
            Accent(1.0f),
            LightAccent(1.0f),
            Col(1.0f, 1.0f, 1.0f, 1.0f)
        };
        for (int i = 0; i < 4; ++i) {
            c->K2_DrawTexture(gLogoTex[i], pos, dim, V2(0, 0), V2(1, 1), layerCols[i], EBlendMode::BLEND_Translucent, 0.f, V2(0, 0));
        }
        return;
    }
    // Geometric vector fallback matched to crescent + tilted ring + moon + 4-pt star
    double s = size / 64.0;
    double sc = gMenuDrawScale;
    FillCircleDot(c, cx - 1.0 * s, cy + 1.0 * s, 20.0 * s, Accent(0.95f));
    FillCircleDot(c, cx + 2.5 * s, cy - 2.5 * s, 15.8 * s, Col(0.027f, 0.027f, 0.051f, 1.0f));
    constexpr double kCos25 = 0.9063077870366499;
    constexpr double kSin25 = 0.42261826174069944;
    constexpr double kPi = 3.14159265358979323846;
    FVector2D prev{};
    for (int i = 0; i <= 18; ++i) {
        double ang = 0.09 + (kPi - 0.18) * ((double)i / 18.0);
        double lx = 27.0 * s * std::cos(ang), ly = 9.0 * s * std::sin(ang);
        double wx = cx + lx * kCos25 + ly * kSin25;
        double wy = cy - lx * kSin25 + ly * kCos25;
        FVector2D pt = V2(wx * sc, wy * sc);
        if (i > 0) c->K2_DrawLine(prev, pt, (float)(3.2 * s * sc), LightAccent(1.0f));
        prev = pt;
    }
    FillCircleDot(c, cx - 18.2 * s, cy - 15.2 * s, 2.25 * s, LightAccent(1.0f));
    double sx = cx + 15.0 * s, sy = cy - 15.0 * s, arm = 8.5 * s;
    c->K2_DrawLine(V2((sx - arm) * sc, sy * sc), V2((sx + arm) * sc, sy * sc), (float)(2.4 * s * sc), Col(1.f, 1.f, 1.f, 1.f));
    c->K2_DrawLine(V2(sx * sc, (sy - arm) * sc), V2(sx * sc, (sy + arm) * sc), (float)(2.4 * s * sc), Col(1.f, 1.f, 1.f, 1.f));
}

static void DrawTreeConnector(UCanvas* c, double x, double y)
{
    FLinearColor lineCol = Col(0.32f, 0.30f, 0.52f, gMenuAlpha * 0.45f);
    double sc = gMenuDrawScale;
    c->K2_DrawLine(V2(x * sc, (y - 5.0) * sc), V2(x * sc, (y + 8.0) * sc), 1.1f * (float)sc, lineCol);
    c->K2_DrawLine(V2(x * sc, (y + 8.0) * sc), V2((x + 10.0) * sc, (y + 8.0) * sc), 1.1f * (float)sc, lineCol);
}

// Smooth Option A Frosted Obsidian Pill Switch
static void DrawPillSwitch(UCanvas* c, double x, double y, bool checked)
{
    double w = 36.0, h = 20.0;
    if (checked) {
        FillRoundRect(c, x - 2.5, y - 2.5, w + 5.0, h + 5.0, 12.5, Accent(0.22f));
        FillRoundRect(c, x, y, w, h, 10.0, Accent(0.96f));
        FillCircleDot(c, x + w - 10.0, y + h * 0.5, 6.5, Col(1.f, 1.f, 1.f, 1.f));
    } else {
        DrawGlassBox(c, x, y, w, h, 10.0, Col(0.05f, 0.05f, 0.08f, gMenuAlpha * 0.85f), Col(1.f, 1.f, 1.f, 0.12f));
        FillCircleDot(c, x + 10.0, y + h * 0.5, 6.0, Col(0.55f, 0.58f, 0.72f, 0.90f));
    }
}

static void DrawPillSlider(UCanvas* c, double x, double y, double w, float val, float minV, float maxV, const std::wstring& valText)
{
    double t = std::clamp((double)(val - minV) / (double)(maxV - minV), 0.0, 1.0);
    double trackH = 6.0;
    double trackY = y + 6.0;
    FillRoundRect(c, x, trackY, w, trackH, 3.0, Col(1.f, 1.f, 1.f, 0.08f));
    if (t > 0.01) {
        FillRoundRect(c, x, trackY, std::max(6.0, w * t), trackH, 3.0, Accent(0.95f));
    }
    double kx = x + w * t;
    FillCircleDot(c, kx, trackY + 3.0, 8.5, Accent(0.28f));
    FillCircleDot(c, kx, trackY + 3.0, 6.5, Accent(1.0f));
    FillCircleDot(c, kx, trackY + 3.0, 4.5, Col(1.f, 1.f, 1.f, 1.f));
    Text(c, valText.c_str(), x + w + 10.0, y - 1.0, Col(0.88f, 0.90f, 0.97f), false, 0.92);
}

static void DrawPillButton(UCanvas* c, double x, double y, double w, double h, const std::wstring& txt, bool highlight = false)
{
    double rad = std::min(11.0, h * 0.45);
    if (highlight) {
        FillRoundRect(c, x - 2.0, y - 2.0, w + 4.0, h + 4.0, rad + 2.0, Accent(0.16f));
    }
    DrawGlassBox(c, x, y, w, h, rad,
        highlight ? Accent(0.24f) : Col(0.06f, 0.06f, 0.10f, gMenuAlpha * 0.78f),
        highlight ? Accent(0.55f) : Col(1.f, 1.f, 1.f, 0.10f));
    Text(c, txt.c_str(), x + w * 0.5, y + (h - 16.0) * 0.5, highlight ? Col(1.f, 1.f, 1.f) : Col(0.88f, 0.91f, 0.97f), true, 0.92);
}

// ---------------- Game Helpers ----------------
static bool IsOffline(UWorld* w)
{
    return w && w->NetDriver == nullptr && UKismetSystemLibrary::IsStandalone(w);
}

static int DistMeters(const FVector& a, const FVector& b)
{
    double dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return (int)(std::sqrt(dx * dx + dy * dy + dz * dz) / 100.0 + 0.5);
}

static std::wstring TextToWString(const FText& txt, const wchar_t* fallback)
{
    FString fs = UKismetTextLibrary::Conv_TextToString(txt);
    if (fs.IsValid() && fs.Num() > 1) {
        const wchar_t* ws = fs.CStr();
        if (ws && ws[0] != L'\0') return std::wstring(ws);
    }
    return fallback;
}

static const wchar_t* BoneName(int idx)
{
    switch (idx) {
        case 0: return L"Head";
        case 1: return L"Neck";
        case 2: return L"Torso";
        default: return L"Pelvis";
    }
}

static std::wstring KeyName(int vk)
{
    switch (vk) {
        case VK_LBUTTON:  return L"Mouse 1";
        case VK_RBUTTON:  return L"Mouse 2 (RMB)";
        case VK_MBUTTON:  return L"Mouse 3";
        case VK_XBUTTON1: return L"Mouse 4";
        case VK_XBUTTON2: return L"Mouse 5";
        case VK_SHIFT:
        case VK_LSHIFT:   return L"L-Shift";
        case VK_RSHIFT:   return L"R-Shift";
        case VK_CONTROL:
        case VK_LCONTROL: return L"L-Ctrl";
        case VK_RCONTROL: return L"R-Ctrl";
        case VK_MENU:
        case VK_LMENU:    return L"L-Alt";
        case VK_RMENU:    return L"R-Alt";
        case VK_CAPITAL:  return L"CapsLock";
        case VK_SPACE:    return L"Space";
        default: break;
    }
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) {
        wchar_t buf[2] = { (wchar_t)vk, 0 };
        return buf;
    }
    return L"Key " + std::to_wstring(vk);
}

static bool IsAimKeyActive()
{
    if (!gUseAimKey) return true;
    if (gWaitingKey) return false;
    return (GetAsyncKeyState(gAimKey) & 0x8000) != 0;
}

// ---------------- Weapon OnFire Hook (Silent Aim) ----------------
static void __fastcall hkWeaponOnFire(ABaseMagazineWeapon* wep, FRotator* dir, FVector* spawnLoc)
{
    if (!gUnload && gAimEnabled && gAimMode == 1 && gHasSilentTarget && IsAimKeyActive() && dir && spawnLoc) {
        FRotator silentRot = UKismetMathLibrary::FindLookAtRotation(*spawnLoc, gSilentBonePos);
        *dir = silentRot;
        wep->AimAssistRotation = silentRot;
    }
    oWeaponOnFire(wep, dir, spawnLoc);
}

static void UnhookWeapon()
{
    if (gHookedWeapon && UKismetSystemLibrary::IsValid(gHookedWeapon)) {
        if (*reinterpret_cast<void***>(gHookedWeapon) == gFakeWepTable && gRealWepTable) {
            *reinterpret_cast<void***>(gHookedWeapon) = gRealWepTable;
        }
        gHookedWeapon->AimAssistRotation = FRotator{0.0, 0.0, 0.0};
    }
    gHookedWeapon = nullptr;
}

static void EnsureWeaponHook(ABaseMagazineWeapon* mw)
{
    if (mw == gHookedWeapon) return;
    UnhookWeapon();
    if (!mw) return;

    void** vt = *reinterpret_cast<void***>(mw);
    if (!vt) return;
    if (!gFakeWepTable) gFakeWepTable = new void*[kWepVTableSize];
    memcpy(gFakeWepTable, vt, sizeof(void*) * kWepVTableSize);
    gRealWepTable = vt;
    oWeaponOnFire = reinterpret_cast<OnFire_t>(vt[kWeaponOnFireIdx]);
    gFakeWepTable[kWeaponOnFireIdx] = reinterpret_cast<void*>(&hkWeaponOnFire);
    *reinterpret_cast<void***>(mw) = gFakeWepTable;
    gHookedWeapon = mw;
}

// ---------------- Player, Movement & Combat Modifiers ----------------
static void RestoreLimb(FLimbHealthData& limb)
{
    if (limb.MaxHealth > 0.f) limb.Health = limb.MaxHealth;
    if (limb.MaxTickets > 0)  limb.Tickets = limb.MaxTickets;
}

static void ApplyPlayerAndCombatCheats(APlayerController* pc, APlayerCharacter* me, bool enable)
{
    if (!me) return;

    // 1. GOD MODE
    if (enable && gGodMode) {
        me->bGodMode = true;
        me->bCanBeDamaged = false;
        if (auto* hp = me->CharacterHealth) {
            hp->bUnlimited = true;
            if (hp->MaxResource > 0.f) hp->Resource = hp->MaxResource;
            hp->HealthStatus = EPlayerHealthStatus::HS_Healthy;
            RestoreLimb(hp->RightLeg);
            RestoreLimb(hp->LeftLeg);
            RestoreLimb(hp->RightArm);
            RestoreLimb(hp->LeftArm);
            RestoreLimb(hp->Head);
        }
        if (me->PlayerState && me->PlayerState->IsA(AReadyOrNotPlayerState::StaticClass())) {
            auto* ps = static_cast<AReadyOrNotPlayerState*>(me->PlayerState);
            ps->bTorsoInjured = false;
            ps->bLeftArmInjured = false;
            ps->bRightArmInjured = false;
            ps->bLeftLegInjured = false;
            ps->bRightLegInjured = false;
            ps->bHeadInjured = false;
        }
        gWasGodMode = true;
    } else if (gWasGodMode) {
        me->bGodMode = false;
        me->bCanBeDamaged = true;
        if (auto* hp = me->CharacterHealth) {
            hp->bUnlimited = false;
        }
        gWasGodMode = false;
    }

    // 2. SPEED HACK & MOVEMENT MULTIPLIERS
    if (enable && gSpeedHack) {
        me->RunSpeed                      = 340.0f * gSpeedMult;
        me->WalkSpeedMultiplier           = gSpeedMult;
        me->SpeedModifier_Sprint          = 1.4f * gSpeedMult;
        me->SpeedModifier_SprintMax       = 1.6f * gSpeedMult;
        me->ForwardStrafeSpeedMultiplier  = gSpeedMult;
        me->BackwardStrafeSpeedMultiplier = gSpeedMult;
        me->SideStrafeSpeedMultiplier     = gSpeedMult;
        me->SpeedPercentLossPerLegInjury  = 0.0f;
        me->SpeedPercentLossWhenCarrying  = 0.0f;
        if (me->CharacterMovement) {
            me->CharacterMovement->MaxWalkSpeed = 400.0f * gSpeedMult;
            me->CharacterMovement->MaxAcceleration = 4096.0f * gSpeedMult;
        }
        gWasSpeedHack = true;
    } else if (gWasSpeedHack) {
        me->RunSpeed                      = 340.0f;
        me->WalkSpeedMultiplier           = 1.0f;
        me->SpeedModifier_Sprint          = 1.25f;
        me->SpeedModifier_SprintMax       = 1.35f;
        me->ForwardStrafeSpeedMultiplier  = 1.0f;
        me->BackwardStrafeSpeedMultiplier = 0.85f;
        me->SideStrafeSpeedMultiplier     = 0.90f;
        if (me->CharacterMovement) {
            me->CharacterMovement->MaxWalkSpeed = 340.0f;
            me->CharacterMovement->MaxAcceleration = 2048.0f;
        }
        gWasSpeedHack = false;
    }

    // 3. NOCLIP / GHOST FLY MODE
    if (enable && gNoclip && pc && pc->PlayerCameraManager) {
        me->SetActorEnableCollision(false);
        if (me->CharacterMovement) {
            me->CharacterMovement->MovementMode = EMovementMode::MOVE_Flying;
            me->CharacterMovement->Velocity = FVector{0.0, 0.0, 0.0};
        }
        FRotator camRot = pc->GetControlRotation();
        FVector fwd   = UKismetMathLibrary::GetForwardVector(camRot);
        FVector right = UKismetMathLibrary::GetRightVector(camRot);
        FVector moveDelta{0.0, 0.0, 0.0};
        double step = (double)gNoclipSpeed * 1.65; // cm per frame at ~60fps

        if (GetAsyncKeyState('W') & 0x8000) { moveDelta.X += fwd.X * step;   moveDelta.Y += fwd.Y * step;   moveDelta.Z += fwd.Z * step; }
        if (GetAsyncKeyState('S') & 0x8000) { moveDelta.X -= fwd.X * step;   moveDelta.Y -= fwd.Y * step;   moveDelta.Z -= fwd.Z * step; }
        if (GetAsyncKeyState('D') & 0x8000) { moveDelta.X += right.X * step; moveDelta.Y += right.Y * step; moveDelta.Z += right.Z * step; }
        if (GetAsyncKeyState('A') & 0x8000) { moveDelta.X -= right.X * step; moveDelta.Y -= right.Y * step; moveDelta.Z -= right.Z * step; }
        if (GetAsyncKeyState(VK_SPACE) & 0x8000)    { moveDelta.Z += step; }
        if (GetAsyncKeyState(VK_LCONTROL) & 0x8000) { moveDelta.Z -= step; }

        if (moveDelta.X != 0.0 || moveDelta.Y != 0.0 || moveDelta.Z != 0.0) {
            FVector cur = me->K2_GetActorLocation();
            cur.X += moveDelta.X;
            cur.Y += moveDelta.Y;
            cur.Z += moveDelta.Z;
            me->K2_SetActorLocation(cur, false, nullptr, true);
        }
        gWasNoclip = true;
    } else if (gWasNoclip) {
        me->SetActorEnableCollision(true);
        if (me->CharacterMovement) {
            me->CharacterMovement->MovementMode = EMovementMode::MOVE_Walking;
        }
        gWasNoclip = false;
    }

    // 4. ANTI-STUN / FLASHBANG / CS GAS / SUPPRESSION IMMUNITY
    if (enable && gNoStunGas) {
        me->bStunAimLocked              = false;
        me->StunMovementSpeedMultiplier = 1.0f;
        me->GasDamageTaken              = 0.0f;
        me->ExhaustionLevel             = 0.0f;
        me->FearLevel                   = 0.0f;
        me->FirstPersonShakeAmount      = 0.0f;
    }

    // 5. NO WALL LOW-READY (Never lower gun near walls/doors/allies)
    if (enable && gNoLowReady) {
        me->bForceLowReady        = false;
        me->bUserLowReady         = false;
        me->LowReadyTraceDistance = 0.0f;
    }

    // 6. CUSTOM FOV & THIRD-PERSON TOGGLE
    if (enable && gCustomFov) {
        me->BaseFoV = gPlayerFov;
    }
    if (enable && gThirdPerson) {
        me->bIsThirdPerson = true;
        gWasThirdPers = true;
    } else if (gWasThirdPers) {
        me->bIsThirdPerson = false;
        gWasThirdPers = false;
    }

    // 7. INSTANT ADS ON PLAYER
    if (enable && gFastReloadAds) {
        me->AimTime = 0.0f;
    }

    // 8. TRUE 100% LASER NO-RECOIL ON PLAYER CAMERA/MESH
    if (enable && gNoRecoilSpread) {
        me->PendingRecoil                     = FRotator{0.0, 0.0, 0.0};
        me->MeshspaceRecoilMovementMultiplier = FVector{0.0, 0.0, 0.0};
        me->CameraBobTrans                    = FVector{0.0, 0.0, 0.0};
        me->CameraBobRot                      = FRotator{0.0, 0.0, 0.0};
        me->WeaponBobTrans                    = FVector{0.0, 0.0, 0.0};
        me->WeaponBobRot                      = FRotator{0.0, 0.0, 0.0};
    }

    // 9. EQUIPPED WEAPON MODIFIERS
    if (!me->InventoryComp) return;
    ABaseWeapon* w = me->InventoryComp->LastEquippedWeapon;
    if (!w || !w->IsA(ABaseMagazineWeapon::StaticClass())) {
        UnhookWeapon();
        return;
    }

    auto* mw = static_cast<ABaseMagazineWeapon*>(w);
    EnsureWeaponHook(mw);

    // Infinite Clip & Magazines
    if (enable && gInfClip) {
        mw->bInfiniteAmmo = true;
        mw->bReloading = false;
        uint16 cap = 30;
        if (mw->AmmoMax > 0.f)       cap = (uint16)mw->AmmoMax;
        else if (mw->Capacity > 0)   cap = (uint16)mw->Capacity;

        for (int i = 0; i < mw->Magazines.Num(); i++) {
            if (mw->Magazines[i].Ammo < cap) {
                mw->Magazines[i].Ammo = cap;
            }
        }
    } else {
        mw->bInfiniteAmmo = false;
    }

    // Instant Reload & Fast ADS Zoom
    if (enable && gFastReloadAds) {
        mw->bReloading      = false;
        mw->ReloadHighTimer = 0.0f;
        mw->EquipHighTimer  = 0.0f;
        mw->ADSZoomInSpeed  = 80.0f;
        mw->ADSZoomOutSpeed = 80.0f;
    }

    // True 100% Laser No-Recoil & No-Spread on Weapon
    if (enable && gNoRecoilSpread) {
        for (int i = 0; i < mw->RecoilPattern.Num(); i++) {
            mw->RecoilPattern[i] = FRotator{0.0, 0.0, 0.0};
        }
        mw->ADSRecoilMultiplier      = 0.0f;
        mw->ADSSpreadMultiplier      = 0.0f;
        mw->SpreadPattern            = FRotator{0.0, 0.0, 0.0};
        mw->PendingSpread            = FRotator{0.0, 0.0, 0.0};
        mw->FirstShotRecoil          = 0.0f;
        mw->FirstShotSpread          = 0.0f;
        mw->VelocitySpreadMultiplier = 0.0f;
        mw->VelocityRecoilMultiplier = 0.0f;
        mw->RecoilMultiplierPitch    = 0.0f;
        mw->RecoilMultiplierYaw      = 0.0f;
        mw->bCalculateProcRecoil     = false;
        mw->RecoilFireStrength       = 0.0f;
        mw->RecoilFireStrengthFirst  = 0.0f;
        mw->RecoilAngleStrength      = 0.0f;
        mw->RecoilRandomness         = 0.0f;
        mw->RecoilRotationBuildup    = FRotator{0.0, 0.0, 0.0};
        mw->RecoilPositionBuildup    = FVector{0.0, 0.0, 0.0};
        mw->ProcRecoil_Trans         = FVector{0.0, 0.0, 0.0};
        mw->ProcRecoil_Rot           = FRotator{0.0, 0.0, 0.0};
        mw->ProcRecoil_Trans_Buildup = FVector{0.0, 0.0, 0.0};
        mw->ProcRecoil_Rot_Buildup   = FRotator{0.0, 0.0, 0.0};
        mw->Wobble                   = 0.0f;
    }

    // Rapid Fire & Force Full-Auto
    if (enable && gRapidFire) {
        mw->CurrentFireMode = EFireMode::FM_Auto;
        mw->DefaultFireMode = EFireMode::FM_Auto;
        mw->FireRate        = std::max(0.012f, 0.095f / gFireRateMult);
        mw->RefireDelay     = 0.0f;
        mw->FireHighTimer   = 0.0f;
    }

    // Damage & Armor Penetration Multiplier
    if (enable && gDamageBoost) {
        mw->bArmorPiercing           = true;
        mw->PenetrationDistance      = 5000.0f;
        float baseDmg = (mw->DefaultDamage > 5.0f) ? mw->DefaultDamage : 120.0f;
        mw->Damage                   = baseDmg * gDamageMult;
        mw->DamageSeverityMultiplier = gDamageMult;
        mw->BleedoutDamageMultiplier = gDamageMult;
    }

    // Silent Aim Assist Rotation
    if (enable && gAimEnabled && gAimMode == 1 && gHasSilentTarget && IsAimKeyActive()) {
        FVector muzzleLoc = mw->BulletSpawn ? mw->BulletSpawn->K2_GetComponentLocation() : mw->K2_GetActorLocation();
        mw->AimAssistRotation = UKismetMathLibrary::FindLookAtRotation(muzzleLoc, gSilentBonePos);
    } else {
        mw->AimAssistRotation = FRotator{0.0, 0.0, 0.0};
    }
}

// ---------------- Bone Lookup, ESP, Aim & World Exploits Loop ----------------
static FVector GetTargetBonePos(AReadyOrNotCharacter* ch, int boneChoice)
{
    if (ch->Mesh) {
        FName boneName{};
        bool hasBone = false;
        if (boneChoice == 0 && ch->HeadBones.Num() > 0) {
            boneName = ch->HeadBones[0];
            hasBone = true;
        } else if (boneChoice == 1 && ch->HeadBones.Num() > 1) {
            boneName = ch->HeadBones[1];
            hasBone = true;
        } else if (boneChoice == 1 && ch->HeadBones.Num() > 0) {
            FVector p = ch->Mesh->GetSocketLocation(ch->HeadBones[0]);
            if (p.X != 0.0 || p.Y != 0.0 || p.Z != 0.0) { p.Z -= 12.0; return p; }
        } else if (boneChoice == 2 && ch->UpperBody.Num() > 0) {
            boneName = ch->UpperBody[0];
            hasBone = true;
        } else if (boneChoice == 3 && ch->LowerBody.Num() > 0) {
            boneName = ch->LowerBody[0];
            hasBone = true;
        }
        if (hasBone) {
            FVector pos = ch->Mesh->GetSocketLocation(boneName);
            if (pos.X != 0.0 || pos.Y != 0.0 || pos.Z != 0.0) return pos;
        }
    }
    FVector fallback = ch->K2_GetActorLocation();
    double half = ch->CapsuleComponent ? ch->CapsuleComponent->GetScaledCapsuleHalfHeight() : 88.0;
    if (boneChoice == 0)      fallback.Z += half * 0.72;
    else if (boneChoice == 1) fallback.Z += half * 0.55;
    else if (boneChoice == 2) fallback.Z += half * 0.25;
    return fallback;
}

static double NormalizeAxisDelta(double angle)
{
    while (angle >  180.0) angle -= 360.0;
    while (angle < -180.0) angle += 360.0;
    return angle;
}

static void RunEspAimAndExploits(UCanvas* c, UWorld* world, APlayerController* pc, APlayerCharacter* me, const FVector& myLoc)
{
    double cx = c->ClipX * 0.5;
    double cy = c->ClipY * 0.5;

    if (gFovCircle) {
        DrawCircle(c, cx, cy, (double)gFovRadius + 1.5, 64, 3.0f, Accent(0.20f));
        DrawCircle(c, cx, cy, (double)gFovRadius,       64, 1.6f, Accent(0.88f));
    }

    gHasSilentTarget = false;

    auto* gs = static_cast<AReadyOrNotGameState*>(world->GameState);
    if (!gs || !gs->IsA(AReadyOrNotGameState::StaticClass())) return;

    // Calculate OPK Target Point in front of Player Camera
    bool opkActiveNow = gOpkEnabled && (!gOpkHoldKey || (GetAsyncKeyState('T') & 0x8000) != 0);
    FVector opkTargetPos = myLoc;
    if (pc && pc->PlayerCameraManager) {
        FVector camLoc = pc->PlayerCameraManager->CameraCachePrivate.POV.Location;
        FRotator camRot = pc->GetControlRotation();
        FVector fwd = UKismetMathLibrary::GetForwardVector(camRot);
        opkTargetPos.X = camLoc.X + fwd.X * ((double)gOpkDist * 100.0);
        opkTargetPos.Y = camLoc.Y + fwd.Y * ((double)gOpkDist * 100.0);
        opkTargetPos.Z = myLoc.Z + 15.0;
    }

    // Handle 1-Click Evidence Teleport Exploit
    if (gTrigPullEvidence) {
        int pulledCount = 0;
        for (int i = 0; i < gs->AllEvidenceActors.Num(); i++) {
            AEvidenceActor* ev = gs->AllEvidenceActors[i];
            if (!ev) continue;
            ev->K2_SetActorLocation(opkTargetPos, false, nullptr, true);
            pulledCount++;
        }
        gExploitStatus = L"Teleported " + std::to_wstring(pulledCount) + L" Evidence items in front of you!";
        gTrigPullEvidence = false;
    }

    // Handle 1-Click Auto-Report Objectives Exploit
    if (gTrigAutoReportAll) {
        int repCount = 0;
        for (int i = 0; i < gs->AllReportableActors.Num(); i++) {
            AReportableActor* rep = gs->AllReportableActors[i];
            if (rep && !rep->bHasBeenReported) {
                rep->bHasBeenReported = true;
                repCount++;
            }
        }
        for (int i = 0; i < gs->AllReadyOrNotCharacters.Num(); i++) {
            AReadyOrNotCharacter* ch = gs->AllReadyOrNotCharacters[i];
            if (ch && ch != me && !ch->bHasBeenReported) {
                ch->bHasBeenReported = true;
                repCount++;
            }
        }
        gExploitStatus = L"Marked " + std::to_wstring(repCount) + L" targets/objectives as Reported!";
        gTrigAutoReportAll = false;
    }

    double bestDist2D = (double)gFovRadius;
    FVector bestBoneWorld{0, 0, 0};
    bool hasBestTarget = false;
    int surrenderedCount = 0;
    int oneHpCount = 0;

    for (int i = 0; i < gs->AllReadyOrNotCharacters.Num(); i++) {
        AReadyOrNotCharacter* ch = gs->AllReadyOrNotCharacters[i];
        if (!ch || ch == me || !ch->CapsuleComponent) continue;

        bool isSuspect  = ch->IsA(ASuspectCharacter::StaticClass());
        bool isCivilian = !isSuspect && ch->IsA(ACivilianCharacter::StaticClass());
        if (!isSuspect && !isCivilian) continue;

        auto* hp = ch->CharacterHealth;
        auto st = hp ? (EPlayerHealthStatus)(uint8)hp->HealthStatus : EPlayerHealthStatus::HS_Healthy;

        bool isArrested = (st == EPlayerHealthStatus::HS_Arrested) ||
                          ch->bArrestComplete ||
                          (ch->ArrestedBy != nullptr);
        if (isArrested) continue;

        bool isDeadOrDown = (st == EPlayerHealthStatus::HS_Dead) ||
                            (st == EPlayerHealthStatus::HS_Incapacitated) ||
                            (st == EPlayerHealthStatus::HS_Downed) ||
                            (hp && hp->Resource <= 0.f) ||
                            (ch->KilledBy != nullptr) ||
                            (ch->IncapacitatedBy != nullptr);

        // World Exploit: Force Mass Surrender
        if (gTrigMassSurrender && !isDeadOrDown) {
            ch->bSurrendered = true;
            ch->bSurrenderComplete = true;
            if (ch->IsA(ACyberneticCharacter::StaticClass())) {
                auto* cyb = static_cast<ACyberneticCharacter*>(ch);
                cyb->bIsFakeSurrender = false;
            }
            surrenderedCount++;
        }

        // World Exploit: Set All Suspects Health to 1 HP
        if (gTrigOneHpAll && isSuspect && !isDeadOrDown && hp) {
            hp->Resource = 1.0f;
            oneHpCount++;
        }

        // World Exploit: Kill Aura (Auto-Neutralize all active suspects)
        if (gKillAura && isSuspect && !isDeadOrDown && hp) {
            hp->Resource = 0.0f;
            hp->HealthStatus = EPlayerHealthStatus::HS_Incapacitated;
            isDeadOrDown = true;
        }

        // Combat Exploit: OPK (Pull All Alive Suspects to Crosshair)
        if (opkActiveNow && isSuspect && !isDeadOrDown) {
            ch->K2_SetActorLocation(opkTargetPos, false, nullptr, true);
        }

        if (gAimEnabled && isSuspect && !isDeadOrDown && !ch->bSurrendered) {
            FVector boneW = GetTargetBonePos(ch, gAimBone);
            FVector boneS = c->K2_Project(boneW);
            if (boneS.Z > 0.0) {
                double d2 = std::hypot(boneS.X - cx, boneS.Y - cy);
                if (d2 <= bestDist2D) {
                    bestDist2D = d2;
                    bestBoneWorld = boneW;
                    hasBestTarget = true;
                }
            }
        }

        if (!gEsp) continue;
        if (isDeadOrDown && !gShowDead) continue;

        FLinearColor col;
        const wchar_t* label;
        if (isDeadOrDown) {
            col   = Col(0.55f, 0.55f, 0.55f);
            label = isSuspect ? L"DEAD SUSPECT" : L"DEAD CIVILIAN";
        } else if (ch->bSurrendered) {
            col   = Col(0.25f, 1.0f, 0.35f);
            label = isSuspect ? L"SURRENDERED" : L"CIV SURRENDERED";
        } else if (isSuspect) {
            col   = Col(1.0f, 0.22f, 0.28f);
            label = L"SUSPECT";
        } else {
            col   = Col(1.0f, 0.88f, 0.2f);
            label = L"CIVILIAN";
        }

        FVector loc = ch->K2_GetActorLocation();
        double half = ch->CapsuleComponent->GetScaledCapsuleHalfHeight();
        FVector top = loc; top.Z += half;
        FVector bot = loc; bot.Z -= half;

        FVector sTop = c->K2_Project(top);
        FVector sBot = c->K2_Project(bot);
        if (sTop.Z <= 0.0 || sBot.Z <= 0.0) continue;

        double h = std::fabs(sBot.Y - sTop.Y);
        if (h < 6.0) h = 6.0;
        double w = h * 0.45;
        double x = sTop.X - w / 2.0;
        DrawRoundBorder(c, x, sTop.Y, w, h, 4.0, 1.5f, col);

        std::wstring t = label;
        if (!isDeadOrDown && hp) {
            t += L" " + std::to_wstring((int)hp->Resource) + L"hp";
        }
        if (gShowDist) {
            t += L" [" + std::to_wstring(DistMeters(myLoc, loc)) + L"m]";
        }
        Text(c, t.c_str(), sTop.X, sTop.Y - 15.0, col, true);
    }

    if (gTrigMassSurrender) {
        gExploitStatus = L"Forced " + std::to_wstring(surrenderedCount) + L" suspects/civilians to Surrender!";
        gTrigMassSurrender = false;
    }
    if (gTrigOneHpAll) {
        gExploitStatus = L"Set " + std::to_wstring(oneHpCount) + L" suspects to 1 HP (1-tap)!";
        gTrigOneHpAll = false;
    }

    if (gAimEnabled && hasBestTarget && pc && pc->PlayerCameraManager) {
        if (gAimMode == 1) {
            gHasSilentTarget = true;
            gSilentBonePos   = bestBoneWorld;
        } else if (IsAimKeyActive()) {
            FVector camLoc  = pc->PlayerCameraManager->CameraCachePrivate.POV.Location;
            FRotator dstRot = UKismetMathLibrary::FindLookAtRotation(camLoc, bestBoneWorld);
            FRotator curRot = pc->GetControlRotation();

            double smooth = (double)std::max(1.0f, gSmoothness);
            double dPitch = NormalizeAxisDelta(dstRot.Pitch - curRot.Pitch);
            double dYaw   = NormalizeAxisDelta(dstRot.Yaw   - curRot.Yaw);

            FRotator nextRot = curRot;
            nextRot.Pitch += dPitch / smooth;
            nextRot.Yaw   += dYaw   / smooth;
            nextRot.Roll   = 0.0;
            pc->SetControlRotation(nextRot);
        }
    }
}

static void DrawPointMarker(UCanvas* c, const FVector& loc, const FVector& myLoc, const std::wstring& name, FLinearColor col)
{
    FVector sPos = c->K2_Project(loc);
    if (sPos.Z <= 0.0) return;

    FillCircleDot(c, sPos.X, sPos.Y, 4.5, col);

    std::wstring t = name;
    if (gShowDist) {
        t += L" [" + std::to_wstring(DistMeters(myLoc, loc)) + L"m]";
    }
    Text(c, t.c_str(), sPos.X, sPos.Y - 18.0, col, true);
}

static void DrawObjectiveEsp(UCanvas* c, UWorld* world, const FVector& myLoc)
{
    auto* gs = static_cast<AReadyOrNotGameState*>(world->GameState);
    if (!gs || !gs->IsA(AReadyOrNotGameState::StaticClass())) return;

    for (int i = 0; i < gs->AllReportableActors.Num(); i++) {
        AReportableActor* rep = gs->AllReportableActors[i];
        if (!rep || !rep->bReportableEnabled || rep->bHasBeenReported) continue;

        FVector loc = rep->K2_GetActorLocation();
        if (loc.X == 0.0 && loc.Y == 0.0 && loc.Z == 0.0) continue;

        std::wstring label = L"[OBJ] " + TextToWString(rep->ReportableName, L"Objective");
        DrawPointMarker(c, loc, myLoc, label, Accent(1.0f));
    }

    for (int i = 0; i < gs->AllEvidenceActors.Num(); i++) {
        AEvidenceActor* ev = gs->AllEvidenceActors[i];
        if (!ev) continue;

        UEvidenceComponent* ec = ev->EvidenceComponent;
        if (ec) {
            auto st = (EEvidenceActorState)(uint8)ec->EvidenceState;
            if (st == EEvidenceActorState::Collected || st == EEvidenceActorState::Extraction || ec->bEvidenceExtracted)
                continue;
        }

        FVector loc = ev->K2_GetActorLocation();
        if (loc.X == 0.0 && loc.Y == 0.0 && loc.Z == 0.0) continue;

        std::wstring label = L"[EVIDENCE] " + TextToWString(ev->EvidenceName, L"Evidence");
        DrawPointMarker(c, loc, myLoc, label, Col(1.0f, 0.55f, 0.15f));
    }

    for (int i = 0; i < gs->MissionObjectives.Num(); i++) {
        AObjective* obj = gs->MissionObjectives[i];
        if (!obj) continue;

        auto status = (EObjectiveStatus)(uint8)obj->ObjectiveStatus;
        if (status == EObjectiveStatus::Objective_Complete) continue;

        AReadyOrNotCharacter* targetChar = nullptr;
        if (obj->IsA(ANeutralizeSuspectByTag::StaticClass())) {
            targetChar = static_cast<ANeutralizeSuspectByTag*>(obj)->suspect;
        } else if (obj->IsA(ARescueCivilianByTag::StaticClass())) {
            targetChar = static_cast<ARescueCivilianByTag*>(obj)->civilian;
        }

        if (targetChar && !targetChar->bHasBeenReported) {
            FVector loc = targetChar->K2_GetActorLocation();
            loc.Z += 50.0;
            std::wstring label = L"[HVT] " + TextToWString(obj->ObjectiveName, L"Target");
            DrawPointMarker(c, loc, myLoc, label, Col(0.95f, 0.3f, 1.0f));
        }
    }
}

// ---------------- Mouse & Interaction ----------------
static bool GetCanvasCursorPos(UCanvas* c, double* outX, double* outY)
{
    HWND hwnd = GetForegroundWindow();
    if (!hwnd) return false;
    POINT pt{};
    if (!GetCursorPos(&pt)) return false;
    if (!ScreenToClient(hwnd, &pt)) return false;
    RECT rc{};
    if (!GetClientRect(hwnd, &rc) || rc.right <= 0 || rc.bottom <= 0) return false;

    *outX = (double)pt.x * ((double)c->ClipX / (double)rc.right);
    *outY = (double)pt.y * ((double)c->ClipY / (double)rc.bottom);
    return true;
}

static bool InRect(double mx, double my, double x, double y, double w, double h)
{
    return (mx >= x && mx <= x + w && my >= y && my <= y + h);
}

static void HandleMarsMouse(UCanvas* c, APlayerController* pc, bool inGame)
{
    if (!gMenu || gWaitingKey) {
        gDraggingWin = false;
        gDraggingSlider = -1;
        return;
    }

    bool cursorVisible = !inGame || (pc && pc->bShowMouseCursor);
    if (!cursorVisible) {
        gDraggingWin = false;
        gDraggingSlider = -1;
        gPrevMouseDown = false;
        return;
    }

    double mx = 0.0, my = 0.0;
    if (!GetCanvasCursorPos(c, &mx, &my)) return;
    double uiScale = std::clamp((double)gUiScale, 0.70, 1.50);
    mx /= uiScale;
    my /= uiScale;

    bool mouseDown    = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    bool mouseClicked = mouseDown && !gPrevMouseDown;
    gPrevMouseDown    = mouseDown;

    if (!mouseDown) {
        gDraggingWin    = false;
        gDraggingSlider = -1;
        return;
    }

    if (gDraggingWin) {
        double maxW = std::max(4.0, ((double)c->ClipX / uiScale) - kWinW - 4.0);
        double maxH = std::max(4.0, ((double)c->ClipY / uiScale) - kWinH - 4.0);
        gWinX = std::clamp(mx - gDragOffX, 4.0, maxW);
        gWinY = std::clamp(my - gDragOffY, 4.0, maxH);
        return;
    }

    double contentX = gWinX + kSideW + 22.0;
    double cardW    = (kWinW - kSideW - 64.0) * 0.5;
    double card1X   = contentX;
    double card2X   = contentX + cardW + 20.0;

    // Continuous Slider Dragging
    if (gDraggingSlider == 1) {
        double t = std::clamp((mx - (card1X + 160.0)) / 100.0, 0.0, 1.0);
        gSmoothness = std::round((1.0f + (float)t * 19.0f) * 2.0f) / 2.0f;
        return;
    }
    if (gDraggingSlider == 2) {
        double t = std::clamp((mx - (card2X + 150.0)) / 100.0, 0.0, 1.0);
        gFovRadius = std::round(30.0f + (float)t * 470.0f);
        return;
    }
    if (gDraggingSlider == 3) {
        double t = std::clamp((mx - (card2X + 145.0)) / 105.0, 0.0, 1.0);
        gMenuAlpha = 0.50f + (float)t * 0.48f;
        return;
    }
    if (gDraggingSlider == 4) {
        double t = std::clamp((mx - (card1X + 155.0)) / 100.0, 0.0, 1.0);
        gSpeedMult = std::round((1.0f + (float)t * 5.0f) * 10.0f) / 10.0f;
        return;
    }
    if (gDraggingSlider == 5) {
        double t = std::clamp((mx - (card1X + 155.0)) / 100.0, 0.0, 1.0);
        gNoclipSpeed = std::round(4.0f + (float)t * 31.0f);
        return;
    }
    if (gDraggingSlider == 6) {
        double t = std::clamp((mx - (card2X + 150.0)) / 100.0, 0.0, 1.0);
        gPlayerFov = std::round(75.0f + (float)t * 60.0f);
        return;
    }
    if (gDraggingSlider == 7) {
        double t = std::clamp((mx - (card1X + 155.0)) / 100.0, 0.0, 1.0);
        gFireRateMult = std::round((1.0f + (float)t * 11.0f) * 2.0f) / 2.0f;
        return;
    }
    if (gDraggingSlider == 8) {
        double t = std::clamp((mx - (card2X + 150.0)) / 100.0, 0.0, 1.0);
        gDamageMult = std::round((1.0f + (float)t * 9.0f) * 2.0f) / 2.0f;
        return;
    }
    if (gDraggingSlider == 9) {
        double t = std::clamp((mx - (card2X + 150.0)) / 100.0, 0.0, 1.0);
        gOpkDist = std::round((2.0f + (float)t * 10.0f) * 2.0f) / 2.0f;
        return;
    }
    if (gDraggingSlider == 10) {
        double t = std::clamp((mx - (card2X + 145.0)) / 105.0, 0.0, 1.0);
        gUiScale = std::round((0.70f + (float)t * 0.80f) * 20.0f) / 20.0f;
        return;
    }

    if (!mouseClicked) return;

    // 1. Top Header Bar: 10 Circular Theme Swatches (Matching MARSLoader.exe!), Close [X], or Drag Window
    if (InRect(mx, my, gWinX, gWinY, kWinW, kTopBarH)) {
        // Close [X] button
        if (InRect(mx, my, gWinX + kWinW - 42.0, gWinY + 18.0, 26.0, 26.0)) {
            gMenu = false;
            return;
        }
        // 10 Circular Theme Swatches in Top Header Bar
        double swStartX = gWinX + kWinW - 295.0;
        for (int i = 0; i < kNumThemes; i++) {
            double sx = swStartX + i * 24.0;
            if (InRect(mx, my, sx - 9.0, gWinY + 20.0, 20.0, 22.0)) {
                gThemeIdx = i;
                SaveSyncedTheme();
                return;
            }
        }
        gDraggingWin = true;
        gDragOffX = mx - gWinX;
        gDragOffY = my - gWinY;
        return;
    }

    // 2. Left Sidebar Category Tabs (6 tabs: Aim, ESP, Player, Combat, Exploits, Config)
    double tabStartY = gWinY + 124.0;
    for (int t = 0; t < 6; t++) {
        double ty = tabStartY + t * 40.0;
        if (InRect(mx, my, gWinX + 12.0, ty, kSideW - 24.0, 34.0)) {
            gTab = t;
            return;
        }
    }

    // 3. Clicks inside Two-Column Feature Cards
    double cardY = gWinY + kTopBarH + 16.0;

    if (gTab == 0) {
        // AIM & SILENT
        if (InRect(mx, my, card1X + 14.0, cardY + 50.0, cardW - 28.0, 26.0))  { gAimEnabled = !gAimEnabled; return; }
        if (InRect(mx, my, card1X + 14.0, cardY + 86.0, cardW - 28.0, 26.0))  { gAimMode = (gAimMode == 0) ? 1 : 0; return; }
        if (InRect(mx, my, card1X + 150.0, cardY + 122.0, 130.0, 26.0)) {
            gDraggingSlider = 1;
            return;
        }
        if (InRect(mx, my, card1X + 14.0, cardY + 158.0, cardW - 28.0, 26.0)) { gAimBone = (gAimBone + 1) % 4; return; }
        if (InRect(mx, my, card1X + 14.0, cardY + 194.0, cardW - 28.0, 26.0)) { gUseAimKey = !gUseAimKey; return; }
        if (InRect(mx, my, card1X + 14.0, cardY + 230.0, cardW - 28.0, 26.0)) { gWaitingKey = true; return; }

        if (InRect(mx, my, card2X + 14.0, cardY + 50.0, cardW - 28.0, 26.0))  { gFovCircle = !gFovCircle; return; }
        if (InRect(mx, my, card2X + 140.0, cardY + 86.0, 130.0, 26.0)) {
            gDraggingSlider = 2;
            return;
        }
    } else if (gTab == 1) {
        // ESP & WORLD
        if (InRect(mx, my, card1X + 14.0, cardY + 50.0, cardW - 28.0, 26.0))  { gEsp = !gEsp; return; }
        if (InRect(mx, my, card1X + 14.0, cardY + 86.0, cardW - 28.0, 26.0))  { gShowDist = !gShowDist; return; }
        if (InRect(mx, my, card1X + 14.0, cardY + 122.0, cardW - 28.0, 26.0)) { gShowDead = !gShowDead; return; }
        if (InRect(mx, my, card2X + 14.0, cardY + 50.0, cardW - 28.0, 26.0))  { gObjEsp = !gObjEsp; return; }
    } else if (gTab == 2) {
        // PLAYER & MOVEMENT (Argus-Style Card 1: Movement, Card 2: Immunities & Camera)
        if (InRect(mx, my, card1X + 14.0, cardY + 50.0, cardW - 28.0, 26.0))  { gSpeedHack = !gSpeedHack; return; }
        if (InRect(mx, my, card1X + 145.0, cardY + 84.0, 130.0, 26.0))        { gDraggingSlider = 4; return; }
        if (InRect(mx, my, card1X + 14.0, cardY + 122.0, cardW - 28.0, 26.0)) { gNoclip = !gNoclip; return; }
        if (InRect(mx, my, card1X + 145.0, cardY + 156.0, 130.0, 26.0))       { gDraggingSlider = 5; return; }

        if (InRect(mx, my, card2X + 14.0, cardY + 50.0, cardW - 28.0, 26.0))  { gNoStunGas = !gNoStunGas; return; }
        if (InRect(mx, my, card2X + 14.0, cardY + 86.0, cardW - 28.0, 26.0))  { gNoLowReady = !gNoLowReady; return; }
        if (InRect(mx, my, card2X + 14.0, cardY + 122.0, cardW - 28.0, 26.0)) { gCustomFov = !gCustomFov; return; }
        if (InRect(mx, my, card2X + 140.0, cardY + 156.0, 130.0, 26.0))       { gDraggingSlider = 6; return; }
        if (InRect(mx, my, card2X + 14.0, cardY + 194.0, cardW - 28.0, 26.0)) { gThirdPerson = !gThirdPerson; return; }
    } else if (gTab == 3) {
        // COMBAT & WEAPONS (Argus-Style Card 1: Core Combat, Card 2: Damage & OPK)
        if (InRect(mx, my, card1X + 14.0, cardY + 50.0, cardW - 28.0, 26.0))  { gGodMode = !gGodMode; return; }
        if (InRect(mx, my, card1X + 14.0, cardY + 86.0, cardW - 28.0, 26.0))  { gInfClip = !gInfClip; return; }
        if (InRect(mx, my, card1X + 14.0, cardY + 122.0, cardW - 28.0, 26.0)) { gNoRecoilSpread = !gNoRecoilSpread; return; }
        if (InRect(mx, my, card1X + 14.0, cardY + 158.0, cardW - 28.0, 26.0)) { gFastReloadAds = !gFastReloadAds; return; }
        if (InRect(mx, my, card1X + 14.0, cardY + 194.0, cardW - 28.0, 26.0)) { gRapidFire = !gRapidFire; return; }
        if (InRect(mx, my, card1X + 145.0, cardY + 228.0, 130.0, 26.0))       { gDraggingSlider = 7; return; }

        if (InRect(mx, my, card2X + 14.0, cardY + 50.0, cardW - 28.0, 26.0))  { gDamageBoost = !gDamageBoost; return; }
        if (InRect(mx, my, card2X + 140.0, cardY + 84.0, 130.0, 26.0))        { gDraggingSlider = 8; return; }
        if (InRect(mx, my, card2X + 14.0, cardY + 124.0, cardW - 28.0, 26.0)) { gOpkEnabled = !gOpkEnabled; return; }
        if (InRect(mx, my, card2X + 14.0, cardY + 158.0, cardW - 28.0, 26.0)) { gOpkHoldKey = !gOpkHoldKey; return; }
        if (InRect(mx, my, card2X + 140.0, cardY + 192.0, 130.0, 26.0))       { gDraggingSlider = 9; return; }
    } else if (gTab == 4) {
        // WORLD & AI EXPLOITS
        if (InRect(mx, my, card1X + 18.0, cardY + 56.0, cardW - 58.0, 36.0))  { gTrigMassSurrender = true; return; }
        if (InRect(mx, my, card1X + 18.0, cardY + 104.0, cardW - 58.0, 36.0)) { gTrigOneHpAll = true; return; }
        if (InRect(mx, my, card1X + 14.0, cardY + 156.0, cardW - 28.0, 26.0)) { gKillAura = !gKillAura; return; }

        if (InRect(mx, my, card2X + 18.0, cardY + 56.0, cardW - 58.0, 36.0))  { gTrigPullEvidence = true; return; }
        if (InRect(mx, my, card2X + 18.0, cardY + 104.0, cardW - 58.0, 36.0)) { gTrigAutoReportAll = true; return; }
    } else if (gTab == 5) {
        // CONFIGS & INTERFACE (In-Game Only Config Selector!)
        for (int s = 0; s < 5; s++) {
            double sy = cardY + 52.0 + s * 40.0;
            if (InRect(mx, my, card1X + 14.0, sy, cardW - 28.0, 32.0)) {
                gSelectedCfgSlot = s;
                return;
            }
        }
        // Save & Load & Auto-Load on Startup buttons in Card 2
        if (InRect(mx, my, card2X + 18.0, cardY + 54.0, cardW - 36.0, 34.0)) {
            SaveConfigSlot(gSelectedCfgSlot);
            return;
        }
        if (InRect(mx, my, card2X + 18.0, cardY + 98.0, cardW - 36.0, 34.0)) {
            LoadConfigSlot(gSelectedCfgSlot);
            return;
        }
        if (InRect(mx, my, card2X + 14.0, cardY + 148.0, cardW - 28.0, 26.0)) {
            gStartupCfgSlot = (gStartupCfgSlot == gSelectedCfgSlot) ? -1 : gSelectedCfgSlot;
            SaveStartupConfigPreference();
            gCfgStatus = (gStartupCfgSlot >= 0)
                ? (L"Auto-Load on Startup enabled for Slot " + std::to_wstring(gStartupCfgSlot + 1))
                : L"Auto-Load on Startup disabled";
            return;
        }
        // Glass Opacity Slider
        if (InRect(mx, my, card2X + 135.0, cardY + 215.0, 140.0, 26.0)) {
            gDraggingSlider = 3;
            return;
        }
        // Menu Scale Slider
        if (InRect(mx, my, card2X + 135.0, cardY + 250.0, 140.0, 26.0)) {
            gDraggingSlider = 10;
            return;
        }
    }
}

static void DrawCardContainer(UCanvas* c, double x, double y, double w, double h, const wchar_t* title)
{
    DrawGlassBox(c, x, y, w, h, 18.0, Col(0.063f, 0.059f, 0.102f, gMenuAlpha * 0.65f), Col(1.f, 1.f, 1.f, 0.07f));
    FillCircleDot(c, x + 20.0, y + 21.0, 4.5, Accent(1.0f));
    Text(c, title, x + 32.0, y + 12.0, Col(0.96f, 0.97f, 1.0f), false, 1.04);
    FillRect(c, x + 16.0, y + 38.0, w - 32.0, 1.0, Col(1.f, 1.f, 1.f, 0.06f));
}

static std::wstring gActiveTooltip;
static double gTooltipX = 0.0, gTooltipY = 0.0;

static void DrawHelpBadge(UCanvas*, double, double, double, double, const wchar_t*)
{
}

static void DrawTooltipOverlay(UCanvas*)
{
}

static void DrawMarsDashboard(UCanvas* c, bool offline, bool inGame)
{
    InitStars();
    gActiveTooltip.clear();
    double uiScale = std::clamp((double)gUiScale, 0.70, 1.50);
    double maxW = std::max(4.0, ((double)c->ClipX / uiScale) - kWinW - 4.0);
    double maxH = std::max(4.0, ((double)c->ClipY / uiScale) - kWinH - 4.0);
    gWinX = std::clamp(gWinX, 4.0, maxW);
    gWinY = std::clamp(gWinY, 4.0, maxH);
    gMenuDrawScale = uiScale;
    double mx = 0.0, my = 0.0;
    GetCanvasCursorPos(c, &mx, &my);
    mx /= uiScale;
    my /= uiScale;

    // Option A: Obsidian Frosted Glass Backdrop (Zero Jagged Edges!)
    FillRoundRect(c, gWinX - 5.0, gWinY - 5.0, kWinW + 10.0, kWinH + 10.0, 26.0, Accent(0.07f));
    DrawGlassBox(c, gWinX, gWinY, kWinW, kWinH, 22.0, Col(0.027f, 0.027f, 0.051f, gMenuAlpha), Col(1.f, 1.f, 1.f, 0.09f));

    // Left Sidebar (Deep Translucent Obsidian)
    FillRoundRect(c, gWinX, gWinY, kSideW, kWinH, 22.0, Col(0.016f, 0.016f, 0.035f, std::min(0.95f, gMenuAlpha + 0.06f)));
    FillRect(c, gWinX + kSideW, gWinY + 14.0, 1.0, kWinH - 28.0, Col(1.f, 1.f, 1.f, 0.06f));

    // Ambient Floating Starfield Particles in Main Area
    for (int i = 0; i < 32; i++) {
        gStars[i].rx += gStars[i].vx;
        gStars[i].ry += gStars[i].vy;
        if (gStars[i].rx < kSideW + 10.0) gStars[i].rx = kWinW - 12.0;
        if (gStars[i].rx > kWinW - 10.0)  gStars[i].rx = kSideW + 12.0;
        if (gStars[i].ry < kTopBarH + 8.0) gStars[i].ry = kWinH - 12.0;
        if (gStars[i].ry > kWinH - 10.0)   gStars[i].ry = kTopBarH + 10.0;
        FillRect(c, gWinX + gStars[i].rx, gWinY + gStars[i].ry, 2.2, 2.2, Accent(gStars[i].alpha * gMenuAlpha));
    }

    // Sidebar Brand Emblem (B1 Imperial Corona synced with MARSLoader.exe)
    double logoCX = gWinX + kSideW * 0.5;
    DrawMarsB1Logo(c, logoCX, gWinY + 35.0, 46.0);
    Text(c, L"M A R S", logoCX, gWinY + 64.0, Col(1.f, 1.f, 1.f), true, 1.15);
    Text(c, L"READY OR NOT EDITION", logoCX, gWinY + 84.0, Col(0.50f, 0.56f, 0.70f), true, 0.85);
    FillRect(c, gWinX + 18.0, gWinY + 110.0, kSideW - 36.0, 1.0, Col(0.12f, 0.15f, 0.24f, gMenuAlpha));

    // Sidebar 6 Category Buttons (Matching Argus Screenshot)
    const wchar_t* kTabNames[6] = {
        L"Aim",
        L"ESP",
        L"Player",
        L"Combat",
        L"Exploits",
        L"Config"
    };
    double tabStartY = gWinY + 124.0;
    for (int t = 0; t < 6; t++) {
        double ty = tabStartY + t * 40.0;
        bool active = (gTab == t);
        if (active) {
            FillRoundRect(c, gWinX + 12.0, ty, kSideW - 24.0, 34.0, 12.0, Accent(0.16f));
            FillRoundRect(c, gWinX + 12.0, ty + 7.0, 3.5, 20.0, 1.75, Accent(1.0f));
            FillCircleDot(c, gWinX + 26.0, ty + 17.0, 3.5, Accent(1.0f));
            Text(c, kTabNames[t], gWinX + 38.0, ty + 8.0, Col(1.f, 1.f, 1.f), false, 1.0);
        } else {
            FillCircleDot(c, gWinX + 26.0, ty + 17.0, 2.5, Col(0.40f, 0.38f, 0.56f));
            Text(c, kTabNames[t], gWinX + 38.0, ty + 8.0, Col(0.60f, 0.62f, 0.76f), false, 1.0);
        }
    }

    // Sidebar Bottom Status Footer (Argus-style "Attached • Ready")
    FillRect(c, gWinX + 18.0, gWinY + kWinH - 44.0, kSideW - 36.0, 1.0, Col(0.12f, 0.15f, 0.24f, gMenuAlpha));
    FLinearColor dotCol = (!offline) ? Col(1.f, 0.3f, 0.3f) : Col(0.1f, 0.92f, 0.55f);
    FillCircleDot(c, gWinX + 24.0, gWinY + kWinH - 22.0, 4.0, dotCol);
    const wchar_t* stTxt = (!offline) ? L"Online Blocked" : L"Attached · [INS] Menu";
    Text(c, stTxt, gWinX + 36.0, gWinY + kWinH - 30.0, Col(0.68f, 0.74f, 0.86f), false, 0.90);

    // Top Header Bar (With 10 Circular Theme Swatches identical to MARSLoader.exe & R.E.P.O.!)
    double contentX = gWinX + kSideW + 22.0;
    const wchar_t* kHeaderTitles[6] = {
        L"MARS  ·  Aim",
        L"MARS  ·  ESP",
        L"MARS  ·  Player",
        L"MARS  ·  Combat",
        L"MARS  ·  Exploits",
        L"MARS  ·  Config"
    };
    Text(c, kHeaderTitles[gTab], contentX, gWinY + 13.0, Col(1.f, 1.f, 1.f), false, 1.15);
    Text(c, L"Option A · Obsidian Frosted Glass", contentX, gWinY + 34.0, Col(0.54f, 0.60f, 0.74f), false, 0.88);

    // Draw 10 Circular Theme Swatches in Top-Right Header Bar (Identical to MARSLoader.exe!)
    double swStartX = gWinX + kWinW - 295.0;
    for (int i = 0; i < kNumThemes; i++) {
        double sx = swStartX + i * 24.0;
        double sy = gWinY + 31.0;
        FLinearColor swCol = (i == 9) ? Accent(1.0f) : Col(kThemes[i].r, kThemes[i].g, kThemes[i].b, 1.0f);
        if (i == gThemeIdx) {
            FillCircleDot(c, sx, sy, 9.5, Col(1.f, 1.f, 1.f, 0.95f));
            FillCircleDot(c, sx, sy, 7.8, Col(0.02f, 0.02f, 0.04f, 1.0f));
        }
        FillCircleDot(c, sx, sy, 6.5, swCol);
    }

    DrawPillButton(c, gWinX + kWinW - 42.0, gWinY + 18.0, 26.0, 26.0, L"X", false);
    FillRect(c, contentX, gWinY + kTopBarH, kWinW - kSideW - 44.0, 1.0, Col(0.12f, 0.15f, 0.24f, gMenuAlpha));

    // Two-Column Cards Area
    double cardW  = (kWinW - kSideW - 64.0) * 0.5;
    double card1X = contentX;
    double card2X = contentX + cardW + 20.0;
    double cardY  = gWinY + kTopBarH + 16.0;
    double cardH  = kWinH - kTopBarH - 32.0;

    if (gTab == 0) {
        // ==================== TAB 0: AIM ====================
        DrawCardContainer(c, card1X, cardY, cardW, cardH, L"Camera Aimbot & Silent Aim");
        DrawCardContainer(c, card2X, cardY, cardW, cardH, L"FOV Circle & Target Info");

        Text(c, L"Enable Aim System (F7)", card1X + 16.0, cardY + 52.0, Col(0.90f, 0.93f, 0.98f));
        DrawHelpBadge(c, card1X + cardW - 60.0, cardY + 60.0, mx, my, L"Master toggle for Camera Aimbot or Silent Aim.");
        DrawPillSwitch(c, card1X + cardW - 46.0, cardY + 52.0, gAimEnabled);

        DrawTreeConnector(c, card1X + 20.0, cardY + 88.0);
        Text(c, L"Aim Mode", card1X + 36.0, cardY + 88.0, Col(0.75f, 0.80f, 0.90f));
        DrawHelpBadge(c, card1X + cardW - 140.0, cardY + 96.0, mx, my, L"Camera moves view; Silent curves bullets without moving camera.");
        DrawPillButton(c, card1X + cardW - 126.0, cardY + 85.0, 112.0, 22.0, (gAimMode == 0) ? L"Camera Aimbot" : L"Silent Aim", gAimMode == 1);

        DrawTreeConnector(c, card1X + 20.0, cardY + 124.0);
        Text(c, L"Smoothness", card1X + 36.0, cardY + 124.0, Col(0.75f, 0.80f, 0.90f));
        DrawHelpBadge(c, card1X + 144.0, cardY + 132.0, mx, my, L"Lower = snappier lock; Higher = smoother human-like aim.");
        wchar_t smBuf[32];
        swprintf_s(smBuf, L"%.1fx", gSmoothness);
        DrawPillSlider(c, card1X + 160.0, cardY + 125.0, 100.0, gSmoothness, 1.0f, 20.0f, smBuf);

        DrawTreeConnector(c, card1X + 20.0, cardY + 160.0);
        Text(c, L"Target Bone", card1X + 36.0, cardY + 160.0, Col(0.75f, 0.80f, 0.90f));
        DrawHelpBadge(c, card1X + cardW - 130.0, cardY + 168.0, mx, my, L"Choose which body part (Head, Neck, Chest, Pelvis) to target.");
        DrawPillButton(c, card1X + cardW - 116.0, cardY + 157.0, 102.0, 22.0, BoneName(gAimBone), false);

        DrawTreeConnector(c, card1X + 20.0, cardY + 196.0);
        Text(c, L"Require Aim Key", card1X + 36.0, cardY + 196.0, Col(0.75f, 0.80f, 0.90f));
        DrawHelpBadge(c, card1X + cardW - 60.0, cardY + 204.0, mx, my, L"Only aim when holding the selected Aim Keybind.");
        DrawPillSwitch(c, card1X + cardW - 46.0, cardY + 196.0, gUseAimKey);

        DrawTreeConnector(c, card1X + 20.0, cardY + 232.0);
        Text(c, L"Aim Keybind", card1X + 36.0, cardY + 232.0, Col(0.75f, 0.80f, 0.90f));
        DrawHelpBadge(c, card1X + cardW - 140.0, cardY + 240.0, mx, my, L"Click then press any mouse button or key to bind Aimbot.");
        DrawPillButton(c, card1X + cardW - 126.0, cardY + 229.0, 112.0, 22.0, gWaitingKey ? L"Press key..." : KeyName(gAimKey), gWaitingKey);

        // Card 2
        Text(c, L"Draw FOV Circle (F8)", card2X + 16.0, cardY + 52.0, Col(0.90f, 0.93f, 0.98f));
        DrawHelpBadge(c, card2X + cardW - 60.0, cardY + 60.0, mx, my, L"Draws a targeting ring around your crosshair.");
        DrawPillSwitch(c, card2X + cardW - 46.0, cardY + 52.0, gFovCircle);

        DrawTreeConnector(c, card2X + 20.0, cardY + 88.0);
        Text(c, L"FOV Radius", card2X + 36.0, cardY + 88.0, Col(0.75f, 0.80f, 0.90f));
        DrawHelpBadge(c, card2X + 135.0, cardY + 96.0, mx, my, L"Maximum pixel radius from crosshair to acquire targets.");
        std::wstring fovTxt = std::to_wstring((int)gFovRadius) + L"px";
        DrawPillSlider(c, card2X + 150.0, cardY + 89.0, 100.0, gFovRadius, 30.0f, 500.0f, fovTxt);

        FillRoundRect(c, card2X + 14.0, cardY + 145.0, cardW - 28.0, 92.0, 12.0, Col(0.022f, 0.018f, 0.042f, gMenuAlpha * 0.80f));
        DrawRoundBorder(c, card2X + 14.0, cardY + 145.0, cardW - 28.0, 92.0, 12.0, 1.0f, Col(0.32f, 0.30f, 0.52f, gMenuAlpha * 0.22f));
        Text(c, L"Silent Aim Bullet Redirection:", card2X + 24.0, cardY + 155.0, Accent(1.0f), false, 0.95);
        Text(c, L"Hooks ABaseMagazineWeapon::OnFire to curve", card2X + 24.0, cardY + 178.0, Col(0.65f, 0.72f, 0.84f), false, 0.88);
        Text(c, L"bullets directly into the selected bone.", card2X + 24.0, cardY + 198.0, Col(0.65f, 0.72f, 0.84f), false, 0.88);

    } else if (gTab == 1) {
        // ==================== TAB 1: ESP ====================
        DrawCardContainer(c, card1X, cardY, cardW, cardH, L"Character ESP");
        DrawCardContainer(c, card2X, cardY, cardW, cardH, L"World & Mission Objectives");

        Text(c, L"Suspect & Civilian Box ESP (F1)", card1X + 16.0, cardY + 52.0, Col(0.90f, 0.93f, 0.98f));
        DrawHelpBadge(c, card1X + cardW - 60.0, cardY + 60.0, mx, my, L"Shows 2D boxes, health bars, and roles through walls.");
        DrawPillSwitch(c, card1X + cardW - 46.0, cardY + 52.0, gEsp);

        DrawTreeConnector(c, card1X + 20.0, cardY + 88.0);
        Text(c, L"Show Distance in Meters (F3)", card1X + 36.0, cardY + 88.0, Col(0.75f, 0.80f, 0.90f));
        DrawHelpBadge(c, card1X + cardW - 60.0, cardY + 96.0, mx, my, L"Displays exact distance in meters under each ESP box.");
        DrawPillSwitch(c, card1X + cardW - 46.0, cardY + 88.0, gShowDist);

        DrawTreeConnector(c, card1X + 20.0, cardY + 124.0);
        Text(c, L"Show Dead / Downed Bodies (F2)", card1X + 36.0, cardY + 124.0, Col(0.75f, 0.80f, 0.90f));
        DrawHelpBadge(c, card1X + cardW - 60.0, cardY + 132.0, mx, my, L"Also highlights neutralized/arrested bodies for bagging.");
        DrawPillSwitch(c, card1X + cardW - 46.0, cardY + 124.0, gShowDead);

        Text(c, L"Objectives & Evidence ESP (F4)", card2X + 16.0, cardY + 52.0, Col(0.90f, 0.93f, 0.98f));
        DrawHelpBadge(c, card2X + cardW - 60.0, cardY + 60.0, mx, my, L"Marks uncollected evidence weapons and mission objectives.");
        DrawPillSwitch(c, card2X + cardW - 46.0, cardY + 52.0, gObjEsp);

    } else if (gTab == 2) {
        // ==================== TAB 2: PLAYER (Movement & Camera) ====================
        DrawCardContainer(c, card1X, cardY, cardW, cardH, L"Movement");
        DrawCardContainer(c, card2X, cardY, cardW, cardH, L"Immunities & Camera");

        Text(c, L"Speed hack", card1X + 16.0, cardY + 52.0, Col(0.90f, 0.93f, 0.98f));
        DrawHelpBadge(c, card1X + cardW - 60.0, cardY + 60.0, mx, my, L"Multiplies your walk, sprint, and crouch movement speed.");
        DrawPillSwitch(c, card1X + cardW - 46.0, cardY + 52.0, gSpeedHack);

        DrawTreeConnector(c, card1X + 20.0, cardY + 86.0);
        Text(c, L"Speed multiplier", card1X + 36.0, cardY + 86.0, Col(0.75f, 0.80f, 0.90f));
        DrawHelpBadge(c, card1X + 140.0, cardY + 94.0, mx, my, L"Controls how fast you move (1.0x normal up to 6.0x).");
        wchar_t spdBuf[32];
        swprintf_s(spdBuf, L"%.1fx", gSpeedMult);
        DrawPillSlider(c, card1X + 155.0, cardY + 87.0, 100.0, gSpeedMult, 1.0f, 6.0f, spdBuf);

        Text(c, L"Noclip / Ghost Fly [Key: V]", card1X + 16.0, cardY + 124.0, Col(0.90f, 0.93f, 0.98f));
        DrawHelpBadge(c, card1X + cardW - 60.0, cardY + 132.0, mx, my, L"Fly freely through walls with WASD + Space/Ctrl.");
        DrawPillSwitch(c, card1X + cardW - 46.0, cardY + 124.0, gNoclip);

        DrawTreeConnector(c, card1X + 20.0, cardY + 158.0);
        Text(c, L"Noclip speed", card1X + 36.0, cardY + 158.0, Col(0.75f, 0.80f, 0.90f));
        DrawHelpBadge(c, card1X + 140.0, cardY + 166.0, mx, my, L"Adjusts your flying speed in meters per second.");
        wchar_t ncBuf[32];
        swprintf_s(ncBuf, L"%d m/s", (int)gNoclipSpeed);
        DrawPillSlider(c, card1X + 155.0, cardY + 159.0, 100.0, gNoclipSpeed, 4.0f, 35.0f, ncBuf);

        // Card 2: Immunities & Camera
        Text(c, L"Anti-Flashbang / Stun / Gas", card2X + 16.0, cardY + 52.0, Col(0.90f, 0.93f, 0.98f));
        DrawHelpBadge(c, card2X + cardW - 60.0, cardY + 60.0, mx, my, L"Immunity to flashbangs, stingers, CS gas, and suppression.");
        DrawPillSwitch(c, card2X + cardW - 46.0, cardY + 52.0, gNoStunGas);

        Text(c, L"Never Raise Gun Near Walls", card2X + 16.0, cardY + 88.0, Col(0.90f, 0.93f, 0.98f));
        DrawHelpBadge(c, card2X + cardW - 60.0, cardY + 96.0, mx, my, L"Disables automatic low-ready so you can shoot point-blank.");
        DrawPillSwitch(c, card2X + cardW - 46.0, cardY + 88.0, gNoLowReady);

        Text(c, L"Custom Field of View (FOV)", card2X + 16.0, cardY + 124.0, Col(0.90f, 0.93f, 0.98f));
        DrawHelpBadge(c, card2X + cardW - 60.0, cardY + 132.0, mx, my, L"Overrides your camera FOV for wider peripheral vision.");
        DrawPillSwitch(c, card2X + cardW - 46.0, cardY + 124.0, gCustomFov);

        DrawTreeConnector(c, card2X + 20.0, cardY + 158.0);
        Text(c, L"Camera FOV", card2X + 36.0, cardY + 158.0, Col(0.75f, 0.80f, 0.90f));
        DrawHelpBadge(c, card2X + 135.0, cardY + 166.0, mx, my, L"Camera angle in degrees (75 default up to 135 wide).");
        std::wstring pfovTxt = std::to_wstring((int)gPlayerFov) + L" deg";
        DrawPillSlider(c, card2X + 150.0, cardY + 159.0, 100.0, gPlayerFov, 75.0f, 135.0f, pfovTxt);

        Text(c, L"Third-Person View Mode", card2X + 16.0, cardY + 196.0, Col(0.90f, 0.93f, 0.98f));
        DrawHelpBadge(c, card2X + cardW - 60.0, cardY + 204.0, mx, my, L"Switches camera to third-person over-the-shoulder view.");
        DrawPillSwitch(c, card2X + cardW - 46.0, cardY + 196.0, gThirdPerson);

    } else if (gTab == 3) {
        // ==================== TAB 3: COMBAT ====================
        DrawCardContainer(c, card1X, cardY, cardW, cardH, L"Combat & Weapon Modifiers");
        DrawCardContainer(c, card2X, cardY, cardW, cardH, L"Damage Multiplier & OPK");

        Text(c, L"God mode (F5)", card1X + 16.0, cardY + 52.0, Col(0.90f, 0.93f, 0.98f));
        DrawHelpBadge(c, card1X + cardW - 60.0, cardY + 60.0, mx, my, L"Keeps all limbs and health at 100% — you cannot die.");
        DrawPillSwitch(c, card1X + cardW - 46.0, cardY + 52.0, gGodMode);

        Text(c, L"Infinite ammo (all slots) (F6)", card1X + 16.0, cardY + 88.0, Col(0.90f, 0.93f, 0.98f));
        DrawHelpBadge(c, card1X + cardW - 60.0, cardY + 96.0, mx, my, L"Refills all magazines automatically — never run out of ammo.");
        DrawPillSwitch(c, card1X + cardW - 46.0, cardY + 88.0, gInfClip);

        Text(c, L"No recoil & no spread (Laser)", card1X + 16.0, cardY + 124.0, Col(0.90f, 0.93f, 0.98f));
        DrawHelpBadge(c, card1X + cardW - 60.0, cardY + 132.0, mx, my, L"Eliminates weapon kick, camera recoil, and bullet spread.");
        DrawPillSwitch(c, card1X + cardW - 46.0, cardY + 124.0, gNoRecoilSpread);

        Text(c, L"Instant reload & instant ADS", card1X + 16.0, cardY + 160.0, Col(0.90f, 0.93f, 0.98f));
        DrawHelpBadge(c, card1X + cardW - 60.0, cardY + 168.0, mx, my, L"Maxes reload speed and snaps sights up instantly.");
        DrawPillSwitch(c, card1X + cardW - 46.0, cardY + 160.0, gFastReloadAds);

        Text(c, L"Rapid fire & force full-auto", card1X + 16.0, cardY + 196.0, Col(0.90f, 0.93f, 0.98f));
        DrawHelpBadge(c, card1X + cardW - 60.0, cardY + 204.0, mx, my, L"Turns semi-auto guns full-auto and boosts fire rate.");
        DrawPillSwitch(c, card1X + cardW - 46.0, cardY + 196.0, gRapidFire);

        DrawTreeConnector(c, card1X + 20.0, cardY + 230.0);
        Text(c, L"Fire rate", card1X + 36.0, cardY + 230.0, Col(0.75f, 0.80f, 0.90f));
        DrawHelpBadge(c, card1X + 140.0, cardY + 238.0, mx, my, L"Fire rate multiplier (1.0x normal up to 12.0x ultra-fast).");
        wchar_t frBuf[32];
        swprintf_s(frBuf, L"%.1fx", gFireRateMult);
        DrawPillSlider(c, card1X + 155.0, cardY + 231.0, 100.0, gFireRateMult, 1.0f, 12.0f, frBuf);

        // Card 2: Damage Multiplier & OPK (Pull Enemies to Crosshair)
        Text(c, L"Damage multiplier (Armor Piercing)", card2X + 16.0, cardY + 52.0, Col(0.90f, 0.93f, 0.98f));
        DrawHelpBadge(c, card2X + cardW - 60.0, cardY + 60.0, mx, my, L"Multiplies bullet damage and penetration through walls/armor.");
        DrawPillSwitch(c, card2X + cardW - 46.0, cardY + 52.0, gDamageBoost);

        DrawTreeConnector(c, card2X + 20.0, cardY + 86.0);
        Text(c, L"Multiplier", card2X + 36.0, cardY + 86.0, Col(0.75f, 0.80f, 0.90f));
        DrawHelpBadge(c, card2X + 135.0, cardY + 94.0, mx, my, L"Scales weapon damage up to 10.0x for instant takedowns.");
        wchar_t dmBuf[32];
        swprintf_s(dmBuf, L"%.1fx", gDamageMult);
        DrawPillSlider(c, card2X + 150.0, cardY + 87.0, 100.0, gDamageMult, 1.0f, 10.0f, dmBuf);

        Text(c, L"OPK (pull enemies to crosshair)", card2X + 16.0, cardY + 126.0, Col(0.90f, 0.93f, 0.98f));
        DrawHelpBadge(c, card2X + cardW - 60.0, cardY + 134.0, mx, my, L"Teleports all alive suspects directly in front of your aim.");
        DrawPillSwitch(c, card2X + cardW - 46.0, cardY + 126.0, gOpkEnabled);

        DrawTreeConnector(c, card2X + 20.0, cardY + 160.0);
        Text(c, L"OPK activation", card2X + 36.0, cardY + 160.0, Col(0.75f, 0.80f, 0.90f));
        DrawHelpBadge(c, card2X + cardW - 130.0, cardY + 168.0, mx, my, L"Toggle between holding [T] or keeping OPK always active.");
        DrawPillButton(c, card2X + cardW - 116.0, cardY + 157.0, 102.0, 22.0, gOpkHoldKey ? L"Hold [T]" : L"Always On", gOpkEnabled);

        DrawTreeConnector(c, card2X + 20.0, cardY + 194.0);
        Text(c, L"OPK distance", card2X + 36.0, cardY + 194.0, Col(0.75f, 0.80f, 0.90f));
        DrawHelpBadge(c, card2X + 135.0, cardY + 202.0, mx, my, L"How many meters in front of you enemies are pulled.");
        wchar_t opkBuf[32];
        swprintf_s(opkBuf, L"%.1f m", gOpkDist);
        DrawPillSlider(c, card2X + 150.0, cardY + 195.0, 100.0, gOpkDist, 2.0f, 12.0f, opkBuf);

    } else if (gTab == 4) {
        // ==================== TAB 4: WORLD & AI EXPLOITS ====================
        DrawCardContainer(c, card1X, cardY, cardW, cardH, L"Enemy & AI Manipulation");
        DrawCardContainer(c, card2X, cardY, cardW, cardH, L"Mission & Evidence Exploits");

        DrawPillButton(c, card1X + 18.0, cardY + 56.0,  cardW - 58.0, 36.0, L"FORCE MASS SURRENDER ALL", true);
        DrawHelpBadge(c, card1X + cardW - 24.0, cardY + 74.0, mx, my, L"Makes every suspect and civilian drop weapons and surrender.");
        DrawPillButton(c, card1X + 18.0, cardY + 104.0, cardW - 58.0, 36.0, L"SET ALL SUSPECTS HEALTH TO 1 HP", false);
        DrawHelpBadge(c, card1X + cardW - 24.0, cardY + 122.0, mx, my, L"Drops every suspect's health to 1 HP for easy 1-tap kills.");

        Text(c, L"Kill Aura (Auto-Neutralize All)", card1X + 16.0, cardY + 158.0, Col(0.90f, 0.93f, 0.98f));
        DrawHelpBadge(c, card1X + cardW - 60.0, cardY + 166.0, mx, my, L"Continuously neutralizes all active suspects automatically.");
        DrawPillSwitch(c, card1X + cardW - 46.0, cardY + 158.0, gKillAura);

        DrawPillButton(c, card2X + 18.0, cardY + 56.0,  cardW - 58.0, 36.0, L"TELEPORT ALL EVIDENCE TO ME", true);
        DrawHelpBadge(c, card2X + cardW - 24.0, cardY + 74.0, mx, my, L"Brings all uncollected evidence items right to your feet.");
        DrawPillButton(c, card2X + 18.0, cardY + 104.0, cardW - 58.0, 36.0, L"AUTO-REPORT ALL OBJECTIVES", false);
        DrawHelpBadge(c, card2X + cardW - 24.0, cardY + 122.0, mx, my, L"Marks pending map objectives as completed.");

        FillRoundRect(c, card2X + 14.0, cardY + 156.0, cardW - 28.0, 70.0, 12.0, Col(0.022f, 0.018f, 0.042f, gMenuAlpha * 0.80f));
        DrawRoundBorder(c, card2X + 14.0, cardY + 156.0, cardW - 28.0, 70.0, 12.0, 1.0f, Col(0.32f, 0.30f, 0.52f, gMenuAlpha * 0.22f));
        Text(c, L"Exploit Status:", card2X + 24.0, cardY + 166.0, Accent(1.0f), false, 0.92);
        Text(c, gExploitStatus.c_str(), card2X + 24.0, cardY + 190.0, Col(0.84f, 0.88f, 0.96f), false, 0.88);

    } else if (gTab == 5) {
        // ==================== TAB 5: CONFIG & INTERFACE ====================
        DrawCardContainer(c, card1X, cardY, cardW, cardH, L"Select Config Profile (In-Game)");
        DrawCardContainer(c, card2X, cardY, cardW, cardH, L"Profile Actions & Glass Opacity");

        for (int s = 0; s < 5; s++) {
            double sy = cardY + 52.0 + s * 40.0;
            bool sel = (gSelectedCfgSlot == s);
            bool exists = ConfigSlotExists(s);
            FillRoundRect(c, card1X + 14.0, sy, cardW - 28.0, 32.0, 11.0, sel ? Accent(0.18f) : Col(0.040f, 0.035f, 0.075f, gMenuAlpha * 0.78f));
            DrawRoundBorder(c, card1X + 14.0, sy, cardW - 28.0, 32.0, 11.0, 1.0f, sel ? Accent(0.75f) : Col(0.32f, 0.30f, 0.52f, gMenuAlpha * 0.22f));
            Text(c, kConfigSlotNames[s], card1X + 24.0, sy + 7.0, sel ? Col(1.f, 1.f, 1.f) : Col(0.80f, 0.83f, 0.92f), false, 0.90);
            Text(c, exists ? L"[SAVED]" : L"[EMPTY]", card1X + cardW - 80.0, sy + 7.0, exists ? Col(0.1f, 0.92f, 0.55f) : Col(0.45f, 0.48f, 0.62f), false, 0.85);
        }

        DrawPillButton(c, card2X + 18.0, cardY + 54.0, cardW - 36.0, 34.0, L"SAVE CURRENT SETTINGS TO SLOT", true);
        DrawPillButton(c, card2X + 18.0, cardY + 98.0, cardW - 36.0, 34.0, L"LOAD SELECTED CONFIG SLOT", false);

        Text(c, L"Auto-Load This Slot on Startup", card2X + 16.0, cardY + 150.0, Col(0.90f, 0.93f, 0.98f));
        DrawPillSwitch(c, card2X + cardW - 46.0, cardY + 150.0, gStartupCfgSlot == gSelectedCfgSlot);

        Text(c, gCfgStatus.c_str(), card2X + cardW * 0.5, cardY + 184.0, Accent(1.0f), true, 0.88);

        Text(c, L"Glass Opacity", card2X + 16.0, cardY + 216.0, Col(0.90f, 0.93f, 0.98f));
        std::wstring opTxt = std::to_wstring((int)(gMenuAlpha * 100.0f)) + L"%";
        DrawPillSlider(c, card2X + 145.0, cardY + 217.0, 105.0, gMenuAlpha, 0.50f, 0.98f, opTxt);

        Text(c, L"Menu Scale", card2X + 16.0, cardY + 251.0, Col(0.90f, 0.93f, 0.98f));
        wchar_t scBuf[32];
        swprintf_s(scBuf, L"%.2fx", gUiScale);
        DrawPillSlider(c, card2X + 145.0, cardY + 252.0, 105.0, gUiScale, 0.70f, 1.50f, scBuf);
    }

    gMenuDrawScale = 1.0;
}

// ---------------- PostRender Hook ----------------
static void __fastcall hkPostRender(UGameViewportClient* vp, UCanvas* canvas)
{
    oPostRender(vp, canvas);
    if (gUnload || !canvas || !vp) return;

    UWorld* world = vp->World ? vp->World : UWorld::GetWorld();
    if (!world) return;

    bool offline = IsOffline(world);
    APlayerController* pc = nullptr;
    if (world->OwningGameInstance && world->OwningGameInstance->LocalPlayers.Num() > 0 && world->OwningGameInstance->LocalPlayers[0]) {
        pc = world->OwningGameInstance->LocalPlayers[0]->PlayerController;
    }

    auto* me = (pc && pc->Pawn && pc->Pawn->IsA(APlayerCharacter::StaticClass()))
               ? static_cast<APlayerCharacter*>(pc->Pawn)
               : nullptr;

    if (offline && me) {
        FVector myLoc = me->K2_GetActorLocation();
        bool needCharLoop = gEsp || gAimEnabled || gFovCircle || gOpkEnabled || gKillAura ||
                            gTrigMassSurrender || gTrigOneHpAll || gTrigPullEvidence || gTrigAutoReportAll;
        if (needCharLoop) {
            RunEspAimAndExploits(canvas, world, pc, me, myLoc);
        } else {
            gHasSilentTarget = false;
        }
        if (gObjEsp) {
            DrawObjectiveEsp(canvas, world, myLoc);
        }
        ApplyPlayerAndCombatCheats(pc, me, true);
    } else {
        gHasSilentTarget = false;
        if (me) ApplyPlayerAndCombatCheats(pc, me, false);
    }

    HandleMarsMouse(canvas, pc, me != nullptr);
    if (gMenu) {
        DrawMarsDashboard(canvas, offline, me != nullptr);
    }
}

static UGameViewportClient* GetViewportClient()
{
    UEngine* eng = UEngine::GetEngine();
    if (eng && eng->GameViewport) return eng->GameViewport;
    UWorld* w = UWorld::GetWorld();
    if (w && w->OwningGameInstance && w->OwningGameInstance->LocalPlayers.Num() > 0 && w->OwningGameInstance->LocalPlayers[0]) {
        return w->OwningGameInstance->LocalPlayers[0]->ViewportClient;
    }
    return nullptr;
}

static void HookViewport(UGameViewportClient* vp)
{
    if (!vp || vp == gHookedVP) return;
    void** vt = *reinterpret_cast<void***>(vp);
    if (!gFakeVPTable) gFakeVPTable = new void*[kVTableSize];
    memcpy(gFakeVPTable, vt, sizeof(void*) * kVTableSize);
    gRealVPTable = vt;
    oPostRender = reinterpret_cast<PostRender_t>(vt[kPostRenderIdx]);
    gFakeVPTable[kPostRenderIdx] = reinterpret_cast<void*>(&hkPostRender);
    *reinterpret_cast<void***>(vp) = gFakeVPTable;
    gHookedVP = vp;
}

static bool Pressed(int vk) { return (GetAsyncKeyState(vk) & 1) != 0; }

static constexpr DWORD kExpectedTimeDateStamp = 0xF22D401F;
static constexpr DWORD kExpectedSizeOfImage   = 0x096E8000;

static bool VerifyGameVersionInMemory()
{
    HMODULE base = GetModuleHandleW(nullptr);
    if (!base) return false;
    auto* dos = reinterpret_cast<PIMAGE_DOS_HEADER>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto* nt = reinterpret_cast<PIMAGE_NT_HEADERS>((uintptr_t)base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return false;

    return (nt->FileHeader.TimeDateStamp == kExpectedTimeDateStamp &&
            nt->OptionalHeader.SizeOfImage == kExpectedSizeOfImage);
}

static void PollKeyBind()
{
    static constexpr int kCandidates[] = {
        VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2,
        VK_LSHIFT, VK_RSHIFT, VK_LCONTROL, VK_RCONTROL, VK_LMENU, VK_RMENU,
        VK_CAPITAL, VK_SPACE,
        'A','B','C','D','E','F','G','H','I','J','K','L','M',
        'N','O','P','Q','R','S','T','U','V','W','X','Y','Z',
        '0','1','2','3','4','5','6','7','8','9'
    };
    if (Pressed(VK_ESCAPE)) {
        gWaitingKey = false;
        return;
    }
    for (int vk : kCandidates) {
        if (Pressed(vk)) {
            gAimKey = vk;
            gWaitingKey = false;
            return;
        }
    }
}

static DWORD WINAPI MainThread(LPVOID mod)
{
    if (!VerifyGameVersionInMemory()) {
        MessageBoxW(nullptr,
            L"MARS Version Check Failed!\n\nExpected Ready or Not UE 5.3.2 (Stamp 0xF22D401F / Size 0x096E8000).\nUnloading safely.",
            L"MARS Tactical Menu",
            MB_OK | MB_ICONERROR);
        FreeLibraryAndExitThread(static_cast<HMODULE>(mod), 0);
        return 0;
    }

    LoadSyncedTheme();
    CheckStartupConfig();

    while (!gUnload) {
        if (gWaitingKey) {
            PollKeyBind();
        } else {
            if (Pressed(VK_INSERT)) gMenu       = !gMenu;
            if (Pressed(VK_F1))     gEsp        = !gEsp;
            if (Pressed(VK_F2))     gShowDead   = !gShowDead;
            if (Pressed(VK_F3))     gShowDist   = !gShowDist;
            if (Pressed(VK_F4))     gObjEsp     = !gObjEsp;
            if (Pressed(VK_F5))     gGodMode    = !gGodMode;
            if (Pressed(VK_F6))     gInfClip    = !gInfClip;
            if (Pressed(VK_F7))     gAimEnabled = !gAimEnabled;
            if (Pressed(VK_F8))     gFovCircle  = !gFovCircle;
            if (Pressed('V') && !gMenu) gNoclip = !gNoclip;
            if (Pressed(VK_END))    gUnload     = true;

            if (gMenu && Pressed(VK_TAB)) {
                gTab = (gTab + 1) % 6;
            }
        }

        UGameViewportClient* vp = GetViewportClient();
        if (vp && vp != gHookedVP) {
            gHookedVP = nullptr;
            HookViewport(vp);
        }
        Sleep(16);
    }

    gGodMode = gInfClip = gAimEnabled = gNoclip = gSpeedHack = gThirdPerson = false;
    UnhookWeapon();
    UWorld* w = UWorld::GetWorld();
    if (w && w->OwningGameInstance && w->OwningGameInstance->LocalPlayers.Num() > 0 && w->OwningGameInstance->LocalPlayers[0]) {
        APlayerController* pc = w->OwningGameInstance->LocalPlayers[0]->PlayerController;
        if (pc && pc->Pawn && pc->Pawn->IsA(APlayerCharacter::StaticClass())) {
            ApplyPlayerAndCombatCheats(pc, static_cast<APlayerCharacter*>(pc->Pawn), false);
        }
    }
    if (gHookedVP && UKismetSystemLibrary::IsValid(gHookedVP) && *reinterpret_cast<void***>(gHookedVP) == gFakeVPTable) {
        *reinterpret_cast<void***>(gHookedVP) = gRealVPTable;
    }
    Sleep(500);
    FreeLibraryAndExitThread(static_cast<HMODULE>(mod), 0);
}

BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(mod);
        CreateThread(nullptr, 0, MainThread, mod, 0, nullptr);
    }
    return TRUE;
}
