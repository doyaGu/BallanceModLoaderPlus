#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <utility>
#include <vector>

#define MINIZ_HEADER_FILE_ONLY
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include <miniz.h>

namespace Trail {
// Win32 .rec: unpacked length, zlib stream containing a 16-byte header,
// 7 floats per pose and two int32s per ball change.
struct Header {
    int32_t hs;
    float sr;
    uint32_t poses, changes;
};
static_assert(sizeof(Header) == 16);

inline bool Validate(const std::vector<unsigned char> &bytes, size_t ballCount, Header &h) {
    if (bytes.size() < sizeof(h))
        return false;
    std::memcpy(&h, bytes.data(), sizeof(h));
    if (!h.poses || !h.changes || !std::isfinite(h.sr) ||
        sizeof(h) + 28ull * h.poses + 8ull * h.changes != bytes.size())
        return false;
    auto p = bytes.data() + sizeof(h);
    for (size_t i = 0; i < 7 * h.poses; ++i, p += 4) {
        float value;
        std::memcpy(&value, p, 4);
        if (!std::isfinite(value))
            return false;
    }
    for (uint32_t i = 0; i < h.changes; ++i, p += 8) {
        uint32_t frame, ball;
        std::memcpy(&frame, p, 4);
        std::memcpy(&ball, p + 4, 4);
        if (frame >= h.poses || ball >= ballCount)
            return false;
    }
    return true;
}

// A short or incompressible recording may expand when wrapped in zlib.
inline bool Compress(const char *data, mz_ulong size, std::vector<unsigned char> &packed) {
    mz_ulong length = mz_compressBound(size);
    packed.resize(length);
    if (mz_compress2(packed.data(), &length, reinterpret_cast<const unsigned char *>(data), size, 9) != MZ_OK)
        return false;
    packed.resize(length);
    return true;
}

inline bool Read(std::istream &file, std::vector<unsigned char> &bytes,
                 std::vector<unsigned char> *original = nullptr) {
    // A one-hour trail at 8 Hz uses about 1 MiB even with a change per frame.
    constexpr unsigned long limit = 64 * 1024 * 1024;
    mz_ulong size = 0;
    static_assert(sizeof(size) == 4);
    if (!file.read(reinterpret_cast<char *>(&size), 4) || size < sizeof(Header) || size > limit)
        return false;
    file.seekg(0, std::ios::end);
    const auto length = file.tellg() - std::streamoff(4);
    if (length <= 0 || length > limit)
        return false;
    file.seekg(4);
    std::vector<unsigned char> packed(sizeof(size) + static_cast<size_t>(length));
    std::memcpy(packed.data(), &size, sizeof(size));
    if (!file.read(reinterpret_cast<char *>(packed.data() + sizeof(size)), length))
        return false;
    bytes.resize(size);
    auto input = static_cast<mz_ulong>(length);
    if (mz_uncompress2(bytes.data(), &size, packed.data() + sizeof(size), &input) != MZ_OK ||
        size != bytes.size() || input != length)
        return false;
    if (original)
        *original = std::move(packed);
    return true;
}

inline bool Matches(std::istream &file, const std::vector<unsigned char> &original) {
    char block[8192];
    for (size_t offset = 0; offset < original.size();) {
        const size_t n = (std::min)(sizeof(block), original.size() - offset);
        if (!file.read(block, n) || std::memcmp(block, original.data() + offset, n))
            return false;
        offset += n;
    }
    return file.peek() == std::istream::traits_type::eof() && file.eof() && !file.bad();
}
} // namespace Trail
