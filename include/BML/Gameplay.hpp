#ifndef BML_GAMEPLAY_HPP
#define BML_GAMEPLAY_HPP

#include "BML/Context.hpp"
#include "BML/Gameplay.h"
#include "BML/Types.hpp"

#include <cstddef>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace BML::Gameplay {

using ObjectRef = BML_ObjectRef;
using Mat4 = BML_Mat4;
using LevelState = BML_GameplayLevelState;
using EnergyState = BML_GameplayEnergyState;
using Checkpoint = BML_GameplayCheckpoint;
using Resetpoint = BML_GameplayResetpoint;
using State = BML_GameplayState;

// The C++ shape of BML_GameplayCatalogEntry. Each string contains the text that
// fit in its C buffer; the corresponding Truncated member reports whether the
// source text was longer.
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

struct BallTypeDefinition {
    std::string BallFile;
    std::string BallId;
    std::string BallName;
    std::string ObjectName;
    float Friction = 0.0f;
    float Elasticity = 0.0f;
    float Mass = 0.0f;
    std::string CollisionGroup;
    float LinearDamp = 0.0f;
    float RotDamp = 0.0f;
    float Force = 0.0f;
    float Radius = 0.0f;
};

struct FloorTypeDefinition {
    std::string Name;
    float Friction = 0.0f;
    float Elasticity = 0.0f;
    float Mass = 0.0f;
    std::string CollisionGroup;
    bool EnableCollision = true;
};

struct ModuleBallDefinition {
    std::string Name;
    bool Fixed = false;
    float Friction = 0.0f;
    float Elasticity = 0.0f;
    float Mass = 0.0f;
    std::string CollisionGroup;
    bool StartFrozen = false;
    bool EnableCollision = true;
    bool CalcMassCenter = false;
    float LinearDamp = 0.0f;
    float RotDamp = 0.0f;
    float Radius = 0.0f;
};

struct ModuleConvexDefinition {
    std::string Name;
    bool Fixed = false;
    float Friction = 0.0f;
    float Elasticity = 0.0f;
    float Mass = 0.0f;
    std::string CollisionGroup;
    bool StartFrozen = false;
    bool EnableCollision = true;
    bool CalcMassCenter = false;
    float LinearDamp = 0.0f;
    float RotDamp = 0.0f;
};

struct TrafoDefinition {
    std::string Name;
};

struct ModuleDefinition {
    std::string Name;
};

namespace Detail {

// The shared body of the three list readers: ask for the count, then read one row
// at a time. out is replaced only once the whole list is in hand, so a level
// change partway through leaves the caller's vector as it was.
template <typename Value, typename Row, typename Convert>
int ReadList(int (BML_CDECL *readCount)(std::size_t *),
             int (BML_CDECL *readRow)(std::size_t, Row *),
             std::vector<Value> &out, Convert convert) {
    std::size_t count = 0;
    int status = readCount(&count);
    if (status != BML_OK)
        return status;

    std::vector<Value> values;
    try {
        values.reserve(count);
        for (std::size_t index = 0; index < count; ++index) {
            Row row = {};
            status = readRow(index, &row);
            if (status != BML_OK)
                return status;
            values.push_back(convert(row));
        }
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    }
    out = std::move(values);
    return BML_OK;
}

inline const BML_GameplayInterface *Api() noexcept {
    constexpr size_t kMinSize = offsetof(BML_GameplayInterface, ReadCheatEnabled) +
                                sizeof(((BML_GameplayInterface *)0)->ReadCheatEnabled);
    return BML::Detail::Bind<BML_GameplayInterface>(
        BML_GAMEPLAY_INTERFACE_ID, BML_GAMEPLAY_INTERFACE_MAJOR, kMinSize,
        +[](const BML_GameplayInterface *table) {
            return BML_IFACE_HAS(table, BML_GameplayInterface, ReadLevel) &&
                   BML_IFACE_HAS(table, BML_GameplayInterface, ReadEnergy) &&
                   BML_IFACE_HAS(table, BML_GameplayInterface, ReadCatalogCount) &&
                   BML_IFACE_HAS(table, BML_GameplayInterface, ReadCatalogEntry) &&
                   BML_IFACE_HAS(table, BML_GameplayInterface, ReadCheckpointCount) &&
                   BML_IFACE_HAS(table, BML_GameplayInterface, ReadCheckpoint) &&
                   BML_IFACE_HAS(table, BML_GameplayInterface, ReadResetpointCount) &&
                   BML_IFACE_HAS(table, BML_GameplayInterface, ReadResetpoint) &&
                   BML_IFACE_HAS(table, BML_GameplayInterface, ReadHighScore) &&
                   BML_IFACE_HAS(table, BML_GameplayInterface, ReadCheatEnabled);
        });
}

} // namespace Detail

