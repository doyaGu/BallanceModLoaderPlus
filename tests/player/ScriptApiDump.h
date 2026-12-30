#ifndef BML_TEST_SCRIPT_API_DUMP_H
#define BML_TEST_SCRIPT_API_DUMP_H

#include <BML/ILogger.h>
#include <CKAngelScript.h>
#include <Windows.h>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// Reflect the loaded runtime, rather than teaching a source parser another
// registration spelling. The plugin and borrowed engine remain host-owned.
inline std::string DumpBmlScriptApiFromEngine(asIScriptEngine *engine) {
    if (!engine)
        throw std::runtime_error("Null script engine for API dump");

    std::map<std::string, std::vector<std::string>> namespaces;
    const auto owned = [](const char *ns) {
        return ns && (std::string_view(ns) == "BML" || std::string_view(ns).starts_with("BML::"));
    };
    for (asUINT i = 0; i < engine->GetEnumCount(); ++i) {
        const auto *type = engine->GetEnumByIndex(i);
        if (!owned(type->GetNamespace()))
            continue;
        std::ostringstream text;
        text << "enum " << type->GetName() << " {\n";
        for (asUINT n = 0; n < type->GetEnumValueCount(); ++n) {
            asINT64 value = 0;
            const auto *name = type->GetEnumValueByIndex(n, &value);
            text << "    " << name << " = " << value << ",\n";
        }
        text << "}\n";
        namespaces[type->GetNamespace()].push_back(text.str());
    }
    for (asUINT i = 0; i < engine->GetFuncdefCount(); ++i) {
        const auto *type = engine->GetFuncdefByIndex(i);
        if (owned(type->GetNamespace()))
            namespaces[type->GetNamespace()].push_back(
                std::string("funcdef ") +
                type->GetFuncdefSignature()->GetDeclaration(false, false, true) + ";\n");
    }
    for (asUINT i = 0; i < engine->GetObjectTypeCount(); ++i) {
        const auto *type = engine->GetObjectTypeByIndex(i);
        if (!owned(type->GetNamespace()))
            continue;
        std::ostringstream text;
        text << ((type->GetFlags() & asOBJ_SCRIPT_OBJECT) ? "interface " : "class ")
             << type->GetName() << " {\n";
        std::set<std::string> constructors;
        for (asUINT n = 0; n < type->GetBehaviourCount(); ++n) {
            asEBehaviours behavior;
            auto *function = type->GetBehaviourByIndex(n, &behavior);
            if (behavior != asBEHAVE_CONSTRUCT)
                continue;
            const std::string declaration = function->GetDeclaration(false, false, true);
            auto start = declaration.find('(');
            if (start != std::string::npos)
                constructors.insert(std::string(type->GetName()) + declaration.substr(start));
        }
        for (asUINT n = 0; n < type->GetFactoryCount(); ++n) {
            const std::string declaration =
                type->GetFactoryByIndex(n)->GetDeclaration(false, false, true);
            const auto start = declaration.find('(');
            if (start != std::string::npos)
                constructors.insert(std::string(type->GetName()) + declaration.substr(start));
        }
        for (const auto &constructor : constructors)
            text << "    " << constructor << ";\n";
        for (asUINT n = 0; n < type->GetPropertyCount(); ++n) {
            text << "    " << type->GetPropertyDeclaration(n, true) << ";\n";
        }
        for (asUINT n = 0; n < type->GetMethodCount(); ++n) {
            auto *method = type->GetMethodByIndex(n);
            const std::string name = method->GetName();
            // Implicit properties shadow same-named methods in the game VM.
            if (type->GetMethodByName(("get_" + name).c_str()))
                continue;
            std::string decl = method->GetDeclaration(false, false, true);
            // IMC registers ? to avoid retaining array specializations. The bridge
            // accepts only these element types, so show them in completion.
            if (std::string_view(type->GetName()) == "ImcRecord" && decl.find('?') != std::string::npos) {
                for (std::string elem : {"Vec2", "Vec3", "Mat4"})
                    if (name == "Read" + elem + "Array" || name == "Write" + elem + "Array")
                        decl.replace(decl.find('?'), 1, "array<BML::" + elem + ">");
            }
            text << "    " << decl;
            if (method->IsProperty())
                text << " property";
            text << ";\n";
        }
        text << "}\n";
        namespaces[type->GetNamespace()].push_back(text.str());
    }
    for (asUINT i = 0; i < engine->GetGlobalFunctionCount(); ++i) {
        auto *function = engine->GetGlobalFunctionByIndex(i);
        if (owned(function->GetNamespace()))
            namespaces[function->GetNamespace()].push_back(
                std::string(function->GetDeclaration(false, false, true)) + ";\n");
    }
    for (asUINT i = 0; i < engine->GetGlobalPropertyCount(); ++i) {
        const char *name = nullptr, *ns = nullptr;
        int type = 0;
        bool constant = false;
        if (engine->GetGlobalPropertyByIndex(i, &name, &ns, &type, &constant) < 0)
            throw std::runtime_error("Failed to reflect global visibility");
        if (owned(ns))
            namespaces[ns].push_back(std::string(constant ? "const " : "") +
                                     engine->GetTypeDeclaration(type, true) + " " + name + ";\n");
    }
    std::ostringstream output;
    output << "// Reflected from BML+ runtime registrations. Editor reference only. Do not include in "
              "Mods.\n\n";
    output << "namespace BML {\n";
    for (auto &[ns, declarations] : namespaces) {
        if (ns != "BML")
            output << "\nnamespace " << ns.substr(5) << " {\n";
        for (const auto &declaration : declarations)
            output << declaration;
        if (ns != "BML")
            output << "}\n";
    }
    output << "\n} // namespace BML\n";
    return output.str();
}

