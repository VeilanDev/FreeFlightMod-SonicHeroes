// Sonic Heroes - Free Flight Mouse Helper ASI
// -----------------------------------------------------------------------------
// A small companion plugin that is loaded automatically by the ASI loader at
// game start together with SonicHeroes.FreeFlight.asi.
//
// It reads the mouse buttons and passes them to the free flight ASI:
//     Left mouse button  (LMB) -> ascend  (same as Space / Jump)
//     Right mouse button (RMB) -> descend (same as X / Action)
//
// The buttons only do anything while free flight is actually active in a stage
// (the helper asks the flight mod through its exported FreeFlight_IsActive).
//
// Build with MinGW g++ (32-bit):
//     g++ -m32 -shared -O2 -fno-exceptions -fno-rtti -fno-stack-protector
//         -mno-sse -mno-mmx -static-libgcc -static-libstdc++ -Wl,--subsystem,windows
//         -o SonicHeroes.FreeFlightMouse.asi FreeFlightMouse.cpp -lkernel32
// -----------------------------------------------------------------------------

#include <windows.h>
#include <stdint.h>
#include <string.h>

enum : uint32_t
{
    RVA_ACTION_EXEC = 0x402CA0 - 0x400000, // ACTION::Exec (runs every frame in a stage, main thread)
    RVA_GAME_STATE  = 0x8D66F0 - 0x400000, // State.GameState (5 == InGame)
};

// ACTION::Exec prologue: push ebx; push ebp; push esi; push edi; mov edi,eax
static const uint8_t kActionExecOrig[6] = { 0x53, 0x55, 0x56, 0x57, 0x8B, 0xF8 };

static HINSTANCE g_hinst = NULL;
static uintptr_t g_base = 0;

static HMODULE g_flightModule = NULL;
typedef int  (__cdecl *IsActiveFn)(void);
typedef void (__cdecl *SetMouseFn)(int lmb, int rmb);
static IsActiveFn  g_isActive  = NULL;
static SetMouseFn  g_setMouse  = NULL;
static bool        g_connected = false;

static void Log(const char* msg)
{
    char path[MAX_PATH];
    if (!g_hinst || !GetModuleFileNameA(g_hinst, path, MAX_PATH))
        return;

    char* lastSlash = path;
    for (char* p = path; *p; ++p)
    {
        if (*p == '\\' || *p == '/')
            lastSlash = p + 1;
    }
    lstrcpyA(lastSlash, "SonicHeroes.FreeFlightMouse.log");

    HANDLE h = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE)
    {
        DWORD written = 0;
        SetFilePointer(h, 0, NULL, FILE_END);
        WriteFile(h, msg, (DWORD)lstrlenA(msg), &written, NULL);
        WriteFile(h, "\r\n", 2, &written, NULL);
        CloseHandle(h);
    }
}

static inline uint32_t Rd32(uintptr_t addr)
{
    return *(volatile uint32_t*)addr;
}

static void ResolveFlightModule()
{
    if (g_isActive && g_setMouse)
        return;

    if (!g_flightModule)
        g_flightModule = GetModuleHandleA("SonicHeroes.FreeFlight.asi");
    if (!g_flightModule)
        return;

    if (!g_isActive)
        g_isActive = (IsActiveFn)GetProcAddress(g_flightModule, "FreeFlight_IsActive");
    if (!g_setMouse)
        g_setMouse = (SetMouseFn)GetProcAddress(g_flightModule, "FreeFlight_SetMouseButtons");

    if (g_isActive && g_setMouse && !g_connected)
    {
        g_connected = true;
        Log("mouse helper connected to flight mod");
    }
}

