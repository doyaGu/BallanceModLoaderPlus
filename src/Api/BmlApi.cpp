// Standalone BML.h utility exports. Runtime services use the versioned C tables;
// BML.cpp keeps the CK plugin entries.
#if BML_RUNTIME_SDL
#include <SDL3/SDL_stdinc.h>
#else
#include <cstring>
#endif

#include <limits>
#include <new>

#include "BML/BML.h"
#include "PathUtils.h"
#include "Platform/FileError.h"
#include "StringUtils.h"

namespace {
void StoreFileTimeResult(const utils::FileTime &fileTime,
                         int64_t *creationTime,
                         int64_t *lastAccessTime,
                         int64_t *lastWriteTime) {
    if (creationTime)
        *creationTime = fileTime.creationTime;
    if (lastAccessTime)
        *lastAccessTime = fileTime.lastAccessTime;
    if (lastWriteTime)
        *lastWriteTime = fileTime.lastWriteTime;
}

int StoreMissingFileTimeResult(int64_t *creationTime,
                               int64_t *lastAccessTime,
                               int64_t *lastWriteTime) {
    StoreFileTimeResult({0, 0, 0}, creationTime, lastAccessTime, lastWriteTime);
    return 0;
}

void ResetBinaryFileOutput(uint8_t **data, size_t *size) {
    if (data)
        *data = nullptr;
    if (size)
        *size = 0;
}

int CopyBinaryFileResult(const std::vector<uint8_t> &result, uint8_t **data, size_t *size) {
    ResetBinaryFileOutput(data, size);
    if (result.empty())
        return 1;

    *data = static_cast<uint8_t *>(malloc(result.size()));
    if (!*data)
        return 0;

    memcpy(*data, result.data(), result.size());
    *size = result.size();
    return 1;
}

std::vector<uint8_t> MakeBinaryFileBuffer(const uint8_t *data, size_t size) {
    if (size == 0)
        return {};
    return std::vector<uint8_t>(data, data + size);
}

char *AllocateCharBuffer(size_t length) {
    if (length == (std::numeric_limits<size_t>::max)())
        return nullptr;
    return static_cast<char *>(malloc(length + 1));
}

wchar_t *AllocateWCharBuffer(size_t length) {
    if (length == (std::numeric_limits<size_t>::max)())
        return nullptr;

    const size_t count = length + 1;
    if (count > (std::numeric_limits<size_t>::max)() / sizeof(wchar_t))
        return nullptr;

    return static_cast<wchar_t *>(malloc(count * sizeof(wchar_t)));
}

wchar_t *CopyWString(const std::wstring &value) {
    wchar_t *copy = AllocateWCharBuffer(value.length());
    if (copy)
        wcscpy(copy, value.c_str());
    return copy;
}

template <typename T>
void ResetPointerPair(T **first, T **second) {
    if (first)
        *first = nullptr;
    if (second)
        *second = nullptr;
}

bool AddSizeChecked(size_t *total, size_t value) {
    if (value > (std::numeric_limits<size_t>::max)() - *total)
        return false;
    *total += value;
    return true;
}

bool MultiplySizeChecked(size_t left, size_t right, size_t *result) {
    if (left != 0 && right > (std::numeric_limits<size_t>::max)() / left)
        return false;
    *result = left * right;
    return true;
}

template <typename T>
T **AllocatePointerArray(size_t count) {
    size_t bytes = 0;
    if (!MultiplySizeChecked(count, sizeof(T *), &bytes))
        return nullptr;
    return static_cast<T **>(malloc(bytes));
}

int MapFileErrorToBml(std::uint32_t error) noexcept {
    namespace E = BML::Platform::FileError;
    switch (error) {
    case E::Success: return BML_OK;
    case E::NotFound:
    case E::PathNotFound:
    case E::Directory: return BML_ERROR_NOT_FOUND;
    case E::AccessDenied: return BML_ERROR_ACCESS_DENIED;
    case E::InvalidName: return BML_ERROR_INVALID_PARAMETER;
    case E::NotEnoughMemory:
    case E::OutOfMemory: return BML_ERROR_OUT_OF_MEMORY;
    default: return BML_ERROR_FAIL;
    }
}

int CopyUtf8StringList(const std::vector<std::string> &items,
                       char ***outItems,
                       size_t *outCount) noexcept {
    *outItems = nullptr;
    *outCount = 0;
    if (items.empty())
        return BML_OK;

    char **arr = AllocatePointerArray<char>(items.size());
    if (!arr)
        return BML_ERROR_OUT_OF_MEMORY;

    for (size_t i = 0; i < items.size(); ++i) {
        arr[i] = BML_Strdup(items[i].c_str());
        if (!arr[i]) {
            for (size_t j = 0; j < i; ++j) {
                free(arr[j]);
            }
            free(arr);
            return BML_ERROR_OUT_OF_MEMORY;
        }
    }

    *outItems = arr;
    *outCount = items.size();
    return BML_OK;
}

template <typename ListFn>
int ListDirectoryEntriesUtf8Ex(const char *dir,
                               const char *pattern,
                               char ***outItems,
                               size_t *outCount,
                               ListFn &&listFn) noexcept {
    if (outItems)
        *outItems = nullptr;
    if (outCount)
        *outCount = 0;
    if (!dir || !*dir || !outItems || !outCount)
        return BML_ERROR_INVALID_PARAMETER;

    try {
        std::vector<std::string> result;
        std::uint32_t fileError = BML::Platform::FileError::Success;
        const std::string patternStr = (pattern && *pattern) ? pattern : "*";
        if (!listFn(dir, result, fileError, patternStr)) {
            const int mapped = MapFileErrorToBml(fileError);
            return mapped < BML_OK ? mapped : BML_ERROR_FAIL;
        }
        return CopyUtf8StringList(result, outItems, outCount);
    } catch (const std::bad_alloc &) {
        *outItems = nullptr;
        *outCount = 0;
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        *outItems = nullptr;
        *outCount = 0;
        return BML_ERROR_FAIL;
    }
}
}

void BML_CDECL BML_GetVersion(int *major, int *minor, int *patch) {
    if (major) *major = BML_MAJOR_VERSION;
    if (minor) *minor = BML_MINOR_VERSION;
    if (patch) *patch = BML_PATCH_VERSION;
}

