@echo off
cd /d "%~dp0"
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
if exist build_env.local.bat call build_env.local.bat
if not defined SDK set "SDK=C:\path\to\ReadyOrNot\CppSDK"
if not defined REPO_MANAGED set "REPO_MANAGED=C:\path\to\REPO\REPO_Data\Managed"
if not defined HASTE_MANAGED set "HASTE_MANAGED=C:\path\to\Haste\Haste_Data\Managed"
if not defined CSC set "CSC=C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
if not exist build\obj mkdir build\obj
if not exist build\dlls mkdir build\dlls
if not exist build\obj\Basic.obj (
  if exist ..\RoNMenu_v2\obj_v2\Basic.obj (
    copy /y ..\RoNMenu_v2\obj_v2\Basic.obj build\obj\ >nul
    copy /y ..\RoNMenu_v2\obj_v2\CoreUObject_functions.obj build\obj\ >nul
    copy /y ..\RoNMenu_v2\obj_v2\Engine_functions.obj build\obj\ >nul
  ) else (
    echo [0/10] Compiling SDK base objects...
    cl /nologo /std:c++20 /O2 /MD /EHsc /bigobj /w /c /I"%SDK%" /Fobuild\obj\ "%SDK%\SDK\Basic.cpp" "%SDK%\SDK\CoreUObject_functions.cpp" "%SDK%\SDK\Engine_functions.cpp"
  )
)

echo [1/10] Building MARS_RoN.dll (Ready or Not In-Game Dashboard)...
cl /nologo /utf-8 /std:c++20 /O2 /MD /EHsc /bigobj /w /LD /I"%SDK%" /Fobuild\obj\ ^
  src\modules\mars_ron_dll.cpp ^
  build\obj\Basic.obj ^
  build\obj\CoreUObject_functions.obj ^
  build\obj\Engine_functions.obj ^
  /link user32.lib /OUT:build\dlls\MARS_RoN.dll
if errorlevel 1 exit /b 1

echo [2/10] Building MARS_REPO_Bridge.dll (Unity Mono Bootstrapper)...
cl /nologo /utf-8 /std:c++20 /O2 /MT /EHsc /w /LD /Fobuild\obj\ src\modules\mars_repo_bridge.cpp /link /OUT:build\dlls\MARS_REPO_Bridge.dll
if errorlevel 1 exit /b 1

echo [3/10] Building MARS_REPO.dll (R.E.P.O. In-Game Dashboard)...
"%CSC%" /nologo /target:library /platform:x64 /optimize+ /out:build\dlls\MARS_REPO.dll ^
  /r:"%REPO_MANAGED%\netstandard.dll" ^
  /r:"%REPO_MANAGED%\PhotonUnityNetworking.dll" ^
  /r:"%REPO_MANAGED%\PhotonRealtime.dll" ^
  /r:"%REPO_MANAGED%\Assembly-CSharp.dll" ^
  /r:"%REPO_MANAGED%\UnityEngine.dll" ^
  /r:"%REPO_MANAGED%\UnityEngine.CoreModule.dll" ^
  /r:"%REPO_MANAGED%\UnityEngine.IMGUIModule.dll" ^
  /r:"%REPO_MANAGED%\UnityEngine.InputLegacyModule.dll" ^
  /r:"%REPO_MANAGED%\UnityEngine.PhysicsModule.dll" ^
  /r:"%REPO_MANAGED%\UnityEngine.TextRenderingModule.dll" ^
  src\modules\mars_repo_cs.cs
if errorlevel 1 exit /b 1

echo [4/10] Building MARS_BTD6.dll (Bloons TD 6 Unity IL2CPP In-Game Dashboard)...
cl /nologo /utf-8 /std:c++17 /O2 /MT /EHsc /w /LD /Fobuild\obj\ src\modules\mars_btd6_dll.cpp /link user32.lib gdi32.lib gdiplus.lib d3d11.lib dxgi.lib d3dcompiler.lib /OUT:build\dlls\MARS_BTD6.dll
if errorlevel 1 exit /b 1

echo [5/10] Building MARS_MiSide.dll (MiSide Unity IL2CPP In-Game Dashboard)...
cl /nologo /utf-8 /std:c++17 /O2 /MT /EHsc /w /LD /Fobuild\obj\ src\modules\mars_miside_dll.cpp /link user32.lib gdi32.lib gdiplus.lib d3d11.lib dxgi.lib d3dcompiler.lib /OUT:build\dlls\MARS_MiSide.dll
if errorlevel 1 exit /b 1

