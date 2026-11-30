#pragma once
#include "StdInclude.hpp"
#include "GameInterface.hpp"
#include "Events.hpp"
#include "Mod.hpp"
#include "Components/BoneCameraLogic.hpp"
#include "Components/DemoModLogic.hpp"

#include "Addresses.hpp"
#include "Binary.hpp"
#include "CrashLog.hpp"
#include "Demo.hpp"
#include "Functions.hpp"
#include "Hooks.hpp"
#include "Props.hpp"
#include "Structures.hpp"

// Modern Warfare 2 (2009) multiplayer on the IW4x client.
//
// Milestone 3: a demo that plays is the editor's. Its name, length and clock are known (Demo), the editor's cameras
// have the view, the editor has the mouse while it is shown, and Pause and Speed hold and slow the demo (Hooks).
// Rewinding, the visuals, bones and recording are later milestones: every feature is still reported unsupported.

namespace IWXMVM::IW4
{
    class IW4Interface : public GameInterface
    {
       public:
        IW4Interface() : GameInterface(Types::Game::IW4)
        {
        }

        // ---- loading -----------------------------------------------------------------------------------------------

        std::string_view GetClientName() final
        {
            return "IW4x";
        }

        // the log is read from IWXMVM.log in the game's folder
        bool WantsConsoleWindow() final
        {
            return false;
        }

