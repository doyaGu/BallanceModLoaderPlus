#ifndef BML_MOD_HPP
#define BML_MOD_HPP

#include "BML/Context.hpp"
#include "BML/Detail/ModRuntime.hpp"
#include "BML/Events.hpp"
#include "BML/Log.hpp"
#include "BML/Mod.h"
#include "BML/Mods.hpp"
#include "BML/Resources.hpp"
#include "BML/Types.hpp"

#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace BML::Mod {

// Four core lifecycle virtuals; all discrete events use ctx.Events().
class BML_DETAIL_MODULE_LOCAL Instance {
public:
    virtual ~Instance() noexcept = default;

    virtual void OnLoad(const Context &) {}

    virtual void OnUnload(const Context &) {}

    virtual void OnProcess(const Context &) {}

    virtual void OnRender(const Context &, const RenderEvent &) {}
};

namespace Detail {

struct DefinitionStorage {
    const Definition Value;
    std::vector<BML_ModDependency> Dependencies;
    BML_ModDefinition Record{};

    explicit DefinitionStorage(Definition value) : Value(std::move(value)) {
        const auto valid = [](const std::string &text) {
            if (!BML::Detail::IsText(text))
                throw std::invalid_argument("embedded NUL in Mod definition");
        };
        valid(Value.Id);
        valid(Value.Name);
        valid(Value.Version);
        valid(Value.Author);
        valid(Value.Description);
        valid(Value.MinimumLoaderVersion);
        Dependencies.reserve(Value.Dependencies.size());
        for (const auto &dep : Value.Dependencies) {
            valid(dep.Id);
            valid(dep.MinimumVersion);
            Dependencies.push_back({sizeof(BML_ModDependency), dep.Id.c_str(),
                                    dep.MinimumVersion.c_str(), dep.Optional ? 1u : 0u});
        }
        Record = {sizeof(Record),
                  Value.Id.c_str(),
                  Value.Name.c_str(),
                  Value.Version.c_str(),
                  Value.Author.c_str(),
                  Value.Description.c_str(),
                  Value.MinimumLoaderVersion.c_str(),
                  Dependencies.data(),
                  Dependencies.size(),
                  sizeof(BML_ModDependency)};
    }

