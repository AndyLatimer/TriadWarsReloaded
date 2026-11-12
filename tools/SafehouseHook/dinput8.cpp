// SafehouseHook v4.1 - dinput8.dll proxy for Triad Wars 1.6.0.0 (CL 541920, x64)
//
// Opens the North Point safehouse door: press [E] (or pad Y/Triangle) on the
// landing to step into the apartment, and again next to the door to step out.
//
// How it works (all addresses are RVAs in TriadWars.exe, verified by disassembly):
//   * 0x7A0570  per-frame function of the main (simulation) thread. It takes the
//               frame delta in xmm0 and queues the render-thread commands
//               (message pump, present...). We detour it, so FrameTick() runs
//               once per frame on the thread that owns the simulation.
//               NOTE: PeekMessage/Present run on the render thread and a plain
//               Win32 thread is no better - neither may touch sim objects.
//   * 0x5958B0  TSActor::TeleportToTransform. We replicate what it does without
//               needing the TSActor: PlaceOnGround (0x3B3390), allocate 0x90
//               bytes (0x1BF580), construct a TeleportEvent (0x445290) addressed
//               to the SimObject's name UID (SimObject+0x40) and hand it to the
//               event dispatcher (0x1F0260, instance at 0x23F5870). The
//               character physics, animation and camera components listen for
//               that event, which is why writing the transform matrix alone
//               (v1-v3) always snapped the player back to the landing.
//
// Door / apartment coordinates come from the game data itself (GameSD4.big,
// scene layers NP_SafeHouse and NP_SafeHouseHall), not from estimates.
//
// Streaming: the landing and the apartment are the world sections
// NP_SafeHouseHall (#247) and NP_SafeHouse (#254). Each lists the other as
// visible, so the engine streams both in (~0.4 s) as soon as the player stands
// in either one - nothing has to be forced. The streamer is frozen while a
// full-screen UI dialog is open (e.g. the RANK UP screen shown right after
// loading): teleports done then leave the player in an unloaded section.
//
// Debug helpers:
//   F7 = teleport into the apartment     F8 = teleport to the landing
//   F9 = log position + ground probes
//   beta\safehouse_cmd.txt : one command per line, consumed on read
//        tp X Y Z      teleport (snaps to ground when there is ground)
//        tpraw X Y Z   teleport without ground snap
//        probe X Y Z   log the ground height under a point
//        pos           log the current position
//        secs [all]    streaming viewer position + loaded interiors (all: + cells)
//        qload N LOD   queue a section load by index (LOD 1 = low, 2 = full)
//        pad BTN [ms]  press a pad button (A B X Y UP DOWN LEFT RIGHT START BACK
//                      LB RB LS RS) - lets a script confirm pad-only dialogs

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <unknwn.h>
#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#pragma comment(lib, "user32.lib")

//--------------------------------------------------------------------------
// Logging (safehouse_hook.log next to the DLL)
//--------------------------------------------------------------------------
static char g_dllDir[MAX_PATH] = { 0 };

static void ResolveDllDir()
{
    if (g_dllDir[0]) return;
    HMODULE hMod = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        (LPCSTR)&ResolveDllDir, &hMod);
    GetModuleFileNameA(hMod, g_dllDir, MAX_PATH);
    char* lastSlash = strrchr(g_dllDir, '\\');
    if (lastSlash) *(lastSlash + 1) = '\0';
}

