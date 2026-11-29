#pragma once
#include "StdInclude.hpp"
#include "Addresses.hpp"

// The game's structures, as far as the module reads them. From the IW4x client's src/Game/Structs.hpp
// (https://github.com/iw4x/iw4x-client, GPL-3.0); the sizes and offsets asserted below are the ones it asserts.

namespace IWXMVM::IW4::Structures
{
    enum dvar_type : char
    {
        DVAR_TYPE_BOOL = 0x0,
        DVAR_TYPE_FLOAT = 0x1,
        DVAR_TYPE_FLOAT_2 = 0x2,
        DVAR_TYPE_FLOAT_3 = 0x3,
        DVAR_TYPE_FLOAT_4 = 0x4,
        DVAR_TYPE_INT = 0x5,
        DVAR_TYPE_ENUM = 0x6,
        DVAR_TYPE_STRING = 0x7,
        DVAR_TYPE_COLOR = 0x8,
        DVAR_TYPE_FLOAT_3_COLOR = 0x9,
    };

    union DvarValue
    {
        bool enabled;
        int integer;
        unsigned int unsignedInt;
        float value;
        float vector[4];
        const char* string;
        unsigned char color[4];
    };
    static_assert(sizeof(DvarValue) == 0x10);

    struct dvar_t
    {
        const char* name;
#ifndef _WIN64
        const char* description;
#endif
        unsigned int flags;
        dvar_type type;
        bool modified;
        DvarValue current;
        DvarValue latched;
        DvarValue reset;
#ifdef _WIN64
        char domain[16];
#else
        char domain[8];
#endif
        void* domainFunc;
        dvar_t* hashNext;
    };
#ifdef _WIN64
    // (the 64-bit game's, as the IW4x client's Structs.hpp has it at r5444: its flags at 0x8, its type at 0xC)
    static_assert(sizeof(dvar_t) == 0x60);
    static_assert(offsetof(dvar_t, flags) == 0x8);
    static_assert(offsetof(dvar_t, current) == 0x10);
    static_assert(offsetof(dvar_t, latched) == 0x20);
#else
    static_assert(sizeof(dvar_t) == 0x50);
    static_assert(offsetof(dvar_t, current) == 0x10);
#endif

    enum connstate_t : std::int32_t
    {
        CA_DISCONNECTED = 0x0,
        CA_CINEMATIC = 0x1,
        CA_LOGO = 0x2,
        CA_CONNECTING = 0x3,
        CA_CHALLENGING = 0x4,
        CA_CONNECTED = 0x5,
        CA_SENDINGSTATS = 0x6,
        CA_LOADING = 0x7,
        CA_PRIMED = 0x8,
        CA_ACTIVE = 0x9,
    };

    // which of the game's own UIs has the keyboard (clientUIActive_t::keyCatchers)
    constexpr std::int32_t KEYCATCH_CONSOLE = 0x1;

    struct clientUIActive_t
    {
        bool active;
        bool isRunning;
        bool cgameInitialized;
        bool cgameInitCalled;
        bool mapPreloaded;
#ifdef _WIN64
        // (the 64-bit game's sizes and offsets, from the IW4x client's Structs.hpp at r5444)
        unsigned char pad0[0xB3B];
        std::int32_t keyCatchers;
        bool displayHUDWithKeycatchUI;
        connstate_t connectionState;
        unsigned char pad1[0x144];
    };
    static_assert(sizeof(clientUIActive_t) == 0xC90);
    static_assert(offsetof(clientUIActive_t, keyCatchers) == 0xB40);
    static_assert(offsetof(clientUIActive_t, connectionState) == 0xB48);
#else
        unsigned char pad0[0x9AB];
        std::int32_t keyCatchers;
        bool displayHUDWithKeycatchUI;
        connstate_t connectionState;
        unsigned char pad1[0x138];
    };
    static_assert(sizeof(clientUIActive_t) == 0xAF4);
    static_assert(offsetof(clientUIActive_t, keyCatchers) == 0x9B0);
    static_assert(offsetof(clientUIActive_t, connectionState) == 0x9B8);
