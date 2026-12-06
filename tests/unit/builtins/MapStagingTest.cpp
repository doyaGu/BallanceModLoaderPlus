#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "CKAll.h"
#include "CKPathManager.h"

#include "CustomMaps/CustomMapLoad.h"
#include "CustomMaps/MapStaging.h"
#include "Engine/Text.h"
#include "PathUtils.h"

namespace {

namespace fs = std::filesystem;

std::string PathToUtf8(const fs::path &path) {
    const auto u8 = path.u8string();
    return std::string(reinterpret_cast<const char *>(u8.data()), u8.size());
}

void WriteBytes(const fs::path &path, const std::string &content) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    ASSERT_TRUE(out.is_open()) << PathToUtf8(path);
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    ASSERT_TRUE(out.good());
}

std::string ReadBytes(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    EXPECT_TRUE(in.is_open()) << PathToUtf8(path);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string g_SimulatedShortDirUtf8;

bool RejectNonAsciiAcp(std::string_view utf8Path, unsigned, std::string &encoded) {
    for (char ch : utf8Path) {
        if (static_cast<unsigned char>(ch) >= 0x80u)
            return false;
    }
    encoded.assign(utf8Path);
    return true;
}

bool RealPathExists(std::string_view utf8Path) {
    return utils::PathExistsUtf8(std::string(utf8Path));
}

std::string ResolveToSimulatedShortDir(std::string_view utf8Path) {
    if (g_SimulatedShortDirUtf8.empty())
        return {};
    const std::string fileName = utils::GetFileNameUtf8(std::string(utf8Path));
    const std::string shortPath = utils::CombinePathUtf8(g_SimulatedShortDirUtf8, fileName);
    (void) utils::CreateFileTreeUtf8(g_SimulatedShortDirUtf8);
    if (utils::CopyFileUtf8(std::string(utf8Path), shortPath))
        return shortPath;
    return {};
}

std::string ResolveNoShortPath(std::string_view) {
    return {};
}

class MapStagingTest : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_EQ(CKStartUp(), CK_OK);
        ASSERT_EQ(CKCreateContext(&m_Context, nullptr, 0,
                                  CK_CONFIG_DISABLEDINPUT | CK_CONFIG_DISABLEDSOUND),
                  CK_OK);
        ASSERT_NE(m_Context, nullptr);
        m_PathManager = m_Context->GetPathManager();
        ASSERT_NE(m_PathManager, nullptr);

        m_Root = fs::temp_directory_path() / "bml-map-staging-test";
        std::error_code ec;
        fs::remove_all(m_Root, ec);
        ASSERT_TRUE(fs::create_directories(m_Root, ec)) << ec.message();

        m_SourceMap = m_Root / fs::u8path(u8"\u6d4b\u8bd5\u5730\u56fe") /
                      fs::u8path(u8"\u5173\u5361.nmo");
        WriteBytes(m_SourceMap, "NMO_TEST_PAYLOAD_1234");
    }

    void TearDown() override {
        g_SimulatedShortDirUtf8.clear();
        if (!m_PreviousDirectory.empty()) {
            std::error_code error;
            fs::current_path(m_PreviousDirectory, error);
            EXPECT_FALSE(error) << error.message();
        }
        if (m_Context) {
            CKCloseContext(m_Context);
            m_Context = nullptr;
            m_PathManager = nullptr;
        }
        CKShutdown();
        std::error_code ec;
        fs::remove_all(m_Root, ec);
    }

    void RegisterDataSearchPath(const fs::path &dir) {
#if !BML_RUNTIME_SDL
        // Retail CK2 resolves paths containing directories against the Player's
        // working directory. Model a Player launched from its Bin directory.
        m_PreviousDirectory = fs::current_path();
        fs::current_path(dir);
#endif
        const auto native = BML::CKText::EncodeEnginePath(PathToUtf8(dir) + "/");
        ASSERT_TRUE(native.Ok) << native.Diagnostic;
        XString ckPath(native.EncodedPath.c_str());
        ASSERT_GE(m_PathManager->AddPath(DATA_PATH_IDX, ckPath), 0);
    }

    CKContext *m_Context = nullptr;
    CKPathManager *m_PathManager = nullptr;
    fs::path m_Root;
    fs::path m_SourceMap;
    fs::path m_PreviousDirectory;
};