static void Log(const char* fmt, ...)
{
    ResolveDllDir();
    char path[MAX_PATH];
    strcpy_s(path, g_dllDir);
    strcat_s(path, "safehouse_hook.log");

    FILE* fp = NULL;
    fopen_s(&fp, path, "a");
    if (!fp) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    fprintf(fp, "[%02d:%02d:%02d.%03d] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list args;
    va_start(args, fmt);
    vfprintf(fp, fmt, args);
    va_end(args);
    fprintf(fp, "\n");
    fclose(fp);
}

//--------------------------------------------------------------------------
// dinput8 proxy export
//--------------------------------------------------------------------------
typedef HRESULT(WINAPI* PFN_DirectInput8Create)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
static PFN_DirectInput8Create g_oDirectInput8Create = NULL;

extern "C" __declspec(dllexport) HRESULT WINAPI DirectInput8Create(
    HINSTANCE hinst, DWORD dwVersion, REFIID riidltf, LPVOID* ppvOut, LPUNKNOWN punkOuter)
{
    if (!g_oDirectInput8Create)
    {
        char sysPath[MAX_PATH];
        GetSystemDirectoryA(sysPath, MAX_PATH);
        strcat_s(sysPath, "\\dinput8.dll");
        HMODULE hOrig = LoadLibraryA(sysPath);
        if (hOrig)
            g_oDirectInput8Create = (PFN_DirectInput8Create)GetProcAddress(hOrig, "DirectInput8Create");
        if (!g_oDirectInput8Create)
            Log("[dinput8] ERROR: could not load the system dinput8.dll (%s)", sysPath);
    }
    return g_oDirectInput8Create ? g_oDirectInput8Create(hinst, dwVersion, riidltf, ppvOut, punkOuter) : E_FAIL;
}

//--------------------------------------------------------------------------
// XInput (optional, for the pad button)
//--------------------------------------------------------------------------
struct XINPUT_GAMEPAD_ { WORD wButtons; BYTE bLT, bRT; SHORT lx, ly, rx, ry; };
struct XINPUT_STATE_ { DWORD dwPacketNumber; XINPUT_GAMEPAD_ Gamepad; };
typedef DWORD(WINAPI* PFN_XInputGetState)(DWORD, XINPUT_STATE_*);
static PFN_XInputGetState g_pfnXInputGetState = NULL;
static bool g_xinputTried = false;
#define PAD_Y 0x8000

static bool PadYDown()
{
    if (!g_xinputTried)
    {
        g_xinputTried = true;
        // The game already imports XINPUT9_1_0, so this only bumps a refcount.
        HMODULE h = LoadLibraryA("XINPUT9_1_0.dll");
        if (h) g_pfnXInputGetState = (PFN_XInputGetState)GetProcAddress(h, "XInputGetState");
    }
    if (!g_pfnXInputGetState) return false;
    XINPUT_STATE_ xs;
    memset(&xs, 0, sizeof(xs));
    return g_pfnXInputGetState(0, &xs) == 0 && (xs.Gamepad.wButtons & PAD_Y) != 0;
}

//--------------------------------------------------------------------------
// Engine bindings (TriadWars.exe 1.6.0.0, image base 0x140000000)
//--------------------------------------------------------------------------
static uintptr_t g_base = 0;

//--------------------------------------------------------------------------
// Pad injection (debug): the game's own XInputGetState import is redirected
// so that the "pad" command can press buttons, e.g. to confirm pad-only menus.
//--------------------------------------------------------------------------
static PFN_XInputGetState g_gameXInputGetState = NULL;
static volatile WORD  g_injectButtons = 0;
static volatile DWORD g_injectUntil = 0;
static DWORD g_injectPacket = 0;

static DWORD WINAPI HookedXInputGetState(DWORD idx, XINPUT_STATE_* st)
{
    DWORD r = g_gameXInputGetState ? g_gameXInputGetState(idx, st) : ERROR_DEVICE_NOT_CONNECTED;
    if (idx == 0 && st && g_injectButtons && (int)(g_injectUntil - GetTickCount()) > 0)
    {
        if (r != 0) { memset(st, 0, sizeof(*st)); r = 0; }
        st->Gamepad.wButtons |= g_injectButtons;
        st->dwPacketNumber += ++g_injectPacket;
    }
    return r;
}

static bool PatchImport(const char* dll, const char* func, void* replacement, void** original)
{
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)g_base;
    IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)(g_base + dos->e_lfanew);
    IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return false;
    for (IMAGE_IMPORT_DESCRIPTOR* d = (IMAGE_IMPORT_DESCRIPTOR*)(g_base + dir.VirtualAddress); d->Name; ++d)
    {
        if (_stricmp((const char*)(g_base + d->Name), dll) != 0 || !d->OriginalFirstThunk) continue;
        IMAGE_THUNK_DATA* names = (IMAGE_THUNK_DATA*)(g_base + d->OriginalFirstThunk);
        IMAGE_THUNK_DATA* iat = (IMAGE_THUNK_DATA*)(g_base + d->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++iat)
        {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            IMAGE_IMPORT_BY_NAME* ibn = (IMAGE_IMPORT_BY_NAME*)(g_base + names->u1.AddressOfData);
            if (strcmp((const char*)ibn->Name, func) != 0) continue;
            DWORD old = 0;
            if (!VirtualProtect(&iat->u1.Function, sizeof(void*), PAGE_READWRITE, &old)) return false;
            *original = (void*)iat->u1.Function;
            iat->u1.Function = (ULONGLONG)replacement;
            VirtualProtect(&iat->u1.Function, sizeof(void*), old, &old);
            return true;
        }
    }
    return false;
}

