#include "AngelScript/Bindings/ScriptBindingsImc.h"

#include <cstdint>
#include <new>
#include <string>

#include "AngelScript/Bindings/ScriptBindingContext.h"
#include "AngelScript/Bindings/ScriptBindingHelpers.h"
#include "AngelScript/ScriptFunctionSupport.h"
#include "AngelScript/ScriptImcRecord.h"
#include "AngelScript/ScriptImcService.h"
#include "AngelScript/ScriptModContextView.h"
#include "AngelScript/ScriptStringInterop.h"

namespace BML {
namespace {

using Bindings::RegisterRefMethods;

ScriptImcRecord *CreateImcRecord() {
    ScriptImcRecord *record = CreateScriptImcRecord();
    if (!record)
        ScriptStringInterop::RaiseActiveException("Unable to allocate generated IMC record storage.");
    return record;
}

void ReleaseBorrowedImcReply(ScriptImcReply *) {}

int DetailIsImcRpcAvailable(const ScriptModContextView &context,
                            const std::string &route,
                            bool &available) {
    return context.IsImcRpcAvailable(route, available);
}

ScriptImcRequestRef *DetailCallImc(const ScriptModContextView &context,
                                   const std::string &route,
                                   const std::string &requestPayload,
                                   const std::string &responsePayload,
                                   const ScriptImcRecord &request,
                                   asIScriptFunction *callback,
                                   uint32_t timeoutMs) {
    return context.CallImc(route, requestPayload, responsePayload, request, callback, timeoutMs);
}

ScriptImcSubscriptionRef *DetailSubscribeImc(const ScriptModContextView &context,
                                             const std::string &topic,
                                             const std::string &payload,
                                             asIScriptFunction *callback,
                                             uint32_t capacity) {
    return context.SubscribeImc(topic, payload, callback, capacity);
}

int DetailPublishImc(const ScriptModContextView &context,
                     const std::string &topic,
                     const std::string &payload,
                     const ScriptImcRecord &message,
                     uint64_t &delivered) {
    return context.PublishImc(topic, payload, message, delivered);
}

int DetailGetImcSubscriberCount(const ScriptModContextView &context,
                                const std::string &topic,
                                uint64_t &count) {
    return context.GetImcSubscriberCount(topic, count);
}

ScriptImcProviderRef *DetailOpenImcProvider(const ScriptModContextView &context) {
    return context.OpenImcProvider();
}

} // namespace

int RegisterScriptImcTypes(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    {
        ScopedScriptNamespace ns(engine, "BML");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("ImcRequestRef", 0, asOBJ_REF),
                       "class ImcRequestRef");
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("ImcSubscriptionRef", 0, asOBJ_REF),
                       "class ImcSubscriptionRef");
    }
    {
        ScopedScriptNamespace ns(engine, "BML::Detail");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML::Detail");
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("ImcRecord", 0, asOBJ_REF),
                       "class BML::Detail::ImcRecord");
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("ImcReply", 0, asOBJ_REF | asOBJ_SCOPED),
                       "class BML::Detail::ImcReply");
        BML_AS_REQUIRE(reg, engine->RegisterObjectType("ImcProviderRef", 0, asOBJ_REF),
                       "class BML::Detail::ImcProviderRef");
    }
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript IMC types.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript IMC types.", asERROR);
}

int RegisterScriptImcFuncdefs(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    ScopedScriptNamespace ns(engine, "BML::Detail");
    BML_AS_REQUIRE(reg, ns.Status(), "namespace BML::Detail");

    BML_AS_REQUIRE(reg,
                   engine->RegisterFuncdef("void ImcCompletion(int status, const ImcRecord &in record)"),
                   "funcdef BML::Detail::ImcCompletion");
    BML_AS_REQUIRE(reg,
                   engine->RegisterFuncdef("void ImcTopicCallback(int status, const ImcRecord &in record)"),
                   "funcdef BML::Detail::ImcTopicCallback");
    BML_AS_REQUIRE(reg,
                   engine->RegisterFuncdef("void ImcRpcHandler(const ImcRecord &in request, ImcReply &inout reply)"),
                   "funcdef BML::Detail::ImcRpcHandler");
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript IMC funcdefs.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript IMC funcdefs.", asERROR);
}