    DefinitionStorage(const DefinitionStorage &) = delete;
    DefinitionStorage &operator=(const DefinitionStorage &) = delete;
};

template <class T> struct BML_DETAIL_MODULE_LOCAL Export {
    static_assert(std::is_base_of_v<Instance, T> && std::is_default_constructible_v<T>);

    static int CreateWithOwner(BML_ModContextHandle contextHandle, std::string_view ownerId,
                               void **out) noexcept {
        if (!out)
            return BML_ERROR_INVALID_PARAMETER;
        *out = nullptr;
        return BML::Detail::Guard([&] {
            auto slot = std::make_unique<ModSlot<T>>();
            slot->Base.OwnerId.assign(ownerId);
            uint64_t generation = 0;
            const int status = ModSlotMap::Instance().Insert(contextHandle, &slot->Base, generation);
            if (status != BML_OK)
                return status;
            *out = slot.release();
            return BML_OK;
        });
    }

    static int BML_CDECL Create(BML_ModContextHandle contextHandle, void **out) noexcept {
        return CreateWithOwner(contextHandle, {}, out);
    }

    static void BML_CDECL Destroy(void *instance) noexcept {
        if (!instance)
            return;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        // Precondition (v3 §3.2): Destroy only deletes after RetirementComplete == true
        // or when no executable host registrations were published.
        ModSlotMap::Instance().Remove(slot->Base.Handle, &slot->Base, slot->Base.Generation);
        delete slot;
    }

    template <class Body> static int Callback(BML_ModContextHandle handle, Body &&body) noexcept {
        return GuardCallback(handle, std::forward<Body>(body));
    }

    static int BML_CDECL OnLoad(void *instance, BML_ModContextHandle contextHandle) noexcept {
        if (!instance)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        slot->Base.State = SlotState::Loading;
        const int status = Callback(contextHandle, [&] {
            slot->ModInstance.OnLoad(ContextAccess::Make(contextHandle, slot->Base.Generation));
            return BML_OK;
        });
        if (status == BML_OK && slot->Base.State == SlotState::Loading)
            slot->Base.State = SlotState::Active;
        return status;
    }

    static int BML_CDECL OnUnload(void *instance, BML_ModContextHandle contextHandle) noexcept {
        if (!instance)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        slot->Base.State = SlotState::Retiring;
        slot->Base.Owned.Freeze();

        int userStatus = BML_OK;
        if (!slot->Base.UserUnloadSucceeded) {
            userStatus = Callback(contextHandle, [&] {
                slot->ModInstance.OnUnload(
                    ContextAccess::Make(contextHandle, slot->Base.Generation));
                return BML_OK;
            });
            if (userStatus == BML_OK)
                slot->Base.UserUnloadSucceeded = true;
        }

        const int retireStatus = slot->Base.RetireAll();
        if (retireStatus != BML_OK)
            return retireStatus;
        return userStatus;
    }

    static int BML_CDECL OnProcess(void *instance, BML_ModContextHandle contextHandle) noexcept {
        if (!instance)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        return Callback(contextHandle, [&] {
            slot->ModInstance.OnProcess(ContextAccess::Make(contextHandle, slot->Base.Generation));
            return BML_OK;
        });
    }

    static int BML_CDECL OnGameEvent(void *instance, BML_ModContextHandle contextHandle,
                                     BML_GameEvent eventId) noexcept {
        if (!instance)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        return Callback(contextHandle, [&] {
            const Context ctx = ContextAccess::Make(contextHandle, slot->Base.Generation);
            (void)slot->Base.Events.DispatchGameEvent(ctx, eventId);
            return BML_OK;
        });
    }

    static int BML_CDECL OnRender(void *instance, BML_ModContextHandle contextHandle,
                                  const BML_RenderEvent *record) noexcept {
        if (!instance || !record || record->StructSize < BML_RENDER_EVENT_1_0_SIZE)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        return Callback(contextHandle, [&] {
            const RenderEvent event{record->Flags};
            slot->ModInstance.OnRender(ContextAccess::Make(contextHandle, slot->Base.Generation),
                                       event);
            return BML_OK;
        });
    }

    static int BML_CDECL OnCheatEnabled(void *instance, BML_ModContextHandle contextHandle,
                                        const BML_CheatEvent *record) noexcept {
        if (!instance || !record || record->StructSize < BML_CHEAT_EVENT_1_0_SIZE)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        return Callback(contextHandle, [&] {
            const Context ctx = ContextAccess::Make(contextHandle, slot->Base.Generation);
            const CheatEvent event{record->Enabled != 0};
            (void)slot->Base.Events.DispatchCheatChanged(ctx, event);
            return BML_OK;
        });
    }

    static int BML_CDECL OnLoadObject(void *instance, BML_ModContextHandle contextHandle,
                                      const BML_LoadObjectEvent *record) noexcept {
        if (!instance || !record || record->StructSize < BML_LOAD_OBJECT_EVENT_1_0_SIZE)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        return Callback(contextHandle, [&] {
            const Context ctx = ContextAccess::Make(contextHandle, slot->Base.Generation);
            const LoadObjectEvent event{Text(record->Filename),
                                        record->IsMap != 0,
                                        Text(record->MasterName),
                                        record->FilterClass,
                                        record->AddToScene != 0,
                                        record->ReuseMeshes != 0,
                                        record->ReuseMaterials != 0,
                                        record->Dynamic != 0,
                                        {record->Objects, record->ObjectCount},
                                        record->MasterObject};
            (void)slot->Base.Events.DispatchLoadObject(ctx, event);
            return BML_OK;
        });
    }

    static int BML_CDECL OnLoadScript(void *instance, BML_ModContextHandle contextHandle,
                                      const BML_LoadScriptEvent *record) noexcept {
        if (!instance || !record || record->StructSize < BML_LOAD_SCRIPT_EVENT_1_0_SIZE)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        return Callback(contextHandle, [&] {
            const Context ctx = ContextAccess::Make(contextHandle, slot->Base.Generation);
            const LoadScriptEvent event{Text(record->Filename), record->Script};
            (void)slot->Base.Events.DispatchLoadScript(ctx, event);
            return BML_OK;
        });
    }

    static int BML_CDECL OnCommandEvent(void *instance, BML_ModContextHandle contextHandle,
                                        const BML_CommandEvent *record) noexcept {
        if (!instance || !record || record->StructSize < BML_COMMAND_EVENT_1_0_SIZE)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        return Callback(contextHandle, [&] {
            const Context ctx = ContextAccess::Make(contextHandle, slot->Base.Generation);
            const CommandEvent event{static_cast<CommandEventPhase>(record->Phase),
                                     Text(record->Name),
                                     Text(record->InvokedAs),
                                     {record->Arguments, record->ArgumentCount},
                                     record->Cheat != 0};
            (void)slot->Base.Events.DispatchCommand(ctx, event);
            return BML_OK;
        });
    }

    static int BML_CDECL OnModifyConfig(void *instance, BML_ModContextHandle contextHandle,
                                        const BML_ConfigEvent *record) noexcept {
        if (!instance || !record || record->StructSize < BML_CONFIG_EVENT_1_0_SIZE)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        return Callback(contextHandle, [&] {
            const Context ctx = ContextAccess::Make(contextHandle, slot->Base.Generation);
            const ConfigEvent event{record->Mod,       Text(record->ModId), Text(record->Category),
                                    Text(record->Key), record->Type,        record->Property};
            (void)slot->Base.Events.DispatchConfigChanged(ctx, event);
            return BML_OK;
        });
    }

    static int BML_CDECL OnPhysicalize(void *instance, BML_ModContextHandle contextHandle,
                                       const BML_PhysicalizeEvent *record) noexcept {
        if (!instance || !record || record->StructSize < BML_PHYSICALIZE_EVENT_1_0_SIZE)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        return Callback(contextHandle, [&] {
            const Context ctx = ContextAccess::Make(contextHandle, slot->Base.Generation);
            const PhysicalizeEvent event{
                record->Target,
                record->Fixed != 0,
                record->Friction,
                record->Elasticity,
                record->Mass,
                record->CollisionGroup ? std::optional<std::string_view>(record->CollisionGroup)
                                       : std::nullopt,
                record->StartFrozen != 0,
                record->EnableCollision != 0,
                record->CalcMassCenter != 0,
                record->LinearDamp,
                record->RotDamp,
                record->CollisionSurface ? std::optional<std::string_view>(record->CollisionSurface)
                                         : std::nullopt,
                record->MassCenter,
                {record->ConvexMeshes, record->ConvexCount},
                {record->SphereCenters, record->SphereCount},
                {record->SphereRadii, record->SphereCount},
                {record->ConcaveMeshes, record->ConcaveCount}};
            (void)slot->Base.Events.DispatchPhysicalize(ctx, event);
            return BML_OK;
        });
    }

    static int BML_CDECL OnUnphysicalize(void *instance, BML_ModContextHandle contextHandle,
                                         const BML_ObjectEvent *record) noexcept {
        if (!instance || !record || record->StructSize < BML_OBJECT_EVENT_1_0_SIZE)
            return BML_ERROR_INVALID_PARAMETER;
        auto *slot = static_cast<ModSlot<T> *>(instance);
        return Callback(contextHandle, [&] {
            const Context ctx = ContextAccess::Make(contextHandle, slot->Base.Generation);
            const ObjectEvent event{record->Object};
            (void)slot->Base.Events.DispatchUnphysicalize(ctx, event);
            return BML_OK;
        });
    }

    static constexpr BML_ModCallbacks Callbacks() noexcept {
        return {
            sizeof(BML_ModCallbacks),
            (!std::is_same_v<decltype(&T::OnLoad), decltype(&Instance::OnLoad)>) ? &OnLoad
                                                                                 : nullptr,
            // Always publish the SDK unload trampoline so managed registrations
            // retire cleanly even when the author does not override OnUnload.
            &OnUnload,
            (!std::is_same_v<decltype(&T::OnProcess), decltype(&Instance::OnProcess)>) ? &OnProcess
                                                                                       : nullptr,
            (!std::is_same_v<decltype(&T::OnRender), decltype(&Instance::OnRender)>) ? &OnRender
                                                                                     : nullptr,
            &OnGameEvent,
            &OnCheatEnabled,
            &OnLoadObject,
            &OnLoadScript,
            &OnCommandEvent,
            &OnModifyConfig,
            &OnPhysicalize,
            &OnUnphysicalize};
    }
};

inline Definition ResolveDefinition(Definition definition) {
    return definition;
}

template <class Factory>
    requires std::is_invocable_r_v<Definition, Factory>
Definition ResolveDefinition(Factory &&factory) {
    return std::invoke(std::forward<Factory>(factory));
}

template <class T, auto Factory>
struct BML_DETAIL_MODULE_LOCAL InterfaceBinding final {
    static const DefinitionStorage &Metadata() {
        static const DefinitionStorage metadata(Factory());
        return metadata;
    }