static WORD PadButtonFromName(const char* n)
{
    static const struct { const char* name; WORD bit; } map[] = {
        { "A", 0x1000 }, { "B", 0x2000 }, { "X", 0x4000 }, { "Y", 0x8000 },
        { "UP", 0x0001 }, { "DOWN", 0x0002 }, { "LEFT", 0x0004 }, { "RIGHT", 0x0008 },
        { "START", 0x0010 }, { "BACK", 0x0020 }, { "LS", 0x0040 }, { "RS", 0x0080 },
        { "LB", 0x0100 }, { "RB", 0x0200 },
    };
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); ++i)
        if (_stricmp(n, map[i].name) == 0) return map[i].bit;
    return 0;
}

static const uintptr_t RVA_FRAME            = 0x7A0570;   // per-frame fn, main thread
static const uintptr_t RVA_LOCAL_PLAYER     = 0x23F25F8;  // SimObjectCharacter*
static const uintptr_t RVA_PLACE_ON_GROUND  = 0x3B3390;
static const uintptr_t RVA_QMALLOC          = 0x1BF580;
static const uintptr_t RVA_TELEPORT_EVT_CTOR= 0x445290;
static const uintptr_t RVA_DISPATCH_EVENT   = 0x1F0260;
static const uintptr_t RVA_EVENT_DISPATCHER = 0x23F5870;
static const uintptr_t RVA_TELEPORT_EVT_DESC= 0x229F128;

// World streaming (UFG::SectionChooser / UFG::SectionLayout)
static const uintptr_t RVA_QUEUE_SECTION_LOAD = 0x2415C0;  // bool QueueSectionLoad(u32 sectionIndex, int lod)
static const uintptr_t RVA_SECTION_STATES     = 0x24A4138; // per-section streaming state array (stride 0xB8)
static const uintptr_t RVA_SECTION_LAYOUT     = 0x24A41A8; // UFG::SectionLayout*
static const uintptr_t RVA_STREAM_POV         = 0x24A4178; // viewer used by the chooser, position at +0x0C
static const size_t    SECTION_STATE_STRIDE   = 0xB8;
static const size_t    SECTION_ENTRY_STRIDE   = 0x30;      // UFG::Section: uid, flags(+4), vis(+6), name(+0x10)

static const size_t OFF_SIMOBJ_NAME_UID   = 0x40;
static const size_t OFF_SIMOBJ_TRANSFORM  = 0x58;
static const size_t OFF_XFORM_WORLD       = 0x80;

typedef bool  (__fastcall* FnPlaceOnGround)(float* out, const float* pos, float heightAboveGround, float castDistance);
typedef void* (__fastcall* FnQMalloc)(size_t size, const char* name, uint64_t flags);
typedef void* (__fastcall* FnTeleportEventCtor)(void* mem, const float* matrix, uint32_t simObjUID, uint32_t flags, void* desc, bool b);
typedef void  (__fastcall* FnDispatchEvent)(void* dispatcher, void* evt);

// Expected first bytes of each function, so that we never call into (or patch)
// a different build of the game.
struct Sig { uintptr_t rva; unsigned char bytes[12]; size_t len; };
static const Sig g_sigs[] = {
    { RVA_FRAME,             { 0x40,0x53,0x55,0x56,0x57,0x41,0x56,0x48,0x83,0xEC,0x50,0x48 }, 12 },
    { RVA_PLACE_ON_GROUND,   { 0x40,0x53,0x48,0x81,0xEC,0x30,0x01,0x00,0x00,0x0F,0x57,0xC0 }, 12 },
    { RVA_QMALLOC,           { 0x48,0x89,0x5C,0x24,0x08,0x48,0x89,0x74,0x24,0x10,0x57,0x48 }, 12 },
    { RVA_TELEPORT_EVT_CTOR, { 0x48,0x89,0x4C,0x24,0x08,0x48,0x83,0xEC,0x18,0x48,0xC7,0x04 }, 12 },
    { RVA_DISPATCH_EVENT,    { 0x41,0x54,0x41,0x56,0x41,0x57,0x48,0x83,0xEC,0x20,0x33,0xC0 }, 12 },
    { RVA_QUEUE_SECTION_LOAD,{ 0x48,0x8B,0xC4,0x57,0x41,0x54,0x41,0x56,0x48,0x81,0xEC,0xC0 }, 12 },
};

static bool VerifyBuild()
{
    for (size_t i = 0; i < sizeof(g_sigs) / sizeof(g_sigs[0]); ++i)
    {
        if (memcmp((void*)(g_base + g_sigs[i].rva), g_sigs[i].bytes, g_sigs[i].len) != 0)
        {
            Log("[init] ERROR: unexpected code at RVA 0x%IX - not TriadWars.exe 1.6.0.0, hook disabled.", g_sigs[i].rva);
            return false;
        }
    }
    return true;
}

//--------------------------------------------------------------------------
// Player access (main thread only)
//--------------------------------------------------------------------------
static void* GetPlayer()
{
    void* p = *(void**)(g_base + RVA_LOCAL_PLAYER);
    return ((uintptr_t)p > 0x10000) ? p : NULL;
}

