using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Reflection;
using Landfall.Haste;
using Landfall.Haste.CLI;
using UnityEngine;
using UnityEngine.SceneManagement;
using Zorro.Core;

namespace MARSHaste
{
    public static class MarsLog
    {
        private static readonly object _lock = new object();
        private static bool _hooked = false;
        private static string _lastErr = "";

        public static string GetLogPath()
        {
            string dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "MARS");
            if (!Directory.Exists(dir)) Directory.CreateDirectory(dir);
            return Path.Combine(dir, "mars_haste.log");
        }

        public static void Write(string msg)
        {
            try
            {
                lock (_lock)
                {
                    string line = "[" + DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss.fff") + "] [Managed] " + msg + Environment.NewLine;
                    File.AppendAllText(GetLogPath(), line);
                }
            }
            catch { }
        }

        public static void WriteErrorOnce(string tag, Exception ex)
        {
            string s = tag + ": " + ex.GetType().Name + " - " + ex.Message;
            if (s == _lastErr) return;
            _lastErr = s;
            Write(tag + " EXCEPTION: " + ex.ToString());
        }

        public static void InstallHooks()
        {
            if (_hooked) return;
            _hooked = true;
            AppDomain.CurrentDomain.UnhandledException += delegate(object sender, UnhandledExceptionEventArgs args)
            {
                Write("UNHANDLED APPDOMAIN EXCEPTION: " + (args.ExceptionObject != null ? args.ExceptionObject.ToString() : "null"));
            };
            Application.logMessageReceived += delegate(string condition, string stackTrace, LogType type)
            {
                if (type == LogType.Exception || type == LogType.Error || type == LogType.Assert)
                {
                    if (condition != null && condition.IndexOf("MARS", StringComparison.OrdinalIgnoreCase) >= 0)
                        Write("UNITY " + type + ": " + condition + (string.IsNullOrEmpty(stackTrace) ? "" : " | " + stackTrace.Replace("\n", " ")));
                }
            };
        }
    }

    public static class Loader
    {
        private static GameObject _host;

        public static void Init()
        {
            try
            {
                MarsLog.InstallHooks();
                MarsLog.Write("Loader.Init() entered on thread " + System.Threading.Thread.CurrentThread.ManagedThreadId);
                if (_host != null)
                {
                    MarsLog.Write("Loader.Init(): _host already exists, skipping.");
                    return;
                }
                _host = new GameObject("MARS_Haste_Host");
                UnityEngine.Object.DontDestroyOnLoad(_host);
                _host.AddComponent<MarsHasteMenu>();
                MarsLog.Write("Loader.Init() succeeded - MarsHasteMenu attached.");
            }
            catch (Exception ex)
            {
                MarsLog.Write("FATAL in Loader.Init(): " + ex.ToString());
            }
        }

        public static void Unload()
        {
            try
            {
                MarsLog.Write("Loader.Unload() called.");
                if (_host != null)
                {
                    UnityEngine.Object.Destroy(_host);
                    _host = null;
                }
            }
            catch (Exception ex)
            {
                MarsLog.Write("ERROR in Loader.Unload(): " + ex.ToString());
            }
        }
    }

    public class MarsHasteMenu : MonoBehaviour
    {
        // Window & Layout
        private bool _menuOpen = true;
        private int _tab = 0; // 0=Player, 1=Movement, 2=Run&Boss, 3=Items&Unlocks, 4=Visuals, 5=Config
        private Rect _winRect = new Rect(60f, 40f, 940f, 590f);
        private float _menuAlpha = 0.88f;
        private float _uiScaleMult = 1.15f;
        private const float SideW = 186f;
        private const float TopBarH = 62f;

        // 10 Synced Themes (Matching MARSLoader.exe & other MARS modules)
        private struct ThemeDef { public string Name; public float R, G, B; public ThemeDef(string n, float r, float g, float b) { Name = n; R = r; G = g; B = b; } }
        private static readonly ThemeDef[] Themes = new ThemeDef[] {
            new ThemeDef("MARS Violet",      0.545f, 0.361f, 0.965f),
            new ThemeDef("Cyber Cyan",       0.133f, 0.827f, 0.933f),
            new ThemeDef("MARS Crimson",     0.957f, 0.247f, 0.369f),
            new ThemeDef("Neon Magenta",     0.925f, 0.282f, 0.600f),
            new ThemeDef("Tactical Emerald", 0.063f, 0.725f, 0.506f),
            new ThemeDef("Solar Gold",       0.961f, 0.620f, 0.043f),
            new ThemeDef("Electric Blue",    0.231f, 0.510f, 0.965f),
            new ThemeDef("Blood Orange",     0.976f, 0.451f, 0.086f),
            new ThemeDef("Mint Frost",       0.176f, 0.831f, 0.749f),
            new ThemeDef("Chroma RGB Wave",  0.659f, 0.333f, 0.969f)
        };
        private int _themeIdx = 0;

        // Starfield Particles & Textures
        private struct Star { public float X, Y, VX, VY, Size, Alpha; }
        private Star[] _stars;
        private Dictionary<string, Texture2D> _texCache = new Dictionary<string, Texture2D>();
        private Texture2D _whiteTex;
        private Texture2D[] _logoLayers;

        // Tooltip & Scroll State
        private string _activeTooltip = null;
        private Vector2 _tooltipPos;
        private bool _inScrollBox = false;
        private Vector2 _scrollGroupOffset = Vector2.zero;
        private float _scrollClipW = 0f;
        private float _scrollClipH = 0f;
        private Dictionary<int, float> _scrollOffsets = new Dictionary<int, float>();
        private int _draggingScrollId = 0;
        private float _scrollDragGrabOffset = 0f;

        // Custom Keybinds
        private KeyCode _keyMenu = KeyCode.Insert;
        private KeyCode _keySpeedImpulse = KeyCode.F6;
        private KeyCode _keyFlyHover = KeyCode.F7;
        private KeyCode _keyPortalWarp = KeyCode.F8;
        private KeyCode _keyUnload = KeyCode.End;
        private int _rebindingSlot = -1;

        // Cursor Helper
        private GameObject _cursorNeeder;
        private bool _savedPrevCursor = false;
        private bool _prevCursorVisible = true;
        private CursorLockMode _prevCursorLock = CursorLockMode.None;
        private bool _warnedInputFallback = false;

        // Dragging & Styles
        private bool _draggingWin = false;
        private Vector2 _dragOffset;
        private int _draggingSliderId = 0;
        private GUIStyle _lblStyle;
        private GUIStyle _lblBoldStyle;
        private GUIStyle _lblSmallStyle;
        private GUIStyle _lblCenterStyle;
        private GUIStyle _hudStyle;

        // Feature States - Tab 0: Player & Survival
        private bool _godMode = false;
        private bool _autoRevive = true;
        private bool _disableCollapse = false;
        private bool _smoothLandings = true;
        private float _smoothBoostMult = 1.00f;
        private bool _perfectLandings = false;
        private bool _noLandingShake = true;
        private bool _infEnergy = false;
        private bool _zeroCooldowns = false;
        private bool _noObstacleSlow = false;
        private float _impulseAmount = 40f;
        private string _playerStatus = "Ready";

        // Feature States - Tab 1: Movement & Physics
        private bool _infFlyAbility = false;
        private bool _infSlomoAbility = false;
        private float _slomoScale = 0.40f;
        private bool _flyHover = false;
        private float _flyHoverSpeed = 85f;
        private float _runSpeedMult = 1.00f;
        private float _airSpeedMult = 1.00f;
        private float _turnSpeedMult = 1.00f;
        private float _boostMult = 1.00f;
        private float _gravityMult = 1.00f;
        private float _fastFallMult = 1.00f;
        private PlayerStats _appliedStatsRef = null;
        private float[] _appliedStatFactors = new float[8]; // 0=run,1=air,2=turn,3=boost,4=grav,5=fastfall,6=sparkRange,7=sparkMult
        private float _lastGravityBackup = -1f;
        private bool _appliedFlyGravity = false;
        private string _moveStatus = "Ready";

        // Feature States - Tab 2: Run, Shop & Boss
        private float _sparkPickupMult = 1.0f;
        private float _sparkRewardMult = 1.0f;
        private bool _freezeSRankTimer = false;
        private bool _freeShop = false;
        private float _savedPriceMult = 1.0f;
        private bool _appliedFreeShop = false;
        private string _runStatus = "Ready";

        // Feature States - Tab 3: Items & Unlocks
        private int _itemFilter = 0; // 0=All, 1=Active, 2=Passive, 3=Major
        private List<ItemInstance> _catalogItems = new List<ItemInstance>();
        private int _shardTarget = 1;
        private string _itemStatus = "Ready";
        private string _unlockStatus = "Ready";

        // Feature States - Tab 4: Visuals & ESP
        private bool _espPortals = true;
        private bool _espSparks = false;
        private bool _espBoss = true;
        private float _espMaxDist = 450f;
        private bool _showSpeedHud = true;
        private bool _customFovEnabled = false;
        private float _customFov = 95f;
        private float _origBaseFov = -1f;
        private CameraMovement _origFovCam = null;
        private bool _noFog = false;
        private bool _origFogSaved = false;
        private bool _origFogVal = false;
        private bool _timeScaleEnabled = false;
        private float _worldTimeScale = 1.0f;
        private bool _appliedWorldTimeScale = false;
        private string _visStatus = "Ready";

        // Feature States - Tab 5: Config
        private int _selectedSlot = 0;
        private int _startupSlot = -1;
        private string _cfgStatus = "Select a slot to save or load.";

        // Cached Scene Objects & Reflection
        private float _scanTimer = 0f;
        private Portal[] _cachedPortals = new Portal[0];
        private Spark[] _cachedSparks = new Spark[0];
        private bool _hooksInstalled = false;
        private static FieldInfo _fVelBefore;
        private static FieldInfo _fVelAfter;
        private static FieldInfo _fSpeedBefore;
        private static FieldInfo _fSpeedAfter;
        private static FieldInfo _fLandingScore;
        private static FieldInfo _fHit;
        private static FieldInfo _fFlyCounter;
        private static FieldInfo _fFlyAirUses;
        private static FieldInfo _fPostLevelDeathAmt;
        private static MethodInfo _mGetLocalizedString;
        private static readonly Dictionary<string, FieldInfo> _fc = new Dictionary<string, FieldInfo>();
        private static readonly Dictionary<string, MethodInfo> _mc = new Dictionary<string, MethodInfo>();

        private static FieldInfo FindField(Type t, string name)
        {
            if (t == null) return null;
            string key = t.FullName + "." + name;
            FieldInfo fi;
            if (_fc.TryGetValue(key, out fi)) return fi;
            Type cur = t;
            while (cur != null && fi == null)
            {
                fi = cur.GetField(name, BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance | BindingFlags.Static | BindingFlags.DeclaredOnly);
                cur = cur.BaseType;
            }
            _fc[key] = fi;
            return fi;
        }

        private static T GetF<T>(object obj, string name, T fallback)
        {
            if (obj == null) return fallback;
            try
            {
                FieldInfo fi = FindField(obj.GetType(), name);
                if (fi == null) return fallback;
                object v = fi.GetValue(obj);
                if (v is T) return (T)v;
                if (v != null && typeof(T) == typeof(float) && v is int) return (T)(object)(float)(int)v;
            }
            catch { }
            return fallback;
        }

        private static void SetF(object obj, string name, object val)
        {
            if (obj == null) return;
            try
            {
                FieldInfo fi = FindField(obj.GetType(), name);
                if (fi != null) fi.SetValue(obj, val);
            }
            catch { }
        }

        private static MethodInfo FindMethod(Type t, string name, int argCount)
        {
            if (t == null) return null;
            string key = t.FullName + "." + name + "#" + argCount;
            MethodInfo mi;
            if (_mc.TryGetValue(key, out mi)) return mi;
            Type cur = t;
            while (cur != null && mi == null)
            {
                MethodInfo[] ms = cur.GetMethods(BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance | BindingFlags.Static | BindingFlags.DeclaredOnly);
                for (int i = 0; i < ms.Length; i++)
                {
                    if (ms[i].Name == name && ms[i].GetParameters().Length == argCount)
                    {
                        mi = ms[i];
                        break;
                    }
                }
                cur = cur.BaseType;
            }
            _mc[key] = mi;
            return mi;
        }

        private static object CallM(object obj, string name, params object[] args)
        {
            if (obj == null) return null;
            try
            {
                int argc = args != null ? args.Length : 0;
                MethodInfo mi = FindMethod(obj.GetType(), name, argc);
                if (mi != null) return mi.Invoke(obj, args);
            }
            catch { }
            return null;
        }

        private static T CallMR<T>(object obj, string name, T fallback, params object[] args)
        {
            object r = CallM(obj, name, args);
            if (r is T) return (T)r;
            return fallback;
        }

        private static float StatVal(PlayerStat st, float fallback)
        {
            return st != null ? (st.baseValue * st.multiplier) : fallback;
        }

        private void Awake()
        {
            try
            {
                MarsLog.Write("MarsHasteMenu.Awake() starting.");
                for (int i = 0; i < _appliedStatFactors.Length; i++) _appliedStatFactors[i] = 1.0f;

                _whiteTex = new Texture2D(1, 1);
                _whiteTex.SetPixel(0, 0, Color.white);
                _whiteTex.Apply();

                _cursorNeeder = new GameObject("MARS_Haste_CursorNeeder");
                UnityEngine.Object.DontDestroyOnLoad(_cursorNeeder);
                _cursorNeeder.SetActive(_menuOpen);
                TryRegisterCursorNeeder();

                InitStars();
                LoadSyncedTheme();
                LoadStartupSlot();
                if (_startupSlot >= 0 && _startupSlot < 5)
                {
                    _selectedSlot = _startupSlot;
                    LoadConfigSlot(_startupSlot);
                }

                InstallHooks();
                RefreshCatalogs();
                MarsLog.Write("MarsHasteMenu.Awake() completed.");
            }
            catch (Exception ex)
            {
                MarsLog.WriteErrorOnce("Awake", ex);
            }
        }

        private void OnDestroy()
        {
            try
            {
                RemoveHooks();
                ResetAllPlayerStatFactors();
                RestoreFlyGravity();
                RestoreFreeShop();
                RestoreFovAndFog();
                if (_appliedWorldTimeScale || Math.Abs(Time.timeScale - 1f) > 0.001f)
                {
                    if (Time.timeScale > 0.001f) Time.timeScale = 1f;
                    _appliedWorldTimeScale = false;
                }
                if (_cursorNeeder != null)
                {
                    _cursorNeeder.SetActive(false);
                    UnityEngine.Object.Destroy(_cursorNeeder);
                    _cursorNeeder = null;
                }
                RestoreGameCursor();
                foreach (Texture2D tex in _texCache.Values)
                {
                    if (tex != null) UnityEngine.Object.Destroy(tex);
                }
                _texCache.Clear();
                if (_whiteTex != null) UnityEngine.Object.Destroy(_whiteTex);
                DestroyLogoTextures();
            }
            catch (Exception ex)
            {
                MarsLog.WriteErrorOnce("OnDestroy", ex);
            }
        }

        private void InitStars()
        {
            _stars = new Star[32];
            System.Random rng = new System.Random(2026);
            for (int i = 0; i < 32; i++)
            {
                _stars[i] = new Star
                {
                    X = SideW + 16f + (float)rng.NextDouble() * (_winRect.width - SideW - 32f),
                    Y = TopBarH + 10f + (float)rng.NextDouble() * (_winRect.height - TopBarH - 20f),
                    VX = ((float)rng.NextDouble() - 0.5f) * 14f,
                    VY = ((float)rng.NextDouble() - 0.5f) * 10f,
                    Size = (i % 3 == 0) ? 2.5f : 1.6f,
                    Alpha = 0.14f + (float)rng.NextDouble() * 0.28f
                };
            }
        }

        private void TryRegisterCursorNeeder()
        {
            try
            {
                if (_cursorNeeder != null && CursorHandler.Instance != null)
                    CursorHandler.RegisterCursorNeeder(_cursorNeeder);
            }
            catch { }
        }

        // ---------------- MonoMod On.* Runtime Hooks ----------------

        private static void CacheLandingFields(Type landingType)
        {
            if (_fLandingScore != null || landingType == null) return;
            BindingFlags bf = BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance;
            _fVelBefore = landingType.GetField("velBefore", bf);
            _fVelAfter = landingType.GetField("velAfter", bf);
            _fSpeedBefore = landingType.GetField("speedBefore", bf);
            _fSpeedAfter = landingType.GetField("speedAfter", bf);
            _fLandingScore = landingType.GetField("landingScore", bf);
            _fHit = landingType.GetField("hit", bf);
        }

        private void InstallHooks()
        {
            if (_hooksInstalled) return;
            try
            {
                On.PlayerMovement.GetLanding += HookGetLanding;
                On.PlayerMovement.Land += HookLand;
                On.PlayerMovement.BadLanding += HookBadLanding;
                On.PlayerCharacter.TakeDamage += HookTakeDamage;
                On.PlayerCharacter.KillPlayer += HookKillPlayer;
                On.PlayerCharacter.UseEnergy += HookUseEnergy;
                On.LevelDeath.LateUpdate += HookLevelDeathLateUpdate;
                _hooksInstalled = true;
                MarsLog.Write("MonoMod On.* runtime hooks installed cleanly.");
            }
            catch (Exception ex)
            {
                MarsLog.WriteErrorOnce("InstallHooks", ex);
            }
        }

        private void RemoveHooks()
        {
            if (!_hooksInstalled) return;
            try
            {
                On.PlayerMovement.GetLanding -= HookGetLanding;
                On.PlayerMovement.Land -= HookLand;
                On.PlayerMovement.BadLanding -= HookBadLanding;
                On.PlayerCharacter.TakeDamage -= HookTakeDamage;
                On.PlayerCharacter.KillPlayer -= HookKillPlayer;
                On.PlayerCharacter.UseEnergy -= HookUseEnergy;
                On.LevelDeath.LateUpdate -= HookLevelDeathLateUpdate;
            }
            catch { }
            _hooksInstalled = false;
        }

        private object HookGetLanding(On.PlayerMovement.orig_GetLanding orig, PlayerMovement self, RaycastHit hit)
        {
            object landing = orig(self, hit);
            if (landing == null) return null;
            if (!_smoothLandings && !_perfectLandings) return landing;

            try
            {
                CacheLandingFields(landing.GetType());
                if (_fLandingScore == null) return landing;

                if (_smoothLandings && _fVelBefore != null && _fVelAfter != null && _fSpeedBefore != null && _fSpeedAfter != null)
                {
                    Vector3 velBefore = (Vector3)_fVelBefore.GetValue(landing);
                    float speedBefore = (float)_fSpeedBefore.GetValue(landing);
                    PlayerCharacter hpc = GetF<PlayerCharacter>(self, "player", self != null ? self.GetComponent<PlayerCharacter>() : null);
                    if (hpc != null && hpc.data != null)
                    {
                        float curMag = hpc.data.velocityMagnitude;
                        if (curMag > speedBefore) speedBefore = curMag;
                    }

                    // Project velocity cleanly tangent onto surface normal (eliminates downward ground slam & awkward bounce)
                    Vector3 tangent = Vector3.ProjectOnPlane(velBefore, hit.normal);
                    if (tangent.sqrMagnitude < 0.01f && self != null)
                    {
                        tangent = Vector3.ProjectOnPlane(self.transform.forward, hit.normal);
                        if (tangent.sqrMagnitude < 0.01f) tangent = self.transform.forward;
                    }
                    tangent.Normalize();

                    float targetSpeed = speedBefore * Mathf.Clamp(_smoothBoostMult, 1.0f, 1.30f);
                    Vector3 smoothVel = tangent * targetSpeed;

                    _fVelAfter.SetValue(landing, smoothVel);
                    _fSpeedAfter.SetValue(landing, targetSpeed);
                    _fLandingScore.SetValue(landing, 1.0f);
                }
                else if (_perfectLandings)
                {
                    _fLandingScore.SetValue(landing, 1.0f);
                }
            }
            catch (Exception ex) { MarsLog.WriteErrorOnce("HookGetLanding", ex); }
            return landing;
        }

        private void HookLand(On.PlayerMovement.orig_Land orig, PlayerMovement self, object landing)
        {
            if (!_smoothLandings && !_perfectLandings)
            {
                orig(self, landing);
                return;
            }

            try
            {
                Vector3? preservedVel = null;
                if (landing != null)
                {
                    CacheLandingFields(landing.GetType());
                    if (_fLandingScore != null) _fLandingScore.SetValue(landing, 1.0f);
                    if (_smoothLandings && _fVelAfter != null)
                        preservedVel = (Vector3)_fVelAfter.GetValue(landing);
                }

                orig(self, landing);

                PlayerCharacter hpc = GetF<PlayerCharacter>(self, "player", self != null ? self.GetComponent<PlayerCharacter>() : null);
                if (hpc != null && hpc.data != null)
                {
                    hpc.data.landingType = (int)LandingType.Perfect;
                    hpc.data.landingThisFrame = LandingType.Perfect;
                }

                Rigidbody hrig = GetF<Rigidbody>(self, "rig", self != null ? self.GetComponent<Rigidbody>() : null);
                if (_smoothLandings && preservedVel.HasValue && preservedVel.Value.sqrMagnitude > 0.01f && hrig != null)
                {
                    Vector3 curVel = hrig.linearVelocity;
                    float keepSpeed = Mathf.Max(curVel.magnitude, preservedVel.Value.magnitude);
                    Vector3 targetDir = preservedVel.Value.normalized;
                    hrig.linearVelocity = targetDir * keepSpeed;
                }

                if (_noLandingShake && GamefeelHandler.instance != null && self != null)
                {
                    // Gentle landing feel: keep flow smooth without harsh camera jolt
                }
            }
            catch (Exception ex)
            {
                MarsLog.WriteErrorOnce("HookLand", ex);
                orig(self, landing);
            }
        }

        private void HookBadLanding(On.PlayerMovement.orig_BadLanding orig, PlayerMovement self, object landing)
        {
            if (_smoothLandings || _perfectLandings || _godMode) return;
            orig(self, landing);
        }

        private void HookTakeDamage(On.PlayerCharacter.orig_TakeDamage orig, PlayerCharacter self, float damage, Transform sourceTransform, string sourceName, EffectSource source)
        {
            if (_godMode) return;
            orig(self, damage, sourceTransform, sourceName, source);
        }

        private void HookKillPlayer(On.PlayerCharacter.orig_KillPlayer orig, PlayerCharacter self)
        {
            if (_godMode && self != null)
            {
                try
                {
                    Player hpl = GetF<Player>(self, "player", Player.localPlayer);
                    if (hpl != null) CallM(hpl, "SetFullHealth");
                    if (self.data != null)
                    {
                        self.data.dead = false;
                        self.data.invulnerability = Mathf.Max(self.data.invulnerability, 2.0f);
                    }
                    if (self.refs != null && self.refs.rig != null && self.transform.position.y < -80f)
                    {
                        Vector3 p = self.transform.position;
                        p.y = 40f;
                        self.transform.position = p;
                        Vector3 v = self.refs.rig.linearVelocity;
                        if (v.y < 0f) v.y = 25f;
                        self.refs.rig.linearVelocity = v;
                    }
                }
                catch { }
                return;
            }
            orig(self);
        }

        private void HookUseEnergy(On.PlayerCharacter.orig_UseEnergy orig, PlayerCharacter self, float energy)
        {
            if (_infEnergy) return;
            orig(self, energy);
        }

        private void HookLevelDeathLateUpdate(On.LevelDeath.orig_LateUpdate orig, LevelDeath self)
        {
            if (_disableCollapse && self != null)
            {
                try
                {
                    SetF(self, "counter", 0f);
                    SetF(self, "dmgCounter", 0f);
                    self.dieDistance = -99999f;
                    SetF(self, "postvalue", 0f);
                    if (self.danger != null) self.danger.position = new Vector3(0f, -99999f, 0f);
                    if (_fPostLevelDeathAmt == null)
                        _fPostLevelDeathAmt = typeof(PostHandler).GetField("leveldeathAmount", BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance);
                    if (PostHandler.instance != null && _fPostLevelDeathAmt != null)
                        _fPostLevelDeathAmt.SetValue(PostHandler.instance, 0f);
                    CallM(self, "LerpReset");
                }
                catch { }
                return;
            }
            orig(self);
        }

        // ---------------- Theme & Config ----------------

        private Color GetAccent(float alpha)
        {
            if (_themeIdx == 9)
            {
                float t = Time.realtimeSinceStartup * 1.4f;
                float r = 0.5f + 0.5f * Mathf.Sin(t);
                float g = 0.5f + 0.5f * Mathf.Sin(t + 2.094395f);
                float b = 0.5f + 0.5f * Mathf.Sin(t + 4.188790f);
                return new Color(r, g, b, alpha);
            }
            ThemeDef td = Themes[Mathf.Clamp(_themeIdx, 0, Themes.Length - 1)];
            return new Color(td.R, td.G, td.B, alpha);
        }

        private Color GetLightAccent(float alpha)
        {
            Color a = GetAccent(alpha);
            return new Color(Mathf.Lerp(a.r, 1f, 0.56f), Mathf.Lerp(a.g, 1f, 0.56f), Mathf.Lerp(a.b, 1f, 0.56f), alpha);
        }

        private void EnsureLogoTextures()
        {
            if (_logoLayers != null && _logoLayers.Length == 4 &&
                _logoLayers[0] != null && _logoLayers[1] != null && _logoLayers[2] != null && _logoLayers[3] != null)
                return;

            const int S = 128;
            const float kCos25 = 0.906307787f;
            const float kSin25 = 0.422618262f;
            const float kPi    = 3.141592654f;
            _logoLayers = new Texture2D[4];

            for (int layer = 0; layer < 4; layer++)
            {
                Color[] pix = new Color[S * S];
                for (int pyImg = 0; pyImg < S; pyImg++)
                {
                    int row = pyImg * S;
                    for (int pxx = 0; pxx < S; pxx++)
                    {
                        float accA = 0f;
                        for (int sy = 0; sy < 2; sy++)
                        {
                            float py = (float)(S - 1 - pyImg) + (sy + 0.5f) * 0.5f;
                            float v  = (py / (float)S) * 64f;
                            for (int sx = 0; sx < 2; sx++)
                            {
                                float px = (float)pxx + (sx + 0.5f) * 0.5f;
                                float u  = (px / (float)S) * 64f;
                                float blur = 0.65f;

                                float dPlanet = Mathf.Sqrt((u - 31f) * (u - 31f) + (v - 33f) * (v - 33f)) - 20f;
                                float pa   = Mathf.Clamp01(0.5f - dPlanet / blur);
                                float dVoid = Mathf.Sqrt((u - 34.5f) * (u - 34.5f) + (v - 29.5f) * (v - 29.5f)) - 15.8f;
                                float va   = Mathf.Clamp01(0.5f - dVoid / blur);
                                float rimA = Mathf.Clamp01(1f - Mathf.Abs(dVoid) / (0.85f * blur)) * 0.38f;

                                float dx  = u - 32f, dy = v - 32f;
                                float rxp = dx * kCos25 - dy * kSin25;
                                float ryp = dx * kSin25 + dy * kCos25;
                                float q     = Mathf.Sqrt((rxp / 27f) * (rxp / 27f) + (ryp / 9f) * (ryp / 9f));
                                float grad  = Mathf.Sqrt((rxp / 729f) * (rxp / 729f) + (ryp / 81f) * (ryp / 81f));
                                float edist = Mathf.Abs(q - 1f) / Mathf.Max(grad, 1e-5f);
                                float backA = Mathf.Clamp01(1f - (edist - 1.2f) / blur) * 0.45f;

                                float aRad = 27f, bRad = 9f;
                                float tMin = 0.09f, tMax = kPi - 0.09f;
                                float t = (ryp >= 0f) ? Mathf.Clamp(Mathf.Atan2(ryp / bRad, rxp / aRad), tMin, tMax)
                                                      : ((rxp >= 0f) ? tMin : tMax);
                                for (int it = 0; it < 4; it++)
                                {
                                    float ct = Mathf.Cos(t), st = Mathf.Sin(t);
                                    float ex = aRad * ct, ey = bRad * st;
                                    float qx = ex - rxp, qy = ey - ryp;
                                    float dxt = -aRad * st, dyt = bRad * ct;
                                    float num = qx * dxt + qy * dyt;
                                    float den = dxt * dxt + dyt * dyt + qx * (-ex) + qy * (-ey);
                                    if (Mathf.Abs(den) > 1e-5f) t = Mathf.Clamp(t - num / den, tMin, tMax);
                                }
                                float dxArc = rxp - aRad * Mathf.Cos(t), dyArc = ryp - bRad * Mathf.Sin(t);
                                float arcD  = Mathf.Sqrt(dxArc * dxArc + dyArc * dyArc);
                                float frontA = Mathf.Clamp01(1f - (arcD - 1.80f) / blur);
                                float moonA  = Mathf.Clamp01(0.5f - (Mathf.Sqrt((u - 13.8f) * (u - 13.8f) + (v - 16.8f) * (v - 16.8f)) - 2.25f) / blur);

                                float stX = Mathf.Abs(u - 47f) / 9.2f;
                                float stY = Mathf.Abs(v - 17f) / 9.2f;
                                float starA = 0f;
                                if (stX <= 1.25f && stY <= 1.25f)
                                {
                                    float fStar = Mathf.Pow(stX, 0.56f) + Mathf.Pow(stY, 0.56f);
                                    starA = Mathf.Clamp01(0.5f - ((fStar - 1f) * 8f) / blur);
                                }

                                float aVal;
                                if (layer == 0) aVal = va;
                                else if (layer == 1)
                                {
                                    float gGlow = Mathf.Clamp01(1f - Mathf.Sqrt((u - 30f) * (u - 30f) + (v - 34f) * (v - 34f)) / 28f);
                                    aVal = Mathf.Clamp01(Mathf.Max(Mathf.Max((gGlow * gGlow) * 0.22f, pa * (1f - va)), Mathf.Max(rimA, backA)));
                                }
                                else if (layer == 2)
                                {
                                    float gt = 1f - Mathf.Clamp01(((u - 11f) + (v - 13f)) / 62f);
                                    aVal = Mathf.Clamp01(Mathf.Max(pa * (1f - va) * gt * 0.85f, Mathf.Max(frontA, moonA)));
                                }
                                else aVal = starA;
                                accA += aVal;
                            }
                        }
                        pix[row + pxx] = new Color(1f, 1f, 1f, Mathf.Clamp01(accA * 0.25f));
                    }
                }
                Texture2D tex = new Texture2D(S, S, TextureFormat.ARGB32, false);
                tex.wrapMode = TextureWrapMode.Clamp;
                tex.filterMode = FilterMode.Bilinear;
                tex.hideFlags = HideFlags.HideAndDontSave;
                tex.SetPixels(pix);
                tex.Apply();
                _logoLayers[layer] = tex;
            }
        }

        private void DestroyLogoTextures()
        {
            if (_logoLayers == null) return;
            for (int i = 0; i < _logoLayers.Length; i++)
            {
                if (_logoLayers[i] != null) UnityEngine.Object.Destroy(_logoLayers[i]);
                _logoLayers[i] = null;
            }
            _logoLayers = null;
        }

        private void DrawMarsB1Logo(float cx, float cy, float size)
        {
            if (Event.current.type != EventType.Repaint) return;
            EnsureLogoTextures();
            Rect r = new Rect(cx - size * 0.5f, cy - size * 0.5f, size, size);
            Color prev = GUI.color;
            GUI.color = new Color(0.027f, 0.027f, 0.051f, 1f);
            GUI.DrawTexture(r, _logoLayers[0]);
            GUI.color = GetAccent(1f);
            GUI.DrawTexture(r, _logoLayers[1]);
            GUI.color = GetLightAccent(1f);
            GUI.DrawTexture(r, _logoLayers[2]);
            GUI.color = Color.white;
            GUI.DrawTexture(r, _logoLayers[3]);
            GUI.color = prev;
        }

        private string GetMarsDir()
        {
            string dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "MARS");
            if (!Directory.Exists(dir)) Directory.CreateDirectory(dir);
            return dir;
        }

        private void LoadSyncedTheme()
        {
            try
            {
                string pLocal = Path.Combine(GetMarsDir(), "theme.cfg");
                string pTemp  = Path.Combine(Path.GetTempPath(), "mars_theme.cfg");
                bool hasLocal = File.Exists(pLocal);
                bool hasTemp  = File.Exists(pTemp);
                string chosen = null;
                if (hasLocal && hasTemp)
                    chosen = (File.GetLastWriteTimeUtc(pTemp) >= File.GetLastWriteTimeUtc(pLocal)) ? pTemp : pLocal;
                else if (hasTemp) chosen = pTemp;
                else if (hasLocal) chosen = pLocal;

                if (chosen != null)
                {
                    int idx;
                    if (int.TryParse(File.ReadAllText(chosen).Trim(), out idx))
                        _themeIdx = Mathf.Clamp(idx, 0, Themes.Length - 1);
                }
            }
            catch { }
        }

        private void SaveSyncedTheme()
        {
            string txt = _themeIdx.ToString();
            try { File.WriteAllText(Path.Combine(GetMarsDir(), "theme.cfg"), txt); } catch { }
            try { File.WriteAllText(Path.Combine(Path.GetTempPath(), "mars_theme.cfg"), txt + Environment.NewLine); } catch { }
        }

        private void LoadStartupSlot()
        {
            try
            {
                string p = Path.Combine(GetMarsDir(), "haste_startup_cfg.txt");
                if (File.Exists(p))
                {
                    int s;
                    if (int.TryParse(File.ReadAllText(p).Trim(), out s))
                        _startupSlot = Mathf.Clamp(s, -1, 4);
                }
            }
            catch { }
        }

        private void SaveStartupSlot()
        {
            try { File.WriteAllText(Path.Combine(GetMarsDir(), "haste_startup_cfg.txt"), _startupSlot.ToString()); }
            catch { }
        }

        private string GetSlotPath(int slot) { return Path.Combine(GetMarsDir(), "haste_cfg_" + slot + ".ini"); }
        private bool SlotExists(int slot) { return File.Exists(GetSlotPath(slot)); }

        private void SaveConfigSlot(int slot)
        {
            try
            {
                List<string> lines = new List<string>();
                lines.Add("god=" + (_godMode ? 1 : 0));
                lines.Add("auto_revive=" + (_autoRevive ? 1 : 0));
                lines.Add("no_collapse=" + (_disableCollapse ? 1 : 0));
                lines.Add("smooth_land=" + (_smoothLandings ? 1 : 0));
                lines.Add("smooth_boost=" + _smoothBoostMult.ToString("0.00", CultureInfo.InvariantCulture));
                lines.Add("perf_land=" + (_perfectLandings ? 1 : 0));
                lines.Add("inf_energy=" + (_infEnergy ? 1 : 0));
                lines.Add("zero_cd=" + (_zeroCooldowns ? 1 : 0));
                lines.Add("no_obs=" + (_noObstacleSlow ? 1 : 0));
                lines.Add("inf_fly=" + (_infFlyAbility ? 1 : 0));
                lines.Add("inf_slomo=" + (_infSlomoAbility ? 1 : 0));
                lines.Add("fly_speed=" + _flyHoverSpeed.ToString("0.0", CultureInfo.InvariantCulture));
                lines.Add("run_mult=" + _runSpeedMult.ToString("0.00", CultureInfo.InvariantCulture));
                lines.Add("air_mult=" + _airSpeedMult.ToString("0.00", CultureInfo.InvariantCulture));
                lines.Add("turn_mult=" + _turnSpeedMult.ToString("0.00", CultureInfo.InvariantCulture));
                lines.Add("boost_mult=" + _boostMult.ToString("0.00", CultureInfo.InvariantCulture));
                lines.Add("grav_mult=" + _gravityMult.ToString("0.00", CultureInfo.InvariantCulture));
                lines.Add("ff_mult=" + _fastFallMult.ToString("0.00", CultureInfo.InvariantCulture));
                lines.Add("spk_rng=" + _sparkPickupMult.ToString("0.00", CultureInfo.InvariantCulture));
                lines.Add("spk_mult=" + _sparkRewardMult.ToString("0.00", CultureInfo.InvariantCulture));
                lines.Add("freeze_s=" + (_freezeSRankTimer ? 1 : 0));
                lines.Add("free_shop=" + (_freeShop ? 1 : 0));
                lines.Add("esp_portal=" + (_espPortals ? 1 : 0));
                lines.Add("esp_spark=" + (_espSparks ? 1 : 0));
                lines.Add("esp_boss=" + (_espBoss ? 1 : 0));
                lines.Add("speed_hud=" + (_showSpeedHud ? 1 : 0));
                lines.Add("fov_en=" + (_customFovEnabled ? 1 : 0));
                lines.Add("fov=" + _customFov.ToString("0.0", CultureInfo.InvariantCulture));
                lines.Add("theme=" + _themeIdx);
                lines.Add("alpha=" + _menuAlpha.ToString("0.00", CultureInfo.InvariantCulture));
                lines.Add("ui_scale=" + _uiScaleMult.ToString("0.00", CultureInfo.InvariantCulture));
                lines.Add("key_menu=" + (int)_keyMenu);
                lines.Add("key_imp=" + (int)_keySpeedImpulse);
                lines.Add("key_fly=" + (int)_keyFlyHover);
                lines.Add("key_warp=" + (int)_keyPortalWarp);
                lines.Add("key_unload=" + (int)_keyUnload);
                File.WriteAllLines(GetSlotPath(slot), lines.ToArray());
                _cfgStatus = "Saved Slot " + (slot + 1) + "!";
            }
            catch { _cfgStatus = "Save failed."; }
        }

        private void LoadConfigSlot(int slot)
        {
            try
            {
                string p = GetSlotPath(slot);
                if (!File.Exists(p)) { _cfgStatus = "Slot " + (slot + 1) + " is empty."; return; }
                string[] lines = File.ReadAllLines(p);
                foreach (string ln in lines)
                {
                    string[] kv = ln.Split('=');
                    if (kv.Length != 2) continue;
                    string k = kv[0].Trim(); string v = kv[1].Trim();
                    int iv; float fv;
                    if (k == "god" && int.TryParse(v, out iv)) _godMode = (iv != 0);
                    else if (k == "auto_revive" && int.TryParse(v, out iv)) _autoRevive = (iv != 0);
                    else if (k == "no_collapse" && int.TryParse(v, out iv)) _disableCollapse = (iv != 0);
                    else if (k == "smooth_land" && int.TryParse(v, out iv)) _smoothLandings = (iv != 0);
                    else if (k == "smooth_boost" && float.TryParse(v, NumberStyles.Float, CultureInfo.InvariantCulture, out fv)) _smoothBoostMult = Mathf.Clamp(fv, 1f, 1.30f);
                    else if (k == "perf_land" && int.TryParse(v, out iv)) _perfectLandings = (iv != 0);
                    else if (k == "inf_energy" && int.TryParse(v, out iv)) _infEnergy = (iv != 0);
                    else if (k == "zero_cd" && int.TryParse(v, out iv)) _zeroCooldowns = (iv != 0);
                    else if (k == "no_obs" && int.TryParse(v, out iv)) _noObstacleSlow = (iv != 0);
                    else if (k == "inf_fly" && int.TryParse(v, out iv)) _infFlyAbility = (iv != 0);
                    else if (k == "inf_slomo" && int.TryParse(v, out iv)) _infSlomoAbility = (iv != 0);
                    else if (k == "fly_speed" && float.TryParse(v, NumberStyles.Float, CultureInfo.InvariantCulture, out fv)) _flyHoverSpeed = Mathf.Clamp(fv, 20f, 300f);
                    else if (k == "run_mult" && float.TryParse(v, NumberStyles.Float, CultureInfo.InvariantCulture, out fv)) _runSpeedMult = Mathf.Clamp(fv, 0.5f, 5f);
                    else if (k == "air_mult" && float.TryParse(v, NumberStyles.Float, CultureInfo.InvariantCulture, out fv)) _airSpeedMult = Mathf.Clamp(fv, 0.5f, 5f);
                    else if (k == "turn_mult" && float.TryParse(v, NumberStyles.Float, CultureInfo.InvariantCulture, out fv)) _turnSpeedMult = Mathf.Clamp(fv, 0.5f, 5f);
                    else if (k == "boost_mult" && float.TryParse(v, NumberStyles.Float, CultureInfo.InvariantCulture, out fv)) _boostMult = Mathf.Clamp(fv, 0.5f, 5f);
                    else if (k == "grav_mult" && float.TryParse(v, NumberStyles.Float, CultureInfo.InvariantCulture, out fv)) _gravityMult = Mathf.Clamp(fv, 0.1f, 3f);
                    else if (k == "ff_mult" && float.TryParse(v, NumberStyles.Float, CultureInfo.InvariantCulture, out fv)) _fastFallMult = Mathf.Clamp(fv, 0.5f, 5f);
                    else if (k == "spk_rng" && float.TryParse(v, NumberStyles.Float, CultureInfo.InvariantCulture, out fv)) _sparkPickupMult = Mathf.Clamp(fv, 1f, 20f);
                    else if (k == "spk_mult" && float.TryParse(v, NumberStyles.Float, CultureInfo.InvariantCulture, out fv)) _sparkRewardMult = Mathf.Clamp(fv, 1f, 20f);
                    else if (k == "freeze_s" && int.TryParse(v, out iv)) _freezeSRankTimer = (iv != 0);
                    else if (k == "free_shop" && int.TryParse(v, out iv)) _freeShop = (iv != 0);
                    else if (k == "esp_portal" && int.TryParse(v, out iv)) _espPortals = (iv != 0);
                    else if (k == "esp_spark" && int.TryParse(v, out iv)) _espSparks = (iv != 0);
                    else if (k == "esp_boss" && int.TryParse(v, out iv)) _espBoss = (iv != 0);
                    else if (k == "speed_hud" && int.TryParse(v, out iv)) _showSpeedHud = (iv != 0);
                    else if (k == "fov_en" && int.TryParse(v, out iv)) _customFovEnabled = (iv != 0);
                    else if (k == "fov" && float.TryParse(v, NumberStyles.Float, CultureInfo.InvariantCulture, out fv)) _customFov = Mathf.Clamp(fv, 60f, 130f);
                    else if (k == "theme" && int.TryParse(v, out iv)) { _themeIdx = Mathf.Clamp(iv, 0, Themes.Length - 1); SaveSyncedTheme(); }
                    else if (k == "alpha" && float.TryParse(v, NumberStyles.Float, CultureInfo.InvariantCulture, out fv)) _menuAlpha = Mathf.Clamp(fv, 0.50f, 0.98f);
                    else if (k == "ui_scale" && float.TryParse(v, NumberStyles.Float, CultureInfo.InvariantCulture, out fv)) _uiScaleMult = Mathf.Clamp(fv, 0.70f, 1.50f);
                    else if (k == "key_menu" && int.TryParse(v, out iv)) _keyMenu = (KeyCode)iv;
                    else if (k == "key_imp" && int.TryParse(v, out iv)) _keySpeedImpulse = (KeyCode)iv;
                    else if (k == "key_fly" && int.TryParse(v, out iv)) _keyFlyHover = (KeyCode)iv;
                    else if (k == "key_warp" && int.TryParse(v, out iv)) _keyPortalWarp = (KeyCode)iv;
                    else if (k == "key_unload" && int.TryParse(v, out iv)) _keyUnload = (KeyCode)iv;
                }
                _cfgStatus = "Loaded Slot " + (slot + 1) + "!";
            }
            catch { _cfgStatus = "Load failed."; }
        }

        // ---------------- Cursor & Input ----------------

        private void ForceCursorUnlocked()
        {
            if (!_savedPrevCursor)
            {
                _prevCursorVisible = Cursor.visible;
                _prevCursorLock = Cursor.lockState;
                _savedPrevCursor = true;
            }
            Cursor.visible = true;
            Cursor.lockState = CursorLockMode.None;
            if (_cursorNeeder != null && !_cursorNeeder.activeSelf)
                _cursorNeeder.SetActive(true);
            TryRegisterCursorNeeder();
        }

        private void RestoreGameCursor()
        {
            if (_cursorNeeder != null && _cursorNeeder.activeSelf)
                _cursorNeeder.SetActive(false);
            if (!_savedPrevCursor) return;
            Cursor.visible = _prevCursorVisible;
            Cursor.lockState = _prevCursorLock;
            _savedPrevCursor = false;
        }

        private bool IsKeyDownSafe(KeyCode kc)
        {
            if (kc == KeyCode.None) return false;
            try { return Input.GetKeyDown(kc); }
            catch (Exception ex)
            {
                if (!_warnedInputFallback) { _warnedInputFallback = true; MarsLog.Write("Input fallback: " + ex.Message); }
                return false;
            }
        }

        private void HandleHotkeys()
        {
            if (_rebindingSlot >= 0) return;

            if (IsKeyDownSafe(_keyMenu))
            {
                _menuOpen = !_menuOpen;
                if (!_menuOpen) RestoreGameCursor();
                else ForceCursorUnlocked();
            }
            if (IsKeyDownSafe(_keyUnload))
            {
                Loader.Unload();
                return;
            }
            if (IsKeyDownSafe(_keySpeedImpulse)) DoSpeedImpulse(_impulseAmount);
            if (IsKeyDownSafe(_keyFlyHover))
            {
                _flyHover = !_flyHover;
                if (!_flyHover) RestoreFlyGravity();
            }
            if (IsKeyDownSafe(_keyPortalWarp)) DoWarpToPortal();
        }

        // ---------------- Update & Feature Loops ----------------

        private void Update()
        {
            try { UpdateInner(); }
            catch (Exception ex) { MarsLog.WriteErrorOnce("Update", ex); }
        }

        private void LateUpdate()
        {
            if (_menuOpen) ForceCursorUnlocked();
        }

        private void FixedUpdate()
        {
            try
            {
                if (_flyHover) ApplyFlyHoverFixed();
            }
            catch (Exception ex) { MarsLog.WriteErrorOnce("FixedUpdate", ex); }
        }

        private void UpdateInner()
        {
            HandleHotkeys();
            if (_menuOpen) ForceCursorUnlocked();

            for (int i = 0; i < 32; i++)
            {
                _stars[i].X += _stars[i].VX * Time.unscaledDeltaTime;
                _stars[i].Y += _stars[i].VY * Time.unscaledDeltaTime;
                if (_stars[i].X < SideW + 10f) _stars[i].X = _winRect.width - 12f;
                if (_stars[i].X > _winRect.width - 10f) _stars[i].X = SideW + 12f;
                if (_stars[i].Y < TopBarH + 8f) _stars[i].Y = _winRect.height - 12f;
                if (_stars[i].Y > _winRect.height - 10f) _stars[i].Y = TopBarH + 10f;
            }

            _scanTimer += Time.unscaledDeltaTime;
            if (_scanTimer >= 0.50f)
            {
                _scanTimer = 0f;
                TryRegisterCursorNeeder();
                if (_catalogItems.Count == 0) RefreshCatalogs();
                if (_espPortals) _cachedPortals = UnityEngine.Object.FindObjectsOfType<Portal>();
                if (_espSparks) _cachedSparks = UnityEngine.Object.FindObjectsOfType<Spark>();
            }

            ApplyGameplayMods();
            ApplyVisualMods();
        }

        private void ApplyStatRatio(PlayerStats stats, int slotIdx, PlayerStat st, float desiredFactor)
        {
            if (st == null) return;
            float prev = _appliedStatFactors[slotIdx];
            if (Mathf.Abs(prev - desiredFactor) > 0.001f)
            {
                if (prev > 0.001f) st.multiplier /= prev;
                st.multiplier *= desiredFactor;
                _appliedStatFactors[slotIdx] = desiredFactor;
            }
        }

        private void ResetAllPlayerStatFactors()
        {
            if (_appliedStatsRef != null)
            {
                try
                {
                    ApplyStatRatio(_appliedStatsRef, 0, _appliedStatsRef.runSpeed, 1f);
                    ApplyStatRatio(_appliedStatsRef, 1, _appliedStatsRef.airSpeed, 1f);
                    ApplyStatRatio(_appliedStatsRef, 2, _appliedStatsRef.turnSpeed, 1f);
                    ApplyStatRatio(_appliedStatsRef, 3, _appliedStatsRef.boost, 1f);
                    ApplyStatRatio(_appliedStatsRef, 4, _appliedStatsRef.gravity, 1f);
                    ApplyStatRatio(_appliedStatsRef, 5, _appliedStatsRef.fastFallSpeed, 1f);
                    ApplyStatRatio(_appliedStatsRef, 6, _appliedStatsRef.sparkPickupRange, 1f);
                    ApplyStatRatio(_appliedStatsRef, 7, _appliedStatsRef.sparkMultiplier, 1f);
                }
                catch { }
                _appliedStatsRef = null;
            }
            for (int i = 0; i < _appliedStatFactors.Length; i++) _appliedStatFactors[i] = 1f;
        }

        private void ApplyGameplayMods()
        {
            Player pl = Player.localPlayer;
            PlayerCharacter pc = PlayerCharacter.localPlayer;

            if (pl != null && pl.stats != null)
            {
                if (_appliedStatsRef != pl.stats)
                {
                    for (int i = 0; i < _appliedStatFactors.Length; i++) _appliedStatFactors[i] = 1f;
                    _appliedStatsRef = pl.stats;
                    _appliedFreeShop = false;
                }

                ApplyStatRatio(pl.stats, 0, pl.stats.runSpeed, _runSpeedMult);
                ApplyStatRatio(pl.stats, 1, pl.stats.airSpeed, _airSpeedMult);
                ApplyStatRatio(pl.stats, 2, pl.stats.turnSpeed, _turnSpeedMult);
                ApplyStatRatio(pl.stats, 3, pl.stats.boost, _boostMult);
                ApplyStatRatio(pl.stats, 4, pl.stats.gravity, _gravityMult);
                ApplyStatRatio(pl.stats, 5, pl.stats.fastFallSpeed, _fastFallMult);
                ApplyStatRatio(pl.stats, 6, pl.stats.sparkPickupRange, _sparkPickupMult);
                ApplyStatRatio(pl.stats, 7, pl.stats.sparkMultiplier, _sparkRewardMult);

                if (_freeShop)
                {
                    if (!_appliedFreeShop && pl.stats.itemPriceMultiplier != null)
                    {
                        _savedPriceMult = pl.stats.itemPriceMultiplier.multiplier;
                        _appliedFreeShop = true;
                    }
                    if (pl.stats.itemPriceMultiplier != null) pl.stats.itemPriceMultiplier.multiplier = 0f;
                    if (GM_Shop.instance != null) GM_Shop.instance.rerollCost = 0;
                }
                else if (_appliedFreeShop)
                {
                    RestoreFreeShop();
                }

                if (_godMode && pl.data != null)
                {
                    float mx = pl.GetMaxHealth();
                    if (mx > 0f && pl.data.currentHealth < mx) CallM(pl, "SetFullHealth");
                    if (pl.data.lives < 3) pl.data.lives = 3;
                }

                if (_infEnergy && pl.data != null)
                {
                    float maxE = StatVal(pl.stats != null ? pl.stats.maxEnergy : null, 100f);
                    if (pl.data.energy < maxE) CallM(pl, "SetEnergy", maxE);
                }

                if (_zeroCooldowns && pl.items != null)
                {
                    for (int i = 0; i < pl.items.Count; i++)
                    {
                        if (pl.items[i] != null && CallMR<bool>(pl.items[i], "IsOnCooldown", false))
                            CallM(pl.items[i], "OffCooldown");
                    }
                }
            }
            else if (_appliedStatsRef != null)
            {
                _appliedStatsRef = null;
                for (int i = 0; i < _appliedStatFactors.Length; i++) _appliedStatFactors[i] = 1f;
                _appliedFreeShop = false;
            }

            if (pc != null && pc.data != null)
            {
                if (_godMode)
                {
                    pc.data.invulnerability = Mathf.Max(pc.data.invulnerability, 0.5f);
                    if (_autoRevive && pc.data.dead) CallM(pc, "Revive");
                }
                if (_smoothLandings || _perfectLandings)
                {
                    pc.data.perfectLandingsFor = Mathf.Max(pc.data.perfectLandingsFor, 1.0f);
                }
                if (_noObstacleSlow)
                {
                    pc.data.speedLossResistance = Mathf.Max(pc.data.speedLossResistance, 100f);
                    pc.data.knockedDownFor = 0f;
                }
            }

            if (_infFlyAbility)
            {
                Ability_Fly fly = UnityEngine.Object.FindObjectOfType<Ability_Fly>();
                if (fly != null)
                {
                    fly.groundCost = 0f;
                    fly.airCost = 0f;
                    fly.cooldown = 0f;
                    if (_fFlyCounter == null) _fFlyCounter = typeof(Ability_Fly).GetField("counter", BindingFlags.NonPublic | BindingFlags.Instance);
                    if (_fFlyAirUses == null) _fFlyAirUses = typeof(Ability_Fly).GetField("timesUsedInAir", BindingFlags.NonPublic | BindingFlags.Instance);
                    if (_fFlyCounter != null) _fFlyCounter.SetValue(fly, 0f);
                    if (_fFlyAirUses != null) _fFlyAirUses.SetValue(fly, 0);
                }
            }

            if (_infSlomoAbility)
            {
                Ability_Slomo slomo = UnityEngine.Object.FindObjectOfType<Ability_Slomo>();
                if (slomo != null)
                {
                    slomo.consumption = 0f;
                    slomo.timeScale = Mathf.Clamp(_slomoScale, 0.1f, 1.0f);
                    slomo.maxUse = 999f;
                }
            }

            if (_freezeSRankTimer && GM_Run.instance != null)
            {
                if (!GetF<bool>(GM_Run.instance, "hasEnteredPortal", false)) GM_Run.instance.SetCounter(0.01f);
            }
        }

        private void ApplyFlyHoverFixed()
        {
            PlayerCharacter pc = PlayerCharacter.localPlayer;
            if (pc == null || pc.refs == null || pc.refs.rig == null) return;
            Rigidbody rig = pc.refs.rig;
            if (!_appliedFlyGravity)
            {
                _appliedFlyGravity = true;
            }
            rig.useGravity = false;

            Transform camT = Camera.main != null ? Camera.main.transform : pc.transform;
            Vector3 move = Vector3.zero;
            try
            {
                if (Input.GetKey(KeyCode.W)) move += camT.forward;
                if (Input.GetKey(KeyCode.S)) move -= camT.forward;
                if (Input.GetKey(KeyCode.D)) move += camT.right;
                if (Input.GetKey(KeyCode.A)) move -= camT.right;
                if (Input.GetKey(KeyCode.Space)) move += Vector3.up;
                if (Input.GetKey(KeyCode.LeftControl) || Input.GetKey(KeyCode.C)) move -= Vector3.up;
            }
            catch { }

            float mult = 1f;
            try { if (Input.GetKey(KeyCode.LeftShift)) mult = 2.0f; } catch { }
            rig.linearVelocity = (move.sqrMagnitude > 0.001f) ? (move.normalized * (_flyHoverSpeed * mult)) : Vector3.zero;
        }

        private void RestoreFlyGravity()
        {
            if (!_appliedFlyGravity) return;
            _appliedFlyGravity = false;
            PlayerCharacter pc = PlayerCharacter.localPlayer;
            if (pc != null && pc.refs != null && pc.refs.rig != null)
                pc.refs.rig.useGravity = true;
        }

        private void RestoreFreeShop()
        {
            if (!_appliedFreeShop) return;
            _appliedFreeShop = false;
            try
            {
                if (Player.localPlayer != null && Player.localPlayer.stats != null && Player.localPlayer.stats.itemPriceMultiplier != null)
                    Player.localPlayer.stats.itemPriceMultiplier.multiplier = _savedPriceMult > 0f ? _savedPriceMult : 1f;
            }
            catch { }
        }

        private void ApplyVisualMods()
        {
            if (_customFovEnabled)
            {
                CameraMovement cm = UnityEngine.Object.FindObjectOfType<CameraMovement>();
                if (cm != null)
                {
                    if (_origFovCam != cm)
                    {
                        _origFovCam = cm;
                        _origBaseFov = GetF<float>(cm, "baseFOV", 75f);
                    }
                    SetF(cm, "baseFOV", _customFov);
                }
            }
            else if (_origFovCam != null)
            {
                if (_origBaseFov > 0f) SetF(_origFovCam, "baseFOV", _origBaseFov);
                _origFovCam = null;
                _origBaseFov = -1f;
            }

            if (_noFog)
            {
                if (!_origFogSaved) { _origFogVal = RenderSettings.fog; _origFogSaved = true; }
                RenderSettings.fog = false;
            }
            else if (_origFogSaved)
            {
                RenderSettings.fog = _origFogVal;
                _origFogSaved = false;
            }

            if (_timeScaleEnabled)
            {
                if (Time.timeScale > 0.001f)
                {
                    Time.timeScale = _worldTimeScale;
                    _appliedWorldTimeScale = true;
                }
            }
            else if (_appliedWorldTimeScale)
            {
                if (Time.timeScale > 0.001f) Time.timeScale = 1f;
                _appliedWorldTimeScale = false;
            }
        }

        private void RestoreFovAndFog()
        {
            if (_origFovCam != null && _origBaseFov > 0f) SetF(_origFovCam, "baseFOV", _origBaseFov);
            _origFovCam = null;
            if (_origFogSaved) { RenderSettings.fog = _origFogVal; _origFogSaved = false; }
        }

        // ---------------- Actions ----------------

        private void RefreshCatalogs()
        {
            try
            {
                _catalogItems.Clear();
                if (ItemDatabase.instance != null && ItemDatabase.instance.items != null)
                {
                    for (int i = 0; i < ItemDatabase.instance.items.Count; i++)
                    {
                        if (ItemDatabase.instance.items[i] != null)
                            _catalogItems.Add(ItemDatabase.instance.items[i]);
                    }
                }
            }
            catch { }
        }

        private string GetItemLabel(ItemInstance it)
        {
            if (it == null) return "<Unknown>";
            try
            {
                if (_mGetLocalizedString == null && it.title != null)
                    _mGetLocalizedString = it.title.GetType().GetMethod("GetLocalizedString", BindingFlags.Public | BindingFlags.Instance, null, Type.EmptyTypes, null);
                if (it.title != null && _mGetLocalizedString != null)
                {
                    string loc = _mGetLocalizedString.Invoke(it.title, null) as string;
                    if (!string.IsNullOrEmpty(loc)) return loc;
                }
            }
            catch { }
            return !string.IsNullOrEmpty(it.itemName) ? it.itemName : it.name;
        }

        private void DoFullHealAndRevive()
        {
            try
            {
                Player pl = Player.localPlayer;
                PlayerCharacter pc = PlayerCharacter.localPlayer;
                if (pl != null)
                {
                    CallM(pl, "SetFullHealth");
                    if (pl.stats != null && pl.stats.maxEnergy != null) CallM(pl, "SetEnergy", StatVal(pl.stats.maxEnergy, 100f));
                }
                if (pc != null && pc.data != null && pc.data.dead) CallM(pc, "Revive");
                _playerStatus = "Healed to full HP & Energy!";
            }
            catch (Exception ex) { _playerStatus = "Heal error: " + ex.Message; }
        }

        private void DoSpeedImpulse(float boost)
        {
            try
            {
                PlayerCharacter pc = PlayerCharacter.localPlayer;
                if (pc == null) { _moveStatus = "Player not active."; return; }
                CallM(pc, "SpeedImpulse", boost);
                _moveStatus = "Added +" + boost.ToString("0") + " speed impulse!";
            }
            catch (Exception ex) { _moveStatus = "Impulse error: " + ex.Message; }
        }

        private void DoSwitchAbility(AbilityKind kind)
        {
            try
            {
                if (kind != AbilityKind.BoardBoost) MetaProgression.Unlock(kind);
                MetaProgression.ActivateAbility(kind);
                _moveStatus = "Unlocked & activated " + kind + "!";
            }
            catch (Exception ex) { _moveStatus = "Ability error: " + ex.Message; }
        }

        private void DoAddSparks(int amt)
        {
            try
            {
                Player pl = Player.localPlayer;
                if (pl != null) CallM(pl, "AddResource", amt, default(EffectSource));
                else GameLoopCLICommands.AddSparks(amt);
                _runStatus = "Added +" + amt + " run Sparks!";
            }
            catch (Exception ex) { _runStatus = "Sparks error: " + ex.Message; }
        }

        private void DoAddMetaCurrency(int amt)
        {
            try
            {
                MetaProgression.AddResource(amt);
                _runStatus = "Added +" + amt + " Meta Anti-Sparks!";
            }
            catch (Exception ex) { _runStatus = "Meta currency error: " + ex.Message; }
        }

        private void DoWarpToPortal()
        {
            try
            {
                PlayerCharacter pc = PlayerCharacter.localPlayer;
                Portal[] portals = UnityEngine.Object.FindObjectsOfType<Portal>();
                if (pc == null || portals == null || portals.Length == 0)
                {
                    _runStatus = "No active Portal found in scene.";
                    return;
                }
                Portal best = portals[0];
                Transform ctr = GetF<Transform>(best, "centre", null);
                Vector3 dest = (ctr != null ? ctr.position : best.transform.position) + Vector3.up * 1.5f;
                pc.transform.position = dest;
                if (pc.refs != null && pc.refs.rig != null)
                {
                    pc.refs.rig.position = dest;
                    pc.refs.rig.linearVelocity = Vector3.forward * 10f;
                }
                _runStatus = "Warped straight to Exit Portal!";
            }
            catch (Exception ex) { _runStatus = "Portal warp error: " + ex.Message; }
        }

        private void DoSkipOrWinLevel()
        {
            try
            {
                if (RunHandler.InRun && GM_Run.instance != null && Player.localPlayer != null)
                {
                    GM_Run.instance.PlayerEnteredPortal(Player.localPlayer);
                    _runStatus = "Completed shard fragment / triggered portal win!";
                }
                else
                {
                    GameLoopCLICommands.SkipLevel();
                    _runStatus = "Triggered SkipLevel()!";
                }
            }
            catch (Exception ex) { _runStatus = "Win level error: " + ex.Message; }
        }

        private void DoKillActiveBoss()
        {
            try
            {
                int hit = 0;
                if (EndBoss.instance != null)
                {
                    EndBoss.instance.hp = 0;
                    EndBoss.instance.CustomWinRun();
                    hit++;
                }
                if (JumperBoss.instance != null && !JumperBoss.instance.dead)
                {
                    JumperBoss.instance.BossDie();
                    hit++;
                }
                if (Challenge_DesertBoss.instance != null)
                {
                    Challenge_DesertBoss.instance.SetHp(0);
                    CallM(Challenge_DesertBoss.instance, "BossDie");
                    hit++;
                }
                if (Challenge_ForestBoss.instance != null)
                {
                    Challenge_ForestBoss.instance.SetHp(0);
                    hit++;
                }
                if (Challenge_SnakeBoss.instance != null)
                {
                    Challenge_SnakeBoss.instance.SetHp(0);
                    CallM(Challenge_SnakeBoss.instance, "BossDie");
                    hit++;
                }
                _runStatus = hit > 0 ? ("Defeated " + hit + " active boss(es)!") : "No boss currently active.";
            }
            catch (Exception ex) { _runStatus = "Boss error: " + ex.Message; }
        }

        private void DoGrantItem(ItemInstance item)
        {
            try
            {
                if (item == null || Player.localPlayer == null)
                {
                    _itemStatus = "Start a run first to receive items.";
                    return;
                }
                CallM(Player.localPlayer, "AddItem", item);
                _itemStatus = "Granted: " + GetItemLabel(item) + "!";
            }
            catch (Exception ex) { _itemStatus = "Item error: " + ex.Message; }
        }

        private void DoUnlockAllProgression()
        {
            try
            {
                PlayerProgress.UnlockAll();
                ItemDatabase.UnlockAndShowAll();
                MetaProgression.Unlock(AbilityKind.Slomo);
                MetaProgression.Unlock(AbilityKind.Grapple);
                MetaProgression.Unlock(AbilityKind.Fly);
                SkinManager.UnlockAllSkins();
                SkinManager.PurchaseAllUnlockedSkins();
                _unlockStatus = "Unlocked ALL Shards, Items, Abilities & Skins!";
            }
            catch (Exception ex) { _unlockStatus = "Unlock error: " + ex.Message; }
        }

        private void DoUnlockAllAchievements()
        {
            try
            {
                int n = 0;
                foreach (Achievements ach in Enum.GetValues(typeof(Achievements)))
                {
                    AchievementHandler.Unlock(ach);
                    n++;
                }
                _unlockStatus = "Unlocked " + n + " Steam/Game achievements!";
            }
            catch (Exception ex) { _unlockStatus = "Ach error: " + ex.Message; }
        }

        // ---------------- World ESP & HUD Overlays ----------------

        private void DrawWorldEsps(float sw, float sh)
        {
            Camera cam = Camera.main;
            PlayerCharacter pc = PlayerCharacter.localPlayer;
            Vector3 myPos = (pc != null) ? pc.transform.position : (cam != null ? cam.transform.position : Vector3.zero);

            if (cam != null)
            {
                if (_espPortals && _cachedPortals != null)
                {
                    for (int i = 0; i < _cachedPortals.Length; i++)
                    {
                        Portal pt = _cachedPortals[i];
                        if (pt == null) continue;
                        Transform ptr = GetF<Transform>(pt, "centre", null);
                        Vector3 pos = ptr != null ? ptr.position : pt.transform.position;
                        DrawPointEsp(cam, sw, sh, myPos, pos, "EXIT PORTAL", new Color(0.20f, 1.0f, 0.58f));
                    }
                }

                if (_espSparks && _cachedSparks != null)
                {
                    int drawn = 0;
                    for (int i = 0; i < _cachedSparks.Length && drawn < 25; i++)
                    {
                        Spark sp = _cachedSparks[i];
                        if (sp == null || !sp.gameObject.activeInHierarchy) continue;
                        float d = Vector3.Distance(myPos, sp.transform.position);
                        if (d > _espMaxDist * 0.6f) continue;
                        DrawPointEsp(cam, sw, sh, myPos, sp.transform.position, "SPARK", new Color(1.0f, 0.85f, 0.25f));
                        drawn++;
                    }
                }

                if (_espBoss)
                {
                    if (JumperBoss.instance != null && !JumperBoss.instance.dead)
                        DrawPointEsp(cam, sw, sh, myPos, JumperBoss.instance.transform.position, "BOSS", new Color(1f, 0.30f, 0.42f));
                    if (Challenge_DesertBoss.instance != null)
                        DrawPointEsp(cam, sw, sh, myPos, Challenge_DesertBoss.instance.transform.position, "DESERT BOSS", new Color(1f, 0.30f, 0.42f));
                    if (Challenge_ForestBoss.instance != null)
                        DrawPointEsp(cam, sw, sh, myPos, Challenge_ForestBoss.instance.transform.position, "FOREST BOSS", new Color(1f, 0.30f, 0.42f));
                    if (Challenge_SnakeBoss.instance != null)
                        DrawPointEsp(cam, sw, sh, myPos, Challenge_SnakeBoss.instance.transform.position, "SNAKE BOSS", new Color(1f, 0.30f, 0.42f));
                }
            }

            if (_showSpeedHud && Event.current.type == EventType.Repaint && pc != null)
            {
                if (_hudStyle == null)
                    _hudStyle = new GUIStyle(GUI.skin.label) { fontSize = 13, fontStyle = FontStyle.Bold, alignment = TextAnchor.MiddleLeft };

                float spd = pc.data != null ? pc.data.velocityMagnitude : 0f;
                float timer = GM_Run.instance != null ? GM_Run.instance.GetCounter() : 0f;
                string txt = string.Format("MARS  |  {0:0.0} m/s", spd);
                if (GM_Run.instance != null) txt += string.Format("  |  {0:0.00}s (S: {1:0.0}s)", timer, GM_Run.instance.GetSRankTime());
                if (_flyHover) txt += "  |  [FLY]";
                if (_smoothLandings) txt += "  |  [SMOOTH]";

                float bw = 370f;
                FillRoundBox(16f, 14f, bw, 28f, 9, new Color(0.027f, 0.027f, 0.055f, 0.82f), GetAccent(0.55f));
                DrawText(28f, 14f, bw - 20f, 28f, txt, Color.white, _hudStyle);
            }
        }

        private void DrawPointEsp(Camera cam, float sw, float sh, Vector3 myPos, Vector3 worldPos, string label, Color col)
        {
            if (Event.current.type != EventType.Repaint) return;
            Vector3 sp = cam.WorldToScreenPoint(worldPos);
            if (sp.z <= 0.1f) return;
            float dist = Vector3.Distance(myPos, worldPos);
            if (dist > _espMaxDist) return;

            float sx = sp.x;
            float sy = Screen.height - sp.y;
            float scale = sw / Mathf.Max(1f, (float)Screen.width);
            sx *= scale; sy *= scale;

            FillRoundBox(sx - 6f, sy - 6f, 12f, 12f, 6, new Color(col.r, col.g, col.b, 0.25f), col);
            DrawText(sx + 10f, sy - 10f, 160f, 20f, label + " [" + Mathf.RoundToInt(dist) + "m]", col, _lblSmallStyle);
        }

        // ---------------- UI Primitives ----------------

        private Texture2D GetRoundedTex(int w, int h, int rad, Color fill, Color border)
        {
            string key = string.Format("{0}_{1}_{2}_{3:F2}_{4:F2}_{5:F2}_{6:F2}_{7:F2}_{8:F2}_{9:F2}_{10:F2}",
                w, h, rad, fill.r, fill.g, fill.b, fill.a, border.r, border.g, border.b, border.a);
            Texture2D tex;
            if (_texCache.TryGetValue(key, out tex) && tex != null) return tex;

            if (_texCache.Count > 180)
            {
                foreach (Texture2D old in _texCache.Values) if (old != null) UnityEngine.Object.Destroy(old);
                _texCache.Clear();
            }

            tex = new Texture2D(w, h, TextureFormat.ARGB32, false);
            tex.wrapMode = TextureWrapMode.Clamp;
            Color[] pix = new Color[w * h];
            float r = Mathf.Min(rad, Mathf.Min(w, h) * 0.5f);

            for (int y = 0; y < h; y++)
            {
                for (int x = 0; x < w; x++)
                {
                    float dx = (x < r) ? (r - x - 0.5f) : (x >= w - r ? x - (w - r) + 0.5f : 0f);
                    float dy = (y < r) ? (r - y - 0.5f) : (y >= h - r ? y - (h - r) + 0.5f : 0f);
                    float dist = (dx > 0f && dy > 0f) ? Mathf.Sqrt(dx * dx + dy * dy) - r : Mathf.Max(
                        Mathf.Max(-x - 0.5f, x - w + 0.5f), Mathf.Max(-y - 0.5f, y - h + 0.5f));
                    float cov = Mathf.Clamp01(0.5f - dist);
                    if (cov <= 0.001f) pix[y * w + x] = Color.clear;
                    else
                    {
                        float bMix = (border.a > 0.01f && dist > -1.35f) ? Mathf.Clamp01((dist + 1.35f) / 1.35f) : 0f;
                        Color c = Color.Lerp(fill, border, bMix * border.a);
                        c.a *= cov;
                        pix[y * w + x] = c;
                    }
                }
            }
            tex.SetPixels(pix);
            tex.Apply();
            _texCache[key] = tex;
            return tex;
        }

        private void FillRoundBox(float x, float y, float w, float h, int rad, Color fill, Color border)
        {
            Texture2D tex = GetRoundedTex(Mathf.Max(4, (int)w), Mathf.Max(4, (int)h), rad, fill, border);
            GUI.DrawTexture(new Rect(x, y, w, h), tex);
        }

        private void EnsureStyles()
        {
            if (_lblStyle != null) return;
            _lblStyle = new GUIStyle(GUI.skin.label) { fontSize = 13, alignment = TextAnchor.MiddleLeft, wordWrap = false };
            _lblBoldStyle = new GUIStyle(GUI.skin.label) { fontSize = 14, fontStyle = FontStyle.Bold, alignment = TextAnchor.MiddleLeft, wordWrap = false };
            _lblSmallStyle = new GUIStyle(GUI.skin.label) { fontSize = 11, alignment = TextAnchor.MiddleLeft, wordWrap = false };
            _lblCenterStyle = new GUIStyle(GUI.skin.label) { fontSize = 12, fontStyle = FontStyle.Bold, alignment = TextAnchor.MiddleCenter, wordWrap = false };
        }

        private void DrawText(float x, float y, float w, float h, string txt, Color col, GUIStyle style)
        {
            if (Event.current.type != EventType.Repaint) return;
            Color prev = style.normal.textColor;
            style.normal.textColor = col;
            GUI.Label(new Rect(x, y, w, h), new GUIContent(txt ?? ""), style);
            style.normal.textColor = prev;
        }

        private bool IsMouseInClip(Vector2 m)
        {
            if (!_inScrollBox) return true;
            return m.x >= 0f && m.x <= _scrollClipW && m.y >= 0f && m.y <= _scrollClipH;
        }

        private void TrackTooltip(Rect r, string tip)
        {
            if (!string.IsNullOrEmpty(tip) && Event.current.type == EventType.Repaint)
            {
                Vector2 m = Event.current.mousePosition;
                if (IsMouseInClip(m) && r.Contains(m))
                {
                    _activeTooltip = tip;
                    _tooltipPos = m + _scrollGroupOffset;
                }
            }
        }

        private void DrawToggleRow(float x, float y, float w, string label, ref bool val, string tip)
        {
            TrackTooltip(new Rect(x, y, w, 24f), tip);
            DrawText(x, y, w - 46f, 22f, label, new Color(0.90f, 0.93f, 0.98f), _lblStyle);
            float swX = x + w - 34f, swY = y + 2f;
            if (val)
            {
                FillRoundBox(swX - 2f, swY - 2f, 38f, 22f, 11, GetAccent(0.24f), Color.clear);
                FillRoundBox(swX, swY, 34f, 18f, 9, GetAccent(0.96f), Color.clear);
                FillRoundBox(swX + 18f, swY + 3f, 12f, 12f, 6, Color.white, Color.clear);
            }
            else
            {
                FillRoundBox(swX, swY, 34f, 18f, 9, new Color(0.05f, 0.045f, 0.095f, _menuAlpha * 0.85f), new Color(0.35f, 0.32f, 0.55f, 0.38f));
                FillRoundBox(swX + 3f, swY + 3f, 12f, 12f, 6, new Color(0.50f, 0.52f, 0.68f, 0.9f), Color.clear);
            }
            if (Event.current.type == EventType.MouseDown && Event.current.button == 0)
            {
                Vector2 m = Event.current.mousePosition;
                if (IsMouseInClip(m) && new Rect(swX - 4f, swY - 4f, 42f, 26f).Contains(m)) { val = !val; Event.current.Use(); }
            }
        }

        private void DrawSliderRow(int id, float x, float y, float w, string label, ref float val, float minV, float maxV, string fmt, string tip)
        {
            TrackTooltip(new Rect(x, y, w, 24f), tip);
            DrawText(x, y, 116f, 22f, label, new Color(0.75f, 0.80f, 0.90f), _lblStyle);
            float sx = x + 120f, sw = w - 174f, sy = y + 8f;
            float t = Mathf.Clamp01((val - minV) / (maxV - minV));
            FillRoundBox(sx, sy, sw, 6f, 3, new Color(0.05f, 0.045f, 0.095f, _menuAlpha * 0.85f), Color.clear);
            if (t > 0.01f) FillRoundBox(sx, sy, Mathf.Max(6f, sw * t), 6f, 3, GetAccent(0.95f), Color.clear);
            float kx = sx + sw * t;
            FillRoundBox(kx - 7f, sy - 4f, 14f, 14f, 7, GetAccent(0.30f), Color.clear);
            FillRoundBox(kx - 5f, sy - 2f, 10f, 10f, 5, Color.white, GetAccent(1f));
            DrawText(sx + sw + 8f, y, 48f, 22f, string.Format(fmt, val), new Color(0.88f, 0.90f, 0.97f), _lblSmallStyle);
            Rect hit = new Rect(sx - 6f, y, sw + 12f, 22f);
            Vector2 m = Event.current.mousePosition;
            if (Event.current.type == EventType.MouseDown && Event.current.button == 0 && IsMouseInClip(m) && hit.Contains(m)) _draggingSliderId = id;
            if (_draggingSliderId == id && (Event.current.type == EventType.MouseDrag || Event.current.type == EventType.MouseDown))
            {
                val = minV + Mathf.Clamp01((m.x - sx) / sw) * (maxV - minV);
                Event.current.Use();
            }
        }

        private bool DrawActionButton(float x, float y, float w, float h, string text, bool highlight, string tip)
        {
            Rect r = new Rect(x, y, w, h);
            TrackTooltip(r, tip);
            Color fill = highlight ? GetAccent(0.32f) : new Color(0.055f, 0.05f, 0.105f, _menuAlpha * 0.82f);
            Color bord = highlight ? GetAccent(0.75f) : new Color(0.34f, 0.32f, 0.54f, _menuAlpha * 0.32f);
            if (highlight) FillRoundBox(x - 1.5f, y - 1.5f, w + 3f, h + 3f, 12, GetAccent(0.18f), Color.clear);
            FillRoundBox(x, y, w, h, 10, fill, bord);
            DrawText(x + 4f, y, w - 8f, h, text, highlight ? Color.white : new Color(0.88f, 0.91f, 0.97f), _lblCenterStyle);
            Vector2 m = Event.current.mousePosition;
            if (Event.current.type == EventType.MouseDown && Event.current.button == 0 && IsMouseInClip(m) && r.Contains(m)) { Event.current.Use(); return true; }
            return false;
        }

        private bool DrawListRowButton(float x, float y, float w, float h, string leftText, string rightText, Color rightCol, bool selected, string tip)
        {
            Rect r = new Rect(x, y, w, h);
            TrackTooltip(r, tip);
            Color fill = selected ? GetAccent(0.22f) : new Color(0.038f, 0.035f, 0.072f, _menuAlpha * 0.84f);
            Color bord = selected ? GetAccent(0.82f) : new Color(0.32f, 0.30f, 0.52f, 0.22f);
            FillRoundBox(x, y, w, h, 8, fill, bord);
            DrawText(x + 10f, y, w - 102f, h, leftText, selected ? Color.white : new Color(0.86f, 0.89f, 0.96f), _lblSmallStyle);
            DrawText(x + w - 92f, y, 82f, h, rightText, rightCol, _lblSmallStyle);
            Vector2 m = Event.current.mousePosition;
            if (Event.current.type == EventType.MouseDown && Event.current.button == 0 && IsMouseInClip(m) && r.Contains(m)) { Event.current.Use(); return true; }
            return false;
        }

        private void DrawInfoBox(float x, float y, float w, float h, string line1, string line2, Color accentCol)
        {
            FillRoundBox(x, y, w, h, 10, new Color(0.038f, 0.035f, 0.072f, _menuAlpha * 0.88f), new Color(0.34f, 0.32f, 0.54f, 0.25f));
            DrawText(x + 12f, y + 6f, w - 24f, 20f, line1, accentCol, _lblBoldStyle);
            if (!string.IsNullOrEmpty(line2)) DrawText(x + 12f, y + 26f, w - 24f, 18f, line2, new Color(0.75f, 0.80f, 0.90f), _lblSmallStyle);
        }

        private float BeginScrollBox(int id, float x, float y, float w, float h, float contentH)
        {
            float curY;
            if (!_scrollOffsets.TryGetValue(id, out curY)) curY = 0f;
            float maxScroll = Mathf.Max(0f, contentH - h);
            curY = Mathf.Clamp(curY, 0f, maxScroll);
            Rect viewRect = new Rect(x, y, w, h);
            if (maxScroll > 0f)
            {
                if (Event.current.type == EventType.ScrollWheel && viewRect.Contains(Event.current.mousePosition))
                {
                    curY = Mathf.Clamp(curY + Event.current.delta.y * 24f, 0f, maxScroll);
                    Event.current.Use();
                }
                float trackX = x + w - 6f;
                float thumbH = Mathf.Max(26f, h * (h / contentH));
                float thumbY = y + (curY / maxScroll) * (h - thumbH);
                if (Event.current.type == EventType.MouseDown && Event.current.button == 0 && new Rect(trackX - 4f, y, 14f, h).Contains(Event.current.mousePosition))
                {
                    _draggingScrollId = id;
                    _scrollDragGrabOffset = Event.current.mousePosition.y - thumbY;
                    Event.current.Use();
                }
                if (_draggingScrollId == id && Event.current.type == EventType.MouseDrag)
                {
                    float frac = Mathf.Clamp01((Event.current.mousePosition.y - _scrollDragGrabOffset - y) / Mathf.Max(1f, h - thumbH));
                    curY = frac * maxScroll;
                    Event.current.Use();
                }
                FillRoundBox(trackX, y + 2f, 4f, h - 4f, 2, new Color(0.10f, 0.09f, 0.18f, 0.65f), Color.clear);
                FillRoundBox(trackX, thumbY, 4f, thumbH, 2, GetAccent(0.85f), Color.clear);
            }
            _scrollOffsets[id] = curY;
            float innerW = w - (maxScroll > 0f ? 10f : 0f);
            _inScrollBox = true; _scrollGroupOffset = new Vector2(x, y); _scrollClipW = innerW; _scrollClipH = h;
            GUI.BeginGroup(new Rect(x, y, innerW, h));
            return curY;
        }

        private void EndScrollBox() { GUI.EndGroup(); _inScrollBox = false; _scrollGroupOffset = Vector2.zero; }

        private void DrawCard(float x, float y, float w, float h)
        {
            FillRoundBox(x, y, w, h, 18, new Color(0.063f, 0.059f, 0.102f, _menuAlpha * 0.65f), new Color(1f, 1f, 1f, 0.07f));
            GUI.color = new Color(1f, 1f, 1f, 0.06f);
            GUI.DrawTexture(new Rect(x + 16f, y + 36f, w - 32f, 1f), _whiteTex);
            GUI.color = Color.white;
        }

        private void DrawTooltipOverlay(float vw, float vh)
        {
            if (string.IsNullOrEmpty(_activeTooltip) || Event.current.type != EventType.Repaint) return;
            Vector2 sz = _lblSmallStyle.CalcSize(new GUIContent(_activeTooltip));
            float tw = Mathf.Min(360f, sz.x + 22f), th = 28f;
            float tx = Mathf.Clamp(_tooltipPos.x + 14f, 6f, Mathf.Max(6f, vw - tw - 6f));
            float ty = Mathf.Clamp(_tooltipPos.y + 18f, 6f, Mathf.Max(6f, vh - th - 6f));
            FillRoundBox(tx, ty, tw, th, 8, new Color(0.02f, 0.018f, 0.042f, 0.96f), GetAccent(0.85f));
            DrawText(tx + 10f, ty, tw - 20f, th, _activeTooltip, Color.white, _lblSmallStyle);
        }

        // ---------------- Main OnGUI ----------------

        private void OnGUI()
        {
            try { OnGUIInner(); }
            catch (Exception ex) { MarsLog.WriteErrorOnce("OnGUI", ex); }
        }

        private void OnGUIInner()
        {
            EnsureStyles();

            float uiScale = Mathf.Clamp(_uiScaleMult, 0.70f, 1.50f);
            Matrix4x4 prevMatrix = GUI.matrix;
            GUI.matrix = Matrix4x4.Scale(new Vector3(uiScale, uiScale, 1f));
            float vw = Screen.width / uiScale;
            float vh = Screen.height / uiScale;

            DrawWorldEsps(vw, vh);

            if (_rebindingSlot >= 0 && Event.current.type == EventType.KeyDown && Event.current.keyCode != KeyCode.None)
            {
                KeyCode kc = Event.current.keyCode;
                if (kc != KeyCode.Escape)
                {
                    if (_rebindingSlot == 0) _keyMenu = kc;
                    else if (_rebindingSlot == 1) _keySpeedImpulse = kc;
                    else if (_rebindingSlot == 2) _keyFlyHover = kc;
                    else if (_rebindingSlot == 3) _keyPortalWarp = kc;
                    else if (_rebindingSlot == 4) _keyUnload = kc;
                }
                _rebindingSlot = -1;
                Event.current.Use();
            }

            if (!_menuOpen) { GUI.matrix = prevMatrix; return; }

            ForceCursorUnlocked();
            _inScrollBox = false;
            _scrollGroupOffset = Vector2.zero;

            if (Event.current.type == EventType.MouseUp) { _draggingWin = false; _draggingSliderId = 0; _draggingScrollId = 0; }
            _activeTooltip = null;
            _winRect.x = Mathf.Clamp(_winRect.x, 0f, Mathf.Max(0f, vw - _winRect.width));
            _winRect.y = Mathf.Clamp(_winRect.y, 0f, Mathf.Max(0f, vh - _winRect.height));
            float wx = _winRect.x, wy = _winRect.y, ww = _winRect.width, wh = _winRect.height;

            FillRoundBox(wx - 5f, wy - 5f, ww + 10f, wh + 10f, 26, GetAccent(0.07f), Color.clear);
            FillRoundBox(wx, wy, ww, wh, 22, new Color(0.027f, 0.027f, 0.051f, _menuAlpha), new Color(1f, 1f, 1f, 0.09f));
            FillRoundBox(wx, wy, SideW, wh, 22, new Color(0.016f, 0.016f, 0.035f, Mathf.Min(0.95f, _menuAlpha + 0.06f)), Color.clear);
            GUI.color = new Color(1f, 1f, 1f, 0.06f);
            GUI.DrawTexture(new Rect(wx + SideW, wy + 14f, 1f, wh - 28f), _whiteTex);
            GUI.color = Color.white;

            for (int i = 0; i < 32; i++)
            {
                GUI.color = GetAccent(_stars[i].Alpha * _menuAlpha);
                GUI.DrawTexture(new Rect(wx + _stars[i].X, wy + _stars[i].Y, _stars[i].Size, _stars[i].Size), _whiteTex);
            }
            GUI.color = Color.white;

            DrawMarsB1Logo(wx + SideW * 0.5f, wy + 32f, 44f);
            DrawText(wx, wy + 56f, SideW, 22f, "M A R S", Color.white, _lblCenterStyle);
            DrawText(wx, wy + 75f, SideW, 18f, "HASTE EDITION", new Color(0.54f, 0.58f, 0.72f), _lblCenterStyle);

            string[] tabNames = new string[] { "Player", "Movement", "Run & Boss", "Items & Meta", "Visuals", "Config" };
            for (int t = 0; t < tabNames.Length; t++)
            {
                float ty = wy + 112f + t * 40f;
                bool active = (_tab == t);
                if (active)
                {
                    FillRoundBox(wx + 12f, ty, SideW - 24f, 34f, 11, GetAccent(0.16f), Color.clear);
                    FillRoundBox(wx + 12f, ty + 7f, 3.5f, 20f, 2, GetAccent(1f), Color.clear);
                    FillRoundBox(wx + 23f, ty + 14f, 6f, 6f, 3, GetAccent(1f), Color.clear);
                    DrawText(wx + 37f, ty, SideW - 48f, 34f, tabNames[t], Color.white, _lblBoldStyle);
                }
                else
                {
                    FillRoundBox(wx + 24f, ty + 14f, 5f, 5f, 2, new Color(0.40f, 0.38f, 0.56f), Color.clear);
                    DrawText(wx + 37f, ty, SideW - 48f, 34f, tabNames[t], new Color(0.60f, 0.62f, 0.76f), _lblStyle);
                }
                if (Event.current.type == EventType.MouseDown && Event.current.button == 0 && new Rect(wx + 12f, ty, SideW - 24f, 34f).Contains(Event.current.mousePosition))
                {
                    _tab = t; RefreshCatalogs(); Event.current.Use();
                }
            }

            DrawText(wx + 16f, wy + wh - 32f, SideW - 32f, 20f, "Attached · [" + _keyMenu + "] Menu", new Color(0.15f, 0.90f, 0.55f), _lblSmallStyle);

            float contentX = wx + SideW + 22f;
            DrawText(contentX, wy + 18f, 360f, 26f, "MARS  ·  " + tabNames[Mathf.Clamp(_tab, 0, tabNames.Length - 1)], Color.white, _lblBoldStyle);
            DrawText(contentX, wy + 40f, 390f, 18f, "Obsidian Frosted Glass · " + Themes[_themeIdx].Name, new Color(0.55f, 0.60f, 0.74f), _lblSmallStyle);

            float swStartX = wx + ww - 295f;
            for (int i = 0; i < Themes.Length; i++)
            {
                float sx = swStartX + i * 24f, sy = wy + 24f;
                Color sc = (i == 9) ? GetAccent(1f) : new Color(Themes[i].R, Themes[i].G, Themes[i].B, 1f);
                FillRoundBox(sx, sy, 14f, 14f, 7, sc, (_themeIdx == i) ? Color.white : Color.clear);
                if (Event.current.type == EventType.MouseDown && Event.current.button == 0 && new Rect(sx - 3f, sy - 3f, 20f, 20f).Contains(Event.current.mousePosition))
                {
                    _themeIdx = i; SaveSyncedTheme(); Event.current.Use();
                }
            }

            FillRoundBox(wx + ww - 42f, wy + 18f, 26f, 26f, 9, new Color(0.055f, 0.05f, 0.105f, _menuAlpha * 0.82f), new Color(0.34f, 0.32f, 0.54f, 0.35f));
            DrawText(wx + ww - 42f, wy + 18f, 26f, 26f, "X", Color.white, _lblCenterStyle);
            if (Event.current.type == EventType.MouseDown && Event.current.button == 0 && new Rect(wx + ww - 42f, wy + 18f, 26f, 26f).Contains(Event.current.mousePosition))
            {
                _menuOpen = false; RestoreGameCursor(); Event.current.Use();
            }

            if (Event.current.type == EventType.MouseDown && Event.current.button == 0 && new Rect(wx, wy, ww, TopBarH).Contains(Event.current.mousePosition))
            {
                _draggingWin = true; _dragOffset = Event.current.mousePosition - new Vector2(wx, wy); Event.current.Use();
            }
            if (_draggingWin && Event.current.type == EventType.MouseDrag)
            {
                Vector2 np = Event.current.mousePosition - _dragOffset;
                _winRect.x = Mathf.Clamp(np.x, 0f, Mathf.Max(0f, vw - ww));
                _winRect.y = Mathf.Clamp(np.y, 0f, Mathf.Max(0f, vh - wh));
            }

            float cardW = (ww - SideW - 60f) * 0.5f;
            float card1X = contentX, card2X = contentX + cardW + 18f;
            float cardY = wy + TopBarH + 14f, cardH = wh - TopBarH - 28f;
            DrawCard(card1X, cardY, cardW, cardH);
            DrawCard(card2X, cardY, cardW, cardH);

            if (_tab == 0) DrawTabPlayer(card1X, card2X, cardY, cardW, cardH);
            else if (_tab == 1) DrawTabMovement(card1X, card2X, cardY, cardW, cardH);
            else if (_tab == 2) DrawTabRunAndBoss(card1X, card2X, cardY, cardW, cardH);
            else if (_tab == 3) DrawTabItemsAndUnlocks(card1X, card2X, cardY, cardW, cardH);
            else if (_tab == 4) DrawTabVisuals(card1X, card2X, cardY, cardW, cardH);
            else if (_tab == 5) DrawTabConfig(card1X, card2X, cardY, cardW, cardH);

            DrawTooltipOverlay(vw, vh);
            GUI.matrix = prevMatrix;
        }

        // ---------------- Tabs ----------------

        private void DrawTabPlayer(float c1x, float c2x, float cy, float cw, float ch)
        {
            DrawText(c1x + 18f, cy + 10f, cw - 36f, 22f, "Survival & Smooth Landings", Color.white, _lblBoldStyle);
            DrawText(c2x + 18f, cy + 10f, cw - 36f, 22f, "Live Runner Stats & Energy", Color.white, _lblBoldStyle);
            float bw = cw - 32f, hw = (bw - 8f) * 0.5f;

            DrawToggleRow(c1x + 16f, cy + 48f, bw, "God Mode (No Damage / Void Save)", ref _godMode, "Blocks all damage & death triggers and saves you from void falls.");
            DrawToggleRow(c1x + 16f, cy + 76f, bw, "Auto-Revive on Knockout", ref _autoRevive, "Automatically revives if knocked down.");
            DrawToggleRow(c1x + 16f, cy + 104f, bw, "Disable Collapse Wall & Screen FX", ref _disableCollapse, "Freezes LevelDeath chase wall, red vignette, and warning audio.");

            DrawToggleRow(c1x + 16f, cy + 142f, bw, "Smooth Perfect Landings (No Slowdown)", ref _smoothLandings, "Projects fall speed smoothly tangent along slope with 0% speed loss, zero stumble & Perfect score!");
            DrawSliderRow(1, c1x + 16f, cy + 170f, bw, "Landing Keep", ref _smoothBoostMult, 1.00f, 1.30f, "{0:0.00}x", "Momentum multiplier preserved/gained on every smooth touchdown (1.00x = pure lossless glide).");
            DrawToggleRow(c1x + 16f, cy + 198f, bw, "Perfect Landing Score Only (Vanilla Physics)", ref _perfectLandings, "Forces Perfect landing grade while keeping original downhill physics angle.");
            DrawToggleRow(c1x + 16f, cy + 226f, bw, "Ignore Obstacles / Zero Knockdown", ref _noObstacleSlow, "Maxes speed-loss resistance so hitting props doesn't stumble you.");

            DrawToggleRow(c1x + 16f, cy + 264f, bw, "Infinite Energy", ref _infEnergy, "Stops UseEnergy drain and keeps your energy bar full.");
            DrawToggleRow(c1x + 16f, cy + 292f, bw, "Zero Item Cooldowns", ref _zeroCooldowns, "Instantly refreshes cooldowns on all active equipped items.");

            if (DrawActionButton(c1x + 16f, cy + 332f, hw, 32f, "FULL HEAL + REVIVE", true, "Restores full HP, energy, and revives player.")) DoFullHealAndRevive();
            if (DrawActionButton(c1x + 16f + hw + 8f, cy + 332f, hw, 32f, "+1 RUN LIFE", false, "Adds +1 extra life to your current run."))
            {
                try { if (Player.localPlayer != null) { Player.localPlayer.EditLives(1); _playerStatus = "Added +1 life!"; } } catch { }
            }
            DrawText(c1x + 16f, cy + ch - 30f, bw, 20f, _playerStatus, GetAccent(1f), _lblSmallStyle);

            // Right card: Live Runner Info & Quick Boost
            Player pl = Player.localPlayer;
            PlayerCharacter pc = PlayerCharacter.localPlayer;
            string line1 = pc != null ? string.Format("Speed: {0:0.0} m/s  |  Grounded: {1}", pc.data != null ? pc.data.velocityMagnitude : 0f, pc.data != null && pc.data.isGrounded ? "Yes" : "Air") : "Not in active run";
            string line2 = (pl != null && pl.data != null) ? string.Format("HP: {0:0}%  |  Lives: {1}  |  Sparks: {2:0}", (pl.GetMaxHealth() > 0f ? (pl.data.currentHealth / pl.GetMaxHealth()) : 1f) * 100f, pl.data.lives, pl.data.resource) : ("Scene: " + SceneManager.GetActiveScene().name);
            DrawInfoBox(c2x + 16f, cy + 48f, bw, 52f, line1, line2, new Color(0.20f, 0.94f, 0.58f));

            DrawSliderRow(2, c2x + 16f, cy + 118f, bw, "Boost Impulse", ref _impulseAmount, 15f, 150f, "+{0:0}", "Amount of forward speed added when hitting the Speed Burst hotkey.");
            if (DrawActionButton(c2x + 16f, cy + 154f, bw, 36f, "INSTANT SPEED IMPULSE [" + _keySpeedImpulse + "]", true, "Launches your runner forward instantaneously.")) DoSpeedImpulse(_impulseAmount);

            float tw = (bw - 8f) * 0.5f;
            if (DrawActionButton(c2x + 16f, cy + 204f, tw, 32f, "OPEN HUB META SHOP", false, "Opens Haste MetaProgression UI anywhere."))
            {
                try { MetaProgression.OpenUI(); } catch { }
            }
            if (DrawActionButton(c2x + 16f + tw + 8f, cy + 204f, tw, 32f, "OPEN SKIN WARDROBE", false, "Opens SkinManager outfit picker anywhere."))
            {
                try { SkinManager.OpenSkinSelection(); } catch { }
            }

            if (DrawActionButton(c2x + 16f, cy + 252f, bw, 32f, "SAFE RESET TO CLEAN RUN STATE", false, "Resets god-mode/collapse toggles off quickly without unloading."))
            {
                _godMode = false; _disableCollapse = false; _flyHover = false; RestoreFlyGravity();
                _playerStatus = "Restored clean survival state.";
            }
        }

        private void DrawTabMovement(float c1x, float c2x, float cy, float cw, float ch)
        {
            DrawText(c1x + 18f, cy + 10f, cw - 36f, 22f, "Abilities & Free Flight", Color.white, _lblBoldStyle);
            DrawText(c2x + 18f, cy + 10f, cw - 36f, 22f, "Live Physics & Stat Multipliers", Color.white, _lblBoldStyle);
            float bw = cw - 32f, hw = (bw - 8f) * 0.5f;

            DrawText(c1x + 16f, cy + 46f, bw, 20f, "Instant Hot-Swap Active Ability (Auto-Unlocks)", new Color(0.75f, 0.80f, 0.90f), _lblSmallStyle);
            if (DrawActionButton(c1x + 16f, cy + 70f, hw, 30f, "BOARD BOOST", false, "Equips Courier's Board Boost ability.")) DoSwitchAbility(AbilityKind.BoardBoost);
            if (DrawActionButton(c1x + 16f + hw + 8f, cy + 70f, hw, 30f, "SLOMO", false, "Unlocks & equips time-slow Slomo ability.")) DoSwitchAbility(AbilityKind.Slomo);
            if (DrawActionButton(c1x + 16f, cy + 106f, hw, 30f, "GRAPPLE", false, "Unlocks & equips Grappling Hook ability.")) DoSwitchAbility(AbilityKind.Grapple);
            if (DrawActionButton(c1x + 16f + hw + 8f, cy + 106f, hw, 30f, "FLY", true, "Unlocks & equips Sage Cowl Fly ability.")) DoSwitchAbility(AbilityKind.Fly);

            DrawToggleRow(c1x + 16f, cy + 150f, bw, "Infinite Fly Ability (0 Cost / 0 Cooldown)", ref _infFlyAbility, "Makes the native Fly ability drain zero energy with zero cooldown.");
            DrawToggleRow(c1x + 16f, cy + 178f, bw, "Infinite Slomo Ability (0 Drain)", ref _infSlomoAbility, "Lets you hold Slomo forever with zero energy drain.");
            DrawSliderRow(3, c1x + 16f, cy + 206f, bw, "Slomo Time", ref _slomoScale, 0.10f, 0.95f, "{0:0.00}x", "Custom time slowdown factor when using Slomo.");

            bool prevFly = _flyHover;
            DrawToggleRow(c1x + 16f, cy + 248f, bw, "Free Flight Hover Mode [" + _keyFlyHover + "]", ref _flyHover, "WASD + Space/Ctrl flight toward camera; Shift for 2x turbo.");
            if (prevFly && !_flyHover) RestoreFlyGravity();
            DrawSliderRow(4, c1x + 16f, cy + 276f, bw, "Fly Speed", ref _flyHoverSpeed, 20f, 300f, "{0:0} m/s", "Base movement speed in Free Flight mode.");

            DrawText(c1x + 16f, cy + ch - 30f, bw, 20f, _moveStatus, GetAccent(1f), _lblSmallStyle);

            // Right card: PlayerStats Multipliers
            DrawSliderRow(5, c2x + 16f, cy + 50f, bw, "Run Speed", ref _runSpeedMult, 0.50f, 4.00f, "{0:0.00}x", "Scales ground run speed stat.");
            DrawSliderRow(6, c2x + 16f, cy + 84f, bw, "Air Speed", ref _airSpeedMult, 0.50f, 4.00f, "{0:0.00}x", "Scales airborne acceleration speed.");
            DrawSliderRow(7, c2x + 16f, cy + 118f, bw, "Turn Control", ref _turnSpeedMult, 0.50f, 4.00f, "{0:0.00}x", "Scales air & ground steering responsiveness.");
            DrawSliderRow(8, c2x + 16f, cy + 152f, bw, "Boost Power", ref _boostMult, 0.50f, 4.00f, "{0:0.00}x", "Scales boost stat multiplier.");
            DrawSliderRow(9, c2x + 16f, cy + 186f, bw, "Gravity", ref _gravityMult, 0.15f, 2.50f, "{0:0.00}x", "Lower = floaty low-gravity jumps; higher = snappy.");
            DrawSliderRow(10, c2x + 16f, cy + 220f, bw, "Fast-Fall", ref _fastFallMult, 0.50f, 4.00f, "{0:0.00}x", "Scales dive speed while holding Fast-Fall.");

            if (DrawActionButton(c2x + 16f, cy + 266f, hw, 32f, "SONIC PRESET (1.8x)", true, "Sets crisp high-speed + high turn control preset."))
            {
                _runSpeedMult = 1.80f; _airSpeedMult = 1.60f; _turnSpeedMult = 1.80f; _boostMult = 1.50f; _smoothLandings = true;
                _moveStatus = "Applied Sonic Glide preset!";
            }
            if (DrawActionButton(c2x + 16f + hw + 8f, cy + 266f, hw, 32f, "MOON GRAVITY", false, "Low-gravity float preset."))
            {
                _gravityMult = 0.45f; _airSpeedMult = 1.50f; _smoothLandings = true;
                _moveStatus = "Applied Moon Gravity preset!";
            }
            if (DrawActionButton(c2x + 16f, cy + 308f, bw, 32f, "RESET ALL PHYSICS SLIDERS (1.00x)", false, "Restores all PlayerStat multipliers back to 1.00x."))
            {
                _runSpeedMult = 1f; _airSpeedMult = 1f; _turnSpeedMult = 1f; _boostMult = 1f; _gravityMult = 1f; _fastFallMult = 1f;
                ResetAllPlayerStatFactors();
                _moveStatus = "Reset all physics sliders to vanilla 1.00x.";
            }
        }

        private void DrawTabRunAndBoss(float c1x, float c2x, float cy, float cw, float ch)
        {
            DrawText(c1x + 18f, cy + 10f, cw - 36f, 22f, "Sparks, Shop & Currency", Color.white, _lblBoldStyle);
            DrawText(c2x + 18f, cy + 10f, cw - 36f, 22f, "Portals, Shards & Bosses", Color.white, _lblBoldStyle);
            float bw = cw - 32f, hw = (bw - 8f) * 0.5f, qw = (bw - 12f) * 0.25f;

            DrawText(c1x + 16f, cy + 48f, bw, 20f, "Add Run Sparks (Shop / Health Currency)", new Color(0.75f, 0.80f, 0.90f), _lblSmallStyle);
            if (DrawActionButton(c1x + 16f, cy + 70f, qw, 30f, "+100", false, "Adds 100 run Sparks.")) DoAddSparks(100);
            if (DrawActionButton(c1x + 16f + qw + 4f, cy + 70f, qw, 30f, "+500", false, "Adds 500 run Sparks.")) DoAddSparks(500);
            if (DrawActionButton(c1x + 16f + (qw + 4f) * 2f, cy + 70f, qw, 30f, "+2,500", true, "Adds 2,500 run Sparks.")) DoAddSparks(2500);
            if (DrawActionButton(c1x + 16f + (qw + 4f) * 3f, cy + 70f, qw, 30f, "+50K", true, "Adds 50,000 run Sparks.")) DoAddSparks(50000);

            DrawText(c1x + 16f, cy + 114f, bw, 20f, "Add Hub Anti-Sparks (Permanent Meta Currency)", new Color(0.75f, 0.80f, 0.90f), _lblSmallStyle);
            if (DrawActionButton(c1x + 16f, cy + 136f, qw, 30f, "+100", false, "Adds 100 MetaProgression Anti-Sparks.")) DoAddMetaCurrency(100);
            if (DrawActionButton(c1x + 16f + qw + 4f, cy + 136f, qw, 30f, "+500", false, "Adds 500 Meta Anti-Sparks.")) DoAddMetaCurrency(500);
            if (DrawActionButton(c1x + 16f + (qw + 4f) * 2f, cy + 136f, qw, 30f, "+5,000", true, "Adds 5,000 Meta Anti-Sparks.")) DoAddMetaCurrency(5000);
            if (DrawActionButton(c1x + 16f + (qw + 4f) * 3f, cy + 136f, qw, 30f, "+50K", true, "Adds 50,000 Meta Anti-Sparks.")) DoAddMetaCurrency(50000);

            DrawSliderRow(11, c1x + 16f, cy + 184f, bw, "Spark Magnet", ref _sparkPickupMult, 1.0f, 20.0f, "{0:0.0}x", "Scales spark pickup vacuum radius up to 20x!");
            DrawSliderRow(12, c1x + 16f, cy + 218f, bw, "Spark Mult", ref _sparkRewardMult, 1.0f, 15.0f, "{0:0.0}x", "Scales spark reward value multiplier.");
            DrawToggleRow(c1x + 16f, cy + 258f, bw, "Free Shop (0 Price & Free Rerolls)", ref _freeShop, "Sets itemPriceMultiplier = 0 and rerollCost = 0 in shop.");
            DrawToggleRow(c1x + 16f, cy + 288f, bw, "Freeze S-Rank Level Timer", ref _freezeSRankTimer, "Pins GM_Run level timer near 0.01s for guaranteed S-Rank.");

            if (DrawActionButton(c1x + 16f, cy + 328f, bw, 32f, "FREE REROLL SHOP NOW", false, "Refreshes shop items immediately."))
            {
                try { if (ShopItemHandler.Instance != null) { ShopItemHandler.Instance.Reroll(); _runStatus = "Shop rerolled!"; } } catch { }
            }

            DrawText(c1x + 16f, cy + ch - 30f, bw, 20f, _runStatus, GetAccent(1f), _lblSmallStyle);

            // Right card: Portals, Shards & Bosses
            if (DrawActionButton(c2x + 16f, cy + 48f, bw, 36f, "TELEPORT TO EXIT PORTAL [" + _keyPortalWarp + "]", true, "Warps runner straight to the active shard exit portal.")) DoWarpToPortal();
            if (DrawActionButton(c2x + 16f, cy + 92f, hw, 32f, "SKIP / WIN LEVEL", true, "Completes the current fragment immediately.")) DoSkipOrWinLevel();
            if (DrawActionButton(c2x + 16f + hw + 8f, cy + 92f, hw, 32f, "INSTANT WIN RUN", false, "Calls RunHandler.WinRun() to finish entire shard."))
            {
                try { RunHandler.WinRun(false, 0.25f); _runStatus = "Triggered WinRun!"; } catch (Exception ex) { _runStatus = ex.Message; }
            }
            if (DrawActionButton(c2x + 16f, cy + 132f, bw, 34f, "INSTANT KILL ACTIVE BOSS", true, "Destroys EndBoss, Jumper, Desert, Forest or Snake Boss immediately.")) DoKillActiveBoss();

            DrawText(c2x + 16f, cy + 180f, bw, 20f, "Launch Any World Shard Directly", new Color(0.75f, 0.80f, 0.90f), _lblSmallStyle);
            float fShard = (float)_shardTarget;
            DrawSliderRow(13, c2x + 16f, cy + 206f, bw, "Target Shard", ref fShard, 1f, 10f, "Shard #{0:0}", "Pick Shard ID 1-10 to launch.");
            _shardTarget = Mathf.RoundToInt(fShard);
            if (DrawActionButton(c2x + 16f, cy + 244f, hw, 32f, "LAUNCH SHARD #" + _shardTarget, false, "Starts the selected Shard run cleanly."))
            {
                try { WorldShard.PlayShard(_shardTarget); _runStatus = "Launching Shard #" + _shardTarget + "..."; }
                catch (Exception ex) { _runStatus = "Shard error: " + ex.Message; }
            }
            if (DrawActionButton(c2x + 16f + hw + 8f, cy + 244f, hw, 32f, "UNLOCK SHARD #" + _shardTarget, false, "Marks selected Shard unlocked in PlayerProgress."))
            {
                try { PlayerProgress.UnlockToShard(_shardTarget); _runStatus = "Unlocked up to Shard #" + _shardTarget + "!"; }
                catch (Exception ex) { _runStatus = ex.Message; }
            }
            if (DrawActionButton(c2x + 16f, cy + 286f, bw, 30f, "FORCE RETURN TO HUB WORLD", false, "Transitions safely back to the Hub."))
            {
                try { RunHandler.TransitionToHub(); } catch { }
            }
        }

        private void DrawTabItemsAndUnlocks(float c1x, float c2x, float cy, float cw, float ch)
        {
            DrawText(c1x + 18f, cy + 10f, cw - 36f, 22f, "Item Spawner (" + _catalogItems.Count + ")", Color.white, _lblBoldStyle);
            DrawText(c2x + 18f, cy + 10f, cw - 36f, 22f, "Permanent Meta & Account Unlocks", Color.white, _lblBoldStyle);
            float bw = cw - 32f, fw = (bw - 12f) / 4f;

            string[] fNames = { "All", "Active", "Passive", "Major" };
            for (int f = 0; f < 4; f++)
            {
                if (DrawActionButton(c1x + 16f + f * (fw + 4f), cy + 46f, fw, 26f, fNames[f], _itemFilter == f, "Filter items by category."))
                    _itemFilter = f;
            }

            List<ItemInstance> filtered = new List<ItemInstance>();
            for (int i = 0; i < _catalogItems.Count; i++)
            {
                ItemInstance it = _catalogItems[i];
                if (it == null) continue;
                bool isActive = (it.triggerType == ItemTriggerType.Active);
                if (_itemFilter == 1 && !isActive) continue;
                if (_itemFilter == 2 && isActive) continue;
                if (_itemFilter == 3 && it.minorItem) continue;
                filtered.Add(it);
            }

            float listY = cy + 80f, listH = ch - 156f;
            float sy = BeginScrollBox(301, c1x + 14f, listY, cw - 28f, listH, Mathf.Max(listH, filtered.Count * 30f));
            float rw = _scrollClipW - 4f;
            for (int i = 0; i < filtered.Count; i++)
            {
                float ry = i * 30f - sy;
                if (ry < -30f || ry > listH) continue;
                ItemInstance it = filtered[i];
                string nm = GetItemLabel(it);
                string tag = it.triggerType == ItemTriggerType.Active ? "[ACT]" : it.rarity.ToString().ToUpper();
                if (DrawListRowButton(2f, ry, rw, 26f, nm, tag, it.minorItem ? new Color(0.75f, 0.80f, 0.90f) : GetAccent(1f), false, "Click to grant +1 stack to your runner immediately!"))
                    DoGrantItem(it);
            }
            EndScrollBox();

            float hw = (bw - 8f) * 0.5f;
            if (DrawActionButton(c1x + 16f, cy + ch - 68f, hw, 30f, "OPEN GIVE ITEM UI", false, "Opens Haste's built-in developer item picker."))
            {
                try { ItemDatabase.OpenUIGiveItem(); } catch { }
            }
            if (DrawActionButton(c1x + 16f + hw + 8f, cy + ch - 68f, hw, 30f, "RANDOM ITEM DROP", true, "Grants a random item from ItemDatabase."))
            {
                if (filtered.Count > 0) DoGrantItem(filtered[UnityEngine.Random.Range(0, filtered.Count)]);
            }
            DrawText(c1x + 16f, cy + ch - 30f, bw, 20f, _itemStatus, GetAccent(1f), _lblSmallStyle);

            // Right card: Permanent Unlocks
            DrawInfoBox(c2x + 16f, cy + 48f, bw, 52f, "Permanent Profile Progression", "Writes cleanly through Haste's FactSystem & SaveSystem.", new Color(0.98f, 0.78f, 0.22f));

            if (DrawActionButton(c2x + 16f, cy + 114f, bw, 38f, "UNLOCK EVERYTHING (SHARDS + ITEMS + ABILITIES + SKINS)", true, "Unlocks all Shards, reveals/unlocks all Items, Abilities & Skins.")) DoUnlockAllProgression();

            if (DrawActionButton(c2x + 16f, cy + 166f, hw, 30f, "UNLOCK ALL SHARDS", false, "Unlocks all world shards 1-10."))
            {
                try { PlayerProgress.UnlockAll(); _unlockStatus = "All Shards unlocked!"; } catch (Exception ex) { _unlockStatus = ex.Message; }
            }
            if (DrawActionButton(c2x + 16f + hw + 8f, cy + 166f, hw, 30f, "UNLOCK ALL ITEMS", false, "Unlocks & reveals all items in ItemDatabase."))
            {
                try { ItemDatabase.UnlockAndShowAll(); _unlockStatus = "All Items unlocked!"; } catch (Exception ex) { _unlockStatus = ex.Message; }
            }
            if (DrawActionButton(c2x + 16f, cy + 204f, hw, 30f, "UNLOCK ALL ABILITIES", false, "Unlocks Slomo, Grapple & Fly."))
            {
                try { MetaProgression.Unlock(AbilityKind.Slomo); MetaProgression.Unlock(AbilityKind.Grapple); MetaProgression.Unlock(AbilityKind.Fly); _unlockStatus = "All Abilities unlocked!"; } catch (Exception ex) { _unlockStatus = ex.Message; }
            }
            if (DrawActionButton(c2x + 16f + hw + 8f, cy + 204f, hw, 30f, "UNLOCK ALL SKINS", false, "Unlocks and purchases every outfit in SkinManager."))
            {
                try { SkinManager.UnlockAllSkins(); SkinManager.PurchaseAllUnlockedSkins(); _unlockStatus = "All Skins unlocked & equipped-ready!"; } catch (Exception ex) { _unlockStatus = ex.Message; }
            }

            if (DrawActionButton(c2x + 16f, cy + 250f, bw, 32f, "UNLOCK ALL 30 ACHIEVEMENTS", false, "Calls AchievementHandler.Unlock for every Haste achievement.")) DoUnlockAllAchievements();
            if (DrawActionButton(c2x + 16f, cy + 292f, bw, 30f, "FORCE SAVE PROFILE NOW", false, "Calls SaveSystem.Save() to flush progress to disk."))
            {
                try { SaveSystem.Save(); _unlockStatus = "Saved profile via SaveSystem.Save()!"; } catch (Exception ex) { _unlockStatus = ex.Message; }
            }
            DrawText(c2x + 16f, cy + ch - 30f, bw, 20f, _unlockStatus, GetAccent(1f), _lblSmallStyle);
        }

        private void DrawTabVisuals(float c1x, float c2x, float cy, float cw, float ch)
        {
            DrawText(c1x + 18f, cy + 10f, cw - 36f, 22f, "3D ESP & Runner HUD", Color.white, _lblBoldStyle);
            DrawText(c2x + 18f, cy + 10f, cw - 36f, 22f, "Camera FOV, Fog & TimeScale", Color.white, _lblBoldStyle);
            float bw = cw - 32f;

            DrawToggleRow(c1x + 16f, cy + 48f, bw, "Exit Portal ESP + Distance", ref _espPortals, "Shows Exit Portal direction & distance through hills/obstacles.");
            DrawToggleRow(c1x + 16f, cy + 78f, bw, "Active Boss ESP", ref _espBoss, "Shows active Challenge / Jumper boss marker through walls.");
            DrawToggleRow(c1x + 16f, cy + 108f, bw, "Nearby Sparks ESP", ref _espSparks, "Highlights nearby Sparks on terrain.");
            DrawSliderRow(14, c1x + 16f, cy + 140f, bw, "ESP Range", ref _espMaxDist, 100f, 900f, "{0:0}m", "Max 3D overlay render distance.");
            DrawToggleRow(c1x + 16f, cy + 182f, bw, "Always-On Top Speed & S-Rank HUD", ref _showSpeedHud, "Shows crisp speedometer, timer & Fly/Smooth indicator even with menu closed.");

            DrawText(c1x + 16f, cy + ch - 30f, bw, 20f, _visStatus, GetAccent(1f), _lblSmallStyle);

            DrawToggleRow(c2x + 16f, cy + 48f, bw, "Override Camera Base FOV", ref _customFovEnabled, "Overrides CameraMovement.baseFOV cleanly without breaking speed zoom.");
            DrawSliderRow(15, c2x + 16f, cy + 78f, bw, "Base FOV", ref _customFov, 60f, 130f, "{0:0}°", "Base camera field of view.");
            DrawToggleRow(c2x + 16f, cy + 120f, bw, "Disable Distance Fog (Clear Vision)", ref _noFog, "Turns off RenderSettings.fog for crystal-clear horizon visibility.");
            DrawToggleRow(c2x + 16f, cy + 158f, bw, "Enable Custom TimeScale", ref _timeScaleEnabled, "Slow-mo or turbo-speed global Unity Time.timeScale.");
            DrawSliderRow(16, c2x + 16f, cy + 188f, bw, "TimeScale", ref _worldTimeScale, 0.25f, 4.00f, "{0:0.00}x", "Global engine simulation speed.");
        }

        private void DrawTabConfig(float c1x, float c2x, float cy, float cw, float ch)
        {
            DrawText(c1x + 18f, cy + 10f, cw - 36f, 22f, "5-Slot Profiles & Look", Color.white, _lblBoldStyle);
            DrawText(c2x + 18f, cy + 10f, cw - 36f, 22f, "Keybinds & Injection", Color.white, _lblBoldStyle);
            float bw = cw - 32f;

            for (int s = 0; s < 5; s++)
            {
                float sy = cy + 48f + s * 36f;
                bool sel = (_selectedSlot == s); bool ex = SlotExists(s);
                FillRoundBox(c1x + 14f, sy, cw - 28f, 30f, 10, sel ? GetAccent(0.18f) : new Color(0.04f, 0.035f, 0.075f, _menuAlpha * 0.78f), sel ? GetAccent(0.75f) : new Color(0.32f, 0.30f, 0.52f, 0.22f));
                DrawText(c1x + 24f, sy, cw - 110f, 30f, "Slot " + (s + 1) + (s == 0 ? " (Chill Glide)" : s == 1 ? " (Sonic)" : ""), sel ? Color.white : new Color(0.8f, 0.83f, 0.92f), _lblStyle);
                DrawText(c1x + cw - 86f, sy, 66f, 30f, ex ? "[SAVED]" : "[EMPTY]", ex ? new Color(0.1f, 0.92f, 0.55f) : new Color(0.45f, 0.48f, 0.62f), _lblSmallStyle);
                if (Event.current.type == EventType.MouseDown && Event.current.button == 0 && new Rect(c1x + 14f, sy, cw - 28f, 30f).Contains(Event.current.mousePosition))
                {
                    _selectedSlot = s; Event.current.Use();
                }
            }

            float hw = (bw - 8f) * 0.5f;
            if (DrawActionButton(c1x + 16f, cy + 236f, hw, 32f, "SAVE SLOT", true, "Saves all toggles, sliders & keybinds to selected slot.")) SaveConfigSlot(_selectedSlot);
            if (DrawActionButton(c1x + 16f + hw + 8f, cy + 236f, hw, 32f, "LOAD SLOT", false, "Loads saved settings from selected slot.")) LoadConfigSlot(_selectedSlot);

            bool autoLoad = (_startupSlot == _selectedSlot);
            bool prevAuto = autoLoad;
            DrawToggleRow(c1x + 16f, cy + 280f, bw, "Auto-Load Slot on Startup", ref autoLoad, "Automatically loads this profile next time you inject.");
            if (autoLoad != prevAuto) { _startupSlot = autoLoad ? _selectedSlot : -1; SaveStartupSlot(); }
            DrawSliderRow(17, c1x + 16f, cy + 318f, bw, "Glass Alpha", ref _menuAlpha, 0.50f, 0.98f, "{0:0%}", "Adjusts frosted glass transparency.");
            DrawSliderRow(18, c1x + 16f, cy + 354f, bw, "Menu Scale", ref _uiScaleMult, 0.70f, 1.50f, "{0:0.00}x", "Resizes menu UI scale.");
            DrawText(c1x + 16f, cy + ch - 30f, bw, 20f, _cfgStatus, GetAccent(1f), _lblSmallStyle);

            string[] bindNames = { "Menu Toggle", "Speed Impulse", "Free Flight Hover", "Portal Warp", "Unload Menu" };
            KeyCode[] bindVals = { _keyMenu, _keySpeedImpulse, _keyFlyHover, _keyPortalWarp, _keyUnload };
            for (int b = 0; b < bindNames.Length; b++)
            {
                float by = cy + 46f + b * 40f;
                bool capturing = (_rebindingSlot == b);
                DrawText(c2x + 16f, by, bw - 120f, 30f, bindNames[b], new Color(0.90f, 0.93f, 0.98f), _lblStyle);
                string btnTxt = capturing ? "[PRESS KEY...]" : ("[" + bindVals[b].ToString() + "]");
                if (DrawActionButton(c2x + 16f + bw - 116f, by, 116f, 28f, btnTxt, capturing, "Click and press any key (ESC to cancel)."))
                    _rebindingSlot = capturing ? -1 : b;
            }

            if (DrawActionButton(c2x + 16f, cy + 276f, bw, 34f, "UNLOAD MARS MENU [" + _keyUnload + "]", false, "Safely unhooks On.* detours, restores physics/cursor & detaches."))
                Loader.Unload();
        }
    }
}