    static int BML_CDECL Create(BML_ModContextHandle contextHandle, void **out) noexcept {
        return Export<T>::CreateWithOwner(contextHandle, Metadata().Value.Id, out);
    }
};

template <class T, auto Factory>
BML_DETAIL_MODULE_LOCAL int GetInterface(uint16_t major, const BML_ModInterface **out) noexcept {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = nullptr;
    if (major != BML_MOD_INTERFACE_MAJOR)
        return BML_ERROR_VERSION_MISMATCH;
    return BML::Detail::Guard([&] {
        // Function-local initialization retries after exceptions. Metadata views
        // are wired only after their owning strings have reached final storage.
        const DefinitionStorage &metadata = InterfaceBinding<T, Factory>::Metadata();
        static constexpr BML_ModCallbacks callbacks = Export<T>::Callbacks();
        static const BML_ModInterface table{
            BML_IFACE_HEADER(BML_ModInterface, BML_MOD_INTERFACE_ID, BML_MOD_INTERFACE_MAJOR, 0), &metadata.Record,
            &callbacks, &InterfaceBinding<T, Factory>::Create, &Export<T>::Destroy};
        *out = &table;
        return BML_OK;
    });
}

} // namespace Detail

} // namespace BML::Mod

// Accept an inline Definition initializer or an existing no-argument factory.
// Both are evaluated lazily inside the exception-safe C entry, never at DLL load.
#define BML_DEFINE_MOD(Type, ...)                                                                  \
    BML_MOD_ENTRY(int) BML_GetModInterface(uint16_t major, const BML_ModInterface **out) {         \
        return ::BML::Mod::Detail::GetInterface<Type, []() -> ::BML::Mod::Definition {             \
            return ::BML::Mod::Detail::ResolveDefinition(__VA_ARGS__);                             \
        }>(major, out);                                                                            \
    }

// The common authoring surface is self-contained. Engine and ImGui remain opt-in.
#include "BML/Config.hpp"
#include "BML/Input.hpp"
#include "BML/HUD.hpp"
#include "BML/Gameplay.hpp"
#include "BML/Scene.hpp"
#include "BML/Speedrun.hpp"
#include "BML/Time.hpp"
#include "BML/Timer.hpp"
#include "BML/Command.hpp"
#include "BML/Menu.hpp"
#include "BML/DataShare.hpp"
#include "BML/File.hpp"
#include "BML/Bui.hpp"
#endif // BML_MOD_HPP
