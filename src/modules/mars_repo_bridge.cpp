#include <Windows.h>
#include <ShlObj.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")

static HMODULE gSelfMod = nullptr;
static HANDLE  gLogMutex = nullptr;
static std::string gLogPath;

using fn_mono_get_root_domain       = void* (__cdecl*)();
using fn_mono_thread_attach         = void* (__cdecl*)(void* domain);
using fn_mono_domain_assembly_open  = void* (__cdecl*)(void* domain, const char* name);
using fn_mono_assembly_get_image    = void* (__cdecl*)(void* assembly);
using fn_mono_class_from_name       = void* (__cdecl*)(void* image, const char* name_space, const char* name);
using fn_mono_class_get_method      = void* (__cdecl*)(void* klass, const char* name, int param_count);
using fn_mono_runtime_invoke        = void* (__cdecl*)(void* method, void* obj, void** params, void** exc);
using fn_mono_object_to_string      = void* (__cdecl*)(void* obj, void** exc);
using fn_mono_string_to_utf8        = char* (__cdecl*)(void* str);
using fn_mono_free                  = void  (__cdecl*)(void* ptr);

static void InitLogPath()
{
    if (!gLogPath.empty()) return;
    char appData[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathA(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, appData))) {
        std::string dir = std::string(appData) + "\\MARS";
        CreateDirectoryA(dir.c_str(), nullptr);
        gLogPath = dir + "\\mars_repo.log";
    } else {
        gLogPath = "mars_repo.log";
    }
    if (!gLogMutex) {
        gLogMutex = CreateMutexA(nullptr, FALSE, nullptr);
    }
}

static void WriteRepoLog(const char* fmt, ...)
{
    InitLogPath();
    if (gLogMutex) WaitForSingleObject(gLogMutex, 1000);

    SYSTEMTIME st{};
    GetLocalTime(&st);

    char msg[2048]{};
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg) - 1, fmt, ap);
    va_end(ap);

    FILE* fp = nullptr;
    if (fopen_s(&fp, gLogPath.c_str(), "a") == 0 && fp) {
        fprintf(fp, "[%04d-%02d-%02d %02d:%02d:%02d.%03d] [Bridge TID:%lu] %s\n",
                st.wYear, st.wMonth, st.wDay,
                st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                GetCurrentThreadId(), msg);
        fflush(fp);
        fclose(fp);
    }

    if (gLogMutex) ReleaseMutex(gLogMutex);
}

static LONG CALLBACK RepoVehHandler(PEXCEPTION_POINTERS ep)
{
    if (!ep || !ep->ExceptionRecord) return EXCEPTION_CONTINUE_SEARCH;
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    // Ignore benign C++ / CLR / thread-naming / breakpoint-style notifications unless fatal
    if (code == 0x406D1388 || code == DBG_PRINTEXCEPTION_C || code == 0xE06D7363 || code == 0xE0434352) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_ILLEGAL_INSTRUCTION ||
        code == EXCEPTION_STACK_OVERFLOW || code == EXCEPTION_INT_DIVIDE_BY_ZERO ||
        code == EXCEPTION_IN_PAGE_ERROR) {
        void* addr = ep->ExceptionRecord->ExceptionAddress;
        char modPath[MAX_PATH] = "<unknown>";
        HMODULE hMod = nullptr;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               (LPCSTR)addr, &hMod) && hMod) {
            GetModuleFileNameA(hMod, modPath, MAX_PATH);
        }
        ULONG_PTR base = reinterpret_cast<ULONG_PTR>(hMod);
        ULONG_PTR off  = base ? (reinterpret_cast<ULONG_PTR>(addr) - base) : 0;
        WriteRepoLog("FATAL VEH EXCEPTION code=0x%08X addr=%p mod=%s+0x%llX",
                     code, addr, modPath, (unsigned long long)off);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

static std::string GetManagedDllPath()
{
    char buf[MAX_PATH]{};
    GetModuleFileNameA(gSelfMod, buf, MAX_PATH);
    std::string p(buf);
    size_t pos = p.find_last_of("\\/");
    if (pos != std::string::npos) p = p.substr(0, pos);
    return p + "\\MARS_REPO.dll";
}

// Main-thread dispatch state
struct InvokeCtx {
    fn_mono_thread_attach   pThreadAttach;
    fn_mono_runtime_invoke  pInvoke;
    fn_mono_object_to_string pObjToStr;
    fn_mono_string_to_utf8  pStrToUtf8;
    fn_mono_free            pFree;
    void* domain;
    void* method;
    HANDLE hDoneEvent;
    bool invoked;
};

static InvokeCtx gInvokeCtx{};
static WNDPROC   gOrigUnityWndProc = nullptr;
static const UINT WM_MARS_INIT = WM_APP + 0x4D41;

