#include "AngelScript/Bindings/ScriptBindingsCommands.h"

#include <cstdint>
#include <memory>
#include <new>
#include <string>

#include "AngelScript/Bindings/ScriptBindingContext.h"
#include "AngelScript/Bindings/ScriptBindingHelpers.h"
#include "AngelScript/ScriptCommandService.h"
#include "AngelScript/ScriptFunctionSupport.h"
#include "AngelScript/ScriptMod.h"
#include "AngelScript/ScriptRuntimeScope.h"
#include "AngelScript/ScriptStringInterop.h"
#include "Api/ModApi.h"
#include "BML/Command.hpp"
#include "Console/CommandContext.h"
#include "Loader/ModContext.h"
#include "Utils/StringUtils.h"

namespace BML {
namespace {

using Bindings::GetField;
using Bindings::NativeContext;
using Bindings::PublishResult;
using Bindings::RegisterRefMethods;
using Bindings::RegisterValueMethods;
using Bindings::RegisterValueType;

inline constexpr char kCommandListOutOfBoundsMessage[] = "CommandList index out of bounds.";
using ScriptCommandList =
    Bindings::ScriptSnapshotList<CommandContext::CommandInfo, kCommandListOutOfBoundsMessage>;

} // namespace

class ScriptCommandsView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    int Register(const ScriptCommandDefinition &definition, asIScriptFunction *execute,
                 ScriptCommandRef *&out, asIScriptFunction *complete) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (const int admission = access.CheckMutatingAdmission(); admission != BML_OK)
            return admission;
        if (!Api::AcceptsModWork(access.Context(), access.Owner().Registration()))
            return BML_ERROR_FROZEN;
        if (!BML::Detail::IsText(definition.Name) || !BML::Detail::IsText(definition.Alias) ||
            !BML::Detail::IsText(definition.Description) ||
            !BML::Detail::IsText(definition.Usage) || !BML::Detail::IsText(definition.Category) ||
            !utils::IsValidUtf8(definition.Description) || !utils::IsValidUtf8(definition.Usage) ||
            !utils::IsValidUtf8(definition.Category))
            return BML_ERROR_INVALID_PARAMETER;
        if (access.Context().GetCommandContext().HasCommand(definition.Name.c_str()) ||
            (!definition.Alias.empty() &&
             access.Context().GetCommandContext().HasCommand(definition.Alias.c_str())))
            return BML_ERROR_ALREADY_EXISTS;
        return access.Owner().CommandsForAuthoring().Register(definition, execute, complete, out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RegisterNoHandle(const ScriptCommandDefinition &definition, asIScriptFunction *execute,
                         asIScriptFunction *complete) const {
        ScriptCommandRef *out = nullptr;
        const int code = Register(definition, execute, out, complete);
        if (out)
            out->Release();
        return code;
    }
    int RegisterShortWithHandle(const std::string &name, const std::string &description,
                                asIScriptFunction *execute, ScriptCommandRef *&out) const {
        ScriptCommandDefinition definition;
        definition.Name = name;
        definition.Description = description;
        return Register(definition, execute, out, nullptr);
    }
    int RegisterShortNoHandle(const std::string &name, const std::string &description,
                              asIScriptFunction *execute) const {
        ScriptCommandDefinition definition;
        definition.Name = name;
        definition.Description = description;
        return RegisterNoHandle(definition, execute, nullptr);
    }
    int Find(const std::string &name, CommandContext::CommandInfo &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!BML::Detail::IsText(name) || !CommandContext::IsValidCommandAlias(name))
            return BML_ERROR_INVALID_PARAMETER;
        CommandContext::CommandInfo value;
        if (!access.Context().FindCommandInfo(name.c_str(), value))
            return BML_ERROR_NOT_FOUND;
        out = std::move(value);
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int List(ScriptCommandList *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        auto items = access.Context().GetCommandContext().GetCommandSnapshot();
        out = new (std::nothrow) ScriptCommandList(std::move(items));
        return out ? BML_OK : BML_ERROR_OUT_OF_MEMORY;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Execute(const std::string &line, int &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        return PublishResult(NativeContext(access).Commands().Execute(line), out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
};

ScriptCommandsView *AttachScriptCommandsView(ScriptRuntimeScope &scope,
                                             const std::shared_ptr<ScriptRuntimeScope> &self) {
    return Bindings::AttachOwnedView(scope, self, &ScriptRuntimeScope::Commands);
}

int RegisterScriptCommandsTypes(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

    if (RegisterValueType<ScriptCommandDefinition>(reg, "CommandDefinition") < 0)
        return asERROR;
    if (RegisterValueType<CommandContext::CommandInfo>(reg, "CommandInfo") < 0)
        return asERROR;
    if (RegisterValueType<ScriptCommandInvocation>(reg, "CommandCall") < 0)
        return asERROR;
    if (RegisterValueType<ScriptCommandCompletionRequest>(reg, "CommandCompletionRequest") < 0)
        return asERROR;
    if (RegisterValueType<ScriptCommandCompletion>(reg, "CommandCompletion") < 0)
        return asERROR;

    BML_AS_REQUIRE(reg, engine->RegisterObjectType("CommandHandle", 0, asOBJ_REF),
                   "class CommandHandle");
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("CommandList", 0, asOBJ_REF),
                   "class CommandList");
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("Commands", 0, asOBJ_REF), "class Commands");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript command types.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript command types.", asERROR);
}

int RegisterScriptCommandsFuncdefs(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

    BML_AS_REQUIRE(reg, engine->RegisterFuncdef("void CommandAction(const BML::CommandCall &in)"),
                   "funcdef CommandAction");
    BML_AS_REQUIRE(reg, engine->RegisterFuncdef("int CommandHandler(const BML::CommandCall &in)"),
                   "funcdef CommandHandler");
    BML_AS_REQUIRE(reg,
                   engine->RegisterFuncdef(
                       "int CommandComplete(const BML::Context &in, const BML::CommandCompletionRequest &in, "
                       "const BML::CommandCompletion &in)"),
                   "funcdef CommandComplete");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript command funcdefs.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript command funcdefs.", asERROR);
}

int RegisterScriptCommandsMembers(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

    if (RegisterValueMethods<ScriptCommandDefinition>(reg, "CommandDefinition") < 0)
        return asERROR;
    if (RegisterValueMethods<CommandContext::CommandInfo>(reg, "CommandInfo") < 0)
        return asERROR;
    if (RegisterValueMethods<ScriptCommandInvocation>(reg, "CommandCall") < 0)
        return asERROR;
    if (RegisterValueMethods<ScriptCommandCompletionRequest>(reg, "CommandCompletionRequest") < 0)
        return asERROR;
    if (RegisterValueMethods<ScriptCommandCompletion>(reg, "CommandCompletion") < 0)
        return asERROR;

    if (RegisterRefMethods<ScriptCommandRef>(reg, "CommandHandle") < 0)
        return asERROR;
    if (RegisterRefMethods<ScriptCommandList>(reg, "CommandList") < 0)
        return asERROR;
    if (RegisterRefMethods<ScriptCommandsView>(reg, "Commands") < 0)
        return asERROR;

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectProperty("CommandDefinition", "bool Cheat",
                                                  asOFFSET(ScriptCommandDefinition, Cheat)),
                   "CommandDefinition::Cheat");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectProperty("CommandDefinition", "bool Hidden",
                                                  asOFFSET(ScriptCommandDefinition, Hidden)),
                   "CommandDefinition::Hidden");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectProperty("CommandDefinition", "bool Enabled",
                                                  asOFFSET(ScriptCommandDefinition, Enabled)),
                   "CommandDefinition::Enabled");

