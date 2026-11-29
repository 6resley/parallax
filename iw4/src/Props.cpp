#include "StdInclude.hpp"
#include "Props.hpp"

#include "Events.hpp"
#include "Mod.hpp"
#include "Utilities/MathUtils.hpp"
#include "Components/Actors.hpp"
#include "Components/CameraManager.hpp"
#include "Components/Loadouts.hpp"
#include "Components/Playback.hpp"
#include "Components/Props.hpp"
#include "Components/CaptureManager.hpp"
#include "Components/Rendering.hpp"
#include "Utilities/HookManager.hpp"
#include "UI/UIManager.hpp"
#include "UI/Components/ActorsMenu.hpp"
#include "UI/Components/Timeline.hpp"
#include "UI/Commands.hpp"

#include "Addresses.hpp"
#include "CrashLog.hpp"
#include "Functions.hpp"
#include "Structures.hpp"

#include <filesystem>
#include <fstream>

namespace IWXMVM::IW4::Props
{
    namespace
    {
        // ---- the game's own, as read from its code on 2026-11-23 (see Addresses.hpp) --------------------------------

        struct XModel
        {
            const char* name;
        };
        union XAssetHeader
        {
            XModel* model;
            void* data;
        };
        constexpr std::int32_t ASSET_TYPE_XMODEL = 4;
        // In an XModel: its radius (a float), then its box's middle and half its size (three floats each). From the
        // layout of IW4's XModel as it is commonly documented, not checked against the game's code: only read, and
        // only for the prop library's pictures, where numbers that can't be right are left out
#ifdef _WIN64
        // (the 64-bit game's layouts are the IW4x client's own, from its Structs.hpp at r5444)
        constexpr std::size_t XMODEL_RADIUS = 0x160;
#else
        constexpr std::size_t XMODEL_RADIUS = 0x104;
#endif
        using DB_EnumXAssets_t = void(__cdecl*)(std::int32_t type, void(__cdecl*)(XAssetHeader, void*), void* userdata,
                                                bool overrides);

        struct DObj;
        struct DObjModel_s
        {
            XModel* model;
            std::uint16_t boneName;
            bool ignoreCollision;
        };
        static_assert(sizeof(DObjModel_s) == sizeof(void*) * 2);
        using Com_ClientDObjCreate_t = DObj*(__cdecl*)(DObjModel_s* models, std::uint16_t numModels, void* tree,
                                                       std::int32_t handle, std::int32_t localClientNum);
        using Com_SafeClientDObjFree_t = void(__cdecl*)(std::int32_t handle, std::int32_t localClientNum);
        using Com_GetClientDObj_t = DObj*(__cdecl*)(std::int32_t handle, std::int32_t localClientNum);

        // the start of every client entity (centity_s): where and how its model is drawn
        struct cpose_t
        {
            std::uint16_t lightingHandle;
            std::uint8_t eType;
            std::uint8_t cullIn;
            std::uint32_t usedInScene;
            std::uint8_t isRagdoll;
            std::int32_t ragdollHandle;
            std::int32_t killcamRagdollHandle;
            std::int32_t physObjId;
#ifdef _WIN64
            std::uint8_t more[8];  // (its place is 8 bytes further on in the 64-bit game)
#endif
            float origin[3];
            float angles[3];
        };
#ifdef _WIN64
        static_assert(offsetof(cpose_t, origin) == 0x20 && offsetof(cpose_t, angles) == 0x2C);
        constexpr std::size_t CENTITY_SIZE = 0x220;        // cgEntity_s
        constexpr std::size_t CENTITY_NEXT_VALID = 0x1E8;  // centity_s::nextValid
#else
        static_assert(offsetof(cpose_t, origin) == 0x18 && offsetof(cpose_t, angles) == 0x24);
        constexpr std::size_t CENTITY_SIZE = 0x204;
        constexpr std::size_t CENTITY_NEXT_VALID = 0x1DC;
#endif

        using R_AddDObjToScene_t = void(__cdecl*)(DObj* obj, cpose_t* pose, std::uint32_t entnum,
                                                  std::uint32_t renderFxFlags, float* lightingOrigin,
                                                  float materialTime);

        struct trace_t
        {
            float fraction;
            float normal[3];
            std::uint8_t rest[0x30];  // (0x1C more in the game's; room to spare)
        };
        using CG_LocationalTrace_t = void(__cdecl*)(trace_t* results, const float* start, const float* end,
                                                    std::int32_t passEntityNum, std::int32_t contentMask);
        constexpr std::int32_t ENTITYNUM_NONE = 2047;
        // what a bullet hits (0x2806831 in the game's own calls), without the players' bodies (0x2000000)
        constexpr std::int32_t MASK_SHOT_NO_CHARACTERS = 0x806831;

        // The handles tried for props: client entity numbers far above the ones a multiplayer match uses (the players,
        // then what the map and the match spawn, counted up from 18), each only while the game has neither an entity
        // nor a model object there.
        constexpr std::int32_t FIRST_HANDLE = 1023;
        constexpr std::int32_t LAST_HANDLE = 768;
        // (of the game's 2,048; it stops with an error when none is left)
        constexpr std::int32_t MIN_FREE_MODEL_OBJECTS = 64;
        constexpr std::size_t MAX_PROPS_DRAWN = 64;

        struct Prologue
        {
            const char* name;
            std::uintptr_t address;
            std::array<std::uint8_t, 8> bytes;
        };
        constexpr Prologue PROLOGUES[] = {
            {"Com_ClientDObjCreate", Addresses::Com_ClientDObjCreate, {0x56, 0xE8, 0x0A, 0xBD, 0x1D, 0x00, 0x8B, 0x4C}},
            {"Com_SafeClientDObjFree", Addresses::Com_SafeClientDObjFree,
             {0x8B, 0x44, 0x24, 0x04, 0x56, 0x0F, 0xBF, 0x34}},
            {"R_AddDObjToScene", Addresses::R_AddDObjToScene, {0xD9, 0xEE, 0x83, 0xEC, 0x14, 0xD8, 0x5C, 0x24}},
            {"CG_LocationalTrace", Addresses::CG_LocationalTrace, {0x8B, 0x44, 0x24, 0x14, 0x8B, 0x4C, 0x24, 0x10}},
            {"DB_EnumXAssets", Addresses::DB_EnumXAssets, {0x68, 0x54, 0x8A, 0x6B, 0x01, 0xFF, 0x15, 0x8C}},
            {"R_LinkDObjEntity", Addresses::R_LinkDObjEntity, {0xD9, 0x44, 0x24, 0x10, 0x53, 0x8B, 0x5C, 0x24}},
            {"R_UnlinkEntity", Addresses::R_UnlinkEntity, {0x56, 0x8B, 0x74, 0x24, 0x0C, 0x57, 0x8B, 0x7C}},
        };

        // ---- state (the game's main thread) -------------------------------------------------------------------------

        // whether the game's functions are the ones the addresses are for; props stay off otherwise
        std::optional<bool> supported;
        std::atomic<bool> unloading = false;
        std::atomic<bool> released = true;

        std::map<std::string, XModel*, std::less<>> models;
        bool hasCatalog = false;

        std::uint32_t sceneGeneration = 0;
        bool hasScene = false;
        std::vector<Types::Actor> scene;

        struct Drawn
        {
            std::string model;
            std::int32_t handle = -1;
            DObj* obj = nullptr;
            bool drawn = false;  // this frame
            std::optional<glm::vec3> linkedAt;  // where it is in the map's visibility cells
        };

        using R_LinkDObjEntity_t = void(__cdecl*)(std::int32_t localClientNum, std::uint32_t entnum,
                                                  const float* origin, float radius);
        using R_UnlinkEntity_t = void(__cdecl*)(std::int32_t localClientNum, std::uint32_t entnum);
#ifdef _WIN64
        constexpr std::size_t DOBJ_RADIUS = 0x88;
        constexpr std::size_t DOBJ_NUM_BONES = 0xE;
#else
        constexpr std::size_t DOBJ_RADIUS = 0x7C;
        constexpr std::size_t DOBJ_NUM_BONES = 0xA;
#endif

        // An entity put in the map's visibility cells around a point
        void LinkEntity(std::int32_t handle, const float* origin, float radius)
        {
            reinterpret_cast<R_LinkDObjEntity_t>(Addresses::R_LinkDObjEntity)(0, static_cast<std::uint32_t>(handle),
                                                                              origin, radius);
        }
        constexpr float LINK_RADIUS_MARGIN = 16.0f;
        // by actor; 0 is the browser's preview
        std::map<std::uint32_t, Drawn> drawn;
        std::set<std::string> refused;  // models that couldn't be drawn, told once each

        struct PreviewPlace
        {
            glm::vec3 origin;
            glm::vec3 direction;
            std::optional<glm::vec3> point;
        };
        std::optional<PreviewPlace> previewPlace;

        bool CheckSupported()
        {
            if (supported)
                return *supported;
            supported = true;
#ifdef _WIN64
            // (the 64-bit game's functions aren't compared byte for byte: IW4x's own hooks on them differ from build
            // to build, and Binary::Check has said which executable this is)
            LOG_INFO("IW4 props: the 64-bit game's model functions are taken as they are");
            return *supported;
#endif
            for (const auto& prologue : PROLOGUES)
            {
                if (std::memcmp(reinterpret_cast<const void*>(prologue.address), prologue.bytes.data(),
                                prologue.bytes.size()) == 0)
                    continue;
                LOG_ERROR("IW4 props: {} at {:X} isn't the supported game's (something has hooked it, or another build "
                          "of IW4x): props are off",
                          prologue.name, prologue.address);
                supported = false;
            }
            if (*supported)
                LOG_INFO("IW4 props: the game's model functions are the supported ones");
            return *supported;
        }

        std::int16_t& ClientObjectMap(std::int32_t handle)
        {
            return reinterpret_cast<std::int16_t*>(Addresses::ClientObjMap)[handle];
        }

        std::uint8_t* Entity(std::int32_t handle)
        {
            return reinterpret_cast<std::uint8_t*>(Addresses::Entities + static_cast<std::size_t>(handle) * CENTITY_SIZE);
        }

        DObj* GetClientDObj(std::int32_t handle)
        {
            return reinterpret_cast<Com_GetClientDObj_t>(Addresses::Com_GetClientDObj)(handle, 0);
        }

        // whether a character of core's is on the handle (see Characters below)
        bool CharactersUseHandle(std::int32_t handle);

        bool IsHandleFree(std::int32_t handle)
        {
            if (ClientObjectMap(handle) != 0 || Entity(handle)[CENTITY_NEXT_VALID] != 0 || CharactersUseHandle(handle))
                return false;
            return std::ranges::none_of(drawn, [&](const auto& entry) { return entry.second.handle == handle; });
        }

        std::optional<std::int32_t> FindFreeHandle()
        {
            if (*reinterpret_cast<std::int32_t*>(Addresses::FreeDObjCount) < MIN_FREE_MODEL_OBJECTS)
                return std::nullopt;
            for (auto handle = FIRST_HANDLE; handle >= LAST_HANDLE; --handle)
                if (IsHandleFree(handle))
                    return handle;
            return std::nullopt;
        }

        // Frees a model object of ours, if it still is the one on its handle (a new map takes them all with it)
        void Release(const Drawn& prop)
        {
            if (prop.handle < 0 || !prop.obj || GetClientDObj(prop.handle) != prop.obj)
                return;
            if (prop.linkedAt)
                reinterpret_cast<R_UnlinkEntity_t>(Addresses::R_UnlinkEntity)(0, prop.handle);
            reinterpret_cast<Com_SafeClientDObjFree_t>(Addresses::Com_SafeClientDObjFree)(prop.handle, 0);
            // (the game finds the entity as it left it, unless it has made the entity its own meanwhile)
            if (Entity(prop.handle)[CENTITY_NEXT_VALID] == 0)
                std::memset(Entity(prop.handle), 0, CENTITY_SIZE);
        }

        void ReleaseAll(const char* why)
        {
            if (!drawn.empty())
                LOG_DEBUG("IW4 props: letting go of {} model object(s): {}", drawn.size(), why);
            for (const auto& [id, prop] : drawn)
                Release(prop);
            drawn.clear();
            previewPlace.reset();
            released = true;
        }

        // ---- passes: what a recording's pass draws ------------------------------------------------------------------
        // Core's Green screen and World only passes (Components::Rendering's flags). The map is taken out of a frame by
        // emptying the lists the renderer draws it from (the world's GfxWorldDpvsStatic: how many static models it has
        // and where its lit, see-through and glowing surfaces begin and end), written back for the frames that have
        // it. Models are taken out as the game or the editor adds them to the frame's scene (R_AddDObjToScene).
        namespace Passes
        {
#ifdef _WIN64
            // (upstream's GfxWorld for the 64-bit game: the same counts at the start of its dpvs, further on in it)
            constexpr std::size_t WORLD_SURFACE_COUNT = 0x18;
            constexpr std::size_t WORLD_DPVS = 0x2A0;
#else
            constexpr std::size_t WORLD_SURFACE_COUNT = 0x10;
            constexpr std::size_t WORLD_DPVS = 0x1C8;  // GfxWorldDpvsStatic in GfxWorld
#endif
            // (in the dpvs: smodelCount, then litOpaque, litTrans and emissive begin and end; the shadow casters stay)
            // set to the value before each (0 for the first): the ends of the ranges
            constexpr std::size_t EMPTIED[] = {0x0, 0x10, 0x18, 0x28};
            // set to 0: after the static ones (0x6C on), the things of the map that can be knocked about (cones, cases:
            // GfxWorldDpvsDynamic's word and client counts, the models' and the brushes')
#ifdef _WIN64
            // (GfxWorld::dpvsDyn is at 0x348, 0xA8 after its dpvs: the two word counts, then the two counts)
            constexpr std::size_t ZEROED[] = {0xA8, 0xAC, 0xB0, 0xB4};
#else
            constexpr std::size_t ZEROED[] = {0x6C, 0x70, 0x74, 0x78};
#endif

            struct Saved
            {
                std::uint32_t surfaceCount;
                std::uint32_t values[std::size(EMPTIED)];
                std::uint32_t zeroed[std::size(ZEROED)];
            };
            std::optional<Saved> hidden;

            std::uint8_t* World()
            {
                return *reinterpret_cast<std::uint8_t**>(Addresses::GfxWorldPtr);
            }

            std::uint32_t& Field(std::uint8_t* world, std::size_t offset)
            {
                return *reinterpret_cast<std::uint32_t*>(world + WORLD_DPVS + offset);
            }

            bool WantsWorldHidden()
            {
                const auto flags = Components::Rendering::GetRenderingFlags();
                return flags != Types::RenderingFlags_DrawEverything && !(flags & Types::RenderingFlags_DrawWorld) &&
                       !(Components::Rendering::GetGreenScreenKeeps() & Components::Rendering::GreenScreen_World);
            }

            void ShowWorld()
            {
                if (!hidden)
                    return;
                const auto world = World();
                // (only into the world it was taken from: another map loaded since has its own)
                if (world && *reinterpret_cast<std::uint32_t*>(world + WORLD_SURFACE_COUNT) == hidden->surfaceCount)
                {
                    for (std::size_t i = 0; i < std::size(EMPTIED); ++i)
                        Field(world, EMPTIED[i]) = hidden->values[i];
                    for (std::size_t i = 0; i < std::size(ZEROED); ++i)
                        Field(world, ZEROED[i]) = hidden->zeroed[i];
                    LOG_INFO("IW4 passes: the map is drawn again");
                }
                hidden.reset();
            }

