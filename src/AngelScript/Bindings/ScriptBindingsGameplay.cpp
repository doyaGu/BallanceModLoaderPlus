#include "AngelScript/Bindings/ScriptBindingsGameplay.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include "AngelScript/Bindings/ScriptBindingContext.h"
#include "AngelScript/Bindings/ScriptBindingHelpers.h"
#include "AngelScript/ScriptFunctionSupport.h"
#include "AngelScript/ScriptMod.h"
#include "AngelScript/ScriptModRuntime.h"
#include "AngelScript/ScriptRuntimeScope.h"
#include "AngelScript/ScriptStringInterop.h"
#include "Api/BuiltinCapabilities.h"
#include "Api/GameplayRegistrationApi.h"
#include "BML/Gameplay.h"
#include "BML/Gameplay.hpp"
#include "BML/Scene.h"
#include "BML/Scene.hpp"
#include "BML/Speedrun.h"
#include "BML/Speedrun.hpp"
#include "BML/Time.h"
#include "BML/Time.hpp"
#include "Loader/ModContext.h"

namespace BML {
namespace {

using Bindings::GetBoolField;
using Bindings::GetField;
using Bindings::NativeContext;
using Bindings::PublishResult;
using Bindings::RegisterRefMethods;
using Bindings::RegisterValueMethods;
using Bindings::RegisterValueType;
using Bindings::ScriptSnapshotList;

struct LevelState {
    int Id = 0;
    BML_ObjectRef ActiveBall{};
    BML_Mat4 ResetMatrix{};
    int Points = 0;
};

struct EnergyState {
    int Points = 0;
    int Lives = 0;
    int StartPoints = 0;
    int StartLives = 0;
    float TimeFactor = 0.0f;
    int LifeBonus = 0;
};

struct CatalogEntry {
    std::string File;
    std::string StartBall;
    std::string Sky;
    int Bonus = 0;
    int Music = 0;
    bool FileTruncated = false;
    bool StartBallTruncated = false;
    bool SkyTruncated = false;
};

struct Checkpoint {
    BML_Mat4 Matrix{};
    BML_ObjectRef Object{};
};

struct Resetpoint {
    BML_ObjectRef Object{};
};

inline constexpr char kCatalogListOutOfBoundsMessage[] = "CatalogList index out of bounds.";
inline constexpr char kCheckpointListOutOfBoundsMessage[] = "CheckpointList index out of bounds.";
inline constexpr char kResetpointListOutOfBoundsMessage[] = "ResetpointList index out of bounds.";
using CatalogList = ScriptSnapshotList<CatalogEntry, kCatalogListOutOfBoundsMessage>;
using CheckpointList = ScriptSnapshotList<Checkpoint, kCheckpointListOutOfBoundsMessage>;
using ResetpointList = ScriptSnapshotList<Resetpoint, kResetpointListOutOfBoundsMessage>;

CKObject *ResolveScriptObject(const BML_ObjectRef &reference) {
    if (reference.Domain == 0)
        return nullptr;
    if (ScriptMod *mod = ScriptModRuntime::GetCurrentScriptMod()) {
        ModContext *context = mod->GetModContext();
        return context && context->IsMainThread() ? context->ObjectRefs().Resolve(reference)
                                                  : nullptr;
    }
    return nullptr;
}

CKObject *BorrowActiveBall(const LevelState *value) {
    return value ? ResolveScriptObject(value->ActiveBall) : nullptr;
}

CKObject *BorrowCheckpointObject(const Checkpoint *value) {
    return value ? ResolveScriptObject(value->Object) : nullptr;
}

CKObject *BorrowResetpointObject(const Resetpoint *value) {
    return value ? ResolveScriptObject(value->Object) : nullptr;
}

template <typename ListT>
int RegisterSnapshotListMembers(ScriptRegistrationContext &reg,
                                const char *listName,
                                const char *elementType) {
    asIScriptEngine *engine = reg.Engine();
    if (RegisterRefMethods<ListT>(reg, listName) < 0)
        return asERROR;
    const std::string getDecl =
        std::string("int Get(uint index, ") + elementType + " &out entry) const";
    const std::string opIndexDecl = std::string(elementType) + " opIndex(uint index) const";
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(listName, "uint get_Length() const",
                                                BML_AS_GENERIC_METHOD(&ListT::Length),
                                                asCALL_GENERIC),
                   listName);
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(listName, "bool get_IsEmpty() const",
                                                BML_AS_GENERIC_METHOD(&ListT::IsEmpty),
                                                asCALL_GENERIC),
                   listName);
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(listName, getDecl.c_str(),
                                                BML_AS_GENERIC_METHOD(&ListT::Get), asCALL_GENERIC),
                   listName);
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(listName, opIndexDecl.c_str(),
                                                BML_AS_GENERIC_METHOD(&ListT::OpIndex),
                                                asCALL_GENERIC),
                   listName);
    return asSUCCESS;
}

} // namespace

class ScriptGameplayView final : public ScriptView {
public:
    using ScriptView::ScriptView;

