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
        const char* description;
        unsigned int flags;
        dvar_type type;
        bool modified;
        DvarValue current;
        DvarValue latched;
        DvarValue reset;
        char domain[8];
        void* domainFunc;
        dvar_t* hashNext;
    };
    static_assert(sizeof(dvar_t) == 0x50);
    static_assert(offsetof(dvar_t, current) == 0x10);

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
        unsigned char pad0[0x9AB];
        std::int32_t keyCatchers;
        bool displayHUDWithKeycatchUI;
        connstate_t connectionState;
        unsigned char pad1[0x138];
    };
    static_assert(sizeof(clientUIActive_t) == 0xAF4);
    static_assert(offsetof(clientUIActive_t, keyCatchers) == 0x9B0);
    static_assert(offsetof(clientUIActive_t, connectionState) == 0x9B8);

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
    };
    static_assert(offsetof(clientConnection_t, serverAddress) == 0x10);
    static_assert(offsetof(clientConnection_t, demoName) == 0x40150);
    static_assert(offsetof(clientConnection_t, demoplaying) == 0x40194);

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
    static_assert(offsetof(WinVars_t, hWnd) == 0x8);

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
