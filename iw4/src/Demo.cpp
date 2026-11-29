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
        std::atomic<bool> readByCore = false;
        std::atomic<std::uint32_t> gameTick = 0;
        std::atomic<std::uint32_t> endTick = 0;
        std::mutex mutex;
        std::string name;
        std::string path;
        // a demo to play once the game has left the one it was in (Start), and the frames to wait at the menu first
        std::string pendingDemo;
        int pendingFrames = 0;
        constexpr int FRAMES_AT_MENU = 45;

        std::string GetGameDemoName()
        {
            const auto connection = Structures::GetClientConnection();
            return std::string(connection->demoName, strnlen(connection->demoName, sizeof(connection->demoName)));
        }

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

        void Clear()
        {
            boundsKnown = false;
            active = false;
            readByCore = false;
            gameTick = 0;
            endTick = 0;
            std::lock_guard lock(mutex);
            name.clear();
            path.clear();
        }

        // The game says a demo plays: its name is known and its file is found, before the game has read any of it
        // when the demo command was seen (fromCommand), which is when core may read the file in the game's place.
        void OnStarted(bool fromCommand)
        {
            const auto demoName = GetGameDemoName();
            const auto file = FindFile(demoName);
            const auto length = file.empty() ? std::nullopt : ReadLength(file);

            Clear();
            {
                std::lock_guard lock(mutex);
                name = std::filesystem::path(demoName).filename().string();
                path = file.string();
            }
            endTick = std::max<std::uint32_t>(length.value_or(UNKNOWN_LENGTH), 1);
            readByCore = fromCommand && !file.empty();
            wasPlaying = true;

            if (file.empty())
                LOG_WARN("IW4 demo: \"{}\" plays, but its file wasn't found in the demo folders: it can't be rewound",
                         demoName);
            else if (!fromCommand)
                LOG_WARN("IW4 demo: \"{}\" was playing already when the mod came to it: it can't be rewound (play it "
                         "again for that)",
                         demoName);
            if (length)
                LOG_INFO("IW4 demo: \"{}\" starts, {} ms long ({})", demoName, *length, file.string());
            else
                LOG_WARN("IW4 demo: \"{}\" starts; its length isn't known (no .json beside it), so the timeline is "
                         "given {} minutes",
                         demoName, UNKNOWN_LENGTH / 60000);
        }

        void OnFirstSnapshot()
        {
            startTime = Structures::GetSnapServerTime();
            gameTick = 0;
            boundsKnown = true;
            active = true;

            LOG_INFO("IW4 demo: in the game at server time {}", startTime);
            Events::Invoke(EventType::OnDemoBoundsDetermined);
        }

        void OnEnded()
        {
            LOG_INFO("IW4 demo: the demo ended at tick {} of {}", gameTick.load(), endTick.load());
            Clear();
            wasPlaying = false;
        }
    }  // namespace

    std::vector<std::filesystem::path> GetDemoFolders()
    {
        const auto game = std::filesystem::path(PathUtils::GetCurrentGameDirectory());
        std::vector<std::filesystem::path> folders{game / "userraw" / "demos"};
        if (const auto fsGame = Functions::GetLoadedFsGame(); !fsGame.empty())
            folders.push_back(game / fsGame / "demos");
        folders.push_back(game / "main" / "demos");
        return folders;
    }

    std::string GetFsGameOf(const std::filesystem::path& demoPath)
    {
        // <game>\mods\<name>\demos\<demo>
        std::error_code ignored;
        const auto demos = std::filesystem::weakly_canonical(demoPath.parent_path(), ignored);
        const auto mods = std::filesystem::weakly_canonical(
            std::filesystem::path(PathUtils::GetCurrentGameDirectory()) / "mods", ignored);
        if (_stricmp(demos.filename().string().c_str(), "demos") != 0 || !demos.has_parent_path())
            return {};
        const auto mod = demos.parent_path();
        if (!mod.has_parent_path() || _stricmp(mod.parent_path().string().c_str(), mods.string().c_str()) != 0)
            return {};
        return "mods/" + mod.filename().string();
    }

    void Start(const std::string& demo)
    {
        if (demo.empty() || demo.find_first_of("\"\n\r;") != std::string::npos)
        {
            LOG_WARN("IW4 demo: \"{}\" isn't a name the demo command can be given", demo);
            return;
        }
        if (!Structures::GetClientConnection()->demoplaying)
        {
            Functions::Cbuf_AddText(std::format("demo \"{}\"", demo));
            return;
        }
        {
            std::lock_guard lock(mutex);
            pendingDemo = demo;
            pendingFrames = FRAMES_AT_MENU;
        }
        LOG_INFO("IW4 demo: leaving the demo that plays first, then playing \"{}\" from the menu", demo);
        Functions::Cbuf_AddText("disconnect");
    }

    void BeforeDemoCommand()
    {
        // core lets go of the demo before (its file, its keyframes, its rewind point)
        Events::Invoke(EventType::PreDemoLoad);
    }

    void AfterDemoCommand()
    {
        // (the command printed its usage, or refused: nothing new plays)
        if (!Structures::GetClientConnection()->demoplaying)
        {
            if (wasPlaying)
                OnEnded();
            return;
        }

        OnStarted(true);
        Events::Invoke(EventType::PostDemoLoad);
    }

    void OnMainThreadFrame()
    {
        const bool playing = Structures::GetClientConnection()->demoplaying != 0;
        // a demo waiting for the game to be back at its menu (Start)
        if (!playing && Structures::GetClientUIActive()->connectionState == Structures::CA_DISCONNECTED)
        {
            std::string demo;
            {
                std::lock_guard lock(mutex);
                if (!pendingDemo.empty() && --pendingFrames <= 0)
                    demo = std::exchange(pendingDemo, {});
            }
            if (!demo.empty())
                Functions::Cbuf_AddText(std::format("demo \"{}\"", demo));
        }
        if (playing && !wasPlaying)
        {
            // a demo the command hook didn't see start: one that played already as the mod was loaded. Core doesn't
            // read such a one, so it couldn't be rewound, its ticks would count from where the mod came to it, and
            // going to its end would end it: it is played again from its start, once, as its "demo" command did
            // (seen 2026-11-26: no rewinding, and a skip towards the timeline's end dropped out to the menu)
            static std::string restarted;
            if (const auto demoName = GetGameDemoName();
                restarted != demoName && !demoName.empty() && !FindFile(demoName).empty() &&
                demoName.find_first_of("\"\n\r;") == std::string::npos)
            {
                restarted = demoName;
                LOG_WARN("IW4 demo: \"{}\" was playing already when the mod came to it: playing it again from its "
                         "start, so it can be rewound",
                         demoName);
                Start(demoName);
                return;
            }
            Events::Invoke(EventType::PreDemoLoad);
            OnStarted(false);
            Events::Invoke(EventType::PostDemoLoad);
        }
        else if (!playing && wasPlaying)
        {
            OnEnded();
        }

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

        // (during a rewind the clock is 0 for a moment: the tick stays where it was until the demo is back)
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

    bool IsReadByCore()
    {
        return readByCore;
    }

    Types::DemoInfo GetInfo()
    {
        Types::DemoInfo info{};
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