int RegisterScriptImcMembers(ScriptRegistrationContext &reg) try {
    asIScriptEngine *engine = reg.Engine();
    {
        ScopedScriptNamespace ns(engine, "BML");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML");

        if (RegisterRefMethods<ScriptImcRequestRef>(reg, "ImcRequestRef") < 0)
            return asERROR;
        if (RegisterRefMethods<ScriptImcSubscriptionRef>(reg, "ImcSubscriptionRef") < 0)
            return asERROR;

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcRequestRef", "bool get_IsValid() const",
                                                    asMETHOD(ScriptImcRequestRef, IsValid),
                                                    asCALL_THISCALL),
                       "ImcRequestRef::IsValid");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcRequestRef", "bool get_IsComplete() const",
                                                    asMETHOD(ScriptImcRequestRef, IsComplete),
                                                    asCALL_THISCALL),
                       "ImcRequestRef::IsComplete");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcRequestRef", "int get_Status() const",
                                                    asMETHOD(ScriptImcRequestRef, GetStatus),
                                                    asCALL_THISCALL),
                       "ImcRequestRef::Status");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcRequestRef", "int Cancel()",
                                                    asMETHOD(ScriptImcRequestRef, Cancel),
                                                    asCALL_THISCALL),
                       "ImcRequestRef::Cancel");

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcSubscriptionRef", "bool get_IsValid() const",
                                                    asMETHOD(ScriptImcSubscriptionRef, IsValid),
                                                    asCALL_THISCALL),
                       "ImcSubscriptionRef::IsValid");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcSubscriptionRef", "int get_Status() const",
                                                    asMETHOD(ScriptImcSubscriptionRef, GetStatus),
                                                    asCALL_THISCALL),
                       "ImcSubscriptionRef::Status");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcSubscriptionRef",
                                                    "int GetDroppedCount(uint64 &out count) const",
                                                    asMETHOD(ScriptImcSubscriptionRef, GetDroppedCount),
                                                    asCALL_THISCALL),
                       "ImcSubscriptionRef::GetDroppedCount");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcSubscriptionRef", "int Cancel()",
                                                    asMETHOD(ScriptImcSubscriptionRef, Cancel),
                                                    asCALL_THISCALL),
                       "ImcSubscriptionRef::Cancel");
    }

    {
        ScopedScriptNamespace ns(engine, "BML::Detail");
        BML_AS_REQUIRE(reg, ns.Status(), "namespace BML::Detail");

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectBehaviour("ImcRecord", asBEHAVE_FACTORY,
                                                       "ImcRecord@ f()", asFUNCTION(CreateImcRecord),
                                                       asCALL_CDECL),
                       "BML::Detail::ImcRecord factory");
        if (RegisterRefMethods<ScriptImcRecord>(reg, "ImcRecord") < 0)
            return asERROR;
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectBehaviour("ImcReply", asBEHAVE_RELEASE, "void f()",
                                                       asFUNCTION(ReleaseBorrowedImcReply),
                                                       asCALL_CDECL_OBJLAST),
                       "BML::Detail::ImcReply release");
        if (RegisterRefMethods<ScriptImcProviderRef>(reg, "ImcProviderRef") < 0)
            return asERROR;

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcRecord", "int get_Status() const",
                                                    asMETHOD(ScriptImcRecord, GetStatus),
                                                    asCALL_THISCALL),
                       "BML::Detail::ImcRecord::Status");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcRecord", "bool Has(uint id) const",
                                                    asMETHOD(ScriptImcRecord, Has),
                                                    asCALL_THISCALL),
                       "BML::Detail::ImcRecord::Has");