const char *BML_CDECL BML_GetVersionString() {
    return BML_VERSION;
}

void *BML_CDECL BML_Malloc(size_t size) {
    if (size == 0)
        return nullptr;
    return malloc(size);
}

void *BML_CDECL BML_Calloc(size_t num, size_t size) {
    if (num == 0 || size == 0)
        return nullptr;
    return calloc(num, size);
}

void *BML_CDECL BML_Realloc(void *ptr, size_t size) {
    if (size == 0) {
        free(ptr);
        return nullptr;
    }
    return realloc(ptr, size);
}

void BML_CDECL BML_Free(void *ptr) {
    return free(ptr);
}

void BML_CDECL BML_FreeString(char *str) {
    free(str);
}

void BML_CDECL BML_FreeWString(wchar_t *wstr) {
    free(wstr);
}

void BML_CDECL BML_FreeStringArray(char **strings, size_t count) {
    if (!strings) return;
    for (size_t i = 0; i < count; ++i) {
        free(strings[i]);
    }
    free(strings);
}

void BML_CDECL BML_FreeWStringArray(wchar_t **strings, size_t count) {
    if (!strings) return;
    for (size_t i = 0; i < count; ++i) {
        free(strings[i]);
    }
    free(strings);
}

char *BML_CDECL BML_Strdup(const char *str) {
    if (!str)
        return nullptr;

    size_t len = strlen(str);
    char *dup = AllocateCharBuffer(len);
    if (dup) {
        memcpy(dup, str, len);
        dup[len] = '\0';
    }
    return dup;
}

static char **MakeSingleStringArray(const char *str, size_t *count) {
    char **result = AllocatePointerArray<char>(1);
    if (!result) {
        *count = 0;
        return nullptr;
    }

    result[0] = BML_Strdup(str);
    if (!result[0]) {
        free(result);
        *count = 0;
        return nullptr;
    }

    *count = 1;
    return result;
}

// String splitting
char **BML_CDECL BML_SplitString(const char *str, const char *delim, size_t *count) {
    if (!str || !delim || !count) {
        if (count) *count = 0;
        return nullptr;
    }

    if (*str == '\0') {
        *count = 0;
        return nullptr;
    }

    if (*delim == '\0') {
        return MakeSingleStringArray(str, count);
    }

    // Count occurrences first
    size_t delimLen = strlen(delim);
    const char *ptr = str;
    size_t segments = 1;

    while ((ptr = strstr(ptr, delim)) != nullptr) {
        if (segments == (std::numeric_limits<size_t>::max)()) {
            *count = 0;
            return nullptr;
        }
        segments++;
        ptr += delimLen;
    }

    // Allocate result array
    char **result = AllocatePointerArray<char>(segments);
    if (!result) {
        *count = 0;
        return nullptr;
    }

    // Split the string
    const char *start = str;
    const char *end;
    size_t idx = 0;

    while ((end = strstr(start, delim)) != nullptr && idx < segments) {
        size_t segLen = end - start;
        result[idx] = AllocateCharBuffer(segLen);
        if (!result[idx]) {
            // Cleanup on failure
            for (size_t i = 0; i < idx; ++i) {
                free(result[i]);
            }
            free(result);
            *count = 0;
            return nullptr;
        }
        memcpy(result[idx], start, segLen);
        result[idx][segLen] = '\0';
        start = end + delimLen;
        idx++;
    }

    // Add final segment
    if (idx < segments) {
        result[idx] = BML_Strdup(start);
        if (!result[idx]) {
            for (size_t i = 0; i < idx; ++i) {
                free(result[i]);
            }
            free(result);
            *count = 0;
            return nullptr;
        }
    }

    *count = segments;
    return result;
}

char **BML_CDECL BML_SplitStringChar(const char *str, char delim, size_t *count) {
    if (!str || !count) {
        if (count) *count = 0;
        return nullptr;
    }

    if (*str == '\0') {
        *count = 0;
        return nullptr;
    }

    if (delim == '\0') {
        return MakeSingleStringArray(str, count);
    }

    // Count occurrences first
    const char *ptr = str;
    size_t segments = 1;

    while ((ptr = strchr(ptr, delim)) != nullptr) {
        if (segments == (std::numeric_limits<size_t>::max)()) {
            *count = 0;
            return nullptr;
        }
        segments++;
        ptr++;
    }

    // Allocate result array
    char **result = AllocatePointerArray<char>(segments);
    if (!result) {
        *count = 0;
        return nullptr;
    }

    // Split the string
    const char *start = str;
    const char *end;
    size_t idx = 0;

    while ((end = strchr(start, delim)) != nullptr && idx < segments) {
        size_t segLen = end - start;
        result[idx] = AllocateCharBuffer(segLen);
        if (!result[idx]) {
            for (size_t i = 0; i < idx; ++i) {
                free(result[i]);
            }
            free(result);
            *count = 0;
            return nullptr;
        }
        memcpy(result[idx], start, segLen);
        result[idx][segLen] = '\0';
        start = end + 1;
        idx++;
    }

    // Add final segment
    if (idx < segments) {
        result[idx] = BML_Strdup(start);
        if (!result[idx]) {
            for (size_t i = 0; i < idx; ++i) {
                free(result[i]);
            }
            free(result);
            *count = 0;
            return nullptr;
        }
    }

    *count = segments;
    return result;
}

// String trimming - in-place modification using the same algorithm as C++
void BML_CDECL BML_TrimString(char *str) {
    if (!str) return;

    size_t len = strlen(str);
    if (len == 0) return;

    // Find first non-whitespace character
    char *start = str;
    while (*start && isspace(static_cast<unsigned char>(*start))) {
        start++;
    }

    // If string is all whitespace, make it empty
    if (*start == '\0') {
        str[0] = '\0';
        return;
    }

    // Find last non-whitespace character
    char *end = str + len - 1;
    while (end > start && isspace(static_cast<unsigned char>(*end))) {
        end--;
    }

    // Move trimmed content to beginning of buffer if needed
    if (start != str) {
        size_t trimmedLen = end - start + 1;
        memmove(str, start, trimmedLen);
        str[trimmedLen] = '\0';
    } else {
        // Just null-terminate at the right position
        end[1] = '\0';
    }
}