            void Update()
            {
                // (the map's own parts are found in the 32-bit game's GfxWorld alone so far)
                if (!Addresses::Ported::WorldPass)
                    return;
                const auto world = World();
                if (!world || !WantsWorldHidden())
                    return ShowWorld();
                const auto surfaceCount = *reinterpret_cast<std::uint32_t*>(world + WORLD_SURFACE_COUNT);
                if (hidden && hidden->surfaceCount == surfaceCount)
                    return;
                Saved saved{surfaceCount, {}, {}};
                for (std::size_t i = 0; i < std::size(ZEROED); ++i)
                {
                    saved.zeroed[i] = Field(world, ZEROED[i]);
                    Field(world, ZEROED[i]) = 0;
                }
                for (std::size_t i = 0; i < std::size(EMPTIED); ++i)
                    saved.values[i] = Field(world, EMPTIED[i]);
                Field(world, EMPTIED[0]) = 0;
                for (std::size_t i = 1; i < std::size(EMPTIED); ++i)
                    Field(world, EMPTIED[i]) = Field(world, EMPTIED[i] - 4);
                hidden = saved;
                LOG_INFO("IW4 passes: the map isn't drawn ({} static models and {} surfaces left out)", saved.values[0],
                         surfaceCount);
            }

            // whether a model of the frame's scene is left out of this pass
            bool Hides(std::uint32_t entnum)
            {
                const auto flags = Components::Rendering::GetRenderingFlags();
                if (flags == Types::RenderingFlags_DrawEverything)
                    return false;
                enum class Kind { Player, Actor, Prop, Other };
                auto kind = entnum < 18 ? Kind::Player : Kind::Other;
                if (CharactersUseHandle(static_cast<std::int32_t>(entnum)))
                    kind = Kind::Actor;
                for (const auto& [id, prop] : drawn)
                    if (prop.handle == static_cast<std::int32_t>(entnum))
                        kind = (id & 0x80000000u) && id < 0xFFFFFFF0u ? Kind::Actor : Kind::Prop;  // (a character's own)
                if (flags == Types::RenderingFlags_DrawPlayers)
                {
                    const auto keeps = Components::Rendering::GetGreenScreenKeeps();
                    switch (kind)
                    {
                        case Kind::Player:
                            return !(keeps & Components::Rendering::GreenScreen_Players);
                        case Kind::Actor:
                            return !(keeps & Components::Rendering::GreenScreen_Actors);
                        case Kind::Prop:
                            return !(keeps & Components::Rendering::GreenScreen_Props);
                        default:
                            return !(keeps & Components::Rendering::GreenScreen_World);
                    }
                }
                // (the world alone: the map's own models stay, players, actors and props go)
                if (!(flags & Types::RenderingFlags_DrawPlayers))
                    return kind != Kind::Other;
                return false;
            }

            R_AddDObjToScene_t trampoline = nullptr;

            void __cdecl R_AddDObjToScene_Hook(DObj* obj, cpose_t* pose, std::uint32_t entnum, std::uint32_t renderFxFlags,
                                               float* lightingOrigin, float materialTime)
            {
                if (!Hides(entnum))
                    trampoline(obj, pose, entnum, renderFxFlags, lightingOrigin, materialTime);
            }
        }  // namespace Passes

        // ---- catalog ------------------------------------------------------------------------------------------------

        void __cdecl CollectModel(XAssetHeader header, void* userdata)
        {
            const auto model = header.model;
            if (!model || !model->name || !model->name[0])
                return;
            // (a name with a comma is an override's entry)
            if (model->name[0] == ',')
                return;
            static_cast<std::map<std::string, XModel*, std::less<>>*>(userdata)->emplace(model->name, model);
        }

        // the characters' models and the animations the game has loaded (see Characters below)
        void AddCharactersToCatalog(Types::ActorCatalog& catalog);
        void ApplyMotions();

        void BuildCatalog()
        {
            CrashLog::SetNote("props: listing the game's loaded models");
            models.clear();
            reinterpret_cast<DB_EnumXAssets_t>(Addresses::DB_EnumXAssets)(ASSET_TYPE_XMODEL, CollectModel, &models,
                                                                          false);

            auto catalog = std::make_shared<Types::ActorCatalog>();
            AddCharactersToCatalog(*catalog);
            catalog->props.reserve(models.size());
            for (const auto& [name, model] : models)
                catalog->props.push_back(name);  // (the map's order is the sorted one)
            // (which of them are the map's own isn't known here: the browser's first list, "This map", has them all
            // rather than none)
            catalog->mapProps = catalog->props;
            // nothing of Black Ops' catalog of animations and characters is this game's
            catalog->listsOnlyLoaded = true;
            Components::Actors::SetCatalog(std::move(catalog));
            ApplyMotions();
            hasCatalog = true;
            LOG_INFO("IW4 props: the game has {} models loaded", models.size());
            CrashLog::SetNote("a demo plays");
        }

        // ---- placing ------------------------------------------------------------------------------------------------

        struct Hit
        {
            glm::vec3 point;
            glm::vec3 normal;
            bool hit;
        };

        Hit Trace(glm::vec3 start, glm::vec3 end)
        {
            trace_t result{};
            result.fraction = 1.0f;
            const float from[3] = {start.x, start.y, start.z};
            const float to[3] = {end.x, end.y, end.z};
            reinterpret_cast<CG_LocationalTrace_t>(Addresses::CG_LocationalTrace)(&result, from, to, ENTITYNUM_NONE,
                                                                                  MASK_SHOT_NO_CHARACTERS);
            const auto fraction = std::clamp(result.fraction, 0.0f, 1.0f);
            return {start + (end - start) * fraction, glm::vec3(result.normal[0], result.normal[1], result.normal[2]),
                    fraction < 1.0f};
        }

        // The ground where a ray from the origin hits the world: what it hits and from there down (as T5's)
        std::optional<glm::vec3> FindGround(glm::vec3 origin, glm::vec3 direction)
        {
            if (glm::length(direction) < 0.001f)
                return std::nullopt;
            direction = glm::normalize(direction);
            auto first = Trace(origin, origin + direction * 4000.0f);
            constexpr float MIN_GROUND_NORMAL_Z = 0.7f;
            auto point = first.point;
            if (!first.hit || first.normal.z < MIN_GROUND_NORMAL_Z)
                point -= direction * 16.0f;
            return Trace(point + glm::vec3(0, 0, 8), point - glm::vec3(0, 0, 4000)).point;
        }

        std::optional<std::pair<glm::vec3, glm::vec3>> FindSurface(glm::vec3 origin, glm::vec3 direction)
        {
            if (glm::length(direction) < 0.001f)
                return std::nullopt;
            const auto hit = Trace(origin, origin + glm::normalize(direction) * 8000.0f);
            if (!hit.hit)
                return std::nullopt;
            return std::pair(hit.point, hit.normal);
        }

        void HandlePlacementRequests()
        {
            const auto requests = Components::Actors::TakePlacementRequests();
            if (requests.empty())
                return;
            CrashLog::SetNote("props: finding the ground for something placed");
            for (const auto& request : requests)
            {
                if (request.surface)
                {
                    if (const auto surface = FindSurface(request.origin, request.direction))
                        Components::Actors::Place(request, surface->first, surface->second);
                }
                else if (const auto ground = FindGround(request.origin, request.direction))
                {
                    LOG_DEBUG("IW4 props: placed {} on the ground at {:.0f} {:.0f} {:.0f}", request.id, ground->x,
                              ground->y, ground->z);
                    Components::Actors::Place(request, *ground);
                }
            }
            CrashLog::SetNote("a demo plays");
        }

        // ---- drawing ------------------------------------------------------------------------------------------------

        void Refuse(const std::string& model, const char* why)
        {
            if (refused.insert(model).second)
                LOG_WARN("IW4 props: \"{}\" isn't drawn: {}", model, why);
        }

        void Draw(std::uint32_t id, const std::string& name, glm::vec3 point, glm::vec3 angles,
                  std::optional<glm::vec3> light = std::nullopt)
        {
            auto found = drawn.find(id);
            if (found != drawn.end() &&
                (found->second.model != name || GetClientDObj(found->second.handle) != found->second.obj ||
                 Entity(found->second.handle)[CENTITY_NEXT_VALID] != 0))
            {
                // another model now, or the game has taken the handle for an entity of its own
                Release(found->second);
                drawn.erase(found);
                found = drawn.end();
            }
            if (found == drawn.end())
            {
                if (drawn.size() >= MAX_PROPS_DRAWN)
                    return Refuse(name, "too many props at once");
                const auto model = models.find(name);
                if (model == models.end())
                    return Refuse(name, "the game hasn't loaded this model on this map");
                const auto handle = FindFreeHandle();
                if (!handle)
                    return Refuse(name, "the game has no room for another model");

                CrashLog::SetNote("props: making a model object");
                std::memset(Entity(*handle), 0, CENTITY_SIZE);
                DObjModel_s parts[] = {{model->second, 0, false}};
                const auto obj =
                    reinterpret_cast<Com_ClientDObjCreate_t>(Addresses::Com_ClientDObjCreate)(parts, 1, nullptr, *handle, 0);
                if (!obj)
                    return Refuse(name, "the game didn't make its model object");
                found = drawn.emplace(id, Drawn{name, *handle, obj}).first;
                released = false;
                LOG_INFO("IW4 props: \"{}\" is drawn as the game's entity {} ({} in the scene now)", name, *handle,
                         drawn.size());
            }

            auto& prop = found->second;
            const auto pose = reinterpret_cast<cpose_t*>(Entity(prop.handle));
            for (int i = 0; i < 3; ++i)
            {
                pose->origin[i] = point[i];
                pose->angles[i] = angles[i];
            }
            if (!prop.linkedAt || *prop.linkedAt != point)
            {
                CrashLog::SetNote("props: linking a model into the map's visibility cells");
                const auto radius =
                    *reinterpret_cast<float*>(reinterpret_cast<std::uintptr_t>(prop.obj) + DOBJ_RADIUS) +
                    LINK_RADIUS_MARGIN;
                if (!prop.linkedAt)
                    LOG_DEBUG("IW4 props: \"{}\" linked at {:.0f} {:.0f} {:.0f}, radius {:.0f}", name, point.x, point.y,
                              point.z, radius);
                LinkEntity(prop.handle, pose->origin, radius);
                prop.linkedAt = point;
            }
            const auto lit = light.value_or(point + glm::vec3(0.0f, 0.0f, 32.0f));
            float lightingOrigin[3] = {lit.x, lit.y, lit.z};
            CrashLog::SetNote("props: adding a model to the frame's scene");
            reinterpret_cast<R_AddDObjToScene_t>(Addresses::R_AddDObjToScene)(prop.obj, pose, prop.handle, 0,
                                                                              lightingOrigin, 0.0f);
            prop.drawn = true;
        }

        void DrawPlacedProps()
        {
            const auto tick = Components::Playback::GetActorTick();
            const auto keysTick = Components::Playback::GetTimelineTick();
            for (const auto& actor : scene)
            {
                if (!actor.placedProp || actor.hidden || tick < actor.placedProp->start || tick >= actor.placedProp->end)
                    continue;
                const auto keyed = Components::Props::WithKeyedPlacement(actor, keysTick);
                const auto& prop = *keyed.placedProp;
                Draw(actor.id, prop.model, keyed.position, glm::vec3(prop.pitch, keyed.yaw, prop.roll));
            }

            const auto preview = Components::Props::GetPreview();
            if (!preview)
            {
                previewPlace.reset();
                return;
            }
            if (preview->portrait)
            {
                previewPlace.reset();
                const auto model = models.find(preview->model);
                if (model == models.end())
                    return;
                // the model's radius, then its box (its middle and half its size), as the game keeps them
                const auto numbers = reinterpret_cast<const float*>(reinterpret_cast<std::uintptr_t>(model->second) +
                                                                    XMODEL_RADIUS);
                auto radius = numbers[0];
                glm::vec3 middle(numbers[1], numbers[2], numbers[3]);
                const glm::vec3 half(numbers[4], numbers[5], numbers[6]);
                auto size = glm::length(half);
                // (numbers that can't be a model's: it is shown as a ball about its origin)
                if (!(radius > 0.01f && radius < 20000.0f))
                    radius = 32.0f;
                if (!(size > 0.01f && size <= radius * 1.8f && glm::length(middle) <= radius + 1.0f) ||
                    half.x < 0.0f || half.y < 0.0f || half.z < 0.0f)
                {
                    middle = glm::vec3(0.0f);
                    size = radius;
                }
                // Turned as the camera sees it, whichever way that looks (up at the sky, for a plain background): its
                // axes from the camera's, three quarters on and seen a little from above, and from them the game's
                // angles
                const auto ahead = glm::normalize(preview->direction);
                auto left = glm::cross(glm::vec3(0.0f, 0.0f, 1.0f), ahead);
                left = glm::length(left) > 0.001f ? glm::normalize(left) : glm::vec3(0.0f, 1.0f, 0.0f);
                const auto up = glm::cross(ahead, left);
                const auto tilt = glm::radians(14.0f);
                const auto level = ahead * std::cos(tilt) + up * std::sin(tilt);
                const auto top = up * std::cos(tilt) - ahead * std::sin(tilt);
                const auto turn = glm::radians(215.0f);
                const auto forward = level * std::cos(turn) + left * std::sin(turn);
                const auto side = left * std::cos(turn) - level * std::sin(turn);
                const glm::vec3 angles(glm::degrees(-std::asin(std::clamp(forward.z, -1.0f, 1.0f))),
                                       glm::degrees(std::atan2(forward.y, forward.x)),
                                       glm::degrees(std::atan2(side.z, top.z)));
                const auto offset = forward * middle.x + side * middle.y + top * middle.z;
                const auto distance = std::max(std::max(size * 2.6f, 14.0f) * preview->closer, 7.0f);
                Draw(0, preview->model, preview->origin + ahead * distance - offset, angles, preview->light);
                return;
            }
            if (!previewPlace || previewPlace->origin != preview->origin || previewPlace->direction != preview->direction)
            {
                const auto surface = FindSurface(preview->origin, preview->direction);
                previewPlace = PreviewPlace{preview->origin, preview->direction,
                                            surface ? std::optional(surface->first) : std::nullopt};
            }
            if (previewPlace->point)
                Draw(0, preview->model, *previewPlace->point, glm::vec3(0.0f, preview->yaw, 0.0f));
        }

        void EndFrame()
        {
            std::erase_if(drawn, [](auto& entry) {
                auto& prop = entry.second;
                const bool gone = !prop.drawn;
                prop.drawn = false;
                if (gone)
                    Release(prop);
                return gone;
            });
            if (drawn.empty())
                released = true;
        }

        // ---- self-test ----------------------------------------------------------------------------------------------
        // For testing without anyone at the game: while a demo plays, a file "iris\props-selftest.txt" in the game's
        // folder (a part of a model's name in it, or nothing) has one prop made, put on what the camera looks at and
        // drawn for a few seconds, each step logged. The file is deleted as the test starts, so it runs once.
        namespace SelfTest
        {
            constexpr std::uint32_t TEST_ID = 0xFFFFFFF0;
            constexpr int FRAMES = 600;
            int framesLeft = 0;
            int framesUntilCheck = 0;
            std::string model;
            glm::vec3 point{};

            std::filesystem::path GetFile()
            {
                char exe[MAX_PATH]{};
                GetModuleFileNameA(nullptr, exe, MAX_PATH);
                return std::filesystem::path(exe).parent_path() / "iris" / "props-selftest.txt";
            }

            void Start()
            {
                std::error_code error;
                const auto file = GetFile();
                if (!std::filesystem::exists(file, error))
                    return;
                std::string wanted;
                {
                    std::ifstream stream(file);
                    std::getline(stream, wanted);
                }
                std::filesystem::remove(file, error);
                while (!wanted.empty() && std::isspace(static_cast<unsigned char>(wanted.back())))
                    wanted.pop_back();
                if (wanted.empty())
                    wanted = "barrel";

                const auto found =
                    std::ranges::find_if(models, [&](const auto& entry) { return entry.first.find(wanted) != std::string::npos; });
                if (found == models.end())
                {
                    LOG_WARN("IW4 props self-test: no loaded model has \"{}\" in its name", wanted);
                    return;
                }
                model = found->first;

                const auto refdef = Structures::GetRefdef();
                const glm::vec3 origin(refdef->view.org[0], refdef->view.org[1], refdef->view.org[2]);
                const glm::vec3 forward(refdef->view.axis[0][0], refdef->view.axis[0][1], refdef->view.axis[0][2]);
                LOG_INFO("IW4 props self-test: \"{}\", looking from {:.0f} {:.0f} {:.0f} along {:.2f} {:.2f} {:.2f}", model,
                         origin.x, origin.y, origin.z, forward.x, forward.y, forward.z);
                CrashLog::SetNote("props self-test: tracing from the camera");
                // (in the picture: what a ray a little below the middle of the view hits)
                const auto ahead = Trace(origin, origin + glm::normalize(forward + glm::vec3(0, 0, -0.25f)) * 4000.0f);
                const auto ground = ahead.hit ? std::optional(ahead.point) : std::nullopt;
                if (!ground)
                {
                    LOG_WARN("IW4 props self-test: no ground found");
                    return;
                }
                point = *ground;
                LOG_INFO("IW4 props self-test: the ground is at {:.0f} {:.0f} {:.0f} ({:.0f} units from the camera)",
                         point.x, point.y, point.z, glm::distance(origin, point));
                framesLeft = FRAMES;
            }