#endif

    enum netadrtype_t : std::int32_t
    {
        NA_BOT = 0x0,
        NA_BAD = 0x1,
        NA_LOOPBACK = 0x2,
        NA_BROADCAST = 0x3,
        NA_IP = 0x4,
        NA_IPX = 0x5,
        NA_BROADCAST_IPX = 0x6,
    };

    struct netadr_t
    {
        netadrtype_t type;
        unsigned char ip[4];
        std::uint16_t port;
        char ipx[10];
    };
    static_assert(sizeof(netadr_t) == 20);

    // Its start and the demo fields only; the whole of it is 0x615E8 bytes
    struct clientConnection_t
    {
        std::int32_t qport;
        std::int32_t clientNum;
        std::int32_t lastPacketSentTime;
        std::int32_t lastPacketTime;
        netadr_t serverAddress;
        std::int32_t connectTime;
        std::int32_t connectPacketCount;
        char serverMessage[256];
        std::int32_t challenge;
        std::int32_t checksumFeed;
        std::int32_t reliableSequence;
        std::int32_t reliableAcknowledge;
        char reliableCommands[128][1024];
        std::int32_t serverMessageSequence;
        std::int32_t serverCommandSequence;
        std::int32_t lastExecutedServerCommand;
        char serverCommands[128][1024];
        bool isServerRestarting;
        std::int32_t lastClientArchiveIndex;
        char demoName[64];
        std::int32_t demorecording;
        std::int32_t demoplaying;
        std::int32_t isTimeDemo;
        std::int32_t demowaiting;
        void* demoread;
        std::int32_t demofile;
#ifdef _WIN64
        // (upstream's layout of the 64-bit game: the log's handle at 0x401B0, the frames at 0x401B8)
        std::int32_t pad401AC;
        std::int32_t timeDemoLog;
        std::int32_t pad401B4;
#else
        std::int32_t timeDemoLog;
#endif
        std::int32_t timeDemoFrames;
        std::int32_t timeDemoStart;
        std::int32_t timeDemoPrev;
        std::int32_t timeDemoBaseTime;
    };
    static_assert(offsetof(clientConnection_t, serverAddress) == 0x10);
    static_assert(offsetof(clientConnection_t, serverMessageSequence) == 0x2013C);
    static_assert(offsetof(clientConnection_t, serverCommandSequence) == 0x20140);
    static_assert(offsetof(clientConnection_t, lastExecutedServerCommand) == 0x20144);
    static_assert(offsetof(clientConnection_t, serverCommands) == 0x20148);
    static_assert(offsetof(clientConnection_t, demoName) == 0x40150);
    static_assert(offsetof(clientConnection_t, demoplaying) == 0x40194);
#ifdef _WIN64
    // (the same fields on the 64-bit game, where the pointer among them is 8 bytes: upstream's offsets)
    static_assert(offsetof(clientConnection_t, demoread) == 0x401A0);
    static_assert(offsetof(clientConnection_t, demofile) == 0x401A8);
    static_assert(offsetof(clientConnection_t, timeDemoFrames) == 0x401B8);
    static_assert(offsetof(clientConnection_t, timeDemoBaseTime) == 0x401C4);
#else
    static_assert(offsetof(clientConnection_t, demofile) == 0x401A4);
    static_assert(offsetof(clientConnection_t, timeDemoBaseTime) == 0x401B8);
#endif

    struct WinVars_t
    {
        HINSTANCE reflib_library;
        std::int32_t reflib_active;
        HWND hWnd;
        HINSTANCE hInstance;
        std::int32_t activeApp;
        std::int32_t isMinimized;
        std::int32_t recenterMouse;
        HHOOK lowLevelKeyboardHook;
        std::uint32_t sysMsgTime;
    };
#ifdef _WIN64
    static_assert(offsetof(WinVars_t, hWnd) == 0x10);
#else
    static_assert(offsetof(WinVars_t, hWnd) == 0x8);
