#include "StdInclude.hpp"
#include "Demo.hpp"

#include "Events.hpp"
#include "Utilities/PathUtils.hpp"
#include "nlohmann/json.hpp"

#include "Functions.hpp"
#include "Structures.hpp"

namespace IWXMVM::IW4::Demo
{
    namespace
    {
        constexpr std::string_view DEMO_EXTENSION = ".dm_13";
        // the length taken for a demo whose length can't be told (no .json beside it), so the timeline has an end
        constexpr std::uint32_t UNKNOWN_LENGTH = 30 * 60 * 1000;

        // main thread only
        bool wasPlaying = false;
        bool boundsKnown = false;
        std::int32_t startTime = 0;

        // any thread
        std::atomic<bool> active = false;
        std::atomic<std::uint32_t> gameTick = 0;
        std::atomic<std::uint32_t> endTick = 0;
        std::mutex mutex;
        std::string name;
        std::string path;

        // The file of the demo the game plays, by the name the game has for it (clc.demoName), which the "demo"
        // command was given: without the folder and, as recorded by IW4x, without the extension
        std::filesystem::path FindFile(const std::string& demoName)
        {
            auto fileName = std::filesystem::path(demoName).filename().string();
            if (!fileName.ends_with(DEMO_EXTENSION))
                fileName += DEMO_EXTENSION;

            for (const auto& folder : GetDemoFolders())
            {
                // (the name may have folders of its own, as "demo IWXTMP/name" would)
                for (const auto& candidate : {folder / (demoName + std::string(DEMO_EXTENSION)), folder / demoName,
                                              folder / fileName})
                {
                    std::error_code ignored;
                    if (std::filesystem::is_regular_file(candidate, ignored))
                        return candidate;
                }
            }
            return {};
        }

        // IW4x writes <demo>.dm_13.json beside each demo it records, with its length in milliseconds
        std::optional<std::uint32_t> ReadLength(const std::filesystem::path& demoFile)
        {
            auto metadata = demoFile;
            metadata += ".json";
            try
            {
                std::ifstream stream(metadata);
                if (!stream)
                    return std::nullopt;
                const auto json = nlohmann::json::parse(stream);
                if (const auto length = json.find("length"); length != json.end() && length->is_number())
                    return static_cast<std::uint32_t>(std::max<std::int64_t>(length->get<std::int64_t>(), 0));
            }
            catch (const std::exception& e)
            {
                LOG_WARN("IW4 demo: couldn't read {}: {}", metadata.string(), e.what());
            }
            return std::nullopt;
        }

        void OnStarted()
        {
            const auto connection = Structures::GetClientConnection();
            LOG_INFO("IW4 demo: the game started playing \"{}\"",
                     std::string(connection->demoName, strnlen(connection->demoName, sizeof(connection->demoName))));

            boundsKnown = false;
            active = false;
            gameTick = 0;
            endTick = 0;
            {
                std::lock_guard lock(mutex);
                name.clear();
                path.clear();
            }

            Events::Invoke(EventType::PreDemoLoad);
            Events::Invoke(EventType::PostDemoLoad);
        }

        void OnFirstSnapshot()
        {
            const auto connection = Structures::GetClientConnection();
            const std::string demoName(connection->demoName, strnlen(connection->demoName, sizeof(connection->demoName)));

            startTime = Structures::GetSnapServerTime();
            const auto file = FindFile(demoName);
            const auto length = file.empty() ? std::nullopt : ReadLength(file);

            {
                std::lock_guard lock(mutex);
                name = std::filesystem::path(demoName).filename().string();
                path = file.string();
            }
            endTick = std::max<std::uint32_t>(length.value_or(UNKNOWN_LENGTH), 1);
            gameTick = 0;
            boundsKnown = true;
            active = true;

            if (file.empty())
                LOG_WARN("IW4 demo: \"{}\" plays, but its file wasn't found in the demo folders", demoName);
            if (length)
                LOG_INFO("IW4 demo: \"{}\" is in the game at server time {}, {} ms long ({})", demoName, startTime,
                         *length, file.string());
            else
                LOG_WARN("IW4 demo: \"{}\" is in the game at server time {}; its length isn't known (no .json beside "
                         "it), so the timeline is given {} minutes",
                         demoName, startTime, UNKNOWN_LENGTH / 60000);

            Events::Invoke(EventType::OnDemoBoundsDetermined);
        }

        void OnEnded()
        {
            LOG_INFO("IW4 demo: the demo ended at tick {} of {}", gameTick.load(), endTick.load());
            boundsKnown = false;
            active = false;
            gameTick = 0;
            endTick = 0;
            std::lock_guard lock(mutex);
            name.clear();
            path.clear();
        }
    }  // namespace

    std::vector<std::filesystem::path> GetDemoFolders()
    {
        const auto game = std::filesystem::path(PathUtils::GetCurrentGameDirectory());
        std::vector<std::filesystem::path> folders{game / "userraw" / "demos"};
        if (const auto fs_game = Functions::FindDvar("fs_game");
            fs_game && fs_game->current.string && *fs_game->current.string)
        {
            folders.push_back(game / fs_game->current.string / "demos");
        }
        folders.push_back(game / "main" / "demos");
        return folders;
    }

    void OnMainThreadFrame()
    {
        const bool playing = Structures::GetClientConnection()->demoplaying != 0;
        if (playing && !wasPlaying)
            OnStarted();
        else if (!playing && wasPlaying)
            OnEnded();
        wasPlaying = playing;

        if (!playing)
            return;

        const bool inGame = Structures::GetClientUIActive()->connectionState == Structures::CA_ACTIVE;
        if (!boundsKnown)
        {
            if (inGame && Structures::GetSnapServerTime() > 0)
                OnFirstSnapshot();
            return;
        }

        // (the demo's own disconnect at its end, before demoplaying goes)
        if (!inGame)
            return;

        const auto serverTime = Structures::GetServerTime();
        if (serverTime >= startTime)
        {
            const auto tick = static_cast<std::uint32_t>(serverTime - startTime);
            // a demo that turns out longer than its file said: the timeline's end moves on with it
            if (tick >= endTick.load())
                endTick = tick + 1;
            gameTick = tick;
        }

        // the demo's clock, logged every ten seconds of it, for checking it against what is on the screen
        static std::uint32_t lastLogged = ~0u;
        if (const auto tenSeconds = gameTick.load() / 10000; tenSeconds != lastLogged)
        {
            lastLogged = tenSeconds;
            LOG_DEBUG("IW4 demo: tick {} of {} (server time {}, snapshot {})", gameTick.load(), endTick.load(),
                      serverTime, Structures::GetSnapServerTime());
        }
    }

    bool IsActive()
    {
        return active;
    }

    Types::DemoInfo GetInfo()
    {
        Types::DemoInfo info{};
        if (!active)
            return info;

        {
            std::lock_guard lock(mutex);
            info.name = name;
            info.path = path;
        }
        info.gameTick = gameTick;
        info.endTick = endTick;
        return info;
    }
}  // namespace IWXMVM::IW4::Demo