static void SafeInvokeManagedInit(InvokeCtx* ctx)
{
    WriteRepoLog("SafeInvokeManagedInit entered on TID=%lu", GetCurrentThreadId());
    if (ctx->pThreadAttach && ctx->domain) {
        ctx->pThreadAttach(ctx->domain);
    }
    void* exc = nullptr;
    __try {
        ctx->pInvoke(ctx->method, nullptr, nullptr, &exc);
        WriteRepoLog("mono_runtime_invoke returned, exc=%p", exc);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        WriteRepoLog("SEH EXCEPTION inside mono_runtime_invoke: 0x%08X", GetExceptionCode());
    }

    if (exc && ctx->pObjToStr && ctx->pStrToUtf8) {
        void* exc2 = nullptr;
        void* strObj = ctx->pObjToStr(exc, &exc2);
        if (strObj) {
            char* utf8 = ctx->pStrToUtf8(strObj);
            if (utf8) {
                WriteRepoLog("Managed Exception in Init(): %s", utf8);
                if (ctx->pFree) ctx->pFree(utf8);
            }
        }
    }
    ctx->invoked = true;
}

static LRESULT CALLBACK MarsUnityWndProcHook(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_MARS_INIT) {
        WNDPROC orig = gOrigUnityWndProc;
        if (orig) {
            SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(orig));
            gOrigUnityWndProc = nullptr;
        }
        WriteRepoLog("WM_MARS_INIT received on Unity main thread! Restored WndProc=%p", orig);
        SafeInvokeManagedInit(&gInvokeCtx);
        if (gInvokeCtx.hDoneEvent) SetEvent(gInvokeCtx.hDoneEvent);
        return 0;
    }
    return gOrigUnityWndProc ? CallWindowProcW(gOrigUnityWndProc, hwnd, msg, wp, lp)
                             : DefWindowProcW(hwnd, msg, wp, lp);
}

static BOOL CALLBACK EnumUnityWindowProc(HWND hwnd, LPARAM lp)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != GetCurrentProcessId()) return TRUE;
    if (!IsWindowVisible(hwnd)) return TRUE;

    wchar_t cls[128]{};
    GetClassNameW(hwnd, cls, 128);
    if (wcscmp(cls, L"UnityWndClass") == 0) {
        *reinterpret_cast<HWND*>(lp) = hwnd;
        return FALSE;
    }
    return TRUE;
}

static HWND FindUnityMainWindow()
{
    HWND found = nullptr;
    EnumWindows(EnumUnityWindowProc, reinterpret_cast<LPARAM>(&found));
    return found;
}