// Game-thread Ballance gameplay state and irreversible gameplay registration view.
class BML_DETAIL_MODULE_LOCAL View final {
public:
    explicit View(const Mod::Context &context) noexcept
        : m_Context(context), m_Api(Detail::Api()) {}

    [[nodiscard]] bool IsValid() const noexcept { return m_Api && m_Context.IsValid(); }

    [[nodiscard]] Result<Gameplay::State> ReadState() const noexcept {
        if (!m_Api || !BML_IFACE_HAS(m_Api, BML_GameplayInterface, ReadState))
            return Result<Gameplay::State>::Failure(BML_ERROR_UNAVAILABLE);
        Gameplay::State value{};
        value.StructSize = sizeof(value);
        const int code = m_Api->ReadState(&value);
        return code == BML_OK ? Result<Gameplay::State>::Success(value)
                              : Result<Gameplay::State>::Failure(code);
    }

    // True whenever the game is outside the front-end menu.
    [[nodiscard]] bool IsIngame() const noexcept {
        auto state = ReadState();
        return state && state.Value().Ingame != 0;
    }

    // True when actively playing or paused inside a level.
    [[nodiscard]] bool IsInLevel() const noexcept {
        auto state = ReadState();
        return state && (state.Value().Playing != 0 || state.Value().Paused != 0);
    }

    [[nodiscard]] bool IsPlaying() const noexcept {
        auto state = ReadState();
        return state && state.Value().Playing != 0;
    }

    [[nodiscard]] bool IsPaused() const noexcept {
        auto state = ReadState();
        return state && state.Value().Paused != 0;
    }

    [[nodiscard]] Result<LevelState> Level() const noexcept {
        if (!m_Api || !BML_IFACE_HAS(m_Api, BML_GameplayInterface, ReadLevel))
            return Result<LevelState>::Failure(BML_ERROR_UNAVAILABLE);
        LevelState value{};
        const int code = m_Api->ReadLevel(&value);
        return code == BML_OK ? Result<LevelState>::Success(value)
                              : Result<LevelState>::Failure(code);
    }

    [[nodiscard]] Result<EnergyState> Energy() const noexcept {
        if (!m_Api || !BML_IFACE_HAS(m_Api, BML_GameplayInterface, ReadEnergy))
            return Result<EnergyState>::Failure(BML_ERROR_UNAVAILABLE);
        EnergyState value{};
        const int code = m_Api->ReadEnergy(&value);
        return code == BML_OK ? Result<EnergyState>::Success(value)
                              : Result<EnergyState>::Failure(code);
    }

    [[nodiscard]] Result<int> HighScore() const noexcept {
        if (!m_Api || !BML_IFACE_HAS(m_Api, BML_GameplayInterface, ReadHighScore))
            return Result<int>::Failure(BML_ERROR_UNAVAILABLE);
        int value = 0;
        const int code = m_Api->ReadHighScore(&value);
        return code == BML_OK ? Result<int>::Success(value) : Result<int>::Failure(code);
    }

    [[nodiscard]] Result<bool> CheatEnabled() const noexcept {
        if (!m_Api || !BML_IFACE_HAS(m_Api, BML_GameplayInterface, ReadCheatEnabled))
            return Result<bool>::Failure(BML_ERROR_UNAVAILABLE);
        int enabled = 0;
        const int code = m_Api->ReadCheatEnabled(&enabled);
        return code == BML_OK ? Result<bool>::Success(enabled != 0) : Result<bool>::Failure(code);
    }

