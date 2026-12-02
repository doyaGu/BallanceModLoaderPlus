#ifndef BML_CONTEXT_HPP
#define BML_CONTEXT_HPP

#include "BML/Detail/Api.hpp"
#include "BML/Mod.h"
#include "BML/Types.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace BML::Config {
class View;
}

namespace BML::Input {
class View;
}

namespace BML::HUD {
class View;
}

namespace BML::Gameplay {
class View;
}

namespace BML::Scene {
class View;
}

namespace BML::Speedrun {
class View;
}

namespace BML::Time {
class View;
}

namespace BML::Timer {
class View;
}

namespace BML::Command {
class View;
}

namespace BML::Menu {
class View;
}

namespace BML::DataShare {
class View;
}

namespace BML::Log {
class View;
}

namespace BML::Events {
class View;
}

namespace BML::Mods {
class View;
}

namespace BML::Resources {
class View;
}

namespace BML::Mod {

struct Dependency {
    std::string Id;
    std::string MinimumVersion;
    bool Optional = false;
};

struct Definition {
    std::string Id;
    std::string Name;
    std::string Version;
    std::string Author;
    std::string Description;
    std::string MinimumLoaderVersion;
    std::vector<Dependency> Dependencies;
};

struct Info {
    BML_ModHandle Handle = 0;
    BML::ModKind Kind = BML::ModKind::Unknown;
    BML::ModState State = BML::ModState::NotFound;
    BML::Mod::Definition Definition;
    std::string Diagnostic;
};

namespace Detail {
struct ContextAccess;
BML_DETAIL_MODULE_LOCAL const BML_ModContextInterface *ContextApi() noexcept;
} // namespace Detail

class BML_DETAIL_MODULE_LOCAL View;

class BML_DETAIL_MODULE_LOCAL Context {
public:
    Context() noexcept = default;

    // Core service views (all 15 services)
    [[nodiscard]] BML::Log::View Log() const noexcept;
    [[nodiscard]] BML::Events::View Events() const noexcept;
    [[nodiscard]] BML::Mods::View Mods() const noexcept;
    [[nodiscard]] BML::Resources::View Resources() const noexcept;
    [[nodiscard]] BML::Config::View Config() const noexcept;
    [[nodiscard]] BML::Input::View Input() const noexcept;
    [[nodiscard]] BML::HUD::View HUD() const noexcept;
    [[nodiscard]] BML::Gameplay::View Gameplay() const noexcept;
    [[nodiscard]] BML::Scene::View Scene() const noexcept;
    [[nodiscard]] BML::Speedrun::View Speedrun() const noexcept;
    [[nodiscard]] BML::Time::View Time() const noexcept;
    [[nodiscard]] BML::Timer::View Timers() const noexcept;
    [[nodiscard]] BML::Command::View Commands() const noexcept;
    [[nodiscard]] BML::Menu::View Menu() const noexcept;
    [[nodiscard]] BML::DataShare::View DataShare(std::string_view scope = {}) const noexcept;

    [[nodiscard]] bool IsValid() const noexcept;
    [[nodiscard]] BML_ModContextHandle Handle() const noexcept { return m_Handle; }

private:
    friend class View;
    friend struct Detail::ContextAccess;

    Context(BML_ModContextHandle handle, uint64_t slotGeneration = 0) noexcept
        : m_Handle(handle),
          m_SlotGeneration(slotGeneration),
          m_Api(Detail::ContextApi()) {}

    int WriteLog(uint32_t level, std::string_view message) const noexcept {
        if (!BML::Detail::IsText(message))
            return BML_ERROR_INVALID_PARAMETER;
        return m_Api ? m_Api->Log(m_Handle, level, message.data(), message.size())
                     : BML_ERROR_UNAVAILABLE;
    }

    BML_ModContextHandle m_Handle = 0;
    uint64_t m_SlotGeneration = 0;
    const BML_ModContextInterface *m_Api = nullptr;
};

class BML_DETAIL_MODULE_LOCAL View {
public:
    View() noexcept = default;
    [[nodiscard]] bool IsValid() const noexcept;

    [[nodiscard]] BML_ModHandle Handle() const noexcept { return m_Handle; }

    [[nodiscard]] Result<Info> Read() const;

private:
    friend class Context;
    friend struct Detail::ContextAccess;

    View(Context context, BML_ModHandle handle) noexcept : m_Context(context), m_Handle(handle) {}

    Context m_Context;
    BML_ModHandle m_Handle = 0;
};

namespace Detail {

struct BML_DETAIL_MODULE_LOCAL ContextAccess {
    static Context Make(BML_ModContextHandle handle) noexcept { return Context(handle, 0); }

