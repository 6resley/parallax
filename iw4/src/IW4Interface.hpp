#pragma once
#include "StdInclude.hpp"
#include "GameInterface.hpp"
#include "Events.hpp"
#include "Mod.hpp"

#include "Addresses.hpp"
#include "Binary.hpp"
#include "Functions.hpp"
#include "Structures.hpp"

// Modern Warfare 2 (2009) multiplayer on the IW4x client.
//
// Milestone 2: the mod loads into iw4x.exe and shows its menu. Nothing of the game is hooked beyond what core hooks
// itself (Direct3D 9 and the window procedure), every feature is reported unsupported, and a demo that plays is
// reported as a game rather than a demo, so that core starts none of the demo machinery (cameras, timeline,
// rewinding) the module has nothing behind yet. Milestone 3 adds the camera and demo playback.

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
            LOG_INFO("IW4: no game hooks or patches yet (milestone 2)");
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

            LOG_INFO("IW4: event listeners set up (offline guard, state log)");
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

        uintptr_t GetWndProc() final
        {
            return Addresses::MainWndProc;
        }

        // Not yet: the game keeps reading the mouse while the editor has it. At the menu both see the cursor, which
        // is enough to click through the editor; in a match the game re-centres it (milestone 3 stops that).
        void SetMouseMode(Types::MouseMode mode) final
        {
            static std::optional<Types::MouseMode> last;
            if (last != mode)
            {
                LOG_DEBUG("IW4: mouse mode {} asked for (not applied to the game yet)",
                          mode == Types::MouseMode::Capture ? "Capture" : "Passthrough");
                last = mode;
            }
        }

        // Core restarts the renderer after hooking Direct3D 9 so that the game makes its device again through core's
        // hooks, for the depth buffer. Nothing uses the depth buffer yet, and the menu needs no restart.
        void Vid_Restart() final
        {
            LOG_DEBUG("IW4: vid_restart asked for and skipped");
        }

        // ---- game state --------------------------------------------------------------------------------------------

        // A demo is reported as a game for now (see the top of the file)
        Types::GameState GetGameState() final
        {
            const auto connectionState = Structures::GetClientUIActive()->connectionState;
            return connectionState == Structures::CA_ACTIVE ? Types::GameState::InGame : Types::GameState::MainMenu;
        }

        bool IsPlayingDemo() final
        {
            return false;
        }

        bool IsConsoleOpen() final
        {
            return (Structures::GetClientUIActive()->keyCatchers & Structures::KEYCATCH_CONSOLE) != 0;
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

        // ---- demos (milestone 3) -----------------------------------------------------------------------------------

        // IW4x keeps the player's demos in userraw\demos
        std::string_view GetDemoExtension() final
        {
            return {".dm_13"};
        }

        Types::DemoInfo GetDemoInfo() final
        {
            return Types::DemoInfo{};
        }

        void PlayDemo(std::filesystem::path demoPath) final
        {
            LOG_WARN("IW4: asked to play {}, which this build can't yet", demoPath.string());
        }

        std::string GetPlayDemoError() final
        {
            return "IW4iris can't play demos yet (that comes with the next milestone)";
        }

        bool CanRewind() final
        {
            return false;
        }

        void ExecuteNewServerCommands() final
        {
        }

        void CL_FirstSnapshot() final
        {
        }

        void ResetClientData(int) final
        {
        }

        // Scratch memory, never the game's: core's rewinding and skipping write through these addresses, and the
        // module has none of the game's to give yet (CanRewind is false)
        Types::PlaybackData GetPlaybackDataAddresses() const final
        {
            static std::int32_t scratch[16]{};
            const auto at = [](std::size_t i) { return reinterpret_cast<uintptr_t>(&scratch[i]); };

            Types::PlaybackData data{};
            data.cl = {at(0), at(1), at(2), at(3)};
            data.clc = {at(4), at(5), {at(6), 0}, 0};
            data.cgs = {at(7)};
            data.cls = {at(8)};
            data.s_compassActors = {at(9), 0};
            data.teamChatMsgs = {at(10), 0};
            data.cg_entities = {at(11), 0};
            data.clientInfo = {at(12), 0};
            data.gameState = {at(13), 0};
            data.killfeed = 0;
            return data;
        }

        // ---- visuals (later milestones) ----------------------------------------------------------------------------

        Types::Features GetSupportedFeatures() final
        {
            return Types::Features_None;
        }

        void SetFov(float) final
        {
        }

        Types::Sun GetSun() final
        {
            Types::Sun sun{};
            sun.color = glm::vec3(1.0f);
            sun.direction = glm::vec3(0.0f, 0.0f, 1.0f);
            sun.brightness = 1.0f;
            return sun;
        }

        Types::DoF GetDof() final
        {
            return Types::DoF{};
        }

        Types::Filmtweaks GetFilmtweaks() final
        {
            Types::Filmtweaks filmtweaks{};
            filmtweaks.contrast = 1.0f;
            filmtweaks.tintLight = glm::vec3(1.0f);
            filmtweaks.tintDark = glm::vec3(1.0f);
            return filmtweaks;
        }

        Types::HudInfo GetHudInfo() final
        {
            Types::HudInfo hudInfo{};
            hudInfo.show2DElements = true;
            hudInfo.showPlayerHUD = true;
            hudInfo.showShellshock = true;
            hudInfo.showCrosshair = true;
            hudInfo.showScore = true;
            hudInfo.showIconsAndText = true;
            hudInfo.showBloodOverlay = true;
            hudInfo.showKillfeed = true;
            hudInfo.killfeedTeam1Color = glm::vec3(1.0f);
            hudInfo.killfeedTeam2Color = glm::vec3(1.0f);
            return hudInfo;
        }

        void SetSun(Types::Sun) final
        {
        }

        void SetDof(Types::DoF) final
        {
        }

        void SetFilmtweaks(Types::Filmtweaks) final
        {
        }

        void SetHudInfo(Types::HudInfo) final
        {
        }

        bool HasKillfeedColors() final
        {
            return false;
        }

        // ---- entities and bones (later milestones) -----------------------------------------------------------------

        std::vector<Types::Entity> GetEntities() final
        {
            return {};
        }

        Types::BoneData GetBoneData(int32_t, const std::string&) final
        {
            Types::BoneData bone{};
            bone.id = -1;
            return bone;
        }

        constexpr std::vector<std::string> GetSupportedBoneNames() final
        {
            return {};
        }
    };
}  // namespace IWXMVM::IW4
