#include "AngelScript/Bindings/ScriptBindingsCore.h"

#include <cstdint>
#include <exception>
#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include "AngelScript/Bindings/ScriptBindingContext.h"
#include "AngelScript/Bindings/ScriptBindingHelpers.h"
#include "AngelScript/Bindings/ScriptBindingsCommands.h"
#include "AngelScript/Bindings/ScriptBindingsConfig.h"
#include "AngelScript/Bindings/ScriptBindingsDataShare.h"
#include "AngelScript/Bindings/ScriptBindingsEngine.h"
#include "AngelScript/Bindings/ScriptBindingsEvents.h"
#include "AngelScript/Bindings/ScriptBindingsGameplay.h"
#include "AngelScript/Bindings/ScriptBindingsInput.h"
#include "AngelScript/Bindings/ScriptBindingsTimers.h"
#include "AngelScript/Bindings/ScriptBindingsUi.h"
#include "AngelScript/ScriptApiSurface.h"
#include "AngelScript/ScriptBehavior.h"
#include "AngelScript/ScriptCallbackEvents.h"
#include "AngelScript/ScriptMod.h"
#include "AngelScript/ScriptModContextView.h"
#include "AngelScript/ScriptRuntimeScope.h"
#include "AngelScript/ScriptStateBag.h"
#include "AngelScript/ScriptStringInterop.h"
#include "Api/ModApi.h"
#include "BML/BML.h"
#include "BML/Log.hpp"
#include "BML/Mods.hpp"
#include "BML/Resources.hpp"
#include "Loader/ModContext.h"
#include "Loader/ModDefinitionValidation.h"
#include "UI/GameFontCatalog.h"