char *BML_CDECL BML_TrimStringCopy(const char *str) {
    if (!str) return nullptr;

    char *copy = BML_Strdup(str);
    if (!copy) return nullptr;

    BML_TrimString(copy);
    return copy;
}

// String joining
char *BML_CDECL BML_JoinString(const char **strings, size_t count, const char *delim) {
    if (!strings || count == 0) return BML_Strdup("");
    if (!delim) delim = "";

    // Calculate total length needed
    size_t totalLen = 0;
    size_t delimLen = strlen(delim);

    for (size_t i = 0; i < count; ++i) {
        if (strings[i]) {
            if (!AddSizeChecked(&totalLen, strlen(strings[i])))
                return nullptr;
        }
        if (i > 0) {
            if (!AddSizeChecked(&totalLen, delimLen))
                return nullptr;
        }
    }
    if (totalLen == (std::numeric_limits<size_t>::max)())
        return nullptr;

    // Allocate result buffer
    char *result = AllocateCharBuffer(totalLen);
    if (!result) return nullptr;

    // Build the joined string
    char *ptr = result;
    for (size_t i = 0; i < count; ++i) {
        if (i > 0 && delimLen > 0) {
            memcpy(ptr, delim, delimLen);
            ptr += delimLen;
        }
        if (strings[i]) {
            size_t strLen = strlen(strings[i]);
            memcpy(ptr, strings[i], strLen);
            ptr += strLen;
        }
    }
    *ptr = '\0';

    return result;
}

char *BML_CDECL BML_JoinStringChar(const char **strings, size_t count, char delim) {
    if (!strings || count == 0) return BML_Strdup("");

    // Calculate total length needed
    size_t totalLen = count - 1; // delimiters

    for (size_t i = 0; i < count; ++i) {
        if (strings[i]) {
            if (!AddSizeChecked(&totalLen, strlen(strings[i])))
                return nullptr;
        }
    }
    if (totalLen == (std::numeric_limits<size_t>::max)())
        return nullptr;

    // Allocate result buffer
    char *result = AllocateCharBuffer(totalLen);
    if (!result) return nullptr;

    // Build the joined string
    char *ptr = result;
    for (size_t i = 0; i < count; ++i) {
        if (i > 0) {
            *ptr++ = delim;
        }
        if (strings[i]) {
            size_t strLen = strlen(strings[i]);
            memcpy(ptr, strings[i], strLen);
            ptr += strLen;
        }
    }
    *ptr = '\0';

    return result;
}

// Case conversion - use locale-aware conversion like the C++ version
char *BML_CDECL BML_ToLower(const char *str) {
    if (!str) return nullptr;

    size_t len = strlen(str);
    char *result = AllocateCharBuffer(len);
    if (!result) return nullptr;

    for (size_t i = 0; i < len; ++i) {
        result[i] = static_cast<char>(tolower(static_cast<unsigned char>(str[i])));
    }
    result[len] = '\0';

    return result;
}

char *BML_CDECL BML_ToUpper(const char *str) {
    if (!str) return nullptr;

    size_t len = strlen(str);
    char *result = AllocateCharBuffer(len);
    if (!result) return nullptr;

    for (size_t i = 0; i < len; ++i) {
        result[i] = static_cast<char>(toupper(static_cast<unsigned char>(str[i])));
    }
    result[len] = '\0';

    return result;
}

// String comparison functions - reuse C++ logic without string conversion
int BML_CDECL BML_StartsWith(const char *str, const char *prefix, int caseSensitive) {
    if (!str || !prefix) return 0;

    size_t strLen = strlen(str);
    size_t prefixLen = strlen(prefix);

    if (strLen < prefixLen) return 0;

    if (caseSensitive) {
        return strncmp(str, prefix, prefixLen) == 0 ? 1 : 0;
    } else {
#if BML_RUNTIME_SDL
        return SDL_strncasecmp(str, prefix, prefixLen) == 0 ? 1 : 0;
#else
        return _strnicmp(str, prefix, prefixLen) == 0 ? 1 : 0;
#endif
    }
}

int BML_CDECL BML_EndsWith(const char *str, const char *suffix, int caseSensitive) {
    if (!str || !suffix) return 0;

    size_t strLen = strlen(str);
    size_t suffixLen = strlen(suffix);

    if (strLen < suffixLen) return 0;

    const char *strEnd = str + strLen - suffixLen;

    if (caseSensitive) {
        return strcmp(strEnd, suffix) == 0 ? 1 : 0;
    } else {
#if BML_RUNTIME_SDL
        return SDL_strcasecmp(strEnd, suffix) == 0 ? 1 : 0;
#else
        return _stricmp(strEnd, suffix) == 0 ? 1 : 0;
#endif
    }
}

int BML_CDECL BML_Contains(const char *str, const char *substr, int caseSensitive) {
    if (!str || !substr) return 0;

    if (caseSensitive) {
        return strstr(str, substr) != nullptr ? 1 : 0;
    } else {
        // Case-insensitive search - create temporary lowercase versions
        char *lowerStr = BML_ToLower(str);
        char *lowerSubstr = BML_ToLower(substr);

        if (!lowerStr || !lowerSubstr) {
            free(lowerStr);
            free(lowerSubstr);
            return 0;
        }

        int result = strstr(lowerStr, lowerSubstr) != nullptr ? 1 : 0;

        free(lowerStr);
        free(lowerSubstr);
        return result;
    }
}

// String conversion functions - direct calls to C++ implementations
wchar_t *BML_CDECL BML_ToWString(const char *str, int isUtf8) {
    if (!str) return nullptr;

    std::wstring result = utils::ToWString(str, isUtf8 != 0);
    return CopyWString(result);
}

char *BML_CDECL BML_ToString(const wchar_t *wstr, int toUtf8) {
    if (!wstr) return nullptr;

    std::string result = utils::ToString(wstr, toUtf8 != 0);
    return BML_Strdup(result.c_str());
}

// Legacy conversion functions - direct calls
wchar_t *BML_CDECL BML_Utf8ToUtf16(const char *str) {
    if (!str) return nullptr;
    std::wstring result = utils::Utf8ToUtf16(str);
    return CopyWString(result);
}

