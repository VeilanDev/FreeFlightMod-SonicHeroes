// Sonic Heroes - Free Flight ASI mod
// -----------------------------------------------------------------------------
// Activation: on the save file selection screen (ADV_FILESELECT), enter:
//     Up, Up, Down, Down, Left, Right, Left, Right, Action/Confirm, Cancel
// (with the default keyboard: Arrow keys, then Space/Enter/X, then X).
// Entering the same sequence again toggles free flight off; restarting the game
// also resets it to off.
//
// In a level the current team leader can then fly freely in first person:
//     Mouse                - look around (yaw and pitch)
//     Page Up / Page Down  - look up / down without a mouse
//     Camera rotate keys   - turn left / right (Shift / Ctrl by default)
//     Arrow Up / Down      - fly forward / backward along the camera direction
//     Arrow Left / Right   - strafe left / right
//     Jump (Space) / LMB - gentle ascend
//     Action (X) / RMB   - gentle descend
//     Number keys 1..4     - flight speed multiplier (1 = base speed,
//                            2 = 10x, 3 = 20x, 4 = 60x)
//     Number key 0         - finish the current level immediately
//     (digits are top-row only; NumPad is left untouched)
// The mouse cursor is hidden while free flight is active in a stage.
// While active, the player is immune to the death collision planes (xx.cl)
// below the stage; the goal ring that finishes the stage still works normally.
//
// Build with MinGW g++ (32-bit):
//     g++ -m32 -shared -O2 -fno-exceptions -fno-rtti -fno-stack-protector
//         -mno-sse -mno-mmx -static-libgcc -o SonicHeroes.FreeFlight.asi
//         FreeFlight.cpp -lm -luser32
// -----------------------------------------------------------------------------

#include <windows.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

// -----------------------------------------------------------------------------
// Game addresses (as RVAs from the preferred image base 0x00400000)
// -----------------------------------------------------------------------------
enum : uint32_t
{
    RVA_FILESELECT_TICK = 0x44CFC0 - 0x400000, // ADV_FILESELECT::tick (runs while file select is on screen)
    RVA_UPDATE_FRAME    = 0x580E20 - 0x400000, // TObjOldPlayer::UpdateFrame (eax = player object)
    RVA_CAMERA_UPDATE   = 0x6207A0 - 0x400000, // TObjCamera::updateCameraParameter (copies params to active camera)
    RVA_CAM_PARAM       = 0xA606B0 - 0x400000, // current CAMERA_SETPARAM computed by the camera modes
    RVA_GAME_STATE      = 0x8D66F0 - 0x400000, // State.GameState (5 == InGame)
    RVA_PERI_CTRL_MAP   = 0x7C7418 - 0x400000, // PeriCtrlMap[0] - pad index used by player 0 / menus
    RVA_SGAMEPERI_MENU  = 0xA236C0 - 0x400000, // processed input read by menus (stride 0x4C)
    RVA_SGAMEPERI_GAME  = 0xA23888 - 0x400000, // processed input read by gameplay (stride 0x4C)
    RVA_FINAL_INPUTS    = 0xA23A68 - 0x400000, // converted/final inputs (stride 0x4C)
    RVA_CAMERA_INDEX    = 0xA60BE8 - 0x400000, // index of the active HeroesCamera
    RVA_CAMERAS         = 0xA60C30 - 0x400000, // HeroesCamera[4], stride 0x2324
    RVA_NUM_CAMERAS     = 0x9DD6BC - 0x400000, // number of active cameras
    RVA_TEAM_TOP        = 0xA4C268 - 0x400000, // TeamTop*[4]
    RVA_MODE_SWITCH_PTR = 0xA777E4 - 0x400000, // ModeSwitch* (game mode / flags)
    RVA_CLUMP_RENDER    = 0x66B4F0 - 0x400000, // RpClumpRender(RpClump*) - draws one clump
    RVA_PLAYER_OBJECTS  = 0xA4B1B0 - 0x400000, // TObjOldPlayer*[8] - active player objects
    RVA_WORLD_ATOMIC_CALL1 = 0x66A319 - 0x400000, // RpWorldRender sector callback: call [esi+0x48] + add esp,4
    RVA_WORLD_ATOMIC_CALL2 = 0x66A373 - 0x400000, // same, second atomic list
    RVA_EFFECT_RENDER   = 0x62F9A0 - 0x400000, // character effect renderer (jump aura/sphere) called from TDisp
    RVA_ACTION          = 0x8D66E8 - 0x400000, // global ACTION Action (stage flow state machine)
    RVA_SET_GOAL_ACTION = 0x404440 - 0x400000, // ACTION::SetGoalAction (fastcall: ecx=team index, edx=ACTION*)
    RVA_PARAM_VICTORY   = 0x9DD6BC - 0x400000, // per-team victory count bytes used by the results screen
};
// Atomic callbacks are also invoked directly by the world renderer for atomics
// attached to world sectors (0x66A319 / 0x66A373), bypassing RpClumpRender.
// These six bytes cover both the indirect call and the following "add esp, 4".
static const uint8_t kAtomicCallOrig[6] = { 0xFF, 0x56, 0x48, 0x83, 0xC4, 0x04 };
// Entry of the TDisp effect renderer 0x62F9A0:
//   sub esp, 0x20; push ebp; mov ebp, dword ptr [esp+0x28]
// It is called from TObjSonic/Miles/Knuckles::TDisp as
//   push <effect struct>; call 0x62F9A0 (callee cleans the arg with ret 4)
// with the clump index passed in EAX.
static const uint8_t kEffectRenderOrig[8] = { 0x83, 0xEC, 0x20, 0x55, 0x8B, 0x6C, 0x24, 0x28 };

// Character model render helpers that are jumped to at the end of the player
// Disp functions (TObjSonic::Disp, TObjMiles::Disp, TObjKnuckles::Disp) through
// the vtable: these are all the per-character variants (Sonic, Shadow, Amy,
// Espio, Tails, Rouge, Knuckles, ...).  Each takes 'this' in ECX, returns void
// and only sets up the light/frame and calls RpClumpRender.  While free flight
// is active they are skipped, which hides every playable character model.
// Table fields: virtual address, overwritten byte count (whole instructions,
// >= 5) and the original bytes used for signature validation and replay.
struct RenderHelperHook
{
    uint32_t va;
    uint32_t len;
    uint8_t orig[16];
};
static const RenderHelperHook kRenderHelpers[] =
{
    // TObjSonic (speed characters)
    { 0x5D1D90,  5, { 0x51, 0x53, 0x55, 0x8B, 0xE9 } },
    { 0x5D1CC0,  7, { 0x51, 0xD9, 0x05, 0x7C, 0x9F, 0x78, 0x00 } },
    { 0x5D1F10,  9, { 0x53, 0x8B, 0xD9, 0x8B, 0x83, 0xE8, 0x09, 0x00, 0x00 } },
    { 0x5D1E90,  9, { 0x53, 0x8B, 0xD9, 0x8B, 0x83, 0xDC, 0x09, 0x00, 0x00 } },
    // TObjMiles (fly characters)
    { 0x5C7520,  5, { 0x51, 0x53, 0x55, 0x8B, 0xE9 } },
    { 0x5C74A0,  9, { 0x53, 0x8B, 0xD9, 0x8B, 0x83, 0xE8, 0x09, 0x00, 0x00 } },
    { 0x5C73E0,  6, { 0x83, 0xEC, 0x08, 0x55, 0x8B, 0xE9 } },
    { 0x5C7360,  9, { 0x53, 0x8B, 0xD9, 0x8B, 0x83, 0xEC, 0x09, 0x00, 0x00 } },
    // TObjKnuckles (power characters)
    { 0x5BD140, 10, { 0x51, 0x55, 0x8B, 0xE9, 0x8B, 0x85, 0x90, 0x09, 0x00, 0x00 } },
    { 0x5BD200,  6, { 0x83, 0xEC, 0x10, 0x55, 0x8B, 0xE9 } },
    { 0x5BD0C0,  9, { 0x53, 0x8B, 0xD9, 0x8B, 0x83, 0x90, 0x09, 0x00, 0x00 } },
};
static const int kRenderHelperCount = (int)(sizeof(kRenderHelpers) / sizeof(kRenderHelpers[0]));

// ModeSwitch flags (struct pointed to by 0xA777E4)
enum : uint32_t
{
    MODESWITCH_NO_DEATH_FALL = 0x23, // byte: 1 = death collision (xx.cl) cannot kill the player
};