        void InitializeGameAddresses() final
        {
            if (const auto difference = Binary::Check(); !difference.empty())
            {
                LOG_ERROR("Unsupported game executable: {}", difference);
                throw std::runtime_error("this isn't the iw4x.exe IW4iris supports: " + difference);
            }
            LOG_INFO("The executable is the supported iw4x.exe (image at {:X}, entry point {:X})",
                     Addresses::ImageBase, Addresses::EntryPoint);

            const auto session = Binary::GetSession();
            LOG_INFO("Game session: connection state {}, demo playing {}, hosting {}, loopback {}",
                     static_cast<int>(session.connectionState), session.demoPlaying, session.hostingServer,
                     session.loopbackServer);
            if (session.IsOnRemoteServer())
                throw std::runtime_error("the game is connected to someone else's server; IW4iris is for private "
                                         "matches you host, demos and the menu only");

            // core reads the game's device right away when it hooks Direct3D 9
            if (!GetGameDevicePtr())
            {
                LOG_INFO("Waiting for the game to create its D3D9 device...");
                while (!GetGameDevicePtr())
                    Sleep(100);
            }
            LOG_INFO("The game's D3D9 device is at {}, its window is {:X}", static_cast<void*>(GetGameDevicePtr()),
                     reinterpret_cast<std::uintptr_t>(Structures::GetWinVars()->hWnd));

            HMODULE d3d9 = nullptr;
            char d3d9Path[MAX_PATH]{};
            if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   *reinterpret_cast<const char**>(GetGameDevicePtr()), &d3d9) &&
                GetModuleFileNameA(d3d9, d3d9Path, MAX_PATH))
            {
                LOG_INFO("The device is implemented by {}", d3d9Path);
            }
        }

        void InstallHooksAndPatches() final
        {
            CrashLog::Install();
            Hooks::Install();
        }

        void SetupEventListeners() final
        {
            // The offline rule, while the mod is loaded: joining someone else's server takes the mod out of the game.
            // The state has to hold for a second's worth of frames, as it passes through others while a private match
            // or a demo starts.
            Events::RegisterListener(EventType::OnFrame, [] {
                static int remoteFrames = 0;
                static bool ejecting = false;
                if (ejecting)
                    return;

                remoteFrames = Binary::GetSession().IsOnRemoteServer() ? remoteFrames + 1 : 0;
                if (remoteFrames >= 60)
                {
                    ejecting = true;
                    LOG_WARN("The game is connecting to someone else's server: unloading IW4iris. It is for private "
                             "matches you host, demos and the menu only.");
                    Mod::RequestEject();
                }
            });

            // For testing without anyone at the game: a file "iris\play-demo.txt" in the game's folder, a demo's path in
            // it, plays that demo as the Film tab would (read at the menu too, where add-actor.txt isn't)
            Events::RegisterListener(EventType::OnFrame, [this] {
                static int framesUntilCheck = 0;
                if (--framesUntilCheck > 0)
                    return;
                framesUntilCheck = 30;
                char exe[MAX_PATH]{};
                GetModuleFileNameA(nullptr, exe, MAX_PATH);
                const auto file = std::filesystem::path(exe).parent_path() / "iris" / "play-demo.txt";
                std::error_code error;
                if (!std::filesystem::exists(file, error))
                    return;
                std::string path;
                {
                    std::ifstream stream(file);
                    std::getline(stream, path);
                }
                std::filesystem::remove(file, error);
                while (!path.empty() && std::isspace(static_cast<unsigned char>(path.back())))
                    path.pop_back();
                if (!path.empty())
                    PlayDemo(path);
            });

            // the state the game is in, logged as it changes, since the log is all there is to go by
            Events::RegisterListener(EventType::OnFrame, [this] {
                static std::optional<std::string> last;
                const auto session = Binary::GetSession();
                auto now = std::format("connection state {}, demo playing {}, hosting {}, console open {}",
                                       static_cast<int>(session.connectionState), session.demoPlaying,
                                       session.hostingServer, IsConsoleOpen());
                if (last != now)
                {
                    LOG_DEBUG("IW4 state: {}", now);
                    last = std::move(now);
                }
            });

            Events::RegisterListener(EventType::OnCameraChanged, Hooks::OnCameraChanged);
            Events::RegisterListener(EventType::OnFrame, Hooks::OnEditorFrame);

            // The injector's --eject sets this event to take the mod out of the game while it runs, so a new build
            // can be loaded without starting the game again
            const auto ejectEventName = std::format("Local\\IW4iris-eject-{}", GetCurrentProcessId());
            if (const auto ejectEvent = CreateEventA(nullptr, TRUE, FALSE, ejectEventName.c_str()))
            {
                // (the event of a build unloaded before is still there, and still set)
                ResetEvent(ejectEvent);
                Events::RegisterListener(EventType::OnFrame, [ejectEvent] {
                    static bool ejecting = false;
                    if (!ejecting && WaitForSingleObject(ejectEvent, 0) == WAIT_OBJECT_0)
                    {
                        ejecting = true;
                        LOG_INFO("IW4: asked to unload by the injector");
                        Mod::RequestEject();
                    }
                });
            }
            else
            {
                LOG_WARN("IW4: couldn't create {} (error {}): the injector can't unload the mod", ejectEventName,
                         GetLastError());
            }

            LOG_INFO("IW4: event listeners set up (offline guard, state log, camera)");
        }

        void PrepareUnload() final
        {
            Hooks::PrepareUnload();
            CrashLog::Remove();
        }

        // ---- renderer and window -----------------------------------------------------------------------------------

        Types::GraphicsApi GetGraphicsApi() final
        {
            return Types::GraphicsApi::D3D9;
        }

        // The owner's game runs Direct3D 9 through DXVK (d3d9.dll in the game's folder)
        bool TakesD3D9FunctionsFromGameDevice() final
        {
            return true;
        }

        IDirect3DDevice9* GetGameDevicePtr() const final
        {
            return *reinterpret_cast<IDirect3DDevice9**>(Addresses::D3D9DevicePointer);
        }

        // The window procedure core hooks for the editor's input is the one the window really has: IW4x's handler,
        // which the game's own (MainWndProc) only gets what IW4x doesn't answer from, and IW4x answers the mouse
        // buttons. Hooked at the game's, the editor saw the keyboard and no click (2026-11-22). The address is
        // worked out once, as core unhooks by it too.
        uintptr_t GetWndProc() final
        {
            static const uintptr_t wndProc = [] {
#ifdef _WIN64
                // The 64-bit game: the procedure the window has now, which is IW4x's handler behind the relay it
                // puts in the game's code (Components::Window, Utils::Hook::Displace at 0x1402A4383)
                const auto window = Structures::GetWinVars()->hWnd;
                // (asked for the way the window was made, ANSI or Unicode: asked the other way Windows gives a handle
                // that stands for the procedure, not its address. It gave FFFF0C3F, and hooking that ended the game,
                // 2026-11-29.)
                auto current = window ? static_cast<uintptr_t>(IsWindowUnicode(window)
                                                                   ? GetWindowLongPtrW(window, GWLP_WNDPROC)
                                                                   : GetWindowLongPtrA(window, GWLP_WNDPROC))
                                      : uintptr_t{0};
                MEMORY_BASIC_INFORMATION memory{};
                const bool isCode = current && VirtualQuery(reinterpret_cast<const void*>(current), &memory,
                                                            sizeof(memory)) == sizeof(memory) &&
                                    memory.State == MEM_COMMIT &&
                                    (memory.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                                                       PAGE_EXECUTE_WRITECOPY)) != 0;
                if (!isCode)
                {
                    LOG_WARN("IW4: the window says its procedure is {:X}, which isn't code: hooking the game's own",
                             current);
                    current = 0;
                }
                HMODULE owner = nullptr;
                char ownerPath[MAX_PATH]{};
                if (current && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                                      GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                                  reinterpret_cast<const char*>(current), &owner))
                    GetModuleFileNameA(owner, ownerPath, MAX_PATH);
                LOG_INFO("IW4: the window's procedure is at {:X} ({}); the game's own is at {:X}", current,
                         ownerPath[0] ? ownerPath : "in no module", Addresses::MainWndProc);
                return current ? current : static_cast<uintptr_t>(Addresses::MainWndProc);