char *BML_CDECL BML_Utf16ToUtf8(const wchar_t *wstr) {
    if (!wstr) return nullptr;
    std::string result = utils::Utf16ToUtf8(wstr);
    return BML_Strdup(result.c_str());
}

wchar_t *BML_CDECL BML_AnsiToUtf16(const char *str) {
    if (!str) return nullptr;
    std::wstring result = utils::AnsiToUtf16(str);
    return CopyWString(result);
}

char *BML_CDECL BML_Utf16ToAnsi(const wchar_t *wstr) {
    if (!wstr) return nullptr;
    std::string result = utils::Utf16ToAnsi(wstr);
    return BML_Strdup(result.c_str());
}

// Hash functions - direct calls
size_t BML_CDECL BML_HashString(const char *str) {
    return utils::HashString(str);
}

size_t BML_CDECL BML_HashWString(const wchar_t *str) {
    return utils::HashString(str);
}

// String escape/unescape - direct calls to C++ implementations
char *BML_CDECL BML_UnescapeString(const char *str) {
    if (!str) return nullptr;
    std::string result = utils::UnescapeString(str);
    return BML_Strdup(result.c_str());
}

char *BML_CDECL BML_EscapeString(const char *str) {
    if (!str) return nullptr;
    std::string result = utils::EscapeString(str);
    return BML_Strdup(result.c_str());
}

char *BML_CDECL BML_StripAnsiCodes(const char *str) {
    if (!str) return nullptr;
    std::string result = utils::StripAnsiCodes(str);
    return BML_Strdup(result.c_str());
}

// File existence checks - direct calls
int BML_CDECL BML_FileExistsA(const char *file) {
    return file ? (utils::FileExistsA(file) ? 1 : 0) : 0;
}

int BML_CDECL BML_FileExistsW(const wchar_t *file) {
    return file ? (utils::FileExistsW(file) ? 1 : 0) : 0;
}

int BML_CDECL BML_FileExistsUtf8(const char *file) {
    return file ? (utils::FileExistsUtf8(file) ? 1 : 0) : 0;
}

// Directory existence checks
int BML_CDECL BML_DirectoryExistsA(const char *dir) {
    return dir ? (utils::DirectoryExistsA(dir) ? 1 : 0) : 0;
}

int BML_CDECL BML_DirectoryExistsW(const wchar_t *dir) {
    return dir ? (utils::DirectoryExistsW(dir) ? 1 : 0) : 0;
}

int BML_CDECL BML_DirectoryExistsUtf8(const char *dir) {
    return dir ? (utils::DirectoryExistsUtf8(dir) ? 1 : 0) : 0;
}

// Path existence checks
int BML_CDECL BML_PathExistsA(const char *path) {
    return path ? (utils::PathExistsA(path) ? 1 : 0) : 0;
}

int BML_CDECL BML_PathExistsW(const wchar_t *path) {
    return path ? (utils::PathExistsW(path) ? 1 : 0) : 0;
}

int BML_CDECL BML_PathExistsUtf8(const char *path) {
    return path ? (utils::PathExistsUtf8(path) ? 1 : 0) : 0;
}

// Directory creation
int BML_CDECL BML_CreateDirectoryA(const char *dir) {
    return dir ? (utils::CreateDirectoryA(dir) ? 1 : 0) : 0;
}

int BML_CDECL BML_CreateDirectoryW(const wchar_t *dir) {
    return dir ? (utils::CreateDirectoryW(dir) ? 1 : 0) : 0;
}

int BML_CDECL BML_CreateDirectoryUtf8(const char *dir) {
    return dir ? (utils::CreateDirectoryUtf8(dir) ? 1 : 0) : 0;
}

// Create directory tree
int BML_CDECL BML_CreateFileTreeA(const char *path) {
    return path ? (utils::CreateFileTreeA(path) ? 1 : 0) : 0;
}

int BML_CDECL BML_CreateFileTreeW(const wchar_t *path) {
    return path ? (utils::CreateFileTreeW(path) ? 1 : 0) : 0;
}

int BML_CDECL BML_CreateFileTreeUtf8(const char *path) {
    return path ? (utils::CreateFileTreeUtf8(path) ? 1 : 0) : 0;
}

// File deletion
int BML_CDECL BML_DeleteFileA(const char *path) {
    return path ? (utils::DeleteFileA(path) ? 1 : 0) : 0;
}

int BML_CDECL BML_DeleteFileW(const wchar_t *path) {
    return path ? (utils::DeleteFileW(path) ? 1 : 0) : 0;
}

int BML_CDECL BML_DeleteFileUtf8(const char *path) {
    return path ? (utils::DeleteFileUtf8(path) ? 1 : 0) : 0;
}

// Directory deletion
int BML_CDECL BML_DeleteDirectoryA(const char *path) {
    return path ? (utils::DeleteDirectoryA(path) ? 1 : 0) : 0;
}

int BML_CDECL BML_DeleteDirectoryW(const wchar_t *path) {
    return path ? (utils::DeleteDirectoryW(path) ? 1 : 0) : 0;
}

int BML_CDECL BML_DeleteDirectoryUtf8(const char *path) {
    return path ? (utils::DeleteDirectoryUtf8(path) ? 1 : 0) : 0;
}

// File copying
int BML_CDECL BML_CopyFileA(const char *path, const char *dest) {
    return (path && dest) ? (utils::CopyFileA(path, dest) ? 1 : 0) : 0;
}

int BML_CDECL BML_CopyFileW(const wchar_t *path, const wchar_t *dest) {
    return (path && dest) ? (utils::CopyFileW(path, dest) ? 1 : 0) : 0;
}

int BML_CDECL BML_CopyFileUtf8(const char *path, const char *dest) {
    return (path && dest) ? (utils::CopyFileUtf8(path, dest) ? 1 : 0) : 0;
}

// File moving
int BML_CDECL BML_MoveFileA(const char *path, const char *dest) {
    return (path && dest) ? (utils::MoveFileA(path, dest) ? 1 : 0) : 0;
}

int BML_CDECL BML_MoveFileW(const wchar_t *path, const wchar_t *dest) {
    return (path && dest) ? (utils::MoveFileW(path, dest) ? 1 : 0) : 0;
}

