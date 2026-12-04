#ifndef BML_CUSTOM_MAPS_MAP_STAGING_H
#define BML_CUSTOM_MAPS_MAP_STAGING_H

#include <cstdint>
#include <string>
#include <vector>

class CKPathManager;

namespace CustomMap {

struct StagedMap {
    std::uint64_t Attempt = 0;
    std::string LoadPath;
};

enum class StagedMapCompletion {
    Loaded,
    Discarded,
    Retained,
};

class MapStaging {
public:
    MapStaging() = default;
    ~MapStaging();

    MapStaging(const MapStaging &) = delete;
    MapStaging &operator=(const MapStaging &) = delete;

    void Initialize(const std::string &gameDirectory, const std::string &tempDirectory);
#ifdef BML_TEST
    void InitializeWithStagingBaseForTest(const std::string &stagingBase,
                                          const std::string &tempDirectory);
#endif
    void Shutdown();

    bool Prepare(const std::string &sourcePath, std::uint64_t attempt,
                 CKPathManager *pathManager, StagedMap &staged, std::string &error);
    bool Complete(std::uint64_t attempt, StagedMapCompletion completion);
    void ReleaseLoaded();

    const std::string &SessionDirectory() const noexcept { return m_SessionDirectory; }
    const std::string &RootDirectory() const noexcept { return m_RootDirectory; }

private:
    void InitializeAtBase(const std::string &stagingBase, const std::string &tempDirectory);
    static bool CanResolve(CKPathManager *pathManager, const std::string &loadPath);
    void DiscardFile(const std::string &path);

    std::string m_TempDirectory;
    std::string m_RootDirectory;
    std::string m_SessionDirectory;
    std::string m_RelativeDirectory;
    bool m_OwnRootDirectory = false;
    bool m_OwnSessionDirectory = false;
    bool m_OwnFallbackDirectory = false;
    std::uint64_t m_PendingAttempt = 0;
    std::string m_PendingFile;
    std::string m_LoadedFile;
    std::vector<std::string> m_RetainedFiles;
};

} // namespace CustomMap

#endif // BML_CUSTOM_MAPS_MAP_STAGING_H