#define BML_AS_CMD_DEF_STR(Field)                                                                  \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod("CommandDefinition",                          \
                   "string get_" #Field "() const",                                                \
                   BML_AS_STRING_FIELD_GETTER(ScriptCommandDefinition, Field), asCALL_GENERIC),    \
                   "CommandDefinition::get_" #Field);                                              \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod("CommandDefinition",                          \
                   "void set_" #Field "(const string &in value)",                                  \
                   BML_AS_STRING_FIELD_SETTER(ScriptCommandDefinition, Field), asCALL_GENERIC),    \
                   "CommandDefinition::set_" #Field)

    BML_AS_CMD_DEF_STR(Name);
    BML_AS_CMD_DEF_STR(Alias);
    BML_AS_CMD_DEF_STR(Description);
    BML_AS_CMD_DEF_STR(Usage);
    BML_AS_CMD_DEF_STR(Category);
#undef BML_AS_CMD_DEF_STR

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("Commands", "bool IsValid() const",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandsView::IsValid),
                                                asCALL_GENERIC),
                   "Commands::IsValid");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Commands",
                       "int Register(const string &in name, const string &in description, "
                       "CommandAction@+ execute) const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandsView::RegisterShortNoHandle),
                       asCALL_GENERIC),
                   "Commands::Register(short action)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Commands",
                       "int Register(const string &in name, const string &in description, "
                       "CommandAction@+ execute, CommandHandle@ &out command) const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandsView::RegisterShortWithHandle),
                       asCALL_GENERIC),
                   "Commands::Register(short action, handle)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Commands",
                       "int Register(const string &in name, const string &in description, "
                       "CommandHandler@+ execute) const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandsView::RegisterShortNoHandle),
                       asCALL_GENERIC),
                   "Commands::Register(short handler)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Commands",
                       "int Register(const string &in name, const string &in description, "
                       "CommandHandler@+ execute, CommandHandle@ &out command) const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandsView::RegisterShortWithHandle),
                       asCALL_GENERIC),
                   "Commands::Register(short handler, handle)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Commands",
                       "int Register(const CommandDefinition &in definition, CommandAction@+ execute, "
                       "CommandComplete@+ complete = null) const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandsView::RegisterNoHandle), asCALL_GENERIC),
                   "Commands::Register(action)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Commands",
                       "int Register(const CommandDefinition &in definition, CommandAction@+ execute, "
                       "CommandHandle@ &out command, CommandComplete@+ complete = null) const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandsView::Register), asCALL_GENERIC),
                   "Commands::Register(action, handle)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Commands",
                       "int Register(const CommandDefinition &in definition, CommandHandler@+ execute, "
                       "CommandComplete@+ complete = null) const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandsView::RegisterNoHandle), asCALL_GENERIC),
                   "Commands::Register(handler)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Commands",
                       "int Register(const CommandDefinition &in definition, CommandHandler@+ execute, "
                       "CommandHandle@ &out command, CommandComplete@+ complete = null) const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandsView::Register), asCALL_GENERIC),
                   "Commands::Register(handler, handle)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Commands", "int Find(const string &in name, CommandInfo &out info) const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandsView::Find), asCALL_GENERIC),
                   "Commands::Find");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("Commands", "int List(CommandList@ &out commands) const",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandsView::List),
                                                asCALL_GENERIC),
                   "Commands::List");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Commands", "int Execute(const string &in line, int &out commandStatus) const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandsView::Execute), asCALL_GENERIC),
                   "Commands::Execute");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandList", "uint get_Length() const",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandList::Length),
                                                asCALL_GENERIC),
                   "CommandList::Length");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandList", "bool get_IsEmpty() const",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandList::IsEmpty),
                                                asCALL_GENERIC),
                   "CommandList::IsEmpty");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CommandList", "int Get(uint index, CommandInfo &out command) const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandList::Get), asCALL_GENERIC),
                   "CommandList::Get");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandList", "CommandInfo opIndex(uint index) const",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandList::OpIndex),
                                                asCALL_GENERIC),
                   "CommandList::opIndex");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandHandle", "bool IsValid() const",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandRef::IsValid),
                                                asCALL_GENERIC),
                   "CommandHandle::IsValid");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandHandle", "int Read(CommandInfo &out info) const",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandRef::Read),
                                                asCALL_GENERIC),
                   "CommandHandle::Read");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandHandle", "int SetEnabled(bool enabled)",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandRef::SetEnabled),
                                                asCALL_GENERIC),
                   "CommandHandle::SetEnabled");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandHandle", "int Cancel()",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandRef::Unregister),
                                                asCALL_GENERIC),
                   "CommandHandle::Cancel");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandCall", "string get_Name() const",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::GetName),
                                                asCALL_GENERIC),
                   "CommandCall::Name");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandCall", "string get_InvokedAs() const",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::GetInvokedAs),
                                                asCALL_GENERIC),
                   "CommandCall::InvokedAs");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandCall", "uint get_ArgumentCount() const",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::GetArgumentCount),
                                                asCALL_GENERIC),
                   "CommandCall::ArgumentCount");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CommandCall", "int ReadArgument(uint index, string &out argument) const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::ReadArgument),
                       asCALL_GENERIC),
                   "CommandCall::ReadArgument");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandCall", "string GetArg(uint index) const",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::GetArg),
                                                asCALL_GENERIC),
                   "CommandCall::GetArg");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandCall", "bool HasInput() const",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::HasInput),
                                                asCALL_GENERIC),
                   "CommandCall::HasInput");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandCall", "string get_Input() const",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::GetInput),
                                                asCALL_GENERIC),
                   "CommandCall::Input");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandCall", "int Write(const string &in text) const",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::Write),
                                                asCALL_GENERIC),
                   "CommandCall::Write");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandCall", "void Reply(const string &in text) const",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::Reply),
                                                asCALL_GENERIC),
                   "CommandCall::Reply");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandCall", "void ReplyRaw(const string &in text) const",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::ReplyRaw),
                                                asCALL_GENERIC),
                   "CommandCall::ReplyRaw");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("CommandCall", "bool BorrowContext(Context &out context) const",
                                                BML_AS_GENERIC_METHOD(&ScriptCommandInvocation::BorrowContext),
                                                asCALL_GENERIC),
                   "CommandCall::BorrowContext");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CommandCompletionRequest", "string get_Name() const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandCompletionRequest::GetName),
                       asCALL_GENERIC),
                   "CommandCompletionRequest::Name");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CommandCompletionRequest", "string get_InvokedAs() const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandCompletionRequest::GetInvokedAs),
                       asCALL_GENERIC),
                   "CommandCompletionRequest::InvokedAs");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CommandCompletionRequest", "uint get_ArgumentCount() const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandCompletionRequest::GetArgumentCount),
                       asCALL_GENERIC),
                   "CommandCompletionRequest::ArgumentCount");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CommandCompletionRequest",
                       "int ReadArgument(uint index, string &out argument) const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandCompletionRequest::ReadArgument),
                       asCALL_GENERIC),
                   "CommandCompletionRequest::ReadArgument");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CommandCompletionRequest", "uint get_ActiveArgument() const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandCompletionRequest::GetActiveArgument),
                       asCALL_GENERIC),
                   "CommandCompletionRequest::ActiveArgument");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CommandCompletionRequest", "string get_Prefix() const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandCompletionRequest::GetPrefix),
                       asCALL_GENERIC),
                   "CommandCompletionRequest::Prefix");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CommandCompletion", "int Add(const string &in candidate) const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandCompletion::Add), asCALL_GENERIC),
                   "CommandCompletion::Add");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CommandCompletion", "int ReadCount(uint &out count) const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandCompletion::ReadCount), asCALL_GENERIC),
                   "CommandCompletion::ReadCount");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CommandCompletion", "int ReadCandidate(uint index, string &out candidate) const",
                       BML_AS_GENERIC_METHOD(&ScriptCommandCompletion::ReadCandidate),
                       asCALL_GENERIC),
                   "CommandCompletion::ReadCandidate");

    using CommandInfo = CommandContext::CommandInfo;
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CommandInfo", "uint64 get_Handle() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<CommandInfo, uint64_t, &CommandInfo::Handle>>(),
                       asCALL_GENERIC),
                   "CommandInfo::Handle");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CommandInfo", "string get_Name() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<CommandInfo, std::string, &CommandInfo::Name>>(),
                       asCALL_GENERIC),
                   "CommandInfo::Name");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CommandInfo", "string get_Alias() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<CommandInfo, std::string, &CommandInfo::Alias>>(),
                       asCALL_GENERIC),
                   "CommandInfo::Alias");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CommandInfo", "string get_Description() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<CommandInfo, std::string, &CommandInfo::Description>>(),
                       asCALL_GENERIC),
                   "CommandInfo::Description");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CommandInfo", "string get_Usage() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<CommandInfo, std::string, &CommandInfo::Usage>>(),
                       asCALL_GENERIC),
                   "CommandInfo::Usage");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CommandInfo", "string get_Category() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<CommandInfo, std::string, &CommandInfo::Category>>(),
                       asCALL_GENERIC),
                   "CommandInfo::Category");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CommandInfo", "bool get_Cheat() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<CommandInfo, bool, &CommandInfo::Cheat>>(),
                       asCALL_GENERIC),
                   "CommandInfo::Cheat");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CommandInfo", "bool get_Hidden() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<CommandInfo, bool, &CommandInfo::Hidden>>(),
                       asCALL_GENERIC),
                   "CommandInfo::Hidden");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "CommandInfo", "bool get_Enabled() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<CommandInfo, bool, &CommandInfo::Enabled>>(),
                       asCALL_GENERIC),
                   "CommandInfo::Enabled");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript command members.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript command members.", asERROR);
}

} // namespace BML