int BML_CDECL BML_MoveFileUtf8(const char *path, const char *dest) {
    return (path && dest) ? (utils::MoveFileUtf8(path, dest) ? 1 : 0) : 0;
}

// Zip extraction
int BML_CDECL BML_ExtractZipA(const char *path, const char *dest) {
    return (path && dest) ? (utils::ExtractZipA(path, dest) ? 1 : 0) : 0;
}

int BML_CDECL BML_ExtractZipW(const wchar_t *path, const wchar_t *dest) {
    return (path && dest) ? (utils::ExtractZipW(path, dest) ? 1 : 0) : 0;
}

int BML_CDECL BML_ExtractZipUtf8(const char *path, const char *dest) {
    return (path && dest) ? (utils::ExtractZipUtf8(path, dest) ? 1 : 0) : 0;
}

// Path manipulation - direct calls
char *BML_CDECL BML_GetDriveA(const char *path) {
    if (!path) return nullptr;
    std::string result = utils::GetDriveA(path);
    return BML_Strdup(result.c_str());
}

wchar_t *BML_CDECL BML_GetDriveW(const wchar_t *path) {
    if (!path) return nullptr;
    std::wstring result = utils::GetDriveW(path);
    return CopyWString(result);
}

char *BML_CDECL BML_GetDriveUtf8(const char *path) {
    if (!path) return nullptr;
    std::string result = utils::GetDriveUtf8(path);
    return BML_Strdup(result.c_str());
}

char *BML_CDECL BML_GetDirectoryA(const char *path) {
    if (!path) return nullptr;
    std::string result = utils::GetDirectoryA(path);
    return BML_Strdup(result.c_str());
}

wchar_t *BML_CDECL BML_GetDirectoryW(const wchar_t *path) {
    if (!path) return nullptr;
    std::wstring result = utils::GetDirectoryW(path);
    return CopyWString(result);
}

char *BML_CDECL BML_GetDirectoryUtf8(const char *path) {
    if (!path) return nullptr;
    std::string result = utils::GetDirectoryUtf8(path);
    return BML_Strdup(result.c_str());
}

// Drive and directory as separate outputs
int BML_CDECL BML_GetDriveAndDirectoryA(const char *path, char **drive, char **directory) {
    if (!drive || !directory) return 0;
    ResetPointerPair(drive, directory);
    if (!path) return 0;

    auto result = utils::GetDriveAndDirectoryA(path);
    char *tmpDrive = BML_Strdup(result.first.c_str());
    char *tmpDir = BML_Strdup(result.second.c_str());

    if (tmpDrive && tmpDir) {
        *drive = tmpDrive;
        *directory = tmpDir;
        return 1;
    }

    free(tmpDrive);
    free(tmpDir);
    return 0;
}

int BML_CDECL BML_GetDriveAndDirectoryW(const wchar_t *path, wchar_t **drive, wchar_t **directory) {
    if (!drive || !directory) return 0;
    ResetPointerPair(drive, directory);
    if (!path) return 0;

    auto result = utils::GetDriveAndDirectoryW(path);

    wchar_t *tmpDrive = CopyWString(result.first);
    wchar_t *tmpDir = CopyWString(result.second);

    if (tmpDrive && tmpDir) {
        *drive = tmpDrive;
        *directory = tmpDir;
        return 1;
    }

    free(tmpDrive);
    free(tmpDir);
    return 0;
}

int BML_CDECL BML_GetDriveAndDirectoryUtf8(const char *path, char **drive, char **directory) {
    if (!drive || !directory) return 0;
    ResetPointerPair(drive, directory);
    if (!path) return 0;

    auto result = utils::GetDriveAndDirectoryUtf8(path);
    char *tmpDrive = BML_Strdup(result.first.c_str());
    char *tmpDir = BML_Strdup(result.second.c_str());

    if (tmpDrive && tmpDir) {
        *drive = tmpDrive;
        *directory = tmpDir;
        return 1;
    }

    free(tmpDrive);
    free(tmpDir);
    return 0;
}

char *BML_CDECL BML_GetFileNameA(const char *path) {
    if (!path) return nullptr;
    std::string result = utils::GetFileNameA(path);
    return BML_Strdup(result.c_str());
}

wchar_t *BML_CDECL BML_GetFileNameW(const wchar_t *path) {
    if (!path) return nullptr;
    std::wstring result = utils::GetFileNameW(path);
    return CopyWString(result);
}

char *BML_CDECL BML_GetFileNameUtf8(const char *path) {
    if (!path) return nullptr;
    std::string result = utils::GetFileNameUtf8(path);
    return BML_Strdup(result.c_str());
}

char *BML_CDECL BML_GetExtensionA(const char *path) {
    if (!path) return nullptr;
    std::string result = utils::GetExtensionA(path);
    return BML_Strdup(result.c_str());
}

wchar_t *BML_CDECL BML_GetExtensionW(const wchar_t *path) {
    if (!path) return nullptr;
    std::wstring result = utils::GetExtensionW(path);
    return CopyWString(result);
}

char *BML_CDECL BML_GetExtensionUtf8(const char *path) {
    if (!path) return nullptr;
    std::string result = utils::GetExtensionUtf8(path);
    return BML_Strdup(result.c_str());
}

char *BML_CDECL BML_RemoveExtensionA(const char *path) {
    if (!path) return nullptr;
    std::string result = utils::RemoveExtensionA(path);
    return BML_Strdup(result.c_str());
}

wchar_t *BML_CDECL BML_RemoveExtensionW(const wchar_t *path) {
    if (!path) return nullptr;
    std::wstring result = utils::RemoveExtensionW(path);
    return CopyWString(result);
}

char *BML_CDECL BML_RemoveExtensionUtf8(const char *path) {
    if (!path) return nullptr;
    std::string result = utils::RemoveExtensionUtf8(path);
    return BML_Strdup(result.c_str());
}

char *BML_CDECL BML_CombinePathA(const char *path1, const char *path2) {
    if (!path1 || !path2) return nullptr;
    std::string result = utils::CombinePathA(path1, path2);
    return BML_Strdup(result.c_str());
}

wchar_t *BML_CDECL BML_CombinePathW(const wchar_t *path1, const wchar_t *path2) {
    if (!path1 || !path2) return nullptr;
    std::wstring result = utils::CombinePathW(path1, path2);
    return CopyWString(result);
}