#else
                const auto registered = *reinterpret_cast<const uintptr_t*>(Addresses::WndProcPointer);

                HMODULE module = nullptr;
                char modulePath[MAX_PATH]{};
                if (registered && registered != Addresses::MainWndProc &&
                    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                       reinterpret_cast<const char*>(registered), &module) &&
                    GetModuleFileNameA(module, modulePath, MAX_PATH))
                {
                    LOG_INFO("IW4: the window's procedure is at {:X}, in {}", registered, modulePath);
                    return registered;
                }

                LOG_WARN("IW4: the window procedure the game registers ({:X}) isn't IW4x's handler; hooking the "
                         "game's own at {:X}",
                         registered, Addresses::MainWndProc);
                return static_cast<uintptr_t>(Addresses::MainWndProc);
#endif
            }();
            return wndProc;
        }

        // While the editor is shown the mouse is its own: the game gets neither its movement nor its buttons, so its
        // view doesn't turn and its menus aren't clicked through the editor (F1 hides the editor to use them)
        void SetMouseMode(Types::MouseMode mode) final
        {
            Hooks::SetMouseMode(mode);
        }

        // Core restarts the renderer after hooking Direct3D 9 so that the game makes its device again through core's
        // hooks, for the depth buffer. Nothing uses the depth buffer yet, and the menu needs no restart.
        void Vid_Restart() final
        {
            // At the menu only: the game makes its device again through core's hooks, which is when core gets the
            // depth buffer (for the Depth stream). Not into a demo or a match that is running.
            if (Structures::GetClientUIActive()->connectionState == Structures::CA_DISCONNECTED)
            {
                LOG_INFO("IW4: restarting the renderer once, so the editor gets the game's depth buffer");
                Functions::Cbuf_AddText("vid_restart");
            }
            else
            {
                LOG_WARN("IW4: loaded while the game isn't at its menu: no renderer restart, so no depth buffer "
                         "(the Depth stream needs the editor loaded at the menu)");
            }
        }

        // ---- game state --------------------------------------------------------------------------------------------

        // In a demo from its first snapshot on, when its name, length and clock are known (Demo::IsActive): core
        // reads all three as soon as it is told a demo plays
        Types::GameState GetGameState() final
        {
            if (Structures::GetClientUIActive()->connectionState != Structures::CA_ACTIVE)
                return Types::GameState::MainMenu;
            return Demo::IsActive() ? Types::GameState::InDemo : Types::GameState::InGame;
        }

        bool IsPlayingDemo() final
        {
            return Structures::GetClientConnection()->demoplaying != 0;
        }

        // reading it at the menu: from the demo command until the demo's first snapshot
        std::optional<bool> IsReadingDemo() final
        {
            return Structures::GetClientConnection()->demoplaying != 0 && !Demo::IsActive();
        }

        // (the animation under the mouse in the library plays on the selected actor: Props.cpp)
        bool PlaysAnimationPreviews() final
        {
            return true;
        }

        bool IsConsoleOpen() final
        {
            return (Structures::GetClientUIActive()->keyCatchers & Structures::KEYCATCH_CONSOLE) != 0;
        }

        // With the editor hidden (F1) Escape leaves the demo, as STOP in the Film tab does: hidden, there was no way
        // out of a demo but the console (the owner was stuck in one, 2026-11-29). The 64-bit game's own Escape does
        // nothing in a demo (tried with the key let through, 2026-11-30), so the editor leaves it itself. Shown,
        // Escape stays the editor's.
        bool DoesEscapeLeaveDemoWhenHidden() final
        {
            return true;
        }

        void Quit() final
        {
            Functions::Cbuf_AddText("quit");
        }

        void Disconnect() final
        {
            Functions::Cbuf_AddText("disconnect");
        }

        // ---- dvars -------------------------------------------------------------------------------------------------

        std::optional<Types::Dvar> GetDvar(const std::string_view name) final
        {
            const auto gameDvar = Functions::FindDvar(name);
            if (!gameDvar)
                return std::nullopt;

            Types::Dvar dvar;
            dvar.name = gameDvar->name;
            dvar.value = reinterpret_cast<Types::Dvar::Value*>(&gameDvar->current);
            return dvar;
        }

        // A .cfg's text in the game's console, line by line as its exec would run it: any dvar the game has (r_fog
        // 0 for no fog, say) without a control of its own in the editor. Comments and empty lines are left out.
        bool RunConfig(std::string_view text) final
        {
            std::string chunk;
            std::size_t lines = 0;
            for (std::size_t from = 0; from <= text.size();)
            {
                auto end = text.find('\n', from);
                if (end == std::string_view::npos)
                    end = text.size();
                auto line = text.substr(from, end - from);
                from = end + 1;
                while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
                    line.remove_suffix(1);
                while (!line.empty() && (line.front() == ' ' || line.front() == '\t'))
                    line.remove_prefix(1);
                if (line.starts_with("\xEF\xBB\xBF"))
                    line.remove_prefix(3);
                if (line.empty() || line.starts_with("//") || line.starts_with('#'))
                    continue;
                // (well under the game's command buffer, which takes a chunk whole or not at all)
                if (chunk.size() + line.size() + 1 > 1000)
                {
                    Functions::Cbuf_AddText(chunk);
                    chunk.clear();
                }
                if (!chunk.empty())
                    chunk += '\n';
                chunk += line;
                ++lines;
            }
            if (!chunk.empty())
                Functions::Cbuf_AddText(chunk);
            LOG_INFO("IW4: ran a .cfg of {} lines", lines);
            return true;
        }

        std::optional<std::string> GetDvarText(std::string_view name) final
        {
            const auto dvar = Functions::FindDvar(name);
            if (!dvar)
                return std::nullopt;
            const auto& v = dvar->current;
            switch (dvar->type)
            {
                case Structures::DVAR_TYPE_BOOL:
                    return v.enabled ? "1" : "0";
                case Structures::DVAR_TYPE_FLOAT:
                    return std::format("{}", v.value);
                case Structures::DVAR_TYPE_FLOAT_2:
                    return std::format("{} {}", v.vector[0], v.vector[1]);
                case Structures::DVAR_TYPE_FLOAT_3:
                case Structures::DVAR_TYPE_FLOAT_3_COLOR:
                    return std::format("{} {} {}", v.vector[0], v.vector[1], v.vector[2]);
                case Structures::DVAR_TYPE_FLOAT_4:
                    return std::format("{} {} {} {}", v.vector[0], v.vector[1], v.vector[2], v.vector[3]);
                case Structures::DVAR_TYPE_INT:
                case Structures::DVAR_TYPE_ENUM:
                    return std::to_string(v.integer);
                case Structures::DVAR_TYPE_STRING:
                    return v.string && !IsBadReadPtr(v.string, 1) ? std::string(v.string) : std::string();
                case Structures::DVAR_TYPE_COLOR:
                    return std::format("{} {} {} {}", v.color[0] / 255.0f, v.color[1] / 255.0f, v.color[2] / 255.0f,
                                       v.color[3] / 255.0f);
                default:
                    return std::nullopt;
            }
        }

        // ---- demos -------------------------------------------------------------------------------------------------

        // IW4x keeps the player's demos in userraw\demos, and a mod's in the mod's own demos folder
        std::string_view GetDemoExtension() final
        {
            return {".dm_13"};
        }

        Types::DemoInfo GetDemoInfo() final
        {
            return Demo::GetInfo();
        }

        // The game's "demo" command plays a demo by name from the demo folders it reads (Demo::GetDemoFolders). A
        // demo anywhere else is copied into userraw\demos\IWXTMP first, with the .json IW4x keeps its length in. A
        // demo in the folder of a mod that isn't loaded is refused: it needs the mod's files, and the game is left to
        // the player to switch.
        void PlayDemo(std::filesystem::path demoPath) final
        {
            playDemoError.clear();
            try
            {
                LOG_INFO("IW4 demo: asked to play {}", demoPath.string());

                std::error_code ignored;
                if (!std::filesystem::is_regular_file(demoPath, ignored))
                {
                    playDemoError = "the file isn't there";
                    return;
                }

                const auto stem = demoPath.stem().string();
                const auto parent = std::filesystem::weakly_canonical(demoPath.parent_path());
                const auto folders = Demo::GetDemoFolders();
                for (const auto& folder : folders)
                {
                    if (std::filesystem::weakly_canonical(folder) == parent)
                    {
                        Demo::Start(stem);
                        return;
                    }
                }

                // A demo of a mod the game doesn't run: the Demo tab's notice offers to load the mod and play it
                // (core's DemoLoader, by GetDemoFsGame and LoadMod)
                if (const auto demoFsGame = Demo::GetFsGameOf(demoPath); !demoFsGame.empty())
                {
                    playDemoError = Components::DemoModLogic::GetRefusal(demoFsGame, Functions::GetLoadedFsGame());
                    LOG_WARN("IW4 demo: not playing {}: {}", demoPath.filename().string(), playDemoError);
                    return;
                }

                const auto tempFolder = folders.front() / DEMO_TEMP_DIRECTORY;
                std::filesystem::create_directories(tempFolder);
                const auto target = tempFolder / demoPath.filename();
                std::filesystem::copy_file(demoPath, target, std::filesystem::copy_options::overwrite_existing);

                auto metadata = demoPath;
                metadata += ".json";
                if (std::filesystem::is_regular_file(metadata, ignored))
                {
                    auto targetMetadata = target;
                    targetMetadata += ".json";
                    std::filesystem::copy_file(metadata, targetMetadata,
                                               std::filesystem::copy_options::overwrite_existing);
                }

                LOG_INFO("IW4 demo: copied to {}", target.string());
                Demo::Start(std::format("{}/{}", DEMO_TEMP_DIRECTORY, stem));
            }
            catch (const std::exception& e)
            {
                LOG_ERROR("IW4 demo: failed to play {}: {}", demoPath.string(), e.what());
                playDemoError = e.what();
            }
        }

        std::string GetPlayDemoError() final
        {
            return playDemoError;
        }

        // ---- mods --------------------------------------------------------------------------------------------------
        // IW4x records a demo into the demos folder of the mod the game runs, and the game only finds it there while
        // it runs that mod. The Demo tab tags each demo with its mod and switches the game's from its notice.

        std::optional<std::string> GetLoadedFsGame() final
        {
            return Functions::GetLoadedFsGame();
        }

        // (any thread: from the demo's folder, nothing of the game's is read)
        std::optional<std::string> GetDemoFsGame(const std::filesystem::path& demoPath) final
        {
            return Demo::GetFsGameOf(demoPath);
        }

        // (the Actors tab's More characters...: one of IW4x's team zones, see Props.cpp)
        void LoadContentPack(const std::string& name) final
        {
            Props::RequestPack(name);
        }

        std::vector<std::filesystem::path> GetModFolders() final
        {
            return {std::filesystem::path(PathUtils::GetCurrentGameDirectory()) / "mods"};
        }

        // As IW4x's Mods menu does it (ModList::RunMod and ClearMods): the fs_game dvar is set, and restarting the
        // renderer reloads the game's files with it. At the menu, on the game's main thread (the editor's frames run
        // on it). The game makes its Direct3D device again, and the editor comes back with it.
        void LoadMod(std::string_view fsGame) final
        {
            const auto fs_game = Functions::GetFsGameDvar();
            if (!fs_game)
            {
                LOG_ERROR("IW4 mods: the game has no fs_game dvar, so '{}' can't be loaded", fsGame);
                return;
            }
            LOG_INFO("IW4 mods: switching from '{}' to '{}' (fs_game, then vid_restart)", Functions::GetLoadedFsGame(),
                     fsGame);
            Functions::SetDvarString(fs_game, std::string(fsGame));
            Functions::Cbuf_AddText("vid_restart");
        }

        std::optional<std::uint32_t> GetMainThreadFrames() final
        {
            return Hooks::GetMainThreadFrames();
        }

        // A demo core reads itself can be gone back in: one seen from its "demo" command, with its file found
        // (Demo::IsReadByCore). Core goes back by giving the game the demo from its first snapshot again and letting
        // it catch up to the time asked for.
        bool CanRewind() final
        {
            return Addresses::Ported::Demo && Demo::IsReadByCore();
        }

        // A second of the demo a frame. The game crashed when it was given ten minutes of an 18-minute Search and
        // Destroy demo in one frame, after a rewind (2026-11-22). A second is 20 snapshots, which the client keeps
        // (32) and the client game goes through one by one, so what happens in the demo meanwhile (rounds restarting,
        // config strings, server commands) is played as it was, only fast.
        std::int32_t GetDemoSkipStep() final
        {
            return 1000;
        }

        // IW4x runs the server commands that pile up while a demo is skipped through itself, after each of the demo's
        // messages (its CL_ReadDemoNetworkPacketStub), so there is nothing to do here
        void ExecuteNewServerCommands() final
        {
        }

        void CL_FirstSnapshot() final
        {
            Hooks::CL_FirstSnapshot();
        }

        void ResetClientData(int serverTime) final
        {
            Hooks::ResetClientData(serverTime);
        }

        // What core's rewinding saves at a demo's first snapshot and puts back when it returns to it, and the clocks
        // it reads and moves. The players' client info and the killfeed aren't mapped yet, and the entities are left
        // to the client game, which sets up everything in the first snapshot it gets anew (see ResetClientData).
        Types::PlaybackData GetPlaybackDataAddresses() const final
        {
            static std::int32_t unmapped = 0;
            const auto unmappedAddress = reinterpret_cast<uintptr_t>(&unmapped);

            const auto cl = Addresses::ClientActive;
            const auto connection = Structures::GetClientConnection();

            Types::PlaybackData data{};
            data.cl = {cl + Structures::ClientActiveOffsets::SnapServerTime,
                       cl + Structures::ClientActiveOffsets::ServerTime,
                       cl + Structures::ClientActiveOffsets::ParseEntitiesIndex,
                       cl + Structures::ClientActiveOffsets::ParseClientsIndex};
            data.clc = {reinterpret_cast<uintptr_t>(&connection->serverCommandSequence),
                        reinterpret_cast<uintptr_t>(&connection->lastExecutedServerCommand),
                        {reinterpret_cast<uintptr_t>(&connection->serverCommands), sizeof(connection->serverCommands)},
                        0};
            data.cgs = {Addresses::ClientGlobalsStatic + Structures::ClientGlobalsStaticOffsets::ServerCommandSequence};
            data.cls = {reinterpret_cast<uintptr_t>(Structures::GetRealtime())};
            data.s_compassActors = {Addresses::CompassActors, Addresses::CompassActorsSize};
            data.teamChatMsgs = {0, 0};
            data.cg_entities = {unmappedAddress, 0};
            data.clientInfo = {unmappedAddress, 0};
            data.gameState = {Addresses::GameState, Addresses::GameStateSize};
            data.killfeed = 0;
            return data;
        }

        // ---- visuals (later milestones) ----------------------------------------------------------------------------

        Types::Features GetSupportedFeatures() final
        {
            // (the Actors tab, for its props alone so far: see Props.hpp)
            // (none of it on the 64-bit game yet)
            if (!Addresses::Ported::Scene)
                return static_cast<Types::Features>(0);
            return static_cast<Types::Features>(Types::Features_Actors | Types::Features_Fog |
                                                Types::Features_ActorPose);
        }

        // the first person view's (the editor's cameras set theirs on the view itself)
        void SetFov(float fov) final
        {
            SetDvarFloat("cg_fov", fov);
        }

        Types::Sun GetSun() final
        {
            return Hooks::GetSun();
        }

        // The game's own depth of field and film tweaks, by their dvars (the same ones CoD4 has, all found in this
        // executable). r_dof_tweak and r_filmUseTweaks make the game take the dvars instead of what the map or the
        // player's state asks for. A dvar that isn't there is left out rather than trusted.
        static float DvarFloat(const char* name, float otherwise)
        {
            const auto dvar = Functions::FindDvar(name);
            return dvar ? dvar->current.value : otherwise;
        }
        static bool DvarBool(const char* name, bool otherwise)
        {
            const auto dvar = Functions::FindDvar(name);
            return dvar ? dvar->current.enabled : otherwise;
        }
        static void SetDvarFloat(const char* name, float value)
        {
            if (const auto dvar = Functions::FindDvar(name))
            {
                dvar->current.value = value;
                dvar->modified = true;
            }
        }
        static void SetDvarBool(const char* name, bool value)
        {
            if (const auto dvar = Functions::FindDvar(name))
            {
                dvar->current.enabled = value;
                dvar->modified = true;
            }
        }
        static glm::vec3 DvarVec3(const char* name, glm::vec3 otherwise)
        {
            const auto dvar = Functions::FindDvar(name);
            return dvar ? glm::vec3(dvar->current.vector[0], dvar->current.vector[1], dvar->current.vector[2])
                        : otherwise;
        }
        static void SetDvarVec3(const char* name, const glm::vec3& value)
        {
            if (const auto dvar = Functions::FindDvar(name))
            {
                for (int i = 0; i < 3; ++i)
                    dvar->current.vector[i] = value[i];
                dvar->modified = true;
            }
        }

        Types::DoF GetDof() final
        {
            Types::DoF dof{};
            dof.enabled = DvarBool("r_dof_tweak", false) && DvarBool("r_dof_enable", false);
            dof.farBlur = DvarFloat("r_dof_farBlur", 1.8f);
            dof.farStart = DvarFloat("r_dof_farStart", 1000.0f);
            dof.farEnd = DvarFloat("r_dof_farEnd", 7000.0f);
            dof.nearBlur = DvarFloat("r_dof_nearBlur", 6.0f);
            dof.nearStart = DvarFloat("r_dof_nearStart", 10.0f);
            dof.nearEnd = DvarFloat("r_dof_nearEnd", 60.0f);
            dof.bias = DvarFloat("r_dof_bias", 0.5f);
            return dof;
        }

        Types::Filmtweaks GetFilmtweaks() final
        {
            Types::Filmtweaks filmtweaks{};
            filmtweaks.enabled = DvarBool("r_filmUseTweaks", false) && DvarBool("r_filmTweakEnable", false);
            filmtweaks.brightness = DvarFloat("r_filmTweakBrightness", 0.0f);
            filmtweaks.contrast = DvarFloat("r_filmTweakContrast", 1.4f);
            filmtweaks.desaturation = DvarFloat("r_filmTweakDesaturation", 0.2f);
            filmtweaks.tintLight = DvarVec3("r_filmTweakLightTint", glm::vec3(1.1f, 1.05f, 0.85f));
            filmtweaks.tintDark = DvarVec3("r_filmTweakDarkTint", glm::vec3(0.7f, 0.85f, 1.0f));
            filmtweaks.invert = DvarBool("r_filmTweakInvert", false);
            return filmtweaks;
        }

        Types::HudInfo GetHudInfo() final
        {
            Types::HudInfo hudInfo{};
            hudInfo.show2DElements = DvarBool("cg_draw2D", true);
            hudInfo.showPlayerHUD = !DvarBool("ui_hud_hardcore", false);
            hudInfo.showShellshock = DvarBool("cg_drawShellshock", true);
            hudInfo.showCrosshair = DvarBool("cg_drawCrosshair", true);
            return FillHudDefaults(hudInfo);
        }

        // what the module can't turn off yet is reported shown
        static Types::HudInfo FillHudDefaults(Types::HudInfo hudInfo)
        {
            hudInfo.showScore = true;
            hudInfo.showIconsAndText = true;
            hudInfo.showBloodOverlay = true;
            hudInfo.showKillfeed = true;
            hudInfo.killfeedTeam1Color = glm::vec3(1.0f);
            hudInfo.killfeedTeam2Color = glm::vec3(1.0f);
            return hudInfo;
        }

        void SetSun(Types::Sun sun) final
        {
            Hooks::SetSun(sun);
        }

        std::optional<Types::Fog> GetMapFog() final
        {
            return Hooks::GetMapFog();
        }

        void SetFog(std::optional<Types::Fog> fog) final
        {
            Hooks::SetFog(fog);
        }

        void SetDof(Types::DoF dof) final
        {
            SetDvarBool("r_dof_tweak", dof.enabled);
            SetDvarBool("r_dof_enable", dof.enabled);
            SetDvarFloat("r_dof_farBlur", dof.farBlur);
            SetDvarFloat("r_dof_farStart", dof.farStart);
            SetDvarFloat("r_dof_farEnd", dof.farEnd);
            SetDvarFloat("r_dof_nearBlur", dof.nearBlur);
            SetDvarFloat("r_dof_nearStart", dof.nearStart);
            SetDvarFloat("r_dof_nearEnd", dof.nearEnd);
            SetDvarFloat("r_dof_bias", dof.bias);
        }

        void SetFilmtweaks(Types::Filmtweaks filmtweaks) final
        {
            SetDvarBool("r_filmUseTweaks", filmtweaks.enabled);
            SetDvarBool("r_filmTweakEnable", filmtweaks.enabled);
            SetDvarFloat("r_filmTweakBrightness", filmtweaks.brightness);
            SetDvarFloat("r_filmTweakContrast", filmtweaks.contrast);
            SetDvarFloat("r_filmTweakDesaturation", filmtweaks.desaturation);
            SetDvarVec3("r_filmTweakLightTint", filmtweaks.tintLight);
            SetDvarVec3("r_filmTweakDarkTint", filmtweaks.tintDark);
            SetDvarBool("r_filmTweakInvert", filmtweaks.invert);
        }

        // The whole HUD stays off in the editor's own cameras (Hooks::OnCameraChanged), whatever is ticked here
        void SetHudInfo(Types::HudInfo hudInfo) final
        {
            const bool modCamera = Components::CameraManager::Get().GetActiveCamera()->IsModControlledCameraMode();
            SetDvarBool("cg_draw2D", hudInfo.show2DElements && !modCamera);
            SetDvarBool("ui_hud_hardcore", !hudInfo.showPlayerHUD);
            SetDvarBool("cg_drawShellshock", hudInfo.showShellshock);
            SetDvarBool("cg_drawCrosshair", hudInfo.showCrosshair);
        }

        bool HasKillfeedColors() final
        {
            return false;
        }

        // ---- entities and bones (later milestones) -----------------------------------------------------------------

        // centity_s: cpose_t (0x6C), the state before (0x70), then the entity's state now (0x100) and whether it is
        // in the snapshot
        static constexpr std::size_t MAX_ENTITIES = 2048;