TEST_F(MapStagingTest, PrefersRelativeStagingForNonAsciiSourceMap) {
    const fs::path stagingBase = m_Root / "game-bin";
    const fs::path tempDir = m_Root / "temp";
    ASSERT_TRUE(fs::create_directories(stagingBase));
    ASSERT_TRUE(fs::create_directories(tempDir));
    RegisterDataSearchPath(stagingBase);

    CustomMap::MapStaging staging;
    staging.InitializeWithStagingBaseForTest(PathToUtf8(stagingBase), PathToUtf8(tempDir));

    CustomMap::StagedMap staged;
    std::string error;
    ASSERT_TRUE(staging.Prepare(PathToUtf8(m_SourceMap), 1, m_PathManager, staged, error)) << error;
    EXPECT_TRUE(error.empty());
    EXPECT_EQ(staged.Attempt, 1u);
    EXPECT_NE(staged.LoadPath.find("BMLPlus.Staging"), std::string::npos);

    for (char ch : staged.LoadPath)
        EXPECT_LT(static_cast<unsigned char>(ch), 0x80u);

    const fs::path stagedFile = stagingBase / std::filesystem::u8path(staged.LoadPath);
    ASSERT_TRUE(fs::exists(stagedFile));
    EXPECT_EQ(ReadBytes(stagedFile), "NMO_TEST_PAYLOAD_1234");
    EXPECT_FALSE(fs::exists(tempDir / "Maps"));

    EXPECT_TRUE(staging.Complete(1, CustomMap::StagedMapCompletion::Loaded));
    staging.Shutdown();
    EXPECT_FALSE(fs::exists(stagedFile));
    EXPECT_FALSE(fs::exists(stagingBase / "BMLPlus.Staging"));
}

TEST_F(MapStagingTest, FallsBackToTempMapsWithNativePathEncoding) {
    const fs::path unsearchableBase = m_Root / "unregistered-bin";
    const fs::path tempDir = m_Root / fs::u8path(u8"\u4e34\u65f6\u76ee\u5f55");
    ASSERT_TRUE(fs::create_directories(unsearchableBase));
    ASSERT_TRUE(fs::create_directories(tempDir));

    CustomMap::MapStaging staging;
    staging.InitializeWithStagingBaseForTest(PathToUtf8(unsearchableBase), PathToUtf8(tempDir));

    CustomMap::StagedMap staged;
    std::string error;
    ASSERT_TRUE(staging.Prepare(PathToUtf8(m_SourceMap), 2, m_PathManager, staged, error)) << error;
    EXPECT_TRUE(error.empty());
    EXPECT_NE(staged.LoadPath.find("Maps"), std::string::npos);

    const fs::path fallbackFile = std::filesystem::u8path(
        BML::CKText::DecodeEnginePath(staged.LoadPath));
    ASSERT_TRUE(fs::exists(fallbackFile));
    EXPECT_EQ(ReadBytes(fallbackFile), "NMO_TEST_PAYLOAD_1234");
    const fs::path ownedFile = tempDir / "Maps" / fallbackFile.filename();
    ASSERT_TRUE(fs::exists(ownedFile));
    EXPECT_TRUE(fs::equivalent(ownedFile, fallbackFile));

    EXPECT_TRUE(staging.Complete(2, CustomMap::StagedMapCompletion::Loaded));
    staging.Shutdown();
    EXPECT_FALSE(fs::exists(fallbackFile));
    EXPECT_FALSE(fs::exists(tempDir / "Maps"));
}

TEST_F(MapStagingTest, SimulatedRetailWin32UsesShortPathAndReportsDualFailureDiagnostics) {
    const fs::path tempDir = m_Root / fs::u8path(u8"\u4e34\u65f6\u76ee\u5f55");
    const fs::path shortDir = m_Root / "SHORT83";
    ASSERT_TRUE(fs::create_directories(tempDir));
    ASSERT_TRUE(fs::create_directories(shortDir));
    g_SimulatedShortDirUtf8 = PathToUtf8(shortDir);

    // 1) Relative staging unconfigured -> fallback non-ASCII temp dir -> 8.3 short path succeeds
    {
        BML::CKText::EnginePathTestHooks hooks{};
        hooks.SimulateRetailWin32 = true;
        hooks.TryEncodeAcp = &RejectNonAsciiAcp;
        hooks.PathExists = &RealPathExists;
        hooks.ResolveShortPathUtf8 = &ResolveToSimulatedShortDir;
        BML::CKText::ScopedEnginePathTestHooks guard(hooks);

        CustomMap::MapStaging staging;
        staging.InitializeWithStagingBaseForTest({}, PathToUtf8(tempDir));

        CustomMap::StagedMap staged;
        std::string error;
        ASSERT_TRUE(staging.Prepare(PathToUtf8(m_SourceMap), 3, m_PathManager, staged, error))
            << error;
        EXPECT_NE(staged.LoadPath.find("SHORT83"), std::string::npos);
        staging.Shutdown();
    }

    // 2) Relative staging fails AND 8.3 short path is unavailable -> error preserves original UTF-8
    //    sourcePath and names both failure boundaries, leaving no stray staged files behind.
    {
        BML::CKText::EnginePathTestHooks hooks{};
        hooks.SimulateRetailWin32 = true;
        hooks.TryEncodeAcp = &RejectNonAsciiAcp;
        hooks.PathExists = &RealPathExists;
        hooks.ResolveShortPathUtf8 = &ResolveNoShortPath;
        BML::CKText::ScopedEnginePathTestHooks guard(hooks);

        CustomMap::MapStaging staging;
        staging.InitializeWithStagingBaseForTest({}, PathToUtf8(tempDir));

        CustomMap::StagedMap staged;
        std::string error;
        const std::string sourceUtf8 = PathToUtf8(m_SourceMap);
        EXPECT_FALSE(staging.Prepare(sourceUtf8, 4, m_PathManager, staged, error));
        EXPECT_TRUE(staged.LoadPath.empty());
        EXPECT_NE(error.find(sourceUtf8), std::string::npos) << error;
        EXPECT_NE(error.find("relative staging"), std::string::npos) << error;
        EXPECT_NE(error.find("8.3 short path"), std::string::npos) << error;

        if (fs::exists(tempDir / "Maps")) {
            EXPECT_TRUE(fs::is_empty(tempDir / "Maps"));
        }
        staging.Shutdown();
    }
}