static float* GetWorldMatrix(void* pSimObj)
{
    void* xform = *(void**)((uintptr_t)pSimObj + OFF_SIMOBJ_TRANSFORM);
    if ((uintptr_t)xform < 0x10000) return NULL;
    return (float*)((uintptr_t)xform + OFF_XFORM_WORLD);
}

// Ground height under (x, y) near z. Returns false when there is no collision
// there (e.g. the map section is not streamed in).
static bool ProbeGround(float x, float y, float z, float* outZ)
{
    float in[4] = { x, y, z, 1.0f };
    float out[4] = { 0, 0, 0, 0 };
    bool hit = false;
    __try
    {
        hit = ((FnPlaceOnGround)(g_base + RVA_PLACE_ON_GROUND))(out, in, 0.05f, 0.0f);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        Log("[probe] exception 0x%08X in PlaceOnGround", GetExceptionCode());
        return false;
    }
    if (hit && outZ) *outZ = out[2];
    return hit;
}

// Native teleport: same event the game's own TSActor::TeleportToTransform sends.
static bool TeleportPlayer(float x, float y, float z, bool snapToGround, const char* why)
{
    void* pSimObj = GetPlayer();
    float* world = pSimObj ? GetWorldMatrix(pSimObj) : NULL;
    if (!world)
    {
        Log("[teleport] %s: no local player yet.", why);
        return false;
    }

    __try
    {
        float m[16];
        memcpy(m, world, sizeof(m));            // keep the current facing
        float fromX = m[12], fromY = m[13], fromZ = m[14];

        float groundZ = z;
        bool hasGround = ProbeGround(x, y, z, &groundZ);
        if (snapToGround && hasGround) z = groundZ;

        m[12] = x; m[13] = y; m[14] = z; m[15] = 1.0f;

        uint32_t uid = *(uint32_t*)((uintptr_t)pSimObj + OFF_SIMOBJ_NAME_UID);
        void* desc = *(void**)(g_base + RVA_TELEPORT_EVT_DESC);

        void* evt = ((FnQMalloc)(g_base + RVA_QMALLOC))(0x90, "TeleportEvent", 0);
        if (!evt)
        {
            Log("[teleport] %s: event allocation failed.", why);
            return false;
        }
        ((FnTeleportEventCtor)(g_base + RVA_TELEPORT_EVT_CTOR))(evt, m, uid, 0, desc, false);
        ((FnDispatchEvent)(g_base + RVA_DISPATCH_EVENT))((void*)(g_base + RVA_EVENT_DISPATCHER), evt);

        Log("[teleport] %s: (%.2f, %.2f, %.2f) -> (%.2f, %.2f, %.2f) uid=0x%08X ground=%s",
            why, fromX, fromY, fromZ, x, y, z, uid, hasGround ? "yes" : "NO (section not loaded?)");
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        Log("[teleport] %s: exception 0x%08X", why, GetExceptionCode());
        return false;
    }
}

//--------------------------------------------------------------------------
// World streaming diagnostics (main thread only)
//--------------------------------------------------------------------------
static uint32_t SectionCount()
{
    uint8_t* layout = *(uint8_t**)(g_base + RVA_SECTION_LAYOUT);
    return ((uintptr_t)layout > 0x10000) ? *(uint32_t*)(layout + 0x58) : 0;
}

static uint8_t* SectionEntry(uint32_t idx)
{
    uint8_t* layout = *(uint8_t**)(g_base + RVA_SECTION_LAYOUT);
    if ((uintptr_t)layout < 0x10000 || idx >= *(uint32_t*)(layout + 0x58)) return NULL;
    int64_t off = *(int64_t*)(layout + 0x60);
    if (!off) return NULL;
    return layout + 0x60 + off + (size_t)idx * SECTION_ENTRY_STRIDE;
}

static uint8_t* SectionState(uint32_t idx)
{
    uint8_t* states = *(uint8_t**)(g_base + RVA_SECTION_STATES);
    if ((uintptr_t)states < 0x10000 || idx >= SectionCount()) return NULL;
    return states + (size_t)idx * SECTION_STATE_STRIDE;
}

static int FindSection(const char* name)
{
    uint32_t n = SectionCount();
    for (uint32_t i = 0; i < n; ++i)
    {
        uint8_t* e = SectionEntry(i);
        if (e && _stricmp((const char*)e + 0x10, name) == 0) return (int)i;
    }
    return -1;
}

