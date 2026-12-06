#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "CKAll.h"
#include "CKPathManager.h"

#include "Engine/Text.h"
#include "Loader/ModDataPathRegistry.h"
#include "PathUtils.h"

namespace {

namespace fs = std::filesystem;

std::string PathToUtf8(const fs::path &path) {
    const auto u8 = path.u8string();
    return std::string(reinterpret_cast<const char *>(u8.data()), u8.size());
}

std::string TrailingSlash(std::string path) {
    if (!path.empty() && path.back() != '/' && path.back() != '\\') {
#ifdef _WIN32
        path += '\\';
#else
        path += '/';
#endif
    }
    return path;
}

std::vector<std::string> ListCategoryPaths(CKPathManager *pm, int category) {
    std::vector<std::string> out;
    const int count = pm->GetPathCount(category);
    for (int i = 0; i < count; ++i) {
        XString name;
        if (pm->GetPathName(category, i, name) == CK_OK)
            out.emplace_back(name.CStr());
    }
    return out;
}

int FindPath(CKPathManager *pm, int category, const std::string &path) {
    const std::string key = utils::NormalizePathUtf8(path);
    const auto paths = ListCategoryPaths(pm, category);
    for (std::size_t index = 0; index < paths.size(); ++index) {
        if (utils::NormalizePathUtf8(BML::CKText::DecodeEnginePath(paths[index])) == key)
            return static_cast<int>(index);
    }
    return -1;
}

bool RejectNonAsciiAcp(std::string_view utf8Path, unsigned, std::string &encoded) {
    for (char ch : utf8Path) {
        if (static_cast<unsigned char>(ch) >= 0x80u)
            return false;
    }
    encoded.assign(utf8Path);
    return true;
}

bool AlwaysExists(std::string_view) {
    return true;
}

std::string NoShortPath(std::string_view) {
    return {};
}

class ModDataPathTest : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_EQ(CKStartUp(), CK_OK);
        ASSERT_EQ(CKCreateContext(&m_Context, nullptr, 0,
                                  CK_CONFIG_DISABLEDINPUT | CK_CONFIG_DISABLEDSOUND),
                  CK_OK);
        ASSERT_NE(m_Context, nullptr);
        m_PathManager = m_Context->GetPathManager();
        ASSERT_NE(m_PathManager, nullptr);

        std::error_code ec;
        const fs::path tempRoot = fs::weakly_canonical(fs::temp_directory_path(), ec);
        ASSERT_FALSE(ec) << ec.message();
        m_Root = tempRoot / "bml-mod-data-path-test";
        fs::remove_all(m_Root, ec);
        ASSERT_TRUE(fs::create_directories(m_Root, ec)) << ec.message();
    }

    void TearDown() override {
        if (m_Context) {
            CKCloseContext(m_Context);
            m_Context = nullptr;
            m_PathManager = nullptr;
        }
        CKShutdown();
        std::error_code ec;
        fs::remove_all(m_Root, ec);
    }

    fs::path MakeModTree(const fs::path &relRoot) {
        const fs::path dir = m_Root / relRoot;
        EXPECT_TRUE(fs::create_directories(dir / "Textures"));
        EXPECT_TRUE(fs::create_directories(dir / "Sounds"));
        return dir;
    }

    const ModRecord *FakeMod(uintptr_t id) const {
        return reinterpret_cast<const ModRecord *>(id);
    }

    CKContext *m_Context = nullptr;
    CKPathManager *m_PathManager = nullptr;
    fs::path m_Root;
};

TEST_F(ModDataPathTest, SharedOwnersRefcountAndPresetEnginePathsArePreserved) {
    const fs::path presetDir = MakeModTree("preset");
    const fs::path sharedDir = MakeModTree("shared");

    // Use the engine's spelling with a different terminal separator on Windows.
    auto presetPath = [](const fs::path &path) {
        return BML::CKText::EncodeEnginePath(PathToUtf8(path)).EncodedPath + '/';
    };
    const std::string presetData = presetPath(presetDir);
    const std::string presetTex = presetPath(presetDir / "Textures");
    {
        XString pData(presetData.c_str());
        XString pTex(presetTex.c_str());
        ASSERT_GE(m_PathManager->AddPath(DATA_PATH_IDX, pData), 0);
        ASSERT_GE(m_PathManager->AddPath(BITMAP_PATH_IDX, pTex), 0);
    }

    BML::ModDataPathRegistry registry;
    const ModRecord *modA = FakeMod(0x100);
    const ModRecord *modB = FakeMod(0x200);

    const auto presetDataPaths = ListCategoryPaths(m_PathManager, DATA_PATH_IDX);
    const auto presetTexturePaths = ListCategoryPaths(m_PathManager, BITMAP_PATH_IDX);
    registry.Set(m_PathManager, modA, PathToUtf8(presetDir));
    EXPECT_EQ(presetDataPaths, ListCategoryPaths(m_PathManager, DATA_PATH_IDX));
    EXPECT_EQ(presetTexturePaths, ListCategoryPaths(m_PathManager, BITMAP_PATH_IDX));
    registry.Remove(m_PathManager, modA);
    EXPECT_EQ(presetDataPaths, ListCategoryPaths(m_PathManager, DATA_PATH_IDX));
    EXPECT_EQ(presetTexturePaths, ListCategoryPaths(m_PathManager, BITMAP_PATH_IDX));

    // Both Mod A and Mod B share sharedDir -> removed only when last owner exits.
    const std::string sharedData = TrailingSlash(PathToUtf8(fs::weakly_canonical(sharedDir)));
    const std::string sharedTex =
        TrailingSlash(PathToUtf8(fs::weakly_canonical(sharedDir / "Textures")));

    registry.Set(m_PathManager, modA, PathToUtf8(sharedDir));
    registry.Set(m_PathManager, modB, PathToUtf8(sharedDir));
    EXPECT_GE(FindPath(m_PathManager, DATA_PATH_IDX, sharedData), 0);
    EXPECT_GE(FindPath(m_PathManager, BITMAP_PATH_IDX, sharedTex), 0);

    registry.Remove(m_PathManager, modA);
    EXPECT_GE(FindPath(m_PathManager, DATA_PATH_IDX, sharedData), 0);
    EXPECT_GE(FindPath(m_PathManager, BITMAP_PATH_IDX, sharedTex), 0);

    registry.Remove(m_PathManager, modB);
    EXPECT_LT(FindPath(m_PathManager, DATA_PATH_IDX, sharedData), 0);
    EXPECT_LT(FindPath(m_PathManager, BITMAP_PATH_IDX, sharedTex), 0);
}

