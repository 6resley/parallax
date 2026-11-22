#include "StdInclude.hpp"
#include "Mod.hpp"

#include "IW4Interface.hpp"

// IW4iris.dll is loaded into iw4x.exe by its injector (tools/iw4-injector): IW4x has no plugin loader.
//
// Offline only: private matches the player hosts, demos and the menu. The injector refuses a game that is on someone
// else's server, the DLL refuses again here in case it was loaded another way, and it unloads itself if the game
// joins one later (IW4Interface::SetupEventListeners).

using namespace IWXMVM;
using namespace IWXMVM::IW4;

IW4Interface gameInterface = IW4Interface();

namespace
{
    DWORD WINAPI Start(LPVOID module)
    {
        // Before anything is hooked, so a refused start leaves the game as it was. An executable that isn't the
        // supported one is left to Mod::Initialize, which logs why and hooks nothing (InitializeGameAddresses throws).
        if (Binary::Check().empty() && Binary::GetSession().IsOnRemoteServer())
        {
            MessageBoxW(nullptr,
                        L"The game is connected to someone else's server, so IW4iris won't start.\n\nIt is for "
                        L"private matches you host, demos and the menu only. Leave the server first.",
                        L"IW4iris", MB_OK | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);
            FreeLibraryAndExitThread(static_cast<HMODULE>(module), 0);
        }

        // Mod::Initialize runs for as long as the mod is loaded
        Mod::Initialize(&gameInterface);
        return 0;
    }
}  // namespace

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID)
{
    if (fdwReason == DLL_PROCESS_ATTACH)
    {
        // on a thread of its own, as DllMain must not wait or load other DLLs
        if (const auto thread = ::CreateThread(nullptr, 0, Start, hinstDLL, 0, nullptr))
            CloseHandle(thread);
    }
    return TRUE;
}