    static Context Make(BML_ModContextHandle handle, uint64_t slotGeneration) noexcept {
        return Context(handle, slotGeneration);
    }

    static uint64_t SlotGeneration(const Context &context) noexcept {
        return context.m_SlotGeneration;
    }

    static const BML_ModContextInterface *Api(const Context &context) noexcept {
        return context.m_Api;
    }

    static int WriteLog(const Context &context, uint32_t level, std::string_view message) noexcept {
        return context.WriteLog(level, message);
    }

    [[nodiscard]] static Result<View> Owner(const Context &context);
    [[nodiscard]] static Result<View> FindMod(const Context &context, std::string_view id);
    [[nodiscard]] static Result<std::vector<Info>> ReadMods(const Context &context);
    [[nodiscard]] static Result<std::string> GetDirectory(const Context &context,
                                                           uint32_t directory);
    [[nodiscard]] static Result<std::string> GetResourcePath(const Context &context,
                                                              std::string_view path);
    [[nodiscard]] static Result<std::vector<uint8_t>> ReadResource(const Context &context,
                                                                   std::string_view path);
    [[nodiscard]] static Result<bool> ResourceExists(const Context &context, std::string_view path);
};

inline std::string_view Text(const char *value) noexcept {
    return value ? value : "";
}

inline Definition CopyDefinition(const BML_ModDefinition &value) {
    Definition result{std::string(Text(value.Id)),
                      std::string(Text(value.Name)),
                      std::string(Text(value.Version)),
                      std::string(Text(value.Author)),
                      std::string(Text(value.Description)),
                      std::string(Text(value.MinimumLoaderVersion)),
                      {}};
    result.Dependencies.reserve(value.DependencyCount);
    for (size_t i = 0; i < value.DependencyCount; ++i) {
        const auto &dep = *reinterpret_cast<const BML_ModDependency *>(
            reinterpret_cast<const unsigned char *>(value.Dependencies) +
            i * value.DependencyStride);
        result.Dependencies.push_back(
            {std::string(Text(dep.Id)), std::string(Text(dep.MinimumVersion)), dep.Optional != 0});
    }
    return result;
}

inline Info CopyInfo(const BML_ModInfo &value) {
    return {value.Handle, static_cast<BML::ModKind>(value.Kind),
            static_cast<BML::ModState>(value.State), CopyDefinition(*value.Definition),
            std::string(Text(value.Diagnostic))};
}

inline const BML_ModContextInterface *ContextApi() noexcept {
    return BML::Detail::Bind<BML_ModContextInterface>(
        BML_MOD_CONTEXT_INTERFACE_ID, 1, BML_MOD_CONTEXT_INTERFACE_1_0_SIZE,
        +[](const BML_ModContextInterface *table) {
            return BML_IFACE_HAS(table, BML_ModContextInterface, GetOwner) &&
                   BML_IFACE_HAS(table, BML_ModContextInterface, ReadMod) &&
                   BML_IFACE_HAS(table, BML_ModContextInterface, FindMod) &&
                   BML_IFACE_HAS(table, BML_ModContextInterface, VisitMods) &&
                   BML_IFACE_HAS(table, BML_ModContextInterface, Log) &&
                   BML_IFACE_HAS(table, BML_ModContextInterface, GetDirectory) &&
                   BML_IFACE_HAS(table, BML_ModContextInterface, GetResourcePath) &&
                   BML_IFACE_HAS(table, BML_ModContextInterface, ReadResource) &&
                   BML_IFACE_HAS(table, BML_ModContextInterface, ResourceExists);
        });
}

} // namespace Detail

inline bool Context::IsValid() const noexcept {
    BML_ModHandle owner = 0;
    return m_Api && m_Api->GetOwner(m_Handle, &owner) == BML_OK;
}

inline Result<View> Detail::ContextAccess::Owner(const Context &context) try {
    BML_ModHandle owner = 0;
    const int code = context.m_Api ? context.m_Api->GetOwner(context.m_Handle, &owner)
                                   : BML_ERROR_UNAVAILABLE;
    return code == BML_OK ? Result<View>::Success(View(context, owner))
                          : Result<View>::Failure(code);
} catch (const std::bad_alloc &) {
    return Result<View>::Failure(BML_ERROR_OUT_OF_MEMORY);
} catch (...) {
    return Result<View>::Failure(BML_ERROR_FAIL);
}

inline Result<View> Detail::ContextAccess::FindMod(const Context &context,
                                                   std::string_view id) try {
    if (!BML::Detail::IsText(id))
        return Result<View>::Failure(BML_ERROR_INVALID_PARAMETER);
    const std::string text(id);
    BML_ModHandle found = 0;
    const int code = context.m_Api
                         ? context.m_Api->FindMod(context.m_Handle, text.c_str(), &found)
                         : BML_ERROR_UNAVAILABLE;
    return code == BML_OK ? Result<View>::Success(View(context, found))
                          : Result<View>::Failure(code);
} catch (const std::bad_alloc &) {
    return Result<View>::Failure(BML_ERROR_OUT_OF_MEMORY);
} catch (...) {
    return Result<View>::Failure(BML_ERROR_FAIL);
}

inline Result<std::vector<Info>> Detail::ContextAccess::ReadMods(const Context &context) try {
    std::vector<Info> values;
    const int code =
        context.m_Api
            ? context.m_Api->VisitMods(
                  context.m_Handle,
                  BML::Detail::Cdecl<[](void *data, const BML_ModInfo *info) -> int {
                      return BML::Detail::Guard([&] {
                          static_cast<std::vector<Info> *>(data)->push_back(
                              Detail::CopyInfo(*info));
                          return BML_OK;
                      });
                  }>::Call,
                  &values)
            : BML_ERROR_UNAVAILABLE;
    return code == BML_OK ? Result<std::vector<Info>>::Success(std::move(values))
                          : Result<std::vector<Info>>::Failure(code);
} catch (const std::bad_alloc &) {
    return Result<std::vector<Info>>::Failure(BML_ERROR_OUT_OF_MEMORY);
} catch (...) {
    return Result<std::vector<Info>>::Failure(BML_ERROR_FAIL);
}

inline Result<std::string> Detail::ContextAccess::GetDirectory(const Context &context,
                                                               uint32_t directory) try {
    return BML::Detail::ReadBuffer<std::string>([&](char *p, size_t n, size_t *required) {
        return context.m_Api ? context.m_Api->GetDirectory(context.m_Handle, directory, p, n,
                                                           required)
                             : BML_ERROR_UNAVAILABLE;
    });
} catch (const std::bad_alloc &) {
    return Result<std::string>::Failure(BML_ERROR_OUT_OF_MEMORY);
} catch (...) {
    return Result<std::string>::Failure(BML_ERROR_FAIL);
}

inline Result<std::string> Detail::ContextAccess::GetResourcePath(const Context &context,
                                                                  std::string_view path) try {
    if (!BML::Detail::IsText(path))
        return Result<std::string>::Failure(BML_ERROR_INVALID_PARAMETER);
    const std::string text(path);
    return BML::Detail::ReadBuffer<std::string>([&](char *p, size_t n, size_t *required) {
        return context.m_Api ? context.m_Api->GetResourcePath(context.m_Handle, text.c_str(), p, n,
                                                              required)
                             : BML_ERROR_UNAVAILABLE;
    });
} catch (const std::bad_alloc &) {
    return Result<std::string>::Failure(BML_ERROR_OUT_OF_MEMORY);
} catch (...) {
    return Result<std::string>::Failure(BML_ERROR_FAIL);
}

inline Result<std::vector<uint8_t>> Detail::ContextAccess::ReadResource(const Context &context,
                                                                        std::string_view path) try {
    if (!BML::Detail::IsText(path))
        return Result<std::vector<uint8_t>>::Failure(BML_ERROR_INVALID_PARAMETER);
    const std::string text(path);
    return BML::Detail::ReadBuffer<std::vector<uint8_t>>(
        [&](void *p, size_t n, size_t *required) {
            return context.m_Api
                       ? context.m_Api->ReadResource(context.m_Handle, text.c_str(), p, n, required)
                       : BML_ERROR_UNAVAILABLE;
        });
} catch (const std::bad_alloc &) {
    return Result<std::vector<uint8_t>>::Failure(BML_ERROR_OUT_OF_MEMORY);
} catch (...) {
    return Result<std::vector<uint8_t>>::Failure(BML_ERROR_FAIL);
}

inline Result<bool> Detail::ContextAccess::ResourceExists(const Context &context,
                                                          std::string_view path) try {
    if (!BML::Detail::IsText(path))
        return Result<bool>::Failure(BML_ERROR_INVALID_PARAMETER);
    const std::string text(path);
    uint32_t exists = 0;
    const int code = context.m_Api
                         ? context.m_Api->ResourceExists(context.m_Handle, text.c_str(), &exists)
                         : BML_ERROR_UNAVAILABLE;
    return code == BML_OK ? Result<bool>::Success(exists != 0) : Result<bool>::Failure(code);
} catch (const std::bad_alloc &) {
    return Result<bool>::Failure(BML_ERROR_OUT_OF_MEMORY);
} catch (...) {
    return Result<bool>::Failure(BML_ERROR_FAIL);
}

namespace Detail {

template <class Body>
BML_DETAIL_MODULE_LOCAL inline int GuardCallback(BML_ModContextHandle handle,
                                                 Body &&body) noexcept {
    try {
        return body();
    } catch (const BML::ResultError &error) {
        const char *msg = error.what();
        (void)ContextAccess::WriteLog(
            ContextAccess::Make(handle), BML_LOG_ERROR,
            (msg && *msg) ? msg : "Native callback failed with ResultError");
        return error.Code();
    } catch (const std::bad_alloc &) {
        (void)ContextAccess::WriteLog(ContextAccess::Make(handle), BML_LOG_ERROR,
                                      "Native callback ran out of memory");
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (const std::exception &error) {
        const char *msg = error.what();
        (void)ContextAccess::WriteLog(
            ContextAccess::Make(handle), BML_LOG_ERROR,
            (msg && *msg) ? msg : "Native callback threw std::exception");
        return BML_ERROR_FAIL;
    } catch (...) {
        (void)ContextAccess::WriteLog(ContextAccess::Make(handle), BML_LOG_ERROR,
                                      "Native callback threw an unknown exception");
        return BML_ERROR_FAIL;
    }
}

template <class Body>
BML_DETAIL_MODULE_LOCAL inline int GuardCommandCallback(BML_ModContextHandle handle,
                                                        int failureStatus, Body &&body) noexcept {
    bool completed = false;
    const int status = GuardCallback(handle, [&] {
        const int result = body();
        completed = true;
        return result;
    });
    return completed ? status : failureStatus;
}

} // namespace Detail

inline bool View::IsValid() const noexcept {
    return m_Context.m_Api &&
           m_Context.m_Api->ReadMod(
               m_Context.Handle(), m_Handle,
               BML::Detail::Cdecl<[](void *, const BML_ModInfo *) -> int { return BML_OK; }>::Call,
               nullptr) == BML_OK;
}

inline Result<Info> View::Read() const try {
    Info value;
    const int code = m_Context.m_Api
                         ? m_Context.m_Api->ReadMod(
                               m_Context.Handle(), m_Handle,
                               BML::Detail::Cdecl<[](void *data, const BML_ModInfo *info) -> int {
                                   return BML::Detail::Guard([&] {
                                       *static_cast<Info *>(data) = Detail::CopyInfo(*info);
                                       return BML_OK;
                                   });
                               }>::Call,
                               &value)
                         : BML_ERROR_UNAVAILABLE;
    return code == BML_OK ? Result<Info>::Success(std::move(value)) : Result<Info>::Failure(code);
} catch (const std::bad_alloc &) {
    return Result<Info>::Failure(BML_ERROR_OUT_OF_MEMORY);
} catch (...) {
    return Result<Info>::Failure(BML_ERROR_FAIL);
}

using GameEvent = BML_GameEvent;
using CommandEventPhase = BML::CommandEventPhase;

struct RenderEvent {
    uint32_t Flags;
};

struct CheatEvent {
    bool Enabled;
};

struct LoadObjectEvent {
    std::string_view Filename;
    bool IsMap;
    std::string_view MasterName;
    uint32_t FilterClass;
    bool AddToScene;
    bool ReuseMeshes;
    bool ReuseMaterials;
    bool Dynamic;
    std::span<const BML_ObjectRef> Objects;
    BML_ObjectRef MasterObject;
};

struct LoadScriptEvent {
    std::string_view Filename;
    BML_ObjectRef Script;
};

struct CommandEvent {
    CommandEventPhase Phase;
    std::string_view Name, InvokedAs;
    std::span<const char *const> Arguments;
    bool Cheat;
};

struct ConfigEvent {
    BML_ModHandle Mod;
    std::string_view ModId, Category, Key;
    uint32_t Type;
    BML_ConfigPropertyHandle Property;
};

struct PhysicalizeEvent {
    BML_ObjectRef Target;
    bool Fixed;
    float Friction;
    float Elasticity;
    float Mass;
    std::optional<std::string_view> CollisionGroup;
    bool StartFrozen;
    bool EnableCollision;
    bool CalcMassCenter;
    float LinearDamp;
    float RotDamp;
    std::optional<std::string_view> CollisionSurface;
    BML_Vec3 MassCenter;
    std::span<const BML_ObjectRef> ConvexMeshes;
    std::span<const BML_Vec3> SphereCenters;
    std::span<const float> SphereRadii;
    std::span<const BML_ObjectRef> ConcaveMeshes;
};

struct ObjectEvent {
    BML_ObjectRef Object;
};

} // namespace BML::Mod

namespace BML {
using Context = Mod::Context;
} // namespace BML

#endif // BML_CONTEXT_HPP
