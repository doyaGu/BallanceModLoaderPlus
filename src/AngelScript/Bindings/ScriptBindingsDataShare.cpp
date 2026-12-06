#include "AngelScript/Bindings/ScriptBindingsDataShare.h"

#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include "AngelScript/Bindings/ScriptBindingContext.h"
#include "AngelScript/Bindings/ScriptBindingHelpers.h"
#include "AngelScript/ScriptDataShareService.h"
#include "AngelScript/ScriptFunctionSupport.h"
#include "AngelScript/ScriptMod.h"
#include "AngelScript/ScriptRuntimeScope.h"
#include "AngelScript/ScriptStringInterop.h"
#include "BML/DataShare.hpp"
#include "Loader/ModContext.h"

namespace BML {
namespace {

using Bindings::NativeContext;
using Bindings::PublishResult;
using Bindings::RegisterRefMethods;
using Bindings::RegisterValueMethods;
using Bindings::RegisterValueType;

void DataShareEventReadBytes(asIScriptGeneric *gen) {
    if (!gen)
        return;
    auto *self = static_cast<const ScriptDataShareEventView *>(ScriptStringInterop::GenericObject(gen));
    void *array = gen->GetArgObject(0);
    if (!array)
        array = gen->GetArgAddress(0);
    if (!self) {
        gen->SetReturnDWord(static_cast<asDWORD>(BML_ERROR_INVALID_HANDLE));
        return;
    }
    if (!array) {
        gen->SetReturnDWord(static_cast<asDWORD>(BML_ERROR_INVALID_PARAMETER));
        return;
    }
    if (self->IsRemoved()) {
        gen->SetReturnDWord(static_cast<asDWORD>(BML_ERROR_NOT_FOUND));
        return;
    }
    ScriptExtensionState *extState = ScriptExtensionState::FromEngine(gen->GetEngine());
    gen->SetReturnDWord(
        static_cast<asDWORD>(WriteScriptByteArray(extState, array, self->RawBytes())));
}

} // namespace

class ScriptDataShareView final : public ScriptView {
public:
    ScriptDataShareView(const std::shared_ptr<ScriptRuntimeScope> &scope, std::string scopeName)
        : ScriptView(scope), m_Scope(std::move(scopeName)) {}

    const std::string &Scope() const { return m_Scope; }