char *BML_CDECL BML_CombinePathUtf8(const char *path1, const char *path2) {
    if (!path1 || !path2) return nullptr;
    std::string result = utils::CombinePathUtf8(path1, path2);
    return BML_Strdup(result.c_str());
}

char *BML_CDECL BML_NormalizePathA(const char *path) {
    if (!path) return nullptr;
    std::string result = utils::NormalizePathA(path);
    return BML_Strdup(result.c_str());
}

wchar_t *BML_CDECL BML_NormalizePathW(const wchar_t *path) {
    if (!path) return nullptr;
    std::wstring result = utils::NormalizePathW(path);
    return CopyWString(result);
}

char *BML_CDECL BML_NormalizePathUtf8(const char *path) {
    if (!path) return nullptr;
    std::string result = utils::NormalizePathUtf8(path);
    return BML_Strdup(result.c_str());
}

// Path validation
int BML_CDECL BML_IsPathValidA(const char *path) {
    return path ? (utils::IsPathValidA(path) ? 1 : 0) : 0;
}

int BML_CDECL BML_IsPathValidW(const wchar_t *path) {
    return path ? (utils::IsPathValidW(path) ? 1 : 0) : 0;
}

int BML_CDECL BML_IsPathValidUtf8(const char *path) {
    return path ? (utils::IsPathValidUtf8(path) ? 1 : 0) : 0;
}

// Path type checks
int BML_CDECL BML_IsAbsolutePathA(const char *path) {
    return path ? (utils::IsAbsolutePathA(path) ? 1 : 0) : 0;
}

int BML_CDECL BML_IsAbsolutePathW(const wchar_t *path) {
    return path ? (utils::IsAbsolutePathW(path) ? 1 : 0) : 0;
}

int BML_CDECL BML_IsAbsolutePathUtf8(const char *path) {
    return path ? (utils::IsAbsolutePathUtf8(path) ? 1 : 0) : 0;
}

int BML_CDECL BML_IsRelativePathA(const char *path) {
    return path ? (utils::IsRelativePathA(path) ? 1 : 0) : 0;
}

int BML_CDECL BML_IsRelativePathW(const wchar_t *path) {
    return path ? (utils::IsRelativePathW(path) ? 1 : 0) : 0;
}

int BML_CDECL BML_IsRelativePathUtf8(const char *path) {
    return path ? (utils::IsRelativePathUtf8(path) ? 1 : 0) : 0;
}

int BML_CDECL BML_IsPathRootedA(const char *path) {
    return path ? (utils::IsPathRootedA(path) ? 1 : 0) : 0;
}

int BML_CDECL BML_IsPathRootedW(const wchar_t *path) {
    return path ? (utils::IsPathRootedW(path) ? 1 : 0) : 0;
}

int BML_CDECL BML_IsPathRootedUtf8(const char *path) {
    return path ? (utils::IsPathRootedUtf8(path) ? 1 : 0) : 0;
}

// Path resolution
char *BML_CDECL BML_ResolvePathA(const char *path) {
    if (!path) return nullptr;
    std::string result = utils::ResolvePathA(path);
    return BML_Strdup(result.c_str());
}

wchar_t *BML_CDECL BML_ResolvePathW(const wchar_t *path) {
    if (!path) return nullptr;
    std::wstring result = utils::ResolvePathW(path);
    return CopyWString(result);
}

char *BML_CDECL BML_ResolvePathUtf8(const char *path) {
    if (!path) return nullptr;
    std::string result = utils::ResolvePathUtf8(path);
    return BML_Strdup(result.c_str());
}

char *BML_CDECL BML_MakeRelativePathA(const char *path, const char *basePath) {
    if (!path || !basePath) return nullptr;
    std::string result = utils::MakeRelativePathA(path, basePath);
    return BML_Strdup(result.c_str());
}

wchar_t *BML_CDECL BML_MakeRelativePathW(const wchar_t *path, const wchar_t *basePath) {
    if (!path || !basePath) return nullptr;
    std::wstring result = utils::MakeRelativePathW(path, basePath);
    return CopyWString(result);
}

char *BML_CDECL BML_MakeRelativePathUtf8(const char *path, const char *basePath) {
    if (!path || !basePath) return nullptr;
    std::string result = utils::MakeRelativePathUtf8(path, basePath);
    return BML_Strdup(result.c_str());
}

// System paths
char *BML_CDECL BML_GetTempPathA() {
    std::string result = utils::GetTempPathA();
    return BML_Strdup(result.c_str());
}

wchar_t *BML_CDECL BML_GetTempPathW() {
    std::wstring result = utils::GetTempPathW();
    return CopyWString(result);
}

char *BML_CDECL BML_GetTempPathUtf8() {
    std::string result = utils::GetTempPathUtf8();
    return BML_Strdup(result.c_str());
}

char *BML_CDECL BML_GetCurrentDirectoryA() {
    std::string result = utils::GetCurrentDirectoryA();
    return BML_Strdup(result.c_str());
}

wchar_t *BML_CDECL BML_GetCurrentDirectoryW() {
    std::wstring result = utils::GetCurrentDirectoryW();
    return CopyWString(result);
}

char *BML_CDECL BML_GetCurrentDirectoryUtf8() {
    std::string result = utils::GetCurrentDirectoryUtf8();
    return BML_Strdup(result.c_str());
}

int BML_CDECL BML_SetCurrentDirectoryA(const char *path) {
    return path ? (utils::SetCurrentDirectoryA(path) ? 1 : 0) : 0;
}

int BML_CDECL BML_SetCurrentDirectoryW(const wchar_t *path) {
    return path ? (utils::SetCurrentDirectoryW(path) ? 1 : 0) : 0;
}

int BML_CDECL BML_SetCurrentDirectoryUtf8(const char *path) {
    return path ? (utils::SetCurrentDirectoryUtf8(path) ? 1 : 0) : 0;
}

char *BML_CDECL BML_GetExecutablePathA() {
    std::string result = utils::GetExecutablePathA();
    return BML_Strdup(result.c_str());
}

wchar_t *BML_CDECL BML_GetExecutablePathW() {
    std::wstring result = utils::GetExecutablePathW();
    return CopyWString(result);
}