static DWORD WINAPI MonoBootstrapThread(LPVOID)
{
    WriteRepoLog("=== MARS_REPO_Bridge starting (PID=%lu) ===", GetCurrentProcessId());
    PVOID veh = AddVectoredExceptionHandler(1, RepoVehHandler);

    HMODULE hMono = nullptr;
    for (int i = 0; i < 40; i++) {
        hMono = GetModuleHandleA("mono-2.0-bdwgc.dll");
        if (hMono) break;
        Sleep(250);
    }
    if (!hMono) {
        WriteRepoLog("ERROR: mono-2.0-bdwgc.dll not found after 10s");
        if (veh) RemoveVectoredExceptionHandler(veh);
        return 0;
    }
    WriteRepoLog("Found mono-2.0-bdwgc.dll at %p", hMono);

    auto pGetRootDomain   = (fn_mono_get_root_domain)GetProcAddress(hMono, "mono_get_root_domain");
    auto pThreadAttach    = (fn_mono_thread_attach)GetProcAddress(hMono, "mono_thread_attach");
    auto pOpenAsm         = (fn_mono_domain_assembly_open)GetProcAddress(hMono, "mono_domain_assembly_open");
    auto pGetImage        = (fn_mono_assembly_get_image)GetProcAddress(hMono, "mono_assembly_get_image");
    auto pClassFromName   = (fn_mono_class_from_name)GetProcAddress(hMono, "mono_class_from_name");
    auto pGetMethod       = (fn_mono_class_get_method)GetProcAddress(hMono, "mono_class_get_method_from_name");
    auto pInvoke          = (fn_mono_runtime_invoke)GetProcAddress(hMono, "mono_runtime_invoke");
    auto pObjToStr        = (fn_mono_object_to_string)GetProcAddress(hMono, "mono_object_to_string");
    auto pStrToUtf8       = (fn_mono_string_to_utf8)GetProcAddress(hMono, "mono_string_to_utf8");
    auto pFree            = (fn_mono_free)GetProcAddress(hMono, "mono_free");

    if (!pGetRootDomain || !pThreadAttach || !pOpenAsm || !pGetImage || !pClassFromName || !pGetMethod || !pInvoke) {
        WriteRepoLog("ERROR: Missing required Mono exports!");
        if (veh) RemoveVectoredExceptionHandler(veh);
        return 0;
    }

    void* domain = nullptr;
    for (int i = 0; i < 40; i++) {
        domain = pGetRootDomain();
        if (domain) break;
        Sleep(250);
    }
    if (!domain) {
        WriteRepoLog("ERROR: mono_get_root_domain() returned null");
        if (veh) RemoveVectoredExceptionHandler(veh);
        return 0;
    }
    WriteRepoLog("Mono root domain=%p", domain);

    pThreadAttach(domain);
    WriteRepoLog("Attached bootstrap thread to Mono domain");

    std::string dllPath = GetManagedDllPath();
    DWORD attrs = GetFileAttributesA(dllPath.c_str());
    WriteRepoLog("Opening managed assembly: %s (attrs=0x%08X)", dllPath.c_str(), attrs);

    void* assembly = pOpenAsm(domain, dllPath.c_str());
    if (!assembly) {
        WriteRepoLog("ERROR: mono_domain_assembly_open failed for %s", dllPath.c_str());
        if (veh) RemoveVectoredExceptionHandler(veh);
        return 0;
    }

    void* image = pGetImage(assembly);
    if (!image) {
        WriteRepoLog("ERROR: mono_assembly_get_image failed");
        if (veh) RemoveVectoredExceptionHandler(veh);
        return 0;
    }

    void* klass = pClassFromName(image, "MARSRepo", "Loader");
    if (!klass) {
        WriteRepoLog("ERROR: mono_class_from_name(MARSRepo, Loader) failed");
        if (veh) RemoveVectoredExceptionHandler(veh);
        return 0;
    }

    void* method = pGetMethod(klass, "Init", 0);
    if (!method) {
        WriteRepoLog("ERROR: mono_class_get_method_from_name(Init, 0) failed");
        if (veh) RemoveVectoredExceptionHandler(veh);
        return 0;
    }
    WriteRepoLog("Resolved MARSRepo.Loader.Init() method=%p", method);

    gInvokeCtx = {};
    gInvokeCtx.pThreadAttach = pThreadAttach;
    gInvokeCtx.pInvoke       = pInvoke;
    gInvokeCtx.pObjToStr     = pObjToStr;
    gInvokeCtx.pStrToUtf8    = pStrToUtf8;
    gInvokeCtx.pFree         = pFree;
    gInvokeCtx.domain        = domain;
    gInvokeCtx.method        = method;
    gInvokeCtx.hDoneEvent    = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    gInvokeCtx.invoked       = false;

    HWND hUnityWnd = nullptr;
    for (int i = 0; i < 40; i++) {
        hUnityWnd = FindUnityMainWindow();
        if (hUnityWnd) break;
        Sleep(250);
    }

    if (hUnityWnd) {
        WriteRepoLog("Found UnityWndClass hwnd=%p — dispatching Init() to Unity main thread", hUnityWnd);
        gOrigUnityWndProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(hUnityWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(MarsUnityWndProcHook)));
        PostMessageW(hUnityWnd, WM_MARS_INIT, 0, 0);

        DWORD waitRes = WaitForSingleObject(gInvokeCtx.hDoneEvent, 8000);
        if (waitRes != WAIT_OBJECT_0 || !gInvokeCtx.invoked) {
            WriteRepoLog("WARNING: Main-thread WndProc dispatch timed out (waitRes=%lu). Restoring WndProc.", waitRes);
            if (gOrigUnityWndProc) {
                SetWindowLongPtrW(hUnityWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(gOrigUnityWndProc));
                gOrigUnityWndProc = nullptr;
            }
        }
    } else {
        WriteRepoLog("WARNING: UnityWndClass not found; invoking Init() directly on current thread");
        SafeInvokeManagedInit(&gInvokeCtx);
    }

    if (gInvokeCtx.hDoneEvent) {
        CloseHandle(gInvokeCtx.hDoneEvent);
        gInvokeCtx.hDoneEvent = nullptr;
    }

    WriteRepoLog("Bootstrap complete (invoked=%d)", gInvokeCtx.invoked ? 1 : 0);
    // Keep VEH installed? Better to remove after bootstrap or keep it? Keeping VEH logs any future native crash!
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hMod, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        gSelfMod = hMod;
        DisableThreadLibraryCalls(hMod);
        WriteRepoLog("DllMain(DLL_PROCESS_ATTACH) hMod=%p", hMod);
        HANDLE hT = CreateThread(nullptr, 0, MonoBootstrapThread, nullptr, 0, nullptr);
        if (hT) CloseHandle(hT);
    }
    return TRUE;
}