#endif

    // clientActive_t, as far as the module reads it: the demo's clock. After a bool and an int comes the latest
    // snapshot (clSnapshot_t, 0x314C bytes, a playerState_s of 0x311C first), then a bool and the time.
    namespace ClientActiveOffsets
    {
        constexpr std::uintptr_t SnapServerTime = 0x8 + 0x311C + 0x8;  // cl.snap.serverTime
        constexpr std::uintptr_t ServerTime = 0x8 + 0x314C + 0x4;      // cl.serverTime
        // what follows it, as CL_FirstSnapshot (0x5A1CD0) and CL_GetSnapshot (0x46B7C0) write and read them
        constexpr std::uintptr_t OldServerTime = ServerTime + 0x4;
        constexpr std::uintptr_t OldFrameServerTime = ServerTime + 0x8;
        constexpr std::uintptr_t ServerTimeDelta = ServerTime + 0xC;
        constexpr std::uintptr_t OldSnapServerTime = ServerTime + 0x10;
        // (extrapolatedSnapshot, newSnapshots, serverId and mapname[64] between)
        constexpr std::uintptr_t ParseEntitiesIndex = ServerTime + 0x60;
        constexpr std::uintptr_t ParseClientsIndex = ServerTime + 0x64;
    }  // namespace ClientActiveOffsets
    static_assert(ClientActiveOffsets::SnapServerTime == 0x312C);
    static_assert(ClientActiveOffsets::ServerTime == 0x3158);
    static_assert(ClientActiveOffsets::ServerTimeDelta == 0x3164);
    static_assert(ClientActiveOffsets::ParseEntitiesIndex == 0x31B8);

    // cl.snapshots[32]
    constexpr std::size_t PACKET_BACKUP = 32;
    constexpr std::uintptr_t CLIENT_SNAPSHOT_SIZE = 0x314C;
    constexpr std::uintptr_t CLIENT_SNAPSHOT_VALID = 0x311C;

    // cgs_t: viewX, viewY, viewWidth, viewHeight, viewAspect, then these
    namespace ClientGlobalsStaticOffsets
    {
        constexpr std::uintptr_t ServerCommandSequence = 0x14;
        constexpr std::uintptr_t ProcessedSnapshotNum = 0x18;
    }  // namespace ClientGlobalsStaticOffsets

    // clientStatic_t: quit, hunkUsersStarted, servername[256], rendererStarted, soundStarted, uiStarted, frametime,
    // frametime_base, then realtime
    namespace ClientStaticOffsets
    {
        constexpr std::uintptr_t Realtime = 0x11C;
    }  // namespace ClientStaticOffsets

    struct RefdefView
    {
        float tanHalfFovX;
        float tanHalfFovY;
        float org[3];
        float axis[3][3];
        float zNear;
    };

    // refdef_t, its start: the rest (depth of field, film, lights) is for later milestones
    struct refdef_t
    {
        std::uint32_t x;
        std::uint32_t y;
        std::uint32_t width;
        std::uint32_t height;
        RefdefView view;
        float viewOffset[3];
        std::int32_t time;
    };
    static_assert(offsetof(refdef_t, view) == 0x10);
    static_assert(offsetof(RefdefView, org) == 0x8);
    static_assert(offsetof(RefdefView, axis) == 0x14);

    // cg_s (0xFD540 bytes), by offset
    namespace ClientGlobalsOffsets
    {
        // (read from a demo playing in the owner's game, 2026-11-22: the snapshot's number and time, and pointers to
        // cg.activeSnapshots[0] and [1], which start at +0x3378)
#ifdef _WIN64
        // (the 64-bit game's, which upstream's Structs.hpp asserts: snap and nextSnap are pointers of 8 bytes)
        constexpr std::uintptr_t LatestSnapshotNum = 0x3388;
        constexpr std::uintptr_t LatestSnapshotTime = 0x338C;
        constexpr std::uintptr_t Snap = 0x3390;
        constexpr std::uintptr_t NextSnap = 0x3398;
        constexpr std::uintptr_t LandTime = 0x6A798;
        constexpr std::uintptr_t Time = 0x6A780;
        constexpr std::uintptr_t Refdef = 0x6A7A0;
        constexpr std::uintptr_t RefdefViewAngles = 0x6EEC8;
#else
        constexpr std::uintptr_t LatestSnapshotNum = 0x3368;
        constexpr std::uintptr_t LatestSnapshotTime = 0x336C;
        constexpr std::uintptr_t Snap = 0x3370;
        constexpr std::uintptr_t NextSnap = 0x3374;
        constexpr std::uintptr_t LandTime = 0x6A770;
        constexpr std::uintptr_t Time = 0x6A758;
        constexpr std::uintptr_t Refdef = 0x6A778;
        constexpr std::uintptr_t RefdefViewAngles = 0x6E6D8;
#endif
    }  // namespace ClientGlobalsOffsets

    inline refdef_t* GetRefdef()
    {
        return reinterpret_cast<refdef_t*>(Addresses::ClientGlobals + ClientGlobalsOffsets::Refdef);
    }

    inline float* GetRefdefViewAngles()
    {
        return reinterpret_cast<float*>(Addresses::ClientGlobals + ClientGlobalsOffsets::RefdefViewAngles);
    }

    // the time of the demo the client shows (cl.serverTime) and of its latest snapshot
    inline std::int32_t GetServerTime()
    {
        return *reinterpret_cast<std::int32_t*>(Addresses::ClientActive + ClientActiveOffsets::ServerTime);
    }

    inline std::int32_t GetSnapServerTime()
    {
        return *reinterpret_cast<std::int32_t*>(Addresses::ClientActive + ClientActiveOffsets::SnapServerTime);
    }

    inline std::int32_t* GetRealtime()
    {
        return reinterpret_cast<std::int32_t*>(Addresses::ClientStatic + ClientStaticOffsets::Realtime);
    }

    inline clientUIActive_t* GetClientUIActive()
    {
        return reinterpret_cast<clientUIActive_t*>(Addresses::ClientUIActives);
    }

    inline clientConnection_t* GetClientConnection()
    {
        return reinterpret_cast<clientConnection_t*>(Addresses::ClientConnections);
    }

    inline WinVars_t* GetWinVars()
    {
        return reinterpret_cast<WinVars_t*>(Addresses::WinVars);
    }
}  // namespace IWXMVM::IW4::Structures