char *BML_CDECL BML_GetExecutablePathUtf8() {
    std::string result = utils::GetExecutablePathUtf8();
    return BML_Strdup(result.c_str());
}

// File properties
int64_t BML_CDECL BML_GetFileSizeA(const char *path) {
    return path ? utils::GetFileSizeA(path) : -1;
}

int64_t BML_CDECL BML_GetFileSizeW(const wchar_t *path) {
    return path ? utils::GetFileSizeW(path) : -1;
}

int64_t BML_CDECL BML_GetFileSizeUtf8(const char *path) {
    return path ? utils::GetFileSizeUtf8(path) : -1;
}

int BML_CDECL BML_GetFileTimeA(const char *path, int64_t *creationTime, int64_t *lastAccessTime, int64_t *lastWriteTime) {
    if (!path || !utils::PathExistsA(path))
        return StoreMissingFileTimeResult(creationTime, lastAccessTime, lastWriteTime);

    utils::FileTime ft = utils::GetFileTimeA(path);
    StoreFileTimeResult(ft, creationTime, lastAccessTime, lastWriteTime);
    return 1;
}

int BML_CDECL BML_GetFileTimeW(const wchar_t *path, int64_t *creationTime, int64_t *lastAccessTime, int64_t *lastWriteTime) {
    if (!path || !utils::PathExistsW(path))
        return StoreMissingFileTimeResult(creationTime, lastAccessTime, lastWriteTime);

    utils::FileTime ft = utils::GetFileTimeW(path);
    StoreFileTimeResult(ft, creationTime, lastAccessTime, lastWriteTime);
    return 1;
}

int BML_CDECL BML_GetFileTimeUtf8(const char *path, int64_t *creationTime, int64_t *lastAccessTime, int64_t *lastWriteTime) {
    if (!path || !utils::PathExistsUtf8(path))
        return StoreMissingFileTimeResult(creationTime, lastAccessTime, lastWriteTime);

    utils::FileTime ft = utils::GetFileTimeUtf8(path);
    StoreFileTimeResult(ft, creationTime, lastAccessTime, lastWriteTime);
    return 1;
}

// File I/O
char *BML_CDECL BML_ReadTextFileA(const char *path) {
    if (!path) return nullptr;
    const int64_t fileSize = utils::GetFileSizeA(path);
    if (fileSize < 0) return nullptr;

    std::string result = utils::ReadTextFileA(path);
    if (result.empty() && fileSize > 0) return nullptr;
    return BML_Strdup(result.c_str());
}

wchar_t *BML_CDECL BML_ReadTextFileW(const wchar_t *path) {
    if (!path) return nullptr;
    const int64_t fileSize = utils::GetFileSizeW(path);
    if (fileSize < 0) return nullptr;

    std::wstring result = utils::ReadTextFileW(path);
    if (result.empty() && fileSize > 0) return nullptr;
    return CopyWString(result);
}

char *BML_CDECL BML_ReadTextFileUtf8(const char *path) {
    if (!path) return nullptr;
    const int64_t fileSize = utils::GetFileSizeUtf8(path);
    if (fileSize < 0) return nullptr;

    std::string result = utils::ReadTextFileUtf8(path);
    if (result.empty() && fileSize > 0) return nullptr;
    return BML_Strdup(result.c_str());
}

int BML_CDECL BML_WriteTextFileA(const char *path, const char *content) {
    return (path && content) ? (utils::WriteTextFileA(path, content) ? 1 : 0) : 0;
}

int BML_CDECL BML_WriteTextFileW(const wchar_t *path, const wchar_t *content) {
    return (path && content) ? (utils::WriteTextFileW(path, content) ? 1 : 0) : 0;
}

int BML_CDECL BML_WriteTextFileUtf8(const char *path, const char *content) {
    return (path && content) ? (utils::WriteTextFileUtf8(path, content) ? 1 : 0) : 0;
}

int BML_CDECL BML_ReadBinaryFileA(const char *path, uint8_t **data, size_t *size) {
    if (!data || !size) return 0;
    ResetBinaryFileOutput(data, size);
    if (!path) return 0;

    const int64_t fileSize = utils::GetFileSizeA(path);
    if (fileSize < 0) return 0;
    if (fileSize == 0) return 0;

    std::vector<uint8_t> result = utils::ReadBinaryFileA(path);
    return result.empty() ? 0 : CopyBinaryFileResult(result, data, size);
}

int BML_CDECL BML_ReadBinaryFileW(const wchar_t *path, uint8_t **data, size_t *size) {
    if (!data || !size) return 0;
    ResetBinaryFileOutput(data, size);
    if (!path) return 0;

    const int64_t fileSize = utils::GetFileSizeW(path);
    if (fileSize < 0) return 0;
    if (fileSize == 0) return 0;

    std::vector<uint8_t> result = utils::ReadBinaryFileW(path);
    return result.empty() ? 0 : CopyBinaryFileResult(result, data, size);
}

int BML_CDECL BML_ReadBinaryFileUtf8(const char *path, uint8_t **data, size_t *size) {
    if (!data || !size) return 0;
    ResetBinaryFileOutput(data, size);
    if (!path) return 0;

    const int64_t fileSize = utils::GetFileSizeUtf8(path);
    if (fileSize < 0) return 0;
    if (fileSize == 0) return 0;

    std::vector<uint8_t> result = utils::ReadBinaryFileUtf8(path);
    return result.empty() ? 0 : CopyBinaryFileResult(result, data, size);
}

int BML_CDECL BML_WriteBinaryFileA(const char *path, const uint8_t *data, size_t size) {
    if (!path || (!data && size != 0)) return 0;
    std::vector<uint8_t> vec = MakeBinaryFileBuffer(data, size);
    return utils::WriteBinaryFileA(path, vec) ? 1 : 0;
}

int BML_CDECL BML_WriteBinaryFileW(const wchar_t *path, const uint8_t *data, size_t size) {
    if (!path || (!data && size != 0)) return 0;
    std::vector<uint8_t> vec = MakeBinaryFileBuffer(data, size);
    return utils::WriteBinaryFileW(path, vec) ? 1 : 0;
}