// Compile single functions without running them or changing the game's modules.
// The legacy aliases must remain discoverable, but only property syntax works.
inline bool CheckScriptSpellings(asIScriptEngine *engine, ILogger *logger) {
    constexpr auto moduleName = "__BML_ApiSpellingTest";
    if (engine->GetModule(moduleName))
        return false;
    auto *module = engine->GetModule(moduleName, asGM_CREATE_IF_NOT_EXISTS);
    if (!module)
        return false;
    auto compile = [&](const std::string &source, int expected) {
        asIScriptFunction *fn = nullptr;
        const auto result = module->CompileFunction(moduleName, source.c_str(), 0, 0, &fn);
        if (fn)
            fn->Release();
        if (result != expected)
            logger->Error("Expected compiler status %d, got %d for %s", expected, result, source.c_str());
        return result == expected;
    };
    bool ok = compile("void oldFactory() { auto b = BML::Behavior::Find(\"Per Second\"); }", asERROR) &&
              compile("void oldStream() { BML::Events::Stream@ s; BML::Events::Open(s); }", asERROR);
    auto property = [&](std::string type, std::string name) {
        auto *info = engine->GetTypeInfoByDecl(("BML::" + type).c_str());
        auto read = "bool check(const BML::" + type + (type == "ModContext" ? " &in" : "@") +
                    " obj) { return obj." + name;
        return info && info->GetMethodByDecl(("bool " + name + "() const").c_str()) &&
               compile(read + "; }", asSUCCESS) && compile(read + "(); }", asERROR);
    };
    for (auto *name : {"InputHook", "Config", "ConfigProperty", "Logger", "TimerRef"})
        ok &= property(name, "IsValid");
    ok &= property("ModContext", "HasContext");
    ok &= property("ModContext", "IsReloading");
    ok &= property("StateBag", "IsReloadState");
    module->Discard();
    return ok;
}

inline bool DumpScriptApi(CKContext *context, const wchar_t *path, ILogger *logger) {
    auto module = GetModuleHandleW(L"AngelScript.dll");
    if (!module)
        return false;
    const auto get = reinterpret_cast<decltype(&CKGetAngelScript)>(
        GetProcAddress(module, "CKGetAngelScript"));
    const auto version = reinterpret_cast<decltype(&CKAngelScriptGetVersion)>(
        GetProcAddress(module, "CKAngelScriptGetVersion"));
    const auto borrow = reinterpret_cast<decltype(&CKAngelScriptBorrowEngine)>(
        GetProcAddress(module, "CKAngelScriptBorrowEngine"));
    auto *manager = get ? get(context) : nullptr;
    CKAngelScriptResult result{};
    result.Size = sizeof(result);
    asIScriptEngine *engine = nullptr;
    auto *runtimeVersion = manager && version ? version(manager) : nullptr;
    if (!runtimeVersion || std::string_view(runtimeVersion) != ANGELSCRIPT_VERSION_STRING ||
        !borrow || borrow(manager, &engine, &result) != CKAS_OK || !engine)
        return false;
    if (!CheckScriptSpellings(engine, logger))
        return false;
    std::ofstream file(path, std::ios::binary);
    file << DumpBmlScriptApiFromEngine(engine);
    file.close();
    return file.good();
}
#endif