// Player object (TObjOldPlayer) offsets
enum : uint32_t
{
    PLAYER_TEAM       = 0xCC,  // pTObjTeam
    PLAYER_VELOCITY   = 0x108, // RwV3d (world units / second)
    PLAYER_POSITION   = 0x114, // RwV3d
    PLAYER_ROT_YAW    = 0x124, // int16 BAMS, rotation around Y in UpdateFrame
    PLAYER_MASTER_CLUMP = 0x3CC, // RpClump* master clump (carries the object frame)
    PLAYER_MODEL_OBJECT = 0x920, // character model sub-object (vtable 0x782A40)
    PLAYER_EXTRA_CLUMP  = 0x958, // RpClump* alternate/extra character clump
    PLAYER_CLUMP_ARRAY  = 0x9D8, // RpClump*[10] character form clumps (0x9D8..0x9FC)
    MODEL_MAIN_CLUMP    = 0x3C,  // inside PLAYER_MODEL_OBJECT: RpClump* drawn by its Render()
    PLAYER_INDEX        = 0xBE,  // byte player/team slot index (0..3)
};
// Team object (TObjTeam) offsets
enum : uint32_t
{
    TEAM_POSTED0      = 0x134, // pPostedMember0 - the current leader PlayerTop*
    TEAM_CONTROLLER   = 0x14C, // byte controller number
};
// Input (sGamePeri / SkyPad) offsets
enum : uint32_t
{
    INPUT_HELD    = 0x00, // uint32 buttons currently held
    INPUT_PRESSED = 0x08, // uint32 buttons newly pressed this frame
    INPUT_STRIDE  = 0x4C,
};
// Camera (HeroesCamera) offsets
enum : uint32_t
{
    CAM_POSITION = 0x00, // RwV3d
    CAM_LOOKAT   = 0x24, // RwV3d
    CAM_STRIDE   = 0x2324,
};
// Current camera parameter block (CAMERA_SETPARAM) at 0xA606B0
enum : uint32_t
{
    CAMPARAM_MODE     = 0x00, // uint32 mode 0..4
    CAMPARAM_POSITION = 0x10, // RwV3d camera position
    CAMPARAM_PITCH    = 0x1C, // int16 BAMS, rotation around X
    CAMPARAM_YAW      = 0x20, // int16 BAMS, rotation around Y
    CAMPARAM_ROLL     = 0x24, // int16 BAMS, rotation around Z
    CAMPARAM_FORWARD  = 0x28, // RwV3d view direction
    CAMPARAM_LOOKAT   = 0x34, // RwV3d position + view direction * distance
    CAMPARAM_DISTANCE = 0x40, // float
};

// Buttons (ButtonFlags)
enum : uint32_t
{
    BTN_JUMP        = 0x00000001,
    BTN_FORMR       = 0x00000002,
    BTN_ACTION      = 0x00000004,
    BTN_FORML       = 0x00000008,
    BTN_DPAD_UP     = 0x00000010,
    BTN_DPAD_DOWN   = 0x00000020,
    BTN_DPAD_LEFT   = 0x00000040,
    BTN_DPAD_RIGHT  = 0x00000080,
    BTN_CAMERA_R    = 0x00000100,
    BTN_CAMERA_L    = 0x00000200,
    BTN_START       = 0x00004000,

    // Extra directional flags generated for analog stick directions
    BTN_ANALOG_UP    = 0x01000000,
    BTN_ANALOG_DOWN  = 0x02000000,
    BTN_ANALOG_LEFT  = 0x04000000,
    BTN_ANALOG_RIGHT = 0x08000000,
};

#define DIR_MASK (BTN_DPAD_UP | BTN_DPAD_DOWN | BTN_DPAD_LEFT | BTN_DPAD_RIGHT | \
                  BTN_ANALOG_UP | BTN_ANALOG_DOWN | BTN_ANALOG_LEFT | BTN_ANALOG_RIGHT)
#define CONFIRM_MASK (BTN_ACTION | BTN_JUMP | BTN_START)

static const uint32_t kUpMask    = BTN_DPAD_UP    | BTN_ANALOG_UP;
static const uint32_t kDownMask  = BTN_DPAD_DOWN  | BTN_ANALOG_DOWN;
static const uint32_t kLeftMask  = BTN_DPAD_LEFT  | BTN_ANALOG_LEFT;
static const uint32_t kRightMask = BTN_DPAD_RIGHT | BTN_ANALOG_RIGHT;

// Sequence: Up, Up, Down, Down, Left, Right, Left, Right, Action/Confirm, Cancel(X)
// 0=Up, 1=Down, 2=Left, 3=Right
static const uint8_t kSeqDir[8] = { 0, 0, 1, 1, 2, 3, 2, 3 };

// -----------------------------------------------------------------------------
// Globals
// -----------------------------------------------------------------------------
static HINSTANCE g_hinst = NULL;
static uintptr_t g_base = 0;
static volatile LONG g_enabled = 0; // free flight currently enabled (toggled by sequence)

// Sequence tracking
static int   g_seqPos = 0;
static DWORD g_seqLastTick = 0;

struct SkyPadInput
{
    uint32_t held;
    uint32_t notHeld;
    uint32_t pressed;
    uint32_t released;
};

struct Vec3f
{
    float x, y, z;
};

struct FlightState
{
    bool initialized;
    uintptr_t team;
    uintptr_t leader;
    Vec3f pos;
    Vec3f vel;
};

static FlightState g_flight = { false, 0, 0, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } };
static LARGE_INTEGER g_qpcFreq;
static LARGE_INTEGER g_qpcLast;
static bool g_qpcInit = false;

// First-person look direction, in radians, engine convention:
//   forward = (-sin(yaw)*cos(pitch), sin(pitch), -cos(yaw)*cos(pitch))
static float g_yaw = 0.0f;
static float g_pitch = 0.0f;
static bool  g_mouseValid = false;

static const float kPi    = 3.14159265358979323846f;
static const float kTwoPi = 6.28318530717958647692f;

static const float kHorizontalSpeed  = 42.0f; // forward/back/strafe, world units per second
static const float kManualVertSpeed  = 30.0f; // Space/X ascend/descend (gentle direct altitude control)
static const float kAccelRate        = 9.0f;  // velocity smoothing rate (1/s)
static const float kYawRate          = 2.3f;  // radians/s for camera rotate keys
static const float kPitchKeyRate     = 1.8f;  // radians/s for Page Up / Page Down
static const float kMouseSensitivity = 0.0022f; // radians per pixel
static const float kCamDistance      = 100.0f;
static const float kEyeHeight        = 10.0f;
static const float kEyeForward       = 2.5f;

// Speed levels selected with number keys 1..4.
static const float kSpeedMultipliers[4] = {
    1.0f, 10.0f, 20.0f, 60.0f
};
static int g_speedLevel = 0; // 0..3, corresponds to keys 1..4
static bool g_cursorHidden = false;
static volatile LONG g_mouseLmb = 0; // fed by the separate mouse helper ASI
static volatile LONG g_mouseRmb = 0;
// NoDeathFromFall state (death plane immunity while free flight is active).
static bool g_noDeathApplied = false;
static uintptr_t g_noDeathSwitch = 0;
static uint8_t g_noDeathOriginal = 0;
// Clumps belonging to playable characters, hidden from rendering while flying.
static uintptr_t g_hiddenClumps[512];
static int g_hiddenClumpCount = 0;
// Atomics belonging to those clumps (their render callbacks are skipped when
// the game renders them directly through the world-sector path).
static uintptr_t g_hiddenAtomics[512];
static int g_hiddenAtomicCount = 0;
static bool g_hidePlayers = false;
// Lightweight diagnostics written to the log while flying (once per second).
static volatile LONG g_diagRenderCalls = 0;
static volatile LONG g_diagRenderMatches = 0;
static volatile LONG g_diagDispCalls = 0;
static volatile LONG g_diagDispSkipped = 0;
static volatile uintptr_t g_diagLastClump = 0;
static volatile uintptr_t g_diagLastDispObj = 0;
static volatile LONG g_diagAtomCalls = 0;
static volatile LONG g_diagAtomSkipped = 0;
static volatile LONG g_diagEffectCalls = 0;
static DWORD g_diagLastLogTick = 0;
struct DiagStat { uintptr_t key; uintptr_t caller; LONG count; };
static DiagStat g_diagMatchedCallers[12];
static int g_diagMatchedCallerCount = 0;
static DiagStat g_diagUnmatched[256];
static DiagStat g_diagUnmatchedTop[12];

static void WriteDiag();

static void SetCursorHidden(bool hidden)
{
    if (hidden == g_cursorHidden)
        return;
    // ShowCursor uses a display counter; only change it on transitions.
    ShowCursor(hidden ? FALSE : TRUE);
    g_cursorHidden = hidden;
}

static inline float BitsToFloat(uint32_t v)
{
    float f;
    memcpy(&f, &v, 4);
    return f;
}
static inline uint32_t FloatToBits(float f)
{
    uint32_t v;
    memcpy(&v, &f, 4);
    return v;
}
static void WrFloat(uintptr_t addr, float f)
{
    *(volatile uint32_t*)addr = FloatToBits(f);
}
static inline float BamsToRad(uint32_t bams)
{
    int16_t b = (int16_t)(bams & 0xFFFF);
    return (float)b * (kTwoPi / 65536.0f);
}
static inline int16_t RadToBams(float rad)
{
    float v = rad * (65536.0f / kTwoPi);
    int i = (int)(v >= 0.0f ? (v + 0.5f) : (v - 0.5f));
    return (int16_t)(i & 0xFFFF);
}

