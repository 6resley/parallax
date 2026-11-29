// Injector for IW4iris, the Modern Warfare 2 (IW4x) build of the mod.
//
// Finds the running iw4x.exe by its window, checks that it is the supported executable, that its renderer is up and
// that the game is not on someone else's server, and then loads IW4iris.dll into it with LoadLibraryW.
//
// Usage: iw4-injector.exe [path\to\IW4iris.dll]
// Without a path it uses iw4\bin\Win32\<configuration>\IW4iris.dll of the solution it was built in, or an IW4iris.dll
// next to the injector.
//
// Offline only: private matches you host, demos and the menu. Never join a public lobby with the mod loaded.
//
// The addresses are those of iw4x.exe (Modern Warfare 2 multiplayer 1.2.159), from the IW4x client
// (https://github.com/iw4x/iw4x-client, GPL-3.0); see iw4/src/Addresses.hpp.

#include <Windows.h>
#include <Psapi.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>

namespace
{
    constexpr wchar_t GAME_WINDOW_CLASS[] = L"IW4";
    constexpr wchar_t GAME_IMAGE_NAME[] = L"iw4x.exe";
    constexpr wchar_t DLL_NAME[] = L"IW4iris.dll";

#ifdef _WIN64
    // The 64-bit game (IW4x r5444 and later): the IW4x client's own addresses for it, as in iw4/src/Addresses.hpp.
    // A 64-bit game takes a 64-bit DLL from a 64-bit injector, and the 32-bit game a 32-bit one.
    constexpr wchar_t PLATFORM_DIRECTORY[] = L"x64";
    constexpr char GAME_BITS[] = "64-bit";
    constexpr DWORD MODULE_LIST = LIST_MODULES_64BIT;
    constexpr std::uintptr_t BINARY_NAME = 0x140377ED8;
    constexpr char BINARY_NAME_TEXT[] = "iw4mp_steam.exe";
    constexpr std::uintptr_t D3D9_DEVICE_POINTER = 0x148CC4A70;
    constexpr std::uintptr_t CONNECTION_STATE = 0x1406CC030 + 0xB48;
    constexpr std::uintptr_t SERVER_ADDRESS_TYPE = 0x140BF9620 + 0x10;
    constexpr std::uintptr_t DEMO_PLAYING = 0x140BF9620 + 0x40194;
    constexpr std::uintptr_t SV_RUNNING_DVAR = 0x141BD7910;
#else
    constexpr wchar_t PLATFORM_DIRECTORY[] = L"Win32";
    constexpr char GAME_BITS[] = "32-bit";
    constexpr DWORD MODULE_LIST = LIST_MODULES_32BIT;
    constexpr std::uintptr_t BINARY_NAME = 0x6F9358;
    constexpr char BINARY_NAME_TEXT[] = "iw4mp_ceg.exe";
    constexpr std::uintptr_t D3D9_DEVICE_POINTER = 0x66DEF88;
    constexpr std::uintptr_t CONNECTION_STATE = 0xB2BB88 + 0x9B8;
    constexpr std::uintptr_t SERVER_ADDRESS_TYPE = 0xA1E878 + 0x10;
    constexpr std::uintptr_t DEMO_PLAYING = 0xA1E878 + 0x40194;
    constexpr std::uintptr_t SV_RUNNING_DVAR = 0x1AD7934;
#endif
    constexpr std::uintptr_t DVAR_CURRENT = 0x10;
    constexpr std::int32_t CA_CONNECTING = 3;
    constexpr std::int32_t NA_LOOPBACK = 2;

    std::wstring ImagePathOf(HANDLE process)
    {
        wchar_t path[MAX_PATH]{};
        DWORD size = MAX_PATH;
        if (!QueryFullProcessImageNameW(process, 0, path, &size))
            return {};
        return path;
    }

