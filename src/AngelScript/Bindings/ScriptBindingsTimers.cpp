#include "AngelScript/Bindings/ScriptBindingsTimers.h"

#include <cstdint>
#include <memory>
#include <new>
#include <string>

#include "AngelScript/Bindings/ScriptBindingContext.h"
#include "AngelScript/Bindings/ScriptBindingHelpers.h"
#include "AngelScript/ScriptFunctionSupport.h"
#include "AngelScript/ScriptMod.h"
#include "AngelScript/ScriptRuntimeScope.h"
#include "AngelScript/ScriptStringInterop.h"
#include "AngelScript/ScriptTimerService.h"
#include "Loader/ModContext.h"

namespace BML {
namespace {

using Bindings::GetField;
using Bindings::RegisterRefMethods;
using Bindings::RegisterValueMethods;
using Bindings::RegisterValueType;
using Bindings::SetScalar;

} // namespace

class ScriptTimersView final : public ScriptView {
public:
    using ScriptView::ScriptView;
    int RegisterWithSignature(const ScriptTimerDefinition &definition, asIScriptFunction *callback,
                              bool returnsBool, ScriptTimerRef *&out) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (const int admission = access.CheckMutatingAdmission(); admission != BML_OK)
            return admission;
        return access.Owner().TimersForAuthoring().Register(definition, callback, returnsBool, out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RegisterOnce(const ScriptTimerDefinition &definition, asIScriptFunction *callback,
                     ScriptTimerRef *&out) const {
        return RegisterWithSignature(definition, callback, false, out);
    }
    int RegisterOnceNoHandle(const ScriptTimerDefinition &definition,
                             asIScriptFunction *callback) const {
        ScriptTimerRef *out = nullptr;
        const int code = RegisterOnce(definition, callback, out);
        if (out)
            out->Release();
        return code;
    }
    int RegisterLoop(const ScriptTimerDefinition &definition, asIScriptFunction *callback,
                     ScriptTimerRef *&out) const {
        return RegisterWithSignature(definition, callback, true, out);
    }
    int RegisterLoopNoHandle(const ScriptTimerDefinition &definition,
                             asIScriptFunction *callback) const {
        ScriptTimerRef *out = nullptr;
        const int code = RegisterLoop(definition, callback, out);
        if (out)
            out->Release();
        return code;
    }
    int Set(double ms, uint64_t ticks, bool tick, bool interval, asIScriptFunction *callback,
            ScriptTimerRef *&out, const std::string &name) const try {
        out = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (const int admission = access.CheckMutatingAdmission(); admission != BML_OK)
            return admission;
        ScriptTimerDefinition definition;
        definition.Name = name;
        definition.Type = interval ? BML_TIMER_INTERVAL : BML_TIMER_ONCE;
        definition.TimeBase = tick ? BML_TIMER_TIMEBASE_TICK : BML_TIMER_TIMEBASE_TIME;
        definition.DelayMs = ms;
        definition.DelayTicks = ticks;
        return access.Owner().TimersForAuthoring().Register(definition, callback, interval, out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int AfterWithHandle(double ms, asIScriptFunction *cb, ScriptTimerRef *&out,
                        const std::string &name) const {
        return Set(ms, 0, false, false, cb, out, name);
    }
    int AfterNoHandle(double ms, asIScriptFunction *cb, const std::string &name) const {
        ScriptTimerRef *out = nullptr;
        const int code = Set(ms, 0, false, false, cb, out, name);
        if (out)
            out->Release();
        return code;
    }
    int EveryWithHandle(double ms, asIScriptFunction *cb, ScriptTimerRef *&out,
                        const std::string &name) const {
        return Set(ms, 0, false, true, cb, out, name);
    }
    int EveryNoHandle(double ms, asIScriptFunction *cb, const std::string &name) const {
        ScriptTimerRef *out = nullptr;
        const int code = Set(ms, 0, false, true, cb, out, name);
        if (out)
            out->Release();
        return code;
    }
    int AfterTicksWithHandle(uint64_t ticks, asIScriptFunction *cb, ScriptTimerRef *&out,
                             const std::string &name) const {
        return Set(0, ticks, true, false, cb, out, name);
    }
    int AfterTicksNoHandle(uint64_t ticks, asIScriptFunction *cb, const std::string &name) const {
        ScriptTimerRef *out = nullptr;
        const int code = Set(0, ticks, true, false, cb, out, name);
        if (out)
            out->Release();
        return code;
    }
    int EveryTicksWithHandle(uint64_t ticks, asIScriptFunction *cb, ScriptTimerRef *&out,
                             const std::string &name) const {
        return Set(0, ticks, true, true, cb, out, name);
    }
    int EveryTicksNoHandle(uint64_t ticks, asIScriptFunction *cb, const std::string &name) const {
        ScriptTimerRef *out = nullptr;
        const int code = Set(0, ticks, true, true, cb, out, name);
        if (out)
            out->Release();
        return code;
    }
};

ScriptTimersView *AttachScriptTimersView(ScriptRuntimeScope &scope,
                                         const std::shared_ptr<ScriptRuntimeScope> &self) {
    return Bindings::AttachOwnedView(scope, self, &ScriptRuntimeScope::Timers);
}

int RegisterScriptTimersTypes(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

    if (RegisterValueType<ScriptTimerDefinition>(reg, "TimerDefinition") < 0)
        return asERROR;
    if (RegisterValueType<ScriptTimerInfo>(reg, "TimerInfo") < 0)
        return asERROR;
    if (RegisterValueType<ScriptTimerEventView>(reg, "TimerEvent") < 0)
        return asERROR;

    BML_AS_REQUIRE(reg, engine->RegisterObjectType("TimerHandle", 0, asOBJ_REF), "class TimerHandle");
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("Timers", 0, asOBJ_REF), "class Timers");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript timer types.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript timer types.", asERROR);
}

int RegisterScriptTimersFuncdefs(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

    BML_AS_REQUIRE(reg, engine->RegisterFuncdef("void TimerAction(const BML::Context &in)"),
                   "funcdef TimerAction");
    BML_AS_REQUIRE(reg,
                   engine->RegisterFuncdef(
                       "void TimerCallback(const BML::Context &in, const BML::TimerEvent &in)"),
                   "funcdef TimerCallback");
    BML_AS_REQUIRE(reg, engine->RegisterFuncdef("bool TimerLoopAction(const BML::Context &in)"),
                   "funcdef TimerLoopAction");
    BML_AS_REQUIRE(reg,
                   engine->RegisterFuncdef(
                       "bool TimerLoopCallback(const BML::Context &in, const BML::TimerEvent &in)"),
                   "funcdef TimerLoopCallback");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript timer funcdefs.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript timer funcdefs.", asERROR);
}

int RegisterScriptTimersMembers(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

    if (RegisterValueMethods<ScriptTimerDefinition>(reg, "TimerDefinition") < 0)
        return asERROR;
    if (RegisterValueMethods<ScriptTimerInfo>(reg, "TimerInfo") < 0)
        return asERROR;
    if (RegisterValueMethods<ScriptTimerEventView>(reg, "TimerEvent") < 0)
        return asERROR;
    if (RegisterRefMethods<ScriptTimerRef>(reg, "TimerHandle") < 0)
        return asERROR;
    if (RegisterRefMethods<ScriptTimersView>(reg, "Timers") < 0)
        return asERROR;

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("Timers", "bool IsValid() const",
                                                BML_AS_GENERIC_METHOD(&ScriptTimersView::IsValid),
                                                asCALL_GENERIC),
                   "Timers::IsValid");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int Register(const TimerDefinition &in definition, TimerAction@+ callback) const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::RegisterOnceNoHandle),
                       asCALL_GENERIC),
                   "Timers::Register(action)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int Register(const TimerDefinition &in definition, TimerAction@+ callback, "
                       "TimerHandle@ &out timer) const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::RegisterOnce), asCALL_GENERIC),
                   "Timers::Register(action, handle)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int Register(const TimerDefinition &in definition, TimerCallback@+ callback) const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::RegisterOnceNoHandle),
                       asCALL_GENERIC),
                   "Timers::Register(callback)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int Register(const TimerDefinition &in definition, TimerCallback@+ callback, "
                       "TimerHandle@ &out timer) const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::RegisterOnce), asCALL_GENERIC),
                   "Timers::Register(callback, handle)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int Register(const TimerDefinition &in definition, TimerLoopAction@+ callback) const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::RegisterLoopNoHandle),
                       asCALL_GENERIC),
                   "Timers::Register(loop action)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int Register(const TimerDefinition &in definition, TimerLoopAction@+ callback, "
                       "TimerHandle@ &out timer) const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::RegisterLoop), asCALL_GENERIC),
                   "Timers::Register(loop action, handle)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int Register(const TimerDefinition &in definition, TimerLoopCallback@+ callback) const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::RegisterLoopNoHandle),
                       asCALL_GENERIC),
                   "Timers::Register(loop callback)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int Register(const TimerDefinition &in definition, TimerLoopCallback@+ callback, "
                       "TimerHandle@ &out timer) const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::RegisterLoop), asCALL_GENERIC),
                   "Timers::Register(loop callback, handle)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int After(double delayMs, TimerAction@+ callback, const string &in name = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::AfterNoHandle), asCALL_GENERIC),
                   "Timers::After(action)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int After(double delayMs, TimerAction@+ callback, TimerHandle@ &out timer, "
                       "const string &in name = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::AfterWithHandle), asCALL_GENERIC),
                   "Timers::After(action, handle)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int After(double delayMs, TimerCallback@+ callback, const string &in name = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::AfterNoHandle), asCALL_GENERIC),
                   "Timers::After(callback)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int After(double delayMs, TimerCallback@+ callback, TimerHandle@ &out timer, "
                       "const string &in name = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::AfterWithHandle), asCALL_GENERIC),
                   "Timers::After(callback, handle)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int AfterTicks(uint64 ticks, TimerAction@+ callback, const string &in name = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::AfterTicksNoHandle), asCALL_GENERIC),
                   "Timers::AfterTicks(action)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int AfterTicks(uint64 ticks, TimerAction@+ callback, TimerHandle@ &out timer, "
                       "const string &in name = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::AfterTicksWithHandle),
                       asCALL_GENERIC),
                   "Timers::AfterTicks(action, handle)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int AfterTicks(uint64 ticks, TimerCallback@+ callback, const string &in name = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::AfterTicksNoHandle), asCALL_GENERIC),
                   "Timers::AfterTicks(callback)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int AfterTicks(uint64 ticks, TimerCallback@+ callback, TimerHandle@ &out timer, "
                       "const string &in name = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::AfterTicksWithHandle),
                       asCALL_GENERIC),
                   "Timers::AfterTicks(callback, handle)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int Every(double delayMs, TimerLoopAction@+ callback, const string &in name = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::EveryNoHandle), asCALL_GENERIC),
                   "Timers::Every(action)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int Every(double delayMs, TimerLoopAction@+ callback, TimerHandle@ &out timer, "
                       "const string &in name = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::EveryWithHandle), asCALL_GENERIC),
                   "Timers::Every(action, handle)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int Every(double delayMs, TimerLoopCallback@+ callback, const string &in name = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::EveryNoHandle), asCALL_GENERIC),
                   "Timers::Every(callback)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int Every(double delayMs, TimerLoopCallback@+ callback, TimerHandle@ &out timer, "
                       "const string &in name = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::EveryWithHandle), asCALL_GENERIC),
                   "Timers::Every(callback, handle)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int EveryTicks(uint64 ticks, TimerLoopAction@+ callback, const string &in name = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::EveryTicksNoHandle), asCALL_GENERIC),
                   "Timers::EveryTicks(action)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int EveryTicks(uint64 ticks, TimerLoopAction@+ callback, TimerHandle@ &out timer, "
                       "const string &in name = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::EveryTicksWithHandle),
                       asCALL_GENERIC),
                   "Timers::EveryTicks(action, handle)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int EveryTicks(uint64 ticks, TimerLoopCallback@+ callback, const string &in name = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::EveryTicksNoHandle), asCALL_GENERIC),
                   "Timers::EveryTicks(callback)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "Timers",
                       "int EveryTicks(uint64 ticks, TimerLoopCallback@+ callback, TimerHandle@ &out timer, "
                       "const string &in name = \"\") const",
                       BML_AS_GENERIC_METHOD(&ScriptTimersView::EveryTicksWithHandle),
                       asCALL_GENERIC),
                   "Timers::EveryTicks(callback, handle)");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("TimerHandle", "bool IsValid() const",
                                                BML_AS_GENERIC_METHOD(&ScriptTimerRef::IsValid),
                                                asCALL_GENERIC),
                   "TimerHandle::IsValid");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("TimerHandle", "int Read(TimerInfo &out info) const",
                                                BML_AS_GENERIC_METHOD(&ScriptTimerRef::Read),
                                                asCALL_GENERIC),
                   "TimerHandle::Read");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("TimerHandle", "int Pause()",
                                                BML_AS_GENERIC_METHOD(&ScriptTimerRef::Pause),
                                                asCALL_GENERIC),
                   "TimerHandle::Pause");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("TimerHandle", "int Resume()",
                                                BML_AS_GENERIC_METHOD(&ScriptTimerRef::Resume),
                                                asCALL_GENERIC),
                   "TimerHandle::Resume");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("TimerHandle", "int Cancel()",
                                                BML_AS_GENERIC_METHOD(&ScriptTimerRef::Cancel),
                                                asCALL_GENERIC),
                   "TimerHandle::Cancel");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("TimerEvent", "int Read(TimerInfo &out info) const",
                                                BML_AS_GENERIC_METHOD(&ScriptTimerEventView::Read),
                                                asCALL_GENERIC),
                   "TimerEvent::Read");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerDefinition", "string get_Name() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<ScriptTimerDefinition, std::string, &ScriptTimerDefinition::Name>>(),
                       asCALL_GENERIC),
                   "TimerDefinition::Name");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerDefinition", "void set_Name(const string &in)",
                       BML_AS_STRING_FIELD_SETTER(ScriptTimerDefinition, Name), asCALL_GENERIC),
                   "TimerDefinition::Name setter");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerDefinition", "TimerType get_Type() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<ScriptTimerDefinition, uint32_t, &ScriptTimerDefinition::Type>>(),
                       asCALL_GENERIC),
                   "TimerDefinition::Type");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerDefinition", "void set_Type(TimerType)",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &SetScalar<ScriptTimerDefinition, uint32_t, &ScriptTimerDefinition::Type>>(),
                       asCALL_GENERIC),
                   "TimerDefinition::Type setter");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerDefinition", "TimerTimeBase get_TimeBase() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<ScriptTimerDefinition, uint32_t, &ScriptTimerDefinition::TimeBase>>(),
                       asCALL_GENERIC),
                   "TimerDefinition::TimeBase");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerDefinition", "void set_TimeBase(TimerTimeBase)",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &SetScalar<ScriptTimerDefinition, uint32_t, &ScriptTimerDefinition::TimeBase>>(),
                       asCALL_GENERIC),
                   "TimerDefinition::TimeBase setter");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerDefinition", "bool get_StartPaused() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<ScriptTimerDefinition, bool, &ScriptTimerDefinition::StartPaused>>(),
                       asCALL_GENERIC),
                   "TimerDefinition::StartPaused");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerDefinition", "void set_StartPaused(bool)",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &SetScalar<ScriptTimerDefinition, bool, &ScriptTimerDefinition::StartPaused>>(),
                       asCALL_GENERIC),
                   "TimerDefinition::StartPaused setter");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerDefinition", "int get_Priority() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<ScriptTimerDefinition, int, &ScriptTimerDefinition::Priority>>(),
                       asCALL_GENERIC),
                   "TimerDefinition::Priority");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerDefinition", "void set_Priority(int)",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &SetScalar<ScriptTimerDefinition, int, &ScriptTimerDefinition::Priority>>(),
                       asCALL_GENERIC),
                   "TimerDefinition::Priority setter");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerDefinition", "double get_DelayMs() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<ScriptTimerDefinition, double, &ScriptTimerDefinition::DelayMs>>(),
                       asCALL_GENERIC),
                   "TimerDefinition::DelayMs");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerDefinition", "void set_DelayMs(double)",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &SetScalar<ScriptTimerDefinition, double, &ScriptTimerDefinition::DelayMs>>(),
                       asCALL_GENERIC),
                   "TimerDefinition::DelayMs setter");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerDefinition", "uint64 get_DelayTicks() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<ScriptTimerDefinition, uint64_t, &ScriptTimerDefinition::DelayTicks>>(),
                       asCALL_GENERIC),
                   "TimerDefinition::DelayTicks");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerDefinition", "void set_DelayTicks(uint64)",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &SetScalar<ScriptTimerDefinition, uint64_t, &ScriptTimerDefinition::DelayTicks>>(),
                       asCALL_GENERIC),
                   "TimerDefinition::DelayTicks setter");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerDefinition", "uint64 get_RepeatCount() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<ScriptTimerDefinition, uint64_t, &ScriptTimerDefinition::RepeatCount>>(),
                       asCALL_GENERIC),
                   "TimerDefinition::RepeatCount");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerDefinition", "void set_RepeatCount(uint64)",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &SetScalar<ScriptTimerDefinition, uint64_t, &ScriptTimerDefinition::RepeatCount>>(),
                       asCALL_GENERIC),
                   "TimerDefinition::RepeatCount setter");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerInfo", "uint64 get_Handle() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<ScriptTimerInfo, uint64_t, &ScriptTimerInfo::Handle>>(),
                       asCALL_GENERIC),
                   "TimerInfo::Handle");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerInfo", "string get_Name() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<ScriptTimerInfo, std::string, &ScriptTimerInfo::Name>>(),
                       asCALL_GENERIC),
                   "TimerInfo::Name");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerInfo", "TimerState get_State() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<ScriptTimerInfo, uint32_t, &ScriptTimerInfo::State>>(),
                       asCALL_GENERIC),
                   "TimerInfo::State");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerInfo", "TimerType get_Type() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<ScriptTimerInfo, uint32_t, &ScriptTimerInfo::Type>>(),
                       asCALL_GENERIC),
                   "TimerInfo::Type");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerInfo", "TimerTimeBase get_TimeBase() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<ScriptTimerInfo, uint32_t, &ScriptTimerInfo::TimeBase>>(),
                       asCALL_GENERIC),
                   "TimerInfo::TimeBase");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerInfo", "uint64 get_CompletedIterations() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<ScriptTimerInfo, uint64_t, &ScriptTimerInfo::CompletedIterations>>(),
                       asCALL_GENERIC),
                   "TimerInfo::CompletedIterations");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerInfo", "int64 get_RemainingIterations() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<ScriptTimerInfo, int64_t, &ScriptTimerInfo::RemainingIterations>>(),
                       asCALL_GENERIC),
                   "TimerInfo::RemainingIterations");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "TimerInfo", "float get_Progress() const",
                       ScriptStringInterop::GenericObjectFirstFunctionPtr<
                           &GetField<ScriptTimerInfo, float, &ScriptTimerInfo::Progress>>(),
                       asCALL_GENERIC),
                   "TimerInfo::Progress");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript timer members.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript timer members.", asERROR);
}

} // namespace BML