namespace BML {
namespace {

using Bindings::GetEnumField;
using Bindings::GetField;
using Bindings::NativeContext;
using Bindings::PublishResult;
using Bindings::RegisterRefMethods;
using Bindings::RegisterValueMethods;
using Bindings::RegisterValueType;
using Bindings::ScriptSnapshotList;

std::string CopyAndFree(char *value) {
    if (!value)
        return {};
    std::string result(value);
    BML_FreeString(value);
    return result;
}

std::string GetVersion() { return BML_VERSION; }
int GetVersionMajor() { return BML_MAJOR_VERSION; }
int GetVersionMinor() { return BML_MINOR_VERSION; }
int GetVersionPatch() { return BML_PATCH_VERSION; }

bool IsValidModVersion(const std::string &version) {
    return ModVersion::Parse(version).has_value();
}

bool CompareModVersion(const std::string &left, const std::string &right, int &order) {
    order = 0;
    const auto leftVersion = ModVersion::Parse(left);
    const auto rightVersion = ModVersion::Parse(right);
    if (!leftVersion || !rightVersion)
        return false;
    const auto comparison = leftVersion->ComparePrecedence(*rightVersion);
    order = comparison < 0 ? -1 : (comparison > 0 ? 1 : 0);
    return true;
}

bool MeetsModVersionFn(const std::string &version, const std::string &minimum) {
    const auto provided = ModVersion::Parse(version);
    return provided && MeetsModVersion(*provided, minimum);
}

std::string GetErrorString(int errorCode) {
    const char *message = BML_GetErrorString(errorCode);
    return message ? std::string(message) : std::string();
}

std::string GetGameEventName(int event) {
    return GetScriptGameEventName(event);
}

bool PathExistsUtf8(const std::string &path) { return BML_PathExistsUtf8(path.c_str()) != 0; }
bool FileExistsUtf8(const std::string &path) { return BML_FileExistsUtf8(path.c_str()) != 0; }
bool DirectoryExistsUtf8(const std::string &path) {
    return BML_DirectoryExistsUtf8(path.c_str()) != 0;
}
bool IsPathValidUtf8(const std::string &path) { return BML_IsPathValidUtf8(path.c_str()) != 0; }
bool IsAbsolutePathUtf8(const std::string &path) {
    return BML_IsAbsolutePathUtf8(path.c_str()) != 0;
}
bool IsRelativePathUtf8(const std::string &path) {
    return BML_IsRelativePathUtf8(path.c_str()) != 0;
}
std::string CombinePathUtf8(const std::string &left, const std::string &right) {
    return CopyAndFree(BML_CombinePathUtf8(left.c_str(), right.c_str()));
}
std::string NormalizePathUtf8(const std::string &path) {
    return CopyAndFree(BML_NormalizePathUtf8(path.c_str()));
}
std::string GetFileNameUtf8(const std::string &path) {
    return CopyAndFree(BML_GetFileNameUtf8(path.c_str()));
}
std::string GetExtensionUtf8(const std::string &path) {
    return CopyAndFree(BML_GetExtensionUtf8(path.c_str()));
}
std::string RemoveExtensionUtf8(const std::string &path) {
    return CopyAndFree(BML_RemoveExtensionUtf8(path.c_str()));
}

ScriptModContextView *CreateInvalidModContext() {
    auto *view = new (std::nothrow) ScriptModContextView();
    if (!view)
        ScriptStringInterop::RaiseActiveException("Out of memory creating BML::Context.");
    return view;
}

void ReleaseModContext(ScriptModContextView *view) {
    delete view;
}

ScriptModContextView &AssignModContext(const ScriptModContextView &other,
                                       ScriptModContextView *self) {
    *self = other;
    return *self;
}

bool ContextValid(const ScriptModContextView *view) {
    return view && ScriptRuntimeAccess(view->RuntimeScope()).Code() == BML_OK;
}

template <class T, ScriptViewHolder<T> ScriptRuntimeScope::*Member>
T *ContextService(const ScriptModContextView *view) {
    if (!view)
        return nullptr;
    ScriptRuntimeAccess access(*view);
    if (access.Code() != BML_OK)
        return nullptr;
    return (access.Scope().get()->*Member).Retain();
}

ScriptDataShareView *ContextDataShare(const ScriptModContextView *view, const std::string &scope) {
    if (!view)
        return nullptr;
    ScriptRuntimeAccess access(*view);
    return CreateScriptDataShareView(
        access.Code() == BML_OK ? access.Scope() : view->RuntimeScope().lock(), scope);
}

bool AuthorizeStateBagAccess(const ScriptStateBag *bag) noexcept {
    if (!bag) {
        ScriptStringInterop::RaiseActiveException("StateBag handle is null.");
        return false;
    }
    const ScriptMod *caller = ScriptModRuntime::GetCurrentScriptMod();
    const ScriptModReloadPhase phase =
        caller ? caller->GetReloadPhase() : ScriptModReloadPhase::None;
    if (!bag->IsAuthorizedFor(caller, phase)) {
        ScriptStringInterop::RaiseActiveException(
            "StateBag access is only permitted for its owning script mod during "
            "SaveState, MigrateState, or RestoreState on the game thread.");
        return false;
    }
    return true;
}

bool StateBagHas(const ScriptStateBag *bag, const std::string &key) {
    return AuthorizeStateBagAccess(bag) ? bag->Has(key) : false;
}
bool StateBagRemove(ScriptStateBag *bag, const std::string &key) {
    return AuthorizeStateBagAccess(bag) ? bag->Remove(key) : false;
}
void StateBagClear(ScriptStateBag *bag) {
    if (AuthorizeStateBagAccess(bag))
        bag->Clear();
}
int StateBagGetCount(const ScriptStateBag *bag) {
    return AuthorizeStateBagAccess(bag) ? bag->GetCount() : 0;
}
bool StateBagIsReloadState(const ScriptStateBag *bag) {
    return AuthorizeStateBagAccess(bag) && bag->IsReloadState();
}
std::string StateBagGetKey(const ScriptStateBag *bag, int index) {
    return AuthorizeStateBagAccess(bag) ? bag->GetKey(index) : std::string();
}
ScriptStateValueType StateBagGetType(const ScriptStateBag *bag, const std::string &key) {
    return AuthorizeStateBagAccess(bag) ? bag->GetType(key) : ScriptStateValueType::Empty;
}
void StateBagSetBool(ScriptStateBag *bag, const std::string &key, bool value) {
    if (AuthorizeStateBagAccess(bag))
        bag->SetBool(key, value);
}
bool StateBagGetBool(const ScriptStateBag *bag, const std::string &key, bool defaultValue) {
    return AuthorizeStateBagAccess(bag) ? bag->GetBool(key, defaultValue) : defaultValue;
}
void StateBagSetInt(ScriptStateBag *bag, const std::string &key, int value) {
    if (AuthorizeStateBagAccess(bag))
        bag->SetInt(key, value);
}
int StateBagGetInt(const ScriptStateBag *bag, const std::string &key, int defaultValue) {
    return AuthorizeStateBagAccess(bag) ? bag->GetInt(key, defaultValue) : defaultValue;
}
void StateBagSetFloat(ScriptStateBag *bag, const std::string &key, float value) {
    if (AuthorizeStateBagAccess(bag))
        bag->SetFloat(key, value);
}
float StateBagGetFloat(const ScriptStateBag *bag, const std::string &key, float defaultValue) {
    return AuthorizeStateBagAccess(bag) ? bag->GetFloat(key, defaultValue) : defaultValue;
}
void StateBagSetString(ScriptStateBag *bag, const std::string &key, const std::string &value) {
    if (AuthorizeStateBagAccess(bag))
        bag->SetString(key, value);
}
std::string StateBagGetString(const ScriptStateBag *bag, const std::string &key,
                              const std::string &defaultValue) {
    return AuthorizeStateBagAccess(bag) ? bag->GetString(key, defaultValue) : defaultValue;
}

bool ObjectIsNull(const BML_ObjectRef *value) {
    return !value || value->Domain == 0;
}

int DependencyAt(const Mod::Definition *definition, unsigned index, Mod::Dependency &out) try {
    if (index >= definition->Dependencies.size())
        return BML_ERROR_NOT_FOUND;
    out = definition->Dependencies[index];
    return BML_OK;
} catch (const std::bad_alloc &) {
    return BML_ERROR_OUT_OF_MEMORY;
} catch (...) {
    return BML_ERROR_FAIL;
}

unsigned DependencyCount(const Mod::Definition *definition) {
    return static_cast<unsigned>(definition->Dependencies.size());
}

class ModRef final : public ScriptView {
public:
    using ScriptView::ScriptView;
    Mod::View Mod;
    int Read(Mod::Info &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? PublishResult(Mod.Read(), out) : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    bool IsValid() const {
        Mod::Info info;
        return Read(info) == BML_OK;
    }
    int CheckDependencies(bool &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto result = Mod.Read();
        if (!result)
            return result.Code();
        auto *record = access.Context().GetModLoader().ResolveModHandle(result.Value().Handle);
        if (!record)
            return BML_ERROR_INVALID_HANDLE;
        out = access.Context().GetModLoader().CheckDependencies(record) != 0;
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

inline constexpr char kModListOutOfBoundsMessage[] = "ModList index out of bounds.";
using ScriptModList = ScriptSnapshotList<Mod::Info, kModListOutOfBoundsMessage>;

struct FontEnumEntry {
    const char *Name;
    int Value;
    const char *DiagnosticName;
};

const FontEnumEntry kFontTypes[] = {
    {"FONT_NONE", static_cast<int>(GameFont::None), "BML::FONT_NONE"},
    {"FONT_GAME_NORMAL", static_cast<int>(GameFont::Normal), "BML::FONT_GAME_NORMAL"},
    {"FONT_GAME_LARGE", static_cast<int>(GameFont::Large), "BML::FONT_GAME_LARGE"},
    {"FONT_GAME_SMALL", static_cast<int>(GameFont::Small), "BML::FONT_GAME_SMALL"},
    {"FONT_GAME_SMALL_GRAY", static_cast<int>(GameFont::SmallGray), "BML::FONT_GAME_SMALL_GRAY"},
    {"FONT_GAME_HUGE", static_cast<int>(GameFont::Huge), "BML::FONT_GAME_HUGE"},
    {"FONT_CREDITS_SMALL", static_cast<int>(GameFont::CreditsSmall), "BML::FONT_CREDITS_SMALL"},
    {"FONT_CREDITS_BIG", static_cast<int>(GameFont::CreditsBig), "BML::FONT_CREDITS_BIG"},
};

} // namespace

class ScriptLogView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    void Info(const std::string &message) const noexcept { LogMessage(BML_LOG_INFO, message); }
    void Warn(const std::string &message) const noexcept { LogMessage(BML_LOG_WARN, message); }
    void Error(const std::string &message) const noexcept { LogMessage(BML_LOG_ERROR, message); }

private:
    void LogMessage(uint32_t level, const std::string &message) const noexcept {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK || !BML::Detail::IsText(message))
            return;
        (void)Api::ModContextInterface().Log(access.Handle(), level, message.data(),
                                             message.size());
    }
};

class ScriptModsView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    std::string Id() const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return {};
        const char *id = access.Owner().GetID();
        return id ? std::string(id) : std::string();
    } catch (...) {
        return {};
    }
    int Owner(ModRef *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto ref = std::make_unique<ModRef>(access.Scope());
        auto result = NativeContext(access).Mods().Owner();
        if (!result)
            return result.Code();
        ref->Mod = result.Value();
        out = ref.release();
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Self(Mod::Info &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK ? PublishResult(NativeContext(access).Mods().Self(), out)
                                       : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int CheckDependencies(bool &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? PublishResult(NativeContext(access).Mods().CheckDependencies(), out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Find(const std::string &id, ModRef *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto ref = std::make_unique<ModRef>(access.Scope());
        auto result = NativeContext(access).Mods().Find(id);
        if (!result)
            return result.Code();
        ref->Mod = result.Value();
        out = ref.release();
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int List(ScriptModList *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto result = NativeContext(access).Mods().List();
        if (!result)
            return result.Code();
        out = new (std::nothrow) ScriptModList(std::move(result.Value()));
        return out ? BML_OK : BML_ERROR_OUT_OF_MEMORY;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

class ScriptResourcesView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    int GetDirectory(uint32_t directory, std::string &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? PublishResult(
                         NativeContext(access).Resources().Directory(
                             static_cast<Directory>(directory)),
                         out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int GetPath(const std::string &path, std::string &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? PublishResult(NativeContext(access).Resources().Path(path), out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Exists(const std::string &path, bool &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? PublishResult(NativeContext(access).Resources().Exists(path), out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadBytes(const std::string &path, void *array) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto bytes = NativeContext(access).Resources().ReadBytes(path);
        if (!bytes)
            return bytes.Code();
        return WriteScriptByteArray(access.Context().GetScriptExtensionState(), array,
                                    bytes.Value());
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadText(const std::string &path, std::string &out) const try {
        ScriptRuntimeAccess access(Ticket);
        return access.Code() == BML_OK
                   ? PublishResult(NativeContext(access).Resources().ReadText(path), out)
                   : access.Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

ScriptLogView *AttachScriptLogView(ScriptRuntimeScope &scope,
                                   const std::shared_ptr<ScriptRuntimeScope> &self) {
    return Bindings::AttachOwnedView(scope, self, &ScriptRuntimeScope::Log);
}

ScriptModsView *AttachScriptModsView(ScriptRuntimeScope &scope,
                                     const std::shared_ptr<ScriptRuntimeScope> &self) {
    return Bindings::AttachOwnedView(scope, self, &ScriptRuntimeScope::Mods);
}

ScriptResourcesView *AttachScriptResourcesView(ScriptRuntimeScope &scope,
                                               const std::shared_ptr<ScriptRuntimeScope> &self) {
    return Bindings::AttachOwnedView(scope, self, &ScriptRuntimeScope::Resources);
}

bool BindScriptRuntime(ScriptMod &owner,
                       std::shared_ptr<ScriptRuntimeScope> &scope,
                       bool staged) {
    if (!RetireScriptRuntime(scope))
        return false;
    ModContext *host = owner.GetModContext();
    if (!host)
        return false;
    auto &loader = host->GetModLoader();
    BML_ModContextHandle issuedContext = 0;
    try {
        auto state = std::make_shared<ScriptRuntimeScope>();
        state->Owner = loader.GetModGeneration(&owner.Registration());
        if (state->Owner == 0)
            return false;
        issuedContext = loader.IssueModContext(
            &owner.Registration(), staged ? OwnerAdmission::Staging : OwnerAdmission::Active);
        if (issuedContext == 0)
            return false;
        state->Context = issuedContext;

        AttachScriptLogView(*state, state);
        AttachScriptConfigView(*state, state);
        AttachScriptInputView(*state, state);
        AttachScriptEventsView(*state, state);
        AttachScriptTimersView(*state, state);
        AttachScriptCommandsView(*state, state);
        AttachScriptHudView(*state, state);
        AttachScriptMenuView(*state, state);
        AttachScriptGameplayView(*state, state);
        AttachScriptSceneView(*state, state);
        AttachScriptSpeedrunView(*state, state);
        AttachScriptTimeView(*state, state);
        AttachScriptModsView(*state, state);
        AttachScriptResourcesView(*state, state);
        AttachScriptEngineView(*state, state);
        AttachScriptPhysicsView(*state, state);
        AttachScriptTextView(*state, state);
        AttachScriptBehaviorView(*state, state);

        owner.BorrowContextView()->BindRuntime(state, state->Owner);
        scope = std::move(state);
        return true;
    } catch (const std::exception &) {
        if (issuedContext != 0)
            (void)loader.RetireModContext(issuedContext);
        return false;
    } catch (...) {
        if (issuedContext != 0)
            (void)loader.RetireModContext(issuedContext);
        return false;
    }
}

bool CheckScriptApiRegistrationSurface(ScriptRegistrationContext &reg) {
    for (const ScriptCallbackDescriptor &callback : ScriptApiSurface::Callbacks()) {
        if (!reg.CheckSurfaceText("callback name", nullptr, callback.Name) ||
            !reg.CheckSurfaceText("callback declaration", callback.Name, callback.Declaration) ||
            !reg.CheckSurfaceText("callback diagnostic", callback.Name, callback.FailurePrefix)) {
            return false;
        }
    }

    for (const ScriptTypedefDescriptor &type : ScriptApiSurface::Typedefs()) {
        if (!reg.CheckSurfaceText("typedef name", nullptr, type.Name) ||
            !reg.CheckSurfaceText("typedef target", type.Name, type.TargetType) ||
            !reg.CheckSurfaceText("typedef declaration", type.Name, type.Declaration)) {
            return false;
        }
    }

    for (const ScriptIntegerConstantDescriptor &constant : ScriptApiSurface::GameEventConstants()) {
        if (!reg.CheckSurfaceText("integer constant", nullptr, constant.Declaration))
            return false;
    }

    for (const ScriptEnumDescriptor &enumInfo : ScriptApiSurface::Enums()) {
        if (!reg.CheckSurfaceText("enum name", nullptr, enumInfo.Name) ||
            !reg.CheckSurfaceText("enum declaration", enumInfo.Name, enumInfo.Declaration)) {
            return false;
        }
        for (const ScriptEnumValueDescriptor &value :
             ScriptDescriptorSpan<ScriptEnumValueDescriptor>{enumInfo.Values, enumInfo.ValueCount}) {
            if (!reg.CheckSurfaceText("enum value", enumInfo.Name, value.Name) ||
                !reg.CheckSurfaceText("enum value diagnostic", enumInfo.Name, value.DiagnosticName)) {
                return false;
            }
        }
    }

    for (const ScriptEventTypeDescriptor &eventType : ScriptApiSurface::EventTypes()) {
        if (!reg.CheckSurfaceText("event type name", nullptr, eventType.Name) ||
            !reg.CheckSurfaceText("event type declaration", eventType.Name, eventType.Declaration)) {
            return false;
        }
        for (const ScriptEventMemberDescriptor &member :
             ScriptDescriptorSpan<ScriptEventMemberDescriptor>{eventType.Members,
                                                               eventType.MemberCount}) {
            if (!reg.CheckSurfaceText("event member declaration", eventType.Name,
                                      member.Declaration) ||
                !reg.CheckSurfaceText("event member diagnostic", eventType.Name,
                                      member.DiagnosticName)) {
                return false;
            }
        }
    }

    for (const FontEnumEntry &entry : kFontTypes) {
        if (!reg.CheckSurfaceText("font enum value", "BML::FontType", entry.Name) ||
            !reg.CheckSurfaceText("font enum diagnostic", "BML::FontType", entry.DiagnosticName)) {
            return false;
        }
    }

    return true;
}

int RegisterScriptCoreTypes(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

    for (const ScriptTypedefDescriptor &type : ScriptApiSurface::Typedefs()) {
        BML_AS_REQUIRE(reg, engine->RegisterTypedef(type.Name, type.TargetType), type.Declaration);
    }
    for (const ScriptIntegerConstantDescriptor &constant : ScriptApiSurface::GameEventConstants()) {
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalProperty(constant.Declaration,
                                                      const_cast<int *>(&constant.Value)),
                       constant.Declaration);
    }
    for (const ScriptIntegerConstantDescriptor &constant : ScriptApiSurface::ErrorConstants()) {
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalProperty(constant.Declaration,
                                                      const_cast<int *>(&constant.Value)),
                       constant.Declaration);
    }
    for (const ScriptEnumDescriptor &enumInfo : ScriptApiSurface::Enums()) {
        BML_AS_REQUIRE(reg, engine->RegisterEnum(enumInfo.Name), enumInfo.Declaration);
        for (const ScriptEnumValueDescriptor &value :
             ScriptDescriptorSpan<ScriptEnumValueDescriptor>{enumInfo.Values, enumInfo.ValueCount}) {
            BML_AS_REQUIRE(reg, engine->RegisterEnumValue(enumInfo.Name, value.Name, value.Value),
                           value.DiagnosticName);
        }
    }
    BML_AS_REQUIRE(reg, engine->RegisterEnum("FontType"), "enum FontType");
    for (const FontEnumEntry &entry : kFontTypes) {
        BML_AS_REQUIRE(reg, engine->RegisterEnumValue("FontType", entry.Name, entry.Value),
                       entry.DiagnosticName);
    }

    const int contextType = engine->RegisterObjectType("Context", 0, asOBJ_REF | asOBJ_SCOPED);
    if (!reg.Check(contextType, "class Context"))
        return contextType;
    reg.State().RegisteredContextTypeId = contextType;
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("StateBag", 0, asOBJ_REF), "class StateBag");
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("Log", 0, asOBJ_REF), "class Log");
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("Mods", 0, asOBJ_REF), "class Mods");
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("Resources", 0, asOBJ_REF), "class Resources");
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("ModRef", 0, asOBJ_REF), "class ModRef");
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("ModList", 0, asOBJ_REF), "class ModList");

    if (RegisterValueType<ScriptVxRect>(reg, "VxRect") < 0 ||
        RegisterValueType<BML_Vec2>(reg, "Vec2") < 0 ||
        RegisterValueType<BML_Vec3>(reg, "Vec3") < 0 ||
        RegisterValueType<BML_Mat4>(reg, "Mat4") < 0 ||
        RegisterValueType<BML_ObjectRef>(reg, "ObjectRef") < 0 ||
        RegisterValueType<Mod::Dependency>(reg, "ModDependency") < 0 ||
        RegisterValueType<Mod::Definition>(reg, "ModDefinition") < 0 ||
        RegisterValueType<Mod::Info>(reg, "ModInfo") < 0)
        return asERROR;

    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript core types.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript core types.", asERROR);
}

int RegisterScriptCoreMembers(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    {
        ScopedScriptNamespace ns(engine, "BML");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

        if (RegisterValueMethods<ScriptVxRect>(reg, "VxRect") < 0 ||
            RegisterValueMethods<BML_Vec2>(reg, "Vec2") < 0 ||
            RegisterValueMethods<BML_Vec3>(reg, "Vec3") < 0 ||
            RegisterValueMethods<BML_Mat4>(reg, "Mat4") < 0 ||
            RegisterValueMethods<BML_ObjectRef>(reg, "ObjectRef") < 0 ||
            RegisterValueMethods<Mod::Dependency>(reg, "ModDependency") < 0 ||
            RegisterValueMethods<Mod::Definition>(reg, "ModDefinition") < 0 ||
            RegisterValueMethods<Mod::Info>(reg, "ModInfo") < 0 ||
            RegisterRefMethods<ScriptStateBag>(reg, "StateBag") < 0 ||
            RegisterRefMethods<ScriptLogView>(reg, "Log") < 0 ||
            RegisterRefMethods<ScriptModsView>(reg, "Mods") < 0 ||
            RegisterRefMethods<ScriptResourcesView>(reg, "Resources") < 0 ||
            RegisterRefMethods<ModRef>(reg, "ModRef") < 0 ||
            RegisterRefMethods<ScriptModList>(reg, "ModList") < 0)
            return asERROR;

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectBehaviour("Context", asBEHAVE_FACTORY, "Context@ f()",
                                                       asFUNCTION(CreateInvalidModContext),
                                                       asCALL_CDECL),
                       "Context@ factory");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectBehaviour("Context", asBEHAVE_RELEASE, "void f()",
                                                       asFUNCTION(ReleaseModContext),
                                                       asCALL_CDECL_OBJLAST),
                       "void Context release");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("Context", "Context &opAssign(const Context &in)",
                                                    asFUNCTION(AssignModContext),
                                                    asCALL_CDECL_OBJLAST),
                       "Context::opAssign");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("Context", "bool get_IsReloading() const",
                                                    asMETHOD(ScriptModContextView, IsReloading),
                                                    asCALL_THISCALL),
                       "Context::IsReloading");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("Context", "ReloadPhase get_ReloadPhase() const",
                                                    asMETHOD(ScriptModContextView, GetReloadPhase),
                                                    asCALL_THISCALL),
                       "Context::ReloadPhase");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("Context", "uint get_ReloadAttemptId() const",
                                         asMETHOD(ScriptModContextView, GetReloadAttemptId),
                                         asCALL_THISCALL),
            "Context::ReloadAttemptId");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("Context", "uint get_ModGeneration() const",
                                                    asMETHOD(ScriptModContextView, GetModGeneration),
                                                    asCALL_THISCALL),
                       "Context::ModGeneration");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("Context", "uint get_RuntimeGeneration() const",
                                         asMETHOD(ScriptModContextView, GetRuntimeGeneration),
                                         asCALL_THISCALL),
            "Context::RuntimeGeneration");