    // the game's window: of class IW4, in a process whose executable is iw4x.exe
    HWND FindGameWindow()
    {
        HWND found = nullptr;
        EnumWindows(
            [](HWND window, LPARAM result) -> BOOL {
                wchar_t className[64]{};
                if (!GetClassNameW(window, className, 64) || wcscmp(className, GAME_WINDOW_CLASS) != 0)
                    return TRUE;

                DWORD processId = 0;
                GetWindowThreadProcessId(window, &processId);
                const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
                if (!process)
                    return TRUE;
                const auto image = std::filesystem::path(ImagePathOf(process)).filename().wstring();
                CloseHandle(process);
                if (_wcsicmp(image.c_str(), GAME_IMAGE_NAME) != 0)
                    return TRUE;

                *reinterpret_cast<HWND*>(result) = window;
                return FALSE;
            },
            reinterpret_cast<LPARAM>(&found));
        return found;
    }

    template <typename T> std::optional<T> Read(HANDLE process, std::uintptr_t address)
    {
        T value{};
        SIZE_T read = 0;
        if (!ReadProcessMemory(process, reinterpret_cast<LPCVOID>(address), &value,
                               sizeof(T), &read) ||
            read != sizeof(T))
            return std::nullopt;
        return value;
    }

    bool IsModuleLoaded(HANDLE process, const wchar_t* name)
    {
        HMODULE modules[2048];
        DWORD bytes = 0;
        if (!EnumProcessModulesEx(process, modules, sizeof(modules), &bytes, MODULE_LIST))
            return false;
        const auto count = std::min<std::size_t>(bytes / sizeof(HMODULE), std::size(modules));
        for (std::size_t i = 0; i < count; ++i)
        {
            wchar_t baseName[MAX_PATH]{};
            if (GetModuleBaseNameW(process, modules[i], baseName, MAX_PATH) && _wcsicmp(baseName, name) == 0)
                return true;
        }
        return false;
    }

    std::optional<std::filesystem::path> FindDefaultDll()
    {
        wchar_t exePath[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);

        // the injector is built to tools\bin\Win32\<configuration>
        const auto exeDirectory = std::filesystem::path(exePath).parent_path();
        const auto configuration = exeDirectory.filename();
        const auto solutionDirectory = exeDirectory.parent_path().parent_path().parent_path().parent_path();

        for (const auto& candidate :
             {solutionDirectory / "iw4" / "bin" / PLATFORM_DIRECTORY / configuration / DLL_NAME,
              exeDirectory / DLL_NAME})
        {
            std::error_code ignored;
            if (std::filesystem::is_regular_file(candidate, ignored))
                return std::filesystem::canonical(candidate);
        }
        return std::nullopt;
    }

    // Empty when the game may have the mod now, else why not
    std::string WhyNotNow(HANDLE process)
    {
        const auto state = Read<std::int32_t>(process, CONNECTION_STATE);
        const auto demoPlaying = Read<std::int32_t>(process, DEMO_PLAYING);
        const auto addressType = Read<std::int32_t>(process, SERVER_ADDRESS_TYPE);
        const auto sv_running = Read<std::uintptr_t>(process, SV_RUNNING_DVAR);
        if (!state || !demoPlaying || !addressType || !sv_running)
            return "Could not read the game's state.";

        bool hosting = false;
        if (*sv_running)
            hosting = Read<std::uint8_t>(process, *sv_running + DVAR_CURRENT).value_or(0) != 0;

        std::printf("Game state: connection %d, demo playing %d, hosting %d, server address type %d\n", *state,
                    *demoPlaying, hosting ? 1 : 0, *addressType);

        if (*state >= CA_CONNECTING && !*demoPlaying && !hosting && *addressType != NA_LOOPBACK)
            return "The game is connected to someone else's server. IW4iris is for private matches you host, demos "
                   "and the menu only: leave the server first.";
        return {};
    }

