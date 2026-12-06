#include "Loader/ModDataPathRegistry.h"

#include "CKPathManager.h"

#include "Engine/Text.h"
#include "PathUtils.h"

namespace BML {
namespace {

#ifdef BML_TEST
thread_local const ModDataPathTestHooks *g_ModDataPathTestHooks = nullptr;
#endif

void ReportError(const ModDataPathRegistry::ErrorCallback &onError, std::string message) {
    if (onError)
        onError(message);
}

std::string PathKey(std::string_view native) {
    const std::string utf8 = CKText::DecodeEnginePath(native);
    if (utf8.empty())
        return {};
    return utils::NormalizePathUtf8(utf8);
}

int FindPath(CKPathManager &manager, int category, XString &path) {
    const int exact = manager.GetPathIndex(category, path);
    if (exact >= 0)
        return exact;

    const std::string wanted = PathKey(path.CStr());
    if (wanted.empty())
        return -1;
    const int count = manager.GetPathCount(category);
    for (int index = 0; index < count; ++index) {
        XString entry;
        if (manager.GetPathName(category, index, entry) == CK_OK && PathKey(entry.CStr()) == wanted)
            return index;
    }
    return -1;
}

} // namespace

#ifdef BML_TEST
ScopedModDataPathTestHooks::ScopedModDataPathTestHooks(const ModDataPathTestHooks &hooks)
    : m_Previous(g_ModDataPathTestHooks), m_Current(hooks) {
    g_ModDataPathTestHooks = &m_Current;
}

ScopedModDataPathTestHooks::~ScopedModDataPathTestHooks() {
    g_ModDataPathTestHooks = m_Previous;
}
#endif

void ModDataPathRegistry::Set(CKPathManager *pathManager, const ModRecord *mod,
                              const std::string &rootUtf8, const ErrorCallback &onError) {
    if (!mod || !pathManager)
        return;

    constexpr std::array<int, 5> categories{
        DATA_PATH_IDX, DATA_PATH_IDX, DATA_PATH_IDX, BITMAP_PATH_IDX, SOUND_PATH_IDX};
    constexpr std::array<const char *, 5> suffixes{
        "", "3D Entities", "3D Entities/PH", "Textures", "Sounds"};
    enum class SlotIntent { Empty, Register, PreserveOnFailure };

    const std::string base = rootUtf8.empty() ? std::string() : utils::ResolvePathUtf8(rootUtf8);
    std::array<ModDataPathKey, 5> desired;
    std::array<std::string, 5> desiredUtf8;
    std::array<SlotIntent, 5> intents{};
    for (std::size_t i = 0; i < desired.size(); ++i) {
        desired[i].first = categories[i];
        intents[i] = SlotIntent::Empty;
        const std::string directory =
            base.empty() ? std::string() : utils::CombinePathUtf8(base, suffixes[i]);
        if (!directory.empty() && utils::DirectoryExistsUtf8(directory)) {
            const auto encoded = BML::CKText::EncodeEnginePath(directory);
            if (!encoded.Ok) {
                ReportError(onError,
                            "Could not encode Mod resource path '" + directory + "': " +
                                encoded.Diagnostic);
                intents[i] = SlotIntent::PreserveOnFailure;
                continue;
            }
            std::string path = encoded.EncodedPath;
            if (!path.empty() && path.back() != '\\' && path.back() != '/') {
#ifdef _WIN32
                path += '\\';
#else
                path += '/';
#endif
            }
            desired[i].second = path;
            desiredUtf8[i] = directory;
            // Use the engine's spelling for an existing path so aliases share
            // the same registration and cannot remove each other's entry.
            XString name = path.c_str();
            const int index = FindPath(*pathManager, categories[i], name);
            if (index >= 0 && pathManager->GetPathName(categories[i], index, name) == CK_OK)
                desired[i].second = name.CStr();
            intents[i] = SlotIntent::Register;
        }
    }

    auto &current = m_ModPaths[mod];
    for (std::size_t i = 0; i < desired.size(); ++i) {
        if (intents[i] == SlotIntent::PreserveOnFailure)
            continue;
        if (current[i] == desired[i])
            continue;
        if (intents[i] == SlotIntent::Empty || desired[i].second.empty()) {
            Release(pathManager, current[i]);
            current[i] = std::move(desired[i]);
            continue;
        }

        XString next = desired[i].second.c_str();
        const auto old = m_Registrations.find(current[i]);
        // Preserve search priority when an exclusively owned path moves. Shared
        // or pre-existing engine paths stay in place for their other users.
        // If RenamePath fails, keep the previous registration rather than
        // demoting search priority via AddPath.
        if (old != m_Registrations.end() && old->second.Added && old->second.Owners == 1 &&
            !m_Registrations.contains(desired[i]) &&
            pathManager->GetPathIndex(desired[i].first, next) < 0) {
            XString previous = current[i].second.c_str();
            const int index = pathManager->GetPathIndex(current[i].first, previous);
            if (index >= 0) {
#ifdef BML_TEST
                const bool renameOk =
                    !(g_ModDataPathTestHooks && g_ModDataPathTestHooks->FailRenamePath) &&
                    (pathManager->RenamePath(desired[i].first, index, next) == CK_OK);
#else
                const bool renameOk =
                    (pathManager->RenamePath(desired[i].first, index, next) == CK_OK);
#endif
                if (renameOk) {
                    XString stored;
                    if (pathManager->GetPathName(desired[i].first, index, stored) == CK_OK &&
                        stored.Length() > 0) {
                        desired[i].second = stored.CStr();
                    }
                    const ModDataPathRegistration moved = old->second;
                    m_Registrations.erase(old);
                    m_Registrations.emplace(desired[i], moved);
                    current[i] = std::move(desired[i]);
                    continue;
                }
                ReportError(onError,
                            "Could not replace Mod resource path '" + desiredUtf8[i] +
                                "' in-place; keeping previous registration");
                continue;
            }
        }

        auto [registration, inserted] = m_Registrations.try_emplace(desired[i]);
        if (inserted && pathManager->GetPathIndex(desired[i].first, next) < 0) {
#ifdef BML_TEST
            const int addedIndex =
                (g_ModDataPathTestHooks && g_ModDataPathTestHooks->FailAddPath)
                    ? -1
                    : pathManager->AddPath(desired[i].first, next);
#else
            const int addedIndex = pathManager->AddPath(desired[i].first, next);
#endif
            if (addedIndex < 0) {
                m_Registrations.erase(registration);
                ReportError(onError,
                            "Could not register Mod resource path '" + desiredUtf8[i] + "'");
                continue;
            }
            XString stored;
            if (pathManager->GetPathName(desired[i].first, addedIndex, stored) == CK_OK &&
                stored.Length() > 0 && desired[i].second != stored.CStr()) {
                m_Registrations.erase(registration);
                desired[i].second = stored.CStr();
                auto [rekeyed, _] = m_Registrations.try_emplace(desired[i]);
                registration = rekeyed;
            }
            registration->second.Added = true;
        }
        ++registration->second.Owners;
        Release(pathManager, current[i]);
        current[i] = std::move(desired[i]);
    }
}

void ModDataPathRegistry::Release(CKPathManager *pathManager, const ModDataPathKey &path) {
    const auto registration = m_Registrations.find(path);
    if (registration == m_Registrations.end() || --registration->second.Owners != 0)
        return;
    if (registration->second.Added && pathManager) {
        XString name = path.second.c_str();
        const int index = pathManager->GetPathIndex(path.first, name);
        if (index >= 0)
            (void) pathManager->RemovePath(path.first, index);
    }
    m_Registrations.erase(registration);
}

void ModDataPathRegistry::Remove(CKPathManager *pathManager, const ModRecord *mod) {
    const auto owner = m_ModPaths.find(mod);
    if (owner == m_ModPaths.end())
        return;
    for (const ModDataPathKey &path : owner->second)
        Release(pathManager, path);
    m_ModPaths.erase(owner);
}

void ModDataPathRegistry::Clear() noexcept {
    m_ModPaths.clear();
    m_Registrations.clear();
}

} // namespace BML
