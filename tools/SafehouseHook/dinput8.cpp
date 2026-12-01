// SafehouseHook v4.6 - dinput8.dll proxy for Triad Wars 1.6.0.0 (CL 541920, x64)
//
// Opens the doors of the Sleeping Dogs interiors that ship in Triad Wars (North
// Point safehouse, dojo, Golden Koi kitchen, Club Bam Bam) and, with the ported
// districts mounted, of the Central and Kennedy Town safehouses: press [E] (or
// pad Y/Triangle) at a door to step through it, in either direction. See g_portals.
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
//   * 0x2377D0  BIG index Mount(bixPath). On the first frame - after the boot
//               archives, before the world region loads - the hook mounts
//               beta\TWDistricts.bix if it exists (Sleeping Dogs' districts,
//               built by tools/WorldTools/build_districts.py). Files it shares
//               with the original archives (Region.perm.bin, StateBlocks)
//               override them. Without the file nothing changes.
//
// Input: E is read only while the game window has the focus (v4.3; before,
// typing an "e" in another window opened the door).
//
// Crash reporter (v4.3): a vectored exception handler logs "[crash]" lines with
// the real frame chain (RtlVirtualUnwind) and the debug names of resources the
// registers point to - used to find which converted resource the engine rejects.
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
//        tp X Y Z [YAW]     teleport (snaps to ground when there is ground);
//                           YAW = facing in degrees (0 = +X, 90 = +Y)
//        tpraw X Y Z [YAW]  teleport without ground snap
//        goto NAME [in|out] stand at a door spot (safehouse dojo restaurant bambam
//                      central kennedy)
//        scan X0 Y0 X1 Y1 Z STEP  ground height grid (finds floors near Z)
//        probe X Y Z   log the ground height under a point
//        pos           log the current position
//        secs [all]    streaming viewer position + loaded interiors (all: + cells)
//        qload N LOD   queue a section load by index (LOD 1 = low, 2 = full)
//        pad BTN [ms]  press a pad button (A B X Y UP DOWN LEFT RIGHT START BACK
//                      LB RB LS RS) - lets a script confirm pad-only dialogs.
//                      The game checks for a pad only once at startup: without a
//                      real controller, create beta\safehouse_virtualpad (empty
//                      file) before launching so a virtual pad 0 is reported.
//        hint TEXT      show TEXT in the game's HUD hint box ("hint -" hides it)
//        stick X Y [ms] hold the virtual pad's left stick (-1..1, Y+ = forward):
//                      walks the player in scripted tests (synthetic keyboard
//                      input does not reach the game's movement)
//        sk CODE        compile and run SkookumScript CODE (v4.6); logs the result
//        skfile NAME    run beta\sk\NAME.sk (multi-line SkookumScript)
//        englog on|off  write every engine log message, not only Skookum ones

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <unknwn.h>
#include <math.h>
#include <float.h>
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
static volatile SHORT g_stickX = 0, g_stickY = 0;   // left stick, "stick" command
static volatile DWORD g_stickUntil = 0;
static DWORD g_injectPacket = 0;
static volatile LONG g_padPolls = 0, g_padPollsInjected = 0, g_capsPolls = 0;
// Set by the first "pad" command: from then on pad 0 reports as connected even
// when no controller is plugged in. Without it the game only reads
// XInputGetState for pads that XInputGetCapabilities says are present, and the
// injected buttons never arrive.
static volatile bool g_virtualPad = false;

struct XINPUT_CAPABILITIES_ { BYTE Type, SubType; WORD Flags; XINPUT_GAMEPAD_ Gamepad; WORD wLeftMotor, wRightMotor; };
typedef DWORD(WINAPI* PFN_XInputGetCapabilities)(DWORD, DWORD, XINPUT_CAPABILITIES_*);
static PFN_XInputGetCapabilities g_gameXInputGetCapabilities = NULL;

static DWORD WINAPI HookedXInputGetState(DWORD idx, XINPUT_STATE_* st)
{
    DWORD r = g_gameXInputGetState ? g_gameXInputGetState(idx, st) : ERROR_DEVICE_NOT_CONNECTED;
    if (idx != 0 || !st) return r;
    InterlockedIncrement(&g_padPolls);
    if (r != 0 && g_virtualPad) { memset(st, 0, sizeof(*st)); st->dwPacketNumber = g_injectPacket; r = 0; }
    if (g_injectButtons && (int)(g_injectUntil - GetTickCount()) > 0)
    {
        if (r != 0) { memset(st, 0, sizeof(*st)); r = 0; }
        st->Gamepad.wButtons |= g_injectButtons;
        st->dwPacketNumber += ++g_injectPacket;
        InterlockedIncrement(&g_padPollsInjected);
    }
    if ((int)(g_stickUntil - GetTickCount()) > 0)
    {
        if (r != 0) { memset(st, 0, sizeof(*st)); r = 0; }
        st->Gamepad.lx = g_stickX;
        st->Gamepad.ly = g_stickY;
        st->dwPacketNumber += ++g_injectPacket;
    }
    return r;
}

