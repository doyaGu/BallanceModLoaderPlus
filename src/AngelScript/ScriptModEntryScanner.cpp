#include "ScriptPathUtils.h"
#include "ScriptModEntryScanner.h"

#include <cctype>
#include <cwchar>

#include "Utils/PathUtils.h"
#include "Utils/StringUtils.h"

namespace BML {

namespace {

std::wstring RemoveScriptEntrySuffix(const std::wstring &entryPath) {
    std::wstring fileName = utils::GetFileNameW(entryPath);
    constexpr wchar_t suffix[] = L".mod.as";
    constexpr size_t suffixLength = (sizeof(suffix) / sizeof(suffix[0])) - 1;
    if (fileName.size() > suffixLength &&
        ScriptPathCaseCompare(fileName.c_str() + fileName.size() - suffixLength, suffix) == 0) {
        fileName.resize(fileName.size() - suffixLength);
    }
    return fileName;
}

ScriptModLoadCandidate MakeSingleFileCandidate(const std::wstring &entryPath) {
    const std::wstring parent = utils::GetDirectoryW(entryPath);
    const std::wstring stem = RemoveScriptEntrySuffix(entryPath);

    ScriptModLoadCandidate candidate;
    candidate.SourceKind = ScriptModEntrySourceKind::SingleFile;
    candidate.SourcePath = entryPath;
    candidate.RootDirectory = utils::CombinePathW(parent, stem);
    candidate.ResourceRootDirectory = candidate.RootDirectory;
    candidate.EntryPaths.push_back(entryPath);
    candidate.SyntheticId = MakeSyntheticScriptModId(candidate.RootDirectory);
    return candidate;
}

} // namespace

bool IsScriptModEntryName(const wchar_t *name) {
    if (!name || name[0] == L'\0')
        return false;
    const std::wstring value = name;
    constexpr wchar_t suffix[] = L".mod.as";
    constexpr size_t suffixLength = (sizeof(suffix) / sizeof(suffix[0])) - 1;
    return value.size() > suffixLength &&
           ScriptPathCaseCompare(value.c_str() + value.size() - suffixLength, suffix) == 0;
}

std::vector<std::wstring> FindScriptModEntryPaths(const std::wstring &directory) {
    std::vector<std::wstring> entries;
    if (directory.empty() || !utils::DirectoryExistsW(directory))
        return entries;

    for (const auto &name : utils::ListFilesW(directory))
        if (IsScriptModEntryName(name.c_str()))
            entries.push_back(utils::CombinePathW(directory, name));
    return entries;
}

size_t FindScriptModCandidates(const std::wstring &path, std::vector<ScriptModLoadCandidate> &candidates) {
    if (path.empty() || !utils::DirectoryExistsW(path))
        return 0;

    for (const auto &name : utils::ListFilesW(path))
        if (IsScriptModEntryName(name.c_str()))
            candidates.push_back(MakeSingleFileCandidate(utils::CombinePathW(path, name)));
    for (const auto &name : utils::ListDirectoriesW(path)) {
        const auto child = utils::CombinePathW(path, name);
        auto entries = FindScriptModEntryPaths(child);
        if (entries.empty()) continue;
        auto candidate = MakeDirectoryScriptModCandidate(child, ScriptModEntrySourceKind::Directory, child);
        candidate.EntryPaths = std::move(entries);
        candidates.push_back(std::move(candidate));
    }
    return candidates.size();
}

std::string MakeSyntheticScriptModId(const std::wstring &rootDirectory) {
    const std::wstring directoryName = utils::GetFileNameW(rootDirectory);
    return "script:" + utils::Utf16ToUtf8(directoryName.empty() ? rootDirectory : directoryName);
}

std::string MakeSyntheticScriptModuleName(const std::wstring &rootDirectory) {
    const std::wstring directoryName = utils::GetFileNameW(rootDirectory);
    std::string suffix = utils::Utf16ToUtf8(directoryName.empty() ? rootDirectory : directoryName);
    for (char &ch : suffix) {
        const unsigned char value = static_cast<unsigned char>(ch);
        if (!std::isalnum(value) && ch != '.' && ch != '_' && ch != '-')
            ch = '_';
    }
    return "bml.script.entry." + suffix;
}

ScriptModLoadCandidate MakeDirectoryScriptModCandidate(const std::wstring &rootDirectory,
                                                       ScriptModEntrySourceKind sourceKind,
                                                       const std::wstring &sourcePath) {
    ScriptModLoadCandidate candidate;
    candidate.SourceKind = sourceKind;
    candidate.SourcePath = sourcePath.empty() ? rootDirectory : sourcePath;
    candidate.RootDirectory = rootDirectory;
    candidate.ResourceRootDirectory = rootDirectory;
    candidate.EntryPaths = FindScriptModEntryPaths(rootDirectory);
    candidate.SyntheticId = MakeSyntheticScriptModId(rootDirectory);
    return candidate;
}

ScriptModEntry MakeScriptModEntry(const ScriptModLoadCandidate &candidate, const std::wstring &entryPath) {
    ScriptModEntry entry;
    entry.SourceKind = candidate.SourceKind;
    entry.SourcePath = utils::Utf16ToUtf8(candidate.SourcePath);
    entry.RootDirectory = utils::Utf16ToUtf8(candidate.RootDirectory);
    entry.EntryPath = utils::Utf16ToUtf8(entryPath);
    entry.ResourceRootDirectory = utils::Utf16ToUtf8(candidate.ResourceRootDirectory.empty()
                                      ? candidate.RootDirectory
                                      : candidate.ResourceRootDirectory);
    entry.EntryFilename = utils::Utf16ToUtf8(utils::GetFileNameW(entryPath));
    entry.SyntheticId = candidate.SyntheticId.empty()
                            ? MakeSyntheticScriptModId(candidate.RootDirectory)
                            : candidate.SyntheticId;
    return entry;
}

} // namespace BML