#ifdef _WIN64
        // (upstream's Structs.hpp for the 64-bit game: cgEntity_s is 0x220 bytes, its state now at 0xE8)
        static constexpr std::uintptr_t ENTITY_SIZE = 0x220;
        static constexpr std::uintptr_t ENTITY_STATE = 0xE8;
#else
        static constexpr std::uintptr_t ENTITY_SIZE = 0x204;
        static constexpr std::uintptr_t ENTITY_STATE = 0xDC;
#endif
        static constexpr std::uintptr_t ENTITY_TYPE = ENTITY_STATE + 0x4;
        static constexpr std::uintptr_t ENTITY_CLIENT_NUM = ENTITY_STATE + 0x94;
        static constexpr std::uintptr_t ENTITY_NEXT_VALID = ENTITY_STATE + 0x100;
        static constexpr std::int32_t ET_PLAYER = 1;
        static constexpr std::int32_t ET_PLAYER_CORPSE = 2;

        // The players and their bodies in the demo's snapshot now, for the bone camera's list
        std::vector<Types::Entity> GetEntities() final
        {
            std::vector<Types::Entity> entities;
            if (!Demo::IsActive() || !Addresses::Ported::Scene)
                return entities;

            for (std::size_t i = 0; i < MAX_ENTITIES; ++i)
            {
                const auto entity = Addresses::Entities + i * ENTITY_SIZE;
                if (!*reinterpret_cast<const char*>(entity + ENTITY_NEXT_VALID))
                    continue;
                const auto type = *reinterpret_cast<const std::int32_t*>(entity + ENTITY_TYPE);
                if (type != ET_PLAYER && type != ET_PLAYER_CORPSE)
                    continue;

                Types::Entity found{};
                found.id = static_cast<std::int32_t>(i);
                found.type = type == ET_PLAYER ? Types::EntityType::Player : Types::EntityType::Corpse;
                found.clientNum = *reinterpret_cast<const std::int32_t*>(entity + ENTITY_CLIENT_NUM);
                found.isValid = true;
                entities.push_back(found);
            }
            return entities;
        }

        // Where a bone of an entity's model is in the world, by the game's own function. On the game's main thread
        // only (the editor's frames run on it), inside a frame, as the game works bones out as they are asked for.
        // Two cameras made up from bones, for the shots the owner asked for (2026-11-22): the bare bones put the
        // camera inside the model (the eyes' bone is under the ghillie's hat, which filled the picture), and the
        // muzzle's shows none of the gun. Each is a bone with a place of its own in that bone's space (forward, left,
        // up, in the game's units); the editor's Offset and Rotation still move it from there.
        struct MadeUpBone
        {
            const char* name;
            const char* bone;
            glm::vec3 offset;
            bool facesBack;  // turned half round, to look back along the bone
            glm::vec3 rotation{0.0f};  // then pitch, yaw and roll from there, in degrees (as the editor's Rotation)
        };
        static constexpr std::array<MadeUpBone, 2> MADE_UP_BONES = {{
            // On the barrel at the muzzle, a little above it, turned round to look back along the gun at the player
            // holding it (the owner's choice, 2026-11-23: "facing the player")
            // (placed by the owner in the game, 2026-11-23: beside the barrel some way behind the muzzle. Their saved
            // offset was 12.8 -5.8 -1.8 from the first guess of 2 0 2.5, in the turned-round axes.)
            {"Barrel cam", "tag_flash", {-10.8f, 5.8f, 0.7f}, true},
            // A helmet camera: on top of the head, forward of the hat's brim, looking where the player looks
            // (placed by the owner in the game, 2026-11-23, on j_head: its saved offset and rotation, as they are)
            {"Head cam", "j_head", {2.5f, 4.8f, 0.0f}, false, {0.5f, 67.0f, 90.0f}},
        }};

        Types::BoneData GetBoneData(int32_t entityId, const std::string& name) final
        {
            for (const auto& madeUp : MADE_UP_BONES)
            {
                if (name != madeUp.name)
                    continue;
                auto bone = GetBoneData(entityId, std::string(madeUp.bone));
                if (bone.id == -1)
                    return bone;
                bone.position += bone.rotation * madeUp.offset;
                if (madeUp.facesBack)
                {
                    // (the axes are the bone's forward, left and up: forward and left turn round, up stays)
                    bone.rotation[0] = -bone.rotation[0];
                    bone.rotation[1] = -bone.rotation[1];
                }
                if (madeUp.rotation != glm::vec3(0.0f))
                    bone.rotation = bone.rotation * Components::BoneCameraLogic::AnglesToAxes(madeUp.rotation);
                return bone;
            }
            Types::BoneData none{};
            none.id = -1;
            if (!Demo::IsActive() || entityId < 0 || static_cast<std::size_t>(entityId) >= MAX_ENTITIES ||
                !Hooks::EditorRunsOnThisThread() || !Addresses::Ported::Scene)
                return none;

            const auto entity = Addresses::Entities + static_cast<std::size_t>(entityId) * ENTITY_SIZE;
            if (!*reinterpret_cast<const char*>(entity + ENTITY_NEXT_VALID))
                return none;

            using Com_GetClientDObj_t = void*(__cdecl*)(std::int32_t handle, std::int32_t localClientNum);
            using SL_FindString_t = std::uint32_t(__cdecl*)(const char* name);
            using DObjGetBoneIndex_t = std::int32_t(__cdecl*)(const void* dobj, std::uint32_t name, std::uint8_t* index);
            using CG_DObjGetWorldBoneMatrix_t = bool(__cdecl*)(void* entity, void* dobj, std::int32_t boneIndex,
                                                               float* axis, float* origin);

            const auto dobj = reinterpret_cast<Com_GetClientDObj_t>(Addresses::Com_GetClientDObj)(entityId, 0);
            if (!dobj)
                return none;
            const auto boneName = reinterpret_cast<SL_FindString_t>(Addresses::SL_FindString)(name.c_str());
            if (!boneName)
                return none;
            // (254: no bone to try first)
            std::uint8_t boneIndex = 254;
            if (!reinterpret_cast<DObjGetBoneIndex_t>(Addresses::DObjGetBoneIndex)(dobj, boneName, &boneIndex))
                return none;

            float axis[9]{};
            float origin[3]{};
            (void)sizeof(CG_DObjGetWorldBoneMatrix_t);
            if (!Functions::GetWorldBoneMatrix(reinterpret_cast<void*>(entity), dobj, boneIndex, axis, origin))
                return none;

            static bool told = false;
            if (!std::exchange(told, true))
                LOG_INFO("IW4 bones: entity {} bone {} (index {}) is at {:.0f} {:.0f} {:.0f}", entityId, name,
                         boneIndex, origin[0], origin[1], origin[2]);

            Types::BoneData bone{};
            bone.id = boneIndex;
            bone.position = glm::make_vec3(origin);
            bone.rotation = glm::make_mat3(axis);
            return bone;
        }

        constexpr std::vector<std::string> GetSupportedBoneNames() final
        {
            return {
                "Barrel cam",    "Head cam",        "tag_eye",
                "tag_weapon",    "tag_weapon_left", "tag_weapon_right", "tag_flash",     "tag_clip",
                "tag_brass",     "j_head",          "j_mainroot",       "j_wrist_le",    "j_wrist_ri",
                "j_shoulder_le", "j_shoulder_ri",   "j_ankle_le",       "j_ankle_ri",    "tag_origin",
            };
        }

       private:
        // why the last PlayDemo sent the game no demo command, empty when it sent one
        std::string playDemoError;
    };
}  // namespace IWXMVM::IW4
