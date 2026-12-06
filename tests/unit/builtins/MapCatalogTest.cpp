#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <type_traits>

#include <gtest/gtest.h>

#include "CustomMaps/MapCatalog.h"
#include "Platform/FileSystemNative.h"
#include "StringUtils.h"

namespace {

static_assert(!std::is_copy_constructible_v<MapEntry>);
static_assert(!std::is_copy_assignable_v<MapEntry>);
static_assert(!std::is_move_constructible_v<MapEntry>);
static_assert(!std::is_move_assignable_v<MapEntry>);

std::string FsPathToUtf8(const std::filesystem::path &path) {
    const auto u8 = path.u8string();
    return std::string(reinterpret_cast<const char *>(u8.data()), u8.size());
}

class TemporaryMapDirectory {
public:
    TemporaryMapDirectory() {
        const auto tick = static_cast<unsigned long long>(
            std::chrono::steady_clock::now().time_since_epoch().count());
        m_Path = std::filesystem::temp_directory_path() /
                 ("bml-map-catalog-" + std::to_string(BML::Platform::ProcessId()) + "-" +
                  std::to_string(tick));
        std::filesystem::create_directories(m_Path);
    }

    ~TemporaryMapDirectory() {
        std::error_code error;
        std::filesystem::remove_all(m_Path, error);
    }

