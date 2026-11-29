#include "StdInclude.hpp"
#include "Props.hpp"

#include "Mod.hpp"
#include "Components/CameraManager.hpp"
#include "Components/Playback.hpp"
#include "UI/Commands.hpp"
#include "UI/UIManager.hpp"

#include "Functions.hpp"
#include "Structures.hpp"

#include <filesystem>
#include <fstream>

// The 64-bit game (IW4x r5444) has none of the scene yet: Props.cpp (props, actors, effects) is built for the 32-bit
// game's addresses and structures alone, and is left out of the 64-bit build until they are found there
// (Addresses::Ported::Scene). This stands in for it, with the part of its test file that needs none of the scene.

#ifdef _WIN64
namespace IWXMVM::IW4::Props
{
    namespace
    {
        // For testing without anyone at the game: a file "iris\add-actor.txt" in the game's folder, a command in its
        // first line, as Props.cpp reads it for the 32-bit game: "play", "pause", "seek <tick>", "tab
        // demo|camera|look|scene|record", "cmd <console command>", "run <editor command>", "cam <x> <y> <z> <tx> <ty>
        // <tz>" (the free camera at a point looking at another), "where" (the camera's place and the demo's tick).
        void CheckTestFile()
        {
            static int framesUntilCheck = 0;
            if (--framesUntilCheck > 0)
                return;
            framesUntilCheck = 30;

            char exe[MAX_PATH]{};
            GetModuleFileNameA(nullptr, exe, MAX_PATH);
            const auto file = std::filesystem::path(exe).parent_path() / "iris" / "add-actor.txt";
            std::error_code error;
            if (!std::filesystem::exists(file, error))
                return;
            std::string body;
            {
                std::ifstream stream(file);
                std::getline(stream, body);
            }
            std::filesystem::remove(file, error);
            while (!body.empty() && std::isspace(static_cast<unsigned char>(body.back())))
                body.pop_back();

            if (body == "play" || body == "pause")
            {
                if (Components::Playback::IsPaused() == (body == "play"))
                    Components::Playback::TogglePaused();
                LOG_INFO("IW4 actors: add-actor.txt: {} at tick {}", body, Components::Playback::GetActorTick());
            }
            else if (body.starts_with("seek "))
            {
                Components::Playback::SeekTimeline(std::atoll(body.c_str() + 5));
                LOG_INFO("IW4 actors: add-actor.txt: seeking to tick {}", body.substr(5));
            }
            else if (body.starts_with("cmd "))
            {
                Functions::Cbuf_AddText(body.substr(4));
                LOG_INFO("IW4 actors: add-actor.txt: console command \"{}\"", body.substr(4));
            }
            else if (body.starts_with("tab "))
            {
                constexpr std::array NAMES{"demo", "camera", "look", "scene", "record"};
                for (std::size_t i = 0; i < NAMES.size(); ++i)
                    if (body.substr(4) == NAMES[i])
                        UI::UIManager::Get().SelectTab(static_cast<UI::Tab>(i),
                                                       i == 3 ? UI::Page::Actors : UI::Page::None);
                LOG_INFO("IW4 actors: add-actor.txt: {}", body);
            }
            else if (body.starts_with("run "))
            {
                LOG_INFO("IW4 actors: add-actor.txt: {}: {}", body, UI::Commands::Run(body.substr(4)));
            }
            else if (body.starts_with("cam "))
            {
                glm::vec3 from{}, to{};
                std::istringstream words(body.substr(4));
                words >> from.x >> from.y >> from.z >> to.x >> to.y >> to.z;
                auto& cameras = Components::CameraManager::Get();
                cameras.SetActiveCamera(Components::Camera::Mode::Free);
                auto& camera = cameras.GetCamera(Components::Camera::Mode::Free);
                camera->GetPosition() = from;
                camera->SetForwardVector(glm::normalize(to - from));
                LOG_INFO("IW4 actors: add-actor.txt: the free camera is at {:.0f} {:.0f} {:.0f} looking at {:.0f} {:.0f} "
                         "{:.0f}",
                         from.x, from.y, from.z, to.x, to.y, to.z);
            }
            else if (body == "where")
            {
                const auto& camera = Components::CameraManager::Get().GetActiveCamera();
                const auto refdef = Structures::GetRefdef();
                LOG_INFO("IW4 actors: add-actor.txt: where: tick {}, camera mode {} at {:.0f} {:.0f} {:.0f}; the game's "
                         "view is {}x{} at {:.0f} {:.0f} {:.0f}, tan half fov {:.3f} {:.3f}",
                         Components::Playback::GetActorTick(), static_cast<int>(camera->GetMode()),
                         camera->GetPosition().x, camera->GetPosition().y, camera->GetPosition().z, refdef->width,
                         refdef->height, refdef->view.org[0], refdef->view.org[1], refdef->view.org[2],
                         refdef->view.tanHalfFovX, refdef->view.tanHalfFovY);
            }
            else
            {
                LOG_WARN("IW4 actors: add-actor.txt: \"{}\" isn't a command of the 64-bit build yet", body);
            }
        }
    }  // namespace

    void Initialize()
    {
    }

    void OnView()
    {
    }

    void OnMainThreadFrame(bool demoActive)
    {
        if (demoActive)
            CheckTestFile();
    }

    void RequestPack(const std::string& name)
    {
        LOG_WARN("IW4 packs: \"{}\" isn't loaded: the scene isn't there for the 64-bit game yet", name);
    }

    void RequestUnload()
    {
    }

    bool IsReleased()
    {
        return true;
    }
}  // namespace IWXMVM::IW4::Props
#endif
