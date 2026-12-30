#include <gtest/gtest.h>
#include <sstream>
#include "../../../mods/SpiritTrail/RecordFile.h"

namespace {
std::vector<unsigned char> TrailBytes() {
    std::vector<unsigned char> data(16 + 28 + 8);
    Trail::Header header{250, 3.5f, 1, 1};
    memcpy(data.data(), &header, 16);
    data[48] = 2;
    return data;
}

TEST(SpiritTrail, OneFrameRoundTripsEvenWhenCompressionExpandsIt) {
    auto data = TrailBytes();
    for (unsigned i = 16; i < 44; ++i)
        data[i] = static_cast<unsigned char>(i * 73);
    std::vector<unsigned char> packed;
    const auto size = static_cast<mz_ulong>(data.size());
    ASSERT_TRUE(Trail::Compress(reinterpret_cast<const char *>(data.data()), size, packed));
    EXPECT_GT(packed.size(), size);
    std::string file(reinterpret_cast<const char *>(&size), sizeof(size));
    file.append(reinterpret_cast<const char *>(packed.data()), packed.size());
    std::istringstream input(file);
    std::vector<unsigned char> restored;
    std::vector<unsigned char> original;
    ASSERT_TRUE(Trail::Read(input, restored, &original));
    EXPECT_EQ(file, std::string(original.begin(), original.end()));
    EXPECT_EQ(data, restored);
    Trail::Header header;
    EXPECT_TRUE(Trail::Validate(restored, 3, header));
}

TEST(SpiritTrail, RequiresExactOriginalBytesBeforeReplacingAnExistingRecording) {
    const std::string bytes(16385, 'a');
    const std::vector<unsigned char> original(bytes.begin(), bytes.end());
    auto matches = [&](const std::string &data) {
        std::istringstream file(data);
        return Trail::Matches(file, original);
    };
    EXPECT_TRUE(matches(bytes));
    EXPECT_FALSE(matches(bytes.substr(0, bytes.size() - 1)));
    EXPECT_FALSE(matches(bytes + "x"));
    for (const size_t offset : {0, 8192, 16384}) {
        auto changed = bytes;
        changed[offset] = 'b';
        EXPECT_FALSE(matches(changed));
    }
}

TEST(SpiritTrail, ChecksLegacyCompressedLengthAndStream) {
    auto data = TrailBytes();
    std::string packed(128, '\0');
    mz_ulong len = 124, size = static_cast<mz_ulong>(data.size());
    memcpy(packed.data(), &size, 4);
    ASSERT_EQ(MZ_OK, mz_compress(reinterpret_cast<unsigned char *>(packed.data() + 4), &len,
                                data.data(), size));
    packed.resize(4 + len);
    std::vector<unsigned char> unpacked;
    auto read = [&](const std::string &text) {
        std::istringstream file(text);
        return Trail::Read(file, unpacked);
    };
    ASSERT_TRUE(read(packed));
    EXPECT_EQ(data, unpacked);
    EXPECT_FALSE(read(packed.substr(0, 3)));
    EXPECT_FALSE(read(packed.substr(0, packed.size() - 1)));
    EXPECT_FALSE(read(packed + "x"));
    packed[0]++;
    EXPECT_FALSE(read(packed));
    packed[3] = 127;
    EXPECT_FALSE(read(packed));
}

TEST(SpiritTrail, RejectsInvalidCountsFramesBallsAndNonFiniteValues) {
    auto data = TrailBytes();
    Trail::Header h;
    ASSERT_TRUE(Trail::Validate(data, 3, h));
    EXPECT_EQ(h.hs, 250);
    EXPECT_FLOAT_EQ(h.sr, 3.5f);
    EXPECT_FALSE(Trail::Validate(data, 2, h));
    for (int offset : {4, 8, 12, 16, 44, 48}) {
        auto invalid = data;
        memset(invalid.data() + offset, 0xff, 4);
        EXPECT_FALSE(Trail::Validate(invalid, 3, h)) << offset;
    }
    data.resize(16);
    memset(data.data(), 0, 16);
    EXPECT_FALSE(Trail::Validate(data, 3, h));
    data.clear();
    EXPECT_FALSE(Trail::Validate(data, 3, h));
}
} // namespace