static DWORD WINAPI HookedXInputGetCapabilities(DWORD idx, DWORD flags, XINPUT_CAPABILITIES_* caps)
{
    DWORD r = g_gameXInputGetCapabilities ? g_gameXInputGetCapabilities(idx, flags, caps) : ERROR_DEVICE_NOT_CONNECTED;
    if (idx == 0) InterlockedIncrement(&g_capsPolls);
    if (r != 0 && idx == 0 && caps && g_virtualPad)
    {
        memset(caps, 0, sizeof(*caps));
        caps->Type = 1;       // XINPUT_DEVTYPE_GAMEPAD
        caps->SubType = 1;    // XINPUT_DEVSUBTYPE_GAMEPAD
        caps->Gamepad.wButtons = 0xF3FF;
        r = 0;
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
// HUD hint text (what SkookumScript HintText.show_hint_text / hide_hint_text do)
static const uintptr_t RVA_INFOFLASHER_CTOR   = 0x64F270;  // InfoFlasherBase(this, const char* text, float duration, bool, float)
static const uintptr_t RVA_HINTTEXT_VTABLE    = 0x1983768; // UFG::InfoFlasherHintText vftable
static const uintptr_t RVA_HUD_FLASHER_MGR    = 0x2605AA8; // InfoFlasher manager* (UFG::UIHUD...)
static const uintptr_t RVA_HUD_FLASHER_QUEUE  = 0x730BE0;  // Queue(mgr, qSymbol* queue, InfoFlasherBase*, qSymbol*)
static const uintptr_t RVA_HUD_FLASHER_CLEAR  = 0x700F20;  // Clear(mgr, qSymbol* queue)
static const uintptr_t RVA_SYM_HINT_QUEUE     = 0x25E0150; // qSymbol of the default hint queue
static const uintptr_t RVA_SYM_HINT_ARG       = 0x23F0958; // second qSymbol passed by show_hint_text
// BIG archive system
static const uintptr_t RVA_MOUNT_BIG_INDEX    = 0x2377D0;  // bool Mount(const char* bixPath, bool debugNames); mounts sub-archives too
static const uintptr_t RVA_FIND_BIG_INDEX     = 0x2368C0;  // BIGFileIndex* Find(const char* bixPath)
static const char*     EXTRA_ARCHIVE          = "TWDistricts.bix";  // tools/WorldTools/build_districts.py

// SkookumScript at run time (v4.6). Found from the engine's own users of them:
// the ActionTree track PerformScriptCommandTrack compiles its text with
// GetScript and runs it with RunExternalCodeBlock (TriadWars.exe+0x327155).
static const uintptr_t RVA_SK_GET_SCRIPT      = 0x5633E0;  // ScriptCache::Script* GetScript(code, className, fallbackClass, nodeName, u32* hash)
static const uintptr_t RVA_SK_RUN_CODE        = 0x593D60;  // SkookumMgr::RunExternalCodeBlock(SSCode*, SSClass*, SSInstance* scope, bool* finished, SSInstance** result, void*)
static const uintptr_t RVA_SK_GET_CLASS       = 0x12F0E0;  // SSBrain::get_class(const char*)
static const uintptr_t RVA_SK_WORLD_INSTANCE  = 0x23E1A08; // SSInstance* the engine runs world coroutines on (class at +0x18)
static const uintptr_t RVA_ENGINE_LOG         = 0x0DDBA0;  // printf-style log (channel, level, fmt, ...), compiled out to "mov [rsp+20h],r9; ret"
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
    { RVA_INFOFLASHER_CTOR,  { 0x48,0x89,0x4C,0x24,0x08,0x57,0x48,0x83,0xEC,0x40,0x48,0xC7 }, 12 },
    { RVA_HUD_FLASHER_QUEUE, { 0x40,0x57,0x41,0x56,0x41,0x57,0x48,0x83,0xEC,0x30,0x48,0xC7 }, 12 },
    { RVA_HUD_FLASHER_CLEAR, { 0x48,0x83,0xEC,0x38,0x48,0xC7,0x44,0x24,0x20,0xFE,0xFF,0xFF }, 12 },
    { RVA_MOUNT_BIG_INDEX,   { 0x88,0x54,0x24,0x10,0x55,0x56,0x57,0x48,0x81,0xEC,0xB0,0x00 }, 12 },
    { RVA_FIND_BIG_INDEX,    { 0x40,0x53,0x48,0x81,0xEC,0x80,0x00,0x00,0x00,0x48,0xC7,0x44 }, 12 },
    { RVA_SK_GET_SCRIPT,     { 0x48,0x8B,0xC4,0x55,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57 }, 12 },
    { RVA_SK_RUN_CODE,       { 0x48,0x8B,0xC4,0x56,0x57,0x41,0x56,0x48,0x83,0xEC,0x60,0x48 }, 12 },
    { RVA_SK_GET_CLASS,      { 0x48,0x83,0xEC,0x28,0x48,0x8B,0xD1,0x48,0x8D,0x4C,0x24,0x38 }, 12 },
    { RVA_ENGINE_LOG,        { 0x4C,0x89,0x4C,0x24,0x20,0xC3,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC }, 12 },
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
// yawDeg: facing after the teleport (NAN keeps the current facing).
static bool TeleportPlayer(float x, float y, float z, bool snapToGround, const char* why, float yawDeg = NAN)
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

        if (!_isnan(yawDeg))
        {
            // Upright rotation about Z. Row 0 is the character's forward axis.
            float a = yawDeg * 3.14159265f / 180.0f, c = cosf(a), s = sinf(a);
            float r[12] = { c, s, 0, 0,   -s, c, 0, 0,   0, 0, 1, 0 };
            memcpy(m, r, sizeof(r));
        }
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
            Log("[sec] watching %s = section #%d (of %u)", g_watchNames[i], g_watchIdx[i], SectionCount());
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
// Interior doors (portals)
//--------------------------------------------------------------------------
// North Point is the only district whose interiors ship in this build (world
// SectionLayout, 17 interior sections). Each interior's BSP volume also covers
// its doorstep, so the engine streams the section in as soon as the player
// stands at the "out" spot - but the door itself is closed geometry and no
// exterior cell lists the interior as visible, hence the teleport.
//
// Spots were measured in game with the "scan"/"probe" commands (v4.2):
//   NP_SafeHouse  : landing of NP_SafeHouseHall, door plane X 880.1 (from data)
//   NP_Dojo       : lower walkway west of the building (Z 14.5, reached by the
//                   street stairs) / entrance lobby with the mailboxes (Z 14.3);
//                   door in the wall at X ~ 891
//   NP_Restaurant : top of the metal stairs from the back alley (Z 20.0) /
//                   kitchen floor under the EXIT sign (899.7, -223.1)
//   NP_BamBamClub : dark metal back door on the upper street (Z 24.2) / VIP
//                   corridor with the glass doors to the dance floor (Z 24.1)
struct Portal
{
    const char* name;      // short name used by the "goto" command
    const char* label;     // shown in the log
    const char* title;     // shown in the on-screen hint (game language: Spanish)
    float ox, oy, oz;      // standing spot outside the door
    float ix, iy, iz;      // standing spot inside
    bool  districts;       // Sleeping Dogs district: only active with TWDistricts.bix mounted
    bool  fixedYaw;        // use yawIn/yawOut instead of facing along outside -> inside
    float yawIn, yawOut;   // degrees (0 = +X, 90 = +Y) after entering / leaving
};

static bool g_districts = false;   // set when beta\TWDistricts.bix is mounted

static const Portal g_portals[] = {
    { "safehouse",  "North Point safehouse", "el piso franco de North Point", 881.30f, -101.90f, 26.27f,   878.90f, -101.90f, 26.27f },
    { "dojo",       "North Point dojo",      "el dojo de North Point", 888.80f, -475.50f, 14.50f,   893.50f, -475.50f, 14.30f },
    { "restaurant", "Golden Koi kitchen",    "la cocina del Golden Koi", 898.40f, -222.80f, 20.00f,   901.20f, -223.00f, 20.00f },
    { "bambam",     "Club Bam Bam",          "el Club Bam Bam", 877.00f,   76.00f, 24.20f,   882.00f,   77.00f, 24.10f },
    // Ported from Sleeping Dogs (tools/WorldTools/build_districts.py all), measured in game (v4.4).
    // Central: sidewalk at the glass entrance of the apartment block <-> hallway behind door 1A
    // (the block's hall, stairs and mezzanine exist, but whether the glass doors let the player
    // through is untested). Kennedy Town: porch facing the garden gate <-> hall behind the
    // double wooden door. Aberdeen's houseboat has an open doorway and needs none.
    { "central",    "Central safehouse",     "el piso franco de Central", 228.94f,  937.08f, 16.12f,   234.00f,  911.80f, 19.60f, true, true, -45.0f, 90.0f },
    { "kennedy",    "Kennedy Town safehouse", "el piso franco de Kennedy Town",-700.30f,  795.30f, 38.24f,  -703.20f,  792.60f, 38.27f, true },
};
static const int   PORTAL_COUNT = (int)(sizeof(g_portals) / sizeof(g_portals[0]));
static const float TRIGGER_R    = 1.60f;     // metres around each standing spot
static const float TRIGGER_DZ   = 1.50f;

static int FindPortal(const char* name)
{
    for (int i = 0; i < PORTAL_COUNT; ++i)
        if (_stricmp(g_portals[i].name, name) == 0) return i;
    return -1;
}

// Facing (degrees) from one point towards another, in the horizontal plane.
static float YawTowards(float fx, float fy, float tx, float ty)
{
    return atan2f(ty - fy, tx - fx) * 180.0f / 3.14159265f;
}

// Step through portal p: inside=true goes in, false goes out. The player ends
// up facing away from the door, i.e. into the room or out to the street.
static bool UsePortal(int p, bool inside, const char* why)
{
    const Portal& d = g_portals[p];
    if (inside) return TeleportPlayer(d.ix, d.iy, d.iz, true, why, d.fixedYaw ? d.yawIn : YawTowards(d.ox, d.oy, d.ix, d.iy));
    else        return TeleportPlayer(d.ox, d.oy, d.oz, true, why, d.fixedYaw ? d.yawOut : YawTowards(d.ix, d.iy, d.ox, d.oy));
}

// Bounds of the safehouse apartment, used only to tag log lines.
static bool InApartment(float x, float y, float z)
{
    return x > 869.0f && x < 880.1f && y > -104.5f && y < -85.0f && fabsf(z - 26.27f) < 3.0f;
}

static DWORD g_lastTeleportTick = 0;
static bool  g_actionWasDown = true;     // require a fresh press
static int   g_zone = 0;                 // 0 none, else (portal index + 1) * (+1 outside / -1 inside)
static int   g_followUps = 0;            // position reports still owed after a teleport
static DWORD g_nextFollowUp = 0;

static void AfterTeleport()
{
    g_lastTeleportTick = GetTickCount();
    g_followUps = 6;
    g_nextFollowUp = g_lastTeleportTick + 250;
}

// Nearest door spot within the trigger radius: +(i+1) outside door i, -(i+1) inside it.
static int ZoneAt(float px, float py, float pz)
{
    int best = 0;
    float bestD2 = TRIGGER_R * TRIGGER_R;
    for (int i = 0; i < PORTAL_COUNT; ++i)
    {
        const Portal& d = g_portals[i];
        if (d.districts && !g_districts) continue;
        float dx, dy, d2;
        if (fabsf(pz - d.oz) <= TRIGGER_DZ)
        {
            dx = px - d.ox; dy = py - d.oy; d2 = dx * dx + dy * dy;
            if (d2 <= bestD2) { bestD2 = d2; best = i + 1; }
        }
        if (fabsf(pz - d.iz) <= TRIGGER_DZ)
        {
            dx = px - d.ix; dy = py - d.iy; d2 = dx * dx + dy * dy;
            if (d2 <= bestD2) { bestD2 = d2; best = -(i + 1); }
        }
    }
    return best;
}

// GetAsyncKeyState sees the whole desktop: without this check, typing an "e" in
// another window (editor, chat...) while the game runs opens the door.
static bool GameHasFocus()
{
    DWORD pid = 0;
    HWND fg = GetForegroundWindow();
    if (fg) GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

//--------------------------------------------------------------------------
// On-screen hint (main thread only): the game's own HUD hint box, created the
// way the SkookumScript binding HintText.show_hint_text does it (0x5732A0).
//--------------------------------------------------------------------------
typedef void* (__fastcall* FnInfoFlasherCtor)(void* self, const char* text, float duration, bool b, float f);
typedef void  (__fastcall* FnFlasherQueue)(void* mgr, uint32_t* queue, void* flasher, uint32_t* sym);
typedef void  (__fastcall* FnFlasherClear)(void* mgr, uint32_t* queue);

static bool g_hintShown = false;

static void HideHint()
{
    if (!g_hintShown) return;
    g_hintShown = false;
    __try
    {
        void* mgr = *(void**)(g_base + RVA_HUD_FLASHER_MGR);
        if ((uintptr_t)mgr < 0x10000) return;
        uint32_t queue = *(uint32_t*)(g_base + RVA_SYM_HINT_QUEUE);
        ((FnFlasherClear)(g_base + RVA_HUD_FLASHER_CLEAR))(mgr, &queue);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { Log("[hint] exception 0x%08X hiding the hint", GetExceptionCode()); }
}

static bool ShowHint(const char* text, float seconds)
{
    HideHint();
    __try
    {
        void* mgr = *(void**)(g_base + RVA_HUD_FLASHER_MGR);
        if ((uintptr_t)mgr < 0x10000) { Log("[hint] HUD not ready"); return false; }
        void* f = ((FnQMalloc)(g_base + RVA_QMALLOC))(0xB0, "InfoFlasher", 0);
        if (!f) return false;
        ((FnInfoFlasherCtor)(g_base + RVA_INFOFLASHER_CTOR))(f, text, seconds, false, 0.0f);
        *(uintptr_t*)f = g_base + RVA_HINTTEXT_VTABLE;
        uint32_t queue = *(uint32_t*)(g_base + RVA_SYM_HINT_QUEUE);
        uint32_t sym = *(uint32_t*)(g_base + RVA_SYM_HINT_ARG);
        ((FnFlasherQueue)(g_base + RVA_HUD_FLASHER_QUEUE))(mgr, &queue, f, &sym);
        g_hintShown = true;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { Log("[hint] exception 0x%08X showing the hint", GetExceptionCode()); return false; }
}

//--------------------------------------------------------------------------
// SkookumScript console (v4.6)
//--------------------------------------------------------------------------
// "sk CODE" compiles CODE with the engine's script cache (the same path the
// ActionTree uses for embedded script text) and runs it on the world instance,
// on the simulation thread. The value of the last expression is logged.
// "skfile NAME" runs beta\sk\NAME.sk (several lines). Durational code
// (coroutines, waits) keeps running after the command returns.
//
// The engine's own log is compiled out; the hook replaces the empty function
// with EngineLog so Skookum parse errors ("Skookum code in ... failed to
// parse") and other engine messages reach safehouse_hook.log. Only messages
// that mention Skookum, or every message while "englog on", are written.
struct SkScript { uint8_t pad[0x28]; void* code; void* cls; };
typedef SkScript* (__fastcall* FnSkGetScript)(const char* code, const char* className, const char* fallbackClass, const char* nodeName, uint32_t* hash);
typedef void*     (__fastcall* FnSkRunCode)(void* code, void* cls, void* scope, bool* finished, void** result, void* unused);
typedef void*     (__fastcall* FnSkGetClass)(const char* name);

static volatile bool g_engLogAll = false;
static volatile bool g_skRunning = false;
static volatile LONG g_engLogLines = 0;

static void __cdecl EngineLog(void* channel, int level, const char* fmt, ...)
{
    (void)channel;
    if (!fmt) return;
    if (!g_engLogAll && !g_skRunning && !strstr(fmt, "Skookum") && !strstr(fmt, "skookum")) return;
    if (InterlockedIncrement(&g_engLogLines) > 20000) return;   // never flood the disk
    char buf[1024];
    buf[0] = 0;
    __try
    {
        va_list args;
        va_start(args, fmt);
        _vsnprintf_s(buf, sizeof(buf), _TRUNCATE, fmt, args);
        va_end(args);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { strncpy_s(buf, fmt, _TRUNCATE); }
    size_t n = strlen(buf);
    while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
    Log("[eng %d] %s", level, buf);
}

static bool InstallEngineLog()
{
    unsigned char* target = (unsigned char*)(g_base + RVA_ENGINE_LOG);
    unsigned char patch[14] = { 0xFF, 0x25, 0, 0, 0, 0 };   // jmp [rip+0] ; fits in the 6 bytes + 10 bytes of int3 padding
    uint64_t dst = (uint64_t)&EngineLog;
    memcpy(patch + 6, &dst, 8);
    DWORD oldProt = 0;
    if (!VirtualProtect(target, sizeof(patch), PAGE_EXECUTE_READWRITE, &oldProt)) return false;
    memcpy(target, patch, sizeof(patch));
    VirtualProtect(target, sizeof(patch), oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, sizeof(patch));
    return true;
}

static void* SkClass(const char* name)
{
    __try { return ((FnSkGetClass)(g_base + RVA_SK_GET_CLASS))(name); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return NULL; }
}

// Class name that matches the world instance, found once by trying the usual names.
static const char* g_skScopeClass = NULL;

static void SkDescribeScope(void* world)
{
    void* cls = *(void**)((uint8_t*)world + 0x18);
    static const char* names[] = { "World", "Master", "GameMaster", "Mind", "Object" };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        if (SkClass(names[i]) == cls) { g_skScopeClass = names[i]; break; }
    Log("[sk] world instance %p, class %p (%s)", world, cls, g_skScopeClass ? g_skScopeClass : "unknown name, compiling as Object");
    if (!g_skScopeClass) g_skScopeClass = "Object";
}

static void SkLogResult(void* r)
{
    if ((uintptr_t)r < 0x10000) { Log("[sk] -> (no result)"); return; }
    __try
    {
        void* cls = *(void**)((uint8_t*)r + 0x18);
        uint8_t* data = (uint8_t*)r + 0x20;
        if (cls == SkClass("String"))
        {
            const char* s = *(const char**)*(void**)data;   // AString -> AStringRef -> char*
            Log("[sk] -> \"%s\"", s ? s : "");
        }
        else if (cls == SkClass("Integer")) Log("[sk] -> %d", *(int32_t*)data);
        else if (cls == SkClass("Real"))    Log("[sk] -> %g", *(float*)data);
        else if (cls == SkClass("Boolean")) Log("[sk] -> %s", *(uint8_t*)data ? "true" : "false");
        else if (cls == SkClass("None"))    Log("[sk] -> nil");
        else Log("[sk] -> instance %p of class %p (data %016llX %016llX)", r, cls,
                 *(unsigned long long*)data, *(unsigned long long*)(data + 8));
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { Log("[sk] -> %p (unreadable)", r); }
}

static bool RunSkookum(const char* code, const char* label)
{
    void* world = *(void**)(g_base + RVA_SK_WORLD_INSTANCE);
    if ((uintptr_t)world < 0x10000) { Log("[sk] SkookumScript not initialised yet."); return false; }
    if (!g_skScopeClass) SkDescribeScope(world);

    // The script cache wraps the text as "[TEXT\n]", but appends "()" (a call
    // of a method named TEXT) when the text has no ')'. A trailing comment that
    // contains one keeps any code as it is.
    static char wrapped[64 * 1024 + 16];
    sprintf_s(wrapped, "%s\n// )", code);

    g_skRunning = true;
    bool ok = false;
    __try
    {
        SkScript* s = ((FnSkGetScript)(g_base + RVA_SK_GET_SCRIPT))(wrapped, g_skScopeClass, "Object", label, NULL);
        if (!s || !s->code)
            Log("[sk] %s: did not compile (see the [eng] line above).", label);
        else
        {
            bool finished = false;
            void* result = NULL;
            void* pending = ((FnSkRunCode)(g_base + RVA_SK_RUN_CODE))(s->code, *(void**)((uint8_t*)world + 0x18), world, &finished, &result, NULL);
            if (finished) SkLogResult(result);
            else          Log("[sk] %s: running in the background (durational code, wrapper %p).", label, pending);
            ok = true;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { Log("[sk] %s: exception 0x%08X", label, GetExceptionCode()); }
    g_skRunning = false;
    return ok;
}

static void RunSkookumFile(const char* name)
{
    char path[MAX_PATH];
    sprintf_s(path, "%ssk\\%s%s", g_dllDir, name, strchr(name, '.') ? "" : ".sk");
    FILE* fp = NULL;
    fopen_s(&fp, path, "rb");
    if (!fp) { Log("[sk] skfile: cannot open %s", path); return; }
    static char text[64 * 1024 - 16];
    size_t n = fread(text, 1, sizeof(text) - 1, fp);
    fclose(fp);
    text[n] = 0;
    Log("[sk] skfile %s (%u bytes)", path, (unsigned)n);
    RunSkookum(text, name);
}

static void DoorLogic(float px, float py, float pz, DWORD now)
{
    bool focus = GameHasFocus();
    bool keyDown = focus && (GetAsyncKeyState('E') & 0x8000) != 0;
    bool padDown = focus && PadYDown();
    bool actionDown = keyDown || padDown;
    bool pressed = actionDown && !g_actionWasDown;
    g_actionWasDown = actionDown;

    int zone = ZoneAt(px, py, pz);
    if (zone != g_zone)
    {
        g_zone = zone;
        char hint[160];
        if (zone > 0)
        {
            Log("[door] Outside the door of %s - press E / pad Y to enter.", g_portals[zone - 1].label);
            sprintf_s(hint, "Pulsa E (Y en el mando) para entrar en %s", g_portals[zone - 1].title);
            ShowHint(hint, 6.0f);
        }
        else if (zone < 0)
        {
            Log("[door] Inside the door of %s - press E / pad Y to leave.", g_portals[-zone - 1].label);
            sprintf_s(hint, "Pulsa E (Y en el mando) para salir");
            ShowHint(hint, 6.0f);
        }
        else HideHint();
    }

    if (!pressed || zone == 0 || now - g_lastTeleportTick < 1500) return;

    int p = (zone > 0 ? zone : -zone) - 1;
    char why[96];
    sprintf_s(why, "%s %s [%s]", zone > 0 ? "enter" : "leave", g_portals[p].label, keyDown ? "key E" : "pad Y");
    if (UsePortal(p, zone > 0, why)) AfterTeleport();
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
        float x = 0, y = 0, z = 0, yaw = NAN;
        if (sscanf_s(line, "tpraw %f %f %f %f", &x, &y, &z, &yaw) >= 3)
        {
            if (TeleportPlayer(x, y, z, false, "cmd tpraw", yaw)) AfterTeleport();
        }
        else if (sscanf_s(line, "tp %f %f %f %f", &x, &y, &z, &yaw) >= 3)
        {
            if (TeleportPlayer(x, y, z, true, "cmd tp", yaw)) AfterTeleport();
        }
        else if (strncmp(line, "goto ", 5) == 0)
        {
            // goto <portal> [in|out] : stand at a door spot, facing as when using the door
            char nm[32] = { 0 }, side[8] = { 0 };
            sscanf_s(line + 5, "%31s %7s", nm, (unsigned)sizeof(nm), side, (unsigned)sizeof(side));
            int p = FindPortal(nm);
            if (p < 0)
            {
                char list[256] = { 0 };
                for (int i = 0; i < PORTAL_COUNT; ++i) { strcat_s(list, " "); strcat_s(list, g_portals[i].name); }
                Log("[cmd] goto: unknown portal '%s' (known:%s)", nm, list);
            }
            else if (UsePortal(p, _stricmp(side, "out") != 0, "cmd goto")) AfterTeleport();
        }
        else if (strncmp(line, "scan ", 5) == 0)
        {
            // scan X0 Y0 X1 Y1 Z STEP : ground heights on a grid, one log line per row (Y)
            float x0, y0, x1, y1, sz, step;
            if (sscanf_s(line + 5, "%f %f %f %f %f %f", &x0, &y0, &x1, &y1, &sz, &step) == 6 && step > 0.05f &&
                (x1 - x0) / step <= 120 && (y1 - y0) / step <= 120)
            {
                Log("[scan] X %.2f..%.2f  Y %.2f..%.2f  from z=%.2f  step %.2f ('.' = no ground)", x0, x1, y0, y1, sz, step);
                for (float yy = y1; yy >= y0 - 0.001f; yy -= step)
                {
                    char row[1200]; size_t n = 0;
                    for (float xx = x0; xx <= x1 + 0.001f && n + 8 < sizeof(row); xx += step)
                    {
                        float gz = 0;
                        n += (size_t)sprintf_s(row + n, sizeof(row) - n, ProbeGround(xx, yy, sz, &gz) ? "%6.1f" : "     .", gz);
                    }
                    Log("[scan] y=%8.2f %s", yy, row);
                }
            }
            else Log("[scan] usage: scan X0 Y0 X1 Y1 Z STEP (at most 120 steps per axis)");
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
                g_virtualPad = true;
                g_injectButtons = bit;
                g_injectUntil = GetTickCount() + (DWORD)ms;
                Log("[cmd] pad %s for %d ms (pad 0 so far: %ld state reads, %ld injected, %ld capability checks)",
                    btn, ms, g_padPolls, g_padPollsInjected, g_capsPolls);
            }
        }
        else if (strncmp(line, "hint ", 5) == 0)
        {
            // hint TEXT : show TEXT in the HUD hint box for 6 s ("hint -" hides it)
            if (strcmp(line + 5, "-") == 0) { g_hintShown = true; HideHint(); Log("[cmd] hint hidden"); }
            else Log("[cmd] hint \"%s\" -> %s", line + 5, ShowHint(line + 5, 6.0f) ? "shown" : "failed");
        }
        else if (strncmp(line, "stick ", 6) == 0)
        {
            // stick X Y [ms] : hold the left stick of the virtual pad (-1..1 each; Y+ = forward)
            float sx = 0, sy = 0;
            int ms = 1000;
            if (sscanf_s(line + 6, "%f %f %d", &sx, &sy, &ms) >= 2 && g_gameXInputGetState)
            {
                g_virtualPad = true;
                g_stickX = (SHORT)(max(-1.0f, min(1.0f, sx)) * 32767.0f);
                g_stickY = (SHORT)(max(-1.0f, min(1.0f, sy)) * 32767.0f);
                g_stickUntil = GetTickCount() + (DWORD)ms;
                Log("[cmd] stick (%.2f, %.2f) for %d ms", sx, sy, ms);
            }
            else Log("[cmd] usage: stick X Y [ms] (values -1..1)");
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
        else if (strncmp(line, "sk ", 3) == 0)
        {
            Log("[sk] %s", line + 3);
            RunSkookum(line + 3, "console");
        }
        else if (strncmp(line, "skfile ", 7) == 0)
        {
            RunSkookumFile(line + 7);
        }
        else if (strncmp(line, "englog ", 7) == 0)
        {
            g_engLogAll = _stricmp(line + 7, "on") == 0;
            Log("[cmd] engine log: %s", g_engLogAll ? "every message" : "Skookum messages only");
        }
        else
        {
            Log("[cmd] unknown command: %s", line);
        }
    }
}

//--------------------------------------------------------------------------
// Extra world archive (Sleeping Dogs districts)
//--------------------------------------------------------------------------
// beta\TWDistricts.big/.bix (tools/WorldTools/build_districts.py) holds the
// world sections and zones Triad Wars lacks plus Sleeping Dogs' Region.perm.bin.
// It is mounted with the engine's own BIG index loader on the first frame.
// Archive paths are relative to the game folder, like "GameHD.bix".
typedef bool  (__fastcall* FnMountBigIndex)(const char* bixPath, bool debugNames);
typedef void* (__fastcall* FnFindBigIndex)(const char* bixPath);

static void LogBigIndex(const char* path)
{
    uint8_t* idx = NULL;
    __try { idx = (uint8_t*)((FnFindBigIndex)(g_base + RVA_FIND_BIG_INDEX))(path); }
    __except (EXCEPTION_EXECUTE_HANDLER) { idx = NULL; }
    if (!idx) { Log("[big] %s: not mounted", path); return; }
    // BIGFileIndex in memory = file offset - 0x10: entries +0x60, state +0x78, mount index +0x7A
    Log("[big] %s: index %p, %u entries, state %u, mount index %u", path, idx,
        *(uint32_t*)(idx + 0x60), *(uint16_t*)(idx + 0x78), *(uint16_t*)(idx + 0x7A));
}

static void MountExtraArchive()
{
    char path[MAX_PATH];
    strcpy_s(path, g_dllDir);
    strcat_s(path, EXTRA_ARCHIVE);
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES)
    {
        Log("[big] %s not found - Sleeping Dogs districts disabled.", EXTRA_ARCHIVE);
        return;
    }
    LogBigIndex("Game.bix");
    LogBigIndex("GameHD.bix");
    Log("[big] world sections before mount: %u", SectionCount());
    bool ok = false;
    __try { ok = ((FnMountBigIndex)(g_base + RVA_MOUNT_BIG_INDEX))(EXTRA_ARCHIVE, false); }
    __except (EXCEPTION_EXECUTE_HANDLER) { Log("[big] mount: exception 0x%08X", GetExceptionCode()); }
    Log("[big] mount %s -> %s", EXTRA_ARCHIVE, ok ? "ok" : "FAILED");
    g_districts = ok;
    LogBigIndex(EXTRA_ARCHIVE);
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
        // The game checks for a pad only once, right after this point, so the
        // virtual pad has to be there from the start (opt-in, for test scripts).
        char flag[MAX_PATH];
        strcpy_s(flag, g_dllDir);
        strcat_s(flag, "safehouse_virtualpad");
        if (GetFileAttributesA(flag) != INVALID_FILE_ATTRIBUTES)
        {
            g_virtualPad = true;
            Log("[frame] safehouse_virtualpad found: pad 0 reports as connected (for the pad command).");
        }
        bool capsHook = PatchImport("XINPUT9_1_0.dll", "XInputGetCapabilities", (void*)&HookedXInputGetCapabilities, (void**)&g_gameXInputGetCapabilities);
        Log("[frame] XInputGetState import %s, XInputGetCapabilities %s.",
            padHook ? "redirected (pad command available)" : "not found", capsHook ? "redirected" : "not found");
        MountExtraArchive();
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

    if (now - g_lastHotkey > 1000 && GameHasFocus())
    {
        if (GetAsyncKeyState(VK_F7) & 0x8000)
        {
            g_lastHotkey = now;
            if (UsePortal(0, true, "F7 into apartment")) AfterTeleport();
        }
        else if (GetAsyncKeyState(VK_F8) & 0x8000)
        {
            g_lastHotkey = now;
            if (UsePortal(0, false, "F8 to landing")) AfterTeleport();
        }
        else if (GetAsyncKeyState(VK_F9) & 0x8000)
        {
            g_lastHotkey = now;
            float gHere = 0;
            bool bHere = ProbeGround(px, py, pz, &gHere);
            int zone = ZoneAt(px, py, pz);
            Log("[F9] player (%.2f, %.2f, %.2f)%s | ground here: %s %.2f | door zone: %s%s",
                px, py, pz, InApartment(px, py, pz) ? " [in apartment]" : "", bHere ? "yes" : "NO", gHere,
                zone == 0 ? "none" : (zone > 0 ? "outside " : "inside "),
                zone == 0 ? "" : g_portals[(zone > 0 ? zone : -zone) - 1].label);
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
// Crash reporter: logs the faulting frame chain (real unwinding, not a stack
// scan) and, for registers pointing at engine resources, their debug names.
// Used to find which converted Sleeping Dogs resource the engine chokes on.
//--------------------------------------------------------------------------
static bool Readable(const void* p, size_t n)
{
    MEMORY_BASIC_INFORMATION mbi;
    if ((uintptr_t)p < 0x10000 || !VirtualQuery(p, &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
    return (uintptr_t)p + n <= (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
}

// qResourceData keeps its debug name at +0x34 (36 chars).
static const char* ResourceName(uintptr_t p)
{
    if (!Readable((void*)(p + 0x34), 36)) return NULL;
    const char* s = (const char*)(p + 0x34);
    int n = 0;
    while (n < 36 && s[n] >= 0x20 && s[n] < 0x7F) ++n;
    return (n >= 4 && (n == 36 || s[n] == 0)) ? s : NULL;
}

static volatile LONG g_crashReports = 0;

static LONG CALLBACK CrashReporter(EXCEPTION_POINTERS* ep)
{
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION) return EXCEPTION_CONTINUE_SEARCH;
    uintptr_t rip = (uintptr_t)ep->ExceptionRecord->ExceptionAddress;
    HMODULE self = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&CrashReporter, &self);
    // Ignore faults inside this DLL: those are probes guarded by __try.
    MEMORY_BASIC_INFORMATION mbi;
    if (VirtualQuery((void*)rip, &mbi, sizeof(mbi)) && mbi.AllocationBase == (void*)self) return EXCEPTION_CONTINUE_SEARCH;
    if (InterlockedIncrement(&g_crashReports) > 8) return EXCEPTION_CONTINUE_SEARCH;

    CONTEXT c = *ep->ContextRecord;
    Log("[crash] exception 0x%08X at %s+0x%IX (thread %u), access %s 0x%IX", code,
        rip - g_base < 0x4000000 ? "TriadWars.exe" : "?", rip - g_base, GetCurrentThreadId(),
        ep->ExceptionRecord->ExceptionInformation[0] ? "write" : "read", ep->ExceptionRecord->ExceptionInformation[1]);
    const char* names[] = { "rax","rcx","rdx","rbx","rsp","rbp","rsi","rdi","r8","r9","r10","r11","r12","r13","r14","r15" };
    DWORD64* regs = &c.Rax;
    for (int i = 0; i < 16; ++i)
    {
        const char* rn = ResourceName((uintptr_t)regs[i]);
        if (rn) Log("[crash]   %s = %p -> resource \"%.36s\" (type 0x%08X?)", names[i], (void*)regs[i], rn,
                    Readable((void*)(regs[i] + 0x30), 4) ? *(uint32_t*)(regs[i] + 0x30) : 0);
    }
    Log("[crash]   rax=%IX rcx=%IX rdx=%IX rbx=%IX rsi=%IX rdi=%IX r8=%IX r9=%IX", c.Rax, c.Rcx, c.Rdx, c.Rbx, c.Rsi, c.Rdi, c.R8, c.R9);
    for (int f = 0; f < 20 && c.Rip; ++f)
    {
        DWORD64 imageBase = 0;
        PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(c.Rip, &imageBase, NULL);
        char where[64];
        if (imageBase == g_base) sprintf_s(where, "TriadWars.exe+0x%IX", (uintptr_t)(c.Rip - g_base));
        else                     sprintf_s(where, "%p (module %p)", (void*)c.Rip, (void*)imageBase);
        // Non-volatile registers as restored for this frame: resources the caller holds.
        char held[512] = { 0 };
        DWORD64 nv[] = { c.Rbx, c.Rbp, c.Rsi, c.Rdi, c.R12, c.R13, c.R14, c.R15 };
        for (int i = 0; i < 8; ++i)
        {
            const char* rn = ResourceName((uintptr_t)nv[i]);
            if (rn && strlen(held) < 400) { strcat_s(held, " \""); strncat_s(held, rn, 36); strcat_s(held, "\""); }
        }
        Log("[crash]   #%02d %s%s%s", f, where, held[0] ? "  holds" : "", held);
        if (!fn)
        {
            // Leaf function (no unwind data): the return address is at [rsp].
            if (!Readable((void*)c.Rsp, 8)) break;
            c.Rip = *(DWORD64*)c.Rsp;
            c.Rsp += 8;
            continue;
        }
        void* handlerData = NULL; DWORD64 establisher = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, c.Rip, fn, &c, &handlerData, &establisher, NULL);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

//--------------------------------------------------------------------------
// Entry point
//--------------------------------------------------------------------------
static void Init()
{
    ResolveDllDir();
    Log("=================================================");
    Log("[SafehouseHook v4.6] loaded");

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

    AddVectoredExceptionHandler(1, CrashReporter);

    if (InstallEngineLog()) Log("[init] Engine log redirected (Skookum messages; 'englog on' for all).");
    else                    Log("[init] ERROR: could not redirect the engine log.");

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
