#include "CustomMaps/MapStaging.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <utility>

#include "CKPathManager.h"

#include "CustomMaps/CustomMapLoad.h"
#include "Engine/Text.h"
#include "PathUtils.h"
#include "Platform/FileSystemNative.h"
#include "StringUtils.h"

namespace CustomMap {
namespace {

constexpr char StagingRootName[] = "BMLPlus.Staging";

std::string MakeSessionName() {
    char name[48]{};
    std::snprintf(name, sizeof(name), "%08lX-%016llX",
                  static_cast<unsigned long>(BML::Platform::ProcessId()),
                  static_cast<unsigned long long>(
                      std::chrono::steady_clock::now().time_since_epoch().count()));
    name[sizeof(name) - 1] = '\0';
    return name;
}

bool IsAsciiPath(std::string_view text) noexcept {
    if (text.empty())
        return false;
    for (char ch : text) {
        const auto byte = static_cast<unsigned char>(ch);
        if (byte == 0u || byte >= 0x80u)
            return false;
    }
    return true;
}

std::filesystem::path Utf8ToFsPath(const std::string &path) {
    return std::filesystem::path(
        std::u8string_view(reinterpret_cast<const char8_t *>(path.data()), path.size()));
}

bool DeleteOwnedFile(const std::string &path) {
    if (path.empty())
        return true;
    return utils::DeleteFileUtf8(path) || !utils::PathExistsUtf8(path);
}

} // namespace

MapStaging::~MapStaging() {
    Shutdown();
}

void MapStaging::InitializeAtBase(const std::string &stagingBase,
                                  const std::string &tempDirectory) {
    Shutdown();

    m_TempDirectory = tempDirectory;
    if (!stagingBase.empty()) {
        m_RootDirectory = utils::CombinePathUtf8(stagingBase, StagingRootName);
        m_RelativeDirectory = utils::CombinePathUtf8(StagingRootName, MakeSessionName());
        m_SessionDirectory = utils::CombinePathUtf8(stagingBase, m_RelativeDirectory);
    }
}

void MapStaging::Initialize(const std::string &gameDirectory,
                            const std::string &tempDirectory) {
    std::string stagingBase = utils::GetDirectoryUtf8(utils::GetExecutablePathUtf8());
    const std::wstring trimmedBaseW = utils::TrimTrailingSeparatorsW(utils::Utf8ToUtf16(stagingBase));
    const std::string trimmedBase = utils::Utf16ToUtf8(trimmedBaseW);
    const std::string parentBase = utils::Utf16ToUtf8(utils::GetParentDirectoryW(trimmedBaseW));
    if (!gameDirectory.empty() &&
        utils::GetFileNameUtf8(trimmedBase) == "MacOS" &&
        utils::FileExistsUtf8(utils::CombinePathUtf8(parentBase, "Info.plist"))) {
        stagingBase = gameDirectory;
    }
    InitializeAtBase(stagingBase, tempDirectory);
}

#ifdef BML_TEST
void MapStaging::InitializeWithStagingBaseForTest(const std::string &stagingBase,
                                                  const std::string &tempDirectory) {
    InitializeAtBase(stagingBase, tempDirectory);
}
#endif

void MapStaging::Shutdown() {
    if (!m_PendingFile.empty())
        DeleteOwnedFile(m_PendingFile);
    m_PendingAttempt = 0;
    m_PendingFile.clear();

    ReleaseLoaded();
    for (const std::string &file : m_RetainedFiles)
        DeleteOwnedFile(file);
    m_RetainedFiles.clear();

    std::error_code ignored;
    const auto removeEmptyDirectory = [&](const std::string &directory) {
        if (!directory.empty())
            std::filesystem::remove(Utf8ToFsPath(directory), ignored);
    };
    if (!m_TempDirectory.empty())
        removeEmptyDirectory(utils::CombinePathUtf8(m_TempDirectory, "Maps"));
    removeEmptyDirectory(m_SessionDirectory);
    removeEmptyDirectory(m_RootDirectory);

    m_TempDirectory.clear();
    m_RootDirectory.clear();
    m_SessionDirectory.clear();
    m_RelativeDirectory.clear();
}

bool MapStaging::Prepare(const std::string &sourcePath, std::uint64_t attempt,
                         CKPathManager *pathManager, StagedMap &staged,
                         std::string &error) {
    staged = {};
    error.clear();
    if (attempt == 0) {
        error = "cannot stage '" + sourcePath + "': the staging attempt id is invalid";
        return false;
    }
    if (m_PendingAttempt != 0 || !m_PendingFile.empty()) {
        error = "cannot stage '" + sourcePath + "': another prepared map is still pending";
        return false;
    }
    if (sourcePath.empty() || !utils::IsValidUtf8(sourcePath) || !utils::FileExistsUtf8(sourcePath)) {
        error = "cannot stage '" + sourcePath + "': the source map no longer exists";
        return false;
    }

    const std::string extension = utils::GetExtensionUtf8(sourcePath);
    if (utils::CompareLocaleStrings(extension, ".nmo") != 0 &&
        utils::CompareLocaleStrings(extension, ".cmo") != 0) {
        error = "cannot stage '" + sourcePath + "': only .nmo and .cmo maps can be staged";
        return false;
    }

    std::string resolvedSource = utils::ResolvePathUtf8(sourcePath);
    if (resolvedSource.empty())
        resolvedSource = sourcePath;
    const std::string fileName = CustomMapLoad::MakeTempFileNameUtf8(
        resolvedSource, extension, attempt);

    std::string relativeFailure;
    if (!m_SessionDirectory.empty() && !m_RelativeDirectory.empty()) {
        const std::string destination = utils::CombinePathUtf8(m_SessionDirectory, fileName);
        const std::string relativePath = utils::CombinePathUtf8(m_RelativeDirectory, fileName);
        utils::CreateFileTreeUtf8(m_SessionDirectory);
        if (!utils::CopyFileUtf8(sourcePath, destination)) {
            relativeFailure = "relative staging directory '" + m_SessionDirectory + "' is not writable";
        } else if (!IsAsciiPath(relativePath)) {
            relativeFailure = "relative staging path '" + relativePath + "' is not ASCII";
        } else {
            const auto encoded = BML::CKText::EncodeEnginePath(relativePath);
            if (!encoded.Ok) {
                relativeFailure = "relative staging encoding failed: " + encoded.Diagnostic;
            } else if (!CanResolve(pathManager, encoded.EncodedPath)) {
                relativeFailure = "CKPathManager could not resolve relative staging path '" +
                                  relativePath + "'";
            } else {
                staged.Attempt = attempt;
                staged.LoadPath = encoded.EncodedPath;
                m_PendingAttempt = attempt;
                m_PendingFile = destination;
                return true;
            }
        }
        DiscardFile(destination);
        staged.LoadPath.clear();
    } else {
        relativeFailure = "relative staging directory is not configured";
    }

    if (m_TempDirectory.empty()) {
        error = "cannot stage '" + sourcePath + "': " + relativeFailure +
                "; no fallback temp directory exists";
        return false;
    }

    const std::string fallbackDir = utils::CombinePathUtf8(m_TempDirectory, "Maps");
    const std::string fallback = utils::CombinePathUtf8(fallbackDir, fileName);
    utils::CreateFileTreeUtf8(fallbackDir);
    if (!utils::CopyFileUtf8(sourcePath, fallback)) {
        DiscardFile(fallback);
        error = "cannot stage '" + sourcePath + "': " + relativeFailure +
                "; fallback temp directory '" + fallbackDir + "' is not writable";
        return false;
    }

    const auto encodedFallback = BML::CKText::EncodeEnginePath(fallback);
    if (!encodedFallback.Ok) {
        DiscardFile(fallback);
        error = "cannot stage '" + sourcePath + "': " + relativeFailure +
                "; fallback encoding failed: " + encodedFallback.Diagnostic;
        return false;
    }

    if (!CanResolve(pathManager, encodedFallback.EncodedPath)) {
        DiscardFile(fallback);
        staged.LoadPath.clear();
        error = "cannot stage '" + sourcePath + "': " + relativeFailure +
                "; CKPathManager could not resolve fallback staging path '" + fallback + "'";
        return false;
    }

    staged.Attempt = attempt;
    staged.LoadPath = encodedFallback.EncodedPath;
    m_PendingAttempt = attempt;
    m_PendingFile = fallback;
    return true;
}

bool MapStaging::Complete(std::uint64_t attempt, StagedMapCompletion completion) {
    if (attempt == 0 || attempt != m_PendingAttempt || m_PendingFile.empty())
        return false;

    switch (completion) {
    case StagedMapCompletion::Loaded:
        ReleaseLoaded();
        m_LoadedFile = std::move(m_PendingFile);
        break;
    case StagedMapCompletion::Discarded:
        DiscardFile(m_PendingFile);
        break;
    case StagedMapCompletion::Retained:
        m_RetainedFiles.push_back(std::move(m_PendingFile));
        break;
    }

    m_PendingAttempt = 0;
    m_PendingFile.clear();
    return true;
}

void MapStaging::ReleaseLoaded() {
    DiscardFile(m_LoadedFile);
    m_LoadedFile.clear();
}

void MapStaging::DiscardFile(const std::string &path) {
    if (!path.empty() && !DeleteOwnedFile(path))
        m_RetainedFiles.push_back(path);
}

bool MapStaging::CanResolve(CKPathManager *pathManager,
                            const std::string &loadPath) {
    if (!pathManager || loadPath.empty())
        return false;

    XString resolved(loadPath.c_str());
    return pathManager->ResolveFileName(resolved, DATA_PATH_IDX, -1) == CK_OK;
}

} // namespace CustomMap
