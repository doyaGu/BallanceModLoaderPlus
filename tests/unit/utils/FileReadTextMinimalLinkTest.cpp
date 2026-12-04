#include <gtest/gtest.h>

#include <BML/File.hpp>

#include <cstring>
#include <string>

namespace {

int g_ReadCalls = 0;
int g_FreeCalls = 0;
std::string g_LastPath;
bool g_FailRead = false;
std::string g_NextContent;

} // namespace

extern "C" {

BML_EXPORT char *BML_CDECL BML_ReadTextFileUtf8(const char *path) {
    ++g_ReadCalls;
    g_LastPath = path ? path : "";
    if (g_FailRead)
        return nullptr;
    char *copy = new char[g_NextContent.size() + 1u];
    std::memcpy(copy, g_NextContent.c_str(), g_NextContent.size() + 1u);
    return copy;
}

BML_EXPORT void BML_CDECL BML_FreeString(char *str) {
    if (!str)
        return;
    ++g_FreeCalls;
    delete[] str;
}

} // extern "C"

TEST(FileReadTextMinimalLinkTest, LinksAgainstOnlyReadTextAndFreeString) {
    g_ReadCalls = 0;
    g_FreeCalls = 0;
    g_LastPath.clear();
    g_FailRead = false;
    g_NextContent = "hello \xE4\xB8\x96\xE7\x95\x8C";

    const auto ok = BML::File::ReadText("mods/\xE6\xB5\x8B\xE8\xAF\x95.txt");
    ASSERT_TRUE(ok);
    EXPECT_EQ(ok.ValueOr(""), g_NextContent);
    EXPECT_EQ(g_LastPath, "mods/\xE6\xB5\x8B\xE8\xAF\x95.txt");
    EXPECT_EQ(g_ReadCalls, 1);
    EXPECT_EQ(g_FreeCalls, 1);

    g_FailRead = true;
    const auto fail = BML::File::ReadText("mods/missing.txt");
    EXPECT_FALSE(fail);
    EXPECT_EQ(fail.Code(), BML_ERROR_FAIL);
    EXPECT_EQ(g_ReadCalls, 2);
    EXPECT_EQ(g_FreeCalls, 1);

    const auto emptyPath = BML::File::ReadText("");
    EXPECT_FALSE(emptyPath);
    EXPECT_EQ(emptyPath.Code(), BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(g_ReadCalls, 2);
}
