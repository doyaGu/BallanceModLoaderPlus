#include "CustomMaps/MapCatalog.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#if BML_RUNTIME_SDL
#include <SDL3/SDL_filesystem.h>
#endif
#include "Platform/FileSystemNative.h"

#include "Logging/Logger.h"
#include "PathUtils.h"
#include "StringUtils.h"

namespace {

std::filesystem::path Utf8ToFsPath(const std::string &path) {
    return std::filesystem::path(
        std::u8string_view(reinterpret_cast<const char8_t *>(path.data()), path.size()));
}

} // namespace

MapEntry::~MapEntry() {
    if (m_BeingDeleted)
        return;
    m_BeingDeleted = true;

    for (auto *child : children) {
        if (child && !child->m_BeingDeleted) {
            child->parent = nullptr;
            delete child;
        }
    }
    children.clear();

    if (parent && !parent->m_BeingDeleted) {
        const auto it = std::find(parent->children.begin(), parent->children.end(), this);
        if (it != parent->children.end())
            parent->children.erase(it);
    }
}

bool MapEntry::operator<(const MapEntry &rhs) const {
    if (type != rhs.type)
        return type < rhs.type;
    return utils::CompareLocaleStrings(name, rhs.name) < 0;
}

MapCatalog::MapCatalog() : m_Root(std::make_unique<MapEntry>(nullptr, MAP_ENTRY_DIR)) {}

bool MapCatalog::ResolveFile(const std::string &mapsDirectory, std::string_view relativePath,
                             std::string &path, std::string &error) {
    path.clear();
    error.clear();
    if (mapsDirectory.empty() || relativePath.empty()) {
        error = "provide a map path relative to ModLoader/Maps";
        return false;
    }

    if (!utils::IsValidUtf8(relativePath)) {
        error = "the map path is not valid UTF-8";
        return false;
    }

    std::string normalized(relativePath);
    std::replace(normalized.begin(), normalized.end(), '\\', '/');
    if (utils::IsPathRootedUtf8(normalized) || normalized.find(':') != std::string::npos) {
        error = "use a path relative to ModLoader/Maps";
        return false;
    }
    for (std::size_t begin = 0; begin < normalized.size();) {
        auto end = normalized.find('/', begin);
        if (end == std::string::npos)
            end = normalized.size();
        if (normalized.substr(begin, end - begin) == "..") {
            error = "parent-directory paths are not allowed";
            return false;
        }
        begin = end + 1;
    }
    if (!IsSupportedFileType(normalized)) {
        error = "only .nmo and .cmo maps can be loaded";
        return false;
    }

    const std::string candidate = utils::CombinePathUtf8(mapsDirectory, normalized);
    return ValidateFile(mapsDirectory, candidate, path, error);
}

bool MapCatalog::ValidateFile(const std::string &mapsDirectory, const std::string &candidate,
                              std::string &path, std::string &error) {
    path.clear();
    error.clear();
    if (mapsDirectory.empty() || candidate.empty() || !IsSupportedFileType(candidate)) {
        error = "only .nmo and .cmo maps can be loaded";
        return false;
    }
    if (!utils::FileExistsUtf8(candidate)) {
        error = "map file was not found";
        return false;
    }
    std::wstring filePathW;
    if (!utils::TryGetFinalPathInsideRootW(utils::Utf8ToUtf16(candidate),
                                           utils::Utf8ToUtf16(mapsDirectory),
                                           filePathW)) {
        error = "the map could not be resolved inside ModLoader/Maps";
        return false;
    }
    std::string filePath = utils::Utf16ToUtf8(filePathW);
    if (!IsSupportedFileType(filePath)) {
        error = "the resolved map path is not a supported file";
        return false;
    }

    path = std::move(filePath);
    return true;
}

bool MapCatalog::Refresh(const std::string &path, int maxDepth, Logger *logger) {
    if (path.empty() || !utils::IsValidUtf8(path))
        return false;
    auto newRoot = std::unique_ptr<MapEntry>(new(std::nothrow) MapEntry(nullptr, MAP_ENTRY_DIR));
    if (!newRoot) {
        if (logger)
            logger->Error("Failed to allocate memory for maps root");
        return false;
    }

    newRoot->name = "Maps";
    newRoot->path = path;

    std::error_code error;
    const auto status = std::filesystem::status(Utf8ToFsPath(path), error);
    if (status.type() != std::filesystem::file_type::not_found) {
        if (error) {
            if (logger)
                logger->Error("Failed to inspect maps directory: %s (error %d)", path.c_str(), error.value());
            return false;
        }
        if (!std::filesystem::is_directory(status)) {
            if (logger)
                logger->Error("Maps path is not a directory: %s", path.c_str());
            return false;
        }
        std::wstring rootPathW;
        if (!utils::TryGetFinalPathW(utils::Utf8ToUtf16(path), rootPathW) ||
            ExploreMaps(newRoot.get(), maxDepth, logger, utils::Utf16ToUtf8(rootPathW)) == ScanResult::Failure)
            return false;
    }
    m_Root = std::move(newRoot);
    return true;
}

