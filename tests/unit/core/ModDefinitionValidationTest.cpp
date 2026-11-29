#include "Loader/ModDefinitionValidation.h"

#include <iterator>
#include <limits>
#include <string_view>

#include <gtest/gtest.h>

namespace {

void ExpectVersion(const char *text, int major, int minor, int patch) {
    BMLVersion version(-1, -1, -1);
    ASSERT_TRUE(BML::ParseLoaderVersion(text, version));
    EXPECT_EQ(version.major, major);
    EXPECT_EQ(version.minor, minor);
    EXPECT_EQ(version.patch, patch);
}

void ExpectInvalidVersion(const char *text) {
    BMLVersion version(7, 8, 9);
    EXPECT_FALSE(BML::ParseLoaderVersion(text, version));
    EXPECT_TRUE(version == BMLVersion(7, 8, 9));
}

TEST(ModDefinitionValidationTest, AcceptsCanonicalVersions) {
    ExpectVersion("0.0.0", 0, 0, 0);
    ExpectVersion("1.2.3", 1, 2, 3);
    ExpectVersion("2147483647.2147483647.2147483647", (std::numeric_limits<int>::max)(),
                  (std::numeric_limits<int>::max)(), (std::numeric_limits<int>::max)());
}

TEST(ModDefinitionValidationTest, RejectsNonCanonicalVersions) {
    for (const char *text :
         {"", "1", "1.2", ".1.2", "1..2", "1.2.", "1.2.3.4", "v1.2.3", " 1.2.3", "1.2.3 ", "+1.2.3",
          "-1.2.3", "01.2.3", "1.02.3", "1.2.03", "1.2.3-rc.1", "1.2.3+build"}) {
        ExpectInvalidVersion(text);
    }
}

TEST(ModDefinitionValidationTest, RejectsOverflowWithoutChangingTheOutput) {
    ExpectInvalidVersion("2147483648.0.0");
    ExpectInvalidVersion("0.2147483648.0");
    ExpectInvalidVersion("0.0.2147483648");
    ExpectInvalidVersion("999999999999999999999999999999.0.0");
}

TEST(ModDefinitionValidationTest, AcceptsCanonicalSemanticVersions) {
    for (std::string_view text : {
            "0.0.0", "2.0.0-beta.1", "2.0.0-beta.1+sha.001", "2.0.0+build.012",
            "1.0.0-0.3.7", "1.0.0-x-y-z.--+012.0-A", "1.0.0-00alpha.01-",
            "2147483648.18446744073709551616.9999999999999999999999999999999999999999"}) {
        EXPECT_TRUE(BML::ModVersion::Parse(text)) << text;
    }
}

TEST(ModDefinitionValidationTest, RejectsMalformedSemanticVersions) {
    for (std::string_view text : {
            "", "1.2", "1.2.3.4", "1.2.3.", "1..3", "1.2.03", " v2.0.0", "2.0.0 ",
            "2.0.0-", "2.0.0+", "2.0.0-beta.01", "2.0.0-beta.",
            "2.0.0-.beta", "2.0.0-beta..1", "2.0.0+rc+build", "2.0.0+build.",
            "2.0.0+.build", "2.0.0+build..1", "2.0.0+sha_1", "2.0.0-beta/1",
            "02.0.0-beta.1", "2.0.0-\xC3\xA9"}) {
        EXPECT_FALSE(BML::ModVersion::Parse(text)) << text;
    }
    EXPECT_FALSE(BML::ModVersion::Parse(std::string_view("2.0.0\0-beta", 11)));
}

TEST(ModDefinitionValidationTest, OrdersSemanticVersionsWithoutIntegerLimits) {
    const std::string_view versions[] = {
        "1.0.0-rc.1", "2.0.0-alpha", "2.0.0-alpha.1", "2.0.0-alpha.beta",
        "2.0.0-beta", "2.0.0-beta.2", "2.0.0-beta.11", "2.0.0-rc.1", "2.0.0",
        "2.9.0", "2.10.0", "9.0.0", "10.0.0-999999999999999999999999999999999999",
        "10.0.0-1000000000000000000000000000000000000", "10.0.0-A",
        "10.0.0-a", "10.0.0", "2147483647.0.0", "2147483648.0.0",
        "2147483648.0.999999999999999999999999999999999999",
        "2147483648.0.1000000000000000000000000000000000000",
    };
    for (std::size_t i = 1; i < std::size(versions); ++i) {
        const auto earlier = BML::ModVersion::Parse(versions[i - 1]);
        const auto later = BML::ModVersion::Parse(versions[i]);
        ASSERT_TRUE(earlier) << versions[i - 1];
        ASSERT_TRUE(later) << versions[i];
        EXPECT_TRUE(earlier->ComparePrecedence(*later) < 0) << versions[i];
        EXPECT_TRUE(later->ComparePrecedence(*earlier) > 0) << versions[i];
    }
}

TEST(ModDefinitionValidationTest, AppliesDependencyFloorsUsingSemanticPrecedence) {
    const auto beta = BML::ModVersion::Parse("2.0.0-beta.1+build.001");
    ASSERT_TRUE(beta);
    EXPECT_TRUE(BML::MeetsModVersion(*beta, "2.0.0-beta.1+different"));
    EXPECT_TRUE(BML::MeetsModVersion(*beta, "2.0.0-beta"));
    EXPECT_FALSE(BML::MeetsModVersion(*beta, "2.0.0"));
    EXPECT_FALSE(BML::MeetsModVersion(*beta, "2.0.0-beta.01"));
    const auto first = BML::ModVersion::Parse("0.0.0-alpha");
    ASSERT_TRUE(first);
    EXPECT_TRUE(BML::MeetsModVersion(*first, ""));
    EXPECT_FALSE(BML::MeetsModVersion(*first, "0.0.0"));
}

} // namespace