#define BML_AS_REGISTER_IMC_RECORD_METHOD(declaration, method)                                     \
    BML_AS_REQUIRE(reg, engine->RegisterObjectMethod("ImcRecord", declaration, method,             \
                   asCALL_THISCALL), declaration)

        BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteBool(uint id, bool value)", asMETHOD(ScriptImcRecord, WriteBool));
        BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteInt(uint id, int value)", asMETHOD(ScriptImcRecord, WriteInt));
        BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteFloat(uint id, float value)", asMETHOD(ScriptImcRecord, WriteFloat));
        BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteInt64(uint id, int64 value)", asMETHOD(ScriptImcRecord, WriteInt64));
        BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteUInt64(uint id, uint64 value)", asMETHOD(ScriptImcRecord, WriteUInt64));
        BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteDouble(uint id, double value)", asMETHOD(ScriptImcRecord, WriteDouble));
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcRecord", "void WriteString(uint id, const string &in value)",
                                                    BML_AS_GENERIC_METHOD(&ScriptImcRecord::WriteString),
                                                    asCALL_GENERIC),
                       "BML::Detail::ImcRecord::WriteString");
        BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteBytes(uint id, const array<uint8> &in values)", asMETHOD(ScriptImcRecord, WriteBytes));
        BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteObject(uint id, CKObject@ value)", asMETHOD(ScriptImcRecord, WriteObject));
        BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteVec2(uint id, const BML::Vec2 &in value)", asMETHOD(ScriptImcRecord, WriteVec2));
        BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteVec3(uint id, const BML::Vec3 &in value)", asMETHOD(ScriptImcRecord, WriteVec3));
        BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteMat4(uint id, const BML::Mat4 &in value)", asMETHOD(ScriptImcRecord, WriteMat4));
        BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteBoolArray(uint id, const array<bool> &in values)", asMETHOD(ScriptImcRecord, WriteBoolArray));
        BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteIntArray(uint id, const array<int> &in values)", asMETHOD(ScriptImcRecord, WriteIntArray));
        BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteFloatArray(uint id, const array<float> &in values)", asMETHOD(ScriptImcRecord, WriteFloatArray));
        BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteInt64Array(uint id, const array<int64> &in values)", asMETHOD(ScriptImcRecord, WriteInt64Array));
        BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteUInt64Array(uint id, const array<uint64> &in values)", asMETHOD(ScriptImcRecord, WriteUInt64Array));
        BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteDoubleArray(uint id, const array<double> &in values)", asMETHOD(ScriptImcRecord, WriteDoubleArray));
        BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteStringArray(uint id, const array<string> &in values)", asMETHOD(ScriptImcRecord, WriteStringArray));
        BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteObjectArray(uint id, const array<CKObject@> &in values)", asMETHOD(ScriptImcRecord, WriteObjectArray));
        // Avoid instantiating array<BML::T> during registration so RemoveConfigGroup stays clean.
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcRecord", "void WriteVec2Array(uint id, const ? &in values)",
                                                    BML_AS_GENERIC_METHOD(&ScriptImcRecord::WriteVec2Array),
                                                    asCALL_GENERIC),
                       "BML::Detail::ImcRecord::WriteVec2Array");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcRecord", "void WriteVec3Array(uint id, const ? &in values)",
                                                    BML_AS_GENERIC_METHOD(&ScriptImcRecord::WriteVec3Array),
                                                    asCALL_GENERIC),
                       "BML::Detail::ImcRecord::WriteVec3Array");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcRecord", "void WriteMat4Array(uint id, const ? &in values)",
                                                    BML_AS_GENERIC_METHOD(&ScriptImcRecord::WriteMat4Array),
                                                    asCALL_GENERIC),
                       "BML::Detail::ImcRecord::WriteMat4Array");

        BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadBool(uint id, bool &out value) const", asMETHOD(ScriptImcRecord, ReadBool));
        BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadInt(uint id, int &out value) const", asMETHOD(ScriptImcRecord, ReadInt));
        BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadFloat(uint id, float &out value) const", asMETHOD(ScriptImcRecord, ReadFloat));
        BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadInt64(uint id, int64 &out value) const", asMETHOD(ScriptImcRecord, ReadInt64));
        BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadUInt64(uint id, uint64 &out value) const", asMETHOD(ScriptImcRecord, ReadUInt64));
        BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadDouble(uint id, double &out value) const", asMETHOD(ScriptImcRecord, ReadDouble));
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcRecord", "int ReadString(uint id, string &out value) const",
                                                    BML_AS_GENERIC_METHOD(&ScriptImcRecord::ReadString),
                                                    asCALL_GENERIC),
                       "BML::Detail::ImcRecord::ReadString");
        BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadBytes(uint id, array<uint8> &out values) const", asMETHOD(ScriptImcRecord, ReadBytes));
        BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadObject(uint id, CKObject@ &out value) const", asMETHOD(ScriptImcRecord, ReadObject));
        BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadVec2(uint id, BML::Vec2 &out value) const", asMETHOD(ScriptImcRecord, ReadVec2));
        BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadVec3(uint id, BML::Vec3 &out value) const", asMETHOD(ScriptImcRecord, ReadVec3));
        BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadMat4(uint id, BML::Mat4 &out value) const", asMETHOD(ScriptImcRecord, ReadMat4));
        BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadBoolArray(uint id, array<bool> &out values) const", asMETHOD(ScriptImcRecord, ReadBoolArray));
        BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadIntArray(uint id, array<int> &out values) const", asMETHOD(ScriptImcRecord, ReadIntArray));
        BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadFloatArray(uint id, array<float> &out values) const", asMETHOD(ScriptImcRecord, ReadFloatArray));
        BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadInt64Array(uint id, array<int64> &out values) const", asMETHOD(ScriptImcRecord, ReadInt64Array));
        BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadUInt64Array(uint id, array<uint64> &out values) const", asMETHOD(ScriptImcRecord, ReadUInt64Array));
        BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadDoubleArray(uint id, array<double> &out values) const", asMETHOD(ScriptImcRecord, ReadDoubleArray));
        BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadStringArray(uint id, array<string> &out values) const", asMETHOD(ScriptImcRecord, ReadStringArray));
        BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadObjectArray(uint id, array<CKObject@> &out values) const", asMETHOD(ScriptImcRecord, ReadObjectArray));
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcRecord", "int ReadVec2Array(uint id, ? &out values) const",
                                                    BML_AS_GENERIC_METHOD(&ScriptImcRecord::ReadVec2Array),
                                                    asCALL_GENERIC),
                       "BML::Detail::ImcRecord::ReadVec2Array");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcRecord", "int ReadVec3Array(uint id, ? &out values) const",
                                                    BML_AS_GENERIC_METHOD(&ScriptImcRecord::ReadVec3Array),
                                                    asCALL_GENERIC),
                       "BML::Detail::ImcRecord::ReadVec3Array");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcRecord", "int ReadMat4Array(uint id, ? &out values) const",
                                                    BML_AS_GENERIC_METHOD(&ScriptImcRecord::ReadMat4Array),
                                                    asCALL_GENERIC),
                       "BML::Detail::ImcRecord::ReadMat4Array");