// -----------------------------------------------------------------------------
// Small helpers
// -----------------------------------------------------------------------------
static void Log(const char* msg)
{
    char path[MAX_PATH];
    if (!g_hinst || !GetModuleFileNameA(g_hinst, path, MAX_PATH))
        return;

    // Keep the log next to the ASI: <dir>\SonicHeroes.FreeFlight.log
    char* lastSlash = path;
    for (char* p = path; *p; ++p)
    {
        if (*p == '\\' || *p == '/')
            lastSlash = p + 1;
    }
    lstrcpyA(lastSlash, "SonicHeroes.FreeFlight.log");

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
static inline void Wr32(uintptr_t addr, uint32_t value)
{
    *(volatile uint32_t*)addr = value;
}
static inline uint8_t Rd8(uintptr_t addr)
{
    return *(volatile uint8_t*)addr;
}

// True when [addr, addr+size) lies in committed, readable memory.  Some of the
// collected player fields can briefly hold stale pointers (e.g. while a form
// change or cutscene is in progress), so never dereference them unchecked.
static bool IsReadableRange(uintptr_t addr, uintptr_t size)
{
    if (addr < 0x10000 || addr >= 0x80000000u || size == 0)
        return false;
    if (addr + size < addr || addr + size > 0x80000000u)
        return false;
    MEMORY_BASIC_INFORMATION mbi;
    if (VirtualQuery((LPCVOID)addr, &mbi, sizeof(mbi)) != sizeof(mbi))
        return false;
    if (mbi.State != MEM_COMMIT)
        return false;
    if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD | PAGE_EXECUTE))
        return false;
    uintptr_t regionEnd = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
    return addr + size <= regionEnd;
}

static inline SkyPadInput* InputSlot(uint32_t arrayRva, int controller)
{
    return (SkyPadInput*)(g_base + arrayRva + (uintptr_t)controller * INPUT_STRIDE);
}

// While free flight is active, enable the game's own "NoDeathFromFall" switch.
// TObjOldPlayer checks this byte before testing the death collision octree
// (xx.cl, the kill surfaces under the stage); when it is 1 the death collision
// is ignored completely.  The goal ring is handled by separate code and is not
// affected.  The original value is restored when free flight stops.
static void SetNoDeathFromFall(bool enable)
{
    if (!enable)
    {
        if (g_noDeathApplied)
        {
            if (g_noDeathSwitch)
                *(volatile uint8_t*)(g_noDeathSwitch + MODESWITCH_NO_DEATH_FALL) = g_noDeathOriginal;
            g_noDeathApplied = false;
            g_noDeathSwitch = 0;
        }
        return;
    }

    if (!g_base)
        return;
    uintptr_t ms = (uintptr_t)Rd32(g_base + RVA_MODE_SWITCH_PTR);
    if (!ms)
        return;
    if (!g_noDeathApplied)
    {
        g_noDeathSwitch = ms;
        g_noDeathOriginal = *(volatile uint8_t*)(ms + MODESWITCH_NO_DEATH_FALL);
        g_noDeathApplied = true;
    }
    *(volatile uint8_t*)(ms + MODESWITCH_NO_DEATH_FALL) = 1;
}

static void AddHiddenClump(uintptr_t clump)
{
    // Only keep pointers that are actually readable as an RpClump (the atomic
    // list root lives at clump+8).
    if (!IsReadableRange(clump, 0x10))
        return;
    for (int i = 0; i < g_hiddenClumpCount; ++i)
    {
        if (g_hiddenClumps[i] == clump)
            return;
    }
    if (g_hiddenClumpCount < (int)(sizeof(g_hiddenClumps) / sizeof(g_hiddenClumps[0])))
        g_hiddenClumps[g_hiddenClumpCount++] = clump;
}

static void AddHiddenAtomic(uintptr_t atomic)
{
    if (atomic < 0x10000 || atomic >= 0x80000000u)
        return;
    for (int i = 0; i < g_hiddenAtomicCount; ++i)
    {
        if (g_hiddenAtomics[i] == atomic)
            return;
    }
    if (g_hiddenAtomicCount < (int)(sizeof(g_hiddenAtomics) / sizeof(g_hiddenAtomics[0])))
        g_hiddenAtomics[g_hiddenAtomicCount++] = atomic;
}

// Collect every atomic attached to the hidden clumps.  RpClumpRender keeps the
// atomics in an intrusive list rooted at clump+8: each node is atomic+0x40 and
// the next node pointer is stored at node+0.
static void CollectPlayerAtomics()
{
    g_hiddenAtomicCount = 0;
    for (int i = 0; i < g_hiddenClumpCount; ++i)
    {
        uintptr_t clump = g_hiddenClumps[i];
        if (!IsReadableRange(clump + 8, 4))
            continue;
        uintptr_t node = (uintptr_t)Rd32(clump + 8);
        for (int guard = 0; guard < 256; ++guard)
        {
            if (!IsReadableRange(node, 4))
                break;
            if (node == clump + 8)
                break;
            AddHiddenAtomic(node - 0x40);
            uintptr_t next = (uintptr_t)Rd32(node);
            if (next == node)
                break;
            node = next;
        }
    }
}

// Rebuild the list of all character clumps that must not be rendered while the
// free flight mode is active.  Every playable character keeps its main clump
// at +0x3CC, an extra clump at +0x958 and further form clumps at +0x9D8..+0x9FC.
static void CollectPlayerClumps()
{
    g_hiddenClumpCount = 0;
    for (int i = 0; i < 8; ++i)
    {
        uintptr_t p = (uintptr_t)Rd32(g_base + RVA_PLAYER_OBJECTS + (uint32_t)i * 4);
        if (!IsReadableRange(p, PLAYER_CLUMP_ARRAY + 0x28))
            continue;
        AddHiddenClump((uintptr_t)Rd32(p + PLAYER_MASTER_CLUMP));
        AddHiddenClump((uintptr_t)Rd32(p + PLAYER_EXTRA_CLUMP));
        // The actual character model is rendered by the model sub-object's
        // Render() (vtable 0x782A40): its main clump at model+0x3C and the
        // form clump array that lives at player+0x9D8.
        uintptr_t model = (uintptr_t)Rd32(p + PLAYER_MODEL_OBJECT);
        if (IsReadableRange(model, 0x40 + 12 * 8))
        {
            AddHiddenClump((uintptr_t)Rd32(model + MODEL_MAIN_CLUMP));
            // [player+0x920] is an array of 8-byte { char name[4]; RpClump* }
            // entries terminated by a name starting with 0x0A.  Hide all of them.
            for (int k = 0; k < 12; ++k)
            {
                uintptr_t entry = model + (uintptr_t)k * 8;
                uint8_t name0 = Rd8(entry);
                AddHiddenClump((uintptr_t)Rd32(entry + 4));
                if (name0 == 0x0A)
                    break;
            }
        }
        for (uint32_t off = PLAYER_CLUMP_ARRAY; off <= PLAYER_CLUMP_ARRAY + 0x24; off += 4)
            AddHiddenClump((uintptr_t)Rd32(p + off));
    }
    g_hidePlayers = (g_hiddenClumpCount > 0);
    CollectPlayerAtomics();
    WriteDiag();
}

static void ClearHiddenClumps()
{
    g_hiddenClumpCount = 0;
    g_hiddenAtomicCount = 0;
    g_hidePlayers = false;
}

static void DiagAddCaller(uintptr_t caller)
{
    for (int i = 0; i < g_diagMatchedCallerCount; ++i)
    {
        if (g_diagMatchedCallers[i].key == caller)
        {
            g_diagMatchedCallers[i].count++;
            return;
        }
    }
    if (g_diagMatchedCallerCount < (int)(sizeof(g_diagMatchedCallers) / sizeof(g_diagMatchedCallers[0])))
    {
        g_diagMatchedCallers[g_diagMatchedCallerCount].key = caller;
        g_diagMatchedCallers[g_diagMatchedCallerCount].count = 1;
        g_diagMatchedCallerCount++;
    }
}

static void DiagAddUnmatched(uintptr_t clump, uintptr_t caller)
{
    uint32_t h = (uint32_t)((clump >> 4) & 0xFFu);
    for (uint32_t p = 0; p < 256; ++p)
    {
        uint32_t idx = (h + p * 17u) & 0xFFu;
        DiagStat& s = g_diagUnmatched[idx];
        if (s.key == clump)
        {
            s.count++;
            return;
        }
        if (s.key == 0)
        {
            s.key = clump;
            s.caller = caller;
            s.count = 1;
            return;
        }
    }
}

