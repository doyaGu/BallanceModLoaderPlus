#include "ScriptPathUtils.h"
#include "ScriptModHotReloadPathFilter.h"

#include <cwchar>

#include "Utils/PathUtils.h"
#include "Utils/StringUtils.h"

namespace BML {

namespace {

bool EndsWithInsensitive(const std::wstring &value, const wchar_t *suffix) {
    if (!suffix)
        return false;
    const size_t suffixLength = std::wcslen(suffix);
    if (value.size() < suffixLength)
        return false;
    return ScriptPathCaseCompare(value.c_str() + value.size() - suffixLength, suffix) == 0;
}

bool SamePathInsensitive(const std::wstring &left, const std::wstring &right) {
    if (left.empty() || right.empty())
        return false;
    const std::wstring resolvedLeft = utils::ResolvePathW(left);
    const std::wstring resolvedRight = utils::ResolvePathW(right);
    return resolvedLeft == resolvedRight;
}

bool IsPathInsideOrSameRoot(const std::wstring &path, const std::wstring &root) {
    return SamePathInsensitive(path, root) || utils::IsPathInsideRootW(path, root);
}

bool IsPathUnderWatchedRoot(const ScriptFileWatcher::Event &event,
                            const std::wstring &path) {
    if (path.empty())
        return false;
    if (event.Root.empty())
        return true;
    if (event.Recursive)
        return IsPathInsideOrSameRoot(path, event.Root);
    return SamePathInsensitive(utils::GetDirectoryW(path), event.Root);
}

bool IsDirectoryAffectedByWatchedRoot(const ScriptFileWatcher::Event &event,
                                      const std::wstring &directory) {
    if (directory.empty())
        return false;
    if (event.Root.empty())
        return true;
    if (event.Recursive)
        return IsPathInsideOrSameRoot(directory, event.Root);
    return SamePathInsensitive(directory, event.Root) ||
           SamePathInsensitive(utils::GetDirectoryW(directory), event.Root);
}

bool IsRootLifecycleAction(uint32_t action) {
    return action == ScriptFileAdded ||
           action == ScriptFileRemoved ||
           action == ScriptFileRenamedOld ||
           action == ScriptFileRenamedNew;
}

bool IsSourceRootLifecycleEvent(const ScriptFileWatcher::Event &event,
                                const ScriptModEntry &entry) {
    if (!IsRootLifecycleAction(event.Action))
        return false;

    if (entry.SourceKind == ScriptModEntrySourceKind::Directory)
        return SamePathInsensitive(event.Path, utils::Utf8ToUtf16(entry.RootDirectory));

    if (entry.SourceKind == ScriptModEntrySourceKind::SingleFile)
        return !entry.ResourceRootDirectory.empty() &&
               SamePathInsensitive(event.Path, utils::Utf8ToUtf16(entry.ResourceRootDirectory));

    return false;
}

} // namespace

bool ScriptHotReloadOverflowCanAffectEntry(const ScriptFileWatcher::Event &event,
                                           const ScriptModEntry &entry) {
    if (event.Root.empty())
        return true;

    if (entry.SourceKind == ScriptModEntrySourceKind::ZipPackage)
        return IsPathUnderWatchedRoot(event, utils::Utf8ToUtf16(entry.SourcePath));

    if (entry.SourceKind == ScriptModEntrySourceKind::SingleFile) {
        return IsPathUnderWatchedRoot(event, utils::Utf8ToUtf16(entry.EntryPath)) ||
               IsDirectoryAffectedByWatchedRoot(event, utils::Utf8ToUtf16(entry.ResourceRootDirectory));
    }

    return IsDirectoryAffectedByWatchedRoot(event, utils::Utf8ToUtf16(entry.RootDirectory));
}

bool ScriptHotReloadEventBelongsToEntry(const std::wstring &path,
                                        const ScriptModEntry &entry) {
    if (path.empty())
        return false;

    if (entry.SourceKind == ScriptModEntrySourceKind::ZipPackage)
        return SamePathInsensitive(path, utils::Utf8ToUtf16(entry.SourcePath));

    if (entry.SourceKind == ScriptModEntrySourceKind::SingleFile) {
        if (SamePathInsensitive(path, utils::Utf8ToUtf16(entry.EntryPath)))
            return true;
        if (!entry.ResourceRootDirectory.empty() &&
            IsPathInsideOrSameRoot(path, utils::Utf8ToUtf16(entry.ResourceRootDirectory))) {
            return true;
        }
        return false;
    }

    return !entry.RootDirectory.empty() && IsPathInsideOrSameRoot(path, utils::Utf8ToUtf16(entry.RootDirectory));
}

bool ScriptHotReloadEventLooksRelevant(const ScriptFileWatcher::Event &event,
                                       const ScriptModEntry &entry) {
    if (event.Overflow)
        return ScriptHotReloadOverflowCanAffectEntry(event, entry);
    if (IsSourceRootLifecycleEvent(event, entry))
        return true;
    if (!ScriptHotReloadEventBelongsToEntry(event.Path, entry))
        return false;

    if (entry.SourceKind == ScriptModEntrySourceKind::ZipPackage)
        return EndsWithInsensitive(event.Path, L".zip") &&
               SamePathInsensitive(event.Path, utils::Utf8ToUtf16(entry.SourcePath));

    return EndsWithInsensitive(event.Path, L".as");
}

bool ScriptHotReloadEventLooksRelevantToLibraryUse(const ScriptFileWatcher::Event &event,
                                                   const ScriptLibraryUse &library) {
    if (library.RootDirectory.empty())
        return false;

    if (event.Overflow)
        return IsDirectoryAffectedByWatchedRoot(event, utils::Utf8ToUtf16(library.RootDirectory));

    if (IsRootLifecycleAction(event.Action) &&
        SamePathInsensitive(event.Path, utils::Utf8ToUtf16(library.RootDirectory))) {
        return true;
    }

    if (!IsPathInsideOrSameRoot(event.Path, utils::Utf8ToUtf16(library.RootDirectory)))
        return false;

    return EndsWithInsensitive(event.Path, L".as");
}

} // namespace BML