#undef BML_AS_REGISTER_IMC_RECORD_METHOD

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcReply", "void Complete(int status)",
                                                    asMETHODPR(ScriptImcReply, Complete, (int), void),
                                                    asCALL_THISCALL),
                       "BML::Detail::ImcReply::Complete(int)");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "ImcReply", "void Complete(int status, const ImcRecord &in record)",
                           asMETHODPR(ScriptImcReply, Complete, (int, const ScriptImcRecord &), void),
                           asCALL_THISCALL),
                       "BML::Detail::ImcReply::Complete(int, ImcRecord)");

        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcProviderRef", "bool get_IsOpen() const",
                                                    asMETHOD(ScriptImcProviderRef, IsOpen),
                                                    asCALL_THISCALL),
                       "BML::Detail::ImcProviderRef::IsOpen");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcProviderRef", "int get_Status() const",
                                                    asMETHOD(ScriptImcProviderRef, GetStatus),
                                                    asCALL_THISCALL),
                       "BML::Detail::ImcProviderRef::Status");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "ImcProviderRef",
                           "int _RegisterRpc(const string &in route, const string &in requestPayload, "
                           "const string &in responsePayload, ImcRpcHandler@+ handler)",
                           BML_AS_GENERIC_METHOD(&ScriptImcProviderRef::RegisterRpc),
                           asCALL_GENERIC),
                       "BML::Detail::ImcProviderRef::_RegisterRpc");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "ImcProviderRef", "int _UnregisterRpc(const string &in route)",
                           BML_AS_GENERIC_METHOD(&ScriptImcProviderRef::UnregisterRpc),
                           asCALL_GENERIC),
                       "BML::Detail::ImcProviderRef::_UnregisterRpc");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "ImcProviderRef",
                           "int _Publish(const string &in topic, const string &in payload, "
                           "const ImcRecord &in message, uint64 &out delivered)",
                           BML_AS_GENERIC_METHOD(&ScriptImcProviderRef::Publish), asCALL_GENERIC),
                       "BML::Detail::ImcProviderRef::_Publish");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod(
                           "ImcProviderRef",
                           "int _GetSubscriberCount(const string &in topic, uint64 &out count) const",
                           BML_AS_GENERIC_METHOD(&ScriptImcProviderRef::GetSubscriberCount),
                           asCALL_GENERIC),
                       "BML::Detail::ImcProviderRef::_GetSubscriberCount");
        BML_AS_REQUIRE(reg,
                       engine->RegisterObjectMethod("ImcProviderRef", "int Close()",
                                                    asMETHOD(ScriptImcProviderRef, Close),
                                                    asCALL_THISCALL),
                       "BML::Detail::ImcProviderRef::Close");

        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction(
                           "int IsImcRpcAvailable(const BML::Context &in ctx, const string &in route, "
                           "bool &out available)",
                           BML_AS_GENERIC_FUNCTION(&DetailIsImcRpcAvailable), asCALL_GENERIC),
                       "BML::Detail::IsImcRpcAvailable");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction(
                           "BML::ImcRequestRef@ CallImc(const BML::Context &in ctx, const string &in route, "
                           "const string &in requestPayload, const string &in responsePayload, "
                           "const BML::Detail::ImcRecord &in request, BML::Detail::ImcCompletion@+ callback, "
                           "uint timeoutMs = 5000)",
                           BML_AS_GENERIC_FUNCTION(&DetailCallImc), asCALL_GENERIC),
                       "BML::Detail::CallImc");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction(
                           "BML::ImcSubscriptionRef@ SubscribeImc(const BML::Context &in ctx, "
                           "const string &in topic, const string &in payload, "
                           "BML::Detail::ImcTopicCallback@+ callback, uint capacity = 256)",
                           BML_AS_GENERIC_FUNCTION(&DetailSubscribeImc), asCALL_GENERIC),
                       "BML::Detail::SubscribeImc");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction(
                           "int PublishImc(const BML::Context &in ctx, const string &in topic, "
                           "const string &in payload, const BML::Detail::ImcRecord &in message, "
                           "uint64 &out delivered)",
                           BML_AS_GENERIC_FUNCTION(&DetailPublishImc), asCALL_GENERIC),
                       "BML::Detail::PublishImc");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction(
                           "int GetImcSubscriberCount(const BML::Context &in ctx, const string &in topic, "
                           "uint64 &out count)",
                           BML_AS_GENERIC_FUNCTION(&DetailGetImcSubscriberCount), asCALL_GENERIC),
                       "BML::Detail::GetImcSubscriberCount");
        BML_AS_REQUIRE(reg,
                       engine->RegisterGlobalFunction(
                           "BML::Detail::ImcProviderRef@ OpenImcProvider(const BML::Context &in ctx)",
                           BML_AS_GENERIC_FUNCTION(&DetailOpenImcProvider), asCALL_GENERIC),
                       "BML::Detail::OpenImcProvider");
    }
    return asSUCCESS;
} catch (const std::bad_alloc &) {
    return reg.Fail("Out of memory registering BML AngelScript IMC members.", asOUT_OF_MEMORY);
} catch (...) {
    return reg.Fail("Unexpected error registering BML AngelScript IMC members.", asERROR);
}

} // namespace BML