            // (before EndFrame, which frees what wasn't drawn this frame)
            void OnView()
            {
                if (framesLeft == 0)
                {
                    if (--framesUntilCheck > 0)
                        return;
                    framesUntilCheck = 125;
                    Start();
                    if (framesLeft == 0)
                        return;
                }
                Draw(TEST_ID, model, point, glm::vec3(0.0f));
                const auto found = drawn.find(TEST_ID);
                if (framesLeft == FRAMES)
                    LOG_INFO("IW4 props self-test: first frame {} (scene now has {} model objects and {} rigid models)",
                             found != drawn.end() ? "added to the scene" : "NOT drawn",
                             *reinterpret_cast<std::int32_t*>(Addresses::SceneDObjCount),
                             *reinterpret_cast<std::int32_t*>(Addresses::SceneModelCount));
                if (--framesLeft == 0)
                    LOG_INFO("IW4 props self-test: done after {} frames, {}", FRAMES,
                             found != drawn.end() ? "the prop was still drawn; letting it go" : "the prop was gone");
            }
        }  // namespace SelfTest

        // ---- characters: self-test --------------------------------------------------------------------------------
        // The first step towards placed characters: one model object of a body and a head with an animation tree of
        // one animation, played in a loop where the camera looks, for a while. Asked for by a file
        // "iris\actor-selftest.txt" in the game's folder: three lines, a part of the body model's name, of the head's
        // ("-" for none) and of the animation's. Every step is logged.
        namespace ActorTest
        {
            constexpr std::int32_t ASSET_TYPE_XANIMPARTS = 2;
            struct XAnimParts
            {
                const char* name;
                std::uint16_t counts[5];
                std::uint16_t numframes;
                std::uint8_t flags;  // 1: loops
                std::uint8_t boneCount[10];
                std::uint8_t notifyCount;
                std::uint8_t assetType;
                bool isDefault;
                std::uint32_t randomDataShortCount;
                std::uint32_t indexCount;
                float framerate;
            };
#ifdef _WIN64
            static_assert(offsetof(XAnimParts, numframes) == 0x12 && offsetof(XAnimParts, flags) == 0x14 &&
                          offsetof(XAnimParts, framerate) == 0x2C);
#else
            static_assert(offsetof(XAnimParts, numframes) == 0xE && offsetof(XAnimParts, flags) == 0x10 &&
                          offsetof(XAnimParts, framerate) == 0x28);
#endif

            struct XAnimEntry
            {
                std::uint16_t numAnims;
                std::uint16_t parent;
                union
                {
                    XAnimParts* parts;
                    struct
                    {
                        std::uint16_t flags;
                        std::uint16_t children;
                    } blend;
                };
            };
            struct XAnims
            {
                std::uint32_t size;
                XAnimEntry entries[2];
            };
            // (the 64-bit game's: 0x10 an entry after 8 bytes, as its XAnimCreateAnims allots them, 0x1402AFFB0)
            static_assert(sizeof(XAnimEntry) == sizeof(void*) * 2 &&
                          sizeof(XAnims) == (sizeof(void*) == 8 ? 40 : 20));

            using XAnimCreateTree_t = void*(__cdecl*)(XAnims* anims, void*(__cdecl* alloc)(std::int32_t));
            using XAnimFreeTree_t = void(__cdecl*)(void* tree, void(__cdecl* free)(void*, std::int32_t));
            using XAnimSetCompleteGoalWeight_t = void(__cdecl*)(DObj* obj, std::uint32_t index, float goalWeight,
                                                                float goalTime, float rate, std::uint32_t notifyName,
                                                                std::uint32_t notifyType, std::int32_t restart);
            using XAnimSetTime_t = void(__cdecl*)(void* tree, std::uint32_t index, float time);

            void* __cdecl AllocTree(std::int32_t size)
            {
                return std::calloc(1, static_cast<std::size_t>(size));
            }
            void __cdecl FreeTree(void* memory, std::int32_t)
            {
                std::free(memory);
            }

            std::map<std::string, XAnimParts*, std::less<>> animations;

            void __cdecl CollectAnimation(XAssetHeader header, void* userdata)
            {
                const auto parts = static_cast<XAnimParts*>(header.data);
                if (!parts || !parts->name || !parts->name[0] || parts->name[0] == ',')
                    return;
                static_cast<std::map<std::string, XAnimParts*, std::less<>>*>(userdata)->emplace(parts->name, parts);
            }

            std::filesystem::path GetIrisFolder()
            {
                char exe[MAX_PATH]{};
                GetModuleFileNameA(nullptr, exe, MAX_PATH);
                return std::filesystem::path(exe).parent_path() / "iris";
            }

            // The names of what the game has loaded on this map, for whoever writes the test's file
            void ListAssets()
            {
                std::ofstream list(GetIrisFolder() / "loaded-assets.txt", std::ios::trunc);
                list << "models " << models.size() << "\n";
                for (const auto& [name, model] : models)
                    list << "model " << name << "\n";
                list << "animations " << animations.size() << "\n";
                for (const auto& [name, parts] : animations)
                    list << "anim " << name << " frames " << parts->numframes << " rate " << parts->framerate
                         << (parts->flags & 1 ? " loop" : "") << "\n";
                LOG_INFO("IW4 actors: the game has {} animations loaded (names in iris\\loaded-assets.txt)",
                         animations.size());
            }

            constexpr std::int32_t HANDLE = 1000;
            constexpr DWORD DURATION_MS = 15000;
            bool active = false;
            DWORD startedAt = 0;
            XAnims* anims = nullptr;
            void* tree = nullptr;
            DObj* obj = nullptr;
            XAnimParts* parts = nullptr;
            glm::vec3 point{};
            float yaw = 0.0f;
            int framesUntilCheck = 0;
            int frames = 0;

            template <typename Map> auto FindPart(Map& map, const std::string& part)
            {
                // (the whole name first, then the first that has the part in it)
                if (const auto exact = map.find(part); exact != map.end())
                    return exact;
                return std::ranges::find_if(map,
                                            [&](const auto& entry) { return entry.first.find(part) != std::string::npos; });
            }

            void End(const char* why)
            {
                if (!active)
                    return;
                active = false;
                CrashLog::SetNote("actor self-test: letting the character go");
                if (obj && GetClientDObj(HANDLE) == obj)
                {
                    reinterpret_cast<R_UnlinkEntity_t>(Addresses::R_UnlinkEntity)(0, HANDLE);
                    reinterpret_cast<Com_SafeClientDObjFree_t>(Addresses::Com_SafeClientDObjFree)(HANDLE, 0);
                    if (Entity(HANDLE)[CENTITY_NEXT_VALID] == 0)
                        std::memset(Entity(HANDLE), 0, CENTITY_SIZE);
                    if (tree)
                        reinterpret_cast<XAnimFreeTree_t>(Addresses::XAnimFreeTree)(tree, FreeTree);
                    std::free(anims);
                }
                // (a model object the game took with the map took the tree's state with it: the few bytes are left)
                obj = nullptr;
                tree = nullptr;
                anims = nullptr;
                LOG_INFO("IW4 actor self-test: ended after {} frames ({})", frames, why);
            }

            void Start()
            {
                std::error_code error;
                const auto file = GetIrisFolder() / "actor-selftest.txt";
                if (!std::filesystem::exists(file, error))
                    return;
                std::string body, head, animation;
                {
                    std::ifstream stream(file);
                    std::getline(stream, body);
                    std::getline(stream, head);
                    std::getline(stream, animation);
                }
                std::filesystem::remove(file, error);
                for (auto text : {&body, &head, &animation})
                    while (!text->empty() && std::isspace(static_cast<unsigned char>(text->back())))
                        text->pop_back();

                const auto bodyModel = FindPart(models, body);
                const auto headModel = head.empty() || head == "-" ? models.end() : FindPart(models, head);
                const auto found = FindPart(animations, animation);
                if (body.empty() || bodyModel == models.end() || animation.empty() || found == animations.end() ||
                    (headModel == models.end() && !head.empty() && head != "-"))
                {
                    LOG_WARN("IW4 actor self-test: not everything is loaded (body \"{}\" {}, head \"{}\" {}, animation "
                             "\"{}\" {})",
                             body, bodyModel != models.end(), head, headModel != models.end(), animation,
                             found != animations.end());
                    return;
                }
                if (!IsHandleFree(HANDLE) ||
                    *reinterpret_cast<std::int32_t*>(Addresses::FreeDObjCount) < MIN_FREE_MODEL_OBJECTS)
                {
                    LOG_WARN("IW4 actor self-test: the game uses entity {} itself", HANDLE);
                    return;
                }
                parts = found->second;
                LOG_INFO("IW4 actor self-test: body \"{}\", head \"{}\", animation \"{}\" ({} frames at {:.0f} a second{})",
                         bodyModel->first, headModel != models.end() ? headModel->first : "none", found->first,
                         parts->numframes, parts->framerate, parts->flags & 1 ? ", loops" : "");

                const auto refdef = Structures::GetRefdef();
                const glm::vec3 origin(refdef->view.org[0], refdef->view.org[1], refdef->view.org[2]);
                const glm::vec3 forward(refdef->view.axis[0][0], refdef->view.axis[0][1], refdef->view.axis[0][2]);
                CrashLog::SetNote("actor self-test: tracing from the camera");
                const auto ahead = Trace(origin, origin + glm::normalize(forward + glm::vec3(0, 0, -0.25f)) * 4000.0f);
                if (!ahead.hit)
                {
                    LOG_WARN("IW4 actor self-test: the camera looks at nothing to stand on");
                    return;
                }
                point = ahead.point;
                // facing the camera
                yaw = glm::degrees(std::atan2(origin.y - point.y, origin.x - point.x));

                CrashLog::SetNote("actor self-test: making the animation tree");
                anims = static_cast<XAnims*>(std::calloc(1, sizeof(XAnims)));
                anims->size = 2;
                anims->entries[0].numAnims = 1;  // a blend of the one entry after it
                anims->entries[0].parent = 0;
                anims->entries[0].blend.flags = 0;
                anims->entries[0].blend.children = 1;
                anims->entries[1].numAnims = 0;
                anims->entries[1].parent = 0;
                anims->entries[1].parts = parts;
                tree = reinterpret_cast<XAnimCreateTree_t>(Addresses::XAnimCreateTree)(anims, AllocTree);
                LOG_INFO("IW4 actor self-test: tree at {}", tree);

                CrashLog::SetNote("actor self-test: making the model object");
                std::memset(Entity(HANDLE), 0, CENTITY_SIZE);
                DObjModel_s dobjModels[2] = {{bodyModel->second, 0, false}, {nullptr, 0, false}};
                std::uint16_t count = 1;
                if (headModel != models.end())
                    dobjModels[count++] = {headModel->second, 0, false};
                obj = reinterpret_cast<Com_ClientDObjCreate_t>(Addresses::Com_ClientDObjCreate)(dobjModels, count, tree,
                                                                                               HANDLE, 0);
                if (!obj)
                {
                    LOG_WARN("IW4 actor self-test: the game didn't make the model object");
                    std::free(tree);
                    std::free(anims);
                    tree = nullptr;
                    anims = nullptr;
                    return;
                }
                const auto bones = reinterpret_cast<std::uint8_t*>(obj)[DOBJ_NUM_BONES];
                LOG_INFO("IW4 actor self-test: model object at {} with {} bones, at {:.0f} {:.0f} {:.0f} ({:.0f} units "
                         "from the camera)",
                         static_cast<void*>(obj), bones, point.x, point.y, point.z, glm::distance(origin, point));

                CrashLog::SetNote("actor self-test: starting the animation");
                reinterpret_cast<XAnimSetCompleteGoalWeight_t>(Addresses::XAnimSetCompleteGoalWeight)(obj, 1, 1.0f, 0.0f,
                                                                                                    1.0f, 0, 0, 1);
                const auto pose = reinterpret_cast<cpose_t*>(Entity(HANDLE));
                for (int i = 0; i < 3; ++i)
                    pose->origin[i] = point[i];
                pose->angles[1] = yaw;
                CrashLog::SetNote("actor self-test: linking into the visibility cells");
                const auto radius =
                    *reinterpret_cast<float*>(reinterpret_cast<std::uintptr_t>(obj) + DOBJ_RADIUS) + LINK_RADIUS_MARGIN;
                LinkEntity(HANDLE, pose->origin, radius);
                LOG_INFO("IW4 actor self-test: animation started, linked with radius {:.0f}", radius);
                active = true;
                startedAt = GetTickCount();
                frames = 0;
            }

            void OnView()
            {
                if (!active)
                {
                    if (--framesUntilCheck > 0)
                        return;
                    framesUntilCheck = 125;
                    Start();
                    if (!active)
                        return;
                }
                if (GetClientDObj(HANDLE) != obj)
                    return End("the game took the entity");
                const auto elapsed = GetTickCount() - startedAt;
                if (elapsed > DURATION_MS)
                    return End("its time is up");

                const float length = parts->framerate > 0.0f ? parts->numframes / parts->framerate : 1.0f;
                const float time = std::fmod(elapsed / 1000.0f, std::max(length, 0.05f)) / std::max(length, 0.05f);
                CrashLog::SetNote("actor self-test: setting the animation's time");
                reinterpret_cast<XAnimSetTime_t>(Addresses::XAnimSetTime)(tree, 1, std::clamp(time, 0.0f, 0.999f));

                const auto pose = reinterpret_cast<cpose_t*>(Entity(HANDLE));
                float lightingOrigin[3] = {point.x, point.y, point.z + 32.0f};
                CrashLog::SetNote("actor self-test: adding the character to the frame's scene");
                reinterpret_cast<R_AddDObjToScene_t>(Addresses::R_AddDObjToScene)(obj, pose, HANDLE, 0, lightingOrigin,
                                                                                  0.0f);
                if (frames++ == 0)
                    LOG_INFO("IW4 actor self-test: first frame added to the scene");
                else if (frames == 30)
                    LOG_INFO("IW4 actor self-test: 30 frames drawn");
            }
        }  // namespace ActorTest

        // ---- more characters: IW4x's team zones --------------------------------------------------------------------
        // IW4x comes with a small zone of each multiplayer team's characters (zone\iw4x\x86\patch\iw4x_team_*.ff,
        // which it loads itself for maps that name their teams). They are core's content packs here: one is loaded
        // with IW4x's own "loadzone" command, on top of what is loaded, and its models are then in the catalog. Which
        // zone each model came from is kept in iris\zone-models.txt, so a scene that uses one has its zone loaded
        // again in another session. A map's own zone is never loaded this way: it would bring a second world.
        namespace Packs
        {
            constexpr const char* PREFIX = "iw4x_team_";
            std::mutex mutex;
            std::string requested;                     // by any thread
            std::string loading, loaded, error;        // the game's main thread
            std::set<std::string> asked;               // this session
            std::size_t modelsBefore = 0;
            int framesLoading = 0;
            std::map<std::string, std::string, std::less<>> zoneOfModel;
            bool indexRead = false;

            std::filesystem::path GetGameFolder()
            {
                char exe[MAX_PATH]{};
                GetModuleFileNameA(nullptr, exe, MAX_PATH);
                return std::filesystem::path(exe).parent_path();
            }