    const std::filesystem::path &Path() const { return m_Path; }
    std::string Utf8() const { return FsPathToUtf8(m_Path); }

private:
    std::filesystem::path m_Path;
};

TEST(MapCatalogTest, EmptyRefreshReplacesPreviouslyPopulatedSnapshot) {
    TemporaryMapDirectory maps;
    const auto mapPath = maps.Path() / "example.nmo";
    std::ofstream(mapPath, std::ios::binary).put('\0');

    MapCatalog catalog;
    ASSERT_TRUE(catalog.Refresh(maps.Utf8(), 8, nullptr));
    ASSERT_EQ(catalog.GetRoot()->children.size(), 1u);

    ASSERT_TRUE(std::filesystem::remove(mapPath));
    EXPECT_TRUE(catalog.Refresh(maps.Utf8(), 8, nullptr));
    EXPECT_TRUE(catalog.GetRoot()->children.empty());
}

TEST(MapCatalogTest, MissingDirectoryProducesAnEmptySnapshot) {
    TemporaryMapDirectory maps;
    std::ofstream(maps.Path() / "example.cmo", std::ios::binary).put('\0');

    MapCatalog catalog;
    ASSERT_TRUE(catalog.Refresh(maps.Utf8(), 8, nullptr));
    ASSERT_FALSE(catalog.GetRoot()->children.empty());

    const std::string missing = FsPathToUtf8(maps.Path() / "missing");
    EXPECT_TRUE(catalog.Refresh(missing, 8, nullptr));
    EXPECT_TRUE(catalog.GetRoot()->children.empty());
    EXPECT_EQ(catalog.GetRoot()->path, missing);
}

TEST(MapCatalogTest, RefreshAppliesChangedMaximumDepth) {
    TemporaryMapDirectory maps;
    const auto nested = maps.Path() / "nested";
    std::filesystem::create_directory(nested);
    std::ofstream(nested / "deep.nmo", std::ios::binary).put('\0');

    MapCatalog catalog;
    ASSERT_TRUE(catalog.Refresh(maps.Utf8(), 1, nullptr));
    ASSERT_EQ(catalog.GetRoot()->children.size(), 1u);
    ASSERT_EQ(catalog.GetRoot()->children.front()->type, MAP_ENTRY_DIR);
    EXPECT_TRUE(catalog.GetRoot()->children.front()->children.empty());

    ASSERT_TRUE(catalog.Refresh(maps.Utf8(), 2, nullptr));
    ASSERT_EQ(catalog.GetRoot()->children.size(), 1u);
    ASSERT_EQ(catalog.GetRoot()->children.front()->children.size(), 1u);
    EXPECT_EQ(catalog.GetRoot()->children.front()->children.front()->name, "deep");
}

TEST(MapCatalogTest, FailedRefreshPreservesTheLastCompleteSnapshot) {
    TemporaryMapDirectory maps;
    std::ofstream(maps.Path() / "example.nmo", std::ios::binary).put('\0');

    MapCatalog catalog;
    ASSERT_TRUE(catalog.Refresh(maps.Utf8(), 8, nullptr));
    ASSERT_EQ(catalog.GetRoot()->children.size(), 1u);
    const std::string previousPath = catalog.GetRoot()->path;

    const auto regularFile = maps.Path() / "not-a-directory";
    std::ofstream(regularFile, std::ios::binary).put('\0');
    EXPECT_FALSE(catalog.Refresh(FsPathToUtf8(regularFile), 8, nullptr));
    EXPECT_EQ(catalog.GetRoot()->path, previousPath);
    EXPECT_EQ(catalog.GetRoot()->children.size(), 1u);
}

TEST(MapCatalogTest, ResolvesNestedUtf8MapPathWithSpaces) {
    TemporaryMapDirectory maps;
    const auto nested = maps.Path() / "sub folder";
    std::filesystem::create_directory(nested);
    const auto mapPath = nested / std::filesystem::u8path("\xE5\x9C\xB0\xE5\x9B\xBE.cmo");
    std::ofstream(mapPath, std::ios::binary).put('\0');

    std::string resolved;
    std::string error;
    EXPECT_TRUE(MapCatalog::ResolveFile(maps.Utf8(),
                                        "sub folder/\xE5\x9C\xB0\xE5\x9B\xBE.cmo",
                                        resolved, error)) << error;
    EXPECT_EQ(resolved, FsPathToUtf8(std::filesystem::canonical(mapPath)));
}

TEST(MapCatalogTest, RejectsPathsOutsideMapsAndUnsupportedFiles) {
    TemporaryMapDirectory maps;
    const auto outside = std::filesystem::u8path(maps.Utf8() + "-outside.nmo");
    std::ofstream(maps.Path() / "notes.txt", std::ios::binary).put('\0');
    std::ofstream(outside, std::ios::binary).put('\0');

    std::string resolved;
    std::string error;
    EXPECT_FALSE(MapCatalog::ResolveFile(maps.Utf8(), "../outside.nmo", resolved, error));
    EXPECT_TRUE(resolved.empty());
    EXPECT_FALSE(MapCatalog::ResolveFile(maps.Utf8(), "notes.txt", resolved, error));
    EXPECT_FALSE(MapCatalog::ResolveFile(maps.Utf8(), "missing.nmo", resolved, error));
    EXPECT_FALSE(MapCatalog::ResolveFile(maps.Utf8(), "C:\\outside.nmo", resolved, error));
    EXPECT_FALSE(MapCatalog::ResolveFile(maps.Utf8(), "", resolved, error));
    EXPECT_FALSE(MapCatalog::ResolveFile(maps.Utf8(), "\xFF.nmo", resolved, error));
    EXPECT_FALSE(MapCatalog::ValidateFile(maps.Utf8(), FsPathToUtf8(outside), resolved, error));
    std::filesystem::remove(outside);
}

TEST(MapCatalogTest, RejectsMapSymlinkEscapingDirectory) {
    TemporaryMapDirectory maps;
    const auto outside = std::filesystem::u8path(maps.Utf8() + "-outside-link-target.nmo");
    std::ofstream(outside, std::ios::binary).put('\0');
    std::error_code linkError;
    std::filesystem::create_symlink(outside, maps.Path() / "linked.nmo", linkError);
    if (linkError) {
        std::filesystem::remove(outside);
        GTEST_SKIP() << "symlinks are unavailable: " << linkError.message();
    }

    std::string resolved;
    std::string error;
    EXPECT_FALSE(MapCatalog::ResolveFile(maps.Utf8(), "linked.nmo", resolved, error));
    EXPECT_FALSE(MapCatalog::ValidateFile(maps.Utf8(),
                                          FsPathToUtf8(maps.Path() / "linked.nmo"), resolved, error));
    EXPECT_TRUE(resolved.empty());

    MapCatalog catalog;
    ASSERT_TRUE(catalog.Refresh(maps.Utf8(), 8, nullptr));
    EXPECT_TRUE(catalog.GetRoot()->children.empty());
    std::filesystem::remove(outside);
}

TEST(MapCatalogTest, ListsOnlyLoadableRelativePathsAtConfiguredDepth) {
    TemporaryMapDirectory maps;
    const auto nested = maps.Path() / "folder";
    const auto deeper = nested / "deeper";
    std::filesystem::create_directories(deeper);
    std::ofstream(maps.Path() / "first.nmo", std::ios::binary).put('\0');
    std::ofstream(nested / "second.cmo", std::ios::binary).put('\0');
    std::ofstream(deeper / "third.nmo", std::ios::binary).put('\0');
    std::ofstream(nested / "notes.txt", std::ios::binary).put('\0');

    MapCatalog catalog;
    ASSERT_TRUE(catalog.Refresh(maps.Utf8(), 2, nullptr));
    const std::string nestedExpected = "folder/second.cmo";
    EXPECT_EQ(catalog.ListFiles({}, 10),
              (std::vector<std::string>{nestedExpected, "first.nmo"}));
    EXPECT_EQ(catalog.ListFiles("SECOND", 10),
              (std::vector<std::string>{nestedExpected}));
    const auto firstMatch = catalog.ListFiles({}, 1);
    ASSERT_EQ(firstMatch, (std::vector<std::string>{nestedExpected}));
    std::string resolved;
    std::string error;
    ASSERT_TRUE(MapCatalog::ResolveFile(maps.Utf8(), firstMatch.front(), resolved, error)) << error;
    EXPECT_EQ(std::filesystem::u8path(resolved), std::filesystem::canonical(nested / "second.cmo"));
}

TEST(MapCatalogTest, ListFilterFoldsUtf8Case) {
    TemporaryMapDirectory maps;
    std::ofstream(maps.Path() / std::filesystem::u8path("\xc3\x84pfel.nmo"), std::ios::binary).put('\0');

    MapCatalog catalog;
    ASSERT_TRUE(catalog.Refresh(maps.Utf8(), 1, nullptr));
    EXPECT_EQ(catalog.ListFiles("\xc3\xa4PFEL", 10),
              (std::vector<std::string>{"\xc3\x84pfel.nmo"}));
}

} // namespace