TEST_F(ModDataPathTest, ExclusiveReplacementPreservesSearchPriorityAndRetainsOnFailures) {
    const fs::path firstDir = MakeModTree("mod-v1");
    const fs::path secondDir = MakeModTree("mod-v2");
    const fs::path otherDir = MakeModTree("other-mod");
    const fs::path unicodeDir = MakeModTree(fs::u8path(u8"mod-\u4e2d\u6587"));

    BML::ModDataPathRegistry registry;
    const ModRecord *modA = FakeMod(0x300);
    const ModRecord *modOther = FakeMod(0x400);

    std::vector<std::string> errors;
    auto recordError = [&](const std::string &msg) { errors.push_back(msg); };

    // Register modA at firstDir, then modOther at otherDir so modA has higher priority (lower index).
    registry.Set(m_PathManager, modA, PathToUtf8(firstDir), recordError);
    registry.Set(m_PathManager, modOther, PathToUtf8(otherDir), recordError);
    ASSERT_TRUE(errors.empty());

    const std::string firstData = TrailingSlash(PathToUtf8(fs::weakly_canonical(firstDir)));
    const std::string otherData = TrailingSlash(PathToUtf8(fs::weakly_canonical(otherDir)));
    const int initialFirstIdx = FindPath(m_PathManager, DATA_PATH_IDX, firstData);
    const int initialOtherIdx = FindPath(m_PathManager, DATA_PATH_IDX, otherData);
    ASSERT_GE(initialFirstIdx, 0);
    ASSERT_GT(initialOtherIdx, initialFirstIdx);

    // 1) Encoding failure during replacement must log UTF-8 diagnostic and KEEP firstDir at its slot.
    {
        BML::CKText::EnginePathTestHooks hooks{};
        hooks.SimulateRetailWin32 = true;
        hooks.TryEncodeAcp = &RejectNonAsciiAcp;
        hooks.PathExists = &AlwaysExists;
        hooks.ResolveShortPathUtf8 = &NoShortPath;
        BML::CKText::ScopedEnginePathTestHooks guard(hooks);

        registry.Set(m_PathManager, modA, PathToUtf8(unicodeDir), recordError);
    }
    EXPECT_FALSE(errors.empty());
    EXPECT_NE(errors.front().find("\xE4\xB8\xAD\xE6\x96\x87"), std::string::npos)
        << errors.front();
    EXPECT_EQ(FindPath(m_PathManager, DATA_PATH_IDX, firstData), initialFirstIdx);
    EXPECT_EQ(FindPath(m_PathManager, DATA_PATH_IDX, otherData), initialOtherIdx);
    errors.clear();

    // 2) RenamePath failure must log diagnostic and KEEP firstDir at its original priority
    //    instead of demoting secondDir to the end via AddPath.
    {
        BML::ModDataPathTestHooks hooks{};
        hooks.FailRenamePath = true;
        BML::ScopedModDataPathTestHooks guard(hooks);

        registry.Set(m_PathManager, modA, PathToUtf8(secondDir), recordError);
    }
    EXPECT_FALSE(errors.empty());
    EXPECT_EQ(FindPath(m_PathManager, DATA_PATH_IDX, firstData), initialFirstIdx);
    const std::string secondData = TrailingSlash(PathToUtf8(fs::weakly_canonical(secondDir)));
    EXPECT_LT(FindPath(m_PathManager, DATA_PATH_IDX, secondData), 0);
    errors.clear();

    // 3) Successful exclusive replacement renames in-place, preserving priority ahead of otherDir.
    registry.Set(m_PathManager, modA, PathToUtf8(secondDir), recordError);
    EXPECT_TRUE(errors.empty());
    EXPECT_LT(FindPath(m_PathManager, DATA_PATH_IDX, firstData), 0);
    EXPECT_EQ(FindPath(m_PathManager, DATA_PATH_IDX, secondData), initialFirstIdx);
    EXPECT_EQ(FindPath(m_PathManager, DATA_PATH_IDX, otherData), initialOtherIdx);

    // 4) Cleanup removes both mods cleanly.
    registry.Remove(m_PathManager, modA);
    registry.Remove(m_PathManager, modOther);
    EXPECT_LT(FindPath(m_PathManager, DATA_PATH_IDX, secondData), 0);
    EXPECT_LT(FindPath(m_PathManager, DATA_PATH_IDX, otherData), 0);
    (void) ListCategoryPaths(m_PathManager, DATA_PATH_IDX);
}

} // namespace