TEST_F(MapStagingTest, ShutdownRemovesOnlyManagedFilesAndLeavesUnrelatedFilesUntouched) {
    const fs::path stagingBase = m_Root / "game-bin-managed";
    ASSERT_TRUE(fs::create_directories(stagingBase));
    RegisterDataSearchPath(stagingBase);

    CustomMap::MapStaging staging;
    staging.InitializeWithStagingBaseForTest(PathToUtf8(stagingBase), {});

    const fs::path rootUnmanaged = std::filesystem::u8path(staging.RootDirectory()) / "unrelated.txt";
    const fs::path sessionUnmanaged = std::filesystem::u8path(staging.SessionDirectory()) / "keep-me.nmo";
    WriteBytes(rootUnmanaged, "do not delete root");
    WriteBytes(sessionUnmanaged, "do not delete session");

    CustomMap::StagedMap first;
    std::string error;
    ASSERT_TRUE(staging.Prepare(PathToUtf8(m_SourceMap), 10, m_PathManager, first, error)) << error;
    const fs::path firstFile = stagingBase / std::filesystem::u8path(first.LoadPath);
    ASSERT_TRUE(fs::exists(firstFile));
    ASSERT_TRUE(staging.Complete(10, CustomMap::StagedMapCompletion::Retained));

    CustomMap::StagedMap second;
    ASSERT_TRUE(staging.Prepare(PathToUtf8(m_SourceMap), 11, m_PathManager, second, error))
        << error;
    const fs::path secondFile = stagingBase / std::filesystem::u8path(second.LoadPath);
    ASSERT_TRUE(fs::exists(secondFile));

    staging.Shutdown();

    EXPECT_FALSE(fs::exists(firstFile));
    EXPECT_FALSE(fs::exists(secondFile));
    EXPECT_TRUE(fs::exists(rootUnmanaged));
    EXPECT_EQ(ReadBytes(rootUnmanaged), "do not delete root");
    EXPECT_TRUE(fs::exists(sessionUnmanaged));
    EXPECT_EQ(ReadBytes(sessionUnmanaged), "do not delete session");
}

TEST_F(MapStagingTest, LeavesPreexistingFallbackDirectoryAndFileIntact) {
    const auto temp = m_Root / "fallback";
    const auto maps = temp / "Maps";
    WriteBytes(maps, "ordinary file");
    CustomMap::MapStaging staging;
    staging.InitializeWithStagingBaseForTest({}, PathToUtf8(temp));
    staging.Shutdown();
    ASSERT_EQ(ReadBytes(maps), "ordinary file");

    ASSERT_TRUE(fs::remove(maps));
    ASSERT_TRUE(fs::create_directory(maps));
    const auto source = PathToUtf8(m_SourceMap);
    const auto name = CustomMapLoad::MakeTempFileNameUtf8(utils::ResolvePathUtf8(source), ".nmo", 1);
    const auto existing = maps / std::filesystem::u8path(name);
    WriteBytes(existing, "previous file");
    staging.InitializeWithStagingBaseForTest({}, PathToUtf8(temp));

    CustomMap::StagedMap staged;
    std::string error;
    EXPECT_FALSE(staging.Prepare(source, 1, m_PathManager, staged, error));
    EXPECT_EQ(ReadBytes(existing), "previous file");
    ASSERT_TRUE(fs::remove(existing));
    staging.Shutdown();
    EXPECT_TRUE(fs::is_directory(maps));
}

} // namespace

TEST_F(MapStagingTest, ObjectLoadOnlyAcceptsOneMatchingClaimAndCompletion) {
    using State = CustomMapLoad::ObjectLoadProgress::State;
    CustomMapLoad::ObjectLoadProgress progress(42, "staged/map.nmo");

    EXPECT_FALSE(progress.Claim("some-other-map.nmo"));
    progress.Complete(42, true);
    EXPECT_EQ(State::Waiting, progress.GetState());
    EXPECT_TRUE(progress.Claim("staged/map.nmo"));
    EXPECT_FALSE(progress.Claim("staged/map.nmo"));
    progress.Complete(41, false);
    EXPECT_EQ(State::Claimed, progress.GetState());
    progress.Complete(42, true);
    progress.Complete(42, false);
    EXPECT_EQ(State::Loaded, progress.GetState());
}
