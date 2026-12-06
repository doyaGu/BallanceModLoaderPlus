#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "Loader/ModContext.h"
#include "PathUtils.h"
#include "StringUtils.h"
#include "UI/AnsiPalette.h"
#include "UI/AnsiText.h"
#include "UI/PaletteCommand.h"

namespace {

std::vector<std::string> g_CapturedMessages;
std::wstring g_TestLoaderDir;

std::string PathToUtf8(const std::filesystem::path &path) {
    const auto u8 = path.u8string();
    return std::string(reinterpret_cast<const char *>(u8.data()), u8.size());
}

} // namespace

void ModContext::SendIngameMessage(const char *msg) {
    g_CapturedMessages.emplace_back(msg ? msg : "");
}

namespace {

class PaletteCommandTest : public ::testing::Test {
protected:
    void SetUp() override {
        g_CapturedMessages.clear();
        m_Root = std::filesystem::temp_directory_path() /
                 std::filesystem::u8path(u8"bml-palette-cmd-\u4e2d\u6587-\u30c6\u30b9\u30c8");
        std::error_code ec;
        std::filesystem::remove_all(m_Root, ec);
        ASSERT_TRUE(std::filesystem::create_directories(m_Root, ec)) << ec.message();

        m_LoaderDirUtf8 = PathToUtf8(m_Root);
        g_TestLoaderDir = utils::Utf8ToUtf16(m_LoaderDirUtf8);
        AnsiPalette::SetLoaderDirProvider([]() -> std::wstring { return g_TestLoaderDir; });
    }

    void TearDown() override {
        AnsiPalette::SetLoaderDirProvider(nullptr);
        g_TestLoaderDir.clear();
        g_CapturedMessages.clear();
        std::error_code ec;
        std::filesystem::remove_all(m_Root, ec);
    }

    ModContext *FakeContext() const {
        return reinterpret_cast<ModContext *>(static_cast<uintptr_t>(0x10));
    }

    std::filesystem::path m_Root;
    std::string m_LoaderDirUtf8;
};

TEST_F(PaletteCommandTest, SampleReloadAndListEmitUtf8PathsWithoutCrash) {
    PaletteCommand cmd;
    ModContext *ctx = FakeContext();

    // Missing config: reload reports default fallback
    cmd.Execute(ctx, {"palette", "reload"});
    ASSERT_EQ(g_CapturedMessages.size(), 1u);
    EXPECT_NE(g_CapturedMessages[0].find("no config found"), std::string::npos);

    // List with no themes prints UTF-8 Themes directory
    g_CapturedMessages.clear();
    cmd.Execute(ctx, {"palette", "list"});
    ASSERT_EQ(g_CapturedMessages.size(), 1u);
    EXPECT_NE(g_CapturedMessages[0].find("no themes found in "), std::string::npos);
    EXPECT_NE(g_CapturedMessages[0].find("\xE4\xB8\xAD\xE6\x96\x87"), std::string::npos);

    // Sample creates palette.ini and prints its UTF-8 path
    g_CapturedMessages.clear();
    cmd.Execute(ctx, {"palette", "sample"});
    ASSERT_EQ(g_CapturedMessages.size(), 1u);
    EXPECT_NE(g_CapturedMessages[0].find("sample created: "), std::string::npos);
    EXPECT_NE(g_CapturedMessages[0].find("\xE4\xB8\xAD\xE6\x96\x87"), std::string::npos);
    EXPECT_TRUE(std::filesystem::exists(m_Root / "palette.ini"));

    // Second sample call reports sample exists (does not overwrite)
    g_CapturedMessages.clear();
    cmd.Execute(ctx, {"palette", "sample"});
    ASSERT_EQ(g_CapturedMessages.size(), 1u);
    EXPECT_NE(g_CapturedMessages[0].find("sample exists: "), std::string::npos);
    EXPECT_NE(g_CapturedMessages[0].find("\xE4\xB8\xAD\xE6\x96\x87"), std::string::npos);

    // Reload now succeeds and prints the UTF-8 palette.ini path
    g_CapturedMessages.clear();
    cmd.Execute(ctx, {"palette", "reload"});
    ASSERT_EQ(g_CapturedMessages.size(), 1u);
    EXPECT_NE(g_CapturedMessages[0].find("reloaded from "), std::string::npos);
    EXPECT_NE(g_CapturedMessages[0].find("\xE4\xB8\xAD\xE6\x96\x87"), std::string::npos);

    // List now sees the bundled sample theme(s)
    g_CapturedMessages.clear();
    cmd.Execute(ctx, {"palette", "list"});
    ASSERT_EQ(g_CapturedMessages.size(), 1u);
    EXPECT_NE(g_CapturedMessages[0].find("[palette] themes"), std::string::npos);
    EXPECT_NE(g_CapturedMessages[0].find("nord"), std::string::npos);
}

} // namespace