static void LogSection(uint32_t idx, const char* tag)
{
    uint8_t* e = SectionEntry(idx);
    uint8_t* s = SectionState(idx);
    if (!e || !s) { Log("[sec] %s #%u: not available", tag, idx); return; }
    Log("[sec] %s #%u %-20s flags=%04X  LOD state=%u/%u  STD state=%u/%u",
        tag, idx, (const char*)e + 0x10, *(uint16_t*)(e + 4), s[0], s[2], s[1], s[3]);
}

static void LogStreamPov()
{
    uint8_t* pov = *(uint8_t**)(g_base + RVA_STREAM_POV);
    if ((uintptr_t)pov < 0x10000) { Log("[sec] no streaming POV"); return; }
    float* p = (float*)(pov + 0x0C);
    Log("[sec] streaming POV at (%.2f, %.2f, %.2f), %u sections", p[0], p[1], p[2], SectionCount());
}

// Sections whose streaming state we follow frame by frame.
static const char* g_watchNames[] = { "NP_SafeHouseHall", "NP_SafeHouse" };
static int     g_watchIdx[2] = { -2, -2 };
static uint8_t g_watchLast[2][4];

static void WatchSections()
{
    for (int i = 0; i < 2; ++i)
    {
        if (g_watchIdx[i] == -2)
        {
            if (!SectionCount()) return;
            g_watchIdx[i] = FindSection(g_watchNames[i]);
            memset(g_watchLast[i], 0xFF, 4);
            Log("[sec] watching %s = section #%d", g_watchNames[i], g_watchIdx[i]);
        }
        if (g_watchIdx[i] < 0) continue;
        uint8_t* s = SectionState((uint32_t)g_watchIdx[i]);
        if (s && memcmp(s, g_watchLast[i], 4) != 0)
        {
            memcpy(g_watchLast[i], s, 4);
            LogSection((uint32_t)g_watchIdx[i], "change");
        }
    }
}

//--------------------------------------------------------------------------
// North Point safehouse door
//--------------------------------------------------------------------------
// From GameSD4.big: door object of NP_SafeHouseHall at (880.84, -101.94); the
// apartment (section NP_SafeHouse) spans X 870..880, Y -103..-86 at Z 26.27.
// The door wall is at X ~ 880, the landing is on the +X side.
static const float DOOR_Y        = -101.90f;
static const float DOOR_Z        = 26.27f;
static const float DOOR_PLANE_X  = 880.10f;   // x < plane => inside the apartment
static const float OUT_X         = 881.30f;   // standing spot on the landing
static const float IN_X          = 878.90f;   // standing spot inside
static const float TRIGGER_R     = 1.60f;     // metres around each standing spot
static const float TRIGGER_DZ    = 1.50f;

// Bounds of the apartment, used only to tell "inside" from "somewhere else".
static bool InApartment(float x, float y, float z)
{
    return x > 869.0f && x < DOOR_PLANE_X && y > -104.5f && y < -85.0f && fabsf(z - DOOR_Z) < 3.0f;
}

static DWORD g_lastTeleportTick = 0;
static bool  g_actionWasDown = true;     // require a fresh press
static int   g_zone = 0;                 // 0 none, 1 landing, 2 inside door
static int   g_followUps = 0;            // position reports still owed after a teleport
static DWORD g_nextFollowUp = 0;

static void AfterTeleport()
{
    g_lastTeleportTick = GetTickCount();
    g_followUps = 6;
    g_nextFollowUp = g_lastTeleportTick + 250;
}

static void DoorLogic(float px, float py, float pz, DWORD now)
{
    bool actionDown = (GetAsyncKeyState('E') & 0x8000) != 0 || PadYDown();
    bool pressed = actionDown && !g_actionWasDown;
    g_actionWasDown = actionDown;

    int zone = 0;
    if (fabsf(pz - DOOR_Z) <= TRIGGER_DZ)
    {
        float dy = py - DOOR_Y;
        if (px >= DOOR_PLANE_X)
        {
            float dx = px - OUT_X;
            if (dx * dx + dy * dy <= TRIGGER_R * TRIGGER_R) zone = 1;
        }
        else
        {
            float dx = px - IN_X;
            if (dx * dx + dy * dy <= TRIGGER_R * TRIGGER_R) zone = 2;
        }
    }

    if (zone != g_zone)
    {
        g_zone = zone;
        if (zone == 1) { Log("[door] On the landing by the safehouse door - press E / pad Y to enter."); MessageBeep(MB_OK); }
        if (zone == 2) { Log("[door] Inside by the safehouse door - press E / pad Y to leave."); MessageBeep(MB_OK); }
    }

    if (!pressed || zone == 0 || now - g_lastTeleportTick < 1500) return;

    if (zone == 1)
    {
        if (TeleportPlayer(IN_X, DOOR_Y, DOOR_Z, true, "enter NP safehouse")) AfterTeleport();
    }
    else
    {
        if (TeleportPlayer(OUT_X, DOOR_Y, DOOR_Z, true, "leave NP safehouse")) AfterTeleport();
    }
}

