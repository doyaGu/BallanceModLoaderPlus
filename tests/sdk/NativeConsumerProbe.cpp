#include <BML/BML.h>
#include <BML/Bui.h>
#include <BML/Mod.h>

#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {
    using Path = std::filesystem::path;

    void Require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    class Library {
    public:
        explicit Library(const Path &path) {
#ifdef _WIN32
            m_Handle = ::LoadLibraryExW(path.c_str(), nullptr,
                LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
            if (!m_Handle)
                throw std::runtime_error("LoadLibraryExW failed with code " +
                                         std::to_string(::GetLastError()));
#else
            m_Handle = dlopen(path.c_str(), RTLD_NOW | RTLD_GLOBAL);
            if (!m_Handle)
                throw std::runtime_error(dlerror());
#endif
        }

        ~Library() {
#ifdef _WIN32
            ::FreeLibrary(m_Handle);
#else
            dlclose(m_Handle);
#endif
        }

        Library(const Library &) = delete;
        Library &operator=(const Library &) = delete;

        auto Symbol(const char *name) const {
#ifdef _WIN32
            return ::GetProcAddress(m_Handle, name);
#else
            return dlsym(m_Handle, name);
#endif
        }

        template <class Function>
        Function Get(const char *name) const {
            auto symbol = Symbol(name);
            Require(symbol != nullptr, name);
            return reinterpret_cast<Function>(symbol);
        }

    private:
#ifdef _WIN32
        HMODULE m_Handle = nullptr;
#else
        void *m_Handle = nullptr;
#endif
    };

    const BML_ModInterfaceV2 *Query(const Library &lib) {
        const auto query = lib.Get<decltype(&BML_GetModInterface)>("BML_GetModInterface");
        const BML_ModInterfaceV2 *interface = nullptr;
        Require(query(BML_MOD_INTERFACE_MAJOR, &interface) == 0 && interface && interface->Definition, "Missing Mod metadata");
        const auto *original = interface;
        Require(original->Header.MajorVersion == 2 && original->Header.InterfaceId &&
                    std::string_view(original->Header.InterfaceId) == "bml.mod.v2",
                "Mod bootstrap header did not identify bml.mod.v2");
        Require(query(BML_MOD_INTERFACE_MAJOR, &interface) == 0 && interface == original, "Mod query reparsed its metadata");
        Require(query(1, &interface) == BML_ERROR_VERSION_MISMATCH && !interface,
                "Legacy Mod interface accepted");
        Require(query(0, &interface) < 0 && !interface, "Unsupported Mod interface accepted");
        return original;
    }

    void CheckLoader(const Library &loader, std::string_view release) {
        const auto text = loader.Get<decltype(&BML_GetVersionString)>("BML_GetVersionString");
        const auto version = loader.Get<decltype(&BML_GetVersion)>("BML_GetVersion");
        int major = 0, minor = 0, patch = 0;
        version(&major, &minor, &patch);
        Require(text() == release, "SDK version string did not match Loader");
        Require(release == std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch),
                "SDK numeric version did not match Loader");
        const auto lookup = loader.Get<decltype(&BML_GetInterface)>("BML_GetInterface");
        const void *table = nullptr;
        for (const char *id : {"bml.behavior.v2", "bml.command.v2", "bml.mod-menu.v2",
                               "bml.speedrun.v2", "bml.ui.v2"}) {
            Require(lookup(id, 2, &table) == BML_OK && table, id);
            const auto &header = *static_cast<const BML_InterfaceHeader *>(table);
            Require(header.InterfaceId && std::string_view(header.InterfaceId) == id &&
                        header.MajorVersion == 2,
                    "Loader returned a mismatched interface header");
            Require(lookup(id, 1, &table) == BML_ERROR_VERSION_MISMATCH && !table,
                    "Loader accepted a legacy major for a v2 interface");
        }
        for (const char *id : {"bml.behavior", "bml.command", "bml.mod-menu",
                               "bml.speedrun", "bml.ui", "bml.mod", "bml.mod.v2"}) {
            Require(lookup(id, 1, &table) == BML_ERROR_NOT_FOUND && !table, id);
            Require(lookup(id, 2, &table) == BML_ERROR_NOT_FOUND && !table, id);
        }
        for (const char *name : {"CKGetPluginInfoCount", "CKGetPluginInfo", "RegisterBehaviorDeclarations",
                                 "BML_GetInterface", "BML_GetModInterfaceFor", "BML_FreeWStringArray",
                                 "BML_Utf8ToUtf16", "BML_Utf16ToUtf8", "BML_HashWString", "BML_StripAnsiCodes",
                                 "BML_GetDriveUtf8", "BML_GetDriveAndDirectoryUtf8", "BML_ReadBinaryFileUtf8",
                                 "BML_ListFilesUtf8Ex", "BML_ListDirectoriesUtf8Ex"})
            Require(loader.Symbol(name) != nullptr, name);
        for (const char *name : {"BML_GetLoaderPathW", "BML_GetLoaderPathUtf8", "BML_GetModRootW",
                "BML_GetModRootUtf8", "BML_UnregisterCommand", "BML_SetCommandStatus", "BML_GetCommandInput",
                "BML_GetConfigPropertyEditor", "BML_SetConfigPropertyEditor", "BML_GetConfigPropertyChoiceCount",
                "BML_GetConfigPropertyChoice", "BML_SetConfigPropertyChoices", "_ZTI4IMod", "_ZTI4IBML",
                "_ZTI9IProperty", "_ZTI7IConfig", "_ZTI7ILogger", "_ZTI16IMessageReceiver",
                "BML_AnsiToUtf16", "BML_Utf16ToAnsi", "BML_ToWString", "BML_ToString"})
            Require(loader.Symbol(name) == nullptr, name);
        for (const char *stem : {
                "FileExists", "DirectoryExists", "PathExists", "CreateDirectory", "CreateFileTree",
                "DeleteFile", "DeleteDirectory", "CopyFile", "MoveFile", "ExtractZip",
                "GetDrive", "GetDirectory", "GetDriveAndDirectory", "GetFileName", "GetExtension",
                "RemoveExtension", "CombinePath", "NormalizePath", "IsPathValid", "IsAbsolutePath",
                "IsRelativePath", "IsPathRooted", "ResolvePath", "MakeRelativePath",
                "GetTempPath", "GetCurrentDirectory", "SetCurrentDirectory", "GetExecutablePath",
                "GetFileSize", "GetFileTime",
                "ReadTextFile", "WriteTextFile", "ReadBinaryFile", "WriteBinaryFile",
                "CreateTempFile", "ListFiles", "ListDirectories"}) {
            const std::string symA = std::string("BML_") + stem + "A";
            const std::string symW = std::string("BML_") + stem + "W";
            const std::string symUtf8 = std::string("BML_") + stem + "Utf8";
            Require(loader.Symbol(symA.c_str()) == nullptr, symA.c_str());
            Require(loader.Symbol(symW.c_str()) == nullptr, symW.c_str());
            Require(loader.Symbol(symUtf8.c_str()) != nullptr, symUtf8.c_str());
        }
    }

    void CheckIsolation(const Path &first, const Path &second) {
        const Library a(first), b(second);
        const auto *left = Query(a);
        const auto *right = Query(b);
        using Counter = int (BML_CDECL *)();
        const auto countA = a.Get<Counter>("BML_TestInstances");
        const auto countB = b.Get<Counter>("BML_TestInstances");
        Require(countA() == 0 && countB() == 0, "Query constructed a Mod");
        void *leftInstance = nullptr, *rightInstance = nullptr;
        Require(left->Create(0, &leftInstance) == 0 && leftInstance, "First Mod instance could not be created");
        Require(countA() == 1 && countB() == 0, "First Mod reused the second module's state");
        Require(right->Create(0, &rightInstance) == 0 && rightInstance, "Second Mod instance could not be created");
        Require(countA() == 1 && countB() == 1, "Second Mod reused the first module's state");
        left->Destroy(leftInstance);
        right->Destroy(rightInstance);
        Require(countA() == 0 && countB() == 0, "Module state remained after instance teardown");
    }

    void CheckMetadata(const Path &module, const std::string &release, int argc, const Path *args) {
        Require(argc == 5, "Expected id, name, version, author and dependency count");
        const Library library(module);
        const auto &fields = *Query(library)->Definition;
        Require(fields.Id == args[0].string() && fields.Name == args[1].string() &&
                fields.Version == args[2].string() && fields.Author == args[3].string() &&
                fields.MinimumLoaderVersion == release &&
                fields.DependencyCount == std::stoul(args[4].string()), "Mod metadata does not match the project");
    }

    void CheckCompatCMod(const Library &loader, const Path &module) {
        const auto getInterface = loader.Get<decltype(&BML_GetInterface)>("BML_GetInterface");
        const void *buiInterface = nullptr;
        Require(getInterface(BML_BUI_INTERFACE_ID, 1, &buiInterface) == BML_OK && buiInterface != nullptr,
                "Missing BUI v1 C interface on Loader");
        const void *removedInterface = nullptr;
        Require(getInterface("bml.gui", 1, &removedInterface) == BML_ERROR_NOT_FOUND &&
                    removedInterface == nullptr,
                "Removed bml.gui interface must not be registered");

        const Library compat(module);
        const auto *mod = Query(compat);
        Require(mod->Create && mod->Destroy && mod->Callbacks && mod->Callbacks->OnLoad,
                "Compatibility C mod missing lifecycle callbacks");
        void *instance = nullptr;
        Require(mod->Create(0, &instance) == BML_OK && instance != nullptr,
                "Compatibility C mod Create failed");
        const int loadStatus = mod->Callbacks->OnLoad(instance, 0);
        mod->Destroy(instance);
        Require(loadStatus == BML_ERROR_FROZEN,
                "Compatibility C mod OnLoad did not reach Loader context lookup");
    }
}