#define BML_AS_CORE_PROP(TypeName, CppType, Decl, Field)                                           \
    BML_AS_REQUIRE(reg, engine->RegisterObjectProperty(TypeName, Decl, asOFFSET(CppType, Field)),  \
                   TypeName "::" Decl)
        BML_AS_CORE_PROP("VxRect", ScriptVxRect, "float Left", Left);
        BML_AS_CORE_PROP("VxRect", ScriptVxRect, "float Top", Top);
        BML_AS_CORE_PROP("VxRect", ScriptVxRect, "float Right", Right);
        BML_AS_CORE_PROP("VxRect", ScriptVxRect, "float Bottom", Bottom);
        BML_AS_CORE_PROP("Vec2", BML_Vec2, "float x", x);
        BML_AS_CORE_PROP("Vec2", BML_Vec2, "float y", y);
        BML_AS_CORE_PROP("Vec3", BML_Vec3, "float x", x);
        BML_AS_CORE_PROP("Vec3", BML_Vec3, "float y", y);
        BML_AS_CORE_PROP("Vec3", BML_Vec3, "float z", z);
        BML_AS_CORE_PROP("Mat4", BML_Mat4, "float m00", m00);
        BML_AS_CORE_PROP("Mat4", BML_Mat4, "float m01", m01);
        BML_AS_CORE_PROP("Mat4", BML_Mat4, "float m02", m02);
        BML_AS_CORE_PROP("Mat4", BML_Mat4, "float m03", m03);
        BML_AS_CORE_PROP("Mat4", BML_Mat4, "float m10", m10);
        BML_AS_CORE_PROP("Mat4", BML_Mat4, "float m11", m11);
        BML_AS_CORE_PROP("Mat4", BML_Mat4, "float m12", m12);
        BML_AS_CORE_PROP("Mat4", BML_Mat4, "float m13", m13);
        BML_AS_CORE_PROP("Mat4", BML_Mat4, "float m20", m20);
        BML_AS_CORE_PROP("Mat4", BML_Mat4, "float m21", m21);
        BML_AS_CORE_PROP("Mat4", BML_Mat4, "float m22", m22);
        BML_AS_CORE_PROP("Mat4", BML_Mat4, "float m23", m23);
        BML_AS_CORE_PROP("Mat4", BML_Mat4, "float m30", m30);
        BML_AS_CORE_PROP("Mat4", BML_Mat4, "float m31", m31);
        BML_AS_CORE_PROP("Mat4", BML_Mat4, "float m32", m32);
        BML_AS_CORE_PROP("Mat4", BML_Mat4, "float m33", m33);
