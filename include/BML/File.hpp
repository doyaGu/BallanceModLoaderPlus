#ifndef BML_FILE_HPP
#define BML_FILE_HPP

#include "BML/BML.h"
#include "BML/Detail/Api.hpp"
#include "BML/Result.hpp"

#include <cstdint>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace BML::Detail {

inline std::string TakeOwnedUtf8String(char *raw) {
    if (!raw)
        return {};
    struct Guard {
        char *Ptr;
        ~Guard() { BML_FreeString(Ptr); }
    } guard{raw};
    return std::string(raw);
}

inline std::vector<std::string> TakeOwnedUtf8StringArray(char **items, size_t count) {
    if (!items)
        return {};
    struct Guard {
        char **Items;
        size_t Count;
        ~Guard() { BML_FreeStringArray(Items, Count); }
    } guard{items, count};
    std::vector<std::string> out;
    out.reserve(count);
    for (size_t i = 0; i < count; ++i)
        out.emplace_back(items[i] ? items[i] : "");
    return out;
}

inline bool RunUtf8Predicate(std::string_view text, int(BML_CDECL *fn)(const char *)) noexcept {
    try {
        if (!fn || !IsText(text) || text.empty())
            return false;
        const std::string owned(text);
        return fn(owned.c_str()) != 0;
    } catch (...) {
        return false;
    }
}

inline std::string RunUtf8Transform(std::string_view text, char *(BML_CDECL *fn)(const char *)) {
    if (!fn || !IsText(text))
        return {};
    const std::string owned(text);
    return TakeOwnedUtf8String(fn(owned.c_str()));
}

