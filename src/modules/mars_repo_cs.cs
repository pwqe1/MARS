using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using Photon.Pun;
using UnityEngine;

namespace MARSRepo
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
            return Path.Combine(dir, "mars_repo.log");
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
            AppDomain.CurrentDomain.UnhandledException += (sender, args) =>
            {
                Write("UNHANDLED APPDOMAIN EXCEPTION: " + (args.ExceptionObject != null ? args.ExceptionObject.ToString() : "null"));
            };
            Application.logMessageReceived += (condition, stackTrace, type) =>
            {
                if (type == LogType.Exception || type == LogType.Error || type == LogType.Assert)
                {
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
                _host = new GameObject("MARS_REPO_Host");
                UnityEngine.Object.DontDestroyOnLoad(_host);
                _host.AddComponent<MarsRepoMenu>();
                MarsLog.Write("Loader.Init() succeeded — MarsRepoMenu attached.");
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

    public class MarsRepoMenu : MonoBehaviour
    {
        // Window & Layout
        private bool _menuOpen = true;
        private int _tab = 0; // 0=Player, 1=Grabber, 2=ESP&Map, 3=Players, 4=Loot&Cart, 5=Spawner, 6=Enemies, 7=Config
        private Rect _winRect = new Rect(60f, 40f, 940f, 590f);
        private float _menuAlpha = 0.88f;
        private float _uiScaleMult = 1.35f;
        private const float SideW = 186f;
        private const float TopBarH = 62f;

        // 10 Synced Themes (Matching MARSLoader.exe & MARS_RoN.dll)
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

        // Chams Color Presets
        private struct ChamsPreset
        {
            public string Name;
            public Color VisCol;
            public Color WallCol;
            public bool SyncAccent;
            public ChamsPreset(string n, Color vis, Color wall, bool sync) { Name = n; VisCol = vis; WallCol = wall; SyncAccent = sync; }
        }
        private static readonly ChamsPreset[] ChamsPresets = new ChamsPreset[] {
            new ChamsPreset("Mars Crimson", new Color(0.18f, 0.95f, 0.55f, 1f), new Color(1.00f, 0.18f, 0.30f, 1f), false),
            new ChamsPreset("Holo Cyan",    new Color(0.20f, 1.00f, 0.92f, 1f), new Color(0.25f, 0.55f, 1.00f, 1f), false),
            new ChamsPreset("Solar / Vio",  new Color(0.98f, 0.78f, 0.14f, 1f), new Color(0.66f, 0.33f, 0.97f, 1f), false),
            new ChamsPreset("Toxic Lime",   new Color(0.45f, 1.00f, 0.30f, 1f), new Color(0.96f, 0.28f, 0.58f, 1f), false),
            new ChamsPreset("Pure Red",     new Color(1.00f, 0.22f, 0.22f, 1f), new Color(1.00f, 0.22f, 0.22f, 1f), false),
            new ChamsPreset("Sync Theme",   Color.white,                        Color.white,                        true)
        };
        private int _chamsPresetIdx = 0;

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
        private KeyCode _keyNoclip = KeyCode.V;
        private KeyCode _keyTpSpawn = KeyCode.F7;
        private KeyCode _keyKillAll = KeyCode.F8;
        private KeyCode _keyUnload = KeyCode.End;
        private int _rebindingSlot = -1; // -1=none, 0=Menu, 1=Noclip, 2=TpSpawn, 3=KillAll, 4=Unload
        private bool _cursorNeedsRestore = false;
        private int _cursorRestoreTicks = 0;

        // ---------------- Features State ----------------
        // Player
        private bool _godMode = false;
        private bool _infStamina = false;
        private bool _noTumble = false;
        private bool _antiGrab = false;
        private bool _noOvercharge = false;
        private bool _antiPit = false;
        private bool _speedHack = false;
        private float _speedMult = 2.0f;
        private bool _superJump = false;
        private float _jumpMult = 2.0f;
        private bool _noclip = false;
        private float _noclipSpeed = 16.0f;
        private bool _fullbright = false;
        private bool _customFov = false;
        private float _playerFov = 105.0f;
        private bool _rgbPlayer = false;
        private Vector3 _lastSafePos = Vector3.zero;
        private bool _hasLastSafePos = false;
        private Vector3 _spawnPos = Vector3.zero;
        private bool _hasSpawnPos = false;
        private string _lastSceneName = "";
        private string _playerStatus = "Ready";

        // Grabber & Weapons
        private bool _superGrab = false;
        private float _grabMult = 4.0f;
        private bool _grabThroughWalls = false;
        private bool _zeroMassGrab = false;
        private bool _infBattery = false;
        private bool _gunMods = false;
        private bool _superFlashlight = false;
        private bool _savedGrabMask = false;
        private LayerMask _origGrabMask;

        // ESP & Visuals
        private bool _enemyEsp = false;
        private bool _playerEsp = false;
        private bool _deathHeadEsp = false;
        private bool _enemyChams = false;
        private bool _chamsTwoTone = true;
        private float _chamsAlpha = 0.72f;
        private bool _valuableEsp = false;
        private float _minValFilter = 0.0f;
        private bool _itemEsp = false;
        private bool _extractEsp = false;
        private bool _trapEsp = false;
        private bool _lootHud = false;
        private bool _showDist = true;
        private float _espMaxDist = 100.0f;

        private Material _chamsMatWall;
        private Material _chamsMatVis;
        private Dictionary<Renderer, Material[]> _origChamsMats = new Dictionary<Renderer, Material[]>();
        private Dictionary<Renderer, bool> _origChamsOcc = new Dictionary<Renderer, bool>();
        private HashSet<Renderer> _activeChamsSet = new HashSet<Renderer>();
        private Dictionary<Camera, float> _origCamFarClip = new Dictionary<Camera, float>();
        private Dictionary<Camera, bool> _origCamOcclusion = new Dictionary<Camera, bool>();
        private List<Camera> _tmpVisionCams = new List<Camera>(8);
        private Dictionary<Material, Color> _origPlayerAlbedo = new Dictionary<Material, Color>();
        private Dictionary<Material, Color> _origPlayerEmission = new Dictionary<Material, Color>();

        // Players Tab
        private int _selectedPlayerIdx = 0;
        private string _teamStatus = "Select a player.";

        // Shop, Loot, Extractions & Target Teleporter
        private bool _unbreakableValuables = false;
        private bool _silentImpacts = false;
        private bool _valMultiplier = false;
        private float _valMultAmount = 5.0f;
        private bool _freeShop = false;
        private bool _noTeamWipe = false;
        private int _tpBrowserCat = 0; // 0=Valuables, 1=Extractions, 2=Enemies
        private string _lootStatus = "Ready";

        // Spawner Tab
        private int _spawnItemFilter = 0; // 0=All, 1=Upgrades, 2=Combat/Tools, 3=Health/Gear
        private int _spawnRightMode = 0;  // 0=Valuables/Cash, 1=Enemies
        private int _spawnQty = 1;
        private string _spawnStatus = "Host or Singleplayer required to spawn.";

        // Enemies
        private bool _killAura = false;
        private bool _blindEnemies = false;
        private bool _freezeEnemies = false;
        private bool _forceValuableDrops = false;
        private string _enemyStatus = "Ready";

        // Config
        private int _selectedSlot = 0;
        private int _startupSlot = -1;
        private string _cfgStatus = "Select a slot to save or load.";

        // Cached Scene Objects (Refreshed periodically to keep 100+ FPS)
        private float _scanTimer = 0f;
        private EnemyParent[] _cachedEnemies = new EnemyParent[0];
        private ValuableObject[] _cachedValuables = new ValuableObject[0];
        private ExtractionPoint[] _cachedExtracts = new ExtractionPoint[0];
        private ItemAttributes[] _cachedItems = new ItemAttributes[0];
        private PlayerDeathHead[] _cachedDeathHeads = new PlayerDeathHead[0];
        private PhysGrabCart[] _cachedCarts = new PhysGrabCart[0];
        private Trap[] _cachedTraps = new Trap[0];
        private ItemBattery[] _cachedBatteries = new ItemBattery[0];
        private ItemGun[] _cachedGuns = new ItemGun[0];
        private PhysGrabObjectImpactDetector[] _cachedImpacts = new PhysGrabObjectImpactDetector[0];
        private PhysGrabObject _lastZeroMassObj = null;
        private float _lastZeroMassOrig = 1f;

        // Originals
        private float _origMoveSpeed = -1f;
        private float _origSprintSpeed = -1f;
        private float _origJumpForce = -1f;
        private float _origFov = -1f;
        private float _origGrabRange = -1f;
        private float _origGrabStrength = -1f;
        private float _origThrowStrength = -1f;
        private float _origMaxGrabDist = -1f;
        private bool _origFog = true;
        private Color _origAmbient = Color.black;
        private bool _savedLighting = false;

        // Dragging state
        private bool _draggingWin = false;
        private Vector2 _dragOffset;
        private int _draggingSliderId = 0;

        // GUIStyles
        private GUIStyle _lblStyle;
        private GUIStyle _lblBoldStyle;
        private GUIStyle _lblSmallStyle;
        private GUIStyle _lblCenterStyle;
        private GUIStyle _espStyle;

        // Cached Reflection Helpers for Private/Internal Game Fields & Methods
        private Dictionary<string, FieldInfo> _fieldCache = new Dictionary<string, FieldInfo>();
        private Dictionary<string, MethodInfo> _methodCache = new Dictionary<string, MethodInfo>();

        private FieldInfo FindField(Type t, string name)
        {
            string key = t.FullName + "." + name;
            FieldInfo fi;
            if (_fieldCache.TryGetValue(key, out fi)) return fi;
            Type cur = t;
            while (cur != null)
            {
                fi = cur.GetField(name, BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance | BindingFlags.Static);
                if (fi != null) break;
                cur = cur.BaseType;
            }
            _fieldCache[key] = fi;
            return fi;
        }

        private MethodInfo FindMethod(Type t, string name, int argCount)
        {
            string key = t.FullName + "." + name + "#" + argCount;
            MethodInfo mi;
            if (_methodCache.TryGetValue(key, out mi)) return mi;
            Type cur = t;
            while (cur != null)
            {
                MethodInfo[] all = cur.GetMethods(BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance | BindingFlags.Static);
                for (int i = 0; i < all.Length; i++)
                {
                    if (all[i].Name == name && all[i].GetParameters().Length == argCount)
                    {
                        mi = all[i];
                        break;
                    }
                }
                if (mi != null) break;
                cur = cur.BaseType;
            }
            _methodCache[key] = mi;
            return mi;
        }

        private T GetF<T>(object obj, string name, T fallback)
        {
            if (obj == null) return fallback;
            FieldInfo fi = FindField(obj.GetType(), name);
            if (fi == null) return fallback;
            object val = fi.GetValue(obj);
            return (val is T) ? (T)val : fallback;
        }

        private object GetRawF(object obj, string name)
        {
            if (obj == null) return null;
            FieldInfo fi = FindField(obj.GetType(), name);
            return (fi != null) ? fi.GetValue(obj) : null;
        }

        private void SetF(object obj, string name, object val)
        {
            if (obj == null) return;
            FieldInfo fi = FindField(obj.GetType(), name);
            if (fi != null) fi.SetValue(obj, val);
        }

        private void InvokeM(object obj, string name, params object[] args)
        {
            if (obj == null) return;
            int cnt = (args != null) ? args.Length : 0;
            MethodInfo mi = FindMethod(obj.GetType(), name, cnt);
            if (mi != null) mi.Invoke(obj, args);
        }

        private void Awake()
        {
            try
            {
                MarsLog.Write("MarsRepoMenu.Awake() starting.");
                _whiteTex = new Texture2D(1, 1);
                _whiteTex.SetPixel(0, 0, Color.white);
                _whiteTex.Apply();

                InitStars();
                LoadSyncedTheme();
                LoadStartupSlot();
                if (_startupSlot >= 0 && _startupSlot < 5)
                {
                    _selectedSlot = _startupSlot;
                    LoadConfigSlot(_startupSlot);
                }
                MarsLog.Write("MarsRepoMenu.Awake() completed.");
            }
            catch (Exception ex)
            {
                MarsLog.WriteErrorOnce("Awake", ex);
            }
        }

        private void InitStars()
        {
            _stars = new Star[32];
            System.Random rng = new System.Random(1337);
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
            return new Color(
                Mathf.Lerp(a.r, 1f, 0.56f),
                Mathf.Lerp(a.g, 1f, 0.56f),
                Mathf.Lerp(a.b, 1f, 0.56f),
                alpha);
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
                            // Texture2D y=0 is bottom in SetPixels, GUI.DrawTexture expects y=0 at top.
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
                                if (layer == 0)
                                {
                                    aVal = va;
                                }
                                else if (layer == 1)
                                {
                                    float gGlow = Mathf.Clamp01(1f - Mathf.Sqrt((u - 30f) * (u - 30f) + (v - 34f) * (v - 34f)) / 28f);
                                    float glowA = (gGlow * gGlow) * 0.22f;
                                    float cres  = pa * (1f - va);
                                    aVal = Mathf.Clamp01(Mathf.Max(Mathf.Max(glowA, cres), Mathf.Max(rimA, backA)));
                                }
                                else if (layer == 2)
                                {
                                    float gt    = 1f - Mathf.Clamp01(((u - 11f) + (v - 13f)) / 62f);
                                    float sheen = pa * (1f - va) * gt * 0.85f;
                                    aVal = Mathf.Clamp01(Mathf.Max(sheen, Mathf.Max(frontA, moonA)));
                                }
                                else
                                {
                                    aVal = starA;
                                }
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
                else if (hasTemp)
                    chosen = pTemp;
                else if (hasLocal)
                    chosen = pLocal;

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
                string p = Path.Combine(GetMarsDir(), "repo_startup_cfg.txt");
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
            try { File.WriteAllText(Path.Combine(GetMarsDir(), "repo_startup_cfg.txt"), _startupSlot.ToString()); }
            catch { }
        }

        private string GetSlotPath(int slot)
        {
            return Path.Combine(GetMarsDir(), "repo_cfg_" + slot + ".ini");
        }

        private bool SlotExists(int slot)
        {
            return File.Exists(GetSlotPath(slot));
        }

        private void SaveConfigSlot(int slot)
        {
            try
            {
                List<string> lines = new List<string>();
                lines.Add("god=" + (_godMode ? 1 : 0));
                lines.Add("stamina=" + (_infStamina ? 1 : 0));
                lines.Add("tumble=" + (_noTumble ? 1 : 0));
                lines.Add("anti_grab=" + (_antiGrab ? 1 : 0));
                lines.Add("overcharge=" + (_noOvercharge ? 1 : 0));
                lines.Add("anti_pit=" + (_antiPit ? 1 : 0));
                lines.Add("speed_en=" + (_speedHack ? 1 : 0));
                lines.Add("speed_mult=" + _speedMult.ToString("0.00"));
                lines.Add("jump_en=" + (_superJump ? 1 : 0));
                lines.Add("jump_mult=" + _jumpMult.ToString("0.00"));
                lines.Add("noclip=" + (_noclip ? 1 : 0));
                lines.Add("noclip_spd=" + _noclipSpeed.ToString("0.0"));
                lines.Add("fullbright=" + (_fullbright ? 1 : 0));
                lines.Add("rgb_player=" + (_rgbPlayer ? 1 : 0));
                lines.Add("cust_fov=" + (_customFov ? 1 : 0));
                lines.Add("fov=" + _playerFov.ToString("0.0"));
                lines.Add("super_grab=" + (_superGrab ? 1 : 0));
                lines.Add("grab_mult=" + _grabMult.ToString("0.00"));
                lines.Add("grab_walls=" + (_grabThroughWalls ? 1 : 0));
                lines.Add("zero_mass=" + (_zeroMassGrab ? 1 : 0));
                lines.Add("inf_bat=" + (_infBattery ? 1 : 0));
                lines.Add("gun_mods=" + (_gunMods ? 1 : 0));
                lines.Add("flash=" + (_superFlashlight ? 1 : 0));
                lines.Add("enemy_esp=" + (_enemyEsp ? 1 : 0));
                lines.Add("player_esp=" + (_playerEsp ? 1 : 0));
                lines.Add("head_esp=" + (_deathHeadEsp ? 1 : 0));
                lines.Add("enemy_chams=" + (_enemyChams ? 1 : 0));
                lines.Add("chams_2tone=" + (_chamsTwoTone ? 1 : 0));
                lines.Add("chams_preset=" + _chamsPresetIdx);
                lines.Add("chams_alpha=" + _chamsAlpha.ToString("0.00"));
                lines.Add("val_esp=" + (_valuableEsp ? 1 : 0));
                lines.Add("min_val=" + _minValFilter.ToString("0"));
                lines.Add("item_esp=" + (_itemEsp ? 1 : 0));
                lines.Add("ext_esp=" + (_extractEsp ? 1 : 0));
                lines.Add("trap_esp=" + (_trapEsp ? 1 : 0));
                lines.Add("loot_hud=" + (_lootHud ? 1 : 0));
                lines.Add("dist=" + (_showDist ? 1 : 0));
                lines.Add("esp_dist=" + _espMaxDist.ToString("0"));
                lines.Add("unbreak=" + (_unbreakableValuables ? 1 : 0));
                lines.Add("silent=" + (_silentImpacts ? 1 : 0));
                lines.Add("val_mult_en=" + (_valMultiplier ? 1 : 0));
                lines.Add("val_mult=" + _valMultAmount.ToString("0.0"));
                lines.Add("free_shop=" + (_freeShop ? 1 : 0));
                lines.Add("no_wipe=" + (_noTeamWipe ? 1 : 0));
                lines.Add("kill_aura=" + (_killAura ? 1 : 0));
                lines.Add("blind_en=" + (_blindEnemies ? 1 : 0));
                lines.Add("freeze_en=" + (_freezeEnemies ? 1 : 0));
                lines.Add("force_drop=" + (_forceValuableDrops ? 1 : 0));
                lines.Add("theme=" + _themeIdx);
                lines.Add("alpha=" + _menuAlpha.ToString("0.00"));
                lines.Add("ui_scale=" + _uiScaleMult.ToString("0.00"));
                lines.Add("key_menu=" + (int)_keyMenu);
                lines.Add("key_noclip=" + (int)_keyNoclip);
                lines.Add("key_tpspawn=" + (int)_keyTpSpawn);
                lines.Add("key_killall=" + (int)_keyKillAll);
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
                    string k = kv[0].Trim();
                    string v = kv[1].Trim();
                    int iv; float fv;
                    if (k == "god" && int.TryParse(v, out iv)) _godMode = (iv != 0);
                    else if (k == "stamina" && int.TryParse(v, out iv)) _infStamina = (iv != 0);
                    else if (k == "tumble" && int.TryParse(v, out iv)) _noTumble = (iv != 0);
                    else if (k == "anti_grab" && int.TryParse(v, out iv)) _antiGrab = (iv != 0);
                    else if (k == "overcharge" && int.TryParse(v, out iv)) _noOvercharge = (iv != 0);
                    else if (k == "anti_pit" && int.TryParse(v, out iv)) _antiPit = (iv != 0);
                    else if (k == "speed_en" && int.TryParse(v, out iv)) _speedHack = (iv != 0);
                    else if (k == "speed_mult" && float.TryParse(v, out fv)) _speedMult = Mathf.Clamp(fv, 1f, 5f);
                    else if (k == "jump_en" && int.TryParse(v, out iv)) _superJump = (iv != 0);
                    else if (k == "jump_mult" && float.TryParse(v, out fv)) _jumpMult = Mathf.Clamp(fv, 1f, 4f);
                    else if (k == "noclip" && int.TryParse(v, out iv)) _noclip = (iv != 0);
                    else if (k == "noclip_spd" && float.TryParse(v, out fv)) _noclipSpeed = Mathf.Clamp(fv, 5f, 40f);
                    else if (k == "fullbright" && int.TryParse(v, out iv)) _fullbright = (iv != 0);
                    else if (k == "rgb_player" && int.TryParse(v, out iv)) _rgbPlayer = (iv != 0);
                    else if (k == "cust_fov" && int.TryParse(v, out iv)) _customFov = (iv != 0);
                    else if (k == "fov" && float.TryParse(v, out fv)) _playerFov = Mathf.Clamp(fv, 75f, 135f);
                    else if (k == "super_grab" && int.TryParse(v, out iv)) _superGrab = (iv != 0);
                    else if (k == "grab_mult" && float.TryParse(v, out fv)) _grabMult = Mathf.Clamp(fv, 1f, 10f);
                    else if (k == "grab_walls" && int.TryParse(v, out iv)) _grabThroughWalls = (iv != 0);
                    else if (k == "zero_mass" && int.TryParse(v, out iv)) _zeroMassGrab = (iv != 0);
                    else if (k == "inf_bat" && int.TryParse(v, out iv)) _infBattery = (iv != 0);
                    else if (k == "gun_mods" && int.TryParse(v, out iv)) _gunMods = (iv != 0);
                    else if (k == "flash" && int.TryParse(v, out iv)) _superFlashlight = (iv != 0);
                    else if (k == "enemy_esp" && int.TryParse(v, out iv)) _enemyEsp = (iv != 0);
                    else if (k == "player_esp" && int.TryParse(v, out iv)) _playerEsp = (iv != 0);
                    else if (k == "head_esp" && int.TryParse(v, out iv)) _deathHeadEsp = (iv != 0);
                    else if (k == "enemy_chams" && int.TryParse(v, out iv)) _enemyChams = (iv != 0);
                    else if (k == "chams_2tone" && int.TryParse(v, out iv)) _chamsTwoTone = (iv != 0);
                    else if (k == "chams_preset" && int.TryParse(v, out iv)) _chamsPresetIdx = Mathf.Clamp(iv, 0, ChamsPresets.Length - 1);
                    else if (k == "chams_alpha" && float.TryParse(v, out fv)) _chamsAlpha = Mathf.Clamp(fv, 0.10f, 1.0f);
                    else if (k == "val_esp" && int.TryParse(v, out iv)) _valuableEsp = (iv != 0);
                    else if (k == "min_val" && float.TryParse(v, out fv)) _minValFilter = Mathf.Clamp(fv, 0f, 10000f);
                    else if (k == "item_esp" && int.TryParse(v, out iv)) _itemEsp = (iv != 0);
                    else if (k == "ext_esp" && int.TryParse(v, out iv)) _extractEsp = (iv != 0);
                    else if (k == "trap_esp" && int.TryParse(v, out iv)) _trapEsp = (iv != 0);
                    else if (k == "loot_hud" && int.TryParse(v, out iv)) _lootHud = (iv != 0);
                    else if (k == "dist" && int.TryParse(v, out iv)) _showDist = (iv != 0);
                    else if (k == "esp_dist" && float.TryParse(v, out fv)) _espMaxDist = Mathf.Clamp(fv, 10f, 200f);
                    else if (k == "unbreak" && int.TryParse(v, out iv)) _unbreakableValuables = (iv != 0);
                    else if (k == "silent" && int.TryParse(v, out iv)) _silentImpacts = (iv != 0);
                    else if (k == "val_mult_en" && int.TryParse(v, out iv)) _valMultiplier = (iv != 0);
                    else if (k == "val_mult" && float.TryParse(v, out fv)) _valMultAmount = Mathf.Clamp(fv, 1f, 50f);
                    else if (k == "free_shop" && int.TryParse(v, out iv)) _freeShop = (iv != 0);
                    else if (k == "no_wipe" && int.TryParse(v, out iv)) _noTeamWipe = (iv != 0);
                    else if (k == "kill_aura" && int.TryParse(v, out iv)) _killAura = (iv != 0);
                    else if (k == "blind_en" && int.TryParse(v, out iv)) _blindEnemies = (iv != 0);
                    else if (k == "freeze_en" && int.TryParse(v, out iv)) _freezeEnemies = (iv != 0);
                    else if (k == "force_drop" && int.TryParse(v, out iv)) _forceValuableDrops = (iv != 0);
                    else if (k == "theme" && int.TryParse(v, out iv)) { _themeIdx = Mathf.Clamp(iv, 0, Themes.Length - 1); SaveSyncedTheme(); }
                    else if (k == "alpha" && float.TryParse(v, out fv)) _menuAlpha = Mathf.Clamp(fv, 0.50f, 0.98f);
                    else if (k == "ui_scale" && float.TryParse(v, out fv)) _uiScaleMult = Mathf.Clamp(fv, 0.70f, 1.50f);
                    else if (k == "key_menu" && int.TryParse(v, out iv)) _keyMenu = (KeyCode)iv;
                    else if (k == "key_noclip" && int.TryParse(v, out iv)) _keyNoclip = (KeyCode)iv;
                    else if (k == "key_tpspawn" && int.TryParse(v, out iv)) _keyTpSpawn = (KeyCode)iv;
                    else if (k == "key_killall" && int.TryParse(v, out iv)) _keyKillAll = (KeyCode)iv;
                    else if (k == "key_unload" && int.TryParse(v, out iv)) _keyUnload = (KeyCode)iv;
                }
                _cfgStatus = "Loaded Slot " + (slot + 1) + "!";
            }
            catch { _cfgStatus = "Load failed."; }
        }

        private void RestoreGameCursor()
        {
            _cursorNeedsRestore = false;
            _cursorRestoreTicks = 4;
            Cursor.visible = false;
            Cursor.lockState = CursorLockMode.Locked;
            try
            {
                if (MenuCursor.instance != null) MenuCursor.instance.enabled = true;
                if (CursorManager.instance != null)
                {
                    CursorManager.instance.enabled = true;
                    SetF(CursorManager.instance, "unlockTimer", 0f);
                }
                if (InputManager.instance != null)
                    SetF(InputManager.instance, "disableAimingTimer", 0f);
            }
            catch { }
        }

        private Material CreateChamsMaterial()
        {
            Shader sh = Shader.Find("Hidden/Internal-Colored");
            if (sh == null) sh = Shader.Find("GUI/Text Shader");
            if (sh == null) sh = Shader.Find("Sprites/Default");
            if (sh == null) return null;
            Material mat = new Material(sh);
            mat.hideFlags = HideFlags.HideAndDontSave;
            mat.SetInt("_SrcBlend", (int)UnityEngine.Rendering.BlendMode.SrcAlpha);
            mat.SetInt("_DstBlend", (int)UnityEngine.Rendering.BlendMode.OneMinusSrcAlpha);
            mat.SetInt("_Cull", (int)UnityEngine.Rendering.CullMode.Off);
            mat.SetInt("_ZWrite", 0);
            mat.SetInt("_ZTest", (int)UnityEngine.Rendering.CompareFunction.Always);
            mat.renderQueue = 4000;
            return mat;
        }

        private void RestoreAllChams()
        {
            if (_origChamsMats.Count == 0 && _origChamsOcc.Count == 0) return;
            foreach (var kv in _origChamsMats)
            {
                try { if (kv.Key != null && kv.Value != null) kv.Key.sharedMaterials = kv.Value; }
                catch { }
            }
            foreach (var kv in _origChamsOcc)
            {
                try { if (kv.Key != null) kv.Key.allowOcclusionWhenDynamic = kv.Value; }
                catch { }
            }
            _origChamsMats.Clear();
            _origChamsOcc.Clear();
        }

        private void CollectVisionCameras(List<Camera> dst)
        {
            dst.Clear();
            Camera mc = Camera.main;
            if (mc != null && !dst.Contains(mc)) dst.Add(mc);
            try
            {
                if (EnvironmentDirector.Instance != null)
                {
                    Camera edCam = GetF<Camera>(EnvironmentDirector.Instance, "MainCamera", null);
                    if (edCam != null && !dst.Contains(edCam)) dst.Add(edCam);
                }
                if (SpectateCamera.instance != null)
                {
                    Camera spCam = GetF<Camera>(SpectateCamera.instance, "MainCamera", null);
                    if (spCam != null && !dst.Contains(spCam)) dst.Add(spCam);
                }
                if (RenderTextureMain.instance != null)
                {
                    List<Camera> rtCams = GetF<List<Camera>>(RenderTextureMain.instance, "cameras", null);
                    if (rtCams != null)
                    {
                        for (int i = 0; i < rtCams.Count; i++)
                        {
                            Camera rc = rtCams[i];
                            if (rc != null && !dst.Contains(rc)) dst.Add(rc);
                        }
                    }
                }
            }
            catch { }
        }

        private void RestoreCameraFarClips()
        {
            if (_origCamFarClip.Count == 0) return;
            foreach (var kv in _origCamFarClip)
            {
                try { if (kv.Key != null) kv.Key.farClipPlane = kv.Value; }
                catch { }
            }
            _origCamFarClip.Clear();
            try
            {
                if (EnvironmentDirector.Instance != null)
                    EnvironmentDirector.Instance.FarClipPlaneOverride(0f, 0f);
            }
            catch { }
        }

        private void RestoreCameraOcclusion()
        {
            if (_origCamOcclusion.Count == 0) return;
            foreach (var kv in _origCamOcclusion)
            {
                try { if (kv.Key != null) kv.Key.useOcclusionCulling = kv.Value; }
                catch { }
            }
            _origCamOcclusion.Clear();
        }

        private void ApplyCameraVisionOverrides()
        {
            bool needFar = (_enemyChams || _fullbright);
            if (!needFar)
            {
                RestoreCameraFarClips();
                RestoreCameraOcclusion();
                return;
            }

            if (!_enemyChams) RestoreCameraOcclusion();

            float desiredFar = Mathf.Max(250f, _espMaxDist + 50f);
            CollectVisionCameras(_tmpVisionCams);
            for (int i = 0; i < _tmpVisionCams.Count; i++)
            {
                Camera c = _tmpVisionCams[i];
                if (c == null) continue;
                if (!_origCamFarClip.ContainsKey(c)) _origCamFarClip[c] = c.farClipPlane;
                if (c.farClipPlane < desiredFar) c.farClipPlane = desiredFar;

                if (_enemyChams)
                {
                    if (!_origCamOcclusion.ContainsKey(c)) _origCamOcclusion[c] = c.useOcclusionCulling;
                    if (c.useOcclusionCulling) c.useOcclusionCulling = false;
                }
            }
        }

        private void RestorePlayerColors()
        {
            if (_origPlayerAlbedo.Count == 0 && _origPlayerEmission.Count == 0) return;
            foreach (var kv in _origPlayerAlbedo)
            {
                try { if (kv.Key != null && kv.Key.HasProperty("_AlbedoColor")) kv.Key.SetColor("_AlbedoColor", kv.Value); }
                catch { }
            }
            foreach (var kv in _origPlayerEmission)
            {
                try { if (kv.Key != null && kv.Key.HasProperty("_EmissionColor")) kv.Key.SetColor("_EmissionColor", kv.Value); }
                catch { }
            }
            _origPlayerAlbedo.Clear();
            _origPlayerEmission.Clear();
        }

        private void RestoreGrabMask()
        {
            if (!_savedGrabMask) return;
            if (PhysGrabber.instance != null)
            {
                SetF(PhysGrabber.instance, "mask", _origGrabMask);
            }
            _savedGrabMask = false;
        }

        private void RestoreZeroMassObj()
        {
            if (_lastZeroMassObj != null)
            {
                try
                {
                    if (_lastZeroMassObj.rb != null)
                    {
                        _lastZeroMassObj.rb.mass = _lastZeroMassOrig;
                        _lastZeroMassObj.rb.useGravity = true;
                    }
                }
                catch { }
                _lastZeroMassObj = null;
            }
        }

        private void AddUniqueRenderers(Renderer[] src, List<Renderer> dst, HashSet<Renderer> seen)
        {
            if (src == null) return;
            for (int i = 0; i < src.Length; i++)
            {
                Renderer rd = src[i];
                if (rd != null && seen.Add(rd)) dst.Add(rd);
            }
        }

        private Renderer FindPrimaryEnemyRenderer(EnemyParent ep, Enemy en, EnemyHealth eh)
        {
            if (ep != null)
            {
                Renderer[] all = ep.GetComponentsInChildren<Renderer>(false);
                for (int i = 0; i < all.Length; i++)
                {
                    Renderer r = all[i];
                    if (r != null && r.enabled && (r is MeshRenderer || r is SkinnedMeshRenderer))
                        return r;
                }
            }
            if (en != null)
            {
                Renderer r = en.GetComponentInChildren<Renderer>();
                if (r != null) return r;
            }
            if (eh != null)
            {
                List<Renderer> list = GetF<List<Renderer>>(eh, "renderers", null);
                if (list != null)
                {
                    for (int i = 0; i < list.Count; i++)
                    {
                        if (list[i] != null && list[i].enabled) return list[i];
                    }
                }
            }
            return null;
        }

        private Vector3 GetEnemyLivePosition(EnemyParent ep, Enemy en, Renderer primaryRend)
        {
            if (en != null)
            {
                Transform ct = GetF<Transform>(en, "CenterTransform", null);
                if (ct != null) return ct.position;
                return en.transform.position;
            }
            if (primaryRend != null) return primaryRend.bounds.center;
            return (ep != null) ? ep.transform.position : Vector3.zero;
        }

        private void GetChamsColors(out Color visCol, out Color wallCol)
        {
            ChamsPreset cp = ChamsPresets[Mathf.Clamp(_chamsPresetIdx, 0, ChamsPresets.Length - 1)];
            if (cp.SyncAccent)
            {
                Color acc = GetAccent(_chamsAlpha);
                visCol = new Color(Mathf.Min(1f, acc.r + 0.25f), Mathf.Min(1f, acc.g + 0.25f), Mathf.Min(1f, acc.b + 0.25f), _chamsAlpha);
                wallCol = acc;
            }
            else
            {
                visCol = new Color(cp.VisCol.r, cp.VisCol.g, cp.VisCol.b, _chamsAlpha);
                wallCol = new Color(cp.WallCol.r, cp.WallCol.g, cp.WallCol.b, _chamsAlpha);
            }
        }

        private void UpdateEnemyChams()
        {
            if (!_enemyChams)
            {
                RestoreAllChams();
                return;
            }

            if (_chamsMatWall == null) _chamsMatWall = CreateChamsMaterial();
            if (_chamsMatVis == null) _chamsMatVis = CreateChamsMaterial();
            if (_chamsMatWall == null || _chamsMatVis == null) return;

            if (_cachedEnemies == null || _cachedEnemies.Length == 0)
            {
                _cachedEnemies = UnityEngine.Object.FindObjectsOfType<EnemyParent>();
            }
            if (_cachedEnemies == null) return;

            Color visCol, wallCol;
            GetChamsColors(out visCol, out wallCol);
            _chamsMatWall.color = wallCol;
            _chamsMatWall.SetColor("_Color", wallCol);
            _chamsMatVis.color = visCol;
            _chamsMatVis.SetColor("_Color", visCol);
            _activeChamsSet.Clear();

            Camera cam = Camera.main;
            Vector3 camPos = (cam != null) ? cam.transform.position : Vector3.zero;
            int losMask = SemiFunc.LayerMaskGetVisionObstruct();
            List<Renderer> rends = new List<Renderer>(16);
            HashSet<Renderer> seen = new HashSet<Renderer>();

            for (int i = 0; i < _cachedEnemies.Length; i++)
            {
                EnemyParent ep = _cachedEnemies[i];
                if (ep == null || !ep.gameObject.activeInHierarchy) continue;

                bool isSpawned = GetF<bool>(ep, "Spawned", false);
                GameObject enableObj = GetF<GameObject>(ep, "EnableObject", null);
                if (!isSpawned && (enableObj == null || !enableObj.activeInHierarchy)) continue;

                Enemy en = GetF<Enemy>(ep, "Enemy", null);
                EnemyHealth eh = (en != null) ? en.GetComponent<EnemyHealth>() : ep.GetComponentInChildren<EnemyHealth>(true);
                if (eh != null && GetF<bool>(eh, "dead", false)) continue;

                rends.Clear();
                seen.Clear();
                AddUniqueRenderers(ep.GetComponentsInChildren<Renderer>(true), rends, seen);
                if (eh != null)
                {
                    Transform mp = GetF<Transform>(eh, "meshParent", null);
                    if (mp != null) AddUniqueRenderers(mp.GetComponentsInChildren<Renderer>(true), rends, seen);
                    List<Renderer> ehRends = GetF<List<Renderer>>(eh, "renderers", null);
                    if (ehRends != null)
                    {
                        for (int r = 0; r < ehRends.Count; r++)
                        {
                            Renderer rd = ehRends[r];
                            if (rd != null && seen.Add(rd)) rends.Add(rd);
                        }
                    }
                }
                if (rends.Count == 0) continue;

                Renderer primaryRend = FindPrimaryEnemyRenderer(ep, en, eh);
                Vector3 livePos = GetEnemyLivePosition(ep, en, primaryRend);
                if (cam != null && Vector3.Distance(camPos, livePos) > _espMaxDist) continue;

                bool isVisible = false;
                if (_chamsTwoTone && cam != null)
                {
                    Vector3 targetPt = (primaryRend != null && primaryRend.bounds.size.sqrMagnitude > 0.0001f) ? primaryRend.bounds.center : livePos;
                    RaycastHit hit;
                    if (!Physics.Linecast(camPos, targetPt, out hit, losMask, QueryTriggerInteraction.Ignore))
                    {
                        isVisible = true;
                    }
                    else if (hit.transform != null && (hit.transform.IsChildOf(ep.transform) || (en != null && hit.transform.IsChildOf(en.transform))))
                    {
                        isVisible = true;
                    }
                }
                Material chosenMat = (_chamsTwoTone && isVisible) ? _chamsMatVis : _chamsMatWall;

                for (int r = 0; r < rends.Count; r++)
                {
                    Renderer rd = rends[r];
                    if (rd == null || !rd.enabled || !rd.gameObject.activeInHierarchy) continue;
                    if (!(rd is MeshRenderer) && !(rd is SkinnedMeshRenderer)) continue;
                    SkinnedMeshRenderer smr = rd as SkinnedMeshRenderer;
                    if (smr != null) smr.updateWhenOffscreen = true;
                    _activeChamsSet.Add(rd);
                    if (!_origChamsOcc.ContainsKey(rd)) _origChamsOcc[rd] = rd.allowOcclusionWhenDynamic;
                    if (rd.allowOcclusionWhenDynamic) rd.allowOcclusionWhenDynamic = false;
                    if (!_origChamsMats.ContainsKey(rd)) _origChamsMats[rd] = rd.sharedMaterials;

                    Material[] cur = rd.sharedMaterials;
                    bool needsSet = (cur == null || cur.Length == 0);
                    if (!needsSet)
                    {
                        for (int m = 0; m < cur.Length; m++)
                        {
                            if (cur[m] != chosenMat) { needsSet = true; break; }
                        }
                    }
                    if (needsSet)
                    {
                        int cnt = (cur != null && cur.Length > 0) ? cur.Length : 1;
                        Material[] rep = new Material[cnt];
                        for (int m = 0; m < rep.Length; m++) rep[m] = chosenMat;
                        rd.sharedMaterials = rep;
                    }
                }
            }

            if (_origChamsMats.Count > 0)
            {
                List<Renderer> toRestore = null;
                foreach (var kv in _origChamsMats)
                {
                    if (kv.Key == null || !_activeChamsSet.Contains(kv.Key))
                    {
                        if (toRestore == null) toRestore = new List<Renderer>();
                        toRestore.Add(kv.Key);
                    }
                }
                if (toRestore != null)
                {
                    for (int i = 0; i < toRestore.Count; i++)
                    {
                        Renderer rd = toRestore[i];
                        try { if (rd != null && _origChamsMats[rd] != null) rd.sharedMaterials = _origChamsMats[rd]; } catch { }
                        _origChamsMats.Remove(rd);
                        bool oldOcc;
                        if (_origChamsOcc.TryGetValue(rd, out oldOcc))
                        {
                            try { if (rd != null) rd.allowOcclusionWhenDynamic = oldOcc; } catch { }
                            _origChamsOcc.Remove(rd);
                        }
                    }
                }
            }
        }

        private void OnDestroy()
        {
            RestoreGameCursor();
            RestoreAllChams();
            RestoreCameraFarClips();
            RestoreCameraOcclusion();
            RestorePlayerColors();
            RestoreGrabMask();
            RestoreZeroMassObj();
            DestroyLogoTextures();
        }

        private void ForceCursorUnlocked()
        {
            _cursorNeedsRestore = true;
            _cursorRestoreTicks = 0;
            Cursor.visible = true;
            Cursor.lockState = CursorLockMode.None;
            try
            {
                if (CursorManager.instance != null) CursorManager.instance.enabled = false;
                if (MenuCursor.instance != null) MenuCursor.instance.enabled = false;
                if (InputManager.instance != null) InputManager.instance.DisableAiming(0.25f);
            }
            catch { }
        }

        private void MaintainCursorRestore()
        {
            if (_menuOpen) return;
            if (_cursorNeedsRestore)
            {
                RestoreGameCursor();
                return;
            }
            if (_cursorRestoreTicks > 0)
            {
                _cursorRestoreTicks--;
                Cursor.visible = false;
                try
                {
                    float ut = (CursorManager.instance != null) ? GetF<float>(CursorManager.instance, "unlockTimer", 0f) : 0f;
                    if (ut <= 0f) Cursor.lockState = CursorLockMode.Locked;
                }
                catch { Cursor.lockState = CursorLockMode.Locked; }
            }
        }

        private void LateUpdate()
        {
            if (_menuOpen) ForceCursorUnlocked();
            else MaintainCursorRestore();
            try
            {
                ApplyCameraVisionOverrides();
            }
            catch { }
        }

        private void Update()
        {
            try { UpdateInner(); }
            catch (Exception ex) { MarsLog.WriteErrorOnce("Update", ex); }
        }

        private void HandleHotkeys()
        {
            if (_rebindingSlot >= 0) return; // handled in OnGUI
            if (Input.GetKeyDown(_keyMenu))
            {
                _menuOpen = !_menuOpen;
                if (!_menuOpen) RestoreGameCursor();
            }
            if (Input.GetKeyDown(_keyUnload))
            {
                RestoreGameCursor();
                Loader.Unload();
                return;
            }
            if (Input.GetKeyDown(_keyNoclip)) _noclip = !_noclip;
            if (Input.GetKeyDown(_keyTpSpawn)) DoTeleportToSpawn();
            if (Input.GetKeyDown(_keyKillAll)) DoKillAllEnemies(false);
        }

        private void UpdateInner()
        {
            HandleHotkeys();
            if (_menuOpen) ForceCursorUnlocked();
            else MaintainCursorRestore();

            string curScene = UnityEngine.SceneManagement.SceneManager.GetActiveScene().name;
            if (curScene != _lastSceneName)
            {
                _lastSceneName = curScene;
                _hasSpawnPos = false;
                _hasLastSafePos = false;
                _origCamFarClip.Clear();
                _origCamOcclusion.Clear();
                _origPlayerAlbedo.Clear();
                _origPlayerEmission.Clear();
            }
            if (!_hasSpawnPos && PlayerController.instance != null)
            {
                _spawnPos = PlayerController.instance.transform.position;
                _hasSpawnPos = true;
                _lastSafePos = _spawnPos;
                _hasLastSafePos = true;
            }

            // Star animation
            for (int i = 0; i < 32; i++)
            {
                _stars[i].X += _stars[i].VX * Time.unscaledDeltaTime;
                _stars[i].Y += _stars[i].VY * Time.unscaledDeltaTime;
                if (_stars[i].X < SideW + 10f) _stars[i].X = _winRect.width - 12f;
                if (_stars[i].X > _winRect.width - 10f) _stars[i].X = SideW + 12f;
                if (_stars[i].Y < TopBarH + 8f) _stars[i].Y = _winRect.height - 12f;
                if (_stars[i].Y > _winRect.height - 10f) _stars[i].Y = TopBarH + 10f;
            }

            // Periodic object cache refresh (every 0.65s)
            _scanTimer += Time.unscaledDeltaTime;
            if (_scanTimer >= 0.65f)
            {
                _scanTimer = 0f;
                RefreshSceneCaches();
            }

            ApplyGameplayMods();
        }

        private void RefreshSceneCaches()
        {
            try
            {
                bool needEnemies = _enemyEsp || _enemyChams || _killAura || _forceValuableDrops || _blindEnemies || _freezeEnemies || (_tab == 4 && _tpBrowserCat == 2);
                bool needVals = _valuableEsp || _valMultiplier || _lootHud || (_tab == 4 && _tpBrowserCat == 0);
                bool needExts = _extractEsp || _lootHud || (_tab == 4 && _tpBrowserCat == 1);
                if (needEnemies) _cachedEnemies = UnityEngine.Object.FindObjectsOfType<EnemyParent>();
                if (needVals) _cachedValuables = UnityEngine.Object.FindObjectsOfType<ValuableObject>();
                if (needExts) _cachedExtracts = UnityEngine.Object.FindObjectsOfType<ExtractionPoint>();
                if (_itemEsp) _cachedItems = UnityEngine.Object.FindObjectsOfType<ItemAttributes>();
                if (_deathHeadEsp) _cachedDeathHeads = UnityEngine.Object.FindObjectsOfType<PlayerDeathHead>();
                if (_lootHud) _cachedCarts = UnityEngine.Object.FindObjectsOfType<PhysGrabCart>();
                if (_trapEsp) _cachedTraps = UnityEngine.Object.FindObjectsOfType<Trap>();
                if (_infBattery) _cachedBatteries = UnityEngine.Object.FindObjectsOfType<ItemBattery>();
                if (_gunMods) _cachedGuns = UnityEngine.Object.FindObjectsOfType<ItemGun>();
                if (_unbreakableValuables || _silentImpacts) _cachedImpacts = UnityEngine.Object.FindObjectsOfType<PhysGrabObjectImpactDetector>();
            }
            catch { }
        }

        private void ApplyGameplayMods()
        {
            try
            {
                PlayerController pc = PlayerController.instance;
                if (pc != null)
                {
                    if (_origMoveSpeed < 0f)
                    {
                        _origMoveSpeed = pc.MoveSpeed;
                        _origSprintSpeed = pc.SprintSpeed;
                        _origJumpForce = pc.JumpForce;
                    }

                    pc.DebugEnergy = _infStamina;
                    if (_infStamina) pc.EnergyCurrent = pc.EnergyStart;
                    pc.DebugNoTumble = _noTumble;
                    pc.DebugDisableOvercharge = _noOvercharge;

                    if (_speedHack)
                    {
                        pc.MoveSpeed = _origMoveSpeed * _speedMult;
                        pc.SprintSpeed = _origSprintSpeed * _speedMult;
                    }
                    else if (_origMoveSpeed > 0f)
                    {
                        pc.MoveSpeed = _origMoveSpeed;
                        pc.SprintSpeed = _origSprintSpeed;
                    }

                    if (_superJump)
                    {
                        pc.JumpForce = _origJumpForce * _jumpMult;
                        SetF(pc, "JumpExtra", 4);
                    }
                    else if (_origJumpForce > 0f)
                    {
                        pc.JumpForce = _origJumpForce;
                    }

                    if (pc.col != null) pc.col.enabled = !_noclip;
                    if (pc.rb != null)
                    {
                        if (_noclip)
                        {
                            pc.rb.useGravity = false;
                            pc.rb.velocity = Vector3.zero;
                            Camera cam = Camera.main;
                            if (cam != null)
                            {
                                Vector3 move = Vector3.zero;
                                if (Input.GetKey(KeyCode.W)) move += cam.transform.forward;
                                if (Input.GetKey(KeyCode.S)) move -= cam.transform.forward;
                                if (Input.GetKey(KeyCode.D)) move += cam.transform.right;
                                if (Input.GetKey(KeyCode.A)) move -= cam.transform.right;
                                if (Input.GetKey(KeyCode.Space)) move += Vector3.up;
                                if (Input.GetKey(KeyCode.LeftControl)) move -= Vector3.up;
                                if (move.sqrMagnitude > 0.001f)
                                    pc.transform.position += move.normalized * _noclipSpeed * Time.unscaledDeltaTime;
                            }
                        }
                        else
                        {
                            pc.rb.useGravity = true;
                        }
                    }

                    PlayerAvatar pa = pc.playerAvatarScript;
                    if (pa != null)
                    {
                        if (pa.playerHealth != null)
                        {
                            PlayerHealth ph = pa.playerHealth;
                            SetF(ph, "godMode", _godMode);
                            if (_godMode) SetF(ph, "invincibleTimer", 1.0f);
                        }

                        if (_antiGrab && GetF<bool>(pa, "isTumbling", false))
                        {
                            pa.TumbleBreakFree();
                            pa.TumbleStop();
                        }

                        if (_antiPit && !_noclip)
                        {
                            bool grounded = GetF<bool>(pa, "isGrounded", false);
                            bool falling = GetF<bool>(pa, "falling", false);
                            Vector3 curPos = pc.transform.position;
                            if (grounded && !falling && curPos.y > -12f)
                            {
                                _lastSafePos = curPos;
                                _hasLastSafePos = true;
                            }
                            else if (curPos.y < -18f || (falling && _hasLastSafePos && curPos.y < _lastSafePos.y - 16f))
                            {
                                Vector3 safe = GetF<Vector3>(pa, "LastNavmeshPosition", _hasLastSafePos ? _lastSafePos : _spawnPos);
                                if (safe.y < -15f) safe = _hasSpawnPos ? _spawnPos : _lastSafePos;
                                safe += Vector3.up * 0.6f;
                                TeleportLocalPlayerTo(safe);
                                if (pc.rb != null) pc.rb.velocity = Vector3.zero;
                                _playerStatus = "Anti-Pit rescued to safe ground!";
                            }
                        }

                        if (_rgbPlayer && pa.playerAvatarVisuals != null && pa.playerAvatarVisuals.meshParent != null)
                        {
                            float h = Mathf.Repeat(Time.realtimeSinceStartup * 0.45f, 1f);
                            Color rc = Color.HSVToRGB(h, 0.92f, 1f);
                            Renderer[] pRends = pa.playerAvatarVisuals.meshParent.GetComponentsInChildren<Renderer>(true);
                            for (int i = 0; i < pRends.Length; i++)
                            {
                                if (pRends[i] == null) continue;
                                Material[] mats = pRends[i].materials;
                                for (int m = 0; m < mats.Length; m++)
                                {
                                    Material mt = mats[m];
                                    if (mt == null) continue;
                                    if (mt.HasProperty("_AlbedoColor"))
                                    {
                                        if (!_origPlayerAlbedo.ContainsKey(mt)) _origPlayerAlbedo[mt] = mt.GetColor("_AlbedoColor");
                                        mt.SetColor("_AlbedoColor", rc);
                                    }
                                    if (mt.HasProperty("_EmissionColor"))
                                    {
                                        if (!_origPlayerEmission.ContainsKey(mt)) _origPlayerEmission[mt] = mt.GetColor("_EmissionColor");
                                        mt.SetColor("_EmissionColor", rc * 0.35f);
                                    }
                                }
                            }
                        }
                        else if (!_rgbPlayer)
                        {
                            RestorePlayerColors();
                        }
                    }
                }

                // FOV
                Camera mainCam = Camera.main;
                if (mainCam != null)
                {
                    if (_origFov < 0f) _origFov = mainCam.fieldOfView;
                    mainCam.fieldOfView = _customFov ? _playerFov : _origFov;
                }

                // Fullbright
                if (_fullbright)
                {
                    if (!_savedLighting)
                    {
                        _origFog = RenderSettings.fog;
                        _origAmbient = RenderSettings.ambientLight;
                        _savedLighting = true;
                    }
                    RenderSettings.fog = false;
                    RenderSettings.ambientLight = new Color(0.85f, 0.85f, 0.90f, 1f);
                }
                else if (_savedLighting)
                {
                    RenderSettings.fog = _origFog;
                    RenderSettings.ambientLight = _origAmbient;
                    _savedLighting = false;
                }

                // PhysGrabber
                PhysGrabber pg = PhysGrabber.instance;
                if (pg != null)
                {
                    if (_origGrabRange < 0f)
                    {
                        _origGrabRange = pg.grabRange;
                        _origGrabStrength = pg.grabStrength;
                        _origThrowStrength = pg.throwStrength;
                        _origMaxGrabDist = pg.maxDistanceFromPlayer;
                    }
                    if (_superGrab)
                    {
                        pg.grabRange = _origGrabRange * _grabMult;
                        pg.grabStrength = _origGrabStrength * _grabMult;
                        pg.throwStrength = _origThrowStrength * _grabMult;
                        pg.maxDistanceFromPlayer = _origMaxGrabDist * _grabMult;
                    }
                    else if (_origGrabRange > 0f)
                    {
                        pg.grabRange = _origGrabRange;
                        pg.grabStrength = _origGrabStrength;
                        pg.throwStrength = _origThrowStrength;
                        pg.maxDistanceFromPlayer = _origMaxGrabDist;
                    }

                    if (_grabThroughWalls)
                    {
                        if (!_savedGrabMask)
                        {
                            _origGrabMask = GetF<LayerMask>(pg, "mask", SemiFunc.LayerMaskGetVisionObstruct());
                            _savedGrabMask = true;
                        }
                        int wallFree = SemiFunc.LayerMaskGetPlayersAndPhysObjects().value | LayerMask.GetMask("StaticGrabObject");
                        SetF(pg, "mask", (LayerMask)wallFree);
                    }
                    else if (_savedGrabMask)
                    {
                        RestoreGrabMask();
                    }

                    PhysGrabObject heldObj = pg.grabbed ? GetF<PhysGrabObject>(pg, "grabbedPhysGrabObject", null) : null;
                    if (_zeroMassGrab && heldObj != null && heldObj.rb != null)
                    {
                        if (_lastZeroMassObj != heldObj)
                        {
                            RestoreZeroMassObj();
                            _lastZeroMassObj = heldObj;
                            _lastZeroMassOrig = heldObj.rb.mass;
                        }
                        heldObj.rb.mass = 0.05f;
                        heldObj.rb.useGravity = false;
                        heldObj.OverrideZeroGravity(0.25f);
                        heldObj.OverrideMass(0.05f, 0.25f);
                    }
                    else if (_lastZeroMassObj != null)
                    {
                        RestoreZeroMassObj();
                    }
                }

                // Infinite Battery
                if (_infBattery && _cachedBatteries != null)
                {
                    for (int i = 0; i < _cachedBatteries.Length; i++)
                    {
                        if (_cachedBatteries[i] != null)
                        {
                            _cachedBatteries[i].batteryLife = 100f;
                            SetF(_cachedBatteries[i], "batteryLifeInt", 100);
                        }
                    }
                }

                // Gun Mods
                if (_gunMods && _cachedGuns != null)
                {
                    for (int i = 0; i < _cachedGuns.Length; i++)
                    {
                        ItemGun g = _cachedGuns[i];
                        if (g == null) continue;
                        g.gunRecoilForce = 0f;
                        g.gunRandomSpread = 0f;
                        g.shootCooldown = 0.03f;
                        g.misfirePercentageChange = 0f;
                        g.batteryDrain = 0f;
                        g.cameraShakeMultiplier = 0f;
                    }
                }

                // Super Flashlight
                if (_superFlashlight && FlashlightController.Instance != null)
                {
                    SetF(FlashlightController.Instance, "flickerMultiplier", 1f);
                    SetF(FlashlightController.Instance, "baseIntensity", 3.5f);
                }

                // Unbreakable Valuables & Silent Impacts
                if ((_unbreakableValuables || _silentImpacts) && _cachedImpacts != null)
                {
                    for (int i = 0; i < _cachedImpacts.Length; i++)
                    {
                        PhysGrabObjectImpactDetector d = _cachedImpacts[i];
                        if (d == null) continue;
                        if (_unbreakableValuables)
                        {
                            d.destroyDisable = true;
                            SetF(d, "impactDisable", true);
                            d.fragility = 0f;
                        }
                        if (_silentImpacts)
                        {
                            d.destroyInvestigate = false;
                            d.OverrideEnemyInvestigateDisable(1f);
                        }
                    }
                }

                // Valuable Multiplier
                if (_valMultiplier && _cachedValuables != null)
                {
                    for (int i = 0; i < _cachedValuables.Length; i++)
                    {
                        ValuableObject v = _cachedValuables[i];
                        if (v == null) continue;
                        float origVal = GetF<float>(v, "dollarValueOriginal", 0f);
                        float curVal = GetF<float>(v, "dollarValueCurrent", 0f);
                        if (origVal > 0f)
                        {
                            float target = origVal * _valMultAmount;
                            if (curVal < target) SetF(v, "dollarValueCurrent", target);
                        }
                    }
                }

                // Free Shop
                if (_freeShop && ShopManager.instance != null)
                {
                    ShopManager.instance.totalCost = 0;
                    ShopManager.instance.isThief = false;
                    SetF(ShopManager.instance, "itemValueMultiplier", 0f);
                }

                // No Team Wipe
                if (RunManager.instance != null)
                {
                    SetF(RunManager.instance, "allPlayersDeadCheckDisabled", _noTeamWipe);
                }

                // Vision overrides + Enemy Chams
                if ((_enemyChams || _fullbright) && EnvironmentDirector.Instance != null)
                {
                    EnvironmentDirector.Instance.FarClipPlaneOverride(Mathf.Max(250f, _espMaxDist + 50f), 0.25f);
                }
                ApplyCameraVisionOverrides();
                UpdateEnemyChams();

                // Stealth / Blind Player
                if (_blindEnemies && pc != null && pc.playerAvatarScript != null)
                {
                    pc.playerAvatarScript.OverrideDisableEnemyInvestigate(0.5f);
                }

                // Enemies: Kill Aura, Blind, Freeze, Force Drops
                if ((_killAura || _forceValuableDrops || _blindEnemies || _freezeEnemies) && _cachedEnemies != null)
                {
                    for (int i = 0; i < _cachedEnemies.Length; i++)
                    {
                        EnemyParent ep = _cachedEnemies[i];
                        if (ep == null || !GetF<bool>(ep, "Spawned", false)) continue;
                        Enemy en = GetF<Enemy>(ep, "Enemy", null);
                        if (en == null) continue;
                        EnemyHealth eh = en.GetComponent<EnemyHealth>();
                        bool isDead = (eh != null) && GetF<bool>(eh, "dead", false);
                        if (_forceValuableDrops && eh != null) eh.spawnValuable = true;
                        if (_killAura && eh != null && !isDead)
                        {
                            eh.Hurt(99999, Vector3.up);
                            continue;
                        }
                        if (!isDead)
                        {
                            if (_blindEnemies)
                            {
                                EnemyVision ev = GetF<EnemyVision>(en, "Vision", null);
                                if (ev != null) ev.DisableVision(0.6f);
                                en.DisableChase(0.6f);
                            }
                            if (_freezeEnemies)
                            {
                                en.Freeze(0.5f);
                            }
                        }
                    }
                }
            }
            catch { }
        }

        // ---------------- Actions ----------------
        private void TeleportLocalPlayerTo(Vector3 target)
        {
            if (PlayerController.instance == null) return;
            PlayerController.instance.transform.position = target;
            Rigidbody prb = GetF<Rigidbody>(PlayerController.instance, "rb", null);
            if (prb != null)
            {
                prb.position = target;
                prb.velocity = Vector3.zero;
                prb.angularVelocity = Vector3.zero;
                prb.WakeUp();
            }
        }

        private void TeleportPhysObject(Transform tr, Rigidbody rb, Vector3 pos)
        {
            if (tr == null) return;
            PhysGrabObject pgo = tr.GetComponent<PhysGrabObject>();
            if (pgo != null)
            {
                try { pgo.Teleport(pos, tr.rotation); } catch { }
            }
            tr.position = pos;
            if (rb != null)
            {
                rb.position = pos;
                rb.velocity = Vector3.zero;
                rb.angularVelocity = Vector3.zero;
                rb.WakeUp();
            }
        }

        private void DoFullHealSelf()
        {
            try
            {
                PlayerController pc = PlayerController.instance;
                if (pc != null && pc.playerAvatarScript != null && pc.playerAvatarScript.playerHealth != null)
                {
                    pc.playerAvatarScript.playerHealth.Heal(100, true);
                    _playerStatus = "Healed self +100 HP!";
                }
            }
            catch { _playerStatus = "Heal failed."; }
        }

        private void DoClaimCrownSelf()
        {
            try
            {
                if (PunManager.instance != null && PlayerController.instance != null)
                {
                    string sid = GetF<string>(PlayerController.instance, "playerSteamID", "");
                    PunManager.instance.CrownPlayerSync(sid);
                    _playerStatus = "Lobby crown assigned!";
                }
            }
            catch { _playerStatus = "Crown failed."; }
        }

        private void DoTeleportToSpawn()
        {
            try
            {
                if (PlayerController.instance == null) return;
                Vector3 target = _spawnPos;
                bool found = _hasSpawnPos;
                if (LevelGenerator.Instance != null && LevelGenerator.Instance.LevelPathTruck != null)
                {
                    target = LevelGenerator.Instance.LevelPathTruck.transform.position + Vector3.up * 0.6f;
                    found = true;
                }
                if (!found) return;
                TeleportLocalPlayerTo(target);
                _playerStatus = "Teleported to Spawn / Truck!";
            }
            catch { }
        }

        private void DoRevealFullMinimap()
        {
            try
            {
                RoomVolume[] rvs = UnityEngine.Object.FindObjectsOfType<RoomVolume>();
                int rooms = 0;
                for (int i = 0; i < rvs.Length; i++)
                {
                    if (rvs[i] == null) continue;
                    if (rvs[i].SetExplored()) rooms++;
                    if (rvs[i].MapModule != null) rvs[i].MapModule.Hide();
                }
                if (Map.Instance != null)
                {
                    ValuableObject[] vals = UnityEngine.Object.FindObjectsOfType<ValuableObject>();
                    for (int i = 0; i < vals.Length; i++)
                    {
                        if (vals[i] != null) Map.Instance.AddValuable(vals[i]);
                    }
                }
                _lootStatus = "Revealed " + rvs.Length + " map rooms!";
            }
            catch { _lootStatus = "Minimap reveal failed."; }
        }

        private void DoAddMoney()
        {
            try
            {
                int cur = SemiFunc.StatGetRunCurrency();
                SemiFunc.StatSetRunCurrency(cur + 100);
                _lootStatus = "Added +$100K! Total: $" + (cur + 100) + "K";
            }
            catch { _lootStatus = "Join a run first."; }
        }

        private void DoMaxUpgrades()
        {
            try
            {
                if (StatsManager.instance == null || PlayerController.instance == null) { _lootStatus = "Join a run first."; return; }
                string sid = GetF<string>(PlayerController.instance, "playerSteamID", "");
                var dictOfDicts = GetF<SortedDictionary<string, Dictionary<string, int>>>(StatsManager.instance, "dictionaryOfDictionaries", null);
                int count = 0;
                if (dictOfDicts != null)
                {
                    foreach (var kv in dictOfDicts)
                    {
                        if (kv.Key.StartsWith("playerUpgrade") && kv.Value != null)
                        {
                            kv.Value[sid] = 10;
                            count++;
                        }
                    }
                }
                _lootStatus = "Maxed " + count + " upgrade categories!";
            }
            catch { _lootStatus = "Upgrade boost failed."; }
        }

        private ExtractionPoint FindBestExtractionPoint()
        {
            ExtractionPoint[] exts = UnityEngine.Object.FindObjectsOfType<ExtractionPoint>();
            ExtractionPoint bestActive = null;
            ExtractionPoint bestIdle = null;
            float bestIdleDist = float.MaxValue;
            Vector3 refPos = (PlayerController.instance != null) ? PlayerController.instance.transform.position : Vector3.zero;
            if (exts != null)
            {
                for (int i = 0; i < exts.Length; i++)
                {
                    ExtractionPoint ex = exts[i];
                    if (ex == null || !ex.isActiveAndEnabled || !ex.gameObject.activeInHierarchy) continue;
                    int st = Convert.ToInt32(GetRawF(ex, "currentState") ?? 0);
                    if (st == 7) continue; // Complete
                    if (st == 2 || st == 3 || st == 4 || st == 6 || st == 8)
                    {
                        bestActive = ex;
                        break;
                    }
                    float d = Vector3.Distance(refPos, ex.transform.position);
                    if (d < bestIdleDist) { bestIdleDist = d; bestIdle = ex; }
                }
            }
            return (bestActive != null) ? bestActive : bestIdle;
        }

        // destMode: 0=ToMe, 1=ToExtraction, 2=IntoCart
        private void DoTeleportValuables(int destMode)
        {
            try
            {
                ValuableObject[] vals = UnityEngine.Object.FindObjectsOfType<ValuableObject>();
                Vector3 dest = Vector3.zero;
                bool hasDest = false;
                if (destMode == 1)
                {
                    ExtractionPoint chosen = FindBestExtractionPoint();
                    if (chosen != null)
                    {
                        GameObject area = GetF<GameObject>(chosen, "extractionArea", null);
                        dest = ((area != null) ? area.transform.position : chosen.transform.position) + Vector3.up * 0.6f;
                        hasDest = true;
                    }
                    else { _lootStatus = "No active extraction found!"; return; }
                }
                else if (destMode == 2)
                {
                    PhysGrabCart[] carts = UnityEngine.Object.FindObjectsOfType<PhysGrabCart>();
                    PhysGrabCart bestCart = null;
                    float bestD = float.MaxValue;
                    Vector3 refPos = (PlayerController.instance != null) ? PlayerController.instance.transform.position : Vector3.zero;
                    for (int i = 0; i < carts.Length; i++)
                    {
                        if (carts[i] == null) continue;
                        float d = Vector3.Distance(refPos, carts[i].transform.position);
                        if (d < bestD) { bestD = d; bestCart = carts[i]; }
                    }
                    if (bestCart == null) { _lootStatus = "No cart found!"; return; }
                    Transform inside = GetF<Transform>(bestCart, "cartInside", null);
                    dest = ((inside != null) ? inside.position : bestCart.transform.position) + Vector3.up * 0.35f;
                    hasDest = true;
                }
                else if (PlayerController.instance != null)
                {
                    Camera cam = Camera.main;
                    Vector3 fwd = (cam != null) ? cam.transform.forward : Vector3.forward;
                    dest = PlayerController.instance.transform.position + fwd * 2.5f + Vector3.up * 1.0f;
                    hasDest = true;
                }
                if (!hasDest) return;

                int moved = 0;
                foreach (var v in vals)
                {
                    if (v != null)
                    {
                        Vector3 p = (destMode == 2)
                            ? dest + new Vector3((moved % 3 - 1) * 0.14f, 0.12f * (moved / 9), ((moved / 3) % 3 - 1) * 0.14f)
                            : dest + new Vector3((moved % 3) * 0.35f, 0.25f * (moved / 3), 0f);
                        TeleportPhysObject(v.transform, v.GetComponent<Rigidbody>(), p);
                        moved++;
                    }
                }
                _lootStatus = "Teleported " + moved + " valuables!";
            }
            catch { _lootStatus = "Teleport failed."; }
        }

        private void DoSummonCart()
        {
            try
            {
                if (PlayerController.instance == null) return;
                PhysGrabCart[] carts = UnityEngine.Object.FindObjectsOfType<PhysGrabCart>();
                if (carts == null || carts.Length == 0) { _lootStatus = "No cart in scene!"; return; }
                Camera cam = Camera.main;
                Vector3 fwd = (cam != null) ? cam.transform.forward : Vector3.forward;
                Vector3 dest = PlayerController.instance.transform.position + new Vector3(fwd.x, 0f, fwd.z).normalized * 2.3f + Vector3.up * 0.45f;
                int moved = 0;
                for (int i = 0; i < carts.Length; i++)
                {
                    if (carts[i] == null) continue;
                    TeleportPhysObject(carts[i].transform, carts[i].GetComponent<Rigidbody>(), dest + Vector3.right * (moved * 1.2f));
                    moved++;
                }
                _lootStatus = "Summoned " + moved + " cart(s)!";
            }
            catch { _lootStatus = "Summon cart failed."; }
        }

        private void DoUnlockExtractions()
        {
            try
            {
                if (RoundDirector.instance != null)
                {
                    RoundDirector.instance.ExtractionPointsUnlock();
                    _lootStatus = "Unlocked all Extraction Points!";
                }
            }
            catch { _lootStatus = "Unlock failed."; }
        }

        private void DoActivateNearestExtract()
        {
            try
            {
                ExtractionPoint ep = FindBestExtractionPoint();
                if (ep == null) { _lootStatus = "No extraction found!"; return; }
                ep.ButtonPress();
                _lootStatus = "Activated Extraction Point!";
            }
            catch { _lootStatus = "Activate failed."; }
        }

        private void DoChangeLevelMode(int mode) // 0=Shop, 1=NextRunLevel, 2=Restart
        {
            try
            {
                if (RunManager.instance == null) { _lootStatus = "RunManager unavailable."; return; }
                if (mode == 0) RunManager.instance.ChangeLevel(true, false, RunManager.ChangeLevelType.Shop);
                else if (mode == 1) RunManager.instance.ChangeLevel(true, false, RunManager.ChangeLevelType.RunLevel);
                else RunManager.instance.RestartScene();
                _lootStatus = (mode == 0) ? "Transitioning to Shop..." : (mode == 1) ? "Skipping to Next Level..." : "Restarting scene...";
            }
            catch { _lootStatus = "Level change failed (Host only)."; }
        }

        private void DoKillAllEnemies(bool oneHpOnly)
        {
            try
            {
                EnemyHealth[] ehs = UnityEngine.Object.FindObjectsOfType<EnemyHealth>();
                int n = 0;
                foreach (var eh in ehs)
                {
                    if (eh == null || GetF<bool>(eh, "dead", false)) continue;
                    if (oneHpOnly) SetF(eh, "healthCurrent", 1);
                    else eh.Hurt(99999, Vector3.up);
                    n++;
                }
                _enemyStatus = (oneHpOnly ? "Set 1 HP on " : "Killed ") + n + " enemies!";
            }
            catch { _enemyStatus = "Action failed."; }
        }

        private void DoDespawnAllEnemies()
        {
            try
            {
                EnemyParent[] eps = UnityEngine.Object.FindObjectsOfType<EnemyParent>();
                int n = 0;
                foreach (var ep in eps)
                {
                    if (ep != null && GetF<bool>(ep, "Spawned", false)) { ep.Despawn(); n++; }
                }
                _enemyStatus = "Despawned " + n + " enemies!";
            }
            catch { _enemyStatus = "Despawn failed."; }
        }

        private void DoFreezeAllEnemies(float secs)
        {
            try
            {
                Enemy[] ens = UnityEngine.Object.FindObjectsOfType<Enemy>();
                int n = 0;
                for (int i = 0; i < ens.Length; i++)
                {
                    if (ens[i] == null || !ens[i].gameObject.activeInHierarchy) continue;
                    ens[i].Freeze(secs);
                    n++;
                }
                _enemyStatus = "Froze " + n + " enemies for " + secs.ToString("0") + "s!";
            }
            catch { _enemyStatus = "Freeze failed."; }
        }

        private void DoDisableAllTraps()
        {
            try
            {
                int n = 0;
                TrapTypeIdentifier[] ttis = UnityEngine.Object.FindObjectsOfType<TrapTypeIdentifier>();
                for (int i = 0; i < ttis.Length; i++)
                {
                    if (ttis[i] == null) continue;
                    try { InvokeM(ttis[i], "DestroyTrap"); n++; } catch { }
                }
                Trap[] traps = UnityEngine.Object.FindObjectsOfType<Trap>();
                for (int i = 0; i < traps.Length; i++)
                {
                    if (traps[i] == null) continue;
                    traps[i].trapActive = false;
                    traps[i].triggerOnTimer = false;
                    traps[i].enemyInvestigate = false;
                    traps[i].gameObject.SetActive(false);
                    n++;
                }
                _enemyStatus = "Disabled " + n + " traps!";
            }
            catch { _enemyStatus = "Trap disable failed."; }
        }

        // ---------------- Players / Team Actions ----------------
        private List<PlayerAvatar> GetPlayersSafe()
        {
            if (GameDirector.instance != null && GameDirector.instance.PlayerList != null)
                return GameDirector.instance.PlayerList;
            return null;
        }

        private string GetPlayerDisplayName(PlayerAvatar pa, int idx)
        {
            if (pa == null) return "Player " + (idx + 1);
            string nm = GetF<string>(pa, "playerName", "");
            if (string.IsNullOrEmpty(nm) && pa.photonView != null && pa.photonView.Owner != null)
                nm = pa.photonView.Owner.NickName;
            return string.IsNullOrEmpty(nm) ? ("Player " + (idx + 1)) : nm;
        }

        private void DoHealPlayer(PlayerAvatar pa)
        {
            if (pa == null || pa.playerHealth == null) { _teamStatus = "Invalid player."; return; }
            pa.playerHealth.HealOther(100, true);
            pa.playerHealth.Heal(100, true);
            _teamStatus = "Healed " + GetPlayerDisplayName(pa, 0) + "!";
        }

        private void DoRevivePlayer(PlayerAvatar pa)
        {
            if (pa == null) { _teamStatus = "Invalid player."; return; }
            try
            {
                pa.Revive(true);
                PlayerDeathHead pdh = GetF<PlayerDeathHead>(pa, "playerDeathHead", null);
                if (pdh != null) pdh.Revive();
                _teamStatus = "Revived " + GetPlayerDisplayName(pa, 0) + "!";
            }
            catch { _teamStatus = "Revive failed (Host required for others)."; }
        }

        private void DoBringPlayerOrHead(PlayerAvatar pa)
        {
            if (pa == null || PlayerController.instance == null) return;
            Camera cam = Camera.main;
            Vector3 fwd = (cam != null) ? new Vector3(cam.transform.forward.x, 0f, cam.transform.forward.z).normalized : Vector3.forward;
            if (fwd.sqrMagnitude < 0.01f) fwd = Vector3.forward;
            Vector3 dest = PlayerController.instance.transform.position + fwd * 2.0f + Vector3.up * 0.5f;
            bool isDead = GetF<bool>(pa, "deadSet", false) || GetF<bool>(pa, "isDisabled", false);
            PlayerDeathHead pdh = GetF<PlayerDeathHead>(pa, "playerDeathHead", null);
            if (isDead && pdh != null && pdh.gameObject.activeInHierarchy)
            {
                TeleportPhysObject(pdh.transform, pdh.GetComponent<Rigidbody>(), dest);
                _teamStatus = "Brought " + GetPlayerDisplayName(pa, 0) + "'s Death Head!";
            }
            else
            {
                TeleportPhysObject(pa.transform, GetF<Rigidbody>(pa, "rb", null), dest);
                _teamStatus = "Teleported " + GetPlayerDisplayName(pa, 0) + " to you!";
            }
        }

        private void DoTeamBatch(int action) // 0=HealAll, 1=ReviveAll, 2=BringHeads
        {
            List<PlayerAvatar> list = GetPlayersSafe();
            if (list == null || list.Count == 0) { _teamStatus = "No players found."; return; }
            int n = 0;
            for (int i = 0; i < list.Count; i++)
            {
                PlayerAvatar pa = list[i];
                if (pa == null) continue;
                if (action == 0) { DoHealPlayer(pa); n++; }
                else if (action == 1)
                {
                    bool dead = GetF<bool>(pa, "deadSet", false) || GetF<bool>(pa, "isDisabled", false);
                    if (dead) { DoRevivePlayer(pa); n++; }
                }
                else if (action == 2)
                {
                    PlayerDeathHead pdh = GetF<PlayerDeathHead>(pa, "playerDeathHead", null);
                    if (pdh != null && pdh.gameObject.activeInHierarchy && PlayerController.instance != null)
                    {
                        Vector3 dest = PlayerController.instance.transform.position + Vector3.forward * (1.8f + 0.4f * n) + Vector3.up * 0.6f;
                        TeleportPhysObject(pdh.transform, pdh.GetComponent<Rigidbody>(), dest);
                        n++;
                    }
                }
            }
            _teamStatus = (action == 0) ? ("Healed " + n + " players!") : (action == 1) ? ("Revived " + n + " players!") : ("Brought " + n + " death heads!");
        }

        // ---------------- Spawner Helpers ----------------
        private Vector3 GetSpawnFrontPos(int idx)
        {
            Camera cam = Camera.main;
            Vector3 origin = (PlayerController.instance != null) ? PlayerController.instance.transform.position : ((cam != null) ? cam.transform.position : Vector3.zero);
            Vector3 fwd = (cam != null) ? cam.transform.forward : Vector3.forward;
            return origin + fwd * 2.5f + Vector3.up * (0.7f + 0.35f * idx);
        }

        private GameObject SpawnPrefabRefAt(PrefabRef pr, Vector3 pos)
        {
            if (pr == null) return null;
            if (SemiFunc.IsMultiplayer())
            {
                if (!PhotonNetwork.IsMasterClient) return null;
                if (string.IsNullOrEmpty(pr.ResourcePath)) return null;
                return PhotonNetwork.InstantiateRoomObject(pr.ResourcePath, pos, Quaternion.identity, 0, null);
            }
            GameObject pfb = pr.Prefab;
            if (pfb == null && !string.IsNullOrEmpty(pr.ResourcePath))
                pfb = Resources.Load<GameObject>(pr.ResourcePath);
            if (pfb == null) return null;
            return UnityEngine.Object.Instantiate(pfb, pos, Quaternion.identity);
        }

        private void DoSpawnCatalogItem(Item item, int qty)
        {
            try
            {
                if (item == null || item.prefab == null) { _spawnStatus = "Invalid item prefab."; return; }
                if (SemiFunc.IsMultiplayer() && !PhotonNetwork.IsMasterClient) { _spawnStatus = "Multiplayer spawning requires Host!"; return; }
                int ok = 0;
                for (int i = 0; i < qty; i++)
                {
                    if (SpawnPrefabRefAt(item.prefab, GetSpawnFrontPos(i)) != null) ok++;
                }
                _spawnStatus = (ok > 0) ? ("Spawned " + ok + "x " + item.itemName + "!") : "Spawn failed (resource missing).";
            }
            catch (Exception ex) { _spawnStatus = "Spawn error: " + ex.Message; }
        }

        private void DoSpawnValuablePrefab(PrefabRef pr, string label, int qty)
        {
            try
            {
                if (pr == null) { _spawnStatus = "Invalid valuable prefab."; return; }
                if (SemiFunc.IsMultiplayer() && !PhotonNetwork.IsMasterClient) { _spawnStatus = "Multiplayer spawning requires Host!"; return; }
                int ok = 0;
                for (int i = 0; i < qty; i++)
                {
                    GameObject go = SpawnPrefabRefAt(pr, GetSpawnFrontPos(i));
                    if (go != null)
                    {
                        ValuableObject vo = go.GetComponent<ValuableObject>();
                        if (vo != null) vo.DollarValueSetLogic();
                        ok++;
                    }
                }
                _spawnStatus = (ok > 0) ? ("Spawned " + ok + "x " + label + "!") : "Spawn failed.";
            }
            catch (Exception ex) { _spawnStatus = "Spawn error: " + ex.Message; }
        }

        private void DoSpawnSurplusBag(int sizeIdx) // 0=Small, 1=Medium, 2=Big
        {
            try
            {
                if (AssetManager.instance == null) { _spawnStatus = "AssetManager unavailable."; return; }
                if (SemiFunc.IsMultiplayer() && !PhotonNetwork.IsMasterClient) { _spawnStatus = "Multiplayer spawning requires Host!"; return; }
                GameObject pfb = (sizeIdx == 0) ? AssetManager.instance.surplusValuableSmall : (sizeIdx == 1) ? AssetManager.instance.surplusValuableMedium : AssetManager.instance.surplusValuableBig;
                if (pfb == null) { _spawnStatus = "Surplus prefab missing."; return; }
                Vector3 pos = GetSpawnFrontPos(0);
                GameObject go = SemiFunc.IsMultiplayer()
                    ? PhotonNetwork.InstantiateRoomObject("Valuables/" + pfb.name, pos, Quaternion.identity, 0, null)
                    : UnityEngine.Object.Instantiate(pfb, pos, Quaternion.identity);
                if (go != null)
                {
                    ValuableObject vo = go.GetComponent<ValuableObject>();
                    if (vo != null) vo.DollarValueSetLogic();
                    _spawnStatus = "Spawned " + pfb.name + "!";
                }
            }
            catch (Exception ex) { _spawnStatus = "Surplus error: " + ex.Message; }
        }

        private void DoSpawnEnemySetup(EnemySetup setup)
        {
            try
            {
                if (setup == null || LevelGenerator.Instance == null) { _spawnStatus = "LevelGenerator unavailable."; return; }
                if (SemiFunc.IsMultiplayer() && !PhotonNetwork.IsMasterClient) { _spawnStatus = "Enemy spawning requires Host!"; return; }
                Vector3 pos = GetSpawnFrontPos(0);
                pos.y += 0.3f;
                LevelGenerator.Instance.EnemySpawn(setup, pos);
                _spawnStatus = "Spawned Enemy: " + setup.name + "!";
                _scanTimer = 1.0f;
            }
            catch (Exception ex) { _spawnStatus = "Enemy spawn error: " + ex.Message; }
        }

        // ---------------- Smooth Procedural Rounded Texture ----------------
        private Texture2D GetRoundedTex(int w, int h, int rad, Color fill, Color border)
        {
            string key = string.Format("{0}_{1}_{2}_{3:F2}_{4:F2}_{5:F2}_{6:F2}_{7:F2}_{8:F2}_{9:F2}_{10:F2}",
                w, h, rad, fill.r, fill.g, fill.b, fill.a, border.r, border.g, border.b, border.a);
            Texture2D tex;
            if (_texCache.TryGetValue(key, out tex) && tex != null) return tex;

            if (_texCache.Count > 180)
            {
                foreach (var old in _texCache.Values)
                {
                    if (old != null) UnityEngine.Object.Destroy(old);
                }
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
                    float dx = 0f;
                    if (x < r) dx = r - x - 0.5f;
                    else if (x >= w - r) dx = x - (w - r) + 0.5f;

                    float dy = 0f;
                    if (y < r) dy = r - y - 0.5f;
                    else if (y >= h - r) dy = y - (h - r) + 0.5f;

                    float dist = (dx > 0f && dy > 0f) ? Mathf.Sqrt(dx * dx + dy * dy) - r : Mathf.Max(
                        Mathf.Max(-x - 0.5f, x - w + 0.5f),
                        Mathf.Max(-y - 0.5f, y - h + 0.5f));

                    float cov = Mathf.Clamp01(0.5f - dist);
                    if (cov <= 0.001f)
                    {
                        pix[y * w + x] = Color.clear;
                    }
                    else
                    {
                        float borderMix = (border.a > 0.01f && dist > -1.35f) ? Mathf.Clamp01((dist + 1.35f) / 1.35f) : 0f;
                        Color c = Color.Lerp(fill, border, borderMix * border.a);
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
            if (_lblStyle != null && _espStyle != null) return;
            _lblStyle = new GUIStyle(GUI.skin.label) { fontSize = 13, alignment = TextAnchor.MiddleLeft, wordWrap = false };
            _lblBoldStyle = new GUIStyle(GUI.skin.label) { fontSize = 14, fontStyle = FontStyle.Bold, alignment = TextAnchor.MiddleLeft, wordWrap = false };
            _lblSmallStyle = new GUIStyle(GUI.skin.label) { fontSize = 11, alignment = TextAnchor.MiddleLeft, wordWrap = false };
            _lblCenterStyle = new GUIStyle(GUI.skin.label) { fontSize = 12, fontStyle = FontStyle.Bold, alignment = TextAnchor.MiddleCenter, wordWrap = false };
            _espStyle = new GUIStyle(GUI.skin.label)
            {
                fontSize = 12,
                fontStyle = FontStyle.Bold,
                alignment = TextAnchor.MiddleCenter,
                wordWrap = false,
                clipping = TextClipping.Overflow,
                padding = new RectOffset(0, 0, 0, 0),
                margin = new RectOffset(0, 0, 0, 0),
                contentOffset = Vector2.zero
            };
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
            Rect rowRect = new Rect(x, y, w, 24f);
            TrackTooltip(rowRect, tip);
            DrawText(x, y, w - 46f, 22f, label, new Color(0.90f, 0.93f, 0.98f), _lblStyle);

            float swX = x + w - 34f;
            float swY = y + 2f;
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
                if (IsMouseInClip(m) && new Rect(swX - 4f, swY - 4f, 42f, 26f).Contains(m))
                {
                    val = !val;
                    Event.current.Use();
                }
            }
        }

        private void DrawSliderRow(int id, float x, float y, float w, string label, ref float val, float minV, float maxV, string fmt, string tip)
        {
            Rect rowRect = new Rect(x, y, w, 24f);
            TrackTooltip(rowRect, tip);
            DrawText(x, y, 116f, 22f, label, new Color(0.75f, 0.80f, 0.90f), _lblStyle);

            float sx = x + 120f;
            float sw = w - 174f;
            float sy = y + 8f;
            float t = Mathf.Clamp01((val - minV) / (maxV - minV));

            FillRoundBox(sx, sy, sw, 6f, 3, new Color(0.05f, 0.045f, 0.095f, _menuAlpha * 0.85f), Color.clear);
            if (t > 0.01f) FillRoundBox(sx, sy, Mathf.Max(6f, sw * t), 6f, 3, GetAccent(0.95f), Color.clear);
            float kx = sx + sw * t;
            FillRoundBox(kx - 7f, sy - 4f, 14f, 14f, 7, GetAccent(0.30f), Color.clear);
            FillRoundBox(kx - 5f, sy - 2f, 10f, 10f, 5, Color.white, GetAccent(1f));

            DrawText(sx + sw + 8f, y, 48f, 22f, string.Format(fmt, val), new Color(0.88f, 0.90f, 0.97f), _lblSmallStyle);

            Rect hit = new Rect(sx - 6f, y, sw + 12f, 22f);
            Vector2 m = Event.current.mousePosition;
            if (Event.current.type == EventType.MouseDown && Event.current.button == 0 && IsMouseInClip(m) && hit.Contains(m))
                _draggingSliderId = id;
            if (_draggingSliderId == id && (Event.current.type == EventType.MouseDrag || Event.current.type == EventType.MouseDown))
            {
                float nt = Mathf.Clamp01((m.x - sx) / sw);
                val = minV + nt * (maxV - minV);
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
            if (Event.current.type == EventType.MouseDown && Event.current.button == 0 && IsMouseInClip(m) && r.Contains(m))
            {
                Event.current.Use();
                return true;
            }
            return false;
        }

        private bool DrawListRowButton(float x, float y, float w, float h, string leftText, string rightText, Color rightCol, bool selected)
        {
            Rect r = new Rect(x, y, w, h);
            Color fill = selected ? GetAccent(0.22f) : new Color(0.038f, 0.035f, 0.072f, _menuAlpha * 0.84f);
            Color bord = selected ? GetAccent(0.82f) : new Color(0.32f, 0.30f, 0.52f, 0.22f);
            FillRoundBox(x, y, w, h, 8, fill, bord);
            DrawText(x + 10f, y, w - 102f, h, leftText, selected ? Color.white : new Color(0.86f, 0.89f, 0.96f), _lblSmallStyle);
            DrawText(x + w - 92f, y, 82f, h, rightText, rightCol, _lblSmallStyle);
            Vector2 m = Event.current.mousePosition;
            if (Event.current.type == EventType.MouseDown && Event.current.button == 0 && IsMouseInClip(m) && r.Contains(m))
            {
                Event.current.Use();
                return true;
            }
            return false;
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
                Rect trackHit = new Rect(trackX - 4f, y, 14f, h);
                if (Event.current.type == EventType.MouseDown && Event.current.button == 0 && trackHit.Contains(Event.current.mousePosition))
                {
                    _draggingScrollId = id;
                    _scrollDragGrabOffset = Event.current.mousePosition.y - thumbY;
                    Event.current.Use();
                }
                if (_draggingScrollId == id && Event.current.type == EventType.MouseDrag)
                {
                    float ny = Event.current.mousePosition.y - _scrollDragGrabOffset - y;
                    float frac = Mathf.Clamp01(ny / Mathf.Max(1f, h - thumbH));
                    curY = frac * maxScroll;
                    Event.current.Use();
                }
                FillRoundBox(trackX, y + 2f, 4f, h - 4f, 2, new Color(0.10f, 0.09f, 0.18f, 0.65f), Color.clear);
                FillRoundBox(trackX, thumbY, 4f, thumbH, 2, GetAccent(0.85f), Color.clear);
            }

            _scrollOffsets[id] = curY;
            float innerW = w - (maxScroll > 0f ? 10f : 0f);
            _inScrollBox = true;
            _scrollGroupOffset = new Vector2(x, y);
            _scrollClipW = innerW;
            _scrollClipH = h;
            GUI.BeginGroup(new Rect(x, y, innerW, h));
            return curY;
        }

        private void EndScrollBox()
        {
            GUI.EndGroup();
            _inScrollBox = false;
            _scrollGroupOffset = Vector2.zero;
        }

        private void OnGUI()
        {
            try { OnGUIInner(); }
            catch (Exception ex) { MarsLog.WriteErrorOnce("OnGUI", ex); }
        }

        private void OnGUIInner()
        {
            EnsureStyles();

            // Key rebinding capture
            if (_rebindingSlot >= 0 && Event.current.type == EventType.KeyDown && Event.current.keyCode != KeyCode.None)
            {
                KeyCode kc = Event.current.keyCode;
                if (kc != KeyCode.Escape)
                {
                    if (_rebindingSlot == 0) _keyMenu = kc;
                    else if (_rebindingSlot == 1) _keyNoclip = kc;
                    else if (_rebindingSlot == 2) _keyTpSpawn = kc;
                    else if (_rebindingSlot == 3) _keyKillAll = kc;
                    else if (_rebindingSlot == 4) _keyUnload = kc;
                }
                _rebindingSlot = -1;
                Event.current.Use();
            }

            // Draw ESP + Loot HUD behind menu
            DrawEspOverlay();
            DrawLootHudOverlay();

            if (!_menuOpen) return;

            ForceCursorUnlocked();
            _inScrollBox = false;
            _scrollGroupOffset = Vector2.zero;

            float uiScale = Mathf.Clamp(_uiScaleMult, 0.70f, 1.50f);
            Matrix4x4 prevMatrix = GUI.matrix;
            GUI.matrix = Matrix4x4.Scale(new Vector3(uiScale, uiScale, 1f));

            if (Event.current.type == EventType.MouseUp)
            {
                _draggingWin = false;
                _draggingSliderId = 0;
                _draggingScrollId = 0;
            }

            _activeTooltip = null;
            float vw = Screen.width / uiScale;
            float vh = Screen.height / uiScale;
            _winRect.x = Mathf.Clamp(_winRect.x, 0f, Mathf.Max(0f, vw - _winRect.width));
            _winRect.y = Mathf.Clamp(_winRect.y, 0f, Mathf.Max(0f, vh - _winRect.height));
            float wx = _winRect.x, wy = _winRect.y, ww = _winRect.width, wh = _winRect.height;

            // Obsidian Frosted Glass Backdrop
            FillRoundBox(wx - 5f, wy - 5f, ww + 10f, wh + 10f, 26, GetAccent(0.07f), Color.clear);
            FillRoundBox(wx, wy, ww, wh, 22, new Color(0.027f, 0.027f, 0.051f, _menuAlpha), new Color(1f, 1f, 1f, 0.09f));

            // Left Sidebar
            FillRoundBox(wx, wy, SideW, wh, 22, new Color(0.016f, 0.016f, 0.035f, Mathf.Min(0.95f, _menuAlpha + 0.06f)), Color.clear);
            GUI.color = new Color(1f, 1f, 1f, 0.06f);
            GUI.DrawTexture(new Rect(wx + SideW, wy + 14f, 1f, wh - 28f), _whiteTex);
            GUI.color = Color.white;

            // Starfield Particles
            for (int i = 0; i < 32; i++)
            {
                GUI.color = GetAccent(_stars[i].Alpha * _menuAlpha);
                GUI.DrawTexture(new Rect(wx + _stars[i].X, wy + _stars[i].Y, _stars[i].Size, _stars[i].Size), _whiteTex);
            }
            GUI.color = Color.white;

            // Sidebar MARS Emblem (B1 Imperial Corona synced with MARSLoader.exe)
            float lcx = wx + SideW * 0.5f;
            DrawMarsB1Logo(lcx, wy + 32f, 44f);
            DrawText(wx, wy + 56f, SideW, 22f, "M A R S", Color.white, _lblCenterStyle);
            DrawText(wx, wy + 75f, SideW, 18f, "R.E.P.O. EDITION", new Color(0.54f, 0.58f, 0.72f), _lblCenterStyle);

            // 8 Sidebar Tabs
            string[] tabNames = new string[] { "Player", "Grabber", "ESP & Map", "Players", "Loot & Cart", "Spawner", "Enemies", "Config" };
            for (int t = 0; t < tabNames.Length; t++)
            {
                float ty = wy + 108f + t * 38f;
                bool active = (_tab == t);
                if (active)
                {
                    FillRoundBox(wx + 12f, ty, SideW - 24f, 32f, 11, GetAccent(0.16f), Color.clear);
                    FillRoundBox(wx + 12f, ty + 6f, 3.5f, 20f, 2, GetAccent(1f), Color.clear);
                    FillRoundBox(wx + 23f, ty + 13f, 6f, 6f, 3, GetAccent(1f), Color.clear);
                    DrawText(wx + 37f, ty, SideW - 48f, 32f, tabNames[t], Color.white, _lblBoldStyle);
                }
                else
                {
                    FillRoundBox(wx + 24f, ty + 13f, 5f, 5f, 2, new Color(0.40f, 0.38f, 0.56f), Color.clear);
                    DrawText(wx + 37f, ty, SideW - 48f, 32f, tabNames[t], new Color(0.60f, 0.62f, 0.76f), _lblStyle);
                }
                if (Event.current.type == EventType.MouseDown && Event.current.button == 0)
                {
                    if (new Rect(wx + 12f, ty, SideW - 24f, 32f).Contains(Event.current.mousePosition))
                    {
                        _tab = t;
                        RefreshSceneCaches();
                        Event.current.Use();
                    }
                }
            }

            // Sidebar Footer
            DrawText(wx + 16f, wy + wh - 32f, SideW - 32f, 20f, "Attached · [" + _keyMenu + "] Menu", new Color(0.15f, 0.90f, 0.55f), _lblSmallStyle);

            // Header Bar + 10 Synced Circular Theme Swatches
            float contentX = wx + SideW + 22f;
            DrawText(contentX, wy + 18f, 360f, 26f, "MARS  ·  " + tabNames[Mathf.Clamp(_tab, 0, tabNames.Length - 1)], Color.white, _lblBoldStyle);
            DrawText(contentX, wy + 40f, 390f, 18f, "Obsidian Frosted Glass · " + Themes[_themeIdx].Name, new Color(0.55f, 0.60f, 0.74f), _lblSmallStyle);

            float swStartX = wx + ww - 295f;
            for (int i = 0; i < Themes.Length; i++)
            {
                float sx = swStartX + i * 24f;
                float sy = wy + 24f;
                Color sc = (i == 9) ? GetAccent(1f) : new Color(Themes[i].R, Themes[i].G, Themes[i].B, 1f);
                FillRoundBox(sx, sy, 14f, 14f, 7, sc, (_themeIdx == i) ? Color.white : Color.clear);
                if (Event.current.type == EventType.MouseDown && Event.current.button == 0)
                {
                    if (new Rect(sx - 3f, sy - 3f, 20f, 20f).Contains(Event.current.mousePosition))
                    {
                        _themeIdx = i;
                        SaveSyncedTheme();
                        Event.current.Use();
                    }
                }
            }

            // Close button
            FillRoundBox(wx + ww - 42f, wy + 18f, 26f, 26f, 9, new Color(0.055f, 0.05f, 0.105f, _menuAlpha * 0.82f), new Color(0.34f, 0.32f, 0.54f, 0.35f));
            DrawText(wx + ww - 42f, wy + 18f, 26f, 26f, "X", Color.white, _lblCenterStyle);
            if (Event.current.type == EventType.MouseDown && Event.current.button == 0 && new Rect(wx + ww - 42f, wy + 18f, 26f, 26f).Contains(Event.current.mousePosition))
            {
                _menuOpen = false;
                RestoreGameCursor();
                Event.current.Use();
            }

            // Window Dragging on Header
            if (Event.current.type == EventType.MouseDown && Event.current.button == 0 && new Rect(wx, wy, ww, TopBarH).Contains(Event.current.mousePosition))
            {
                _draggingWin = true;
                _dragOffset = Event.current.mousePosition - new Vector2(wx, wy);
                Event.current.Use();
            }
            if (_draggingWin && Event.current.type == EventType.MouseDrag)
            {
                Vector2 np = Event.current.mousePosition - _dragOffset;
                _winRect.x = Mathf.Clamp(np.x, 0f, Mathf.Max(0f, vw - ww));
                _winRect.y = Mathf.Clamp(np.y, 0f, Mathf.Max(0f, vh - wh));
            }

            // Two-Column Cards
            float cardW = (ww - SideW - 60f) * 0.5f;
            float card1X = contentX;
            float card2X = contentX + cardW + 18f;
            float cardY = wy + TopBarH + 14f;
            float cardH = wh - TopBarH - 28f;

            DrawCard(card1X, cardY, cardW, cardH);
            DrawCard(card2X, cardY, cardW, cardH);

            if (_tab == 0) DrawTabPlayer(card1X, card2X, cardY, cardW, cardH);
            else if (_tab == 1) DrawTabGrabber(card1X, card2X, cardY, cardW, cardH);
            else if (_tab == 2) DrawTabEspMap(card1X, card2X, cardY, cardW, cardH);
            else if (_tab == 3) DrawTabPlayers(card1X, card2X, cardY, cardW, cardH);
            else if (_tab == 4) DrawTabLootCart(card1X, card2X, cardY, cardW, cardH);
            else if (_tab == 5) DrawTabSpawner(card1X, card2X, cardY, cardW, cardH);
            else if (_tab == 6) DrawTabEnemies(card1X, card2X, cardY, cardW, cardH);
            else if (_tab == 7) DrawTabConfig(card1X, card2X, cardY, cardW, cardH);

            DrawTooltipOverlay(vw, vh);

            GUI.matrix = prevMatrix;
        }

        private void DrawTabPlayer(float c1x, float c2x, float cy, float cw, float ch)
        {
            DrawText(c1x + 18f, cy + 10f, cw - 36f, 22f, "Survival, Speed & Protection", Color.white, _lblBoldStyle);
            DrawText(c2x + 18f, cy + 10f, cw - 36f, 22f, "Flight & Visuals", Color.white, _lblBoldStyle);

            float bw = cw - 32f;
            DrawToggleRow(c1x + 16f, cy + 48f, bw, "God Mode (Invincible)", ref _godMode, "Prevents all damage from enemies, falls, and traps.");
            DrawToggleRow(c1x + 16f, cy + 82f, bw, "Infinite Stamina / Energy", ref _infStamina, "Sprint forever without draining your energy bar.");
            DrawToggleRow(c1x + 16f, cy + 116f, bw, "No Tumble / Knockdown", ref _noTumble, "Prevents enemies and physics hits from ragdolling you.");
            DrawToggleRow(c1x + 16f, cy + 150f, bw, "Anti-Grab / Break Free", ref _antiGrab, "Auto-breaks out immediately if grabbed or tumbled.");
            DrawToggleRow(c1x + 16f, cy + 184f, bw, "No Overcharge", ref _noOvercharge, "Stops your grab beam from overcharging.");
            DrawToggleRow(c1x + 16f, cy + 218f, bw, "Anti-Pit / Void Saver", ref _antiPit, "Warps you back to safe ground if falling into a pit.");
            DrawToggleRow(c1x + 16f, cy + 252f, bw, "Speed Hack", ref _speedHack, "Multiplies your walking and sprinting speed.");
            DrawSliderRow(1, c1x + 16f, cy + 286f, bw, "Speed Mult", ref _speedMult, 1f, 5f, "{0:0.0}x", "Movement speed multiplier up to 5.0x.");

            float halfW = (bw - 8f) * 0.5f;
            if (DrawActionButton(c1x + 16f, cy + 324f, halfW, 32f, "FULL HEAL SELF", true, "Instantly heals yourself +100 HP.")) DoFullHealSelf();
            if (DrawActionButton(c1x + 16f + halfW + 8f, cy + 324f, halfW, 32f, "TP TO SPAWN", false, "Teleports you back to the truck / spawn room.")) DoTeleportToSpawn();
            DrawText(c1x + 16f, cy + ch - 30f, bw, 20f, "Status: " + _playerStatus, GetAccent(1f), _lblSmallStyle);

            DrawToggleRow(c2x + 16f, cy + 48f, bw, "Super Jump & Air Jumps", ref _superJump, "Boosts jump force and grants extra mid-air jumps.");
            DrawSliderRow(2, c2x + 16f, cy + 80f, bw, "Jump Mult", ref _jumpMult, 1f, 4f, "{0:0.0}x", "Controls how high each jump launches you.");
            DrawToggleRow(c2x + 16f, cy + 114f, bw, "Noclip / Ghost Fly [" + _keyNoclip + "]", ref _noclip, "Fly freely through walls with WASD + Space/Ctrl.");
            DrawSliderRow(3, c2x + 16f, cy + 146f, bw, "Fly Speed", ref _noclipSpeed, 5f, 40f, "{0:0} m/s", "Adjusts your Noclip flying speed.");
            DrawToggleRow(c2x + 16f, cy + 182f, bw, "Fullbright & No Fog", ref _fullbright, "Removes dark fog and lights up the entire level.");
            DrawToggleRow(c2x + 16f, cy + 216f, bw, "Custom Camera FOV", ref _customFov, "Widens field of view beyond normal limits.");
            DrawSliderRow(4, c2x + 16f, cy + 248f, bw, "FOV", ref _playerFov, 75f, 135f, "{0:0} deg", "Camera field of view (75 to 135 degrees).");
            DrawToggleRow(c2x + 16f, cy + 284f, bw, "RGB Rainbow Player", ref _rgbPlayer, "Cycles your Semibot suit through rainbow colors.");
            if (DrawActionButton(c2x + 16f, cy + 324f, bw, 32f, "CLAIM CROWN", false, "Gives the lobby winner crown to yourself.")) DoClaimCrownSelf();
        }

        private void DrawTabGrabber(float c1x, float c2x, float cy, float cw, float ch)
        {
            DrawText(c1x + 18f, cy + 10f, cw - 36f, 22f, "Telekinesis & Grabber", Color.white, _lblBoldStyle);
            DrawText(c2x + 18f, cy + 10f, cw - 36f, 22f, "Battery, Weapons & Light", Color.white, _lblBoldStyle);

            float bw = cw - 32f;
            DrawToggleRow(c1x + 16f, cy + 50f, bw, "Super Grabber (Range & Power)", ref _superGrab, "Lift heavy valuables effortlessly from far away.");
            DrawSliderRow(5, c1x + 16f, cy + 86f, bw, "Grab Mult", ref _grabMult, 1f, 10f, "{0:0.0}x", "Multiplies grab range, lift strength, and throw power.");
            DrawToggleRow(c1x + 16f, cy + 122f, bw, "Grab Through Walls", ref _grabThroughWalls, "Removes wall collision from grab raycasts so you can grab through walls.");
            DrawToggleRow(c1x + 16f, cy + 158f, bw, "Weightless Held Objects", ref _zeroMassGrab, "Makes any object you grab weightless with zero gravity.");

            DrawToggleRow(c2x + 16f, cy + 50f, bw, "Infinite Battery (All Items)", ref _infBattery, "Keeps every tool, drone, and weapon at 100% battery.");
            DrawToggleRow(c2x + 16f, cy + 86f, bw, "OP Gun Mods (Laser/Rapid)", ref _gunMods, "Zero recoil, zero spread, rapid fire, no misfire/drain.");
            DrawToggleRow(c2x + 16f, cy + 122f, bw, "Super Flashlight (No Flicker)", ref _superFlashlight, "Makes your flashlight brighter and stops all flickering.");
        }

        private void DrawTabEspMap(float c1x, float c2x, float cy, float cw, float ch)
        {
            DrawText(c1x + 18f, cy + 10f, cw - 36f, 22f, "Entities, Players & Chams", Color.white, _lblBoldStyle);
            DrawText(c2x + 18f, cy + 10f, cw - 36f, 22f, "World ESP, Minimap & HUD", Color.white, _lblBoldStyle);

            float bw = cw - 32f;
            DrawToggleRow(c1x + 16f, cy + 48f, bw, "Enemy ESP (Name & HP)", ref _enemyEsp, "Shows monster names, health, and distance through walls.");
            DrawToggleRow(c1x + 16f, cy + 84f, bw, "Player ESP (Teammates)", ref _playerEsp, "Shows teammate names, HP or DEAD status through walls.");
            DrawToggleRow(c1x + 16f, cy + 120f, bw, "Death Head ESP (Fallen)", ref _deathHeadEsp, "Highlights fallen teammate heads for easy rescue.");
            DrawToggleRow(c1x + 16f, cy + 156f, bw, "Enemy Chams (Through Walls)", ref _enemyChams, "Highlights 3D enemy bodies through walls at any distance.");
            DrawToggleRow(c1x + 16f, cy + 192f, bw, "Two-Tone (Visible / Wall)", ref _chamsTwoTone, "Uses distinct highlight color when monster has line of sight.");
            if (DrawActionButton(c1x + 16f, cy + 230f, bw, 30f, "Chams Color: " + ChamsPresets[_chamsPresetIdx].Name + "  [Click]", false, "Cycles Chams color presets."))
                _chamsPresetIdx = (_chamsPresetIdx + 1) % ChamsPresets.Length;
            DrawSliderRow(11, c1x + 16f, cy + 270f, bw, "Chams Alpha", ref _chamsAlpha, 0.10f, 1.0f, "{0:0%}", "Adjusts enemy chams transparency.");
            DrawToggleRow(c1x + 16f, cy + 308f, bw, "Show Distance (Meters)", ref _showDist, "Displays exact distance in meters on ESP labels.");

            DrawToggleRow(c2x + 16f, cy + 48f, bw, "Valuable / Loot ESP ($)", ref _valuableEsp, "Shows valuable items and live dollar values.");
            DrawSliderRow(6, c2x + 16f, cy + 84f, bw, "Min Value", ref _minValFilter, 0f, 10000f, "${0:0}", "Hide cheap valuables below this dollar amount.");
            DrawToggleRow(c2x + 16f, cy + 120f, bw, "Shop / Tool / Upgrade ESP", ref _itemEsp, "Highlights upgrades, guns, drones, and medkits on the map.");
            DrawToggleRow(c2x + 16f, cy + 156f, bw, "Extraction Point ESP", ref _extractEsp, "Marks every incomplete Extraction Point.");
            DrawToggleRow(c2x + 16f, cy + 192f, bw, "Trap / Hazard ESP", ref _trapEsp, "Highlights active traps through walls.");
            DrawToggleRow(c2x + 16f, cy + 228f, bw, "Live Loot & Quota HUD", ref _lootHud, "Shows Map Loot $, Cart $, and Extraction Quota in corner.");
            DrawSliderRow(12, c2x + 16f, cy + 264f, bw, "ESP Distance", ref _espMaxDist, 10f, 200f, "{0:0}m", "Max range in meters for ESP and Chams.");
            if (DrawActionButton(c2x + 16f, cy + 308f, bw, 34f, "REVEAL ENTIRE MINIMAP", true, "Marks all rooms explored and reveals valuables on your handheld map."))
                DoRevealFullMinimap();
        }

        private void DrawTabPlayers(float c1x, float c2x, float cy, float cw, float ch)
        {
            DrawText(c1x + 18f, cy + 10f, cw - 36f, 22f, "Teammate Roster", Color.white, _lblBoldStyle);
            DrawText(c2x + 18f, cy + 10f, cw - 36f, 22f, "Selected Player Actions", Color.white, _lblBoldStyle);

            float bw = cw - 32f;
            List<PlayerAvatar> players = GetPlayersSafe();
            int count = (players != null) ? players.Count : 0;
            if (_selectedPlayerIdx >= count) _selectedPlayerIdx = Mathf.Max(0, count - 1);

            float listH = ch - 134f;
            float contentH = Mathf.Max(listH, count * 34f);
            float scrollY = BeginScrollBox(1, c1x + 16f, cy + 48f, bw, listH, contentH);
            try
            {
                if (count == 0)
                {
                    DrawText(6f, 8f, bw - 20f, 24f, "Join a run to list players.", new Color(0.62f, 0.65f, 0.78f), _lblSmallStyle);
                }
                else
                {
                    Vector3 myPos = (PlayerController.instance != null) ? PlayerController.instance.transform.position : Vector3.zero;
                    for (int i = 0; i < count; i++)
                    {
                        float ry = i * 34f - scrollY;
                        if (ry + 32f < 0f || ry > listH) continue;
                        PlayerAvatar pa = players[i];
                        if (pa == null) continue;
                        bool isLocal = GetF<bool>(pa, "isLocal", false);
                        bool isDead = GetF<bool>(pa, "deadSet", false) || GetF<bool>(pa, "isDisabled", false);
                        int hp = (pa.playerHealth != null) ? GetF<int>(pa.playerHealth, "health", 0) : 0;
                        int d = Mathf.RoundToInt(Vector3.Distance(myPos, pa.transform.position));
                        string left = GetPlayerDisplayName(pa, i) + (isLocal ? " [YOU]" : "") + " (" + d + "m)";
                        string right = isDead ? "[DEAD]" : (hp + " HP");
                        Color rCol = isDead ? new Color(1f, 0.35f, 0.45f) : new Color(0.25f, 0.95f, 0.62f);
                        if (DrawListRowButton(0f, ry, bw - 12f, 30f, left, right, rCol, _selectedPlayerIdx == i))
                            _selectedPlayerIdx = i;
                    }
                }
            }
            finally { EndScrollBox(); }

            float thirdW = (bw - 12f) / 3f;
            if (DrawActionButton(c1x + 16f, cy + ch - 76f, thirdW, 30f, "HEAL ALL", true, "Heals all players in the lobby.")) DoTeamBatch(0);
            if (DrawActionButton(c1x + 16f + thirdW + 6f, cy + ch - 76f, thirdW, 30f, "REVIVE ALL", false, "Revives every dead teammate.")) DoTeamBatch(1);
            if (DrawActionButton(c1x + 16f + (thirdW + 6f) * 2f, cy + ch - 76f, thirdW, 30f, "BRING HEADS", false, "Teleports all fallen teammate heads to you.")) DoTeamBatch(2);
            DrawText(c1x + 16f, cy + ch - 34f, bw, 20f, _teamStatus, GetAccent(1f), _lblSmallStyle);

            PlayerAvatar sel = (players != null && _selectedPlayerIdx >= 0 && _selectedPlayerIdx < count) ? players[_selectedPlayerIdx] : null;
            string selTitle = (sel != null) ? ("Target: " + GetPlayerDisplayName(sel, _selectedPlayerIdx)) : "Target: None";
            DrawText(c2x + 16f, cy + 48f, bw, 22f, selTitle, GetAccent(1f), _lblBoldStyle);

            if (DrawActionButton(c2x + 16f, cy + 84f, bw, 34f, "TELEPORT ME TO PLAYER", true, "Teleports you directly to the selected teammate."))
            {
                if (sel != null) { TeleportLocalPlayerTo(sel.transform.position + Vector3.up * 0.5f); _teamStatus = "Warped to " + GetPlayerDisplayName(sel, _selectedPlayerIdx) + "!"; }
            }
            if (DrawActionButton(c2x + 16f, cy + 128f, bw, 34f, "HEAL SELECTED PLAYER (+100 HP)", false, "Sends heal to the selected player."))
            {
                if (sel != null) DoHealPlayer(sel);
            }
            if (DrawActionButton(c2x + 16f, cy + 172f, bw, 34f, "REVIVE SELECTED PLAYER", false, "Revives the selected dead player / death head."))
            {
                if (sel != null) DoRevivePlayer(sel);
            }
            if (DrawActionButton(c2x + 16f, cy + 216f, bw, 34f, "BRING PLAYER / DEATH HEAD TO ME", false, "Brings dead player head or alive player in front of you."))
            {
                if (sel != null) DoBringPlayerOrHead(sel);
            }
            if (DrawActionButton(c2x + 16f, cy + 260f, bw, 34f, "GIVE LOBBY CROWN TO PLAYER", false, "Awards the winner crown to the selected player."))
            {
                if (sel != null && PunManager.instance != null)
                {
                    string sid = GetF<string>(sel, "steamID", "");
                    PunManager.instance.CrownPlayerSync(sid);
                    _teamStatus = "Crown given to " + GetPlayerDisplayName(sel, _selectedPlayerIdx) + "!";
                }
            }
        }

        private void DrawTabLootCart(float c1x, float c2x, float cy, float cw, float ch)
        {
            DrawText(c1x + 18f, cy + 10f, cw - 36f, 22f, "Valuables, Shop & Extractions", Color.white, _lblBoldStyle);
            DrawText(c2x + 18f, cy + 10f, cw - 36f, 22f, "Level Control & Target Teleport", Color.white, _lblBoldStyle);

            float bw = cw - 32f;
            float leftH = ch - 92f;
            float leftScroll = BeginScrollBox(2, c1x + 16f, cy + 48f, bw, leftH, 370f);
            try
            {
                float w = bw - 12f;
                DrawToggleRow(0f, 0f - leftScroll, w, "Unbreakable Valuables", ref _unbreakableValuables, "Valuables never take damage or lose dollar value.");
                DrawToggleRow(0f, 34f - leftScroll, w, "Silent Impacts (Zero Noise)", ref _silentImpacts, "Dropped items never alert enemies.");
                DrawToggleRow(0f, 68f - leftScroll, w, "Valuable Price Multiplier", ref _valMultiplier, "Multiplies the value of every valuable on the map.");
                DrawSliderRow(7, 0f, 102f - leftScroll, w, "Value Mult", ref _valMultAmount, 1f, 50f, "{0:0}x", "Scales valuable dollar values up to 50x.");
                DrawToggleRow(0f, 136f - leftScroll, w, "Free Shop ($0 / No Thief)", ref _freeShop, "Makes shop items cost $0 without triggering Shopkeeper.");
                DrawToggleRow(0f, 170f - leftScroll, w, "No Team-Wipe Game Over", ref _noTeamWipe, "Prevents run failure when all players die (Host).");

                float hw = (w - 8f) * 0.5f;
                if (DrawActionButton(0f, 208f - leftScroll, hw, 32f, "+$100K CURRENCY", true, "Adds +$100K run money.")) DoAddMoney();
                if (DrawActionButton(hw + 8f, 208f - leftScroll, hw, 32f, "MAX UPGRADES", false, "Sets all player upgrades to 10.")) DoMaxUpgrades();

                float tw = (w - 10f) / 3f;
                if (DrawActionButton(0f, 248f - leftScroll, tw, 32f, "VAL -> ME", false, "Pulls all valuables to your feet.")) DoTeleportValuables(0);
                if (DrawActionButton(tw + 5f, 248f - leftScroll, tw, 32f, "VAL -> EXTRACT", false, "Teleports valuables onto active Extraction.")) DoTeleportValuables(1);
                if (DrawActionButton((tw + 5f) * 2f, 248f - leftScroll, tw, 32f, "VAL -> CART", false, "Drops all valuables directly inside your Cart.")) DoTeleportValuables(2);

                if (DrawActionButton(0f, 288f - leftScroll, hw, 32f, "SUMMON CART", false, "Teleports carts directly in front of you.")) DoSummonCart();
                if (DrawActionButton(hw + 8f, 288f - leftScroll, hw, 32f, "UNLOCK EXTRACTS", false, "Unlocks all locked Extraction Points (Host).")) DoUnlockExtractions();
                if (DrawActionButton(0f, 328f - leftScroll, w, 32f, "ACTIVATE NEAREST EXTRACTION", false, "Remotely presses the nearest Extraction Point button.")) DoActivateNearestExtract();
            }
            finally { EndScrollBox(); }

            DrawText(c1x + 16f, cy + ch - 34f, bw, 20f, "Status: " + _lootStatus, GetAccent(1f), _lblSmallStyle);

            // Right Card: Level Buttons + Target Teleporter Browser
            float tw3 = (bw - 12f) / 3f;
            if (DrawActionButton(c2x + 16f, cy + 48f, tw3, 30f, "GO SHOP", false, "Transitions straight to the Shop level (Host).")) DoChangeLevelMode(0);
            if (DrawActionButton(c2x + 16f + tw3 + 6f, cy + 48f, tw3, 30f, "NEXT LEVEL", true, "Advances to the next Run level (Host).")) DoChangeLevelMode(1);
            if (DrawActionButton(c2x + 16f + (tw3 + 6f) * 2f, cy + 48f, tw3, 30f, "RESTART", false, "Reloads current level cleanly (Host).")) DoChangeLevelMode(2);

            string[] cats = new string[] { "Valuables", "Extractions", "Enemies" };
            for (int c = 0; c < 3; c++)
            {
                if (DrawActionButton(c2x + 16f + c * (tw3 + 6f), cy + 88f, tw3, 28f, cats[c], _tpBrowserCat == c, "Browse and teleport to " + cats[c] + "."))
                {
                    _tpBrowserCat = c;
                    RefreshSceneCaches();
                }
            }

            float broH = ch - 134f;
            Vector3 myPos = (PlayerController.instance != null) ? PlayerController.instance.transform.position : Vector3.zero;
            if (_tpBrowserCat == 0)
            {
                List<ValuableObject> sorted = new List<ValuableObject>();
                if (_cachedValuables != null)
                {
                    for (int i = 0; i < _cachedValuables.Length; i++) if (_cachedValuables[i] != null) sorted.Add(_cachedValuables[i]);
                }
                sorted.Sort((a, b) => GetF<float>(b, "dollarValueCurrent", 0f).CompareTo(GetF<float>(a, "dollarValueCurrent", 0f)));
                float sy = BeginScrollBox(3, c2x + 16f, cy + 124f, bw, broH, Mathf.Max(broH, sorted.Count * 32f));
                try
                {
                    for (int i = 0; i < sorted.Count; i++)
                    {
                        float ry = i * 32f - sy;
                        if (ry + 30f < 0f || ry > broH) continue;
                        ValuableObject vo = sorted[i];
                        int valInt = Mathf.RoundToInt(GetF<float>(vo, "dollarValueCurrent", 0f));
                        int dist = Mathf.RoundToInt(Vector3.Distance(myPos, vo.transform.position));
                        string nm = vo.name.Replace("(Clone)", "").Replace("Valuable ", "");
                        if (DrawListRowButton(0f, ry, bw - 12f, 28f, nm + " (" + dist + "m)", "$" + valInt, new Color(0.35f, 1f, 0.65f), false))
                        {
                            TeleportLocalPlayerTo(vo.transform.position + Vector3.up * 0.8f);
                            _lootStatus = "Warped to " + nm + " ($" + valInt + ")!";
                        }
                    }
                }
                finally { EndScrollBox(); }
            }
            else if (_tpBrowserCat == 1)
            {
                int cnt = (_cachedExtracts != null) ? _cachedExtracts.Length : 0;
                float sy = BeginScrollBox(3, c2x + 16f, cy + 124f, bw, broH, Mathf.Max(broH, cnt * 32f));
                try
                {
                    for (int i = 0; i < cnt; i++)
                    {
                        float ry = i * 32f - sy;
                        if (ry + 30f < 0f || ry > broH) continue;
                        ExtractionPoint ex = _cachedExtracts[i];
                        if (ex == null) continue;
                        int st = Convert.ToInt32(GetRawF(ex, "currentState") ?? 0);
                        int dist = Mathf.RoundToInt(Vector3.Distance(myPos, ex.transform.position));
                        string stStr = (st == 7) ? "DONE" : (st == 2 || st == 3 || st == 4 || st == 6 || st == 8) ? "ACTIVE" : "IDLE";
                        if (DrawListRowButton(0f, ry, bw - 12f, 28f, "Extraction #" + (i + 1) + " (" + dist + "m)", stStr, st == 7 ? Color.gray : GetAccent(1f), false))
                        {
                            TeleportLocalPlayerTo(ex.transform.position + Vector3.up * 0.9f);
                            _lootStatus = "Warped to Extraction #" + (i + 1) + "!";
                        }
                    }
                }
                finally { EndScrollBox(); }
            }
            else
            {
                int cnt = (_cachedEnemies != null) ? _cachedEnemies.Length : 0;
                float sy = BeginScrollBox(3, c2x + 16f, cy + 124f, bw, broH, Mathf.Max(broH, cnt * 32f));
                try
                {
                    for (int i = 0; i < cnt; i++)
                    {
                        float ry = i * 32f - sy;
                        if (ry + 30f < 0f || ry > broH) continue;
                        EnemyParent ep = _cachedEnemies[i];
                        if (ep == null) continue;
                        Enemy en = GetF<Enemy>(ep, "Enemy", null);
                        bool sp = GetF<bool>(ep, "Spawned", false);
                        Vector3 pos = (en != null) ? en.transform.position : ep.transform.position;
                        int dist = Mathf.RoundToInt(Vector3.Distance(myPos, pos));
                        string nm = string.IsNullOrEmpty(ep.enemyName) ? ep.name : ep.enemyName;
                        if (DrawListRowButton(0f, ry, bw - 12f, 28f, nm + " (" + dist + "m)", sp ? "ACTIVE" : "IDLE", sp ? new Color(1f, 0.45f, 0.55f) : Color.gray, false))
                        {
                            TeleportLocalPlayerTo(pos + Vector3.up * 1.1f);
                            _lootStatus = "Warped to " + nm + "!";
                        }
                    }
                }
                finally { EndScrollBox(); }
            }
        }

        private void DrawTabSpawner(float c1x, float c2x, float cy, float cw, float ch)
        {
            DrawText(c1x + 18f, cy + 10f, cw - 36f, 22f, "Catalog Items & Upgrades", Color.white, _lblBoldStyle);
            DrawText(c2x + 18f, cy + 10f, cw - 36f, 22f, "Valuables, Cash & Enemies", Color.white, _lblBoldStyle);

            float bw = cw - 32f;
            float fw = (bw - 15f) / 4f;
            string[] filters = new string[] { "All", "Upgrades", "Combat", "Gear" };
            for (int f = 0; f < 4; f++)
            {
                if (DrawActionButton(c1x + 16f + f * (fw + 5f), cy + 48f, fw, 26f, filters[f], _spawnItemFilter == f, "Filter catalog items."))
                    _spawnItemFilter = f;
            }

            List<Item> items = new List<Item>();
            if (StatsManager.instance != null && StatsManager.instance.itemDictionary != null)
            {
                foreach (var kv in StatsManager.instance.itemDictionary)
                {
                    Item it = kv.Value;
                    if (it == null) continue;
                    int tp = (int)it.itemType;
                    if (_spawnItemFilter == 1 && tp != 3 && tp != 4) continue;
                    if (_spawnItemFilter == 2 && tp != 6 && tp != 7 && tp != 9 && tp != 11 && tp != 13 && tp != 15 && tp != 0 && tp != 10) continue;
                    if (_spawnItemFilter == 3 && (tp == 3 || tp == 4 || tp == 6 || tp == 7 || tp == 9 || tp == 11 || tp == 13 || tp == 15 || tp == 0 || tp == 10)) continue;
                    items.Add(it);
                }
            }

            float list1H = ch - 134f;
            float sy1 = BeginScrollBox(4, c1x + 16f, cy + 82f, bw, list1H, Mathf.Max(list1H, items.Count * 32f));
            try
            {
                if (items.Count == 0)
                {
                    DrawText(6f, 8f, bw - 20f, 24f, "Join a run to populate StatsManager catalog.", new Color(0.62f, 0.65f, 0.78f), _lblSmallStyle);
                }
                else
                {
                    for (int i = 0; i < items.Count; i++)
                    {
                        float ry = i * 32f - sy1;
                        if (ry + 30f < 0f || ry > list1H) continue;
                        Item it = items[i];
                        string nm = string.IsNullOrEmpty(it.itemName) ? it.name : it.itemName;
                        if (DrawListRowButton(0f, ry, bw - 12f, 28f, nm, "[SPAWN " + _spawnQty + "x]", GetAccent(1f), false))
                            DoSpawnCatalogItem(it, _spawnQty);
                    }
                }
            }
            finally { EndScrollBox(); }

            float qtyW = 86f;
            if (DrawActionButton(c1x + 16f, cy + ch - 42f, qtyW, 28f, "Qty: " + _spawnQty + "x", false, "Toggle between spawning 1x or 3x."))
                _spawnQty = (_spawnQty == 1) ? 3 : 1;
            DrawText(c1x + 110f, cy + ch - 38f, bw - 94f, 22f, _spawnStatus, GetAccent(1f), _lblSmallStyle);

            // Right Card: Valuables & Cash vs Enemies
            float hw = (bw - 8f) * 0.5f;
            if (DrawActionButton(c2x + 16f, cy + 48f, hw, 28f, "Valuables & Cash", _spawnRightMode == 0, "Spawn valuables or money bags.")) _spawnRightMode = 0;
            if (DrawActionButton(c2x + 16f + hw + 8f, cy + 48f, hw, 28f, "Enemies", _spawnRightMode == 1, "Spawn monsters from EnemyDirector.")) _spawnRightMode = 1;

            if (_spawnRightMode == 0)
            {
                float tw = (bw - 10f) / 3f;
                if (DrawActionButton(c2x + 16f, cy + 84f, tw, 28f, "CASH SM", false, "Spawn small surplus money bag.")) DoSpawnSurplusBag(0);
                if (DrawActionButton(c2x + 16f + tw + 5f, cy + 84f, tw, 28f, "CASH MED", false, "Spawn medium surplus money bag.")) DoSpawnSurplusBag(1);
                if (DrawActionButton(c2x + 16f + (tw + 5f) * 2f, cy + 84f, tw, 28f, "CASH BIG", true, "Spawn big surplus money bag.")) DoSpawnSurplusBag(2);

                List<PrefabRef> valRefs = new List<PrefabRef>();
                HashSet<string> seenNames = new HashSet<string>();
                if (LevelGenerator.Instance != null && LevelGenerator.Instance.Level != null && LevelGenerator.Instance.Level.ValuablePresets != null)
                {
                    var presets = LevelGenerator.Instance.Level.ValuablePresets;
                    for (int p = 0; p < presets.Count; p++)
                    {
                        LevelValuables lv = presets[p];
                        if (lv == null) continue;
                        List<PrefabRef>[] buckets = new List<PrefabRef>[] { lv.tiny, lv.small, lv.medium, lv.big, lv.wide, lv.tall, lv.veryTall };
                        for (int b = 0; b < buckets.Length; b++)
                        {
                            if (buckets[b] == null) continue;
                            for (int k = 0; k < buckets[b].Count; k++)
                            {
                                PrefabRef pr = buckets[b][k];
                                if (pr != null && !string.IsNullOrEmpty(pr.PrefabName) && seenNames.Add(pr.PrefabName))
                                    valRefs.Add(pr);
                            }
                        }
                    }
                }

                float list2H = ch - 130f;
                float sy2 = BeginScrollBox(5, c2x + 16f, cy + 118f, bw, list2H, Mathf.Max(list2H, valRefs.Count * 32f));
                try
                {
                    if (valRefs.Count == 0)
                        DrawText(6f, 8f, bw - 20f, 24f, "Join a level to list ValuablePresets.", new Color(0.62f, 0.65f, 0.78f), _lblSmallStyle);
                    else
                    {
                        for (int i = 0; i < valRefs.Count; i++)
                        {
                            float ry = i * 32f - sy2;
                            if (ry + 30f < 0f || ry > list2H) continue;
                            PrefabRef pr = valRefs[i];
                            string nm = pr.PrefabName.Replace("Valuable ", "");
                            if (DrawListRowButton(0f, ry, bw - 12f, 28f, nm, "[SPAWN " + _spawnQty + "x]", new Color(0.35f, 1f, 0.65f), false))
                                DoSpawnValuablePrefab(pr, nm, _spawnQty);
                        }
                    }
                }
                finally { EndScrollBox(); }
            }
            else
            {
                List<EnemySetup> setups = new List<EnemySetup>();
                HashSet<string> seen = new HashSet<string>();
                if (EnemyDirector.instance != null)
                {
                    List<EnemySetup>[] tiers = new List<EnemySetup>[] { EnemyDirector.instance.enemiesDifficulty1, EnemyDirector.instance.enemiesDifficulty2, EnemyDirector.instance.enemiesDifficulty3 };
                    for (int t = 0; t < tiers.Length; t++)
                    {
                        if (tiers[t] == null) continue;
                        for (int i = 0; i < tiers[t].Count; i++)
                        {
                            EnemySetup es = tiers[t][i];
                            if (es != null && seen.Add(es.name)) setups.Add(es);
                        }
                    }
                }

                float list2H = ch - 96f;
                float sy2 = BeginScrollBox(5, c2x + 16f, cy + 84f, bw, list2H, Mathf.Max(list2H, setups.Count * 32f));
                try
                {
                    if (setups.Count == 0)
                        DrawText(6f, 8f, bw - 20f, 24f, "EnemyDirector catalog unavailable.", new Color(0.62f, 0.65f, 0.78f), _lblSmallStyle);
                    else
                    {
                        for (int i = 0; i < setups.Count; i++)
                        {
                            float ry = i * 32f - sy2;
                            if (ry + 30f < 0f || ry > list2H) continue;
                            EnemySetup es = setups[i];
                            if (DrawListRowButton(0f, ry, bw - 12f, 28f, es.name, "[SPAWN]", new Color(1f, 0.42f, 0.55f), false))
                                DoSpawnEnemySetup(es);
                        }
                    }
                }
                finally { EndScrollBox(); }
            }
        }

        private void DrawTabEnemies(float c1x, float c2x, float cy, float cw, float ch)
        {
            DrawText(c1x + 18f, cy + 10f, cw - 36f, 22f, "Elimination, Freeze & Stealth", Color.white, _lblBoldStyle);
            DrawText(c2x + 18f, cy + 10f, cw - 36f, 22f, "Drop Exploits", Color.white, _lblBoldStyle);

            float bw = cw - 32f;
            float hw = (bw - 8f) * 0.5f;
            if (DrawActionButton(c1x + 16f, cy + 50f, hw, 32f, "KILL ALL SPAWNED", true, "Instantly kills every active monster on the map.")) DoKillAllEnemies(false);
            if (DrawActionButton(c1x + 16f + hw + 8f, cy + 50f, hw, 32f, "SET ALL TO 1 HP", false, "Drops every monster to 1 HP for 1-hit kills.")) DoKillAllEnemies(true);
            if (DrawActionButton(c1x + 16f, cy + 90f, hw, 32f, "DESPAWN ALL", false, "Forces all monsters to despawn immediately.")) DoDespawnAllEnemies();
            if (DrawActionButton(c1x + 16f + hw + 8f, cy + 90f, hw, 32f, "FREEZE ALL (15s)", false, "Freezes all active monsters for 15 seconds.")) DoFreezeAllEnemies(15f);
            if (DrawActionButton(c1x + 16f, cy + 130f, bw, 32f, "DISABLE ALL TRAPS", false, "Disables/destroys active traps across the map.")) DoDisableAllTraps();

            DrawToggleRow(c1x + 16f, cy + 178f, bw, "Kill Aura (Auto-Kill All)", ref _killAura, "Automatically kills any monster as soon as it spawns.");
            DrawToggleRow(c1x + 16f, cy + 214f, bw, "Blind / Ghost Mode (No Aggro)", ref _blindEnemies, "Disables enemy vision, chasing & investigation toward you.");
            DrawToggleRow(c1x + 16f, cy + 250f, bw, "Perma-Freeze All Enemies", ref _freezeEnemies, "Continuously freezes all spawned enemies in place.");

            DrawToggleRow(c2x + 16f, cy + 50f, bw, "Force Valuable Orb Drops", ref _forceValuableDrops, "Forces every killed monster to drop a valuable orb.");

            FillRoundBox(c2x + 16f, cy + 94f, bw, 56f, 12, new Color(0.022f, 0.018f, 0.042f, _menuAlpha * 0.8f), new Color(0.32f, 0.30f, 0.52f, 0.22f));
            DrawText(c2x + 26f, cy + 102f, bw - 20f, 20f, "Status: " + _enemyStatus, GetAccent(1f), _lblSmallStyle);
        }

        private void DrawTabConfig(float c1x, float c2x, float cy, float cw, float ch)
        {
            DrawText(c1x + 18f, cy + 10f, cw - 36f, 22f, "Config Profiles & Appearance", Color.white, _lblBoldStyle);
            DrawText(c2x + 18f, cy + 10f, cw - 36f, 22f, "Custom Hotkeys (Click to Bind)", Color.white, _lblBoldStyle);

            float bw = cw - 32f;
            for (int s = 0; s < 5; s++)
            {
                float sy = cy + 48f + s * 36f;
                bool sel = (_selectedSlot == s);
                bool ex = SlotExists(s);
                FillRoundBox(c1x + 14f, sy, cw - 28f, 30f, 10, sel ? GetAccent(0.18f) : new Color(0.04f, 0.035f, 0.075f, _menuAlpha * 0.78f), sel ? GetAccent(0.75f) : new Color(0.32f, 0.30f, 0.52f, 0.22f));
                DrawText(c1x + 24f, sy, cw - 110f, 30f, "Slot " + (s + 1) + (s == 0 ? " (Legit)" : s == 1 ? " (Rage)" : ""), sel ? Color.white : new Color(0.8f, 0.83f, 0.92f), _lblStyle);
                DrawText(c1x + cw - 86f, sy, 66f, 30f, ex ? "[SAVED]" : "[EMPTY]", ex ? new Color(0.1f, 0.92f, 0.55f) : new Color(0.45f, 0.48f, 0.62f), _lblSmallStyle);
                if (Event.current.type == EventType.MouseDown && Event.current.button == 0 && new Rect(c1x + 14f, sy, cw - 28f, 30f).Contains(Event.current.mousePosition))
                {
                    _selectedSlot = s;
                    Event.current.Use();
                }
            }

            float hw = (bw - 8f) * 0.5f;
            if (DrawActionButton(c1x + 16f, cy + 236f, hw, 32f, "SAVE SLOT", true, "Saves all toggles, sliders & keybinds to selected slot."))
                SaveConfigSlot(_selectedSlot);
            if (DrawActionButton(c1x + 16f + hw + 8f, cy + 236f, hw, 32f, "LOAD SLOT", false, "Loads saved settings from selected slot."))
                LoadConfigSlot(_selectedSlot);

            bool autoLoad = (_startupSlot == _selectedSlot);
            bool prevAuto = autoLoad;
            DrawToggleRow(c1x + 16f, cy + 280f, bw, "Auto-Load Slot on Startup", ref autoLoad, "Automatically loads this profile next time you inject.");
            if (autoLoad != prevAuto)
            {
                _startupSlot = autoLoad ? _selectedSlot : -1;
                SaveStartupSlot();
            }
            DrawSliderRow(9, c1x + 16f, cy + 318f, bw, "Glass Alpha", ref _menuAlpha, 0.50f, 0.98f, "{0:0%}", "Adjusts frosted glass transparency.");
            DrawSliderRow(10, c1x + 16f, cy + 354f, bw, "Menu Scale", ref _uiScaleMult, 0.70f, 1.50f, "{0:0.00}x", "Resizes menu UI scale.");
            DrawText(c1x + 16f, cy + ch - 30f, bw, 20f, _cfgStatus, GetAccent(1f), _lblSmallStyle);

            // Right Card: Keybinds
            string[] bindNames = { "Menu Toggle", "Noclip Fly", "TP to Spawn", "Kill All Enemies", "Unload Menu" };
            KeyCode[] bindVals = { _keyMenu, _keyNoclip, _keyTpSpawn, _keyKillAll, _keyUnload };
            for (int b = 0; b < bindNames.Length; b++)
            {
                float by = cy + 48f + b * 42f;
                bool capturing = (_rebindingSlot == b);
                DrawText(c2x + 16f, by, bw - 120f, 32f, bindNames[b], new Color(0.90f, 0.93f, 0.98f), _lblStyle);
                string btnTxt = capturing ? "[PRESS KEY...]" : ("[" + bindVals[b].ToString() + "]");
                if (DrawActionButton(c2x + 16f + bw - 116f, by, 116f, 30f, btnTxt, capturing, "Click and press any key (ESC to cancel)."))
                    _rebindingSlot = capturing ? -1 : b;
            }
        }

        private void DrawTooltipOverlay(float vw, float vh)
        {
            if (string.IsNullOrEmpty(_activeTooltip) || Event.current.type != EventType.Repaint) return;
            Vector2 sz = _lblSmallStyle.CalcSize(new GUIContent(_activeTooltip));
            float tw = Mathf.Min(360f, sz.x + 22f);
            float th = 28f;
            float tx = Mathf.Clamp(_tooltipPos.x + 14f, 6f, Mathf.Max(6f, vw - tw - 6f));
            float ty = Mathf.Clamp(_tooltipPos.y + 18f, 6f, Mathf.Max(6f, vh - th - 6f));
            FillRoundBox(tx, ty, tw, th, 8, new Color(0.02f, 0.018f, 0.042f, 0.96f), GetAccent(0.85f));
            DrawText(tx + 10f, ty, tw - 20f, th, _activeTooltip, Color.white, _lblSmallStyle);
        }

        private void DrawCard(float x, float y, float w, float h)
        {
            FillRoundBox(x, y, w, h, 18, new Color(0.063f, 0.059f, 0.102f, _menuAlpha * 0.65f), new Color(1f, 1f, 1f, 0.07f));
            GUI.color = new Color(1f, 1f, 1f, 0.06f);
            GUI.DrawTexture(new Rect(x + 16f, y + 36f, w - 32f, 1f), _whiteTex);
            GUI.color = Color.white;
        }

        private bool WorldToGuiScreen(Camera cam, Vector3 wp, out float sx, out float sy)
        {
            Vector3 vp = cam.WorldToViewportPoint(wp);
            if (vp.z <= 0.1f || vp.x < -0.08f || vp.x > 1.08f || vp.y < -0.08f || vp.y > 1.08f)
            {
                sx = 0f;
                sy = 0f;
                return false;
            }
            sx = vp.x * Screen.width;
            sy = (1f - vp.y) * Screen.height;
            return true;
        }

        private void DrawEspPill(float cx, float cy, float minH, string text, Color textCol, Color fillCol, Color borderCol)
        {
            if (Event.current.type != EventType.Repaint || string.IsNullOrEmpty(text)) return;
            Vector2 sz = _espStyle.CalcSize(new GUIContent(text));
            float pillW = Mathf.Max(64f, Mathf.Ceil((sz.x + 22f) / 8f) * 8f);
            float pillH = Mathf.Max(minH, Mathf.Ceil(sz.y) + 6f);
            float x = Mathf.Round(cx - pillW * 0.5f);
            float y = Mathf.Round(cy - pillH * 0.5f);
            FillRoundBox(x, y, pillW, pillH, 7, fillCol, borderCol);
            DrawText(x, y, pillW, pillH, text, textCol, _espStyle);
        }

        private void DrawLootHudOverlay()
        {
            if (!_lootHud || Event.current.type != EventType.Repaint) return;
            Matrix4x4 prevMatrix = GUI.matrix;
            Color prevColor = GUI.color;
            GUI.matrix = Matrix4x4.identity;
            GUI.color = Color.white;
            try
            {
                int mapTotal = 0;
                int valCount = 0;
                if (_cachedValuables != null)
                {
                    for (int i = 0; i < _cachedValuables.Length; i++)
                    {
                        if (_cachedValuables[i] == null) continue;
                        mapTotal += Mathf.RoundToInt(GetF<float>(_cachedValuables[i], "dollarValueCurrent", 0f));
                        valCount++;
                    }
                }
                int cartTotal = 0;
                if (_cachedCarts != null)
                {
                    for (int i = 0; i < _cachedCarts.Length; i++)
                    {
                        if (_cachedCarts[i] != null) cartTotal += GetF<int>(_cachedCarts[i], "haulCurrent", 0);
                    }
                }
                int goal = (RoundDirector.instance != null) ? GetF<int>(RoundDirector.instance, "haulGoal", 0) : 0;
                int exHaul = 0;
                if (RoundDirector.instance != null) exHaul = GetF<int>(RoundDirector.instance, "currentHaul", 0);

                float hw = 252f, hh = 76f;
                float hx = Screen.width - hw - 18f, hy = 18f;
                FillRoundBox(hx, hy, hw, hh, 12, new Color(0.025f, 0.025f, 0.048f, 0.86f), GetAccent(0.85f));
                DrawText(hx + 12f, hy + 8f, hw - 24f, 18f, "MARS · LIVE LOOT TRACKER", GetAccent(1f), _lblSmallStyle);
                DrawText(hx + 12f, hy + 28f, hw - 24f, 18f, "Map Loot (" + valCount + "): $" + mapTotal, new Color(0.45f, 1f, 0.72f), _lblSmallStyle);
                DrawText(hx + 12f, hy + 48f, hw - 24f, 18f, "Cart: $" + cartTotal + "  |  Extract: $" + exHaul + "/$" + goal, Color.white, _lblSmallStyle);
            }
            finally
            {
                GUI.matrix = prevMatrix;
                GUI.color = prevColor;
            }
        }

        private void DrawEspOverlay()
        {
            if (!_enemyEsp && !_playerEsp && !_deathHeadEsp && !_valuableEsp && !_itemEsp && !_extractEsp && !_trapEsp) return;
            if (Event.current.type != EventType.Repaint) return;
            Camera cam = Camera.main;
            if (cam == null) return;

            Matrix4x4 prevMatrix = GUI.matrix;
            Color prevColor = GUI.color;
            GUI.matrix = Matrix4x4.identity;
            GUI.color = Color.white;
            try
            {
                Vector3 camPos = cam.transform.position;

                if (_enemyEsp && _cachedEnemies != null)
                {
                    for (int i = 0; i < _cachedEnemies.Length; i++)
                    {
                        EnemyParent ep = _cachedEnemies[i];
                        if (ep == null || !ep.gameObject.activeInHierarchy) continue;
                        bool isSpawned = GetF<bool>(ep, "Spawned", false);
                        GameObject enableObj = GetF<GameObject>(ep, "EnableObject", null);
                        if (!isSpawned && (enableObj == null || !enableObj.activeInHierarchy)) continue;

                        Enemy en = GetF<Enemy>(ep, "Enemy", null);
                        if (en == null) continue;
                        EnemyHealth eh = en.GetComponent<EnemyHealth>();
                        if (eh != null && GetF<bool>(eh, "dead", false)) continue;

                        Renderer er = FindPrimaryEnemyRenderer(ep, en, eh);
                        Vector3 wp;
                        if (er != null && er.bounds.size.sqrMagnitude > 0.0001f)
                            wp = er.bounds.center + Vector3.up * (er.bounds.extents.y + 0.35f);
                        else
                        {
                            Transform ct = GetF<Transform>(en, "CenterTransform", null);
                            wp = ((ct != null) ? ct.position : en.transform.position) + Vector3.up * 0.9f;
                        }

                        float distF = Vector3.Distance(camPos, wp);
                        if (distF > _espMaxDist) continue;
                        float sx, sy;
                        if (!WorldToGuiScreen(cam, wp, out sx, out sy)) continue;

                        int hp = (eh != null) ? GetF<int>(eh, "healthCurrent", 0) : 0;
                        string lbl = string.IsNullOrEmpty(ep.enemyName) ? "Enemy" : ep.enemyName;
                        if (eh != null) lbl += " [" + hp + " HP]";
                        if (_showDist) lbl += " (" + Mathf.RoundToInt(distF) + "m)";
                        DrawEspPill(sx, sy, 22f, lbl, new Color(1f, 0.72f, 0.78f), new Color(0.02f, 0.015f, 0.04f, 0.80f), new Color(0.95f, 0.25f, 0.38f, 0.88f));
                    }
                }

                if (_playerEsp)
                {
                    List<PlayerAvatar> players = GetPlayersSafe();
                    if (players != null)
                    {
                        for (int i = 0; i < players.Count; i++)
                        {
                            PlayerAvatar pa = players[i];
                            if (pa == null || GetF<bool>(pa, "isLocal", false)) continue;
                            bool isDead = GetF<bool>(pa, "deadSet", false) || GetF<bool>(pa, "isDisabled", false);
                            Vector3 wp = pa.transform.position + Vector3.up * 1.45f;
                            float distF = Vector3.Distance(camPos, wp);
                            if (distF > _espMaxDist) continue;
                            float sx, sy;
                            if (!WorldToGuiScreen(cam, wp, out sx, out sy)) continue;
                            int hp = (pa.playerHealth != null) ? GetF<int>(pa.playerHealth, "health", 0) : 0;
                            string lbl = GetPlayerDisplayName(pa, i) + (isDead ? " [DEAD]" : (" [" + hp + " HP]"));
                            if (_showDist) lbl += " (" + Mathf.RoundToInt(distF) + "m)";
                            DrawEspPill(sx, sy, 22f, lbl, new Color(0.55f, 0.85f, 1f), new Color(0.02f, 0.02f, 0.05f, 0.80f), new Color(0.25f, 0.65f, 1f, 0.88f));
                        }
                    }
                }

                if (_deathHeadEsp && _cachedDeathHeads != null)
                {
                    for (int i = 0; i < _cachedDeathHeads.Length; i++)
                    {
                        PlayerDeathHead pdh = _cachedDeathHeads[i];
                        if (pdh == null || !pdh.gameObject.activeInHierarchy) continue;
                        Vector3 wp = pdh.transform.position + Vector3.up * 0.45f;
                        float distF = Vector3.Distance(camPos, wp);
                        if (distF > _espMaxDist) continue;
                        float sx, sy;
                        if (!WorldToGuiScreen(cam, wp, out sx, out sy)) continue;
                        string pname = (pdh.playerAvatar != null) ? GetPlayerDisplayName(pdh.playerAvatar, i) : "Player";
                        string lbl = pname + " HEAD";
                        if (_showDist) lbl += " (" + Mathf.RoundToInt(distF) + "m)";
                        DrawEspPill(sx, sy, 20f, lbl, new Color(1f, 0.85f, 0.40f), new Color(0.04f, 0.02f, 0.02f, 0.82f), new Color(0.98f, 0.62f, 0.12f, 0.88f));
                    }
                }

                if (_valuableEsp && _cachedValuables != null)
                {
                    for (int i = 0; i < _cachedValuables.Length; i++)
                    {
                        ValuableObject vo = _cachedValuables[i];
                        if (vo == null) continue;
                        float valCur = GetF<float>(vo, "dollarValueCurrent", 0f);
                        if (valCur < _minValFilter) continue;
                        Renderer vr = vo.GetComponentInChildren<Renderer>();
                        Vector3 wp = (vr != null) ? vr.bounds.center : vo.transform.position;
                        float distF = Vector3.Distance(camPos, wp);
                        if (distF > _espMaxDist) continue;
                        float sx, sy;
                        if (!WorldToGuiScreen(cam, wp, out sx, out sy)) continue;
                        string lbl = "$" + Mathf.RoundToInt(valCur);
                        if (_showDist) lbl += " [" + Mathf.RoundToInt(distF) + "m]";
                        DrawEspPill(sx, sy, 20f, lbl, new Color(0.45f, 1f, 0.72f), new Color(0.02f, 0.03f, 0.02f, 0.78f), new Color(0.15f, 0.90f, 0.55f, 0.82f));
                    }
                }

                if (_itemEsp && _cachedItems != null)
                {
                    for (int i = 0; i < _cachedItems.Length; i++)
                    {
                        ItemAttributes ia = _cachedItems[i];
                        if (ia == null || !ia.gameObject.activeInHierarchy) continue;
                        Vector3 wp = ia.transform.position + Vector3.up * 0.35f;
                        float distF = Vector3.Distance(camPos, wp);
                        if (distF > _espMaxDist) continue;
                        float sx, sy;
                        if (!WorldToGuiScreen(cam, wp, out sx, out sy)) continue;
                        string nm = (ia.item != null && !string.IsNullOrEmpty(ia.item.itemName)) ? ia.item.itemName : ia.name.Replace("(Clone)", "");
                        if (_showDist) nm += " (" + Mathf.RoundToInt(distF) + "m)";
                        DrawEspPill(sx, sy, 20f, nm, new Color(0.95f, 0.80f, 1f), new Color(0.03f, 0.02f, 0.05f, 0.78f), new Color(0.75f, 0.42f, 1f, 0.82f));
                    }
                }

                if (_extractEsp && _cachedExtracts != null)
                {
                    FieldInfo fiExState = FindField(typeof(ExtractionPoint), "currentState");
                    for (int i = 0; i < _cachedExtracts.Length; i++)
                    {
                        ExtractionPoint ex = _cachedExtracts[i];
                        if (ex == null || !ex.isActiveAndEnabled || !ex.gameObject.activeInHierarchy) continue;
                        if (fiExState != null)
                        {
                            object st = fiExState.GetValue(ex);
                            if (st != null && Convert.ToInt32(st) == 7) continue;
                        }
                        Vector3 wp = ex.transform.position + Vector3.up * 0.8f;
                        float distF = Vector3.Distance(camPos, wp);
                        if (distF > _espMaxDist) continue;
                        float sx, sy;
                        if (!WorldToGuiScreen(cam, wp, out sx, out sy)) continue;
                        string lbl = _showDist ? ("EXTRACT (" + Mathf.RoundToInt(distF) + "m)") : "EXTRACT";
                        DrawEspPill(sx, sy, 22f, lbl, GetAccent(1f), new Color(0.02f, 0.02f, 0.05f, 0.82f), GetAccent(0.88f));
                    }
                }

                if (_trapEsp && _cachedTraps != null)
                {
                    for (int i = 0; i < _cachedTraps.Length; i++)
                    {
                        Trap tr = _cachedTraps[i];
                        if (tr == null || !tr.gameObject.activeInHierarchy) continue;
                        Vector3 wp = tr.transform.position + Vector3.up * 0.35f;
                        float distF = Vector3.Distance(camPos, wp);
                        if (distF > _espMaxDist) continue;
                        float sx, sy;
                        if (!WorldToGuiScreen(cam, wp, out sx, out sy)) continue;
                        string lbl = _showDist ? ("TRAP (" + Mathf.RoundToInt(distF) + "m)") : "TRAP";
                        DrawEspPill(sx, sy, 20f, lbl, new Color(1f, 0.55f, 0.25f), new Color(0.04f, 0.02f, 0.01f, 0.82f), new Color(0.98f, 0.45f, 0.08f, 0.86f));
                    }
                }
            }
            finally
            {
                GUI.matrix = prevMatrix;
                GUI.color = prevColor;
            }
        }
    }
}