    bool Inject(HANDLE process, const std::filesystem::path& dllPath, std::string& error)
    {
        const auto path = dllPath.wstring();
        const auto size = (path.size() + 1) * sizeof(wchar_t);

        void* remotePath = VirtualAllocEx(process, nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!remotePath)
        {
            error = "Could not allocate memory in the game (error " + std::to_string(GetLastError()) + ")";
            return false;
        }
        if (!WriteProcessMemory(process, remotePath, path.c_str(), size, nullptr))
        {
            error = "Could not write to the game's memory (error " + std::to_string(GetLastError()) + ")";
            VirtualFreeEx(process, remotePath, 0, MEM_RELEASE);
            return false;
        }

        // kernel32 is mapped at the same address in every 32-bit process of this session
        const auto loadLibrary =
            reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW"));

        const HANDLE thread = CreateRemoteThread(process, nullptr, 0, loadLibrary, remotePath, 0, nullptr);
        if (!thread)
        {
            error = "Could not start a thread in the game (error " + std::to_string(GetLastError()) + ")";
            VirtualFreeEx(process, remotePath, 0, MEM_RELEASE);
            return false;
        }

        const bool finished = WaitForSingleObject(thread, 30'000) == WAIT_OBJECT_0;
        DWORD moduleHandle = 0;
        GetExitCodeThread(thread, &moduleHandle);
        CloseHandle(thread);

        if (!finished)
        {
            // (the game may still be reading the path)
            error = "LoadLibraryW did not return within 30 seconds";
            return false;
        }
        VirtualFreeEx(process, remotePath, 0, MEM_RELEASE);

        if (moduleHandle == 0)
        {
            error = "The game could not load the DLL. Check that the Visual C++ 2015-2022 redistributable and the "
                    "DirectX June 2010 runtime are installed.";
            return false;
        }
        return true;
    }

    // Asks the mod to take itself out of the game (it watches a named event, see IW4Interface::SetupEventListeners)
    // and waits until the DLL is gone
    int Eject()
    {
        const HWND window = FindGameWindow();
        if (!window)
        {
            std::printf("IW4x isn't running.\n");
            return 1;
        }
        DWORD processId = 0;
        GetWindowThreadProcessId(window, &processId);
        const HANDLE process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, processId);
        if (!process)
        {
            std::printf("Could not open the game's process (error %lu).\n", GetLastError());
            return 1;
        }
        if (!IsModuleLoaded(process, DLL_NAME))
        {
            std::printf("IW4iris isn't loaded in the game.\n");
            return 0;
        }

        const auto name = "Local\\IW4iris-eject-" + std::to_string(processId);
        const HANDLE event = OpenEventA(EVENT_MODIFY_STATE, FALSE, name.c_str());
        if (!event)
        {
            std::printf("This build of IW4iris can't be unloaded from outside (error %lu). Close the game instead.\n",
                        GetLastError());
            return 1;
        }
        SetEvent(event);
        CloseHandle(event);

        std::printf("Asked IW4iris to unload...\n");
        for (int i = 0; i < 80; ++i)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            if (WaitForSingleObject(process, 0) == WAIT_OBJECT_0)
            {
                std::printf("The game closed.\n");
                return 1;
            }
            if (!IsModuleLoaded(process, DLL_NAME))
            {
                std::printf("IW4iris is out of the game.\n");
                return 0;
            }
        }
        std::printf("IW4iris is still loaded after 20 seconds. The game has to be showing frames (not minimised) "
                    "for it to unload.\n");
        return 1;
    }

    int Run(int argc, wchar_t** argv)
    {
        if (argc >= 2 && std::wstring(argv[1]) == L"--eject")
            return Eject();

        std::filesystem::path dllPath;
        if (argc >= 2)
        {
            dllPath = argv[1];
            std::error_code ignored;
            if (!std::filesystem::is_regular_file(dllPath, ignored))
            {
                std::printf("DLL not found: %ls\n", dllPath.c_str());
                return 1;
            }
            dllPath = std::filesystem::canonical(dllPath);
        }
        else if (auto defaultDll = FindDefaultDll())
        {
            dllPath = *defaultDll;
        }
        else
        {
            std::printf("Could not find IW4iris.dll. Build the iw4 project first, or pass the DLL's path.\n");
            return 1;
        }
        std::printf("DLL: %ls\n", dllPath.c_str());

        // a game started after the injector gets time to reach its menu before the mod goes in
        bool waited = false;
        HWND window = nullptr;
        while (!(window = FindGameWindow()))
        {
            if (!waited)
                std::printf("Waiting for IW4x to start (iw4x.exe)...\n");
            waited = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }

        DWORD processId = 0;
        GetWindowThreadProcessId(window, &processId);
        const HANDLE process = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION |
                                               PROCESS_VM_WRITE | PROCESS_VM_READ,
                                           FALSE, processId);
        if (!process)
        {
            std::printf("Could not open the game's process (error %lu). If the game runs as administrator, run this "
                        "as administrator too.\n",
                        GetLastError());
            return 1;
        }
        std::printf("Found the game: %ls (process %lu)\n", ImagePathOf(process).c_str(), processId);

        // (a 32-bit process on 64-bit Windows runs under WOW64)
        BOOL wow64 = FALSE;
        const bool gameIs32Bit = IsWow64Process(process, &wow64) && wow64;
        if (gameIs32Bit != (sizeof(void*) == 4))
        {
            std::printf("That game is a %s process and this is the %s IW4iris: use the %s injector and DLL for it "
                        "(tools\\bin\\%s\\Release\\iw4-injector.exe).\n",
                        gameIs32Bit ? "32-bit" : "64-bit", GAME_BITS, gameIs32Bit ? "32-bit" : "64-bit",
                        gameIs32Bit ? "Win32" : "x64");
            return 1;
        }

        char binaryName[sizeof(BINARY_NAME_TEXT)]{};
        SIZE_T read = 0;
        if (!ReadProcessMemory(process, reinterpret_cast<LPCVOID>(BINARY_NAME), binaryName, sizeof(binaryName),
                               &read) ||
            read != sizeof(binaryName) || std::memcmp(binaryName, BINARY_NAME_TEXT, sizeof(binaryName)) != 0)
        {
            std::printf("That executable is not the %s iw4x.exe IW4iris supports.\n", GAME_BITS);
            return 1;
        }

        if (IsModuleLoaded(process, DLL_NAME))
        {
            std::printf("IW4iris is already loaded in the game. Press F1 in the game to show or hide it.\n");
            return 0;
        }

        if (!Read<std::uintptr_t>(process, D3D9_DEVICE_POINTER).value_or(0))
        {
            std::printf("Waiting for the game to start its renderer...\n");
            waited = true;
            while (!Read<std::uintptr_t>(process, D3D9_DEVICE_POINTER).value_or(0))
            {
                if (WaitForSingleObject(process, 0) == WAIT_OBJECT_0)
                {
                    std::printf("The game closed.\n");
                    return 1;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
            }
        }
        if (waited)
        {
            std::printf("Giving the game 15 seconds to reach its menu...\n");
            std::this_thread::sleep_for(std::chrono::seconds(15));
        }

        if (const auto why = WhyNotNow(process); !why.empty())
        {
            std::printf("%s\n", why.c_str());
            return 1;
        }

        std::string error;
        if (!Inject(process, dllPath, error))
        {
            std::printf("%s\n", error.c_str());
            return 1;
        }

        std::printf("\nLoaded IW4iris into the game.\n");
        std::printf("Press F1 in the game to show or hide the editor.\n");
        std::printf("Its log is IWXMVM.log in the game's folder.\n");
        std::printf("Private matches you host, demos and the menu only: never join a public lobby with it loaded.\n");
        CloseHandle(process);
        return 0;
    }
}  // namespace

int wmain(int argc, wchar_t** argv)
{
    // show progress right away, even when the output is redirected
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    const int result = Run(argc, argv);

    // keep the window open when the injector was started by double-clicking it
    DWORD consoleProcesses[2];
    if (GetConsoleProcessList(consoleProcesses, 2) == 1)
    {
        std::printf("\nPress Enter to close this window\n");
        std::getchar();
    }

    return result;
}