#undef BML_AS_CORE_PROP

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "ObjectRef", "uint get_Domain() const",
                           ScriptStringInterop::GenericObjectFirstFunctionPtr<
                               &GetField<BML_ObjectRef, uint32_t, &BML_ObjectRef::Domain>>(),
                           asCALL_GENERIC),
                       "ObjectRef::Domain");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "ObjectRef", "uint get_Slot() const",
                           ScriptStringInterop::GenericObjectFirstFunctionPtr<
                               &GetField<BML_ObjectRef, uint32_t, &BML_ObjectRef::Slot>>(),
                           asCALL_GENERIC),
                       "ObjectRef::Slot");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "ObjectRef", "uint get_Generation() const",
                           ScriptStringInterop::GenericObjectFirstFunctionPtr<
                               &GetField<BML_ObjectRef, uint32_t, &BML_ObjectRef::Generation>>(),
                           asCALL_GENERIC),
                       "ObjectRef::Generation");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "ObjectRef", "bool get_IsNull() const",
                           BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&ObjectIsNull), asCALL_GENERIC),
                       "ObjectRef::IsNull");

        // StateBag (host-issued only; no script factory; owner/phase/thread authorized).
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("StateBag", "bool Has(const string &in key) const",
                                                    BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&StateBagHas),
                                                    asCALL_GENERIC),
                       "StateBag::Has");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("StateBag", "bool Remove(const string &in key)",
                                                    BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&StateBagRemove),
                                                    asCALL_GENERIC),
                       "StateBag::Remove");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("StateBag", "void Clear()",
                                                    BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&StateBagClear),
                                                    asCALL_GENERIC),
                       "StateBag::Clear");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("StateBag", "int get_Count() const",
                                                    BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&StateBagGetCount),
                                                    asCALL_GENERIC),
                       "StateBag::get_Count");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("StateBag", "int GetCount() const",
                                                    BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&StateBagGetCount),
                                                    asCALL_GENERIC),
                       "StateBag::GetCount");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("StateBag", "bool get_IsReloadState() const",
                                                    BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&StateBagIsReloadState),
                                                    asCALL_GENERIC),
                       "StateBag::get_IsReloadState");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("StateBag", "bool IsReloadState() const",
                                                    BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&StateBagIsReloadState),
                                                    asCALL_GENERIC),
                       "StateBag::IsReloadState");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("StateBag", "string GetKey(int index) const",
                                                    BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&StateBagGetKey),
                                                    asCALL_GENERIC),
                       "StateBag::GetKey");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("StateBag",
                                         "StateValueType GetType(const string &in key) const",
                                         BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&StateBagGetType),
                                         asCALL_GENERIC),
            "StateBag::GetType");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("StateBag",
                                         "void SetBool(const string &in key, bool value)",
                                         BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&StateBagSetBool),
                                         asCALL_GENERIC),
            "StateBag::SetBool");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "StateBag", "bool GetBool(const string &in key, bool defaultValue = false) const",
                BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&StateBagGetBool), asCALL_GENERIC),
            "StateBag::GetBool");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("StateBag", "void SetInt(const string &in key, int value)",
                                         BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&StateBagSetInt),
                                         asCALL_GENERIC),
            "StateBag::SetInt");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "StateBag", "int GetInt(const string &in key, int defaultValue = 0) const",
                BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&StateBagGetInt), asCALL_GENERIC),
            "StateBag::GetInt");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("StateBag",
                                         "void SetFloat(const string &in key, float value)",
                                         BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&StateBagSetFloat),
                                         asCALL_GENERIC),
            "StateBag::SetFloat");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "StateBag", "float GetFloat(const string &in key, float defaultValue = 0.0f) const",
                BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&StateBagGetFloat), asCALL_GENERIC),
            "StateBag::GetFloat");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "StateBag", "void SetString(const string &in key, const string &in value)",
                BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&StateBagSetString), asCALL_GENERIC),
            "StateBag::SetString");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "StateBag",
                "string GetString(const string &in key, const string &in defaultValue = \"\") const",
                BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&StateBagGetString), asCALL_GENERIC),
            "StateBag::GetString");

        // ModDependency / ModDefinition / ModInfo / ModRef / ModList
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "ModDependency", "string get_Id() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Dependency, std::string, &Mod::Dependency::Id>>(),
                asCALL_GENERIC),
            "ModDependency::Id");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "ModDependency", "string get_MinimumVersion() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Dependency, std::string, &Mod::Dependency::MinimumVersion>>(),
                asCALL_GENERIC),
            "ModDependency::MinimumVersion");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "ModDependency", "bool get_Optional() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Dependency, bool, &Mod::Dependency::Optional>>(),
                asCALL_GENERIC),
            "ModDependency::Optional");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "ModDefinition", "string get_Id() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Definition, std::string, &Mod::Definition::Id>>(),
                asCALL_GENERIC),
            "ModDefinition::Id");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "ModDefinition", "string get_Name() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Definition, std::string, &Mod::Definition::Name>>(),
                asCALL_GENERIC),
            "ModDefinition::Name");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "ModDefinition", "string get_Version() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Definition, std::string, &Mod::Definition::Version>>(),
                asCALL_GENERIC),
            "ModDefinition::Version");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "ModDefinition", "string get_Author() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Definition, std::string, &Mod::Definition::Author>>(),
                asCALL_GENERIC),
            "ModDefinition::Author");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "ModDefinition", "string get_Description() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Definition, std::string, &Mod::Definition::Description>>(),
                asCALL_GENERIC),
            "ModDefinition::Description");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "ModDefinition", "string get_MinimumLoaderVersion() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Definition, std::string, &Mod::Definition::MinimumLoaderVersion>>(),
                asCALL_GENERIC),
            "ModDefinition::MinimumLoaderVersion");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "ModDefinition", "uint get_DependencyCount() const",
                           BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&DependencyCount), asCALL_GENERIC),
                       "ModDefinition::DependencyCount");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "ModDefinition",
                           "int ReadDependency(uint index, ModDependency &out dependency) const",
                           BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&DependencyAt), asCALL_GENERIC),
                       "ModDefinition::ReadDependency");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("ModInfo", "uint64 get_Handle() const",
                                         ScriptStringInterop::GenericObjectFirstFunctionPtr<
                                             &GetField<Mod::Info, uint64_t, &Mod::Info::Handle>>(),
                                         asCALL_GENERIC),
            "ModInfo::Handle");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("ModInfo", "ModKind get_Kind() const",
                                         ScriptStringInterop::GenericObjectFirstFunctionPtr<
                                             &GetEnumField<Mod::Info, ModKind, &Mod::Info::Kind>>(),
                                         asCALL_GENERIC),
            "ModInfo::Kind");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "ModInfo", "ModState get_State() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetEnumField<Mod::Info, ModState, &Mod::Info::State>>(),
                asCALL_GENERIC),
            "ModInfo::State");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "ModInfo", "ModDefinition get_Definition() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Info, Mod::Definition, &Mod::Info::Definition>>(),
                asCALL_GENERIC),
            "ModInfo::Definition");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "ModInfo", "string get_Diagnostic() const",
                ScriptStringInterop::GenericObjectFirstFunctionPtr<
                    &GetField<Mod::Info, std::string, &Mod::Info::Diagnostic>>(),
                asCALL_GENERIC),
            "ModInfo::Diagnostic");

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ModRef", "bool IsValid() const",
                                                    BML_AS_GENERIC_METHOD(&ModRef::IsValid),
                                                    asCALL_GENERIC),
                       "ModRef::IsValid");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ModRef", "int Read(ModInfo &out info) const",
                                                    BML_AS_GENERIC_METHOD(&ModRef::Read),
                                                    asCALL_GENERIC),
                       "ModRef::Read");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("ModRef", "int CheckDependencies(bool &out satisfied) const",
                                         BML_AS_GENERIC_METHOD(&ModRef::CheckDependencies),
                                         asCALL_GENERIC),
            "ModRef::CheckDependencies");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ModList", "uint get_Length() const",
                                                    BML_AS_GENERIC_METHOD(&ScriptModList::Length),
                                                    asCALL_GENERIC),
                       "ModList::Length");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ModList", "bool get_IsEmpty() const",
                                                    BML_AS_GENERIC_METHOD(&ScriptModList::IsEmpty),
                                                    asCALL_GENERIC),
                       "ModList::IsEmpty");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ModList", "int Get(uint index, ModInfo &out mod) const",
                                                    BML_AS_GENERIC_METHOD(&ScriptModList::Get),
                                                    asCALL_GENERIC),
                       "ModList::Get");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ModList", "ModInfo opIndex(uint index) const",
                                                    BML_AS_GENERIC_METHOD(&ScriptModList::OpIndex),
                                                    asCALL_GENERIC),
                       "ModList::opIndex");

        // Log / Mods / Resources views
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("Log", "bool IsValid() const",
                                                    BML_AS_GENERIC_METHOD(&ScriptLogView::IsValid),
                                                    asCALL_GENERIC),
                       "Log::IsValid");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("Log", "void Info(const string &in message) const",
                                                    BML_AS_GENERIC_METHOD(&ScriptLogView::Info),
                                                    asCALL_GENERIC),
                       "Log::Info");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("Log", "void Warn(const string &in message) const",
                                                    BML_AS_GENERIC_METHOD(&ScriptLogView::Warn),
                                                    asCALL_GENERIC),
                       "Log::Warn");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("Log", "void Error(const string &in message) const",
                                                    BML_AS_GENERIC_METHOD(&ScriptLogView::Error),
                                                    asCALL_GENERIC),
                       "Log::Error");

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("Mods", "bool IsValid() const",
                                                    BML_AS_GENERIC_METHOD(&ScriptModsView::IsValid),
                                                    asCALL_GENERIC),
                       "Mods::IsValid");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("Mods", "string Id() const",
                                                    BML_AS_GENERIC_METHOD(&ScriptModsView::Id),
                                                    asCALL_GENERIC),
                       "Mods::Id");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("Mods", "int Owner(ModRef@ &out mod) const",
                                                    BML_AS_GENERIC_METHOD(&ScriptModsView::Owner),
                                                    asCALL_GENERIC),
                       "Mods::Owner");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("Mods", "int Self(ModInfo &out info) const",
                                                    BML_AS_GENERIC_METHOD(&ScriptModsView::Self),
                                                    asCALL_GENERIC),
                       "Mods::Self");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("Mods", "int CheckDependencies(bool &out satisfied) const",
                                         BML_AS_GENERIC_METHOD(&ScriptModsView::CheckDependencies),
                                         asCALL_GENERIC),
            "Mods::CheckDependencies");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("Mods", "int Find(const string &in id, ModRef@ &out mod) const",
                                         BML_AS_GENERIC_METHOD(&ScriptModsView::Find),
                                         asCALL_GENERIC),
            "Mods::Find");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("Mods", "int List(ModList@ &out mods) const",
                                                    BML_AS_GENERIC_METHOD(&ScriptModsView::List),
                                                    asCALL_GENERIC),
                       "Mods::List");

        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("Resources", "bool IsValid() const",
                                         BML_AS_GENERIC_METHOD(&ScriptResourcesView::IsValid),
                                         asCALL_GENERIC),
            "Resources::IsValid");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "Resources", "int GetDirectory(DirectoryType directory, string &out path) const",
                BML_AS_GENERIC_METHOD(&ScriptResourcesView::GetDirectory), asCALL_GENERIC),
            "Resources::GetDirectory");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "Resources", "int GetPath(const string &in path, string &out absolutePath) const",
                BML_AS_GENERIC_METHOD(&ScriptResourcesView::GetPath), asCALL_GENERIC),
            "Resources::GetPath");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod("Resources",
                                         "int Exists(const string &in path, bool &out exists) const",
                                         BML_AS_GENERIC_METHOD(&ScriptResourcesView::Exists),
                                         asCALL_GENERIC),
            "Resources::Exists");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "Resources", "int ReadBytes(const string &in path, array<uint8> &out bytes) const",
                BML_AS_GENERIC_METHOD(&ScriptResourcesView::ReadBytes), asCALL_GENERIC),
            "Resources::ReadBytes");
        BML_AS_REQUIRE(
            reg,
            engine->RegisterObjectMethod(
                "Resources", "int ReadText(const string &in path, string &out text) const",
                BML_AS_GENERIC_METHOD(&ScriptResourcesView::ReadText), asCALL_GENERIC),
            "Resources::ReadText");

        // Stateless BML globals (no BorrowCurrentContext).
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("string GetVersion()",
                                                      BML_AS_GENERIC_FUNCTION(&GetVersion),
                                                      asCALL_GENERIC),
                       "BML::GetVersion");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("int GetVersionMajor()",
                                                      asFUNCTION(GetVersionMajor), asCALL_CDECL),
                       "BML::GetVersionMajor");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("int GetVersionMinor()",
                                                      asFUNCTION(GetVersionMinor), asCALL_CDECL),
                       "BML::GetVersionMinor");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("int GetVersionPatch()",
                                                      asFUNCTION(GetVersionPatch), asCALL_CDECL),
                       "BML::GetVersionPatch");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction(
                           "bool IsValidModVersion(const string &in version)",
                           BML_AS_GENERIC_FUNCTION(&IsValidModVersion), asCALL_GENERIC),
                       "BML::IsValidModVersion");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction(
                           "bool CompareModVersion(const string &in left, const string &in right, int &out order)",
                           BML_AS_GENERIC_FUNCTION(&CompareModVersion), asCALL_GENERIC),
                       "BML::CompareModVersion");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction(
                           "bool MeetsModVersion(const string &in version, const string &in minimum)",
                           BML_AS_GENERIC_FUNCTION(&MeetsModVersionFn), asCALL_GENERIC),
                       "BML::MeetsModVersion");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("string GetErrorString(int errorCode)",
                                                      BML_AS_GENERIC_FUNCTION(&GetErrorString),
                                                      asCALL_GENERIC),
                       "BML::GetErrorString");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("string GetGameEventName(GameEvent event)",
                                                      BML_AS_GENERIC_FUNCTION(&GetGameEventName),
                                                      asCALL_GENERIC),
                       "BML::GetGameEventName");
    }

    {
        ScopedScriptNamespace ns(engine, "BML::Path");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML::Path");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("bool Exists(const string &in path)",
                                                      BML_AS_GENERIC_FUNCTION(&PathExistsUtf8),
                                                      asCALL_GENERIC),
                       "BML::Path::Exists");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("bool IsFile(const string &in path)",
                                                      BML_AS_GENERIC_FUNCTION(&FileExistsUtf8),
                                                      asCALL_GENERIC),
                       "BML::Path::IsFile");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("bool IsDirectory(const string &in path)",
                                                      BML_AS_GENERIC_FUNCTION(&DirectoryExistsUtf8),
                                                      asCALL_GENERIC),
                       "BML::Path::IsDirectory");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("bool IsValid(const string &in path)",
                                                      BML_AS_GENERIC_FUNCTION(&IsPathValidUtf8),
                                                      asCALL_GENERIC),
                       "BML::Path::IsValid");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("bool IsAbsolute(const string &in path)",
                                                      BML_AS_GENERIC_FUNCTION(&IsAbsolutePathUtf8),
                                                      asCALL_GENERIC),
                       "BML::Path::IsAbsolute");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("bool IsRelative(const string &in path)",
                                                      BML_AS_GENERIC_FUNCTION(&IsRelativePathUtf8),
                                                      asCALL_GENERIC),
                       "BML::Path::IsRelative");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction(
                           "string Combine(const string &in left, const string &in right)",
                           BML_AS_GENERIC_FUNCTION(&CombinePathUtf8), asCALL_GENERIC),
                       "BML::Path::Combine");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("string Normalize(const string &in path)",
                                                      BML_AS_GENERIC_FUNCTION(&NormalizePathUtf8),
                                                      asCALL_GENERIC),
                       "BML::Path::Normalize");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("string FileName(const string &in path)",
                                                      BML_AS_GENERIC_FUNCTION(&GetFileNameUtf8),
                                                      asCALL_GENERIC),
                       "BML::Path::FileName");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("string Extension(const string &in path)",
                                                      BML_AS_GENERIC_FUNCTION(&GetExtensionUtf8),
                                                      asCALL_GENERIC),
                       "BML::Path::Extension");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction("string RemoveExtension(const string &in path)",
                                                      BML_AS_GENERIC_FUNCTION(&RemoveExtensionUtf8),
                                                      asCALL_GENERIC),
                       "BML::Path::RemoveExtension");
    }

    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript core members.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript core members.", asERROR);
}

