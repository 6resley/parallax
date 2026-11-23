#include "StdInclude.hpp"
#include "Props.hpp"

#include "Events.hpp"
#include "Components/Actors.hpp"
#include "Components/Playback.hpp"
#include "Components/Props.hpp"

#include "Addresses.hpp"
#include "CrashLog.hpp"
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
        using DB_EnumXAssets_t = void(__cdecl*)(std::int32_t type, void(__cdecl*)(XAssetHeader, void*), void* userdata,
                                                bool overrides);

        struct DObj;
        struct DObjModel_s
        {
            XModel* model;
            std::uint16_t boneName;
            bool ignoreCollision;
        };
        static_assert(sizeof(DObjModel_s) == 8);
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
            float origin[3];
            float angles[3];
        };
        static_assert(offsetof(cpose_t, origin) == 0x18 && offsetof(cpose_t, angles) == 0x24);
        constexpr std::size_t CENTITY_SIZE = 0x204;
        constexpr std::size_t CENTITY_NEXT_VALID = 0x1DC;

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
        constexpr std::size_t DOBJ_RADIUS = 0x7C;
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

        bool IsHandleFree(std::int32_t handle)
        {
            if (ClientObjectMap(handle) != 0 || Entity(handle)[CENTITY_NEXT_VALID] != 0)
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

        void BuildCatalog()
        {
            CrashLog::SetNote("props: listing the game's loaded models");
            models.clear();
            reinterpret_cast<DB_EnumXAssets_t>(Addresses::DB_EnumXAssets)(ASSET_TYPE_XMODEL, CollectModel, &models,
                                                                          false);

            auto catalog = std::make_shared<Types::ActorCatalog>();
            catalog->props.reserve(models.size());
            for (const auto& [name, model] : models)
                catalog->props.push_back(name);  // (the map's order is the sorted one)
            // nothing of Black Ops' catalog of animations and characters is this game's
            catalog->listsOnlyLoaded = true;
            Components::Actors::SetCatalog(std::move(catalog));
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

        void Draw(std::uint32_t id, const std::string& name, glm::vec3 point, glm::vec3 angles)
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
                reinterpret_cast<R_LinkDObjEntity_t>(Addresses::R_LinkDObjEntity)(0, prop.handle, pose->origin, radius);
                prop.linkedAt = point;
            }
            float lightingOrigin[3] = {point.x, point.y, point.z + 32.0f};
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
            static_assert(offsetof(XAnimParts, numframes) == 0xE && offsetof(XAnimParts, flags) == 0x10 &&
                          offsetof(XAnimParts, framerate) == 0x28);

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
            static_assert(sizeof(XAnimEntry) == 8 && sizeof(XAnims) == 20);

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
                animations.clear();
                reinterpret_cast<DB_EnumXAssets_t>(Addresses::DB_EnumXAssets)(ASSET_TYPE_XANIMPARTS, CollectAnimation,
                                                                              &animations, false);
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
                const auto bones = reinterpret_cast<std::uint8_t*>(obj)[0xA];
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
                reinterpret_cast<R_LinkDObjEntity_t>(Addresses::R_LinkDObjEntity)(0, HANDLE, pose->origin, radius);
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

        void ForgetMap()
        {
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
    }

    void OnView()
    {
        if (unloading || !CheckSupported())
            return;

        if (!hasCatalog)
        {
            BuildCatalog();
            ActorTest::ListAssets();
        }

        HandlePlacementRequests();

        if (const auto generation = Components::Actors::GetGeneration(); !hasScene || sceneGeneration != generation)
        {
            sceneGeneration = generation;
            scene = Components::Actors::GetActors();
            hasScene = true;
            refused.clear();
        }

        DrawPlacedProps();
        SelfTest::OnView();
        ActorTest::OnView();
        EndFrame();
        CrashLog::SetNote("a demo plays");
    }

    void OnMainThreadFrame(bool demoActive)
    {
        if (unloading || !demoActive)
            ActorTest::End(unloading ? "the editor unloads" : "no demo plays");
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

    void RequestUnload()
    {
        unloading = true;
    }

    bool IsReleased()
    {
        return released && !ActorTest::active;
    }
}  // namespace IWXMVM::IW4::Props