int BML_CDECL BML_WriteBinaryFileUtf8(const char *path, const uint8_t *data, size_t size) {
    if (!path || (!data && size != 0)) return 0;
    std::vector<uint8_t> vec = MakeBinaryFileBuffer(data, size);
    return utils::WriteBinaryFileUtf8(path, vec) ? 1 : 0;
}

// Create temporary files
char *BML_CDECL BML_CreateTempFileA(const char *prefix) {
    std::string prefixStr = prefix ? prefix : "";
    std::string result = utils::CreateTempFileA(prefixStr);
    return result.empty() ? nullptr : BML_Strdup(result.c_str());
}

wchar_t *BML_CDECL BML_CreateTempFileW(const wchar_t *prefix) {
    std::wstring prefixStr = prefix ? prefix : L"";
    std::wstring result = utils::CreateTempFileW(prefixStr);
    if (result.empty()) return nullptr;

    return CopyWString(result);
}

char *BML_CDECL BML_CreateTempFileUtf8(const char *prefix) {
    std::string prefixStr = prefix ? prefix : "";
    std::string result = utils::CreateTempFileUtf8(prefixStr);
    return result.empty() ? nullptr : BML_Strdup(result.c_str());
}

// Directory listing
char **BML_CDECL BML_ListFilesA(const char *dir, const char *pattern, size_t *count) {
    if (!dir || !count) {
        if (count) *count = 0;
        return nullptr;
    }

    std::string patternStr = pattern ? pattern : "*";
    std::vector<std::string> result = utils::ListFilesA(dir, patternStr);
    *count = result.size();

    if (result.empty()) return nullptr;

    char **arr = AllocatePointerArray<char>(result.size());
    if (!arr) {
        *count = 0;
        return nullptr;
    }

    for (size_t i = 0; i < result.size(); ++i) {
        arr[i] = BML_Strdup(result[i].c_str());
        if (!arr[i]) {
            for (size_t j = 0; j < i; ++j) {
                free(arr[j]);
            }
            free(arr);
            *count = 0;
            return nullptr;
        }
    }

    return arr;
}

wchar_t **BML_CDECL BML_ListFilesW(const wchar_t *dir, const wchar_t *pattern, size_t *count) {
    if (!dir || !count) {
        if (count) *count = 0;
        return nullptr;
    }

    std::wstring patternStr = pattern ? pattern : L"*";
    std::vector<std::wstring> result = utils::ListFilesW(dir, patternStr);
    *count = result.size();

    if (result.empty()) return nullptr;

    wchar_t **arr = AllocatePointerArray<wchar_t>(result.size());
    if (!arr) {
        *count = 0;
        return nullptr;
    }

    for (size_t i = 0; i < result.size(); ++i) {
        arr[i] = CopyWString(result[i]);
        if (!arr[i]) {
            for (size_t j = 0; j < i; ++j) {
                free(arr[j]);
            }
            free(arr);
            *count = 0;
            return nullptr;
        }
    }

    return arr;
}

int BML_CDECL BML_ListFilesUtf8Ex(const char *dir, const char *pattern,
                                    char ***outItems, size_t *outCount) {
    return ListDirectoryEntriesUtf8Ex(
        dir, pattern, outItems, outCount,
        [](const std::string &d, std::vector<std::string> &out, std::uint32_t &err,
           const std::string &pat) { return utils::ListFilesUtf8(d, out, err, pat); });
}

char **BML_CDECL BML_ListFilesUtf8(const char *dir, const char *pattern, size_t *count) {
    if (!dir || !count) {
        if (count) *count = 0;
        return nullptr;
    }

    char **items = nullptr;
    if (BML_ListFilesUtf8Ex(dir, pattern, &items, count) != BML_OK) {
        *count = 0;
        return nullptr;
    }
    return items;
}

char **BML_CDECL BML_ListDirectoriesA(const char *dir, const char *pattern, size_t *count) {
    if (!dir || !count) {
        if (count) *count = 0;
        return nullptr;
    }

    std::string patternStr = pattern ? pattern : "*";
    std::vector<std::string> result = utils::ListDirectoriesA(dir, patternStr);
    *count = result.size();

    if (result.empty()) return nullptr;

    char **arr = AllocatePointerArray<char>(result.size());
    if (!arr) {
        *count = 0;
        return nullptr;
    }

    for (size_t i = 0; i < result.size(); ++i) {
        arr[i] = BML_Strdup(result[i].c_str());
        if (!arr[i]) {
            for (size_t j = 0; j < i; ++j) {
                free(arr[j]);
            }
            free(arr);
            *count = 0;
            return nullptr;
        }
    }

    return arr;
}

wchar_t **BML_CDECL BML_ListDirectoriesW(const wchar_t *dir, const wchar_t *pattern, size_t *count) {
    if (!dir || !count) {
        if (count) *count = 0;
        return nullptr;
    }

    std::wstring patternStr = pattern ? pattern : L"*";
    std::vector<std::wstring> result = utils::ListDirectoriesW(dir, patternStr);
    *count = result.size();

    if (result.empty()) return nullptr;

    wchar_t **arr = AllocatePointerArray<wchar_t>(result.size());
    if (!arr) {
        *count = 0;
        return nullptr;
    }

    for (size_t i = 0; i < result.size(); ++i) {
        arr[i] = CopyWString(result[i]);
        if (!arr[i]) {
            for (size_t j = 0; j < i; ++j) {
                free(arr[j]);
            }
            free(arr);
            *count = 0;
            return nullptr;
        }
    }

    return arr;
}

int BML_CDECL BML_ListDirectoriesUtf8Ex(const char *dir, const char *pattern,
                                          char ***outItems, size_t *outCount) {
    return ListDirectoryEntriesUtf8Ex(
        dir, pattern, outItems, outCount,
        [](const std::string &d, std::vector<std::string> &out, std::uint32_t &err,
           const std::string &pat) { return utils::ListDirectoriesUtf8(d, out, err, pat); });
}

char **BML_CDECL BML_ListDirectoriesUtf8(const char *dir, const char *pattern, size_t *count) {
    if (!dir || !count) {
        if (count) *count = 0;
        return nullptr;
    }

    char **items = nullptr;
    if (BML_ListDirectoriesUtf8Ex(dir, pattern, &items, count) != BML_OK) {
        *count = 0;
        return nullptr;
    }
    return items;
}
