#ifndef BML_MAPCATALOG_H
#define BML_MAPCATALOG_H

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

class Logger;

enum MapEntryType {
    MAP_ENTRY_DIR,
    MAP_ENTRY_FILE,
};

struct MapEntry {
    MapEntry *parent = nullptr;
    MapEntryType type;
    std::string name;
    std::string path;
    std::vector<MapEntry *> children;
    bool m_BeingDeleted = false;

    explicit MapEntry(MapEntry *parent, MapEntryType entryType) : parent(parent), type(entryType) {}

    ~MapEntry();

    MapEntry(const MapEntry &) = delete;
    MapEntry &operator=(const MapEntry &) = delete;
    MapEntry(MapEntry &&) = delete;
    MapEntry &operator=(MapEntry &&) = delete;

    bool operator<(const MapEntry &rhs) const;
    bool operator>(const MapEntry &rhs) const { return rhs < *this; }
    bool operator<=(const MapEntry &rhs) const { return !(rhs < *this); }
    bool operator>=(const MapEntry &rhs) const { return !(*this < rhs); }
};

class MapCatalog {
public:
    MapCatalog();

    MapEntry *GetRoot() const { return m_Root.get(); }

    bool Refresh(const std::string &path, int maxDepth, Logger *logger);
    std::vector<std::string> ListFiles(std::string_view fragment, std::size_t limit) const;
    static bool ResolveFile(const std::string &mapsDirectory, std::string_view relativePath,
                            std::string &path, std::string &error);
    static bool ValidateFile(const std::string &mapsDirectory, const std::string &candidate,
                             std::string &path, std::string &error);

private:
    enum class ScanResult {
        Success,
        Failure,
    };

    static ScanResult ExploreMaps(MapEntry *maps, int depth, Logger *logger,
                                  const std::string &rootPath);
    static bool IsSupportedFileType(std::string_view path);

    std::unique_ptr<MapEntry> m_Root;
};

#endif // BML_MAPCATALOG_H