    [[nodiscard]] Result<void> EnableCheat(bool enabled) const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_GameplayInterface, EnableCheat))
                ? m_Api->EnableCheat(m_Context.Handle(), enabled ? 1u : 0u)
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<std::vector<CatalogEntry>> Catalog() const try {
        if (!m_Api || !BML_IFACE_HAS(m_Api, BML_GameplayInterface, ReadCatalogCount) ||
            !BML_IFACE_HAS(m_Api, BML_GameplayInterface, ReadCatalogEntry))
            return Result<std::vector<CatalogEntry>>::Failure(BML_ERROR_UNAVAILABLE);
        std::vector<CatalogEntry> entries;
        const int code = Detail::ReadList(
            m_Api->ReadCatalogCount, m_Api->ReadCatalogEntry, entries,
            [](const BML_GameplayCatalogEntry &row) {
                return CatalogEntry{
                    std::string(row.File), std::string(row.StartBall), std::string(row.Sky),
                    row.Bonus, row.Music,
                    row.FileLength >= static_cast<int>(BML_GAMEPLAY_NAME_CAPACITY),
                    row.StartBallLength >= static_cast<int>(BML_GAMEPLAY_NAME_CAPACITY),
                    row.SkyLength >= static_cast<int>(BML_GAMEPLAY_NAME_CAPACITY)};
            });
        return code == BML_OK ? Result<std::vector<CatalogEntry>>::Success(std::move(entries))
                              : Result<std::vector<CatalogEntry>>::Failure(code);
    } catch (const std::bad_alloc &) {
        return Result<std::vector<CatalogEntry>>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<std::vector<CatalogEntry>>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<std::vector<Checkpoint>> Checkpoints() const try {
        if (!m_Api || !BML_IFACE_HAS(m_Api, BML_GameplayInterface, ReadCheckpointCount) ||
            !BML_IFACE_HAS(m_Api, BML_GameplayInterface, ReadCheckpoint))
            return Result<std::vector<Checkpoint>>::Failure(BML_ERROR_UNAVAILABLE);
        std::vector<Checkpoint> entries;
        const int code = Detail::ReadList(
            m_Api->ReadCheckpointCount, m_Api->ReadCheckpoint, entries,
            [](const BML_GameplayCheckpoint &row) { return row; });
        return code == BML_OK ? Result<std::vector<Checkpoint>>::Success(std::move(entries))
                              : Result<std::vector<Checkpoint>>::Failure(code);
    } catch (const std::bad_alloc &) {
        return Result<std::vector<Checkpoint>>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<std::vector<Checkpoint>>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<std::vector<Resetpoint>> Resetpoints() const try {
        if (!m_Api || !BML_IFACE_HAS(m_Api, BML_GameplayInterface, ReadResetpointCount) ||
            !BML_IFACE_HAS(m_Api, BML_GameplayInterface, ReadResetpoint))
            return Result<std::vector<Resetpoint>>::Failure(BML_ERROR_UNAVAILABLE);
        std::vector<Resetpoint> entries;
        const int code = Detail::ReadList(
            m_Api->ReadResetpointCount, m_Api->ReadResetpoint, entries,
            [](const BML_GameplayResetpoint &row) { return row; });
        return code == BML_OK ? Result<std::vector<Resetpoint>>::Success(std::move(entries))
                              : Result<std::vector<Resetpoint>>::Failure(code);
    } catch (const std::bad_alloc &) {
        return Result<std::vector<Resetpoint>>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<std::vector<Resetpoint>>::Failure(BML_ERROR_FAIL);
    }

    // Gameplay registrations mutate process/runtime catalogs irreversibly.
    [[nodiscard]] Result<void> RegisterBallType(const BallTypeDefinition &value) const noexcept {
        if (!BML::Detail::IsText(value.BallFile) || !BML::Detail::IsText(value.BallId) ||
            !BML::Detail::IsText(value.BallName) || !BML::Detail::IsText(value.ObjectName) ||
            !BML::Detail::IsText(value.CollisionGroup))
            return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
        const BML_BallTypeDefinition record{
            sizeof(BML_BallTypeDefinition), value.BallFile.c_str(), value.BallId.c_str(),
            value.BallName.c_str(), value.ObjectName.c_str(), value.Friction, value.Elasticity,
            value.Mass, value.CollisionGroup.c_str(), value.LinearDamp, value.RotDamp, value.Force,
            value.Radius};
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_GameplayInterface, RegisterBallType))
                ? m_Api->RegisterBallType(m_Context.Handle(), &record)
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> RegisterFloorType(const FloorTypeDefinition &value) const noexcept {
        if (!BML::Detail::IsText(value.Name) || !BML::Detail::IsText(value.CollisionGroup))
            return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
        const BML_FloorTypeDefinition record{
            sizeof(BML_FloorTypeDefinition), value.Name.c_str(), value.Friction, value.Elasticity,
            value.Mass, value.CollisionGroup.c_str(), value.EnableCollision ? 1u : 0u};
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_GameplayInterface, RegisterFloorType))
                ? m_Api->RegisterFloorType(m_Context.Handle(), &record)
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> RegisterModuleBall(
        const ModuleBallDefinition &value) const noexcept {
        if (!BML::Detail::IsText(value.Name) || !BML::Detail::IsText(value.CollisionGroup))
            return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
        const BML_ModuleBallDefinition record{
            sizeof(BML_ModuleBallDefinition), value.Name.c_str(), value.Fixed ? 1u : 0u,
            value.Friction, value.Elasticity, value.Mass, value.CollisionGroup.c_str(),
            value.StartFrozen ? 1u : 0u, value.EnableCollision ? 1u : 0u,
            value.CalcMassCenter ? 1u : 0u, value.LinearDamp, value.RotDamp, value.Radius};
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_GameplayInterface, RegisterModuleBall))
                ? m_Api->RegisterModuleBall(m_Context.Handle(), &record)
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> RegisterModuleConvex(
        const ModuleConvexDefinition &value) const noexcept {
        if (!BML::Detail::IsText(value.Name) || !BML::Detail::IsText(value.CollisionGroup))
            return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
        const BML_ModuleConvexDefinition record{
            sizeof(BML_ModuleConvexDefinition), value.Name.c_str(), value.Fixed ? 1u : 0u,
            value.Friction, value.Elasticity, value.Mass, value.CollisionGroup.c_str(),
            value.StartFrozen ? 1u : 0u, value.EnableCollision ? 1u : 0u,
            value.CalcMassCenter ? 1u : 0u, value.LinearDamp, value.RotDamp};
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_GameplayInterface, RegisterModuleConvex))
                ? m_Api->RegisterModuleConvex(m_Context.Handle(), &record)
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> RegisterTrafo(const TrafoDefinition &value) const noexcept {
        if (!BML::Detail::IsText(value.Name))
            return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
        const BML_TrafoDefinition record{sizeof(BML_TrafoDefinition), value.Name.c_str()};
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_GameplayInterface, RegisterTrafo))
                ? m_Api->RegisterTrafo(m_Context.Handle(), &record)
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> RegisterModule(const ModuleDefinition &value) const noexcept {
        if (!BML::Detail::IsText(value.Name))
            return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
        const BML_ModuleDefinition record{sizeof(BML_ModuleDefinition), value.Name.c_str()};
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_GameplayInterface, RegisterModule))
                ? m_Api->RegisterModule(m_Context.Handle(), &record)
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> ExitGame() const noexcept {
        return BML::Detail::ToResult(
            (m_Api && BML_IFACE_HAS(m_Api, BML_GameplayInterface, ExitGame))
                ? m_Api->ExitGame(m_Context.Handle())
                : BML_ERROR_UNAVAILABLE);
    }

private:
    Mod::Context m_Context;
    const BML_GameplayInterface *m_Api = nullptr;
};

} // namespace BML::Gameplay

inline BML::Gameplay::View BML::Mod::Context::Gameplay() const noexcept {
    return BML::Gameplay::View(*this);
}

#endif // BML_GAMEPLAY_HPP