//--------------------------------------------------------------------------
// Debug command file
//--------------------------------------------------------------------------
static void RunCommandFile()
{
    char path[MAX_PATH];
    strcpy_s(path, g_dllDir);
    strcat_s(path, "safehouse_cmd.txt");
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) return;

    char buf[2048];
    size_t n = 0;
    FILE* fp = NULL;
    fopen_s(&fp, path, "r");
    if (!fp) return;
    n = fread(buf, 1, sizeof(buf) - 1, fp);
    fclose(fp);
    DeleteFileA(path);
    buf[n] = '\0';

    char* ctx = NULL;
    for (char* line = strtok_s(buf, "\r\n", &ctx); line; line = strtok_s(NULL, "\r\n", &ctx))
    {
        float x = 0, y = 0, z = 0;
        if (sscanf_s(line, "tpraw %f %f %f", &x, &y, &z) == 3)
        {
            if (TeleportPlayer(x, y, z, false, "cmd tpraw")) AfterTeleport();
        }
        else if (sscanf_s(line, "tp %f %f %f", &x, &y, &z) == 3)
        {
            if (TeleportPlayer(x, y, z, true, "cmd tp")) AfterTeleport();
        }
        else if (sscanf_s(line, "probe %f %f %f", &x, &y, &z) == 3)
        {
            float gz = 0;
            if (ProbeGround(x, y, z, &gz)) Log("[cmd] probe (%.2f, %.2f, %.2f): ground at z=%.2f", x, y, z, gz);
            else                           Log("[cmd] probe (%.2f, %.2f, %.2f): NO ground", x, y, z);
        }
        else if (strncmp(line, "pad ", 4) == 0)
        {
            // pad <button> [ms] : hold a pad button (A B X Y UP DOWN LEFT RIGHT START BACK LB RB LS RS)
            char btn[16] = { 0 };
            int ms = 150;
            sscanf_s(line + 4, "%15s %d", btn, (unsigned)sizeof(btn), &ms);
            WORD bit = PadButtonFromName(btn);
            if (!bit || !g_gameXInputGetState) Log("[cmd] pad: unknown button '%s' or XInput not hooked", btn);
            else
            {
                g_injectButtons = bit;
                g_injectUntil = GetTickCount() + (DWORD)ms;
                Log("[cmd] pad %s for %d ms", btn, ms);
            }
        }
        else if (strncmp(line, "secs", 4) == 0)
        {
            // every section that is not fully unloaded, plus the interiors
            // "secs" = streaming POV + interiors that are (being) loaded; "secs all" adds the cells
            bool all = strstr(line, "all") != NULL;
            LogStreamPov();
            uint32_t n = SectionCount(), cellsStd = 0, cellsLod = 0;
            for (uint32_t i = 0; i < n; ++i)
            {
                uint8_t* e = SectionEntry(i);
                uint8_t* s = SectionState(i);
                if (!e || !s) continue;
                bool interior = strncmp((const char*)e + 0x10, "Cell_", 5) != 0;
                if (!interior) { if (s[1]) ++cellsStd; if (s[0]) ++cellsLod; }
                if ((s[0] || s[1]) && (interior || all)) LogSection(i, interior ? "zone" : "cell");
            }
            Log("[sec] cells loaded: %u STD, %u LOD", cellsStd, cellsLod);
        }
        else if (sscanf_s(line, "qload %f %f", &x, &y) == 2)
        {
            // force a section load: qload <sectionIndex> <lod: 1=LOD 2=STD>
            typedef bool (__fastcall* FnQueueSectionLoad)(uint32_t, int);
            bool r = false;
            __try { r = ((FnQueueSectionLoad)(g_base + RVA_QUEUE_SECTION_LOAD))((uint32_t)x, (int)y); }
            __except (EXCEPTION_EXECUTE_HANDLER) { Log("[cmd] qload: exception 0x%08X", GetExceptionCode()); }
            Log("[cmd] qload %u lod %d -> %d", (uint32_t)x, (int)y, (int)r);
            LogSection((uint32_t)x, "after qload");
        }
        else if (strncmp(line, "pos", 3) == 0)
        {
            void* p = GetPlayer();
            float* w = p ? GetWorldMatrix(p) : NULL;
            if (w) Log("[cmd] pos (%.2f, %.2f, %.2f)%s", w[12], w[13], w[14], InApartment(w[12], w[13], w[14]) ? " [in apartment]" : "");
            else   Log("[cmd] pos: no local player");
        }
        else
        {
            Log("[cmd] unknown command: %s", line);
        }
    }
}