inline Result<void> RunUtf8Action(std::string_view path, int(BML_CDECL *fn)(const char *)) noexcept {
    try {
        if (!fn || !IsText(path) || path.empty())
            return ToResult(BML_ERROR_INVALID_PARAMETER);
        const std::string owned(path);
        return ToResult(fn(owned.c_str()) != 0 ? BML_OK : BML_ERROR_FAIL);
    } catch (const std::bad_alloc &) {
        return ToResult(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return ToResult(BML_ERROR_FAIL);
    }
}

inline Result<void> RunUtf8PairAction(std::string_view source, std::string_view destination,
                                     int(BML_CDECL *fn)(const char *, const char *)) noexcept {
    try {
        if (!fn || !IsText(source) || source.empty() || !IsText(destination) || destination.empty())
            return ToResult(BML_ERROR_INVALID_PARAMETER);
        const std::string src(source);
        const std::string dst(destination);
        return ToResult(fn(src.c_str(), dst.c_str()) != 0 ? BML_OK : BML_ERROR_FAIL);
    } catch (const std::bad_alloc &) {
        return ToResult(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return ToResult(BML_ERROR_FAIL);
    }
}

inline Result<std::vector<std::string>> RunUtf8List(
    std::string_view dir, std::string_view pattern,
    int(BML_CDECL *fn)(const char *, const char *, char ***, size_t *)) {
    try {
        if (!fn || !IsText(dir) || dir.empty() || !IsText(pattern))
            return Result<std::vector<std::string>>::Failure(BML_ERROR_INVALID_PARAMETER);
        const std::string dirStr(dir);
        const std::string patternStr(pattern);
        char **items = nullptr;
        size_t count = 0;
        const int code = fn(
            dirStr.c_str(), patternStr.empty() ? nullptr : patternStr.c_str(), &items, &count);
        if (code != BML_OK) {
            if (items)
                BML_FreeStringArray(items, count);
            return Result<std::vector<std::string>>::Failure(code);
        }
        if (!items && count != 0)
            return Result<std::vector<std::string>>::Failure(BML_ERROR_FAIL);
        return Result<std::vector<std::string>>::Success(TakeOwnedUtf8StringArray(items, count));
    } catch (const std::bad_alloc &) {
        return Result<std::vector<std::string>>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<std::vector<std::string>>::Failure(BML_ERROR_FAIL);
    }
}

} // namespace BML::Detail

namespace BML::Path {

[[nodiscard]] inline bool Exists(std::string_view path) noexcept {
    return BML::Detail::RunUtf8Predicate(path, &BML_PathExistsUtf8);
}

[[nodiscard]] inline bool IsFile(std::string_view path) noexcept {
    return BML::Detail::RunUtf8Predicate(path, &BML_FileExistsUtf8);
}

[[nodiscard]] inline bool IsDirectory(std::string_view path) noexcept {
    return BML::Detail::RunUtf8Predicate(path, &BML_DirectoryExistsUtf8);
}

[[nodiscard]] inline bool IsValid(std::string_view path) noexcept {
    return BML::Detail::RunUtf8Predicate(path, &BML_IsPathValidUtf8);
}

[[nodiscard]] inline bool IsAbsolute(std::string_view path) noexcept {
    return BML::Detail::RunUtf8Predicate(path, &BML_IsAbsolutePathUtf8);
}

[[nodiscard]] inline bool IsRelative(std::string_view path) noexcept {
    return BML::Detail::RunUtf8Predicate(path, &BML_IsRelativePathUtf8);
}

[[nodiscard]] inline std::string Combine(std::string_view left, std::string_view right) {
    if (!BML::Detail::IsText(left) || !BML::Detail::IsText(right))
        return {};
    const std::string lhs(left);
    const std::string rhs(right);
    return BML::Detail::TakeOwnedUtf8String(BML_CombinePathUtf8(lhs.c_str(), rhs.c_str()));
}

[[nodiscard]] inline std::string Normalize(std::string_view path) {
    return BML::Detail::RunUtf8Transform(path, &BML_NormalizePathUtf8);
}

[[nodiscard]] inline std::string FileName(std::string_view path) {
    return BML::Detail::RunUtf8Transform(path, &BML_GetFileNameUtf8);
}

[[nodiscard]] inline std::string Extension(std::string_view path) {
    return BML::Detail::RunUtf8Transform(path, &BML_GetExtensionUtf8);
}

[[nodiscard]] inline std::string RemoveExtension(std::string_view path) {
    return BML::Detail::RunUtf8Transform(path, &BML_RemoveExtensionUtf8);
}

} // namespace BML::Path

namespace BML::File {

[[nodiscard]] inline bool Exists(std::string_view path) noexcept {
    return BML::Path::Exists(path);
}

[[nodiscard]] inline bool IsFile(std::string_view path) noexcept {
    return BML::Path::IsFile(path);
}

[[nodiscard]] inline bool IsDirectory(std::string_view path) noexcept {
    return BML::Path::IsDirectory(path);
}

[[nodiscard]] inline Result<int64_t> Size(std::string_view path) noexcept {
    try {
        if (!BML::Detail::IsText(path) || path.empty())
            return Result<int64_t>::Failure(BML_ERROR_INVALID_PARAMETER);
        const std::string owned(path);
        const int64_t size = BML_GetFileSizeUtf8(owned.c_str());
        if (size < 0) {
            return Result<int64_t>::Failure(
                BML_FileExistsUtf8(owned.c_str()) ? BML_ERROR_FAIL : BML_ERROR_NOT_FOUND);
        }
        return Result<int64_t>::Success(size);
    } catch (const std::bad_alloc &) {
        return Result<int64_t>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<int64_t>::Failure(BML_ERROR_FAIL);
    }
}

[[nodiscard]] inline Result<std::string> ReadText(std::string_view path) {
    try {
        if (!BML::Detail::IsText(path) || path.empty())
            return Result<std::string>::Failure(BML_ERROR_INVALID_PARAMETER);
        const std::string owned(path);
        char *raw = BML_ReadTextFileUtf8(owned.c_str());
        if (!raw)
            return Result<std::string>::Failure(BML_ERROR_FAIL);
        return Result<std::string>::Success(BML::Detail::TakeOwnedUtf8String(raw));
    } catch (const std::bad_alloc &) {
        return Result<std::string>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<std::string>::Failure(BML_ERROR_FAIL);
    }
}

[[nodiscard]] inline Result<void> WriteText(std::string_view path,
                                            std::string_view content) noexcept {
    try {
        if (!BML::Detail::IsText(path) || path.empty() || !BML::Detail::IsText(content))
            return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
        const std::string pathStr(path);
        const std::string textStr(content);
        return BML::Detail::ToResult(
            BML_WriteTextFileUtf8(pathStr.c_str(), textStr.c_str()) != 0 ? BML_OK : BML_ERROR_FAIL);
    } catch (const std::bad_alloc &) {
        return BML::Detail::ToResult(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return BML::Detail::ToResult(BML_ERROR_FAIL);
    }
}

[[nodiscard]] inline Result<std::vector<uint8_t>> ReadBytes(std::string_view path) {
    try {
        if (!BML::Detail::IsText(path) || path.empty())
            return Result<std::vector<uint8_t>>::Failure(BML_ERROR_INVALID_PARAMETER);
        const std::string owned(path);
        uint8_t *raw = nullptr;
        size_t size = 0;
        if (!BML_ReadBinaryFileUtf8(owned.c_str(), &raw, &size)) {
            if (!BML_FileExistsUtf8(owned.c_str()))
                return Result<std::vector<uint8_t>>::Failure(BML_ERROR_NOT_FOUND);
            if (BML_GetFileSizeUtf8(owned.c_str()) == 0)
                return Result<std::vector<uint8_t>>::Success(std::vector<uint8_t>{});
            return Result<std::vector<uint8_t>>::Failure(BML_ERROR_FAIL);
        }
        struct Guard {
            uint8_t *Ptr;
            ~Guard() { BML_Free(Ptr); }
        } guard{raw};
        std::vector<uint8_t> bytes(raw, raw + size);
        return Result<std::vector<uint8_t>>::Success(std::move(bytes));
    } catch (const std::bad_alloc &) {
        return Result<std::vector<uint8_t>>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<std::vector<uint8_t>>::Failure(BML_ERROR_FAIL);
    }
}

[[nodiscard]] inline Result<void> WriteBytes(std::string_view path,
                                             std::span<const uint8_t> bytes) noexcept {
    try {
        if (!BML::Detail::IsText(path) || path.empty())
            return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
        const std::string owned(path);
        return BML::Detail::ToResult(
            BML_WriteBinaryFileUtf8(owned.c_str(), bytes.data(), bytes.size()) != 0
                ? BML_OK
                : BML_ERROR_FAIL);
    } catch (const std::bad_alloc &) {
        return BML::Detail::ToResult(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return BML::Detail::ToResult(BML_ERROR_FAIL);
    }
}

[[nodiscard]] inline Result<void> CreateDirectories(std::string_view path) noexcept {
    return BML::Detail::RunUtf8Action(path, &BML_CreateFileTreeUtf8);
}

[[nodiscard]] inline Result<void> Copy(std::string_view source,
                                       std::string_view destination) noexcept {
    return BML::Detail::RunUtf8PairAction(source, destination, &BML_CopyFileUtf8);
}

[[nodiscard]] inline Result<void> Move(std::string_view source,
                                       std::string_view destination) noexcept {
    return BML::Detail::RunUtf8PairAction(source, destination, &BML_MoveFileUtf8);
}

[[nodiscard]] inline Result<void> Remove(std::string_view path) noexcept {
    return BML::Detail::RunUtf8Action(path, &BML_DeleteFileUtf8);
}

[[nodiscard]] inline Result<void> DeleteDirectory(std::string_view path) noexcept {
    return BML::Detail::RunUtf8Action(path, &BML_DeleteDirectoryUtf8);
}

[[nodiscard]] inline Result<std::vector<std::string>> ListFiles(std::string_view dir,
                                                                std::string_view pattern = {}) {
    return BML::Detail::RunUtf8List(dir, pattern, &BML_ListFilesUtf8Ex);
}

[[nodiscard]] inline Result<std::vector<std::string>> ListDirectories(
    std::string_view dir, std::string_view pattern = {}) {
    return BML::Detail::RunUtf8List(dir, pattern, &BML_ListDirectoriesUtf8Ex);
}

} // namespace BML::File

#endif // BML_FILE_HPP