            std::vector<std::string> List()
            {
                std::vector<std::string> zones;
                std::error_code error;
                for (const auto& entry :
                     std::filesystem::directory_iterator(GetGameFolder() / "zone" / "iw4x" / "x86" / "patch", error))
                {
                    const auto name = entry.path().stem().string();
                    if (entry.path().extension() == ".ff" && name.starts_with(PREFIX))
                        zones.push_back(name);
                }
                std::ranges::sort(zones);
                return zones;
            }

            void ReadIndex()
            {
                if (std::exchange(indexRead, true))
                    return;
                std::ifstream file(GetGameFolder() / "iris" / "zone-models.txt");
                std::string model, zone;
                while (file >> model >> zone)
                    zoneOfModel[model] = zone;
            }

            std::string FindZoneOf(const std::string& model)
            {
                ReadIndex();
                const auto found = zoneOfModel.find(model);
                return found != zoneOfModel.end() ? found->second : std::string();
            }

            void Request(const std::string& zone)
            {
                std::lock_guard lock(mutex);
                requested = zone;
            }

            // "iw4x_team_socom_141_arctic" -> "Socom 141 arctic"
            std::string MakeName(std::string_view zone)
            {
                zone.remove_prefix(std::strlen(PREFIX));
                std::string name(zone);
                std::ranges::replace(name, '_', ' ');
                if (!name.empty())
                    name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
                return name;
            }

            // Returns whether the catalog is to be made again. The game's main thread, each frame of a demo.
            bool Update()
            {
                if (loading.empty())
                {
                    std::string zone;
                    {
                        std::lock_guard lock(mutex);
                        zone = std::exchange(requested, {});
                    }
                    if (zone.empty() || asked.contains(zone))
                        return false;
                    asked.insert(zone);
                    // (only a zone of the list: the name goes into a console command)
                    if (const auto zones = List(); std::ranges::find(zones, zone) == zones.end())
                    {
                        error = "No such team zone: " + zone;
                        return true;
                    }
                    loading = zone;
                    error.clear();
                    modelsBefore = models.size();
                    framesLoading = 0;
                    LOG_INFO("IW4 packs: loading {} with IW4x's loadzone ({} models now)", zone, modelsBefore);
                    CrashLog::SetNote("packs: IW4x's loadzone was asked to load a team zone");
                    Functions::Cbuf_AddText("loadzone " + zone);
                    return true;
                }

                // (the command runs at the game's next frame and loads the zone before it returns)
                if (++framesLoading < 30)
                    return false;
                std::map<std::string, XModel*, std::less<>> now;
                reinterpret_cast<DB_EnumXAssets_t>(Addresses::DB_EnumXAssets)(ASSET_TYPE_XMODEL, CollectModel, &now, false);
                if (now.size() == modelsBefore && framesLoading < 600)
                    return false;

                ReadIndex();
                std::size_t added = 0;
                for (const auto& [name, model] : now)
                    if (!models.contains(name))
                    {
                        zoneOfModel[name] = loading;
                        ++added;
                    }
                if (added > 0)
                {
                    std::ofstream file(GetGameFolder() / "iris" / "zone-models.txt", std::ios::trunc);
                    for (const auto& [model, zone] : zoneOfModel)
                        file << model << ' ' << zone << '\n';
                    loaded = loading;
                }
                else
                    error = "Nothing new came with " + MakeName(loading);
                LOG_INFO("IW4 packs: {} brought {} models ({} loaded now)", loading, added, now.size());
                loading.clear();
                CrashLog::SetNote("a demo plays");
                return true;
            }

            void AddToCatalog(Types::ActorCatalog& catalog)
            {
                for (const auto& zone : List())
                    catalog.packs.push_back({zone, MakeName(zone), "Multiplayer teams"});
                catalog.loadingPack = loading;
                catalog.loadedPack = loaded;
                catalog.packError = error;
            }

            void ForgetMap()
            {
                // (the game may let go of the zones as it leaves the map: they are asked for again as needed)
                loading.clear();
                loaded.clear();
                error.clear();
                asked.clear();
            }
        }  // namespace Packs

        // ---- characters ---------------------------------------------------------------------------------------------
        // Core's actors that are people: a model object of the actor's models (the body first) with a tree of the
        // animations its clips play, weighted and timed each frame as core says (Components::Actors::Evaluate), where
        // core has it stand (EvaluatePlacement). No gun in its hand, no legs under upper body clips, no face, events
        // or attached props yet; an actor without clips stands in the players' idle.
        namespace Characters
        {
            using ActorTest::XAnimEntry;
            using ActorTest::XAnimParts;
            constexpr const char* IDLE = "pb_stand_alert";
#ifdef _WIN64
            constexpr std::size_t XMODEL_NUM_BONES = 8;
#else
            constexpr std::size_t XMODEL_NUM_BONES = 4;
#endif
            constexpr std::size_t MAX_ACTORS_DRAWN = 24;
            constexpr std::size_t MAX_ANIMATIONS = 96;
            using SL_FindString_t = std::uint32_t(__cdecl*)(const char* name);

            struct XAnimsHeader
            {
                std::uint32_t size;
                XAnimEntry entries[1];
            };

            struct Built
            {
                std::vector<std::string> models;
                std::vector<std::string> animations;  // the tree's leaves, from entry 1 on
                std::vector<std::pair<std::string, std::string>> attachments;
                std::vector<XAnimParts*> parts;
                std::int32_t handle = -1;
                DObj* obj = nullptr;
                XAnimsHeader* anims = nullptr;
                void* tree = nullptr;
                std::optional<glm::vec3> linkedAt;
                bool drawn = false;  // this frame
            };
            std::map<std::uint32_t, Built> built;  // by actor
            // how far a play of each movement animation goes, told to core once it has the catalog (which forgets
            // what it knew of the animations before)
            std::vector<std::pair<std::string, glm::vec2>> motions;
            std::size_t measuredMotions = 0;

            // How far an animation moves its root in a play: the last key of its delta translation less the first
            // (the game's XAnimParts::deltaPart->trans, keys packed as bytes or shorts scaled into a box). Nothing
            // for an animation without one, or with a single key.
            std::optional<glm::vec2> MeasureMotion(const ActorTest::XAnimParts* parts)
            {
#ifdef _WIN64
                // (XAnimParts::deltaPart; in its XAnimPartTrans the box's size is at 0x14 and the keys' pointer at 0x20)
                constexpr std::size_t DELTA_PART = 0x80, TRANS_SCALE = 0x14, TRANS_FRAMES = 0x20;
#else
                constexpr std::size_t DELTA_PART = 0x54, TRANS_SCALE = 0x10, TRANS_FRAMES = 0x1C;
#endif
                const auto deltaPart = *reinterpret_cast<const std::uint8_t* const*>(
                    reinterpret_cast<const std::uint8_t*>(parts) + DELTA_PART);
                if (!deltaPart)
                    return std::nullopt;
                const auto trans = *reinterpret_cast<const std::uint8_t* const*>(deltaPart);
                if (!trans)
                    return std::nullopt;
                const auto size = *reinterpret_cast<const std::uint16_t*>(trans);
                const bool bytes = trans[2] != 0;
                if (size == 0)
                    return std::nullopt;
                const auto scale = reinterpret_cast<const float*>(trans + TRANS_SCALE);
                const auto frames = *reinterpret_cast<const std::uint8_t* const*>(trans + TRANS_FRAMES);
                if (!frames)
                    return std::nullopt;
                const auto key = [&](std::size_t index, int axis) {
                    return bytes ? static_cast<float>(frames[index * 3 + axis])
                                 : static_cast<float>(reinterpret_cast<const std::uint16_t*>(frames)[index * 3 + axis]);
                };
                return glm::vec2((key(size, 0) - key(0, 0)) * scale[0], (key(size, 1) - key(0, 1)) * scale[1]);
            }
            std::set<std::uint32_t> failed;        // actors that couldn't be built, until the scene changes

            bool UsesHandle(std::int32_t handle)
            {
                return std::ranges::any_of(built, [&](const auto& entry) { return entry.second.handle == handle; });
            }

            bool IsPerson(const Types::Actor& actor)
            {
                return !actor.models.empty() && !actor.placedProp && !actor.effect && !actor.light && !actor.mortar;
            }

            // the animations an actor's tree needs: those of its clips the game has loaded, or the idle for none
            std::vector<std::string> GetAnimations(const Types::Actor& actor)
            {
                std::vector<std::string> names;
                for (const auto& clip : actor.clips)
                    if (ActorTest::animations.contains(clip.animation) && std::ranges::find(names, clip.animation) == names.end())
                        names.push_back(clip.animation);
                if (actor.clips.empty() && ActorTest::animations.contains(IDLE))
                    names.push_back(IDLE);
                // what its legs may play under upper body clips and as it walks (core's list, of those this game has)
                if (!actor.clips.empty())
                    for (const auto& name :
                         Components::Actors::GetLegsLibrary(actor, Components::Actors::GetBody(actor)))
                        if (names.size() < MAX_ANIMATIONS && ActorTest::animations.contains(name) &&
                            std::ranges::find(names, name) == names.end())
                            names.push_back(name);
                return names;
            }

            // What hangs from its bones: its props, each a model on a tag, and a gun in its right hand unless a prop
            // is there (the weapon core names for it if the game has a model named after it, else the first of a few
            // rifles the game has loaded). A prop's offset and turn from its tag aren't applied yet.
            using Attachment = std::pair<std::string, std::string>;  // model, tag
            constexpr const char* GUN_TAG = "tag_weapon_right";

            // The guns' camos, as the game names its world models of them (weapon_m4_arctic); the first is none
            struct Camo
            {
                const char* suffix;
                const char* name;
                std::uint32_t color;
            };
            constexpr Camo CAMOS[] = {{"", "None", 0x404040},
                                      {"woodland", "Woodland", 0x4B5320},
                                      {"desert", "Desert", 0xC2A878},
                                      {"arctic", "Arctic", 0xE8EEF2},
                                      {"digital", "Digital", 0x7A8072},
                                      {"red_urban", "Urban", 0x8A8A8A},
                                      {"red_tiger", "Red Tiger", 0xB02020},
                                      {"blue_tiger", "Blue Tiger", 0x2040B0},
                                      {"orange_fall", "Fall", 0xD07020}};

