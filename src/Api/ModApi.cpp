#include "Api/ModApi.h"
#include "PathUtils.h"
#include "StringUtils.h"
#include "Platform/FileError.h"
#include "Platform/FileSystemNative.h"
#if BML_ENABLE_ANGELSCRIPT
#include "AngelScript/ScriptMod.h"
#endif
#if BML_RUNTIME_SDL
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_iostream.h>
#else
#include <Windows.h>
#endif
#include <climits>

namespace BML::Api {
namespace {
int BML_CDECL GetOwner(BML_ModContextHandle handle, BML_ModHandle *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    return WithModContext(
        handle,
        [&](ModContext &ctx, ModRecord &owner) {
            *out = ctx.GetModLoader().GetModGeneration(&owner);
            return *out ? BML_OK : BML_ERROR_INVALID_HANDLE;
        },
        true);
}

int VisitOne(ModContext &ctx, ModRecord &mod, BML_ModVisitor visitor, void *data) {
    BML_ModInfo info{};
    info.StructSize = sizeof(info);
    info.Handle = ctx.GetModLoader().GetModGeneration(&mod);
    info.Kind = BML_MOD_KIND_NATIVE;
    info.State = ctx.AreModsInited() ? BML_MOD_STATE_LOADED : BML_MOD_STATE_REGISTERED;
    if (auto *native = ctx.GetModLoader().FindNativeMod(&mod)) {
        info.State = native->IsFailed()   ? BML_MOD_STATE_FAILED
                     : native->IsLoaded() ? BML_MOD_STATE_LOADED
                                          : BML_MOD_STATE_REGISTERED;
        const std::string diagnostic = native->Diagnostic();
        info.Definition = &native->Definition();
        info.Diagnostic = diagnostic.c_str();
        return visitor(data, &info);
    }
    std::string diagnostic;
#if BML_ENABLE_ANGELSCRIPT
    if (auto *script = mod.Script) {
        info.Kind = BML_MOD_KIND_SCRIPT;
        info.State = script->IsFailed()   ? BML_MOD_STATE_FAILED
                     : script->IsLoaded() ? BML_MOD_STATE_LOADED
                                          : BML_MOD_STATE_REGISTERED;
        diagnostic = script->GetLastDiagnostic();
        info.Diagnostic = diagnostic.c_str();
    }
#endif
    const std::string id = mod.GetID(), name = mod.GetName(), version = mod.GetVersion(),
                      author = mod.GetAuthor(), description = mod.GetDescription();
    const std::string minimum = mod.GetBMLVersion().ToString();
    const auto source = ctx.GetModLoader().ReadDependencies(&mod);
    std::vector<BML_ModDependency> dependencies;
    dependencies.reserve(source.size());
    for (const auto &dependency : source) {
        dependencies.push_back({sizeof(BML_ModDependency), dependency.Id.c_str(),
                                dependency.MinVersion.c_str(), dependency.Optional ? 1u : 0u});
    }
    const BML_ModDefinition definition{
        sizeof(BML_ModDefinition), id.c_str(),          name.c_str(),
        version.c_str(),           author.c_str(),      description.c_str(),
        minimum.c_str(),           dependencies.data(), dependencies.size(),
        sizeof(BML_ModDependency)};
    info.Definition = &definition;
    return visitor(data, &info);
}

int BML_CDECL ReadMod(BML_ModContextHandle contextHandle, BML_ModHandle mod, BML_ModVisitor visitor,
                      void *data) {
    if (!visitor)
        return BML_ERROR_INVALID_PARAMETER;
    return WithModContext(
        contextHandle,
        [&](ModContext &ctx, ModRecord &) {
            auto *found = ctx.GetModLoader().ResolveModHandle(mod);
            return found ? VisitOne(ctx, *found, visitor, data) : BML_ERROR_INVALID_HANDLE;
        },
        true);
}

int BML_CDECL FindMod(BML_ModContextHandle contextHandle, const char *id, BML_ModHandle *out) {
    if (!id || !*id || !out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    return WithModContext(
        contextHandle,
        [&](ModContext &ctx, ModRecord &) {
            auto *found = ctx.GetModLoader().FindMod(id);
            if (!found)
                return BML_ERROR_NOT_FOUND;
            *out = ctx.GetModLoader().GetModGeneration(found);
            return BML_OK;
        },
        true);
}

int BML_CDECL VisitMods(BML_ModContextHandle contextHandle, BML_ModVisitor visitor, void *data) {
    if (!visitor)
        return BML_ERROR_INVALID_PARAMETER;
    return WithModContext(
        contextHandle,
        [&](ModContext &ctx, ModRecord &) {
            const int count = ctx.GetModLoader().GetModCount();
            for (int i = 0; i < count; ++i) {
                const int code = VisitOne(ctx, *ctx.GetModLoader().GetMod(i), visitor, data);
                if (code != BML_OK)
                    return code;
            }
            return BML_OK;
        },
        true);
}

int BML_CDECL Log(BML_ModContextHandle contextHandle, uint32_t level, const char *message,
                  size_t length) {
    if ((!message && length) || level > BML_LOG_ERROR || length > static_cast<size_t>(INT_MAX) ||
        (length && std::memchr(message, 0, length)))
        return BML_ERROR_INVALID_PARAMETER;
    return WithModContext(
        contextHandle,
        [&](ModContext &ctx, ModRecord &owner) {
            auto *logger = ctx.GetLogger();
            if (!logger)
                return BML_ERROR_UNAVAILABLE;
            const char *text = message ? message : "";
            if (level == BML_LOG_INFO)
                logger->Info("[%s] %.*s", owner.GetID(), static_cast<int>(length), text);
            else if (level == BML_LOG_WARN)
                logger->Warn("[%s] %.*s", owner.GetID(), static_cast<int>(length), text);
            else
                logger->Error("[%s] %.*s", owner.GetID(), static_cast<int>(length), text);
            return BML_OK;
        },
        true);
}

int BML_CDECL GetDirectory(BML_ModContextHandle contextHandle, uint32_t directory, char *buffer,
                           size_t capacity, size_t *required) {
    if (directory > BML_MOD_DIRECTORY_ROOT)
        return BML_ERROR_INVALID_PARAMETER;
    return WithModContext(
        contextHandle,
        [&](ModContext &ctx, ModRecord &owner) {
            const std::string value =
                directory == BML_MOD_DIRECTORY_ROOT
                    ? utils::Utf16ToUtf8(ctx.GetModLoader().GetModRootDirectory(owner.GetID()))
                    : ctx.GetDirectoryUtf8(static_cast<BML_LoaderDirectory>(directory));
            return CopyText(value, buffer, capacity, required);
        },
        true);
}

int ResolveResource(ModContext &ctx, ModRecord &owner, const char *relative, std::string &path) {
    if (!relative || !*relative || !utils::IsRelativePathUtf8(relative))
        return BML_ERROR_INVALID_PARAMETER;
    const auto root = ctx.GetModLoader().GetModRootDirectory(owner.GetID());
    if (root.empty())
        return BML_ERROR_UNAVAILABLE;
    const auto candidate = utils::CombinePathW(root, utils::Utf8ToUtf16(relative));
    if (!utils::IsPathInsideRootW(candidate, root))
        return BML_ERROR_ACCESS_DENIED;
    path = utils::Utf16ToUtf8(utils::ResolvePathW(candidate));
    return path.empty() ? BML_ERROR_UNAVAILABLE : BML_OK;
}

int FileFailure(std::uint32_t error = Platform::LastFileError()) {
    if (error == Platform::FileError::NotFound)
        return BML_ERROR_NOT_FOUND;
    if (error == Platform::FileError::AccessDenied)
        return BML_ERROR_ACCESS_DENIED;
    return BML_ERROR_FAIL;
}

int IsResourceFile(const std::string &path, bool &isFile) {
#if BML_RUNTIME_SDL
    SDL_PathInfo info{};
    if (!SDL_GetPathInfo(path.c_str(), &info))
        return FileFailure();
    isFile = info.type == SDL_PATHTYPE_FILE;
#else
    const auto attributes = GetFileAttributesW(utils::Utf8ToUtf16(path).c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
        return FileFailure();
    isFile = (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
#endif
    return BML_OK;
}

int BML_CDECL GetResourcePath(BML_ModContextHandle contextHandle, const char *relative,
                              char *buffer, size_t capacity, size_t *required) {
    return WithModContext(
        contextHandle,
        [&](ModContext &ctx, ModRecord &owner) {
            std::string path;
            const int code = ResolveResource(ctx, owner, relative, path);
            if (code != BML_OK)
                return code;
            bool isFile = false;
            const int probe = IsResourceFile(path, isFile);
            if (probe != BML_OK)
                return probe;
            if (!isFile)
                return BML_ERROR_NOT_FOUND;
            return CopyText(path, buffer, capacity, required);
        },
        true);
}

int BML_CDECL ResourceExists(BML_ModContextHandle contextHandle, const char *relative,
                             uint32_t *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    return WithModContext(
        contextHandle,
        [&](ModContext &ctx, ModRecord &owner) {
            std::string path;
            const int code = ResolveResource(ctx, owner, relative, path);
            if (code != BML_OK)
                return code;
            bool isFile = false;
            const int probe = IsResourceFile(path, isFile);
            if (probe != BML_OK)
                return probe == BML_ERROR_NOT_FOUND ? BML_OK : probe;
            *out = isFile ? 1u : 0u;
            return BML_OK;
        },
        true);
}

int BML_CDECL ReadResource(BML_ModContextHandle contextHandle, const char *relative, void *buffer,
                           size_t capacity, size_t *required) {
    if (!required || (!buffer && capacity))
        return BML_ERROR_INVALID_PARAMETER;
    *required = 0;
    return WithModContext(
        contextHandle,
        [&](ModContext &ctx, ModRecord &owner) {
            std::string path;
            const int code = ResolveResource(ctx, owner, relative, path);
            if (code != BML_OK)
                return code;
#if BML_RUNTIME_SDL
            std::unique_ptr<SDL_IOStream, decltype(&SDL_CloseIO)> stream(
                SDL_IOFromFile(path.c_str(), "rb"), SDL_CloseIO);
            if (!stream)
                return FileFailure();
            const Sint64 size = SDL_GetIOSize(stream.get());
            if (size < 0 || static_cast<uint64_t>(size) > SIZE_MAX)
                return BML_ERROR_FAIL;
            *required = static_cast<size_t>(size);
            if (capacity < *required)
                return BML_ERROR_BUFFER_TOO_SMALL;
            if (!size)
                return BML_OK;
            return SDL_ReadIO(stream.get(), buffer, *required) == *required ? BML_OK : BML_ERROR_FAIL;
#else
            const auto filename = utils::Utf8ToUtf16(path);
            HANDLE handle = ::CreateFileW(filename.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (handle == INVALID_HANDLE_VALUE)
                return FileFailure();
            std::unique_ptr<void, decltype(&CloseHandle)> stream(handle, CloseHandle);
            LARGE_INTEGER size{};
            if (!GetFileSizeEx(handle, &size) || size.QuadPart < 0 ||
                static_cast<uint64_t>(size.QuadPart) > SIZE_MAX)
                return BML_ERROR_FAIL;
            *required = static_cast<size_t>(size.QuadPart);
            if (capacity < *required)
                return BML_ERROR_BUFFER_TOO_SMALL;
            DWORD count = 0;
            return !*required || (ReadFile(handle, buffer, static_cast<DWORD>(*required), &count, nullptr) &&
                                  count == *required) ? BML_OK : BML_ERROR_FAIL;
#endif
        },
        true);
}

const BML_ModContextInterface kInterface{
    BML_IFACE_HEADER(BML_ModContextInterface, BML_MOD_CONTEXT_INTERFACE_ID, 1, 0),
    GetOwner,
    ReadMod,
    FindMod,
    VisitMods,
    Log,
    GetDirectory,
    GetResourcePath,
    ReadResource,
    ResourceExists};
} // namespace

const BML_ModContextInterface &ModContextInterface() {
    return kInterface;
}
} // namespace BML::Api