//--------------------------------------------------------------------------
// Per-frame tick (main thread)
//--------------------------------------------------------------------------
static DWORD g_mainThreadId = 0;
static DWORD g_lastCmdPoll = 0;
static DWORD g_lastHotkey = 0;
static DWORD g_lastTrack = 0;
static float g_trackX = 0, g_trackY = 0;

static void FrameTickImpl()
{
    DWORD now = GetTickCount();

    if (!g_mainThreadId)
    {
        g_mainThreadId = GetCurrentThreadId();
        Log("[frame] Hook running on the main thread (tid %u).", g_mainThreadId);
        // Done here, not in DllMain: by now the loader has resolved the game's imports.
        bool padHook = PatchImport("XINPUT9_1_0.dll", "XInputGetState", (void*)&HookedXInputGetState, (void**)&g_gameXInputGetState);
        Log("[frame] XInputGetState import %s.", padHook ? "redirected (pad command available)" : "not found");
    }

    if (now - g_lastCmdPoll >= 200)
    {
        g_lastCmdPoll = now;
        RunCommandFile();
    }

    void* pSimObj = GetPlayer();
    float* w = pSimObj ? GetWorldMatrix(pSimObj) : NULL;
    if (!w) return;

    float px = w[12], py = w[13], pz = w[14];

    WatchSections();

    // Reports after a teleport: shows at a glance whether the player stayed put,
    // got pushed back or is falling through an unloaded interior.
    if (g_followUps > 0 && now >= g_nextFollowUp)
    {
        --g_followUps;
        g_nextFollowUp = now + 500;
        Log("[teleport]   +%4u ms: player at (%.2f, %.2f, %.2f)%s", now - g_lastTeleportTick, px, py, pz,
            InApartment(px, py, pz) ? " [in apartment]" : "");
    }

    // Sparse position tracker (every 5 s while moving).
    if (now - g_lastTrack > 5000)
    {
        float dx = px - g_trackX, dy = py - g_trackY;
        if (dx * dx + dy * dy > 4.0f)
        {
            g_lastTrack = now; g_trackX = px; g_trackY = py;
            Log("[pos] (%.2f, %.2f, %.2f)%s", px, py, pz, InApartment(px, py, pz) ? " [in apartment]" : "");
        }
    }

    if (now - g_lastHotkey > 1000)
    {
        if (GetAsyncKeyState(VK_F7) & 0x8000)
        {
            g_lastHotkey = now;
            if (TeleportPlayer(IN_X, DOOR_Y, DOOR_Z, true, "F7 into apartment")) AfterTeleport();
        }
        else if (GetAsyncKeyState(VK_F8) & 0x8000)
        {
            g_lastHotkey = now;
            if (TeleportPlayer(OUT_X, DOOR_Y, DOOR_Z, true, "F8 to landing")) AfterTeleport();
        }
        else if (GetAsyncKeyState(VK_F9) & 0x8000)
        {
            g_lastHotkey = now;
            float gHere = 0, gIn = 0, gOut = 0;
            bool bHere = ProbeGround(px, py, pz, &gHere);
            bool bIn = ProbeGround(IN_X, DOOR_Y, DOOR_Z, &gIn);
            bool bOut = ProbeGround(OUT_X, DOOR_Y, DOOR_Z, &gOut);
            Log("[F9] player (%.2f, %.2f, %.2f)%s | ground here: %s %.2f | apartment floor: %s %.2f | landing floor: %s %.2f",
                px, py, pz, InApartment(px, py, pz) ? " [in apartment]" : "",
                bHere ? "yes" : "NO", gHere, bIn ? "yes" : "NO", gIn, bOut ? "yes" : "NO", gOut);
            MessageBeep(MB_ICONINFORMATION);
        }
    }

    DoorLogic(px, py, pz, now);
}

static void __cdecl FrameTick()
{
    __try
    {
        FrameTickImpl();
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        static DWORD lastReport = 0;
        DWORD now = GetTickCount();
        if (now - lastReport > 5000)
        {
            lastReport = now;
            Log("[frame] exception 0x%08X swallowed in FrameTick", GetExceptionCode());
        }
    }
}

//--------------------------------------------------------------------------
// Detour of the per-frame function
//--------------------------------------------------------------------------
// The first 20 bytes of the target are position independent:
//   40 53            push rbx
//   55 56 57         push rbp / rsi / rdi
//   41 56            push r14
//   48 83 EC 50      sub  rsp, 0x50
//   48 C7 44 24 20 FE FF FF FF   mov qword [rsp+0x20], -2
static const size_t STOLEN = 20;