            // The weapons an actor can be given: the guns' world models the game has loaded (weapon_m4 is "m4_mp"
            // to core), without the camos' and the parts' own models. So an actor has a weapon as far as the editor
            // goes (it gives none a Fire event otherwise), and the model in its hand is that weapon's.
            std::shared_ptr<Types::LoadoutCatalog> MakeWeaponCatalog()
            {
                auto catalog = std::make_shared<Types::LoadoutCatalog>();
                for (const auto& [name, model] : models)
                {
                    if (!name.starts_with("weapon_"))
                        continue;
                    const auto ends = [&](std::string_view suffix) { return name.ends_with(suffix); };
                    if (ends("_clip") || ends("_stow") || ends("_bombsquad") || ends("_mp") || ends("_no_legs") ||
                        std::ranges::any_of(CAMOS, [&](const Camo& camo) {
                            return camo.suffix[0] && ends(std::string("_") + camo.suffix);
                        }))
                        continue;
                    const auto base = name.substr(7);
                    auto display = base;
                    std::ranges::replace(display, '_', ' ');
                    std::ranges::transform(display, display.begin(),
                                           [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
                    Types::LoadoutCatalog::Weapon weapon{};
                    weapon.name = base + "_mp";
                    weapon.displayName = display;
                    weapon.category = "Weapons";
                    weapon.primary = true;
                    weapon.fireTime = 100;
                    catalog->weapons.push_back(std::move(weapon));
                    catalog->variants.push_back({base + "_mp", base + "_mp", {}});
                }
                for (const auto& camo : CAMOS)
                    catalog->camos.push_back({camo.name, camo.color});
                return catalog;
            }

            bool IsLoose(const Types::ActorProp& prop)
            {
                return glm::length(prop.offset) > 0.001f || glm::length(prop.angles) > 0.001f;
            }

            std::vector<Attachment> GetAttachments(const Types::Actor& actor)
            {
                std::vector<Attachment> attachments;
                // (a prop moved or turned from its tag is drawn on its own, where the tag is: see DrawLooseProps)
                for (const auto& prop : actor.props)
                    if (models.contains(prop.model) && !prop.tag.empty() && !IsLoose(prop))
                        attachments.emplace_back(prop.model, prop.tag);
                if (std::ranges::any_of(actor.props, [](const auto& prop) { return prop.tag == GUN_TAG; }))
                    return attachments;
                if (std::ranges::any_of(attachments, [](const auto& each) { return each.second == GUN_TAG; }))
                    return attachments;

                std::string gun;
                if (!actor.weapon.empty())
                {
                    auto base = actor.weapon;
                    if (base.ends_with("_mp"))
                        base.resize(base.size() - 3);
                    if (const auto named = models.find("weapon_" + base); named != models.end())
                        gun = named->first;
                    // (its camo, where the game has the gun's model in it)
                    if (!gun.empty() && actor.camo > 0 && actor.camo < static_cast<std::int32_t>(std::size(CAMOS)))
                        if (const auto painted = models.find(gun + "_" + CAMOS[actor.camo].suffix);
                            painted != models.end())
                            gun = painted->first;
                }
                // (an actor with no weapon chosen holds none: it was given an M4 all the same before, also after its
                // weapon was taken away, 2026-11-26)
                if (!gun.empty())
                    attachments.emplace_back(gun, GUN_TAG);
                return attachments;
            }

            void Release(Built& actor)
            {
                if (actor.obj && actor.handle >= 0 && GetClientDObj(actor.handle) == actor.obj)
                {
                    CrashLog::SetNote("actors: letting a character go");
                    if (actor.linkedAt)
                        reinterpret_cast<R_UnlinkEntity_t>(Addresses::R_UnlinkEntity)(0, actor.handle);
                    reinterpret_cast<Com_SafeClientDObjFree_t>(Addresses::Com_SafeClientDObjFree)(actor.handle, 0);
                    if (Entity(actor.handle)[CENTITY_NEXT_VALID] == 0)
                        std::memset(Entity(actor.handle), 0, CENTITY_SIZE);
                    if (actor.tree)
                        reinterpret_cast<ActorTest::XAnimFreeTree_t>(Addresses::XAnimFreeTree)(actor.tree,
                                                                                               ActorTest::FreeTree);
                    std::free(actor.anims);
                }
                actor.obj = nullptr;
                actor.tree = nullptr;
                actor.anims = nullptr;
                actor.handle = -1;
            }

            void ReleaseAll()
            {
                if (!built.empty())
                    LOG_DEBUG("IW4 actors: letting go of {} character(s)", built.size());
                for (auto& [id, actor] : built)
                    Release(actor);
                built.clear();
                failed.clear();
            }

            // A gun's world model has every part it can be fitted with in it (the heartbeat sensor, the sights, the
            // silencer...), each on a bone of its own, and the game hides those a weapon isn't fitted with (its weapon
            // file's hideTags). An actor's gun is the model alone, so they all showed (the heartbeat sensor, seen
            // 2026-11-26): the bones of the parts are hidden in the model object, as the game hides them
            // (DObj::hidePartBits, a bit a bone from the highest of each 32).
#ifdef _WIN64
            constexpr std::size_t XMODEL_BONE_NAMES = 0x28;
            constexpr std::size_t DOBJ_HIDE_PART_BITS = 0x8C;
#else
            constexpr std::size_t XMODEL_BONE_NAMES = 0x24;  // unsigned short* (script strings), XModel::boneNames
            constexpr std::size_t DOBJ_HIDE_PART_BITS = 0x80;  // unsigned int[6]
#endif
            constexpr std::uintptr_t SL_CONVERT_TO_STRING = Addresses::SL_ConvertToString;
            // (what a gun can be fitted with, by a part of its bone's name: weapon_m4 has tag_acog_2, tag_eotech,
            // tag_foregrip, tag_heartbeat, tag_m203, tag_red_dot, tag_shotgun, tag_silencer, tag_thermal_scope, and
            // tag_sight_off, its iron sights folded down for a scope. All of them showed at once.)
            constexpr std::array HIDDEN_GUN_PARTS{
                std::string_view("heartbeat"), std::string_view("acog"),      std::string_view("eotech"),
                std::string_view("foregrip"),  std::string_view("m203"),      std::string_view("gp25"),
                std::string_view("red_dot"),   std::string_view("reflex"),    std::string_view("shotgun"),
                std::string_view("silencer"),  std::string_view("thermal"),   std::string_view("sight_off"),
            };
            using DObjGetBoneIndex_t = std::int32_t(__cdecl*)(const void* dobj, std::uint32_t name, std::uint8_t* index);

            void HideGunParts(const Types::Actor& actor, const Built& slot, const std::vector<DObjModel_s>& parts)
            {
                if (!slot.obj)
                    return;
                CrashLog::SetNote("actors: hiding the parts a gun isn't fitted with");
                static std::set<std::string> listed;
                const auto bits = reinterpret_cast<std::uint32_t*>(reinterpret_cast<std::uintptr_t>(slot.obj) +
                                                                    DOBJ_HIDE_PART_BITS);
                for (std::size_t part = actor.models.size(); part < parts.size(); ++part)
                {
                    const auto model = reinterpret_cast<const std::uint8_t*>(parts[part].model);
                    const auto modelName = *reinterpret_cast<const char* const*>(model);
                    if (!modelName || !std::string_view(modelName).starts_with("weapon_"))
                        continue;
                    const auto count = model[XMODEL_NUM_BONES];
                    const auto names = *reinterpret_cast<const std::uint16_t* const*>(model + XMODEL_BONE_NAMES);
                    if (!names)
                        continue;
                    std::string all, hidden;
                    for (std::size_t i = 0; i < count; ++i)
                    {
                        const auto text = names[i] ? reinterpret_cast<const char*(__cdecl*)(std::uint32_t)>(
                                                         SL_CONVERT_TO_STRING)(names[i])
                                                   : nullptr;
                        if (!text)
                            continue;
                        const std::string_view name(text);
                        all += std::string(name) + " ";
                        // (tag_flash_silenced is a place for the flash, not a part)
                        if (name.starts_with("tag_flash") ||
                            std::ranges::none_of(HIDDEN_GUN_PARTS, [&](std::string_view word) {
                                return name.find(word) != std::string_view::npos;
                            }))
                            continue;
                        std::uint8_t bone = 254;
                        if (reinterpret_cast<DObjGetBoneIndex_t>(Addresses::DObjGetBoneIndex)(slot.obj, names[i], &bone) &&
                            bone < 192)
                        {
                            bits[bone >> 5] |= 0x80000000u >> (bone & 31);
                            hidden += std::format("{} (bone {}) ", name, bone);
                        }
                    }
                    if (listed.insert(modelName).second)
                        LOG_INFO("IW4 actors: the gun \"{}\" has the bones: {}; hidden on \"{}\": {}", modelName, all,
                                 actor.name, hidden.empty() ? "none" : hidden);
                }
                CrashLog::SetNote("a demo plays");
            }

            bool Build(const Types::Actor& actor, Built& slot)
            {
                slot.models = actor.models;
                slot.animations = GetAnimations(actor);

                std::vector<DObjModel_s> parts;
                std::uint32_t bones = 0;
                for (const auto& name : actor.models)
                {
                    const auto model = models.find(name);
                    if (model == models.end())
                    {
                        // (a model of a team's zone loaded before: the zone is asked for, and the actor built once
                        // the catalog has it)
                        const auto zone = Packs::FindZoneOf(name);
                        LOG_WARN("IW4 actors: \"{}\" isn't built: the game hasn't loaded its model \"{}\"{}", actor.name,
                                 name, zone.empty() ? "" : ", which is being loaded from " + zone);
                        if (!zone.empty())
                            Packs::Request(zone);
                        return false;
                    }
                    bones += reinterpret_cast<const std::uint8_t*>(model->second)[XMODEL_NUM_BONES];
                    parts.push_back({model->second, 0, false});
                }
                slot.attachments = GetAttachments(actor);
                for (const auto& [name, tag] : slot.attachments)
                {
                    // (a tag no model of the game has is no script string: the model is left out)
                    const auto bone = reinterpret_cast<SL_FindString_t>(Addresses::SL_FindString)(tag.c_str());
                    if (bone == 0 || bone > 0xFFFF || parts.size() >= 8)
                    {
                        LOG_WARN("IW4 actors: \"{}\": \"{}\" isn't attached (tag \"{}\")", actor.name, name, tag);
                        continue;
                    }
                    const auto model = models.find(name)->second;
                    bones += reinterpret_cast<const std::uint8_t*>(model)[XMODEL_NUM_BONES];
                    parts.push_back({model, static_cast<std::uint16_t>(bone), false});
                    LOG_DEBUG("IW4 actors: \"{}\" holds \"{}\" on {}", actor.name, name, tag);
                }
                const auto handle = FindFreeHandle();
                if (!handle || parts.size() > 8)
                {
                    LOG_WARN("IW4 actors: \"{}\" isn't built: the game has no room for another model", actor.name);
                    return false;
                }

                CrashLog::SetNote("actors: making a character's animation tree");
                slot.parts.clear();
                if (!slot.animations.empty())
                {
                    const auto count = slot.animations.size();
                    slot.anims = static_cast<XAnimsHeader*>(
                        std::calloc(1, offsetof(XAnimsHeader, entries) + sizeof(XAnimEntry) * (count + 1)));
                    slot.anims->size = static_cast<std::uint32_t>(count + 1);
                    slot.anims->entries[0].numAnims = static_cast<std::uint16_t>(count);
                    slot.anims->entries[0].blend.children = 1;
                    for (std::size_t i = 0; i < count; ++i)
                    {
                        slot.parts.push_back(ActorTest::animations.find(slot.animations[i])->second);
                        slot.anims->entries[i + 1].parts = slot.parts.back();
                    }
                    slot.tree = reinterpret_cast<ActorTest::XAnimCreateTree_t>(Addresses::XAnimCreateTree)(
                        reinterpret_cast<ActorTest::XAnims*>(slot.anims), ActorTest::AllocTree);
                }

                CrashLog::SetNote("actors: making a character's model object");
                std::memset(Entity(*handle), 0, CENTITY_SIZE);
                slot.obj = reinterpret_cast<Com_ClientDObjCreate_t>(Addresses::Com_ClientDObjCreate)(
                    parts.data(), static_cast<std::uint16_t>(parts.size()), slot.tree, *handle, 0);
                if (!slot.obj)
                {
                    std::free(slot.tree);
                    std::free(slot.anims);
                    slot.tree = nullptr;
                    slot.anims = nullptr;
                    LOG_WARN("IW4 actors: \"{}\" isn't built: the game didn't make its model object", actor.name);
                    return false;
                }
                slot.handle = *handle;
                released = false;
                HideGunParts(actor, slot, parts);
                LOG_INFO("IW4 actors: \"{}\" built as the game's entity {}: {} model(s), {} bones, {} animation(s)",
                         actor.name, slot.handle, parts.size(), bones, slot.animations.size());
                return true;
            }

            // The props moved or turned from their tags: each a model of its own (as the scene's props are), put where
            // the game has the tag's bone now, moved along the bone's axes by the prop's offset and turned from them
            // by its angles. The bone is where the game's skeleton of the character has it.
            using DObjGetBoneIndex_t = std::int32_t(__cdecl*)(const void* dobj, std::uint32_t name, std::uint8_t* index);

            void DrawLooseProps(const Types::Actor& actor, const Built& slot)
            {
                for (std::size_t i = 0; i < actor.props.size() && i < 16; ++i)
                {
                    const auto& prop = actor.props[i];
                    if (!IsLoose(prop) || prop.tag.empty())
                        continue;
                    const auto name = reinterpret_cast<SL_FindString_t>(Addresses::SL_FindString)(prop.tag.c_str());
                    std::uint8_t bone = 254;
                    if (name == 0 ||
                        !reinterpret_cast<DObjGetBoneIndex_t>(Addresses::DObjGetBoneIndex)(slot.obj, name, &bone))
                        continue;
                    float axis[9]{}, origin[3]{};
                    CrashLog::SetNote("actors: finding the bone a prop is on");
                    if (!Functions::GetWorldBoneMatrix(Entity(slot.handle), slot.obj, bone, axis, origin))
                        continue;

                    // (the bone's forward, left and up in the world; the prop's own, from its angles, along those)
                    const glm::vec3 forward(axis[0], axis[1], axis[2]), left(axis[3], axis[4], axis[5]),
                        up(axis[6], axis[7], axis[8]);
                    const auto point =
                        glm::vec3(origin[0], origin[1], origin[2]) + forward * prop.offset.x + left * prop.offset.y +
                        up * prop.offset.z;
                    const auto local = MathUtils::AnglesToAxis(prop.angles);
                    glm::mat3x3 world;
                    for (int row = 0; row < 3; ++row)
                        world[row] = forward * local[row][0] + left * local[row][1] + up * local[row][2];
                    // (the scene's props are keyed by their actor: these by the character and the prop's place)
                    const auto key = 0x80000000u | ((actor.id & 0xFFFFF) << 4) | static_cast<std::uint32_t>(i);
                    Props::Draw(key, prop.model, point, MathUtils::AxisToAngles(world));
                }
            }

            // ---- posing: bones turned from what the animations give them ---------------------------------------------
            // The game works a model object's skeleton out a bone at a time, as bones are asked for, each from its
            // parent's finished matrix (DObj::skel.mat, a quaternion and a place per bone, in the world about the
            // camera). So a bone is asked for first (which finishes it and the bones above it), then turned in place
            // about its own axes: every bone below it, worked out later in the frame for drawing, follows. Bones are
            // done from the root outwards, so a turned bone under a turned bone gets both.
#ifdef _WIN64
            constexpr std::size_t DOBJ_SKEL_MAT = 0x80;
#else
            constexpr std::size_t DOBJ_SKEL_MAT = 0x78;  // DObjAnimMat* (0x20 each: quat x y z w, trans, weight)
#endif
            void PoseBones(const Built& slot, const std::map<std::string, glm::vec3, std::less<>>& turns)
            {
                if (turns.empty())
                    return;
                std::vector<std::pair<std::uint8_t, glm::vec3>> bones;
                for (const auto& [tag, degrees] : turns)
                {
                    const auto name = reinterpret_cast<SL_FindString_t>(Addresses::SL_FindString)(tag.c_str());
                    std::uint8_t bone = 254;
                    if (name != 0 &&
                        reinterpret_cast<DObjGetBoneIndex_t>(Addresses::DObjGetBoneIndex)(slot.obj, name, &bone))
                        bones.emplace_back(bone, degrees);
                }
                std::ranges::sort(bones, {}, [](const auto& each) { return each.first; });
                for (const auto& [bone, degrees] : bones)
                {
                    float axis[9]{}, origin[3]{};
                    CrashLog::SetNote("actors: posing a bone");
                    if (!Functions::GetWorldBoneMatrix(Entity(slot.handle), slot.obj, bone, axis, origin))
                        continue;
                    const auto mats = *reinterpret_cast<float**>(reinterpret_cast<std::uintptr_t>(slot.obj) + DOBJ_SKEL_MAT);
                    if (!mats)
                        continue;
                    const auto mat = mats + bone * 8;
                    const glm::quat was(mat[3], mat[0], mat[1], mat[2]);  // (glm's order is w x y z)
                    const auto now = glm::normalize(was * glm::quat(glm::radians(degrees)));
                    mat[0] = now.x;
                    mat[1] = now.y;
                    mat[2] = now.z;
                    mat[3] = now.w;
                    mat[7] = 2.0f;  // (the weight the game keeps with a unit quaternion)
                }
            }

            void Draw(const Types::Actor& actor, std::uint32_t tick)
            {
                auto found = built.find(actor.id);
                if (found != built.end() &&
                    (found->second.models != actor.models || found->second.animations != GetAnimations(actor) ||
                     found->second.attachments != GetAttachments(actor) ||
                     GetClientDObj(found->second.handle) != found->second.obj ||
                     Entity(found->second.handle)[CENTITY_NEXT_VALID] != 0))
                {
                    Release(found->second);
                    built.erase(found);
                    found = built.end();
                }
                if (found == built.end())
                {
                    if (failed.contains(actor.id) || built.size() >= MAX_ACTORS_DRAWN)
                        return;
                    Built slot;
                    if (!Build(actor, slot))
                    {
                        failed.insert(actor.id);
                        return;
                    }
                    found = built.emplace(actor.id, std::move(slot)).first;
                }
                auto& slot = found->second;
                slot.drawn = false;

                // what it plays now: each leaf's weight and how far through it is
                if (slot.tree)
                {
                    std::vector<float> weights(slot.animations.size(), 0.0f), times(slot.animations.size(), 0.0f);
                    if (actor.clips.empty())
                    {
                        weights[0] = 1.0f;
                        const auto length = slot.parts[0]->framerate > 0.0f
                                                ? slot.parts[0]->numframes / slot.parts[0]->framerate
                                                : 1.0f;
                        times[0] = std::fmod(tick / 1000.0f, std::max(length, 0.05f)) / std::max(length, 0.05f);
                    }
                    else
                    {
                        // the clips with the legs under the upper body ones, weighed as the game's tree blends them per
                        // bone (as T6's module does it)
                        const auto layers =
                            Components::Actors::GetLayers(actor, tick, Components::Actors::GetBody(actor));
                        const auto shown = ActorLogic::WeighLayers(
                            layers, [](const std::string&) { return PoseLogic::SpineKind::AtRest; });
                        for (const auto& each : shown.animations)
                        {
                            const auto& name = each.clip ? each.clip->animation : each.animation;
                            const auto leaf = std::ranges::find(slot.animations, name);
                            if (leaf == slot.animations.end())
                                continue;
                            const auto index = static_cast<std::size_t>(leaf - slot.animations.begin());
                            const auto parts = slot.parts[index];
                            const auto length =
                                std::max(parts->framerate > 0.0f ? parts->numframes / parts->framerate : 1.0f, 0.05f);
                            const bool loops = each.clip ? each.clip->loop : true;
                            weights[index] += each.weight;
                            times[index] = loops ? std::fmod(std::max(each.time, 0.0f), length) / length
                                                 : std::clamp(each.time / length, 0.0f, 0.999f);
                        }
                    }
                    CrashLog::SetNote("actors: setting a character's animations");
                    for (std::size_t i = 0; i < weights.size(); ++i)
                    {
                        reinterpret_cast<ActorTest::XAnimSetCompleteGoalWeight_t>(Addresses::XAnimSetCompleteGoalWeight)(
                            slot.obj, static_cast<std::uint32_t>(i + 1), std::clamp(weights[i], 0.0f, 1.0f), 0.0f, 1.0f,
                            0, 0, 0);
                        if (weights[i] > 0.0f)
                            reinterpret_cast<ActorTest::XAnimSetTime_t>(Addresses::XAnimSetTime)(
                                slot.tree, static_cast<std::uint32_t>(i + 1), std::clamp(times[i], 0.0f, 0.999f));
                    }
                }

                const auto placement = Components::Actors::EvaluatePlacement(actor, tick);
                const auto pose = reinterpret_cast<cpose_t*>(Entity(slot.handle));
                for (int i = 0; i < 3; ++i)
                    pose->origin[i] = placement.position[i];
                pose->angles[0] = 0.0f;
                pose->angles[1] = placement.yaw;
                pose->angles[2] = 0.0f;
                // (with the entity where it stands: the skeleton is worked out from there)
                if (!actor.pose.empty())
                {
                    std::map<std::string, glm::vec3, std::less<>> turns;
                    for (const auto& bone : actor.pose)
                        turns[bone.bone] = Types::EvaluatePose(bone.keys, tick);
                    PoseBones(slot, turns);
                }
                if (!slot.linkedAt || glm::distance(*slot.linkedAt, placement.position) > 1.0f)
                {
                    CrashLog::SetNote("actors: linking a character into the map's visibility cells");
                    const auto radius =
                        *reinterpret_cast<float*>(reinterpret_cast<std::uintptr_t>(slot.obj) + DOBJ_RADIUS) +
                        LINK_RADIUS_MARGIN;
                    LinkEntity(slot.handle, pose->origin,
                                                                                      radius);
                    slot.linkedAt = placement.position;
                }
                float lightingOrigin[3] = {placement.position.x, placement.position.y, placement.position.z + 32.0f};
                CrashLog::SetNote("actors: adding a character to the frame's scene");
                reinterpret_cast<R_AddDObjToScene_t>(Addresses::R_AddDObjToScene)(slot.obj, pose, slot.handle, 0,
                                                                                  lightingOrigin, 0.0f);
                slot.drawn = true;
                DrawLooseProps(actor, slot);
            }

            // ---- events: a gun's muzzle flash, and effects on a bone -------------------------------------------------
            // As the timeline plays over an actor's Fire event, each shot plays the game's own muzzle flash effect on
            // the gun's tag_flash (the game's bolted effects, as its own guns' are); a Hit or Effect event plays its
            // effect on its bone. No sound, tracer, casing or bullet hit yet.
            constexpr std::int32_t ASSET_TYPE_FX = 0x1E;
            constexpr std::uint32_t MAX_EVENT_STEP = 500;  // ticks: further than this in a frame is a jump, not playing
            using CG_PlayBoltedEffect_t = void(__cdecl*)(std::int32_t localClientNum, void* fx, std::int32_t dobjHandle,
                                                         std::uint32_t boneName);
            std::map<std::string, void*, std::less<>> effects;
            std::optional<std::uint32_t> eventsTick;
            constexpr const char* MUZZLE_FLASHES[] = {"muzzleflashes/m16_flash_wv", "muzzleflashes/ak47_flash_wv",
                                                     "muzzleflashes/standardflashworld"};

            void __cdecl CollectEffect(XAssetHeader header, void* userdata)
            {
                const auto name = header.data ? *static_cast<const char**>(header.data) : nullptr;
                if (name && name[0] && name[0] != ',')
                    static_cast<std::map<std::string, void*, std::less<>>*>(userdata)->emplace(name, header.data);
            }

            // the gunshot: the sound others hear of a rifle (the game's aliases named ..._fire_npc), an M4's or an
            // M16's first
            constexpr std::int32_t ASSET_TYPE_SOUND = 0xB;
            using Com_PickSoundAlias_t = void*(__cdecl*)(const char* name);
            using SND_PlaySoundAlias_t = std::int32_t(__cdecl*)(void* alias, std::int32_t entnum, const float* origin,
                                                               std::int32_t timeshift, std::int32_t system);
            std::set<std::string, std::less<>> sounds;
            std::string gunSound;

            void __cdecl CollectSound(XAssetHeader header, void* userdata)
            {
                const auto name = header.data ? *static_cast<const char**>(header.data) : nullptr;
                if (name && name[0] && name[0] != ',')
                    static_cast<std::set<std::string, std::less<>>*>(userdata)->emplace(name);
            }

            void FindGunSound()
            {
                gunSound.clear();
                for (const auto wanted : {"weap_m4carbine_fire_npc", "weap_m4_fire_npc", "weap_m16_fire_npc"})
                    if (gunSound.empty() && sounds.contains(wanted))
                        gunSound = wanted;
                for (const auto part : {"m4", "m16", "ak47", ""})
                    for (const auto& name : sounds)
                        if (gunSound.empty() && name.ends_with("_fire_npc") && name.find(part) != std::string::npos)
                            gunSound = name;
                LOG_INFO("IW4 actors: {} sounds loaded; a gun's shot is \"{}\"", sounds.size(), gunSound);
            }

            void PlaySound(const std::string& name, glm::vec3 point)
            {
                if (name.empty())
                    return;
                // (the sounds' functions aren't found in the 64-bit game yet)
                if (!Addresses::Com_PickSoundAlias || !Addresses::SND_PlaySoundAlias)
                    return;
                CrashLog::SetNote("actors: playing a sound");
                const auto alias = reinterpret_cast<Com_PickSoundAlias_t>(Addresses::Com_PickSoundAlias)(name.c_str());
                if (!alias)
                    return;
                const float origin[3] = {point.x, point.y, point.z};
                reinterpret_cast<SND_PlaySoundAlias_t>(Addresses::SND_PlaySoundAlias)(alias, ENTITYNUM_NONE, origin, 0, 1);
            }

            // the effect library's pictures: each effect asked for, played once where it was asked, facing up
            void PlayEffectShots()
            {
                for (const auto& shot : Components::Props::TakeEffectShots())
                {
                    const auto found = effects.find(shot.effect);
                    if (found == effects.end() || !found->second)
                        continue;
                    const float origin[3] = {shot.origin.x, shot.origin.y, shot.origin.z};
                    // (its forward axis up, as the game plays an explosion on the ground)
                    const float axis[9] = {0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, -1.0f, 0.0f, 0.0f};
                    CrashLog::SetNote("effects: playing one for its picture");
                    using FX_PlayOrientedEffect_t = void(__cdecl*)(std::int32_t localClientNum, void* fx,
                                                                   std::int32_t msecBegin, const float* origin,
                                                                   const float* axis);
                    reinterpret_cast<FX_PlayOrientedEffect_t>(Addresses::FX_PlayOrientedEffect)(
                        0, found->second, *reinterpret_cast<std::int32_t*>(Addresses::CgTime), origin, axis);
                }
            }

            void* FindMuzzleFlash()
            {
                for (const auto name : MUZZLE_FLASHES)
                    if (const auto found = effects.find(name); found != effects.end())
                        return found->second;
                for (const auto& [name, fx] : effects)
                    if (name.starts_with("muzzleflashes/") && name.ends_with("_wv"))
                        return fx;
                for (const auto& [name, fx] : effects)
                    if (name.starts_with("muzzleflashes/"))
                        return fx;
                return nullptr;
            }

            void PlayOn(const Built& slot, void* fx, const std::string& tag)
            {
                const auto name = reinterpret_cast<SL_FindString_t>(Addresses::SL_FindString)(tag.c_str());
                if (!fx || name == 0)
                    return;
                // Played where the bone is now, turned as it is, and not bolted to it: the game ends an effect bolted
                // to an entity it doesn't have in the demo's snapshot, which ours never are (no flash was ever seen).
                std::uint8_t bone = 254;
                float axis[9]{}, origin[3]{};
                CrashLog::SetNote("actors: finding the bone an effect plays on");
                const bool found =
                    reinterpret_cast<DObjGetBoneIndex_t>(Addresses::DObjGetBoneIndex)(slot.obj, name, &bone) &&
                    Functions::GetWorldBoneMatrix(Entity(slot.handle), slot.obj, bone, axis, origin);
                static int told = 0;
                if (told < 4 && ++told)
                    LOG_DEBUG("IW4 actors: an effect on {}: {} ({:.0f} {:.0f} {:.0f}, forward {:.2f} {:.2f} {:.2f})", tag,
                              found ? "the bone is there" : "the character has no such bone", origin[0], origin[1],
                              origin[2], axis[0], axis[1], axis[2]);
                if (!found)
                    return;
                CrashLog::SetNote("actors: playing an effect on a character's bone");
                using FX_PlayOrientedEffect_t = void(__cdecl*)(std::int32_t localClientNum, void* fx,
                                                               std::int32_t msecBegin, const float* origin,
                                                               const float* axis);
                reinterpret_cast<FX_PlayOrientedEffect_t>(Addresses::FX_PlayOrientedEffect)(
                    0, fx, *reinterpret_cast<std::int32_t*>(Addresses::CgTime), origin, axis);
            }

            // A shot's bullet: from the gun's tag_flash the way it points (a little off, as bullets go), to what the map
            // has there. The game's own tracer is drawn along it (CG_SpawnTracer, with a weapon of the match that has
            // one), and one of the map's bullet hit effects played where it lands, turned to the surface.
            using CG_SpawnTracer_t = void(__cdecl*)(std::int32_t localClientNum, const float* start, const float* end,
                                                    const std::uint8_t* shooter, std::int32_t weaponIndex);
#ifdef _WIN64
            constexpr std::size_t CENTITY_NUMBER = 0xE8;
#else
            constexpr std::size_t CENTITY_NUMBER = 0xDC;  // the entity's number, which the game compares with the player's
#endif
            std::optional<std::int32_t> tracerWeapon;  // (0: no weapon of the match has a tracer)

            std::int32_t FindTracerWeapon()
            {
                if (tracerWeapon)
                    return *tracerWeapon;
                tracerWeapon = 0;
                // (CG_SpawnTracer isn't found in the 64-bit game yet: no tracers there)
                if (!Addresses::CG_SpawnTracer)
                    return 0;
                std::int32_t any = 0;
#ifdef _WIN64
                constexpr std::size_t TRACER_TYPE = 0x788;  // (as CG_SpawnTracer reads it there)
#else
                constexpr std::size_t TRACER_TYPE = 0x5C0;  // in the game's WeaponDef
#endif
                // (through the game's own BG_GetWeaponDef: IW4x moves the table it reads to one of its own)
                using BG_GetWeaponDef_t = const std::uint8_t*(__cdecl*)(std::int32_t index);
                const auto get = reinterpret_cast<BG_GetWeaponDef_t>(Addresses::BG_GetWeaponDef);
                for (std::int32_t index = 1; index < 256 && *tracerWeapon == 0; ++index)
                {
                    MEMORY_BASIC_INFORMATION info{};
                    const auto def = get(index);
                    if (!def || !VirtualQuery(def + TRACER_TYPE, &info, sizeof(info)) ||
                        info.State != MEM_COMMIT || (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
                        continue;
                    if (*reinterpret_cast<const void* const*>(def + TRACER_TYPE))
                        tracerWeapon = index;
                    else if (any == 0)
                        any = index;
                }
                // (a weapon without a tracer of its own gets the game's default one)
                const bool own = *tracerWeapon != 0;
                if (!own)
                    tracerWeapon = any;
                LOG_INFO("IW4 actors: tracers are {}",
                         *tracerWeapon ? std::format("those of the match's weapon {}{}", *tracerWeapon,
                                                     own ? "" : " (the game's default tracer)")
                                       : "off: the match has no weapons");
                return *tracerWeapon;
            }

            void* FindImpact()
            {
                for (const auto name : {"impacts/large_concrete_1", "impacts/small_concrete", "impacts/default_hit",
                                        "impacts/large_metalhit_1", "impacts/small_metalhit_1"})
                    if (const auto found = effects.find(name); found != effects.end())
                        return found->second;
                for (const auto part : {"concrete", "default", "metal", "brick", ""})
                    for (const auto& [name, fx] : effects)
                        if (name.starts_with("impacts/") && name.find(part) != std::string::npos &&
                            name.find("flesh") == std::string::npos)
                            return fx;
                return nullptr;
            }

            void Shoot(const Built& slot, const Types::ActorEvent& event, std::uint32_t shot)
            {
                const auto name = reinterpret_cast<SL_FindString_t>(Addresses::SL_FindString)("tag_flash");
                std::uint8_t bone = 254;
                float axis[9]{}, origin[3]{};
                if (name == 0 || !reinterpret_cast<DObjGetBoneIndex_t>(Addresses::DObjGetBoneIndex)(slot.obj, name, &bone) ||
                    !Functions::GetWorldBoneMatrix(Entity(slot.handle), slot.obj, bone, axis, origin))
                    return;
                // (off its line by up to the event's spread in degrees, a degree where it has none: the same for the
                // same shot, so a frame recorded twice is the same twice)
                const auto spread = glm::radians(event.spread >= 0.0f ? event.spread : 1.0f);
                const auto noise = [&](std::uint32_t salt) {
                    auto value = (event.tick + shot * 7919u + salt * 104729u) * 2654435761u;
                    value ^= value >> 15;
                    return (value & 0xFFFF) / 32767.5f - 1.0f;
                };
                const glm::vec3 forward(axis[0], axis[1], axis[2]), left(axis[3], axis[4], axis[5]),
                    up(axis[6], axis[7], axis[8]);
                const auto direction =
                    glm::normalize(forward + left * (std::tan(spread) * noise(1)) + up * (std::tan(spread) * noise(2)));
                const glm::vec3 start(origin[0], origin[1], origin[2]);
                CrashLog::SetNote("actors: tracing a shot");
                const auto hit = Trace(start, start + direction * 8000.0f);

                static bool told = false;
                const auto fx = event.hits && hit.hit ? FindImpact() : nullptr;
                const auto weapon = event.tracers ? FindTracerWeapon() : 0;
                if (!std::exchange(told, true))
                    LOG_INFO("IW4 actors: a shot goes from {:.0f} {:.0f} {:.0f} to {:.0f} {:.0f} {:.0f} ({}, {}, {})",
                             start.x, start.y, start.z, hit.point.x, hit.point.y, hit.point.z,
                             hit.hit ? "the map is hit there" : "nothing is hit", weapon ? "with a tracer" : "no tracer",
                             fx ? "with the hit's effect" : "no hit effect");
                if (weapon)
                {
                    const float from[3] = {start.x, start.y, start.z};
                    const float to[3] = {hit.point.x, hit.point.y, hit.point.z};
                    CrashLog::SetNote("actors: spawning a tracer");
                    // (the shooter's entity is read for whose tracer it is: ours says it isn't the player's own)
                    const auto shooter = Entity(slot.handle);
                    *reinterpret_cast<std::int32_t*>(shooter + CENTITY_NUMBER) = slot.handle;
                    reinterpret_cast<CG_SpawnTracer_t>(Addresses::CG_SpawnTracer)(0, from, to, shooter, weapon);
                }
                if (fx)
                {
                    // (the effect's forward is out of the surface)
                    const auto normal = glm::length(hit.normal) > 0.5f ? glm::normalize(hit.normal) : -direction;
                    const auto other = std::abs(normal.z) < 0.9f ? glm::vec3(0, 0, 1) : glm::vec3(1, 0, 0);
                    const auto side = glm::normalize(glm::cross(other, normal));
                    const auto third = glm::cross(normal, side);
                    const float hitAxis[9] = {normal.x, normal.y, normal.z, side.x, side.y, side.z,
                                              third.x,  third.y,  third.z};
                    const auto point = hit.point + normal * 0.5f;
                    const float at[3] = {point.x, point.y, point.z};
                    using FX_PlayOrientedEffect_t = void(__cdecl*)(std::int32_t localClientNum, void* fx,
                                                                   std::int32_t msecBegin, const float* origin,
                                                                   const float* axis);
                    CrashLog::SetNote("actors: playing a bullet's hit effect");
                    reinterpret_cast<FX_PlayOrientedEffect_t>(Addresses::FX_PlayOrientedEffect)(
                        0, fx, *reinterpret_cast<std::int32_t*>(Addresses::CgTime), at, hitAxis);
                }
            }

            void PlayEvents(std::uint32_t tick)
            {
                const auto from = eventsTick;
                eventsTick = tick;
                if (!from || tick <= *from || tick - *from > MAX_EVENT_STEP)
                    return;
                for (const auto& actor : scene)
                {
                    const auto found = built.find(actor.id);
                    if (found == built.end() || !found->second.drawn || actor.events.empty())
                        continue;
                    for (const auto& fired : Components::Actors::GetFiredEvents(actor, *from, tick))
                    {
                        if (!fired.event)
                            continue;
                        if (fired.event->type == Types::ActorEventType::Fire)
                        {
                            static bool told = false;
                            const auto flash = FindMuzzleFlash();
                            if (!std::exchange(told, true))
                                LOG_INFO("IW4 actors: \"{}\" fires ({})", actor.name,
                                         flash ? "the game's muzzle flash on tag_flash" : "no muzzle flash is loaded");
                            PlayOn(found->second, flash, "tag_flash");
                            if (fired.event->tracers || fired.event->hits)
                                Shoot(found->second, *fired.event, fired.shot);
                            if (found->second.linkedAt)
                                PlaySound(gunSound, *found->second.linkedAt + glm::vec3(0.0f, 0.0f, 48.0f));
                        }
                        else if (fired.event->type == Types::ActorEventType::Hit ||
                                 fired.event->type == Types::ActorEventType::Effect)
                        {
                            if (const auto fx = effects.find(fired.event->effect); fx != effects.end())
                                PlayOn(found->second, fx->second, fired.event->tag);
                        }
                    }
                }
            }

            void DrawAll()
            {
                const auto tick = Components::Playback::GetActorTick();
                for (auto& [id, slot] : built)
                    slot.drawn = false;
                // The animation library's preview: the animation under the mouse plays on the selected actor in
                // place of its clips, by the clock (so it plays while the demo is paused), or is held at a moment for
                // its picture. The actor itself isn't changed.
                const auto previewed = Components::Props::GetAnimationPreview();
                const auto selected = Components::Actors::GetSelected();
                static std::string previewedLast;
                static std::chrono::steady_clock::time_point previewedSince;
                if (previewed.value_or(std::string()) != previewedLast)
                {
                    previewedLast = previewed.value_or(std::string());
                    previewedSince = std::chrono::steady_clock::now();
                }
                for (const auto& actor : scene)
                {
                    if (!IsPerson(actor) || actor.hidden)
                        continue;
                    if (previewed && selected && actor.id == *selected)
                    {
                        auto playing = actor;
                        const auto held = Components::Props::GetAnimationPreviewSeconds();
                        const auto seconds =
                            held.value_or(std::chrono::duration<float>(std::chrono::steady_clock::now() - previewedSince)
                                              .count());
                        playing.clips = {Types::ActorClip{.id = 0x7FFFFFF0,
                                                          .animation = *previewed,
                                                          .start = tick,
                                                          .length = 600000,
                                                          .offset = seconds,
                                                          .loop = !held.has_value(),
                                                          .blendIn = 0,
                                                          .moves = false,
                                                          .notetrackShots = false,
                                                          .notetrackSounds = false,
                                                          .rootMotion = false}};
                        Draw(playing, tick);
                    }
                    else if (Components::Actors::IsVisible(actor, tick))
                        Draw(actor, tick);
                }
                PlayEvents(tick);
                PlayEffectShots();

                // (an actor hidden for now keeps what was built for it; one that is gone doesn't)
                std::erase_if(built, [](auto& entry) {
                    const bool gone = std::ranges::find(scene, entry.first, &Types::Actor::id) == scene.end();
                    // (drawn is kept for this frame's events, and set anew by the next frame's Draw)
                    if (gone)
                        Release(entry.second);
                    return gone;
                });
            }

            // "body_hero_ghost_socom" -> "Hero ghost socom"
            std::string MakeName(std::string_view body)
            {
                for (const auto prefix : {"mp_body_", "body_"})
                    if (body.starts_with(prefix))
                        body.remove_prefix(std::strlen(prefix));
                std::string name(body);
                std::ranges::replace(name, '_', ' ');
                if (!name.empty())
                    name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
                return name;
            }

            std::vector<std::string> Split(std::string_view text)
            {
                std::vector<std::string> words;
                std::size_t start = 0;
                while (start <= text.size())
                {
                    const auto end = std::min(text.find('_', start), text.size());
                    if (end > start)
                        words.emplace_back(text.substr(start, end - start));
                    start = end + 1;
                }
                return words;
            }
        }  // namespace Characters

        // For testing without anyone at the game: a file "iris\add-actor.txt" (a part of a body's name, of a head's or
        // "-", and of an animation's or nothing) adds an actor to core's scene where the camera looks, as the Actors
        // tab would: it is then drawn, saved and edited like any other.
        void CheckAddActorFile()
        {
            static int framesUntilCheck = 0;
            if (--framesUntilCheck > 0)
                return;
            framesUntilCheck = 30;
            std::error_code error;
            const auto file = ActorTest::GetIrisFolder() / "add-actor.txt";
            if (!std::filesystem::exists(file, error))
                return;
            std::string body, head, animation, path;
            {
                std::ifstream stream(file);
                std::getline(stream, body);
                std::getline(stream, head);
                std::getline(stream, animation);
                std::getline(stream, path);
            }
            std::filesystem::remove(file, error);
            for (auto text : {&body, &head, &animation, &path})
                while (!text->empty() && std::isspace(static_cast<unsigned char>(text->back())))
                    text->pop_back();

            // (a first line "remove <id>" takes an actor out of the scene again)
            if (body == "list" || body == "clear")
            {
                for (const auto& actor : Components::Actors::GetActors())
                {
                    LOG_INFO("IW4 actors: actor {} \"{}\" at {:.0f} {:.0f} {:.0f}, {} clip(s){}", actor.id, actor.name,
                             actor.position.x, actor.position.y, actor.position.z, actor.clips.size(),
                             body == "clear" ? ": removed" : "");
                    if (body == "clear")
                        Components::Actors::Remove(actor.id);
                }
                return;
            }
            // ("pack <zone>" loads one of IW4x's team zones; "fire" has every actor fire a burst in a moment)
            // ("play", "pause" and "seek <tick>" work the timeline; "weapon <name>" gives every actor that weapon;
            // "cmd <text>" is a console command)
            if (body == "play" || body == "pause")
            {
                if (Components::Playback::IsPaused() == (body == "play"))
                    Components::Playback::TogglePaused();
                LOG_INFO("IW4 actors: add-actor.txt: {} at tick {}", body, Components::Playback::GetActorTick());
                return;
            }
            // ("cam <x> <y> <z> <tx> <ty> <tz>" puts the free camera at a point looking at another; "camactor <n>
            // <distance> <height> <degrees>" puts it that far from the n-th actor, around it by the degrees from its
            // front)
            if (body.starts_with("cam ") || body.starts_with("camactor "))
            {
                glm::vec3 from{}, to{};
                if (body.starts_with("cam "))
                {
                    std::istringstream words(body.substr(4));
                    words >> from.x >> from.y >> from.z >> to.x >> to.y >> to.z;
                }
                else
                {
                    std::istringstream words(body.substr(9));
                    std::size_t index = 0;
                    float distance = 100.0f, height = 50.0f, degrees = 0.0f;
                    words >> index >> distance >> height >> degrees;
                    const auto actors = Components::Actors::GetActors();
                    if (index >= actors.size())
                        return;
                    const auto placement =
                        Components::Actors::EvaluatePlacement(actors[index], Components::Playback::GetActorTick());
                    const auto angle = glm::radians(placement.yaw + degrees);
                    to = placement.position + glm::vec3(0.0f, 0.0f, height);
                    from = to + glm::vec3(std::cos(angle), std::sin(angle), 0.0f) * distance;
                }
                auto& cameras = Components::CameraManager::Get();
                // (switching to the free camera starts it where the view was: it is placed after that)
                cameras.SetActiveCamera(Components::Camera::Mode::Free);
                auto& camera = cameras.GetCamera(Components::Camera::Mode::Free);
                camera->GetPosition() = from;
                camera->SetForwardVector(glm::normalize(to - from));
                LOG_INFO("IW4 actors: add-actor.txt: the free camera is at {:.0f} {:.0f} {:.0f} looking at {:.0f} {:.0f} "
                         "{:.0f}",
                         from.x, from.y, from.z, to.x, to.y, to.z);
                return;
            }
            // ("fog <r> <g> <b> <start> <half distance> <opacity>" sets the fog; "fog off" is the map's again)
            if (body.starts_with("fog "))
            {
                Types::Fog fog;
                std::istringstream words(body.substr(4));
                if (body == "fog off")
                    Mod::GetGameInterface()->SetFog(std::nullopt);
                else
                {
                    words >> fog.color.x >> fog.color.y >> fog.color.z >> fog.start >> fog.halfDistance >> fog.maxOpacity;
                    Mod::GetGameInterface()->SetFog(fog);
                }
                LOG_INFO("IW4 actors: add-actor.txt: {}", body);
                return;
            }
            // ("pass world", "pass green" and "pass all" are a recording's World only and Green screen passes, and none)
            if (body.starts_with("pass "))
            {
                Components::Rendering::SetVisibleElements(body == "pass world"   ? Components::VisibleElements::OnlyWorld
                                                          : body == "pass green" ? Components::VisibleElements::OnlyPlayers
                                                                                 : Components::VisibleElements::Everything);
                LOG_INFO("IW4 actors: add-actor.txt: {}", body);
                return;
            }
            // ("tab demo|camera|look|scene|record" shows a tab of the side panel; "select <n>" selects the n-th actor)
            if (body.starts_with("tab "))
            {
                constexpr std::array NAMES{"demo", "camera", "look", "scene", "record"};
                for (std::size_t i = 0; i < NAMES.size(); ++i)
                    if (body.substr(4) == NAMES[i])
                        UI::UIManager::Get().SelectTab(static_cast<UI::Tab>(i),
                                                       i == 3 ? UI::Page::Actors : UI::Page::None);
                LOG_INFO("IW4 actors: add-actor.txt: {}", body);
                return;
            }
            // ("bones <name> <name>..." says which of those bones the first character drawn has)
            if (body.starts_with("bones "))
            {
                std::istringstream words(body.substr(6));
                std::string name, has, lacks;
                while (words >> name && !Characters::built.empty())
                {
                    const auto string =
                        reinterpret_cast<Characters::SL_FindString_t>(Addresses::SL_FindString)(name.c_str());
                    std::uint8_t bone = 254;
                    const bool found = string != 0 && reinterpret_cast<Characters::DObjGetBoneIndex_t>(Addresses::DObjGetBoneIndex)(
                                                          Characters::built.begin()->second.obj, string, &bone);
                    (found ? has : lacks) += name + " ";
                }
                LOG_INFO("IW4 actors: add-actor.txt: bones it has: {}; hasn't: {}", has, lacks);
                return;
            }
            if (body.starts_with("select "))
            {
                const auto actors = Components::Actors::GetActors();
                const auto index = static_cast<std::size_t>(std::atoi(body.c_str() + 7));
                if (index < actors.size())
                    Components::Actors::Select(actors[index].id);
                LOG_INFO("IW4 actors: add-actor.txt: {}", body);
                return;
            }
            // ("bone <name> <x> <y> <z>" turns a bone of every character by degrees about its own axes; "bone clear")
            if (body.starts_with("bone "))
            {
                std::istringstream words(body.substr(5));
                std::string name;
                glm::vec3 degrees{};
                words >> name >> degrees.x >> degrees.y >> degrees.z;
                // (as the Actors tab's Pose does it: a key at this time on that bone of every actor)
                const auto tick = Components::Playback::GetActorTick();
                for (auto actor : Components::Actors::GetActors())
                {
                    if (name == "clear")
                        actor.pose.clear();
                    else
                    {
                        auto bone = std::ranges::find(actor.pose, name, &Types::ActorBonePose::bone);
                        if (bone == actor.pose.end())
                            bone = actor.pose.insert(actor.pose.end(), {name, {}});
                        std::erase_if(bone->keys, [&](const Types::ActorPoseKey& key) { return key.tick == tick; });
                        bone->keys.push_back({tick, degrees});
                        std::ranges::stable_sort(bone->keys, {}, &Types::ActorPoseKey::tick);
                    }
                    Components::Actors::Update(actor);
                }
                LOG_INFO("IW4 actors: add-actor.txt: {}", body);
                return;
            }
            // ("library" opens the selected actor's character library; "library pictures" takes its pictures too)
            // ("effects" and "effects pictures": the effect library, likewise; "effects pictures all" takes those again
            // that have one)
            if (body.starts_with("effects"))
            {
                UI::RequestEffectLibrary(body.find("pictures") != std::string::npos, body.ends_with("all"));
                LOG_INFO("IW4 actors: add-actor.txt: {}", body);
                return;
            }
            // ("moves" and "moves pictures": the animation library, likewise)
            if (body.starts_with("moves"))
            {
                UI::RequestAnimationLibrary(body.ends_with("pictures"));
                LOG_INFO("IW4 actors: add-actor.txt: {}", body);
                return;
            }
            // ("props" and "props pictures": the prop library, likewise)
            if (body.starts_with("props"))
            {
                UI::RequestPropLibrary(body.ends_with("pictures"));
                LOG_INFO("IW4 actors: add-actor.txt: {}", body);
                return;
            }
            if (body.starts_with("library"))
            {
                UI::RequestCharacterLibrary(body.ends_with("pictures"));
                LOG_INFO("IW4 actors: add-actor.txt: {}", body);
                return;
            }
            if (body.starts_with("seek "))
            {
                Components::Playback::SeekTimeline(std::atoll(body.c_str() + 5));
                LOG_INFO("IW4 actors: add-actor.txt: seeking to tick {}", body.substr(5));
                return;
            }
            if (body.starts_with("cmd "))
            {
                Functions::Cbuf_AddText(body.substr(4) + "\n");
                LOG_INFO("IW4 actors: add-actor.txt: console command \"{}\"", body.substr(4));
                return;
            }
            if (body.starts_with("weapon "))
            {
                for (auto actor : Components::Actors::GetActors())
                {
                    if (!Characters::IsPerson(actor))
                        continue;
                    actor.weapon = body.substr(7);
                    Components::Actors::Update(actor, false, "Test weapon");
                    LOG_INFO("IW4 actors: add-actor.txt: \"{}\" gets the weapon \"{}\"", actor.name, actor.weapon);
                }
                return;
            }
            if (body.starts_with("pack "))
            {
                Packs::Request(body.substr(5));
                return;
            }
            // ("prop <model> <tag> <x> <y> <z> <pitch> <yaw> <roll>" puts a prop on every actor's tag, moved and turned)
            if (body.starts_with("prop "))
            {
                std::istringstream words(body.substr(5));
                Types::ActorProp prop;
                words >> prop.model >> prop.tag >> prop.offset.x >> prop.offset.y >> prop.offset.z >> prop.angles.x >>
                    prop.angles.y >> prop.angles.z;
                for (auto actor : Components::Actors::GetActors())
                {
                    if (!Characters::IsPerson(actor))
                        continue;
                    actor.props.push_back(prop);
                    Components::Actors::Update(actor, false, "Test prop");
                    LOG_INFO("IW4 actors: add-actor.txt: \"{}\" gets \"{}\" on {} ({} {} {}, turned {} {} {})", actor.name,
                             prop.model, prop.tag, prop.offset.x, prop.offset.y, prop.offset.z, prop.angles.x,
                             prop.angles.y, prop.angles.z);
                }
                return;
            }
            // ("event <effect>" gives the selected actor an Effect event of that effect at the playhead, selected;
            // "undo" takes the last change to the actors back)
            if (body.starts_with("event "))
            {
                const auto selected = Components::Actors::GetSelected();
                if (!selected)
                    return;
                Types::ActorEvent event;
                event.type = Types::ActorEventType::Effect;
                event.tick = Components::Playback::GetActorTick();
                event.effect = body.substr(6);
                event.tag = "j_spine4";
                const auto id = Components::Actors::AddEvent(*selected, event);
                Components::Actors::SelectEvent(id);
                LOG_INFO("IW4 actors: add-actor.txt: {} (event {})", body, id);
                return;
            }
            // ("keys" has the selected actor move by keys, for its Keys row on the timeline; "twirl" folds the
            // selected actor's rows under its clips away, or shows them again)
            if (body == "keys" || body == "twirl")
            {
                const auto selected = Components::Actors::GetSelected();
                auto actor = selected ? Components::Actors::GetActor(*selected) : std::nullopt;
                if (!actor)
                    return;
                if (body == "twirl")
                    UI::ToggleActorRows(actor->id);
                else
                {
                    actor->movement = Types::ActorMovement::Keyframes;
                    Components::Actors::Update(*actor, false, "Test keys");
                }
                LOG_INFO("IW4 actors: add-actor.txt: {}", body);
                return;
            }
            // (for posing an actor from outside the game: "probe" says where the selected actor and the camera are and
            // how high the ground is ahead of the actor; "place <x> <y> <z> <yaw> <1 on the ground, 0 not>" puts it
            // there; "pose <bone> <x> <y> <z>" turns a bone of it, "pose clear" none)
            if (body == "probe" || body.starts_with("place ") || body.starts_with("pose "))
            {
                const auto selected = Components::Actors::GetSelected();
                auto actor = selected ? Components::Actors::GetActor(*selected) : std::nullopt;
                if (!actor)
                    return;
                if (body == "probe")
                {
                    const auto refdef = Structures::GetRefdef();
                    LOG_INFO("IW4 probe: actor at {:.1f} {:.1f} {:.1f} yaw {:.1f}; camera at {:.1f} {:.1f} {:.1f} looking "
                             "{:.2f} {:.2f} {:.2f}",
                             actor->position.x, actor->position.y, actor->position.z, actor->yaw, refdef->view.org[0],
                             refdef->view.org[1], refdef->view.org[2], refdef->view.axis[0][0], refdef->view.axis[0][1],
                             refdef->view.axis[0][2]);
                    for (int turn = -90; turn <= 180; turn += 90)
                    {
                        const auto angle = glm::radians(actor->yaw + static_cast<float>(turn));
                        const glm::vec3 ahead(std::cos(angle), std::sin(angle), 0.0f);
                        std::string heights;
                        for (int step = 0; step <= 120; step += 6)
                        {
                            const auto over = actor->position + ahead * static_cast<float>(step) + glm::vec3(0, 0, 30);
                            heights += std::format(" {}:{:.0f}", step, Trace(over, over - glm::vec3(0, 0, 400)).point.z);
                        }
                        LOG_INFO("IW4 probe: ground {} degrees from its front:{}", turn, heights);
                    }
                    return;
                }
                std::istringstream words(body.substr(body.find(' ') + 1));
                if (body.starts_with("place "))
                {
                    int ground = 1;
                    words >> actor->position.x >> actor->position.y >> actor->position.z >> actor->yaw >> ground;
                    actor->followGround = ground != 0;
                }
                else
                {
                    std::string bone;
                    glm::vec3 angles{};
                    words >> bone >> angles.x >> angles.y >> angles.z;
                    std::erase_if(actor->pose, [&](const auto& each) { return bone == "clear" || each.bone == bone; });
                    if (bone != "clear" && glm::length(angles) > 0.001f)
                        actor->pose.push_back({bone, {{0u, angles}}});
                }
                Components::Actors::Update(*actor, false, "Pose from outside");
                LOG_INFO("IW4 actors: add-actor.txt: {}", body);
                return;
            }
            // ("record" starts a recording of the range set on the timeline, or stops the one that runs)
            if (body == "record")
            {
                auto& capture = Components::CaptureManager::Get();
                capture.ToggleCapture();
                LOG_INFO("IW4 actors: add-actor.txt: record: capturing is now {}", capture.IsCapturing());
                return;
            }
            // ("run <command>" does one of the editor's commands, by its id: "run file.preferences")
            if (body.starts_with("run "))
            {
                LOG_INFO("IW4 actors: add-actor.txt: {}: {}", body, UI::Commands::Run(body.substr(4)));
                return;
            }
            if (body == "undo")
            {
                LOG_INFO("IW4 actors: add-actor.txt: undo: {}", Components::Actors::Undo());
                return;
            }
            if (body == "fire")
            {
                for (const auto& actor : Components::Actors::GetActors())
                {
                    if (!Characters::IsPerson(actor))
                        continue;
                    Types::ActorEvent event;
                    event.type = Types::ActorEventType::Fire;
                    event.tick = Components::Playback::GetActorTick() + 400;
                    event.shots = 30;
                    event.interval = 100;
                    const auto id = Components::Actors::AddEvent(actor.id, event);
                    LOG_INFO("IW4 actors: add-actor.txt: \"{}\" fires 30 shots from tick {} (event {})", actor.name,
                             event.tick, id);
                }
                return;
            }
            if (body.starts_with("remove "))
            {
                const auto id = static_cast<std::uint32_t>(std::atoi(body.c_str() + 7));
                Components::Actors::Remove(id);
                LOG_INFO("IW4 actors: add-actor.txt removed actor {}", id);
                return;
            }
            const auto bodyModel = ActorTest::FindPart(models, body);
            const auto headModel = head.empty() || head == "-" ? models.end() : ActorTest::FindPart(models, head);
            if (body.empty() || bodyModel == models.end())
            {
                LOG_WARN("IW4 actors: add-actor.txt names no loaded body (\"{}\")", body);
                return;
            }
            const auto refdef = Structures::GetRefdef();
            const glm::vec3 origin(refdef->view.org[0], refdef->view.org[1], refdef->view.org[2]);
            const glm::vec3 forward(refdef->view.axis[0][0], refdef->view.axis[0][1], refdef->view.axis[0][2]);
            const auto ahead = Trace(origin, origin + glm::normalize(forward + glm::vec3(0, 0, -0.25f)) * 4000.0f);
            if (!ahead.hit)
            {
                LOG_WARN("IW4 actors: add-actor.txt: the camera looks at nothing to stand on");
                return;
            }

            Types::Actor actor;
            actor.name = Characters::MakeName(bodyModel->first);
            actor.models = {bodyModel->first};
            if (headModel != models.end())
                actor.models.push_back(headModel->first);
            actor.position = ahead.point;
            actor.yaw = glm::degrees(std::atan2(origin.y - ahead.point.y, origin.x - ahead.point.x));
            if (!animation.empty())
            {
                if (const auto found = ActorTest::FindPart(ActorTest::animations, animation);
                    found != ActorTest::animations.end())
                {
                    Types::ActorClip clip;
                    clip.id = 1;
                    clip.animation = found->first;
                    clip.start = 0;
                    clip.length = 600000;
                    clip.loop = true;
                    clip.moves = false;
                    clip.rootMotion = false;
                    clip.picked = true;
                    // a fourth line "path": it goes along a path of two points, across the view, as its clip walks it
                    if (path == "path")
                    {
                        // (what rays to the left and to the right of the middle of the view hit)
                        const glm::vec3 left(refdef->view.axis[1][0], refdef->view.axis[1][1], 0.0f);
                        const auto down = forward + glm::vec3(0, 0, -0.3f);
                        const auto from = Trace(origin, origin + glm::normalize(down + left * 0.05f) * 4000.0f).point;
                        const auto to = Trace(origin, origin + glm::normalize(down - left * 0.45f) * 4000.0f).point;
                        actor.movement = Types::ActorMovement::Path;
                        actor.path = {from, to};
                        actor.position = from;
                        clip.moves = true;
                        clip.start = Components::Playback::GetActorTick();
                    }
                    actor.clips.push_back(clip);
                }
            }
            const auto id = Components::Actors::Add(actor);
            LOG_INFO("IW4 actors: add-actor.txt added \"{}\" as actor {} at {:.0f} {:.0f} {:.0f} ({} clip(s))", actor.name,
                     id, actor.position.x, actor.position.y, actor.position.z, actor.clips.size());
        }

        void ApplyMotions()
        {
            for (const auto& [name, motion] : Characters::motions)
                Components::Actors::SetAnimationMotion(name, motion);
            LOG_INFO("IW4 actors: {} movement animations have a speed for paths ({} measured from the animation)",
                     Characters::motions.size(), Characters::measuredMotions);
        }

        bool CharactersUseHandle(std::int32_t handle)
        {
            return Characters::UsesHandle(handle);
        }

        void AddCharactersToCatalog(Types::ActorCatalog& catalog)
        {
            using ModelKind = Types::ActorCatalog::ModelKind;
            ActorTest::animations.clear();
            Characters::motions.clear();
            Characters::measuredMotions = 0;
            reinterpret_cast<DB_EnumXAssets_t>(Addresses::DB_EnumXAssets)(
                ActorTest::ASSET_TYPE_XANIMPARTS, ActorTest::CollectAnimation, &ActorTest::animations, false);

            std::vector<std::string> bodies, heads;
            for (const auto& [name, model] : models)
            {
                const bool body = name.starts_with("body_") || name.starts_with("mp_body_");
                const bool head = name.starts_with("head_");
                if (!body && !head)
                    continue;
                const auto bones = reinterpret_cast<const std::uint8_t*>(model)[Characters::XMODEL_NUM_BONES];
                const auto kind = head                                     ? ModelKind::Head
                                  : name.find("complete") != std::string::npos ? ModelKind::FullBody
                                                                               : ModelKind::Body;
                catalog.models.push_back({name, kind, "Multiplayer", bones, false});
                (head ? heads : bodies).push_back(name);
            }

            // "This map": each body with the head whose name shares the most words with its own
            for (const auto& body : bodies)
            {
                Types::Character character;
                character.id = "map/" + body;
                character.name = Characters::MakeName(body);
                character.body = body;
                if (body.find("complete") == std::string::npos && !heads.empty())
                {
                    const auto words = Characters::Split(body);
                    std::size_t best = 0, bestScore = 0;
                    for (std::size_t i = 0; i < heads.size(); ++i)
                    {
                        const auto headWords = Characters::Split(heads[i]);
                        const auto score = static_cast<std::size_t>(std::ranges::count_if(headWords, [&](const auto& word) {
                            return word != "head" && std::ranges::find(words, word) != words.end();
                        }));
                        if (score > bestScore)
                        {
                            best = i;
                            bestScore = score;
                        }
                    }
                    character.head = heads[best];
                }
                catalog.characters.push_back(std::move(character));
            }

            for (const auto& [name, parts] : ActorTest::animations)
            {
                Types::ActorCatalog::Animation animation{};
                animation.name = name;
                animation.duration = parts->framerate > 0.0f ? parts->numframes / parts->framerate : 0.0f;
                animation.loop = (parts->flags & 1) != 0;
                const bool body = name.starts_with("pb_"), torso = name.starts_with("pt_");
                animation.kind = body    ? Types::AnimationKind::FullBody
                                 : torso ? Types::AnimationKind::Torso
                                         : Types::AnimationKind::Other;
                animation.family = body || torso ? Types::AnimationFamily::MpPlayer : Types::AnimationFamily::Other;
                catalog.animations.push_back(std::move(animation));  // (the map's order is the sorted one)

                // How far a play of a looping movement animation carries a player, for paths. Not measured from the
                // animation (the game's function for that isn't found yet): the players' speeds of MW2 (190 units a
                // second standing, sprinting half again as fast, 0.4 of it aiming, 0.65 crouched, 0.15 prone; back 0.7
                // and sideways 0.8 of those), by what the animation's name says it is.
                const auto has = [&](std::string_view part) { return name.find(part) != std::string::npos; };
                if (body && animation.loop && !has("death") && !has("stumble") && !has("deadhands"))
                {
                    float speed = 0.0f;
                    if (has("sprint"))
                        speed = 285.0f;
                    else if (has("crawl"))
                        speed = 28.5f;
                    else if (has("crouch") && has("walk"))
                        speed = 49.0f;
                    else if (has("crouch") && has("run"))
                        speed = has("shoot") ? 49.0f : 123.0f;
                    else if (has("walk"))
                        speed = 76.0f;
                    else if (has("run"))
                        speed = 190.0f;
                    // (what the animation itself moves its root by in a play, where it has that: measured, it is the
                    // truth, and feet on the ground don't slide)
                    const auto measured = Characters::MeasureMotion(parts);
                    if (measured && glm::length(*measured) > 4.0f)
                    {
                        if (Characters::motions.size() < 12 || has("sprint"))
                            LOG_DEBUG("IW4 actors: \"{}\" moves {:.1f} {:.1f} in {:.2f} s ({:.0f} units a second; "
                                      "by its name {:.0f})",
                                      name, measured->x, measured->y, animation.duration,
                                      glm::length(*measured) / std::max(animation.duration, 0.01f), speed);
                        Characters::motions.emplace_back(name, *measured);
                        ++Characters::measuredMotions;
                    }
                    else if (speed > 0.0f)
                    {
                        const auto distance = speed * animation.duration;
                        const glm::vec2 motion = has("_back")    ? glm::vec2(-0.7f * distance, 0.0f)
                                                 : has("_left")  ? glm::vec2(0.0f, 0.8f * distance)
                                                 : has("_right") ? glm::vec2(0.0f, -0.8f * distance)
                                                                 : glm::vec2(distance, 0.0f);
                        Characters::motions.emplace_back(name, motion);
                    }
                }
            }
            Characters::effects.clear();
            reinterpret_cast<DB_EnumXAssets_t>(Addresses::DB_EnumXAssets)(Characters::ASSET_TYPE_FX,
                                                                          Characters::CollectEffect,
                                                                          &Characters::effects, false);
            for (const auto& [name, fx] : Characters::effects)
                catalog.effects.push_back(name);
            Characters::sounds.clear();
            reinterpret_cast<DB_EnumXAssets_t>(Addresses::DB_EnumXAssets)(Characters::ASSET_TYPE_SOUND,
                                                                          Characters::CollectSound,
                                                                          &Characters::sounds, false);
            Characters::FindGunSound();
            Packs::AddToCatalog(catalog);
            {
                auto weapons = Characters::MakeWeaponCatalog();
                LOG_INFO("IW4 actors: {} weapons for actors", weapons->weapons.size());
                Components::Loadouts::SetCatalog(std::move(weapons));
            }
            LOG_INFO("IW4 actors: {} bodies, {} heads, {} animations, {} effects and {} team packs for the Actors tab",
                     bodies.size(), heads.size(), catalog.animations.size(), catalog.effects.size(),
                     catalog.packs.size());
        }

        void ForgetMap()
        {
            Packs::ForgetMap();
            Characters::eventsTick.reset();
            Characters::tracerWeapon.reset();
            Characters::ReleaseAll();
            ActorTest::End("another demo loads");
            ActorTest::animations.clear();
            // (the game frees every model object itself as it leaves a map: only ours that are still there are freed)
            ReleaseAll("another demo loads");
            models.clear();
            refused.clear();
            scene.clear();
            hasScene = false;
            if (hasCatalog)
                Components::Actors::SetCatalog(nullptr);
            hasCatalog = false;
        }
    }  // namespace

    void Initialize()
    {
        // (raised on the game's main thread, from its "demo" command)
        Events::RegisterListener(EventType::PreDemoLoad, [] { ForgetMap(); });

        // (checked before the hook below changes the function's first bytes)
        if (CheckSupported())
        {
            HookManager::CreateHook(Addresses::R_AddDObjToScene,
                                    reinterpret_cast<std::uintptr_t>(Passes::R_AddDObjToScene_Hook),
                                    reinterpret_cast<std::uintptr_t*>(&Passes::trampoline));
            LOG_INFO("IW4 hooks: passes (R_AddDObjToScene at {:X})", Addresses::R_AddDObjToScene);
        }
    }

    void OnView()
    {
        if (unloading || !CheckSupported())
            return;
        Passes::Update();

        if (hasCatalog && Packs::Update())
        {
            hasCatalog = false;
            Characters::failed.clear();
        }
        if (!hasCatalog)
        {
            BuildCatalog();
            ActorTest::ListAssets();
        }

        HandlePlacementRequests();
        CheckAddActorFile();

        if (const auto generation = Components::Actors::GetGeneration(); !hasScene || sceneGeneration != generation)
        {
            sceneGeneration = generation;
            scene = Components::Actors::GetActors();
            hasScene = true;
            refused.clear();
            Characters::failed.clear();
        }

        DrawPlacedProps();
        SelfTest::OnView();
        ActorTest::OnView();
        Characters::DrawAll();
        EndFrame();
        CrashLog::SetNote("a demo plays");
    }

    void OnMainThreadFrame(bool demoActive)
    {
        if (unloading || !demoActive)
        {
            ActorTest::End(unloading ? "the editor unloads" : "no demo plays");
            Characters::ReleaseAll();
            Passes::ShowWorld();
        }
        if (unloading)
        {
            if (!released)
                ReleaseAll("the editor unloads");
            return;
        }
        if (!demoActive && (hasCatalog || !drawn.empty()))
        {
            ReleaseAll("no demo plays");
            models.clear();
            Components::Actors::SetCatalog(nullptr);
            hasCatalog = false;
        }
    }

    void RequestPack(const std::string& name)
    {
        Packs::Request(name);
    }

    void RequestUnload()
    {
        unloading = true;
    }

    bool IsReleased()
    {
        return released && !ActorTest::active && Characters::built.empty() && !Passes::hidden;
    }
}  // namespace IWXMVM::IW4::Props