    bool IsIngame() const noexcept {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK && NativeContext(access).Gameplay().IsIngame();
    }
    bool IsInLevel() const noexcept {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK && NativeContext(access).Gameplay().IsInLevel();
    }
    bool IsPlaying() const noexcept {
        Gameplay::State state{};
        return ReadState(state) == BML_OK && state.Playing;
    }
    bool IsPaused() const noexcept {
        Gameplay::State state{};
        return ReadState(state) == BML_OK && state.Paused;
    }
    int ReadState(Gameplay::State &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? PublishResult(NativeContext(access).Gameplay().ReadState(), out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadCheatEnabled(bool &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? PublishResult(NativeContext(access).Gameplay().CheatEnabled(), out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int EnableCheat(bool enabled) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Api::EnableCheat(access.Handle(), enabled) : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ExitGame() const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? Api::ExitGame(access.Handle()) : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadHighScore(int &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? ReadBuiltinGameplayHighScore(access.Context(), out)
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadLevel(LevelState &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        BML_GameplayLevelState value = {};
        const int status = ReadBuiltinGameplayLevel(access.Context(), value);
        if (status == BML_OK)
            out = {value.Id, value.ActiveBall, value.ResetMatrix, value.Points};
        return status;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadEnergy(EnergyState &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        BML_GameplayEnergyState value = {};
        const int status = ReadBuiltinGameplayEnergy(access.Context(), value);
        if (status == BML_OK) {
            out = {value.Points, value.Lives, value.StartPoints, value.StartLives,
                   value.TimeFactor, value.LifeBonus};
        }
        return status;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Catalog(CatalogList *&out) const {
        return ReadGameplayList<CatalogList, CatalogEntry>(
            out, &ReadBuiltinGameplayCatalogCount,
            [](ModContext &context, std::size_t index, CatalogEntry &entry) {
                BML_GameplayCatalogEntry row = {};
                const int status = ReadBuiltinGameplayCatalogEntry(context, index, row);
                if (status != BML_OK)
                    return status;
                entry = {
                    std::string(row.File),
                    std::string(row.StartBall),
                    std::string(row.Sky),
                    row.Bonus,
                    row.Music,
                    row.FileLength >= static_cast<int>(BML_GAMEPLAY_NAME_CAPACITY),
                    row.StartBallLength >= static_cast<int>(BML_GAMEPLAY_NAME_CAPACITY),
                    row.SkyLength >= static_cast<int>(BML_GAMEPLAY_NAME_CAPACITY),
                };
                return BML_OK;
            });
    }
    int Checkpoints(CheckpointList *&out) const {
        return ReadGameplayList<CheckpointList, Checkpoint>(
            out, &ReadBuiltinGameplayCheckpointCount,
            [](ModContext &context, std::size_t index, Checkpoint &entry) {
                BML_GameplayCheckpoint row = {};
                const int status = ReadBuiltinGameplayCheckpoint(context, index, row);
                if (status != BML_OK)
                    return status;
                entry = {row.Matrix, row.Object};
                return BML_OK;
            });
    }
    int Resetpoints(ResetpointList *&out) const {
        return ReadGameplayList<ResetpointList, Resetpoint>(
            out, &ReadBuiltinGameplayResetpointCount,
            [](ModContext &context, std::size_t index, Resetpoint &entry) {
                BML_GameplayResetpoint row = {};
                const int status = ReadBuiltinGameplayResetpoint(context, index, row);
                if (status != BML_OK)
                    return status;
                entry = {row.Object};
                return BML_OK;
            });
    }
    int RegisterBallType(const Gameplay::BallTypeDefinition &d) const try {
        ScriptRuntimeAccess a(Ticket);
        if (a.Code() != BML_OK)
            return a.Code();
        if (!a.Owner().IsInLoadCallback())
            return BML_ERROR_ACCESS_DENIED;
        if (!BML::Detail::IsText(d.BallFile) || !BML::Detail::IsText(d.BallId) ||
            !BML::Detail::IsText(d.BallName) || !BML::Detail::IsText(d.ObjectName) ||
            !BML::Detail::IsText(d.CollisionGroup) || !std::isfinite(d.Friction) ||
            !std::isfinite(d.Elasticity) || !std::isfinite(d.Mass) ||
            !std::isfinite(d.LinearDamp) || !std::isfinite(d.RotDamp) ||
            !std::isfinite(d.Force) || !std::isfinite(d.Radius))
            return BML_ERROR_INVALID_PARAMETER;
        return a.Owner().RegisterScriptBallType(d.BallFile, d.BallId, d.BallName, d.ObjectName,
                                                d.Friction, d.Elasticity, d.Mass, d.CollisionGroup,
                                                d.LinearDamp, d.RotDamp, d.Force, d.Radius)
                   ? BML_OK
                   : BML_ERROR_INVALID_PARAMETER;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RegisterFloorType(const Gameplay::FloorTypeDefinition &d) const try {
        ScriptRuntimeAccess a(Ticket);
        if (a.Code() != BML_OK)
            return a.Code();
        if (!a.Owner().IsInLoadCallback())
            return BML_ERROR_ACCESS_DENIED;
        if (!BML::Detail::IsText(d.Name) || !BML::Detail::IsText(d.CollisionGroup) ||
            !std::isfinite(d.Friction) || !std::isfinite(d.Elasticity) || !std::isfinite(d.Mass))
            return BML_ERROR_INVALID_PARAMETER;
        return a.Owner().RegisterScriptFloorType(d.Name, d.Friction, d.Elasticity, d.Mass,
                                                 d.CollisionGroup, d.EnableCollision)
                   ? BML_OK
                   : BML_ERROR_INVALID_PARAMETER;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RegisterModulBall(const Gameplay::ModulBallDefinition &d) const try {
        ScriptRuntimeAccess a(Ticket);
        if (a.Code() != BML_OK)
            return a.Code();
        if (!a.Owner().IsInLoadCallback())
            return BML_ERROR_ACCESS_DENIED;
        if (!BML::Detail::IsText(d.Name) || !BML::Detail::IsText(d.CollisionGroup) ||
            !std::isfinite(d.Friction) || !std::isfinite(d.Elasticity) || !std::isfinite(d.Mass) ||
            !std::isfinite(d.LinearDamp) || !std::isfinite(d.RotDamp) || !std::isfinite(d.Radius))
            return BML_ERROR_INVALID_PARAMETER;
        return a.Owner().RegisterScriptModulBall(d.Name, d.Fixed, d.Friction, d.Elasticity, d.Mass,
                                                 d.CollisionGroup, d.StartFrozen, d.EnableCollision,
                                                 d.CalcMassCenter, d.LinearDamp, d.RotDamp,
                                                 d.Radius)
                   ? BML_OK
                   : BML_ERROR_INVALID_PARAMETER;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RegisterModulConvex(const Gameplay::ModulConvexDefinition &d) const try {
        ScriptRuntimeAccess a(Ticket);
        if (a.Code() != BML_OK)
            return a.Code();
        if (!a.Owner().IsInLoadCallback())
            return BML_ERROR_ACCESS_DENIED;
        if (!BML::Detail::IsText(d.Name) || !BML::Detail::IsText(d.CollisionGroup) ||
            !std::isfinite(d.Friction) || !std::isfinite(d.Elasticity) || !std::isfinite(d.Mass) ||
            !std::isfinite(d.LinearDamp) || !std::isfinite(d.RotDamp))
            return BML_ERROR_INVALID_PARAMETER;
        return a.Owner().RegisterScriptModulConvex(d.Name, d.Fixed, d.Friction, d.Elasticity,
                                                   d.Mass, d.CollisionGroup, d.StartFrozen,
                                                   d.EnableCollision, d.CalcMassCenter,
                                                   d.LinearDamp, d.RotDamp)
                   ? BML_OK
                   : BML_ERROR_INVALID_PARAMETER;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RegisterTrafo(const Gameplay::TrafoDefinition &d) const try {
        ScriptRuntimeAccess a(Ticket);
        if (a.Code() != BML_OK)
            return a.Code();
        if (!a.Owner().IsInLoadCallback())
            return BML_ERROR_ACCESS_DENIED;
        if (!BML::Detail::IsText(d.Name))
            return BML_ERROR_INVALID_PARAMETER;
        return a.Owner().RegisterScriptTrafo(d.Name) ? BML_OK : BML_ERROR_INVALID_PARAMETER;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RegisterModul(const Gameplay::ModulDefinition &d) const try {
        ScriptRuntimeAccess a(Ticket);
        if (a.Code() != BML_OK)
            return a.Code();
        if (!a.Owner().IsInLoadCallback())
            return BML_ERROR_ACCESS_DENIED;
        if (!BML::Detail::IsText(d.Name))
            return BML_ERROR_INVALID_PARAMETER;
        return a.Owner().RegisterScriptModul(d.Name) ? BML_OK : BML_ERROR_INVALID_PARAMETER;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }

private:
    template <typename ListT, typename ElemT, typename CountFn, typename ReadFn>
    int ReadGameplayList(ListT *&out, CountFn readCount, ReadFn readEntry) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        std::size_t count = 0;
        int status = readCount(access.Context(), count);
        if (status != BML_OK)
            return status;
        std::vector<ElemT> entries;
        entries.reserve(count);
        for (std::size_t index = 0; index < count; ++index) {
            ElemT item{};
            status = readEntry(access.Context(), index, item);
            if (status != BML_OK)
                return status;
            entries.push_back(std::move(item));
        }
        out = new (std::nothrow) ListT(std::move(entries));
        return out ? BML_OK : BML_ERROR_OUT_OF_MEMORY;
    } catch (const std::bad_alloc &) {
        out = nullptr;
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        out = nullptr;
        return BML_ERROR_FAIL;
    }
};

class ScriptSceneView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    int FindObject(const std::string &name, BML_ObjectRef &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? PublishResult(NativeContext(access).Scene().FindObject(name), out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int FindObjectOfClass(const std::string &name, int classId, BML_ObjectRef &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? PublishResult(NativeContext(access).Scene().FindObject(name, classId), out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadObject(const BML_ObjectRef &object, Scene::ObjectInfo &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? PublishResult(NativeContext(access).Scene().ReadObject(object), out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadEntityTransform(const BML_ObjectRef &object, BML_SceneEntityTransform &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? PublishResult(NativeContext(access).Scene().ReadEntityTransform(object), out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SetIC(const BML_ObjectRef &object, bool hierarchy) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? NativeContext(access).Scene().SetIC(object, hierarchy).Code()
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RestoreIC(const BML_ObjectRef &object, bool hierarchy) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? NativeContext(access).Scene().RestoreIC(object, hierarchy).Code()
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Show(const BML_ObjectRef &object, uint32_t option, bool hierarchy) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? NativeContext(access)
                         .Scene()
                         .Show(object, static_cast<BML::ShowOption>(option), hierarchy)
                         .Code()
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SkipNextRender() const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? NativeContext(access).Scene().SkipNextRender().Code()
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SetWidescreenAdjustment(bool enabled) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? NativeContext(access).Scene().SetWidescreenAdjustment(enabled).Code()
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

class ScriptSpeedrunView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    int ReadTimerState(BML_SpeedrunTimerState &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto elapsed = NativeContext(access).Speedrun().Elapsed();
        if (!elapsed)
            return elapsed.Code();
        out.ElapsedTime = elapsed.Value();
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Elapsed(float &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? PublishResult(NativeContext(access).Speedrun().Elapsed(), out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SetVisible(bool visible) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? NativeContext(access).Speedrun().SetVisible(visible).Code()
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ClearVisibleOverride() const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? NativeContext(access).Speedrun().ClearVisibleOverride().Code()
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Start() const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? NativeContext(access).Speedrun().Start().Code()
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Pause() const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? NativeContext(access).Speedrun().Pause().Code()
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Reset() const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? NativeContext(access).Speedrun().Reset().Code()
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

class ScriptTimeView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    int ReadClock(BML_TimeClock &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? PublishResult(NativeContext(access).Time().Clock(), out)
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

ScriptGameplayView *AttachScriptGameplayView(ScriptRuntimeScope &scope,
                                             const std::shared_ptr<ScriptRuntimeScope> &self) {
    return Bindings::AttachOwnedView(scope, self, &ScriptRuntimeScope::Gameplay);
}

ScriptSceneView *AttachScriptSceneView(ScriptRuntimeScope &scope,
                                       const std::shared_ptr<ScriptRuntimeScope> &self) {
    return Bindings::AttachOwnedView(scope, self, &ScriptRuntimeScope::Scene);
}

ScriptSpeedrunView *AttachScriptSpeedrunView(ScriptRuntimeScope &scope,
                                             const std::shared_ptr<ScriptRuntimeScope> &self) {
    return Bindings::AttachOwnedView(scope, self, &ScriptRuntimeScope::Speedrun);
}

ScriptTimeView *AttachScriptTimeView(ScriptRuntimeScope &scope,
                                     const std::shared_ptr<ScriptRuntimeScope> &self) {
    return Bindings::AttachOwnedView(scope, self, &ScriptRuntimeScope::Time);
}

int RegisterScriptGameplayTypes(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    {
        ScopedScriptNamespace ns(engine, "BML::Gameplay");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML::Gameplay");
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("View", 0, asOBJ_REF),
                       "class BML::Gameplay::View");
        if (RegisterValueType<Gameplay::State>(reg, "State") < 0 ||
            RegisterValueType<Gameplay::BallTypeDefinition>(reg, "BallTypeDefinition") < 0 ||
            RegisterValueType<Gameplay::FloorTypeDefinition>(reg, "FloorTypeDefinition") < 0 ||
            RegisterValueType<Gameplay::ModulBallDefinition>(reg, "ModulBallDefinition") < 0 ||
            RegisterValueType<Gameplay::ModulConvexDefinition>(reg, "ModulConvexDefinition") < 0 ||
            RegisterValueType<Gameplay::TrafoDefinition>(reg, "TrafoDefinition") < 0 ||
            RegisterValueType<Gameplay::ModulDefinition>(reg, "ModulDefinition") < 0 ||
            RegisterValueType<LevelState>(reg, "LevelState") < 0 ||
            RegisterValueType<EnergyState>(reg, "EnergyState") < 0 ||
            RegisterValueType<CatalogEntry>(reg, "CatalogEntry") < 0 ||
            RegisterValueType<Checkpoint>(reg, "Checkpoint") < 0 ||
            RegisterValueType<Resetpoint>(reg, "Resetpoint") < 0)
            return asERROR;
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("CatalogList", 0, asOBJ_REF),
                       "class BML::Gameplay::CatalogList");
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("CheckpointList", 0, asOBJ_REF),
                       "class BML::Gameplay::CheckpointList");
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("ResetpointList", 0, asOBJ_REF),
                       "class BML::Gameplay::ResetpointList");
    }
    {
        ScopedScriptNamespace ns(engine, "BML::Scene");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML::Scene");
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("View", 0, asOBJ_REF),
                       "class BML::Scene::View");
        if (RegisterValueType<Scene::ObjectInfo>(reg, "ObjectInfo") < 0 ||
            RegisterValueType<BML_SceneEntityTransform>(reg, "EntityTransform") < 0)
            return asERROR;
    }
    {
        ScopedScriptNamespace ns(engine, "BML::Time");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML::Time");
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("View", 0, asOBJ_REF),
                       "class BML::Time::View");
        if (RegisterValueType<BML_TimeClock>(reg, "Clock") < 0)
            return asERROR;
    }
    {
        ScopedScriptNamespace ns(engine, "BML::Speedrun");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML::Speedrun");
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("View", 0, asOBJ_REF),
                       "class BML::Speedrun::View");
        if (RegisterValueType<BML_SpeedrunTimerState>(reg, "TimerState") < 0)
            return asERROR;
    }
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript gameplay types.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript gameplay types.", asERROR);
}

int RegisterScriptGameplayMembers(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    {
        ScopedScriptNamespace ns(engine, "BML::Gameplay");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML::Gameplay");

        if (RegisterRefMethods<ScriptGameplayView>(reg, "View") < 0 ||
            RegisterValueMethods<Gameplay::State>(reg, "State") < 0 ||
            RegisterValueMethods<Gameplay::BallTypeDefinition>(reg, "BallTypeDefinition") < 0 ||
            RegisterValueMethods<Gameplay::FloorTypeDefinition>(reg, "FloorTypeDefinition") < 0 ||
            RegisterValueMethods<Gameplay::ModulBallDefinition>(reg, "ModulBallDefinition") < 0 ||
            RegisterValueMethods<Gameplay::ModulConvexDefinition>(reg, "ModulConvexDefinition") < 0 ||
            RegisterValueMethods<Gameplay::TrafoDefinition>(reg, "TrafoDefinition") < 0 ||
            RegisterValueMethods<Gameplay::ModulDefinition>(reg, "ModulDefinition") < 0 ||
            RegisterValueMethods<LevelState>(reg, "LevelState") < 0 ||
            RegisterValueMethods<EnergyState>(reg, "EnergyState") < 0 ||
            RegisterValueMethods<CatalogEntry>(reg, "CatalogEntry") < 0 ||
            RegisterValueMethods<Checkpoint>(reg, "Checkpoint") < 0 ||
            RegisterValueMethods<Resetpoint>(reg, "Resetpoint") < 0)
            return asERROR;

        if (RegisterSnapshotListMembers<CatalogList>(reg, "CatalogList",
                                                     "BML::Gameplay::CatalogEntry") < 0 ||
            RegisterSnapshotListMembers<CheckpointList>(reg, "CheckpointList",
                                                        "BML::Gameplay::Checkpoint") < 0 ||
            RegisterSnapshotListMembers<ResetpointList>(reg, "ResetpointList",
                                                        "BML::Gameplay::Resetpoint") < 0)
            return asERROR;

        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("State", "bool get_Ingame() const",
                                         ScriptStringInterop::GenericObjectFirstFunctionPtr<
                                             &GetBoolField<Gameplay::State, &Gameplay::State::Ingame>>(),
                                         asCALL_GENERIC),
            "BML::Gameplay::State::Ingame");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("State", "bool get_Paused() const",
                                         ScriptStringInterop::GenericObjectFirstFunctionPtr<
                                             &GetBoolField<Gameplay::State, &Gameplay::State::Paused>>(),
                                         asCALL_GENERIC),
            "BML::Gameplay::State::Paused");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("State", "bool get_Playing() const",
                                         ScriptStringInterop::GenericObjectFirstFunctionPtr<
                                             &GetBoolField<Gameplay::State, &Gameplay::State::Playing>>(),
                                         asCALL_GENERIC),
            "BML::Gameplay::State::Playing");

#define BML_AS_GP_PROP(TypeName, CppType, Decl, Field)                                             \
    BML_AS_REQUIRE(reg, engine->RegisterObjectProperty(TypeName, Decl, asOFFSET(CppType, Field)),  \
                   TypeName "::" Decl)
        BML_AS_GP_PROP("BallTypeDefinition", Gameplay::BallTypeDefinition, "float Friction", Friction);
        BML_AS_GP_PROP("BallTypeDefinition", Gameplay::BallTypeDefinition, "float Elasticity", Elasticity);
        BML_AS_GP_PROP("BallTypeDefinition", Gameplay::BallTypeDefinition, "float Mass", Mass);
        BML_AS_GP_PROP("BallTypeDefinition", Gameplay::BallTypeDefinition, "float LinearDamp", LinearDamp);
        BML_AS_GP_PROP("BallTypeDefinition", Gameplay::BallTypeDefinition, "float RotDamp", RotDamp);
        BML_AS_GP_PROP("BallTypeDefinition", Gameplay::BallTypeDefinition, "float Force", Force);
        BML_AS_GP_PROP("BallTypeDefinition", Gameplay::BallTypeDefinition, "float Radius", Radius);
        BML_AS_GP_PROP("FloorTypeDefinition", Gameplay::FloorTypeDefinition, "float Friction", Friction);
        BML_AS_GP_PROP("FloorTypeDefinition", Gameplay::FloorTypeDefinition, "float Elasticity", Elasticity);
        BML_AS_GP_PROP("FloorTypeDefinition", Gameplay::FloorTypeDefinition, "float Mass", Mass);
        BML_AS_GP_PROP("FloorTypeDefinition", Gameplay::FloorTypeDefinition, "bool EnableCollision", EnableCollision);
        BML_AS_GP_PROP("ModulBallDefinition", Gameplay::ModulBallDefinition, "bool Fixed", Fixed);
        BML_AS_GP_PROP("ModulBallDefinition", Gameplay::ModulBallDefinition, "float Friction", Friction);
        BML_AS_GP_PROP("ModulBallDefinition", Gameplay::ModulBallDefinition, "float Elasticity", Elasticity);
        BML_AS_GP_PROP("ModulBallDefinition", Gameplay::ModulBallDefinition, "float Mass", Mass);
        BML_AS_GP_PROP("ModulBallDefinition", Gameplay::ModulBallDefinition, "bool StartFrozen", StartFrozen);
        BML_AS_GP_PROP("ModulBallDefinition", Gameplay::ModulBallDefinition, "bool EnableCollision", EnableCollision);
        BML_AS_GP_PROP("ModulBallDefinition", Gameplay::ModulBallDefinition, "bool CalcMassCenter", CalcMassCenter);
        BML_AS_GP_PROP("ModulBallDefinition", Gameplay::ModulBallDefinition, "float LinearDamp", LinearDamp);
        BML_AS_GP_PROP("ModulBallDefinition", Gameplay::ModulBallDefinition, "float RotDamp", RotDamp);
        BML_AS_GP_PROP("ModulBallDefinition", Gameplay::ModulBallDefinition, "float Radius", Radius);
        BML_AS_GP_PROP("ModulConvexDefinition", Gameplay::ModulConvexDefinition, "bool Fixed", Fixed);
        BML_AS_GP_PROP("ModulConvexDefinition", Gameplay::ModulConvexDefinition, "float Friction", Friction);
        BML_AS_GP_PROP("ModulConvexDefinition", Gameplay::ModulConvexDefinition, "float Elasticity", Elasticity);
        BML_AS_GP_PROP("ModulConvexDefinition", Gameplay::ModulConvexDefinition, "float Mass", Mass);
        BML_AS_GP_PROP("ModulConvexDefinition", Gameplay::ModulConvexDefinition, "bool StartFrozen", StartFrozen);
        BML_AS_GP_PROP("ModulConvexDefinition", Gameplay::ModulConvexDefinition, "bool EnableCollision", EnableCollision);
        BML_AS_GP_PROP("ModulConvexDefinition", Gameplay::ModulConvexDefinition, "bool CalcMassCenter", CalcMassCenter);
        BML_AS_GP_PROP("ModulConvexDefinition", Gameplay::ModulConvexDefinition, "float LinearDamp", LinearDamp);
        BML_AS_GP_PROP("ModulConvexDefinition", Gameplay::ModulConvexDefinition, "float RotDamp", RotDamp);
        BML_AS_GP_PROP("LevelState", LevelState, "int Id", Id);
        BML_AS_GP_PROP("LevelState", LevelState, "BML::Mat4 ResetMatrix", ResetMatrix);
        BML_AS_GP_PROP("LevelState", LevelState, "int Points", Points);
        BML_AS_GP_PROP("EnergyState", EnergyState, "int Points", Points);
        BML_AS_GP_PROP("EnergyState", EnergyState, "int Lives", Lives);
        BML_AS_GP_PROP("EnergyState", EnergyState, "int StartPoints", StartPoints);
        BML_AS_GP_PROP("EnergyState", EnergyState, "int StartLives", StartLives);
        BML_AS_GP_PROP("EnergyState", EnergyState, "float TimeFactor", TimeFactor);
        BML_AS_GP_PROP("EnergyState", EnergyState, "int LifeBonus", LifeBonus);
        BML_AS_GP_PROP("CatalogEntry", CatalogEntry, "int Bonus", Bonus);
        BML_AS_GP_PROP("CatalogEntry", CatalogEntry, "int Music", Music);
        BML_AS_GP_PROP("CatalogEntry", CatalogEntry, "bool FileTruncated", FileTruncated);
        BML_AS_GP_PROP("CatalogEntry", CatalogEntry, "bool StartBallTruncated", StartBallTruncated);
        BML_AS_GP_PROP("CatalogEntry", CatalogEntry, "bool SkyTruncated", SkyTruncated);
        BML_AS_GP_PROP("Checkpoint", Checkpoint, "BML::Mat4 Matrix", Matrix);
#undef BML_AS_GP_PROP

#define BML_AS_GP_STR(TypeName, CppType, Field)                                                    \
    BML_AS_REQUIRE(reg,                                                                            \
                   engine->RegisterObjectMethod(TypeName, "string get_" #Field "() const",         \
                                                BML_AS_STRING_FIELD_GETTER(CppType, Field),        \
                                                asCALL_GENERIC),                                   \
                   TypeName "::get_" #Field);                                                      \
    BML_AS_REQUIRE(reg,                                                                            \
                   engine->RegisterObjectMethod(TypeName,                                          \
                                                "void set_" #Field "(const string &in value)",     \
                                                BML_AS_STRING_FIELD_SETTER(CppType, Field),        \
                                                asCALL_GENERIC),                                   \
                   TypeName "::set_" #Field)
        BML_AS_GP_STR("BallTypeDefinition", Gameplay::BallTypeDefinition, BallFile);
        BML_AS_GP_STR("BallTypeDefinition", Gameplay::BallTypeDefinition, BallId);
        BML_AS_GP_STR("BallTypeDefinition", Gameplay::BallTypeDefinition, BallName);
        BML_AS_GP_STR("BallTypeDefinition", Gameplay::BallTypeDefinition, ObjectName);
        BML_AS_GP_STR("BallTypeDefinition", Gameplay::BallTypeDefinition, CollisionGroup);
        BML_AS_GP_STR("FloorTypeDefinition", Gameplay::FloorTypeDefinition, Name);
        BML_AS_GP_STR("FloorTypeDefinition", Gameplay::FloorTypeDefinition, CollisionGroup);
        BML_AS_GP_STR("ModulBallDefinition", Gameplay::ModulBallDefinition, Name);
        BML_AS_GP_STR("ModulBallDefinition", Gameplay::ModulBallDefinition, CollisionGroup);
        BML_AS_GP_STR("ModulConvexDefinition", Gameplay::ModulConvexDefinition, Name);
        BML_AS_GP_STR("ModulConvexDefinition", Gameplay::ModulConvexDefinition, CollisionGroup);
        BML_AS_GP_STR("TrafoDefinition", Gameplay::TrafoDefinition, Name);
        BML_AS_GP_STR("ModulDefinition", Gameplay::ModulDefinition, Name);
#undef BML_AS_GP_STR

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "LevelState", "CKObject@ BorrowActiveBall() const",
                           BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&BorrowActiveBall),
                           asCALL_GENERIC),
                       "LevelState::BorrowActiveBall");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("CatalogEntry", "string get_File() const",
                                                    BML_AS_STRING_FIELD_GETTER(CatalogEntry, File),
                                                    asCALL_GENERIC),
                       "CatalogEntry::File");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "CatalogEntry", "string get_StartBall() const",
                           BML_AS_STRING_FIELD_GETTER(CatalogEntry, StartBall), asCALL_GENERIC),
                       "CatalogEntry::StartBall");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("CatalogEntry", "string get_Sky() const",
                                                    BML_AS_STRING_FIELD_GETTER(CatalogEntry, Sky),
                                                    asCALL_GENERIC),
                       "CatalogEntry::Sky");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "Checkpoint", "CKObject@ BorrowObject() const",
                           BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&BorrowCheckpointObject),
                           asCALL_GENERIC),
                       "Checkpoint::BorrowObject");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "Resetpoint", "CKObject@ BorrowObject() const",
                           BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&BorrowResetpointObject),
                           asCALL_GENERIC),
                       "Resetpoint::BorrowObject");

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("View", "bool IsValid() const",
                                                    BML_AS_GENERIC_METHOD(&ScriptGameplayView::IsValid),
                                                    asCALL_GENERIC),
                       "Gameplay::View::IsValid");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("View", "bool IsIngame() const",
                                         BML_AS_GENERIC_METHOD(&ScriptGameplayView::IsIngame),
                                         asCALL_GENERIC),
            "Gameplay::View::IsIngame");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("View", "bool IsInLevel() const",
                                         BML_AS_GENERIC_METHOD(&ScriptGameplayView::IsInLevel),
                                         asCALL_GENERIC),
            "Gameplay::View::IsInLevel");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("View", "bool IsPlaying() const",
                                         BML_AS_GENERIC_METHOD(&ScriptGameplayView::IsPlaying),
                                         asCALL_GENERIC),
            "Gameplay::View::IsPlaying");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("View", "bool IsPaused() const",
                                         BML_AS_GENERIC_METHOD(&ScriptGameplayView::IsPaused),
                                         asCALL_GENERIC),
            "Gameplay::View::IsPaused");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("View", "int ReadState(BML::Gameplay::State &out state) const",
                                         BML_AS_GENERIC_METHOD(&ScriptGameplayView::ReadState),
                                         asCALL_GENERIC),
            "Gameplay::View::ReadState");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("View", "int ReadCheatEnabled(bool &out enabled) const",
                                         BML_AS_GENERIC_METHOD(&ScriptGameplayView::ReadCheatEnabled),
                                         asCALL_GENERIC),
            "Gameplay::View::ReadCheatEnabled");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("View", "int EnableCheat(bool enabled) const",
                                         BML_AS_GENERIC_METHOD(&ScriptGameplayView::EnableCheat),
                                         asCALL_GENERIC),
            "Gameplay::View::EnableCheat");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("View", "int ExitGame() const",
                                         BML_AS_GENERIC_METHOD(&ScriptGameplayView::ExitGame),
                                         asCALL_GENERIC),
            "Gameplay::View::ExitGame");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "View", "int ReadLevel(BML::Gameplay::LevelState &out state) const",
                BML_AS_GENERIC_METHOD(&ScriptGameplayView::ReadLevel), asCALL_GENERIC),
            "Gameplay::View::ReadLevel");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "View", "int ReadEnergy(BML::Gameplay::EnergyState &out state) const",
                BML_AS_GENERIC_METHOD(&ScriptGameplayView::ReadEnergy), asCALL_GENERIC),
            "Gameplay::View::ReadEnergy");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("View", "int ReadHighScore(int &out score) const",
                                         BML_AS_GENERIC_METHOD(&ScriptGameplayView::ReadHighScore),
                                         asCALL_GENERIC),
            "Gameplay::View::ReadHighScore");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "View", "int Catalog(BML::Gameplay::CatalogList@ &out entries) const",
                BML_AS_GENERIC_METHOD(&ScriptGameplayView::Catalog), asCALL_GENERIC),
            "Gameplay::View::Catalog");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "View", "int Checkpoints(BML::Gameplay::CheckpointList@ &out entries) const",
                BML_AS_GENERIC_METHOD(&ScriptGameplayView::Checkpoints), asCALL_GENERIC),
            "Gameplay::View::Checkpoints");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "View", "int Resetpoints(BML::Gameplay::ResetpointList@ &out entries) const",
                BML_AS_GENERIC_METHOD(&ScriptGameplayView::Resetpoints), asCALL_GENERIC),
            "Gameplay::View::Resetpoints");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "View", "int RegisterBallType(const BML::Gameplay::BallTypeDefinition &in definition) const",
                BML_AS_GENERIC_METHOD(&ScriptGameplayView::RegisterBallType), asCALL_GENERIC),
            "Gameplay::View::RegisterBallType");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "View", "int RegisterFloorType(const BML::Gameplay::FloorTypeDefinition &in definition) const",
                BML_AS_GENERIC_METHOD(&ScriptGameplayView::RegisterFloorType), asCALL_GENERIC),
            "Gameplay::View::RegisterFloorType");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "View", "int RegisterModulBall(const BML::Gameplay::ModulBallDefinition &in definition) const",
                BML_AS_GENERIC_METHOD(&ScriptGameplayView::RegisterModulBall), asCALL_GENERIC),
            "Gameplay::View::RegisterModulBall");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "View", "int RegisterModulConvex(const BML::Gameplay::ModulConvexDefinition &in definition) const",
                BML_AS_GENERIC_METHOD(&ScriptGameplayView::RegisterModulConvex), asCALL_GENERIC),
            "Gameplay::View::RegisterModulConvex");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "View", "int RegisterTrafo(const BML::Gameplay::TrafoDefinition &in definition) const",
                BML_AS_GENERIC_METHOD(&ScriptGameplayView::RegisterTrafo), asCALL_GENERIC),
            "Gameplay::View::RegisterTrafo");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "View", "int RegisterModul(const BML::Gameplay::ModulDefinition &in definition) const",
                BML_AS_GENERIC_METHOD(&ScriptGameplayView::RegisterModul), asCALL_GENERIC),
            "Gameplay::View::RegisterModul");
    }

    {
        ScopedScriptNamespace ns(engine, "BML::Scene");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML::Scene");

        if (RegisterRefMethods<ScriptSceneView>(reg, "View") < 0 ||
            RegisterValueMethods<Scene::ObjectInfo>(reg, "ObjectInfo") < 0 ||
            RegisterValueMethods<BML_SceneEntityTransform>(reg, "EntityTransform") < 0)
            return asERROR;

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "ObjectInfo", "int get_Id() const",
                           ScriptStringInterop::GenericObjectFirstFunctionPtr<
                               &GetField<Scene::ObjectInfo, int, &Scene::ObjectInfo::Id>>(),
                           asCALL_GENERIC),
                       "Scene::ObjectInfo::Id");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "ObjectInfo", "int get_ClassId() const",
                           ScriptStringInterop::GenericObjectFirstFunctionPtr<
                               &GetField<Scene::ObjectInfo, int, &Scene::ObjectInfo::ClassId>>(),
                           asCALL_GENERIC),
                       "Scene::ObjectInfo::ClassId");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "ObjectInfo", "string get_Name() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Scene::ObjectInfo, std::string, &Scene::ObjectInfo::Name>>(),
                asCALL_GENERIC),
            "Scene::ObjectInfo::Name");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "ObjectInfo", "bool get_Visible() const",
                           ScriptStringInterop::GenericObjectFirstFunctionPtr<
                               &GetField<Scene::ObjectInfo, bool, &Scene::ObjectInfo::Visible>>(),
                           asCALL_GENERIC),
                       "Scene::ObjectInfo::Visible");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "ObjectInfo", "bool get_Dynamic() const",
                           ScriptStringInterop::GenericObjectFirstFunctionPtr<
                               &GetField<Scene::ObjectInfo, bool, &Scene::ObjectInfo::Dynamic>>(),
                           asCALL_GENERIC),
                       "Scene::ObjectInfo::Dynamic");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "ObjectInfo", "bool get_NameTruncated() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Scene::ObjectInfo, bool, &Scene::ObjectInfo::NameTruncated>>(),
                asCALL_GENERIC),
            "Scene::ObjectInfo::NameTruncated");

        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "EntityTransform", "BML::Vec3 get_Position() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_SceneEntityTransform, BML_Vec3, &BML_SceneEntityTransform::Position>>(),
                asCALL_GENERIC),
            "Scene::EntityTransform::Position");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "EntityTransform", "BML::Vec3 get_Scale() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_SceneEntityTransform, BML_Vec3, &BML_SceneEntityTransform::Scale>>(),
                asCALL_GENERIC),
            "Scene::EntityTransform::Scale");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "EntityTransform", "BML::ObjectRef get_Parent() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_SceneEntityTransform, BML_ObjectRef, &BML_SceneEntityTransform::Parent>>(),
                asCALL_GENERIC),
            "Scene::EntityTransform::Parent");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "EntityTransform", "int get_ChildCount() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_SceneEntityTransform, int, &BML_SceneEntityTransform::ChildCount>>(),
                asCALL_GENERIC),
            "Scene::EntityTransform::ChildCount");

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("View", "bool IsValid() const",
                                                    BML_AS_GENERIC_METHOD(&ScriptSceneView::IsValid),
                                                    asCALL_GENERIC),
                       "Scene::View::IsValid");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("View",
                                         "int FindObject(const string &in name, BML::ObjectRef &out object) const",
                                         BML_AS_GENERIC_METHOD(&ScriptSceneView::FindObject),
                                         asCALL_GENERIC),
            "Scene::View::FindObject");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "View",
                "int FindObject(const string &in name, int classId, BML::ObjectRef &out object) const",
                BML_AS_GENERIC_METHOD(&ScriptSceneView::FindObjectOfClass), asCALL_GENERIC),
            "Scene::View::FindObject(classId)");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "View",
                "int ReadObject(const BML::ObjectRef &in object, BML::Scene::ObjectInfo &out info) const",
                BML_AS_GENERIC_METHOD(&ScriptSceneView::ReadObject), asCALL_GENERIC),
            "Scene::View::ReadObject");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "View",
                "int ReadEntityTransform(const BML::ObjectRef &in object, BML::Scene::EntityTransform &out transform) const",
                BML_AS_GENERIC_METHOD(&ScriptSceneView::ReadEntityTransform), asCALL_GENERIC),
            "Scene::View::ReadEntityTransform");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "View", "int SetIC(const BML::ObjectRef &in object, bool hierarchy = false) const",
                BML_AS_GENERIC_METHOD(&ScriptSceneView::SetIC), asCALL_GENERIC),
            "Scene::View::SetIC");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "View", "int RestoreIC(const BML::ObjectRef &in object, bool hierarchy = false) const",
                BML_AS_GENERIC_METHOD(&ScriptSceneView::RestoreIC), asCALL_GENERIC),
            "Scene::View::RestoreIC");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "View",
                "int Show(const BML::ObjectRef &in object, BML::ShowOption option, bool hierarchy = false) const",
                BML_AS_GENERIC_METHOD(&ScriptSceneView::Show), asCALL_GENERIC),
            "Scene::View::Show");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("View", "int SkipNextRender() const",
                                         BML_AS_GENERIC_METHOD(&ScriptSceneView::SkipNextRender),
                                         asCALL_GENERIC),
            "Scene::View::SkipNextRender");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "View", "int SetWidescreenAdjustment(bool enabled) const",
                BML_AS_GENERIC_METHOD(&ScriptSceneView::SetWidescreenAdjustment), asCALL_GENERIC),
            "Scene::View::SetWidescreenAdjustment");
    }

    {
        ScopedScriptNamespace ns(engine, "BML::Speedrun");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML::Speedrun");

        if (RegisterRefMethods<ScriptSpeedrunView>(reg, "View") < 0 ||
            RegisterValueMethods<BML_SpeedrunTimerState>(reg, "TimerState") < 0)
            return asERROR;

        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "TimerState", "float get_ElapsedTime() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<BML_SpeedrunTimerState, float, &BML_SpeedrunTimerState::ElapsedTime>>(),
                asCALL_GENERIC),
            "Speedrun::TimerState::ElapsedTime");

        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("View", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ScriptSpeedrunView::IsValid),
                                         asCALL_GENERIC),
            "Speedrun::View::IsValid");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("View",
                                         "int ReadTimerState(BML::Speedrun::TimerState &out state) const",
                                         BML_AS_GENERIC_METHOD(&ScriptSpeedrunView::ReadTimerState),
                                         asCALL_GENERIC),
            "Speedrun::View::ReadTimerState");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("View", "int Elapsed(float &out elapsedMs) const",
                                         BML_AS_GENERIC_METHOD(&ScriptSpeedrunView::Elapsed),
                                         asCALL_GENERIC),
            "Speedrun::View::Elapsed");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("View", "int SetVisible(bool visible) const",
                                         BML_AS_GENERIC_METHOD(&ScriptSpeedrunView::SetVisible),
                                         asCALL_GENERIC),
            "Speedrun::View::SetVisible");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("View", "int ClearVisibleOverride() const",
                                         BML_AS_GENERIC_METHOD(&ScriptSpeedrunView::ClearVisibleOverride),
                                         asCALL_GENERIC),
            "Speedrun::View::ClearVisibleOverride");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("View", "int Start() const",
                                                    BML_AS_GENERIC_METHOD(&ScriptSpeedrunView::Start),
                                                    asCALL_GENERIC),
                       "Speedrun::View::Start");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("View", "int Pause() const",
                                                    BML_AS_GENERIC_METHOD(&ScriptSpeedrunView::Pause),
                                                    asCALL_GENERIC),
                       "Speedrun::View::Pause");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("View", "int Reset() const",
                                                    BML_AS_GENERIC_METHOD(&ScriptSpeedrunView::Reset),
                                                    asCALL_GENERIC),
                       "Speedrun::View::Reset");
    }

    {
        ScopedScriptNamespace ns(engine, "BML::Time");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML::Time");

        if (RegisterRefMethods<ScriptTimeView>(reg, "View") < 0 ||
            RegisterValueMethods<BML_TimeClock>(reg, "Clock") < 0)
            return asERROR;

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "Clock", "float get_TimeMs() const",
                           ScriptStringInterop::GenericObjectFirstFunctionPtr<
                               &GetField<BML_TimeClock, float, &BML_TimeClock::TimeMs>>(),
                           asCALL_GENERIC),
                       "Time::Clock::TimeMs");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "Clock", "float get_AbsoluteMs() const",
                           ScriptStringInterop::GenericObjectFirstFunctionPtr<
                               &GetField<BML_TimeClock, float, &BML_TimeClock::AbsoluteMs>>(),
                           asCALL_GENERIC),
                       "Time::Clock::AbsoluteMs");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "Clock", "float get_DeltaMs() const",
                           ScriptStringInterop::GenericObjectFirstFunctionPtr<
                               &GetField<BML_TimeClock, float, &BML_TimeClock::DeltaMs>>(),
                           asCALL_GENERIC),
                       "Time::Clock::DeltaMs");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "Clock", "uint get_MainTickCount() const",
                           ScriptStringInterop::GenericObjectFirstFunctionPtr<
                               &GetField<BML_TimeClock, uint32_t, &BML_TimeClock::MainTickCount>>(),
                           asCALL_GENERIC),
                       "Time::Clock::MainTickCount");

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("View", "bool IsValid() const",
                                                    BML_AS_GENERIC_METHOD(&ScriptTimeView::IsValid),
                                                    asCALL_GENERIC),
                       "Time::View::IsValid");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("View",
                                                    "int ReadClock(BML::Time::Clock &out clock) const",
                                                    BML_AS_GENERIC_METHOD(&ScriptTimeView::ReadClock),
                                                    asCALL_GENERIC),
                       "Time::View::ReadClock");
    }

    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript gameplay members.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript gameplay members.", asERROR);
}

} // namespace BML