// Runs on the main game thread at the start of every ACTION::Exec frame,
// before the camera and player updates of that frame.
static void ActionExecHook()
{
    if (!g_base)
        return;

    ResolveFlightModule();

    int active = 0;
    if ((int)Rd32(g_base + RVA_GAME_STATE) == 5 && g_isActive)
        active = g_isActive() ? 1 : 0;

    int lmb = 0;
    int rmb = 0;
    if (active)
    {
        if (GetAsyncKeyState(VK_LBUTTON) & 0x8000) lmb = 1;
        if (GetAsyncKeyState(VK_RBUTTON) & 0x8000) rmb = 1;
    }

    if (g_setMouse)
        g_setMouse(lmb, rmb);
}

struct CodeBuf
{
    uint8_t b[128];
    int n;
    CodeBuf() : n(0) {}
    void u8(uint8_t v) { b[n++] = v; }
    void u32(uint32_t v) { memcpy(b + n, &v, 4); n += 4; }
    void bytes(const uint8_t* p, int count)
    {
        for (int i = 0; i < count; ++i)
            b[n++] = p[i];
    }
};

static uint8_t* BuildThunk(uint8_t* mem, const uint8_t* orig, int origLen,
                           uint32_t returnAddress, void* hookFn)
{
    CodeBuf c;
    c.u8(0x9C);                                  // pushfd
    c.u8(0x60);                                  // pushad
    c.u8(0x89); c.u8(0xE5);                      // mov ebp, esp
    c.u8(0x83); c.u8(0xE4); c.u8(0xF0);          // and esp, -16
    c.u8(0xB8); c.u32((uint32_t)(uintptr_t)hookFn); // mov eax, hookFn
    c.u8(0xFF); c.u8(0xD0);                      // call eax
    c.u8(0x89); c.u8(0xEC);                      // mov esp, ebp
    c.u8(0x61);                                  // popad
    c.u8(0x9D);                                  // popfd
    c.bytes(orig, origLen);                      // replay overwritten instructions
    c.u8(0x68); c.u32(returnAddress);            // push returnAddress
    c.u8(0xC3);                                  // ret

    memcpy(mem, c.b, (size_t)c.n);
    return mem;
}

static bool InstallPatch6(uintptr_t target, void* thunk, const uint8_t* expected)
{
    if (memcmp((const void*)target, expected, 6) != 0)
        return false;

    DWORD oldProtect = 0;
    if (!VirtualProtect((void*)target, 6, PAGE_EXECUTE_READWRITE, &oldProtect))
        return false;

    uint8_t* p = (uint8_t*)target;
    uint32_t dest = (uint32_t)(uintptr_t)thunk;
    p[0] = 0x68; // push imm32
    memcpy(p + 1, &dest, 4);
    p[5] = 0xC3; // ret

    VirtualProtect((void*)target, 6, oldProtect, &oldProtect);
    FlushInstructionCache(GetCurrentProcess(), (void*)target, 6);
    return true;
}

static void InitMod()
{
    g_base = (uintptr_t)GetModuleHandleA(NULL);
    if (!g_base)
        return;

    uintptr_t actionExecAddr = g_base + RVA_ACTION_EXEC;
    if (memcmp((const void*)actionExecAddr, kActionExecOrig, 6) != 0)
    {
        if (memcmp((const void*)actionExecAddr, "\x68", 1) == 0)
            Log("init: mouse helper already installed (second copy ignored)");
        else
            Log("init: unexpected Tsonic_win.exe code - mouse helper not patching");
        return;
    }

    uint8_t* mem = (uint8_t*)VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!mem)
    {
        Log("init: VirtualAlloc failed");
        return;
    }

    uint8_t* thunk = BuildThunk(mem, kActionExecOrig, 6,
                                (uint32_t)(actionExecAddr + 6), (void*)&ActionExecHook);
    FlushInstructionCache(GetCurrentProcess(), mem, 4096);

    if (InstallPatch6(actionExecAddr, thunk, kActionExecOrig))
        Log("init: mouse helper hook installed");
    else
        Log("init: failed to install mouse helper hook");
}

extern "C" BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_hinst = hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
        InitMod();
    }
    else if (reason == DLL_PROCESS_DETACH)
    {
        if (g_setMouse)
            g_setMouse(0, 0);
    }
    return TRUE;
}