echo [6/10] Building MARS_Haste_Bridge.dll (Haste Unity Mono Bootstrapper)...
cl /nologo /utf-8 /std:c++20 /O2 /MT /EHsc /w /LD /Fobuild\obj\ src\modules\mars_haste_bridge.cpp /link /OUT:build\dlls\MARS_Haste_Bridge.dll
if errorlevel 1 exit /b 1

echo [7/10] Building MARS_Haste.dll (Haste In-Game Dashboard)...
"%CSC%" /nologo /target:library /platform:x64 /optimize+ /out:build\dlls\MARS_Haste.dll ^
  /r:"%HASTE_MANAGED%\netstandard.dll" ^
  /r:"%HASTE_MANAGED%\Sirenix.Serialization.dll" ^
  /r:"%HASTE_MANAGED%\Unity.Localization.dll" ^
  /r:"%HASTE_MANAGED%\Assembly-CSharp.dll" ^
  /r:"%HASTE_MANAGED%\Haste.Mmhooks.dll" ^
  /r:"%HASTE_MANAGED%\MonoMod.RuntimeDetour.dll" ^
  /r:"%HASTE_MANAGED%\MonoMod.Utils.dll" ^
  /r:"%HASTE_MANAGED%\Zorro.Core.Runtime.dll" ^
  /r:"%HASTE_MANAGED%\Zorro.ControllerSupport.dll" ^
  /r:"%HASTE_MANAGED%\Zorro.Settings.Runtime.dll" ^
  /r:"%HASTE_MANAGED%\UnityEngine.dll" ^
  /r:"%HASTE_MANAGED%\UnityEngine.CoreModule.dll" ^
  /r:"%HASTE_MANAGED%\UnityEngine.IMGUIModule.dll" ^
  /r:"%HASTE_MANAGED%\UnityEngine.InputLegacyModule.dll" ^
  /r:"%HASTE_MANAGED%\UnityEngine.PhysicsModule.dll" ^
  /r:"%HASTE_MANAGED%\UnityEngine.TextRenderingModule.dll" ^
  /r:"%HASTE_MANAGED%\UnityEngine.AudioModule.dll" ^
  /r:"%HASTE_MANAGED%\UnityEngine.UIElementsModule.dll" ^
  src\modules\mars_haste_cs.cs
if errorlevel 1 exit /b 1

echo [8/10] Building MARS_AlienIso.dll (Alien: Isolation 32-bit x86 Native Dashboard)...
if not exist build\obj32 mkdir build\obj32
setlocal
set VSCMD_VER=
set VSCMD_ARG_HOST_ARCH=
set VSCMD_ARG_TGT_ARCH=
set VSINSTALLDIR=
set VCINSTALLDIR=
set INCLUDE=
set LIB=
set LIBPATH=
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat" >nul
cl /nologo /utf-8 /std:c++17 /O2 /MT /w /LD /Fobuild\obj32\ src\modules\mars_alien_dll.cpp /link user32.lib gdi32.lib gdiplus.lib ole32.lib d3d11.lib dxgi.lib d3dcompiler.lib /OUT:build\dlls\MARS_AlienIso.dll
if errorlevel 1 (endlocal & exit /b 1)
endlocal

echo [9/10] Embedding MARS DLLs into MARSLoader.exe...
python -B tools\pack_mars_dll.py build\dlls\MARS_RoN.dll build\dlls\MARS_REPO_Bridge.dll build\dlls\MARS_REPO.dll build\dlls\MARS_BTD6.dll build\dlls\MARS_MiSide.dll build\dlls\MARS_Haste_Bridge.dll build\dlls\MARS_Haste.dll build\dlls\MARS_AlienIso.dll src\loader\embedded_mars_dll.hpp
if errorlevel 1 exit /b 1

echo [10/10] Building MARSLoader.exe (Multi-Game Smooth Glass Loader)...
if not exist assets\mars_logo.ico (
  python -B tools\gen_mars_icon.py
  if errorlevel 1 exit /b 1
)
rc /nologo /fo build\obj\mars_loader.res assets\mars_loader.rc
if errorlevel 1 exit /b 1
cl /nologo /utf-8 /std:c++20 /O2 /MT /EHsc /w /Fobuild\obj\ src\loader\mars_loader.cpp build\obj\mars_loader.res /link /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTUAC:"level='requireAdministrator' uiAccess='false'" /OUT:MARSLoader.exe
if errorlevel 1 exit /b 1
echo [SUCCESS] All MARS binaries built cleanly!