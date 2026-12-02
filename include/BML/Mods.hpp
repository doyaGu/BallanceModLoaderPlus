#ifndef BML_MODS_HPP
#define BML_MODS_HPP

#include "BML/Context.hpp"
#include "BML/Detail/ModRuntime.hpp"
#include "BML/SemVer.hpp"

#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace BML::Mods {

// Mod identity, discovery, and dependency status view backed by BML_ModContextInterface
// and the module-local ModSlot cache.
class BML_DETAIL_MODULE_LOCAL View final {
public:
    explicit View(const Mod::Context &context) noexcept : m_Context(context) {}

    // Borrows OwnerId from the module-local ModSlotBase (lifetime matches the Mod instance).
    // Returns empty string_view when called on a slot-less Context or off the game thread.
    [[nodiscard]] std::string_view Id() const noexcept {
        return Mod::Detail::ModSlotMap::Instance().OwnerIdView(
            m_Context.Handle(), Mod::Detail::ContextAccess::SlotGeneration(m_Context));
    }

    // Owning fallback usable on any valid Context (including slot-less script adapters).
    [[nodiscard]] Result<std::string> TryId() const try {
        const std::string_view cached = Id();
        if (!cached.empty())
            return Result<std::string>::Success(std::string(cached));
        auto self = Self();
        if (!self)
            return Result<std::string>::Failure(self.Code(), self.Error());
        return Result<std::string>::Success(std::move(self.Value().Definition.Id));
    } catch (const std::bad_alloc &) {
        return Result<std::string>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<std::string>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<Mod::View> Owner() const {
        return Mod::Detail::ContextAccess::Owner(m_Context);
    }

    [[nodiscard]] Result<Mod::Info> Self() const {
        auto owner = Owner();
        if (!owner)
            return Result<Mod::Info>::Failure(owner.Code(), owner.Error());
        return owner.Value().Read();
    }

    [[nodiscard]] Result<Mod::View> Find(std::string_view id) const {
        return Mod::Detail::ContextAccess::FindMod(m_Context, id);
    }

    [[nodiscard]] Result<std::vector<Mod::Info>> List() const {
        return Mod::Detail::ContextAccess::ReadMods(m_Context);
    }

    [[nodiscard]] Result<bool> CheckDependencies() const try {
        auto self = Self();
        if (!self)
            return Result<bool>::Failure(self.Code(), self.Error());
        const auto &deps = self.Value().Definition.Dependencies;
        if (deps.empty())
            return Result<bool>::Success(true);

        auto mods = List();
        if (!mods)
            return Result<bool>::Failure(mods.Code(), mods.Error());

        for (const auto &dep : deps) {
            if (dep.Optional)
                continue;
            const Mod::Info *matched = nullptr;
            for (const auto &candidate : mods.Value()) {
                if (candidate.Definition.Id == dep.Id) {
                    matched = &candidate;
                    break;
                }
            }
            if (!matched || matched->State != BML_MOD_STATE_LOADED ||
                !SemVer::Meets(matched->Definition.Version, dep.MinimumVersion)) {
                return Result<bool>::Success(false);
            }
        }
        return Result<bool>::Success(true);
    } catch (const std::bad_alloc &) {
        return Result<bool>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<bool>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] static bool IsValidVersion(std::string_view version) noexcept {
        return SemVer::IsValid(version);
    }

    [[nodiscard]] static std::optional<std::strong_ordering> CompareVersion(
        std::string_view left, std::string_view right) noexcept {
        return SemVer::Compare(left, right);
    }

    [[nodiscard]] static bool MeetsVersion(std::string_view provided,
                                           std::string_view minimum) noexcept {
        return SemVer::Meets(provided, minimum);
    }

private:
    Mod::Context m_Context;
};

} // namespace BML::Mods

inline BML::Mods::View BML::Mod::Context::Mods() const noexcept {
    return BML::Mods::View(*this);
}

#endif // BML_MODS_HPP