#ifdef _WIN32
int wmain(int argc, wchar_t **argv) {
#else
int main(int argc, char **argv) {
#endif
    try {
        Require(argc >= 5, "Expected Loader, release, dependency count and probe command");
        const std::vector<Path> args(argv + 1, argv + argc);
        const auto count = std::stoul(args[2].string());
        Require(count <= args.size() - 4, "Missing dependency paths");
#ifdef _WIN32
        Require(::SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS) != 0, "DLL search setup failed");
        for (std::size_t i = 0; i < count; ++i)
            Require(::AddDllDirectory(args[3 + i].parent_path().c_str()) != nullptr, "DLL directory setup failed");
#endif
        std::vector<std::unique_ptr<Library>> dependencies;
        for (std::size_t i = 0; i < count; ++i)
            dependencies.push_back(std::make_unique<Library>(args[3 + i]));
        const Library loader(args[0]);
        const auto release = args[1].string();
        const auto &command = args[count + 3];
        const auto *parameters = args.data() + count + 4;
        const auto parameterCount = args.size() - count - 4;
        if (command == "loader") {
            CheckLoader(loader, release);
        } else if (command == "isolation") {
            Require(parameterCount == 2, "Expected both installed modules");
            CheckIsolation(parameters[0], parameters[1]);
        } else if (command == "metadata") {
            Require(parameterCount == 6, "Expected metadata arguments");
            CheckMetadata(parameters[0], release, 5, parameters + 1);
        } else if (command == "compat-c-mod") {
            Require(parameterCount == 1, "Expected compatibility C mod path");
            CheckCompatCMod(loader, parameters[0]);
        } else {
            throw std::runtime_error("Unknown native probe command");
        }
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