static void WriteDiag()
{
    if (!g_base)
        return;
    DWORD now = GetTickCount();
    if (now - g_diagLastLogTick < 1000)
        return;
    if (!g_enabled || (int)Rd32(g_base + RVA_GAME_STATE) != 5)
        return;
    g_diagLastLogTick = now;

    char buf[1400];
    int n = wsprintfA(buf,
        "diag: clumpRender calls=%ld matches=%ld last=%08X | dispRender calls=%ld skipped=%ld lastObj=%08X | atomRender calls=%ld skipped=%ld hiddenAtomics=%d | effRender skipped=%ld | hidden=%d players=%08X,%08X,%08X | matchedByCaller=",
        (long)g_diagRenderCalls, (long)g_diagRenderMatches, (unsigned)g_diagLastClump,
        (long)g_diagDispCalls, (long)g_diagDispSkipped, (unsigned)g_diagLastDispObj,
        (long)g_diagAtomCalls, (long)g_diagAtomSkipped, g_hiddenAtomicCount,
        (long)g_diagEffectCalls,
        g_hiddenClumpCount,
        (unsigned)Rd32(g_base + RVA_PLAYER_OBJECTS),
        (unsigned)Rd32(g_base + RVA_PLAYER_OBJECTS + 4),
        (unsigned)Rd32(g_base + RVA_PLAYER_OBJECTS + 8));
    for (int i = 0; i < g_diagMatchedCallerCount && n < 1100; ++i)
        n += wsprintfA(buf + n, "%08X:%ld,", (unsigned)g_diagMatchedCallers[i].key, (long)g_diagMatchedCallers[i].count);
    Log(buf);

    // Top unmatched clumps (candidates for the still-visible character model).
    int topCount = 0;
    for (int i = 0; i < 256; ++i)
    {
        DiagStat& s = g_diagUnmatched[i];
        if (s.key == 0 || s.count < 5)
            continue;
        int pos = topCount;
        while (pos > 0 && g_diagUnmatchedTop[pos - 1].count < s.count)
        {
            g_diagUnmatchedTop[pos] = g_diagUnmatchedTop[pos - 1];
            --pos;
        }
        if (pos < 12)
        {
            g_diagUnmatchedTop[pos] = s;
            if (topCount < 12)
                ++topCount;
        }
    }
    n = wsprintfA(buf, "diag: unmatchedTop=");
    for (int i = 0; i < topCount && n < 1250; ++i)
        n += wsprintfA(buf + n, "%08X:%ld@%08X,", (unsigned)g_diagUnmatchedTop[i].key,
                       (long)g_diagUnmatchedTop[i].count, (unsigned)g_diagUnmatchedTop[i].caller);
    Log(buf);

    // Try to find the frequent unmatched clumps inside the player objects
    // (they may be stored at a field we do not collect yet).
    n = wsprintfA(buf, "diag: ownerScan=");
    for (int i = 0; i < topCount && n < 1200; ++i)
    {
        if (g_diagUnmatchedTop[i].count < 25)
            continue;
        uintptr_t want = g_diagUnmatchedTop[i].key;
        uintptr_t found = 0;
        for (int pi = 0; pi < 8 && !found; ++pi)
        {
            uintptr_t p = (uintptr_t)Rd32(g_base + RVA_PLAYER_OBJECTS + (uint32_t)pi * 4);
            if (p < 0x10000 || p >= 0x80000000u)
                continue;
            for (uint32_t off = 0; off < 0x1400; off += 4)
            {
                if (Rd32(p + off) == (uint32_t)want)
                {
                    found = p + off;
                    break;
                }
            }
        }
        n += wsprintfA(buf + n, "%08X->%08X,", (unsigned)want, (unsigned)found);
    }
    Log(buf);

    // Model-clump table of the first player object (name bytes as hex).
    uintptr_t p0 = (uintptr_t)Rd32(g_base + RVA_PLAYER_OBJECTS);
    if (p0 >= 0x10000 && p0 < 0x80000000u)
    {
        uintptr_t arr = (uintptr_t)Rd32(p0 + PLAYER_MODEL_OBJECT);
        n = wsprintfA(buf, "diag: p0=%08X modelArray=%08X entries=", (unsigned)p0, (unsigned)arr);
        if (arr >= 0x10000 && arr < 0x80000000u)
        {
            for (int k = 0; k < 12 && n < 1250; ++k)
            {
                uintptr_t entry = arr + (uintptr_t)k * 8;
                uint32_t name = Rd32(entry);
                uint32_t clump = Rd32(entry + 4);
                n += wsprintfA(buf + n, "[%08X=%08X]", (unsigned)name, (unsigned)clump);
                if ((name & 0xFF) == 0x0A)
                    break;
            }
        }
        Log(buf);
    }

    // Reset per-second statistics.
    g_diagRenderCalls = 0;
    g_diagRenderMatches = 0;
    g_diagDispCalls = 0;
    g_diagDispSkipped = 0;
    g_diagAtomCalls = 0;
    g_diagAtomSkipped = 0;
    g_diagEffectCalls = 0;
    g_diagMatchedCallerCount = 0;
    for (int i = 0; i < 256; ++i)
    {
        g_diagUnmatched[i].key = 0;
        g_diagUnmatched[i].caller = 0;
        g_diagUnmatched[i].count = 0;
    }
    for (int i = 0; i < 12; ++i)
    {
        g_diagUnmatchedTop[i].key = 0;
        g_diagUnmatchedTop[i].caller = 0;
        g_diagUnmatchedTop[i].count = 0;
    }
}

// Hook for the character model render helpers (called from player Disp).
// Returns 1 to let the original draw the character, or 0 to skip it entirely.
// Free flight only runs in a stage (GameState == InGame) and only with the
// mod enabled, so ordinary gameplay / menus are not affected.
static int DispRenderHook(uintptr_t obj, uintptr_t caller)
{
    (void)caller;
    if (!g_base || !g_enabled)
        return 1;
    if ((int)Rd32(g_base + RVA_GAME_STATE) != 5)
        return 1;
    g_diagDispCalls++;
    g_diagLastDispObj = obj;
    g_diagDispSkipped++;
    return 0;
}

// Filter for the world-sector atomic render path (0x66A319 / 0x66A373), which
// calls atomic->renderCallBack directly without going through RpClumpRender.
// Returns 1 to let the original callback draw the atomic, or 0 to skip it.
static int AtomicRenderFilterHook(uintptr_t atomic)
{
    if (!g_base || !g_enabled)
        return 1;
    if ((int)Rd32(g_base + RVA_GAME_STATE) != 5)
        return 1;
    g_diagAtomCalls++;
    for (int i = 0; i < g_hiddenAtomicCount; ++i)
    {
        if (g_hiddenAtomics[i] == atomic)
        {
            g_diagAtomSkipped++;
            return 0;
        }
    }
    return 1;
}

// Hook for the character effect renderer 0x62F9A0 (called from TDisp).  It draws
// the translucent shimmering sphere/aura clumps around the characters (e.g.
// while jumping).  Returns 1 to let the original draw them, or 0 to skip.
static int EffectRenderFilterHook()
{
    if (!g_base || !g_enabled)
        return 1;
    if ((int)Rd32(g_base + RVA_GAME_STATE) != 5)
        return 1;
    g_diagEffectCalls++;
    return 0;
}

// Hook for RpClumpRender: returns 1 to let the original draw the clump, or 0 to
// skip drawing it (used to make the characters invisible in free flight).
// 'caller' is the return address inside the code that invoked RpClumpRender.
static int ClumpRenderHook(uintptr_t clump, uintptr_t caller)
{
    g_diagRenderCalls++;
    g_diagLastClump = clump;
    if (g_hidePlayers)
    {
        for (int i = 0; i < g_hiddenClumpCount; ++i)
        {
            if (g_hiddenClumps[i] == clump)
            {
                g_diagRenderMatches++;
                DiagAddCaller(caller);
                return 0;
            }
        }
        DiagAddUnmatched(clump, caller);
    }
    return 1;
}

// -----------------------------------------------------------------------------
// On-screen popup notification shown when the toggle sequence is entered
// (a small topmost click-through overlay window; no game rendering hooks).
// -----------------------------------------------------------------------------
struct ToastData
{
    HFONT font;
    int enabled;
    char text[64];
};

static volatile LONG g_toastGen = 0;