    int Has(const std::string &key, bool &out) const try {
        out = false;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!BML::Detail::IsText(m_Scope))
            return BML_ERROR_INVALID_PARAMETER;
        return PublishResult(NativeContext(access).DataShare(m_Scope).Has(key), out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SizeOf(const std::string &key, uint32_t &out) const try {
        out = 0;
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!BML::Detail::IsText(m_Scope))
            return BML_ERROR_INVALID_PARAMETER;
        auto res = NativeContext(access).DataShare(m_Scope).SizeOf(key);
        if (!res)
            return res.Code();
        out = res.Value() > (std::numeric_limits<uint32_t>::max)()
                  ? (std::numeric_limits<uint32_t>::max)()
                  : static_cast<uint32_t>(res.Value());
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Remove(const std::string &key) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!BML::Detail::IsText(m_Scope))
            return BML_ERROR_INVALID_PARAMETER;
        return NativeContext(access).DataShare(m_Scope).Remove(key).Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SetBytes(const std::string &key, const void *array) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!BML::Detail::IsText(m_Scope))
            return BML_ERROR_INVALID_PARAMETER;
        std::vector<uint8_t> bytes;
        const int readCode =
            ReadScriptByteArray(access.Context().GetScriptExtensionState(), array, bytes);
        if (readCode != BML_OK)
            return readCode;
        return NativeContext(access).DataShare(m_Scope).SetBytes(key, bytes).Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadBytes(const std::string &key, void *array) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!BML::Detail::IsText(m_Scope))
            return BML_ERROR_INVALID_PARAMETER;
        if (!array)
            return BML_ERROR_INVALID_PARAMETER;
        auto bytes = NativeContext(access).DataShare(m_Scope).GetBytes(key);
        if (!bytes)
            return bytes.Code();
        return WriteScriptByteArray(access.Context().GetScriptExtensionState(), array,
                                    bytes.Value());
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int SetString(const std::string &key, const std::string &value) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!BML::Detail::IsText(m_Scope))
            return BML_ERROR_INVALID_PARAMETER;
        return NativeContext(access).DataShare(m_Scope).SetString(key, value).Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int ReadString(const std::string &key, std::string &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!BML::Detail::IsText(m_Scope))
            return BML_ERROR_INVALID_PARAMETER;
        return PublishResult(NativeContext(access).DataShare(m_Scope).GetString(key), out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    template <class T> int SetScalar(const std::string &key, T value) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!BML::Detail::IsText(m_Scope))
            return BML_ERROR_INVALID_PARAMETER;
        return NativeContext(access).DataShare(m_Scope).template SetScalar<T>(key, value).Code();
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    template <class T> int ReadScalar(const std::string &key, T &out) const try {
        ScriptRuntimeAccess access(Ticket);
        if (access.Code() != BML_OK)
            return access.Code();
        if (!BML::Detail::IsText(m_Scope))
            return BML_ERROR_INVALID_PARAMETER;
        return PublishResult(NativeContext(access).DataShare(m_Scope).template GetScalar<T>(key),
                             out);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RequestOnce3(const std::string &key, asIScriptFunction *callback,
                     ScriptDataShareHandle *&outHandle,
                     ScriptDataShareOutcome &outOutcome) const try {
        outHandle = nullptr;
        outOutcome = ScriptDataShareOutcome::AlreadyCompleted;
        ScriptRuntimeAccess access(Ticket);
        if (const int admission = access.CheckMutatingAdmission(); admission != BML_OK)
            return admission;
        return access.Owner().DataShareForAuthoring().RequestOnce(m_Scope, key, callback,
                                                                  outHandle, &outOutcome);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int RequestOnce2(const std::string &key, asIScriptFunction *callback,
                     ScriptDataShareHandle *&outHandle) const {
        ScriptDataShareOutcome unused = ScriptDataShareOutcome::AlreadyCompleted;
        return RequestOnce3(key, callback, outHandle, unused);
    }
    int RequestOnce1(const std::string &key, asIScriptFunction *callback) const {
        ScriptDataShareHandle *handle = nullptr;
        const int code = RequestOnce2(key, callback, handle);
        if (handle)
            handle->Release();
        return code;
    }
    int Watch2(const std::string &key, asIScriptFunction *callback,
               ScriptDataShareHandle *&outHandle, bool emitInitial) const try {
        outHandle = nullptr;
        ScriptRuntimeAccess access(Ticket);
        if (const int admission = access.CheckMutatingAdmission(); admission != BML_OK)
            return admission;
        return access.Owner().DataShareForAuthoring().Watch(m_Scope, key, callback,
                                                            emitInitial, outHandle);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
    int Watch1(const std::string &key, asIScriptFunction *callback, bool emitInitial) const {
        ScriptDataShareHandle *handle = nullptr;
        const int code = Watch2(key, callback, handle, emitInitial);
        if (handle)
            handle->Release();
        return code;
    }

private:
    std::string m_Scope;
};

ScriptDataShareView *CreateScriptDataShareView(const std::shared_ptr<ScriptRuntimeScope> &scope,
                                               std::string scopeName) {
    return new (std::nothrow) ScriptDataShareView(scope, std::move(scopeName));
}

int RegisterScriptDataShareTypes(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

    if (RegisterValueType<ScriptDataShareEventView>(reg, "DataShareEvent") < 0)
        return asERROR;
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("DataShareHandle", 0, asOBJ_REF),
                   "class DataShareHandle");
    BML_AS_REQUIRE(reg, engine->RegisterObjectType("DataShare", 0, asOBJ_REF), "class DataShare");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript DataShare types.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript DataShare types.", asERROR);
}

int RegisterScriptDataShareFuncdefs(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

    BML_AS_REQUIRE(reg,
                   engine->RegisterFuncdef(
                       "void DataShareCallback(const BML::Context &in, const BML::DataShareEvent &in)"),
                   "funcdef DataShareCallback");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript DataShare funcdefs.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript DataShare funcdefs.", asERROR);
}

int RegisterScriptDataShareMembers(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

    if (RegisterValueMethods<ScriptDataShareEventView>(reg, "DataShareEvent") < 0)
        return asERROR;
    if (RegisterRefMethods<ScriptDataShareHandle>(reg, "DataShareHandle") < 0)
        return asERROR;
    if (RegisterRefMethods<ScriptDataShareView>(reg, "DataShare") < 0)
        return asERROR;

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareEvent", "DataShareEventKind get_Kind() const",
                                                asMETHOD(ScriptDataShareEventView, Kind),
                                                asCALL_THISCALL),
                   "DataShareEvent::Kind");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareEvent", "uint64 get_Version() const",
                                                asMETHOD(ScriptDataShareEventView, Version),
                                                asCALL_THISCALL),
                   "DataShareEvent::Version");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareEvent", "bool get_HasValue() const",
                                                asMETHOD(ScriptDataShareEventView, HasValue),
                                                asCALL_THISCALL),
                   "DataShareEvent::HasValue");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareEvent", "bool get_IsRemoved() const",
                                                asMETHOD(ScriptDataShareEventView, IsRemoved),
                                                asCALL_THISCALL),
                   "DataShareEvent::IsRemoved");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareEvent", "bool get_IsInitial() const",
                                                asMETHOD(ScriptDataShareEventView, IsInitial),
                                                asCALL_THISCALL),
                   "DataShareEvent::IsInitial");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareEvent", "bool get_IsFinal() const",
                                                asMETHOD(ScriptDataShareEventView, IsFinal),
                                                asCALL_THISCALL),
                   "DataShareEvent::IsFinal");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareEvent", "bool get_HasBytes() const",
                                                asMETHOD(ScriptDataShareEventView, HasBytes),
                                                asCALL_THISCALL),
                   "DataShareEvent::HasBytes");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareEvent", "uint get_Size() const",
                                                asMETHOD(ScriptDataShareEventView, Size),
                                                asCALL_THISCALL),
                   "DataShareEvent::Size");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareEvent", "string get_Key() const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareEventView::GetKey),
                                                asCALL_GENERIC),
                   "DataShareEvent::Key");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareEvent", "int ReadBytes(array<uint8> &out bytes) const",
                                                asFUNCTION(DataShareEventReadBytes), asCALL_GENERIC),
                   "DataShareEvent::ReadBytes");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareEvent", "int ReadString(string &out value) const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareEventView::ReadString),
                                                asCALL_GENERIC),
                   "DataShareEvent::ReadString");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareEvent", "int ReadBool(bool &out value) const",
                                                asMETHOD(ScriptDataShareEventView, ReadBool),
                                                asCALL_THISCALL),
                   "DataShareEvent::ReadBool");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareEvent", "int ReadInt(int &out value) const",
                                                asMETHOD(ScriptDataShareEventView, ReadInt),
                                                asCALL_THISCALL),
                   "DataShareEvent::ReadInt");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareEvent", "int ReadInt64(int64 &out value) const",
                                                asMETHOD(ScriptDataShareEventView, ReadInt64),
                                                asCALL_THISCALL),
                   "DataShareEvent::ReadInt64");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareEvent", "int ReadUInt(uint &out value) const",
                                                asMETHOD(ScriptDataShareEventView, ReadUInt),
                                                asCALL_THISCALL),
                   "DataShareEvent::ReadUInt");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareEvent", "int ReadUInt64(uint64 &out value) const",
                                                asMETHOD(ScriptDataShareEventView, ReadUInt64),
                                                asCALL_THISCALL),
                   "DataShareEvent::ReadUInt64");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareEvent", "int ReadFloat(float &out value) const",
                                                asMETHOD(ScriptDataShareEventView, ReadFloat),
                                                asCALL_THISCALL),
                   "DataShareEvent::ReadFloat");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareEvent", "int ReadDouble(double &out value) const",
                                                asMETHOD(ScriptDataShareEventView, ReadDouble),
                                                asCALL_THISCALL),
                   "DataShareEvent::ReadDouble");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareHandle", "bool IsValid() const",
                                                asMETHOD(ScriptDataShareHandle, IsValid),
                                                asCALL_THISCALL),
                   "DataShareHandle::IsValid");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareHandle", "string get_Key() const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareHandle::GetKey),
                                                asCALL_GENERIC),
                   "DataShareHandle::Key");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShareHandle", "int Cancel()",
                                                asMETHOD(ScriptDataShareHandle, Cancel),
                                                asCALL_THISCALL),
                   "DataShareHandle::Cancel");

    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShare", "bool IsValid() const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareView::IsValid),
                                                asCALL_GENERIC),
                   "DataShare::IsValid");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShare", "string get_Scope() const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareView::Scope),
                                                asCALL_GENERIC),
                   "DataShare::Scope");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShare", "int Has(const string &in key, bool &out exists) const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareView::Has),
                                                asCALL_GENERIC),
                   "DataShare::Has");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShare", "int SizeOf(const string &in key, uint &out size) const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareView::SizeOf),
                                                asCALL_GENERIC),
                   "DataShare::SizeOf");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShare", "int Remove(const string &in key) const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareView::Remove),
                                                asCALL_GENERIC),
                   "DataShare::Remove");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "DataShare", "int SetBytes(const string &in key, const array<uint8> &in bytes) const",
                       BML_AS_GENERIC_METHOD(&ScriptDataShareView::SetBytes), asCALL_GENERIC),
                   "DataShare::SetBytes");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "DataShare", "int ReadBytes(const string &in key, array<uint8> &out bytes) const",
                       BML_AS_GENERIC_METHOD(&ScriptDataShareView::ReadBytes), asCALL_GENERIC),
                   "DataShare::ReadBytes");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "DataShare", "int SetString(const string &in key, const string &in value) const",
                       BML_AS_GENERIC_METHOD(&ScriptDataShareView::SetString), asCALL_GENERIC),
                   "DataShare::SetString");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "DataShare", "int ReadString(const string &in key, string &out value) const",
                       BML_AS_GENERIC_METHOD(&ScriptDataShareView::ReadString), asCALL_GENERIC),
                   "DataShare::ReadString");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShare", "int SetBool(const string &in key, bool value) const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareView::SetScalar<bool>),
                                                asCALL_GENERIC),
                   "DataShare::SetBool");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShare", "int ReadBool(const string &in key, bool &out value) const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareView::ReadScalar<bool>),
                                                asCALL_GENERIC),
                   "DataShare::ReadBool");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShare", "int SetInt(const string &in key, int value) const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareView::SetScalar<int32_t>),
                                                asCALL_GENERIC),
                   "DataShare::SetInt");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShare", "int ReadInt(const string &in key, int &out value) const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareView::ReadScalar<int32_t>),
                                                asCALL_GENERIC),
                   "DataShare::ReadInt");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShare", "int SetInt64(const string &in key, int64 value) const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareView::SetScalar<int64_t>),
                                                asCALL_GENERIC),
                   "DataShare::SetInt64");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShare", "int ReadInt64(const string &in key, int64 &out value) const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareView::ReadScalar<int64_t>),
                                                asCALL_GENERIC),
                   "DataShare::ReadInt64");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShare", "int SetUInt(const string &in key, uint value) const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareView::SetScalar<uint32_t>),
                                                asCALL_GENERIC),
                   "DataShare::SetUInt");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShare", "int ReadUInt(const string &in key, uint &out value) const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareView::ReadScalar<uint32_t>),
                                                asCALL_GENERIC),
                   "DataShare::ReadUInt");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShare", "int SetUInt64(const string &in key, uint64 value) const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareView::SetScalar<uint64_t>),
                                                asCALL_GENERIC),
                   "DataShare::SetUInt64");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShare", "int ReadUInt64(const string &in key, uint64 &out value) const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareView::ReadScalar<uint64_t>),
                                                asCALL_GENERIC),
                   "DataShare::ReadUInt64");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShare", "int SetFloat(const string &in key, float value) const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareView::SetScalar<float>),
                                                asCALL_GENERIC),
                   "DataShare::SetFloat");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShare", "int ReadFloat(const string &in key, float &out value) const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareView::ReadScalar<float>),
                                                asCALL_GENERIC),
                   "DataShare::ReadFloat");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShare", "int SetDouble(const string &in key, double value) const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareView::SetScalar<double>),
                                                asCALL_GENERIC),
                   "DataShare::SetDouble");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod("DataShare", "int ReadDouble(const string &in key, double &out value) const",
                                                BML_AS_GENERIC_METHOD(&ScriptDataShareView::ReadScalar<double>),
                                                asCALL_GENERIC),
                   "DataShare::ReadDouble");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "DataShare", "int RequestOnce(const string &in key, DataShareCallback@+ callback) const",
                       BML_AS_GENERIC_METHOD(&ScriptDataShareView::RequestOnce1), asCALL_GENERIC),
                   "DataShare::RequestOnce");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "DataShare",
                       "int RequestOnce(const string &in key, DataShareCallback@+ callback, "
                       "DataShareHandle@ &out handle) const",
                       BML_AS_GENERIC_METHOD(&ScriptDataShareView::RequestOnce2), asCALL_GENERIC),
                   "DataShare::RequestOnce(handle)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "DataShare",
                       "int RequestOnce(const string &in key, DataShareCallback@+ callback, "
                       "DataShareHandle@ &out handle, DataShareOutcome &out outcome) const",
                       BML_AS_GENERIC_METHOD(&ScriptDataShareView::RequestOnce3), asCALL_GENERIC),
                   "DataShare::RequestOnce(handle, outcome)");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "DataShare",
                       "int Watch(const string &in key, DataShareCallback@+ callback, "
                       "bool emitInitial = false) const",
                       BML_AS_GENERIC_METHOD(&ScriptDataShareView::Watch1), asCALL_GENERIC),
                   "DataShare::Watch");
    BML_AS_REQUIRE(reg,
                   engine->RegisterObjectMethod(
                       "DataShare",
                       "int Watch(const string &in key, DataShareCallback@+ callback, "
                       "DataShareHandle@ &out handle, bool emitInitial = false) const",
                       BML_AS_GENERIC_METHOD(&ScriptDataShareView::Watch2), asCALL_GENERIC),
                   "DataShare::Watch(handle)");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript DataShare members.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript DataShare members.", asERROR);
}

} // namespace BML