std::vector<std::string> MapCatalog::ListFiles(std::string_view fragment, std::size_t limit) const {
    std::vector<std::string> paths;
    if (!m_Root || m_Root->path.empty() || limit == 0)
        return paths;

    const std::string search(fragment);
    std::vector<const MapEntry *> pending{m_Root.get()};
    while (!pending.empty() && paths.size() < limit) {
        const MapEntry *entry = pending.back();
        pending.pop_back();
        if (entry->type == MAP_ENTRY_DIR) {
            for (auto it = entry->children.rbegin(); it != entry->children.rend(); ++it)
                pending.push_back(*it);
            continue;
        }

        if (entry->path.size() <= m_Root->path.size())
            continue;
        std::string relative = entry->path.substr(m_Root->path.size());
        if (!relative.empty() && (relative.front() == '\\' || relative.front() == '/'))
            relative.erase(relative.begin());

        if (!utils::ContainsUtf8CaseInsensitive(relative, search))
            continue;
        paths.push_back(std::move(relative));
    }
    return paths;
}

MapCatalog::ScanResult MapCatalog::ExploreMaps(MapEntry *maps, int depth, Logger *logger,
                                               const std::string &rootPath) {
    if (!maps || maps->type != MAP_ENTRY_DIR || maps->path.empty())
        return ScanResult::Failure;
    if (depth <= 0)
        return ScanResult::Success;

    const std::wstring rootPathW = utils::Utf8ToUtf16(rootPath);
    auto scanEntry = [&](const std::string &name) {
        try {
            if (name.empty() || !utils::IsValidUtf8(name))
                return true;
            std::string path = utils::CombinePathUtf8(maps->path, name);
            std::wstring finalPathW;
            if (!utils::TryGetFinalPathInsideRootW(utils::Utf8ToUtf16(path), rootPathW, finalPathW))
                return true;
            const std::string finalPath = utils::Utf16ToUtf8(finalPathW);
            const bool dir = utils::DirectoryExistsUtf8(path);
            if (!dir && (!IsSupportedFileType(path) || !IsSupportedFileType(finalPath)))
                return true;
            // Do not recurse through directory links (cycles and repeated subtrees).
            if (dir && BML::Platform::IsLink(path))
                return true;
            auto entry = std::make_unique<MapEntry>(maps, dir ? MAP_ENTRY_DIR : MAP_ENTRY_FILE);
            entry->name = dir ? name : utils::RemoveExtensionUtf8(name);
            entry->path = std::move(path);
            maps->children.push_back(entry.get());
            auto *child = entry.release();
            if (dir && ExploreMaps(child, depth - 1, logger, rootPath) == ScanResult::Failure)
                return false;
            return true;
        } catch (...) {
            return false;
        }
    };
#if BML_RUNTIME_SDL
    const bool ok = SDL_EnumerateDirectory(maps->path.c_str(), [](void *data, const char *, const char *name) {
        try {
            const auto &scan = *static_cast<const decltype(scanEntry) *>(data);
            return scan(name ? std::string(name) : std::string()) ? SDL_ENUM_CONTINUE : SDL_ENUM_FAILURE;
        } catch (...) {
            return SDL_ENUM_FAILURE;
        }
    }, &scanEntry);
#else
    std::error_code error;
    std::filesystem::directory_iterator it(Utf8ToFsPath(maps->path), error), end;
    for (; !error && it != end; it.increment(error)) {
        if (!scanEntry(utils::Utf16ToUtf8(it->path().filename().wstring())))
            return ScanResult::Failure;
    }
    const bool ok = !error;
#endif
    if (!ok)
        return ScanResult::Failure;
    if (!maps->children.empty()) {
        try {
            std::sort(maps->children.begin(), maps->children.end(),
                      [](const MapEntry *lhs, const MapEntry *rhs) {
                          return lhs && rhs && *lhs < *rhs;
                      });
        } catch (...) {
            if (logger)
                logger->Error("Failed to sort map entries");
            return ScanResult::Failure;
        }
    }
    return ScanResult::Success;
}

bool MapCatalog::IsSupportedFileType(std::string_view path) {
    const std::size_t dotPos = path.find_last_of('.');
    if (path.empty() || dotPos == std::string_view::npos || dotPos >= path.length() - 1)
        return false;

    std::string extension(path.substr(dotPos));
    std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return extension == ".nmo" || extension == ".cmo";
}