static LRESULT CALLBACK ToastWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    ToastData* td = (ToastData*)(LONG_PTR)GetWindowLongA(hwnd, GWL_USERDATA);
    switch (msg)
    {
    case WM_CREATE:
        SetWindowLongA(hwnd, GWL_USERDATA,
                       (LONG)(LONG_PTR)((CREATESTRUCTA*)lParam)->lpCreateParams);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
    {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        HBRUSH bg = CreateSolidBrush(RGB(16, 18, 26));
        FillRect(dc, &rc, bg);
        DeleteObject(bg);
        HBRUSH border = CreateSolidBrush((td && td->enabled) ? RGB(70, 220, 120) : RGB(255, 150, 60));
        RECT b = rc;
        InflateRect(&b, -2, -2);
        FrameRect(dc, &b, border);
        DeleteObject(border);
        HGDIOBJ oldFont = NULL;
        if (td && td->font)
            oldFont = SelectObject(dc, td->font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(240, 244, 255));
        DrawTextA(dc, (td ? td->text : ""), -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (oldFont)
            SelectObject(dc, oldFont);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static DWORD WINAPI ToastThreadProc(LPVOID param)
{
    LONG v = (LONG)(intptr_t)param;
    LONG gen = v >> 1;
    int enabled = (int)(v & 1);
    if (gen != g_toastGen)
        return 0;

    WNDCLASSA wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc = ToastWndProc;
    wc.hInstance = g_hinst;
    wc.lpszClassName = "SonicHeroesFreeFlightToast";
    RegisterClassA(&wc); // fails harmlessly if the class is already registered

    ToastData td;
    ZeroMemory(&td, sizeof(td));
    td.enabled = enabled;
    lstrcpynA(td.text, enabled ? "Free Flight: ON" : "Free Flight: OFF", sizeof(td.text));

    HDC screen = GetDC(NULL);
    int dpiY = screen ? GetDeviceCaps(screen, LOGPIXELSY) : 96;
    if (dpiY <= 0)
        dpiY = 96;
    td.font = CreateFontA(-MulDiv(22, dpiY, 96), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                          DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                          CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    SIZE sz;
    sz.cx = 0;
    sz.cy = 0;
    if (screen)
    {
        HGDIOBJ old = td.font ? SelectObject(screen, td.font) : NULL;
        GetTextExtentPoint32A(screen, td.text, lstrlenA(td.text), &sz);
        if (old)
            SelectObject(screen, old);
        ReleaseDC(NULL, screen);
    }
    int w = sz.cx + MulDiv(64, dpiY, 96);
    if (w < 260)
        w = 260;
    int h = (sz.cy > 22 ? sz.cy : 22) + MulDiv(34, dpiY, 96);

    // Top-center of the foreground (game) window's client area.
    int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int y = MulDiv(64, dpiY, 96);
    HWND fg = GetForegroundWindow();
    if (fg)
    {
        RECT cr;
        if (GetClientRect(fg, &cr))
        {
            POINT p;
            p.x = 0;
            p.y = 0;
            ClientToScreen(fg, &p);
            x = p.x + ((cr.right - cr.left) - w) / 2;
            y = p.y + MulDiv(48, dpiY, 96);
        }
    }

    HWND hwnd = CreateWindowExA(
        WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        "SonicHeroesFreeFlightToast", td.text, WS_POPUP,
        x, y, w, h, NULL, NULL, g_hinst, &td);
    if (hwnd)
    {
        SetLayeredWindowAttributes(hwnd, 0, 238, LWA_ALPHA);
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        UpdateWindow(hwnd);
        DWORD start = GetTickCount();
        MSG m;
        while (GetTickCount() - start < 2600 && gen == g_toastGen)
        {
            while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
            {
                if (m.message == WM_QUIT)
                    break;
                TranslateMessage(&m);
                DispatchMessageA(&m);
            }
            Sleep(10);
        }
        DestroyWindow(hwnd);
    }
    if (td.font)
        DeleteObject(td.font);
    return 0;
}

static void ShowToast(bool enabled)
{
    LONG gen = InterlockedIncrement(&g_toastGen);
    LONG param = (gen << 1) | (enabled ? 1 : 0);
    HANDLE t = CreateThread(NULL, 0, ToastThreadProc, (LPVOID)(intptr_t)param, 0, NULL);
    if (t)
        CloseHandle(t);
}

// Remove bits from the held/pressed state of every processed input copy.
static void ConsumeInput(int controller, uint32_t mask)
{
    const uint32_t arrays[3] = { RVA_SGAMEPERI_MENU, RVA_SGAMEPERI_GAME, RVA_FINAL_INPUTS };
    for (int i = 0; i < 3; ++i)
    {
        SkyPadInput* in = InputSlot(arrays[i], controller);
        in->held &= ~mask;
        in->pressed &= ~mask;
    }
}

// -----------------------------------------------------------------------------
// Save-file screen sequence detection
// -----------------------------------------------------------------------------
// Called at the entry of ADV_FILESELECT::tick (ecx = ADV_FILESELECT*), before the
// menu processes its input.  Matched buttons are removed from the input copies
// so the file list never reacts to the sequence itself.
static void TickHook(uintptr_t obj)
{
    (void)obj;
    if (!g_base)
        return;

    // We are in a menu, make sure the cursor is not left hidden.
    SetCursorHidden(false);
    SetNoDeathFromFall(false);
    ClearHiddenClumps();

    int controller = (int)Rd32(g_base + RVA_PERI_CTRL_MAP);
    if (controller < 0 || controller > 3)
        controller = 0;

    uint32_t pressed = InputSlot(RVA_SGAMEPERI_MENU, controller)->pressed;
    DWORD now = GetTickCount();

    if (g_seqPos > 0 && (DWORD)(now - g_seqLastTick) > 3000)
        g_seqPos = 0;

    if (pressed == 0)
        return;

    int pos = g_seqPos;
    uint32_t consume = 0;

    if (pos < 8)
    {
        uint32_t want;
        switch (kSeqDir[pos])
        {
        case 0: want = kUpMask;    break;
        case 1: want = kDownMask;  break;
        case 2: want = kLeftMask;  break;
        default: want = kRightMask; break;
        }

        if (pressed & want)
        {
            ++pos;
            consume = pressed & DIR_MASK;
            g_seqLastTick = now;
            if (pos == 8)
                Log("sequence: directions matched");
        }
        else if (pressed & (DIR_MASK | CONFIRM_MASK | BTN_FORML | BTN_FORMR))
        {
            // Wrong symbol: restart, or start over if this press was also Up.
            pos = (pressed & kUpMask) ? 1 : 0;
            g_seqLastTick = now;
        }
    }
    else if (pos == 8)
    {
        // "Action" - confirm/action button.  Accept Jump/Enter as confirm, as well
        // as the Action button itself (the PC controls call X "action/cancel").
        if (pressed & CONFIRM_MASK)
        {
            pos = 9;
            consume = pressed & CONFIRM_MASK;
            g_seqLastTick = now;
            Log("sequence: action matched");
        }
        else if (pressed & (DIR_MASK | BTN_FORML | BTN_FORMR))
        {
            pos = (pressed & kUpMask) ? 1 : 0;
            g_seqLastTick = now;
        }
    }
    else
    {
        // "Cancel" - the Action button (X on the default PC layout).
        if (pressed & BTN_ACTION)
        {
            consume = pressed & CONFIRM_MASK;
            LONG newValue = g_enabled ? 0 : 1;
            InterlockedExchange(&g_enabled, newValue);
            g_flight.initialized = false;
            g_flight.vel.x = g_flight.vel.y = g_flight.vel.z = 0.0f;
            g_mouseValid = false;
            SetCursorHidden(false);
            SetNoDeathFromFall(false);
            ClearHiddenClumps();
            pos = 0;
            g_seqLastTick = now;
            Log(newValue ? "free flight ENABLED" : "free flight DISABLED");
            ShowToast(newValue != 0);
        }
        else if (pressed & (DIR_MASK | BTN_JUMP | BTN_START | BTN_FORML | BTN_FORMR))
        {
            pos = (pressed & kUpMask) ? 1 : 0;
            g_seqLastTick = now;
        }
    }

    if (consume)
        ConsumeInput(controller, consume);

    g_seqPos = pos;
}

// Finish the current stage as if the Goal Ring was reached.  The game's own
// goal-hit code calls ACTION::SetGoalAction(teamIndex, &Action) and bumps the
// per-team victory count; we do the same (only while an action is running).
static bool g_finishHeld = false;

static void TryTriggerGoalFinish(uintptr_t leader)
{
    uintptr_t action = g_base + RVA_ACTION;
    int state = (int)Rd32(action + 8);
    if (state != 5 && state != 0xa)
        return;
    int teamIndex = (int)Rd8(leader + PLAYER_INDEX);
    if (teamIndex < 0 || teamIndex > 3)
        return;
    typedef void (__fastcall *SetGoalActionFn)(int, uintptr_t);
    SetGoalActionFn setGoalAction = (SetGoalActionFn)(g_base + RVA_SET_GOAL_ACTION);
    setGoalAction(teamIndex, action);
    uint8_t* victory = (uint8_t*)(g_base + RVA_PARAM_VICTORY);
    int v = (int)victory[teamIndex] + 1;
    if (v < 0) v = 0;
    if (v > 2) v = 2;
    victory[teamIndex] = (uint8_t)v;
    Log("key 0: stage finish triggered");
}

// -----------------------------------------------------------------------------
// Free-flight movement + first-person camera
// -----------------------------------------------------------------------------
// The camera modes run before the players each frame and finish by copying the
// current CAMERA_SETPARAM (0xA606B0) into the active HeroesCamera.  We hook
// TObjCamera::updateCameraParameter, take over CAMERA_SETPARAM when free flight
// is active, and maintain our own yaw/pitch.  This keeps the view independent
// from the engine's automatic camera rotation (which used to feed back into the
// movement direction and made Sonic fly in circles).
static void CameraUpdateHook()
{
    if (!g_base)
        return;

    if (!g_enabled)
    {
        g_flight.initialized = false;
        g_mouseValid = false;
        g_finishHeld = false;
        SetCursorHidden(false);
        SetNoDeathFromFall(false);
        ClearHiddenClumps();
        return;
    }

    // Only while actually playing a stage (GameState.InGame == 5).
    if ((int)Rd32(g_base + RVA_GAME_STATE) != 5)
    {
        g_flight.initialized = false;
        g_mouseValid = false;
        g_finishHeld = false;
        SetCursorHidden(false);
        SetNoDeathFromFall(false);
        ClearHiddenClumps();
        return;
    }

    // Free flight is active in a stage: the player cannot be killed by the
    // death collision planes (xx.cl) below the stage.  The goal ring check is
    // independent and still works.
    SetNoDeathFromFall(true);

    // Hide all playable character models in this mode (first-person view).
    CollectPlayerClumps();

    // Only override the primary (player 1) camera.
    if ((int)Rd32(g_base + RVA_CAMERA_INDEX) != 0)
        return;

    uintptr_t team = (uintptr_t)Rd32(g_base + RVA_TEAM_TOP);
    if (!team)
        return;
    uintptr_t leader = (uintptr_t)Rd32(team + TEAM_POSTED0);
    if (!leader)
        return;

    // Free flight is active in a stage: hide the mouse cursor.
    SetCursorHidden(true);

    float* pos = (float*)(leader + PLAYER_POSITION);
    uintptr_t param = g_base + RVA_CAM_PARAM;

    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!g_qpcInit)
    {
        QueryPerformanceFrequency(&g_qpcFreq);
        g_qpcLast = now;
        g_qpcInit = true;
    }

    if (!g_flight.initialized || g_flight.team != team || g_flight.leader != leader)
    {
        g_flight.initialized = true;
        g_flight.team = team;
        g_flight.leader = leader;
        g_flight.pos.x = pos[0];
        g_flight.pos.y = pos[1];
        g_flight.pos.z = pos[2];
        g_flight.vel.x = g_flight.vel.y = g_flight.vel.z = 0.0f;

        // Start with the direction the game camera was looking in this frame.
        g_yaw = BamsToRad(Rd32(param + CAMPARAM_YAW));
        g_pitch = BamsToRad(Rd32(param + CAMPARAM_PITCH));
        if (g_pitch > kPi * 0.5f)   g_pitch -= kPi;
        if (g_pitch < -kPi * 0.5f)  g_pitch += kPi;
        if (g_pitch > 1.55f)  g_pitch = 1.55f;
        if (g_pitch < -1.55f) g_pitch = -1.55f;

        g_qpcLast = now;
        g_mouseValid = false;
    }

    float dt = (float)((double)(now.QuadPart - g_qpcLast.QuadPart) / (double)g_qpcFreq.QuadPart);
    g_qpcLast = now;
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.05f) dt = 0.05f;

    // Number keys 1..4 (top row only, NumPad is left untouched) select the
    // flight speed level.
    int newSpeedLevel = g_speedLevel;
    for (int i = 0; i < 4; ++i)
    {
        int key = 0x31 + i;                          // '1'..'4' (top row)
        if (GetAsyncKeyState(key) & 0x8000)
            newSpeedLevel = i;
    }
    if (newSpeedLevel != g_speedLevel)
    {
        g_speedLevel = newSpeedLevel;
        static const char* const kSpeedLog[4] = {
            "speed level 1 (1.0x)", "speed level 2 (10.0x)",
            "speed level 3 (20.0x)", "speed level 4 (60.0x)"
        };
        Log(kSpeedLog[g_speedLevel]);
    }
    float speedMul = kSpeedMultipliers[g_speedLevel];

    // Key 0 (top row only, NumPad untouched): finish the current stage right
    // away, like touching the Goal Ring.
    bool finishHeld = (GetAsyncKeyState(0x30) & 0x8000) != 0;
    if (finishHeld && !g_finishHeld)
        TryTriggerGoalFinish(leader);
    g_finishHeld = finishHeld;

    // Teleport/respawn detection: snap the flight position to the game.
    float dx = pos[0] - g_flight.pos.x;
    float dy = pos[1] - g_flight.pos.y;
    float dz = pos[2] - g_flight.pos.z;
    if (dx * dx + dy * dy + dz * dz > 30.0f * 30.0f)
    {
        g_flight.pos.x = pos[0];
        g_flight.pos.y = pos[1];
        g_flight.pos.z = pos[2];
        g_flight.vel.x = g_flight.vel.y = g_flight.vel.z = 0.0f;
    }

    int controller = (int)Rd8(team + TEAM_CONTROLLER);
    if (controller < 0 || controller > 3)
        controller = 0;
    SkyPadInput* in = InputSlot(RVA_SGAMEPERI_GAME, controller);
    uint32_t held = in->held;

    // Keyboard camera rotation (Shift / Ctrl by default).
    if (held & BTN_CAMERA_R) g_yaw -= kYawRate * dt;
    if (held & BTN_CAMERA_L) g_yaw += kYawRate * dt;

    // Page Up / Page Down pitch alternative for keyboard-only play.
    if (GetAsyncKeyState(VK_PRIOR) & 0x8000) g_pitch += kPitchKeyRate * dt;
    if (GetAsyncKeyState(VK_NEXT)  & 0x8000) g_pitch -= kPitchKeyRate * dt;

    // Mouse look: take the relative cursor movement around the client center.
    HWND fg = GetForegroundWindow();
    if (fg)
    {
        DWORD fgPid = 0;
        GetWindowThreadProcessId(fg, &fgPid);
        RECT rc;
        if (fgPid == GetCurrentProcessId() && GetClientRect(fg, &rc) &&
            rc.right > 0 && rc.bottom > 0)
        {
            POINT center;
            center.x = (rc.right - rc.left) / 2;
            center.y = (rc.bottom - rc.top) / 2;
            ClientToScreen(fg, &center);

            POINT cur;
            if (GetCursorPos(&cur))
            {
                int mdx = cur.x - center.x;
                int mdy = cur.y - center.y;
                if (g_mouseValid && mdx > -260 && mdx < 260 && mdy > -260 && mdy < 260)
                {
                    g_yaw   -= (float)mdx * kMouseSensitivity;
                    g_pitch -= (float)mdy * kMouseSensitivity;
                }
                SetCursorPos(center.x, center.y);
                g_mouseValid = true;
            }
        }
        else
        {
            g_mouseValid = false;
        }
    }

    if (g_pitch > 1.55f)  g_pitch = 1.55f;
    if (g_pitch < -1.55f) g_pitch = -1.55f;
    if (g_yaw > kPi)      g_yaw -= kTwoPi;
    if (g_yaw < -kPi)     g_yaw += kTwoPi;
    if (g_yaw > kPi)      g_yaw -= kTwoPi;
    if (g_yaw < -kPi)     g_yaw += kTwoPi;

    float cy = cosf(g_yaw);
    float sy = sinf(g_yaw);
    float cp = cosf(g_pitch);
    float sp = sinf(g_pitch);

    // View direction and horizontal right vector (engine convention, see
    // TCameraMisc__CalcAngXY2UnitVector / GetCamAngleXYV).
    float fx = -sy * cp;
    float fy = sp;
    float fz = -cy * cp;
    float rx = cy;
    float rz = -sy;

    float fwd = 0.0f;
    if (held & kUpMask)    fwd += 1.0f;
    if (held & kDownMask)  fwd -= 1.0f;

    float strafe = 0.0f;
    if (held & kRightMask) strafe += 1.0f;
    if (held & kLeftMask)  strafe -= 1.0f;

    float dirx = fx * fwd + rx * strafe;
    float diry = fy * fwd;
    float dirz = fz * fwd + rz * strafe;
    float len = sqrtf(dirx * dirx + diry * diry + dirz * dirz);
    if (len > 1.0f)
    {
        dirx /= len;
        diry /= len;
        dirz /= len;
    }

    float tx = dirx * kHorizontalSpeed * speedMul;
    float ty = diry * kHorizontalSpeed * speedMul;
    float tz = dirz * kHorizontalSpeed * speedMul;

    // Optional gentle direct altitude control.  The main way to climb/descend
    // is still to look up/down and press forward.  LMB/RMB come from the
    // separate mouse helper ASI and act exactly like Jump/Action here.
    if ((held & BTN_JUMP) || g_mouseLmb)   ty += kManualVertSpeed * speedMul;
    if ((held & BTN_ACTION) || g_mouseRmb) ty -= kManualVertSpeed * speedMul;

    // Smooth acceleration so vertical movement and stops are not abrupt.
    float blend = dt * kAccelRate;
    if (blend > 1.0f) blend = 1.0f;
    g_flight.vel.x += (tx - g_flight.vel.x) * blend;
    g_flight.vel.y += (ty - g_flight.vel.y) * blend;
    g_flight.vel.z += (tz - g_flight.vel.z) * blend;

    g_flight.pos.x += g_flight.vel.x * dt;
    g_flight.pos.y += g_flight.vel.y * dt;
    g_flight.pos.z += g_flight.vel.z * dt;

    // First-person camera sitting at the leader's head/eyes.
    float ex = g_flight.pos.x + fx * kEyeForward;
    float ey = g_flight.pos.y + kEyeHeight + fy * kEyeForward;
    float ez = g_flight.pos.z + fz * kEyeForward;

    WrFloat(param + CAMPARAM_POSITION + 0, ex);
    WrFloat(param + CAMPARAM_POSITION + 4, ey);
    WrFloat(param + CAMPARAM_POSITION + 8, ez);

    int16_t yawBams   = RadToBams(g_yaw);
    int16_t pitchBams = RadToBams(g_pitch);
    Wr32(param + CAMPARAM_PITCH, (uint16_t)pitchBams);
    Wr32(param + CAMPARAM_YAW,   (uint16_t)yawBams);
    Wr32(param + CAMPARAM_ROLL,  0);

    WrFloat(param + CAMPARAM_FORWARD + 0, fx);
    WrFloat(param + CAMPARAM_FORWARD + 4, fy);
    WrFloat(param + CAMPARAM_FORWARD + 8, fz);

    WrFloat(param + CAMPARAM_LOOKAT + 0, ex + fx * kCamDistance);
    WrFloat(param + CAMPARAM_LOOKAT + 4, ey + fy * kCamDistance);
    WrFloat(param + CAMPARAM_LOOKAT + 8, ez + fz * kCamDistance);
    WrFloat(param + CAMPARAM_DISTANCE, kCamDistance);
}

// Called at the entry of TObjOldPlayer::UpdateFrame for every player/leader.
static void UpdateFrameHook(uintptr_t player)
{
    if (!g_base || !g_enabled || !g_flight.initialized)
        return;

    if ((int)Rd32(g_base + RVA_GAME_STATE) != 5)
        return;

    if (player != g_flight.leader)
        return;

    if (player != (uintptr_t)Rd32(g_flight.team + TEAM_POSTED0))
        return;

    float* pos = (float*)(player + PLAYER_POSITION);
    float* spd = (float*)(player + PLAYER_VELOCITY);

    // Apply the flight position and velocity just before the render matrices
    // are built for this frame.
    pos[0] = g_flight.pos.x;
    pos[1] = g_flight.pos.y;
    pos[2] = g_flight.pos.z;
    spd[0] = g_flight.vel.x;
    spd[1] = g_flight.vel.y;
    spd[2] = g_flight.vel.z;

    // Face the model along the camera yaw.
    *(volatile int16_t*)(player + PLAYER_ROT_YAW) = RadToBams(g_yaw);
}

// -----------------------------------------------------------------------------
// Runtime hook installation (x86 machine-code thunks + 6-byte JMP patches)
// -----------------------------------------------------------------------------
static const uint8_t kUpdateOrig[6]    = { 0x83, 0xEC, 0x1C, 0x56, 0x8B, 0xF0 }; // sub esp,1C; push esi; mov esi,eax
static const uint8_t kTickOrig[6]      = { 0x56, 0x57, 0x8B, 0xF9, 0x33, 0xF6 }; // push esi; push edi; mov edi,ecx; xor esi,esi
static const uint8_t kCamUpdateOrig[5] = { 0xA1, 0xE8, 0x0B, 0xA6, 0x00 };       // mov eax, dword ptr [0xA60BE8]
static const uint8_t kClumpRenderOrig[5] = { 0x8B, 0x44, 0x24, 0x04, 0x53 };     // mov eax, [esp+4]; push ebx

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

// Build a thunk:
//   pushfd; pushad; mov ebp,esp; and esp,-16; sub esp,12;
//   push dword [ebp+argOffset]; mov eax,hookFn; call eax; add esp,16;
//   mov esp,ebp; popad; popfd;
//   <original overwritten bytes>; push returnAddress; ret
// All transfers use absolute immediates, so the thunk may live anywhere.
static uint8_t* BuildThunk(uint8_t* mem, uint8_t argOffset, const uint8_t* orig, int origLen,
                           uint32_t returnAddress, void* hookFn)
{
    CodeBuf c;
    c.u8(0x9C);                                  // pushfd
    c.u8(0x60);                                  // pushad
    c.u8(0x89); c.u8(0xE5);                      // mov ebp, esp
    c.u8(0x83); c.u8(0xE4); c.u8(0xF0);          // and esp, 0xFFFFFFF0
    c.u8(0x83); c.u8(0xEC); c.u8(0x0C);          // sub esp, 12
    c.u8(0xFF); c.u8(0x75); c.u8(argOffset);     // push dword ptr [ebp+argOffset]
    c.u8(0xB8); c.u32((uint32_t)(uintptr_t)hookFn); // mov eax, hookFn
    c.u8(0xFF); c.u8(0xD0);                      // call eax
    c.u8(0x83); c.u8(0xC4); c.u8(0x10);          // add esp, 16
    c.u8(0x89); c.u8(0xEC);                      // mov esp, ebp
    c.u8(0x61);                                  // popad
    c.u8(0x9D);                                  // popfd
    c.bytes(orig, origLen);                      // replay overwritten instructions
    c.u8(0x68); c.u32(returnAddress);            // push returnAddress
    c.u8(0xC3);                                  // ret

    memcpy(mem, c.b, (size_t)c.n);
    return mem;
}

// Thunk for a hook function without arguments.
static uint8_t* BuildThunkNoArg(uint8_t* mem, const uint8_t* orig, int origLen,
                                uint32_t returnAddress, void* hookFn)
{
    CodeBuf c;
    c.u8(0x9C);                                  // pushfd
    c.u8(0x60);                                  // pushad
    c.u8(0x89); c.u8(0xE5);                      // mov ebp, esp
    c.u8(0x83); c.u8(0xE4); c.u8(0xF0);          // and esp, 0xFFFFFFF0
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

// Thunk for a cdecl hook with one argument whose hook function returns 1 to
// continue with the original instructions or 0 to skip them and return
// immediately (used for RpClumpRender to hide character clumps).
// Layout:
//   pushfd; pushad; mov ebp,esp; and esp,-16;
//   push [ebp+0x28]; mov eax,hookFn; call eax; add esp,4; test eax,eax; jz skip
//   mov esp,ebp; popad; popfd; <orig bytes>; push returnAddress; ret
// skip:
//   mov esp,ebp; mov dword [ebp+0x1C],0; popad; popfd; ret
static uint8_t* BuildThunkSkip(uint8_t* mem, uint8_t argOffset, const uint8_t* orig, int origLen,
                               uint32_t returnAddress, void* hookFn)
{
    CodeBuf c;
    c.u8(0x9C);                                  // pushfd
    c.u8(0x60);                                  // pushad
    c.u8(0x89); c.u8(0xE5);                      // mov ebp, esp
    c.u8(0x83); c.u8(0xE4); c.u8(0xF0);          // and esp, -16
    c.u8(0xFF); c.u8(0x75); c.u8(0x24);          // push dword ptr [ebp+0x24] (caller return address)
    c.u8(0xFF); c.u8(0x75); c.u8(argOffset);     // push dword ptr [ebp+argOffset] (first arg)
    c.u8(0xB8); c.u32((uint32_t)(uintptr_t)hookFn); // mov eax, hookFn
    c.u8(0xFF); c.u8(0xD0);                      // call eax
    c.u8(0x83); c.u8(0xC4); c.u8(0x08);          // add esp, 8
    c.u8(0x85); c.u8(0xC0);                      // test eax, eax
    c.u8(0x74); c.u8((uint8_t)(10 + origLen));   // jz skip (mov esp,popad,popfd,orig,push,ret)
    c.u8(0x89); c.u8(0xEC);                      // mov esp, ebp
    c.u8(0x61);                                  // popad
    c.u8(0x9D);                                  // popfd
    c.bytes(orig, origLen);                      // replay overwritten instructions
    c.u8(0x68); c.u32(returnAddress);            // push returnAddress
    c.u8(0xC3);                                  // ret
    c.u8(0x89); c.u8(0xEC);                      // skip: mov esp, ebp
    c.u8(0xC7); c.u8(0x45); c.u8(0x1C); c.u32(0); // mov dword ptr [ebp+0x1C], 0 (return 0)
    c.u8(0x61);                                  // popad
    c.u8(0x9D);                                  // popfd
    c.u8(0xC3);                                  // ret

    memcpy(mem, c.b, (size_t)c.n);
    return mem;
}

// Install an absolute jump over the overwritten bytes.
//   6 bytes: push thunkAddress; ret
//   5+ bytes: jmp rel32 (remaining bytes padded with NOP)
// The caller is responsible for the thunk replaying exactly 'count' original
// bytes and returning to target+count.
static bool InstallPatch(uintptr_t target, void* thunk, const uint8_t* expected, int count)
{
    if (count < 5 || count > 16)
        return false;
    if (memcmp((const void*)target, expected, (size_t)count) != 0)
        return false;

    DWORD oldProtect = 0;
    if (!VirtualProtect((void*)target, (SIZE_T)count, PAGE_EXECUTE_READWRITE, &oldProtect))
        return false;

    uint8_t* p = (uint8_t*)target;
    if (count == 6)
    {
        uint32_t dest = (uint32_t)(uintptr_t)thunk;
        p[0] = 0x68; // push imm32
        memcpy(p + 1, &dest, 4);
        p[5] = 0xC3; // ret
    }
    else
    {
        int64_t delta = (int64_t)(uintptr_t)thunk - (int64_t)(target + 5);
        if (delta < -0x70000000LL || delta > 0x70000000LL)
        {
            VirtualProtect((void*)target, (SIZE_T)count, oldProtect, &oldProtect);
            return false;
        }
        int32_t rel = (int32_t)delta;
        p[0] = 0xE9; // jmp rel32
        memcpy(p + 1, &rel, 4);
        for (int i = 5; i < count; ++i)
            p[i] = 0x90; // nop padding
    }

    VirtualProtect((void*)target, (SIZE_T)count, oldProtect, &oldProtect);
    FlushInstructionCache(GetCurrentProcess(), (void*)target, (SIZE_T)count);
    return true;
}

// Thunk for the world-sector atomic callback call site.  The site is
//   push esi
//   call dword ptr [esi+0x48]
//   add esp, 4
// and we overwrite the last two instructions (6 bytes) with a jmp here.
// On entry [esp] = atomic (pushed by "push esi").  If the filter allows the
// draw we run the original callback; otherwise we drop the argument and return
// to the instruction after the original "add esp, 4".
static uint8_t* BuildAtomicSiteThunk(uint8_t* mem, void* hookFn, uint32_t backAddr)
{
    CodeBuf c;
    c.u8(0x9C);                                  // pushfd
    c.u8(0x60);                                  // pushad
    c.u8(0xFF); c.u8(0x74); c.u8(0x24); c.u8(0x24); // push [esp+0x24] (atomic)
    c.u8(0xB8); c.u32((uint32_t)(uintptr_t)hookFn); // mov eax, hookFn
    c.u8(0xFF); c.u8(0xD0);                      // call eax
    c.u8(0x83); c.u8(0xC4); c.u8(0x04);          // add esp, 4
    c.u8(0x85); c.u8(0xC0);                      // test eax, eax
    int jzPos = c.n;
    c.u8(0x74); c.u8(0x00);                      // jz skip
    c.u8(0x61);                                  // popad
    c.u8(0x9D);                                  // popfd
    c.u8(0xFF); c.u8(0x56); c.u8(0x48);          // call dword ptr [esi+0x48]
    c.u8(0x83); c.u8(0xC4); c.u8(0x04);          // add esp, 4 (drop atomic arg)
    c.u8(0x68); c.u32(backAddr);                 // push backAddr
    c.u8(0xC3);                                  // ret
    int skipPos = c.n;
    c.u8(0x61);                                  // popad
    c.u8(0x9D);                                  // popfd
    c.u8(0x83); c.u8(0xC4); c.u8(0x04);          // add esp, 4 (drop atomic arg)
    c.u8(0x68); c.u32(backAddr);                 // push backAddr
    c.u8(0xC3);                                  // ret
    c.b[jzPos + 1] = (uint8_t)(skipPos - (jzPos + 2));
    memcpy(mem, c.b, (size_t)c.n);
    return mem;
}

// Thunk for the TDisp effect renderer entry 0x62F9A0.  The overwritten bytes
// (sub esp,0x20; push ebp; mov ebp,[esp+0x28]) are replayed when the draw is
// allowed.  When skipped the function returns right away with 'ret 4' to clean
// its single stack argument, leaving all registers (including EAX) untouched.
static uint8_t* BuildEffectRenderThunk(uint8_t* mem, void* hookFn, const uint8_t* orig,
                                       int origLen, uint32_t returnAddress)
{
    CodeBuf c;
    c.u8(0x9C);                                  // pushfd
    c.u8(0x60);                                  // pushad
    c.u8(0x89); c.u8(0xE5);                      // mov ebp, esp
    c.u8(0x83); c.u8(0xE4); c.u8(0xF0);          // and esp, -16
    c.u8(0xB8); c.u32((uint32_t)(uintptr_t)hookFn); // mov eax, hookFn
    c.u8(0xFF); c.u8(0xD0);                      // call eax
    c.u8(0x89); c.u8(0xEC);                      // mov esp, ebp
    c.u8(0x85); c.u8(0xC0);                      // test eax, eax
    int jzPos = c.n;
    c.u8(0x74); c.u8(0x00);                      // jz skip
    c.u8(0x61);                                  // popad
    c.u8(0x9D);                                  // popfd
    c.bytes(orig, origLen);                      // replay overwritten instructions
    c.u8(0x68); c.u32(returnAddress);            // push returnAddress
    c.u8(0xC3);                                  // ret
    int skipPos = c.n;
    c.u8(0x61);                                  // popad
    c.u8(0x9D);                                  // popfd
    c.u8(0xC2); c.u8(0x04); c.u8(0x00);          // ret 4 (drop caller's arg)
    c.b[jzPos + 1] = (uint8_t)(skipPos - (jzPos + 2));
    memcpy(mem, c.b, (size_t)c.n);
    return mem;
}

static void InitMod()
{
    g_base = (uintptr_t)GetModuleHandleA(NULL);
    if (!g_base)
        return;

    uintptr_t tickAddr      = g_base + RVA_FILESELECT_TICK;
    uintptr_t updateAddr    = g_base + RVA_UPDATE_FRAME;
    uintptr_t camUpdateAddr = g_base + RVA_CAMERA_UPDATE;
    uintptr_t clumpAddr     = g_base + RVA_CLUMP_RENDER;
    uintptr_t effectAddr    = g_base + RVA_EFFECT_RENDER;

    // If the signatures are not the expected original code, the game is either
    // a different version or this DLL was already loaded/injected once.
    if (memcmp((const void*)tickAddr, kTickOrig, 6) != 0 ||
        memcmp((const void*)updateAddr, kUpdateOrig, 6) != 0 ||
        memcmp((const void*)camUpdateAddr, kCamUpdateOrig, 5) != 0 ||
        memcmp((const void*)clumpAddr, kClumpRenderOrig, 5) != 0 ||
        memcmp((const void*)effectAddr, kEffectRenderOrig, 8) != 0)
    {
        if (memcmp((const void*)tickAddr, "\x68", 1) == 0 &&
            memcmp((const void*)updateAddr, "\x68", 1) == 0)
            Log("init: hooks already installed (second copy ignored)");
        else
            Log("init: unexpected Tsonic_win.exe code - not patching");
        return;
    }

    uint8_t* mem = (uint8_t*)VirtualAlloc(NULL, 0x2000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!mem)
    {
        Log("init: VirtualAlloc failed");
        return;
    }

    uint8_t* tickThunk = BuildThunk(mem, 0x18, kTickOrig, 6,
                                    (uint32_t)(tickAddr + 6), (void*)&TickHook);
    uint8_t* updateThunk = BuildThunk(mem + 0x200, 0x1C, kUpdateOrig, 6,
                                      (uint32_t)(updateAddr + 6), (void*)&UpdateFrameHook);
    uint8_t* camUpdateThunk = BuildThunkNoArg(mem + 0x400, kCamUpdateOrig, 5,
                                              (uint32_t)(camUpdateAddr + 5), (void*)&CameraUpdateHook);
    // RpClumpRender receives its clump argument as cdecl arg1 (ebp+0x28).
    uint8_t* clumpThunk = BuildThunkSkip(mem + 0x600, 0x28, kClumpRenderOrig, 5,
                                         (uint32_t)(clumpAddr + 5), (void*)&ClumpRenderHook);
    FlushInstructionCache(GetCurrentProcess(), mem, 0x800);

    bool okTick   = InstallPatch(tickAddr, tickThunk, kTickOrig, 6);
    bool okUpdate = InstallPatch(updateAddr, updateThunk, kUpdateOrig, 6);
    bool okCam    = InstallPatch(camUpdateAddr, camUpdateThunk, kCamUpdateOrig, 5);
    bool okClump  = InstallPatch(clumpAddr, clumpThunk, kClumpRenderOrig, 5);

    if (okTick && okUpdate && okCam && okClump)
        Log("init: free flight hooks installed");
    else
        Log("init: failed to install one or more hooks");

    // Hide the playable character models: hook the model render helpers that
    // are called at the end of the player Disp functions.  They take 'this' in
    // ECX, which is saved at [ebp+0x18] by the thunk prologue.
    int helperOk = 0;
    for (int i = 0; i < kRenderHelperCount; ++i)
    {
        const RenderHelperHook& h = kRenderHelpers[i];
        uint8_t* thunk = BuildThunkSkip(mem + 0x800 + (size_t)i * 0x100, 0x18, h.orig, (int)h.len,
                                        (uint32_t)(g_base + (h.va - 0x400000) + h.len),
                                        (void*)&DispRenderHook);
        if (InstallPatch(g_base + (h.va - 0x400000), thunk, h.orig, (int)h.len))
            ++helperOk;
    }
    // World-sector atomic render path: 0x66A319 and 0x66A373 call
    // atomic->renderCallBack directly, bypassing RpClumpRender.
    int atomOk = 0;
    const uintptr_t atomSites[2] = { g_base + RVA_WORLD_ATOMIC_CALL1, g_base + RVA_WORLD_ATOMIC_CALL2 };
    for (int i = 0; i < 2; ++i)
    {
        uint8_t* thunk = BuildAtomicSiteThunk(mem + 0x1800 + (size_t)i * 0x100,
                                              (void*)&AtomicRenderFilterHook,
                                              (uint32_t)(atomSites[i] + 6));
        if (InstallPatch(atomSites[i], thunk, kAtomicCallOrig, 6))
            ++atomOk;
    }
    // Character effect renderer (shimmering aura/sphere around characters).
    int effectOk = 0;
    {
        uint8_t* thunk = BuildEffectRenderThunk(mem + 0x1A00, (void*)&EffectRenderFilterHook,
                                                kEffectRenderOrig, 8,
                                                (uint32_t)(effectAddr + 8));
        if (InstallPatch(effectAddr, thunk, kEffectRenderOrig, 8))
            ++effectOk;
    }
    FlushInstructionCache(GetCurrentProcess(), mem, 0x2000);

    char msg[96];
    wsprintfA(msg, "init: character render hooks installed: %d/%d", helperOk, kRenderHelperCount);
    Log(msg);
    wsprintfA(msg, "init: atomic render hooks installed: %d/2", atomOk);
    Log(msg);
    wsprintfA(msg, "init: effect render hook installed: %d/1", effectOk);
    Log(msg);
}

// -----------------------------------------------------------------------------
// Interface used by the separate mouse helper ASI (SonicHeroes.FreeFlightMouse)
// -----------------------------------------------------------------------------
extern "C" __declspec(dllexport) int FreeFlight_IsActive(void)
{
    return (g_base && g_enabled && g_flight.initialized) ? 1 : 0;
}

extern "C" __declspec(dllexport) void FreeFlight_SetMouseButtons(int lmb, int rmb)
{
    g_mouseLmb = lmb ? 1 : 0;
    g_mouseRmb = rmb ? 1 : 0;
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
        SetNoDeathFromFall(false);
        ClearHiddenClumps();
        SetCursorHidden(false);
    }
    return TRUE;
}