static bool InstallFrameHook()
{
    unsigned char* target = (unsigned char*)(g_base + RVA_FRAME);

    unsigned char* stub = (unsigned char*)VirtualAlloc(NULL, 256, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!stub) return false;

    size_t n = 0;
    #define EMIT(...) { const unsigned char b[] = { __VA_ARGS__ }; memcpy(stub + n, b, sizeof(b)); n += sizeof(b); }
    #define EMIT64(v) { uint64_t q = (uint64_t)(v); memcpy(stub + n, &q, 8); n += 8; }

    // Preserve every argument register: the target takes its delta in xmm0.
    EMIT(0x51, 0x52, 0x41, 0x50, 0x41, 0x51);              // push rcx, rdx, r8, r9
    EMIT(0x48, 0x83, 0xEC, 0x68);                          // sub  rsp, 0x68   (stack now 16-aligned)
    EMIT(0xF3, 0x0F, 0x7F, 0x44, 0x24, 0x20);              // movdqu [rsp+0x20], xmm0
    EMIT(0xF3, 0x0F, 0x7F, 0x4C, 0x24, 0x30);              // movdqu [rsp+0x30], xmm1
    EMIT(0xF3, 0x0F, 0x7F, 0x54, 0x24, 0x40);              // movdqu [rsp+0x40], xmm2
    EMIT(0xF3, 0x0F, 0x7F, 0x5C, 0x24, 0x50);              // movdqu [rsp+0x50], xmm3
    EMIT(0x48, 0xB8); EMIT64(&FrameTick);                  // mov  rax, FrameTick
    EMIT(0xFF, 0xD0);                                      // call rax
    EMIT(0xF3, 0x0F, 0x6F, 0x44, 0x24, 0x20);              // movdqu xmm0, [rsp+0x20]
    EMIT(0xF3, 0x0F, 0x6F, 0x4C, 0x24, 0x30);              // movdqu xmm1, [rsp+0x30]
    EMIT(0xF3, 0x0F, 0x6F, 0x54, 0x24, 0x40);              // movdqu xmm2, [rsp+0x40]
    EMIT(0xF3, 0x0F, 0x6F, 0x5C, 0x24, 0x50);              // movdqu xmm3, [rsp+0x50]
    EMIT(0x48, 0x83, 0xC4, 0x68);                          // add  rsp, 0x68
    EMIT(0x41, 0x59, 0x41, 0x58, 0x5A, 0x59);              // pop  r9, r8, rdx, rcx
    memcpy(stub + n, target, STOLEN); n += STOLEN;         // original prologue
    EMIT(0xFF, 0x25, 0x00, 0x00, 0x00, 0x00);              // jmp  [rip+0]
    EMIT64(target + STOLEN);
    #undef EMIT
    #undef EMIT64

    unsigned char patch[STOLEN];
    memset(patch, 0x90, sizeof(patch));
    patch[0] = 0xFF; patch[1] = 0x25; patch[2] = patch[3] = patch[4] = patch[5] = 0x00;   // jmp [rip+0]
    uint64_t stubAddr = (uint64_t)stub;
    memcpy(patch + 6, &stubAddr, 8);

    DWORD oldProt = 0;
    if (!VirtualProtect(target, STOLEN, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
    memcpy(target, patch, STOLEN);
    VirtualProtect(target, STOLEN, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, STOLEN);
    return true;
}

//--------------------------------------------------------------------------
// Entry point
//--------------------------------------------------------------------------
static void Init()
{
    ResolveDllDir();
    Log("=================================================");
    Log("[SafehouseHook v4.1] loaded");

    g_base = (uintptr_t)GetModuleHandleA(NULL);
    if (!g_base) { Log("[init] ERROR: no module base."); return; }

    char exe[MAX_PATH] = { 0 };
    GetModuleFileNameA(NULL, exe, MAX_PATH);
    const char* name = strrchr(exe, '\\');
    name = name ? name + 1 : exe;
    if (_stricmp(name, "TriadWars.exe") != 0)
    {
        Log("[init] Host is %s, not TriadWars.exe - proxy only.", name);
        return;
    }

    if (!VerifyBuild()) return;

    if (InstallFrameHook()) Log("[init] Frame hook installed at TriadWars.exe+0x%IX (base 0x%p).", RVA_FRAME, (void*)g_base);
    else                    Log("[init] ERROR: could not install the frame hook.");
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD dwReason, LPVOID lpReserved)
{
    if (dwReason == DLL_PROCESS_ATTACH)
    {
        DisableThreadLibraryCalls(hModule);
        // Runs before the game's main thread starts its loop; only kernel32
        // calls are made here, so doing it under the loader lock is safe.
        Init();
    }
    return TRUE;
}