int RegisterScriptContextAccessors(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("Context", "bool IsValid() const",
                                                BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&ContextValid),
                                                asCALL_GENERIC),
                   "Context::IsValid");

#define BML_AS_CTX_SERVICE(Decl, ViewType, Field, Diag)                                            \
    BML_AS_REQUIRE(reg,                                                                            \
                   engine->RegisterObjectMethod(                                                   \
                       "Context", Decl,                                                            \
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<                         \
                           &ContextService<ViewType, &ScriptRuntimeScope::Field>>(),               \
                       asCALL_GENERIC),                                                            \
                   Diag)

    BML_AS_CTX_SERVICE("Log@ Log() const", ScriptLogView, Log, "Context::Log");
    BML_AS_CTX_SERVICE("Config@ Config() const", ScriptConfigView, Config, "Context::Config");
    BML_AS_CTX_SERVICE("Input@ Input() const", ScriptInputView, Input, "Context::Input");
    BML_AS_CTX_SERVICE("Events@ Events() const", ScriptEventsView, Events, "Context::Events");
    BML_AS_CTX_SERVICE("Timers@ Timers() const", ScriptTimersView, Timers, "Context::Timers");
    BML_AS_CTX_SERVICE("Commands@ Commands() const", ScriptCommandsView, Commands,
                       "Context::Commands");
    BML_AS_CTX_SERVICE("HUD@ HUD() const", ScriptHudView, HUD, "Context::HUD");
    BML_AS_CTX_SERVICE("Menu@ Menu() const", ScriptMenuView, Menu, "Context::Menu");
    BML_AS_CTX_SERVICE("BML::Gameplay::View@ Gameplay() const", ScriptGameplayView, Gameplay,
                       "Context::Gameplay");
    BML_AS_CTX_SERVICE("BML::Scene::View@ Scene() const", ScriptSceneView, Scene, "Context::Scene");
    BML_AS_CTX_SERVICE("BML::Speedrun::View@ Speedrun() const", ScriptSpeedrunView, Speedrun,
                       "Context::Speedrun");
    BML_AS_CTX_SERVICE("BML::Time::View@ Time() const", ScriptTimeView, Time, "Context::Time");
    BML_AS_CTX_SERVICE("Mods@ Mods() const", ScriptModsView, Mods, "Context::Mods");
    BML_AS_CTX_SERVICE("Resources@ Resources() const", ScriptResourcesView, Resources,
                       "Context::Resources");
    BML_AS_CTX_SERVICE("BML::Engine::View@ Engine() const", ScriptEngineView, Engine,
                       "Context::Engine");
    BML_AS_CTX_SERVICE("BML::Physics::View@ Physics() const", ScriptPhysicsView, Physics,
                       "Context::Physics");
    BML_AS_CTX_SERVICE("BML::Text::View@ Text() const", ScriptTextView, Text, "Context::Text");
    BML_AS_CTX_SERVICE("BML::Behavior::Session@ Behavior() const", ScriptBehaviorView, Behavior,
                       "Context::Behavior");
#undef BML_AS_CTX_SERVICE

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Context", "DataShare@ DataShare(const string &in scope = \"\") const",
                       BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&ContextDataShare), asCALL_GENERIC),
                   "Context::DataShare");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript Context accessors.",
                    asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript Context accessors.", asERROR);
}

} // namespace BML
