static BML::ScriptImcRecord *BMLAS_CreateImcRecord() {
    return BMLAS_ReportOutOfMemory(
        BML::CreateScriptImcRecord(),
        "Unable to allocate generated IMC record storage.");
}

static void BMLAS_ReleaseBorrowedImcReply(BML::ScriptImcReply *) {}

static const ScriptFunction kImcRecordMethods[] = {
    {"int get_Status() const", asMETHOD(BML::ScriptImcRecord, GetStatus), asCALL_THISCALL},
    {"bool Has(uint id) const", asMETHOD(BML::ScriptImcRecord, Has), asCALL_THISCALL},
    {"void WriteBool(uint id, bool value)", asMETHOD(BML::ScriptImcRecord, WriteBool), asCALL_THISCALL},
    {"void WriteInt(uint id, int value)", asMETHOD(BML::ScriptImcRecord, WriteInt), asCALL_THISCALL},
    {"void WriteFloat(uint id, float value)", asMETHOD(BML::ScriptImcRecord, WriteFloat), asCALL_THISCALL},
    {"void WriteInt64(uint id, int64 value)", asMETHOD(BML::ScriptImcRecord, WriteInt64), asCALL_THISCALL},
    {"void WriteUInt64(uint id, uint64 value)", asMETHOD(BML::ScriptImcRecord, WriteUInt64), asCALL_THISCALL},
    {"void WriteDouble(uint id, double value)", asMETHOD(BML::ScriptImcRecord, WriteDouble), asCALL_THISCALL},
    {"void WriteString(uint id, const string &in value)", BML_AS_GENERIC_METHOD(&BML::ScriptImcRecord::WriteString), asCALL_GENERIC},
    {"void WriteBytes(uint id, const array<uint8> &in values)", asMETHOD(BML::ScriptImcRecord, WriteBytes), asCALL_THISCALL},
    {"void WriteObject(uint id, CKObject@ value)", asMETHOD(BML::ScriptImcRecord, WriteObject), asCALL_THISCALL},
    {"void WriteVec2(uint id, const BML::Vec2 &in value)", asMETHOD(BML::ScriptImcRecord, WriteVec2), asCALL_THISCALL},
    {"void WriteVec3(uint id, const BML::Vec3 &in value)", asMETHOD(BML::ScriptImcRecord, WriteVec3), asCALL_THISCALL},
    {"void WriteMat4(uint id, const BML::Mat4 &in value)", asMETHOD(BML::ScriptImcRecord, WriteMat4), asCALL_THISCALL},
    {"void WriteBoolArray(uint id, const array<bool> &in values)", asMETHOD(BML::ScriptImcRecord, WriteBoolArray), asCALL_THISCALL},
    {"void WriteIntArray(uint id, const array<int> &in values)", asMETHOD(BML::ScriptImcRecord, WriteIntArray), asCALL_THISCALL},
    {"void WriteFloatArray(uint id, const array<float> &in values)", asMETHOD(BML::ScriptImcRecord, WriteFloatArray), asCALL_THISCALL},
    {"void WriteInt64Array(uint id, const array<int64> &in values)", asMETHOD(BML::ScriptImcRecord, WriteInt64Array), asCALL_THISCALL},
    {"void WriteUInt64Array(uint id, const array<uint64> &in values)", asMETHOD(BML::ScriptImcRecord, WriteUInt64Array), asCALL_THISCALL},
    {"void WriteDoubleArray(uint id, const array<double> &in values)", asMETHOD(BML::ScriptImcRecord, WriteDoubleArray), asCALL_THISCALL},
    {"void WriteStringArray(uint id, const array<string> &in values)", BML_AS_GENERIC_METHOD(&BML::ScriptImcRecord::WriteStringArray), asCALL_GENERIC},
    {"void WriteObjectArray(uint id, const array<CKObject@> &in values)", asMETHOD(BML::ScriptImcRecord, WriteObjectArray), asCALL_THISCALL},
    {"void WriteVec2Array(uint id, const ? &in values)", BML_AS_GENERIC_METHOD(&BML::ScriptImcRecord::WriteVec2Array), asCALL_GENERIC},
    {"void WriteVec3Array(uint id, const ? &in values)", BML_AS_GENERIC_METHOD(&BML::ScriptImcRecord::WriteVec3Array), asCALL_GENERIC},
    {"void WriteMat4Array(uint id, const ? &in values)", BML_AS_GENERIC_METHOD(&BML::ScriptImcRecord::WriteMat4Array), asCALL_GENERIC},
    {"int ReadBool(uint id, bool &out value) const", asMETHOD(BML::ScriptImcRecord, ReadBool), asCALL_THISCALL},
    {"int ReadInt(uint id, int &out value) const", asMETHOD(BML::ScriptImcRecord, ReadInt), asCALL_THISCALL},
    {"int ReadFloat(uint id, float &out value) const", asMETHOD(BML::ScriptImcRecord, ReadFloat), asCALL_THISCALL},
    {"int ReadInt64(uint id, int64 &out value) const", asMETHOD(BML::ScriptImcRecord, ReadInt64), asCALL_THISCALL},
    {"int ReadUInt64(uint id, uint64 &out value) const", asMETHOD(BML::ScriptImcRecord, ReadUInt64), asCALL_THISCALL},
    {"int ReadDouble(uint id, double &out value) const", asMETHOD(BML::ScriptImcRecord, ReadDouble), asCALL_THISCALL},
    {"int ReadString(uint id, string &out value) const", BML_AS_GENERIC_METHOD(&BML::ScriptImcRecord::ReadString), asCALL_GENERIC},
    {"int ReadBytes(uint id, array<uint8> &out values) const", asMETHOD(BML::ScriptImcRecord, ReadBytes), asCALL_THISCALL},
    {"int ReadObject(uint id, CKObject@ &out value) const", asMETHOD(BML::ScriptImcRecord, ReadObject), asCALL_THISCALL},
    {"int ReadVec2(uint id, BML::Vec2 &out value) const", asMETHOD(BML::ScriptImcRecord, ReadVec2), asCALL_THISCALL},
    {"int ReadVec3(uint id, BML::Vec3 &out value) const", asMETHOD(BML::ScriptImcRecord, ReadVec3), asCALL_THISCALL},
    {"int ReadMat4(uint id, BML::Mat4 &out value) const", asMETHOD(BML::ScriptImcRecord, ReadMat4), asCALL_THISCALL},
    {"int ReadBoolArray(uint id, array<bool> &out values) const", asMETHOD(BML::ScriptImcRecord, ReadBoolArray), asCALL_THISCALL},
    {"int ReadIntArray(uint id, array<int> &out values) const", asMETHOD(BML::ScriptImcRecord, ReadIntArray), asCALL_THISCALL},
    {"int ReadFloatArray(uint id, array<float> &out values) const", asMETHOD(BML::ScriptImcRecord, ReadFloatArray), asCALL_THISCALL},
    {"int ReadInt64Array(uint id, array<int64> &out values) const", asMETHOD(BML::ScriptImcRecord, ReadInt64Array), asCALL_THISCALL},
    {"int ReadUInt64Array(uint id, array<uint64> &out values) const", asMETHOD(BML::ScriptImcRecord, ReadUInt64Array), asCALL_THISCALL},
    {"int ReadDoubleArray(uint id, array<double> &out values) const", asMETHOD(BML::ScriptImcRecord, ReadDoubleArray), asCALL_THISCALL},
    {"int ReadStringArray(uint id, array<string> &out values) const", BML_AS_GENERIC_METHOD(&BML::ScriptImcRecord::ReadStringArray), asCALL_GENERIC},
    {"int ReadObjectArray(uint id, array<CKObject@> &out values) const", asMETHOD(BML::ScriptImcRecord, ReadObjectArray), asCALL_THISCALL},
    {"int ReadVec2Array(uint id, ? &out values) const", BML_AS_GENERIC_METHOD(&BML::ScriptImcRecord::ReadVec2Array), asCALL_GENERIC},
    {"int ReadVec3Array(uint id, ? &out values) const", BML_AS_GENERIC_METHOD(&BML::ScriptImcRecord::ReadVec3Array), asCALL_GENERIC},
    {"int ReadMat4Array(uint id, ? &out values) const", BML_AS_GENERIC_METHOD(&BML::ScriptImcRecord::ReadMat4Array), asCALL_GENERIC},
};

static const ScriptFunction kImcReplyMethods[] = {
    {"void Complete(int status)", asMETHODPR(BML::ScriptImcReply, Complete, (int), void), asCALL_THISCALL},
    {"void Complete(int status, const ImcRecord &in record)", asMETHODPR(BML::ScriptImcReply, Complete, (int, const BML::ScriptImcRecord &), void), asCALL_THISCALL},
};

static const ScriptFunction kImcProviderRefMethods[] = {
    {"bool get_IsOpen() const", asMETHOD(BML::ScriptImcProviderRef, IsOpen), asCALL_THISCALL},
    {"int get_Status() const", asMETHOD(BML::ScriptImcProviderRef, GetStatus), asCALL_THISCALL},
    {"int _RegisterRpc(const string &in route, const string &in requestPayload, const string &in responsePayload, ImcRpcHandler@+ handler)", BML_AS_GENERIC_METHOD(&BML::ScriptImcProviderRef::RegisterRpc), asCALL_GENERIC},
    {"int _UnregisterRpc(const string &in route)", BML_AS_GENERIC_METHOD(&BML::ScriptImcProviderRef::UnregisterRpc), asCALL_GENERIC},
    {"int _Publish(const string &in topic, const string &in payload, const ImcRecord &in message, uint64 &out delivered)", BML_AS_GENERIC_METHOD(&BML::ScriptImcProviderRef::Publish), asCALL_GENERIC},
    {"int _GetSubscriberCount(const string &in topic, uint64 &out count) const", BML_AS_GENERIC_METHOD(&BML::ScriptImcProviderRef::GetSubscriberCount), asCALL_GENERIC},
    {"int Close()", asMETHOD(BML::ScriptImcProviderRef, Close), asCALL_THISCALL},
};

namespace ImcBridge {
// Adapt the same context methods used by previously generated 0.3.x facades.
template <auto Method> struct Bridge;
template <typename R, typename... Args, R (BML::ScriptModContextView::*Method)(Args...) const>
struct Bridge<Method> {
    static R Invoke(const BML::ScriptModContextView &ctx, Args... args) {
        return (ctx.*Method)(args...);
    }
};

static const ScriptFunction Functions[] = {
    {"int IsImcRpcAvailable(const BML::ModContext &in ctx, const string &in route, bool &out available)",
     BML_AS_GENERIC_FUNCTION(&Bridge<&BML::ScriptModContextView::IsImcRpcAvailable>::Invoke), asCALL_GENERIC},
    {"BML::ImcRequestRef@ CallImc(const BML::ModContext &in ctx, const string &in route, const string &in requestPayload, const string &in responsePayload, const BML::Detail::ImcRecord &in request, BML::Detail::ImcCompletion@+ callback, uint timeoutMs = 5000)",
     BML_AS_GENERIC_FUNCTION(&Bridge<&BML::ScriptModContextView::CallImc>::Invoke), asCALL_GENERIC},
    {"BML::ImcSubscriptionRef@ SubscribeImc(const BML::ModContext &in ctx, const string &in topic, const string &in payload, BML::Detail::ImcTopicCallback@+ callback, uint capacity = 256)",
     BML_AS_GENERIC_FUNCTION(&Bridge<&BML::ScriptModContextView::SubscribeImc>::Invoke), asCALL_GENERIC},
    {"int PublishImc(const BML::ModContext &in ctx, const string &in topic, const string &in payload, const BML::Detail::ImcRecord &in message, uint64 &out delivered)",
     BML_AS_GENERIC_FUNCTION(&Bridge<&BML::ScriptModContextView::PublishImc>::Invoke), asCALL_GENERIC},
    {"int GetImcSubscriberCount(const BML::ModContext &in ctx, const string &in topic, uint64 &out count)",
     BML_AS_GENERIC_FUNCTION(&Bridge<&BML::ScriptModContextView::GetImcSubscriberCount>::Invoke), asCALL_GENERIC},
    {"BML::Detail::ImcProviderRef@ OpenImcProvider(const BML::ModContext &in ctx)",
     BML_AS_GENERIC_FUNCTION(&Bridge<&BML::ScriptModContextView::OpenImcProvider>::Invoke), asCALL_GENERIC},
};
} // namespace ImcBridge

static const ScriptFunctionGroup kImcMethods[] = {
    {"ImcRecord", kImcRecordMethods},
    {"ImcReply", kImcReplyMethods},
    {"ImcProviderRef", kImcProviderRefMethods},
};

int RegisterScriptImcBridge(asIScriptEngine *engine, const char **errorMessage) {
    BML::ScopedScriptNamespace ns(engine, "BML::Detail");
    BML_AS_REGISTER(ns.Status(), "BML::Detail");
    BML_AS_REGISTER(engine->RegisterObjectType("ImcRecord", 0, asOBJ_REF),
                    "class BML::Detail::ImcRecord");
    BML_AS_REGISTER(engine->RegisterObjectType(
                        "ImcReply", 0, asOBJ_REF | asOBJ_SCOPED),
                    "class BML::Detail::ImcReply");
    BML_AS_REGISTER(engine->RegisterObjectType("ImcProviderRef", 0, asOBJ_REF),
                    "class BML::Detail::ImcProviderRef");

    BML_AS_REGISTER(engine->RegisterObjectBehaviour(
                        "ImcRecord", asBEHAVE_FACTORY, "ImcRecord@ f()",
                        asFUNCTION(BMLAS_CreateImcRecord), asCALL_CDECL),
                    "BML::Detail::ImcRecord factory");
    BML_AS_REGISTER(engine->RegisterObjectBehaviour(
                        "ImcReply", asBEHAVE_RELEASE, "void f()",
                        asFUNCTION(BMLAS_ReleaseBorrowedImcReply), asCALL_CDECL_OBJLAST),
                    "BML::Detail::ImcReply release");

    BML::ScriptRegistrationContext reg{engine, errorMessage, "IMC"};
    try {
        BML::Bindings::RegisterRefMethods<BML::ScriptImcRecord>(reg, "ImcRecord");
        BML::Bindings::RegisterRefMethods<BML::ScriptImcProviderRef>(reg, "ImcProviderRef");
    } catch (const std::exception &e) {
        return reg.Fail(e.what());
    }

    BML_AS_REGISTER(engine->RegisterFuncdef(
                        "void ImcCompletion(int status, const ImcRecord &in record)"),
                    "funcdef BML::Detail::ImcCompletion");
    BML_AS_REGISTER(engine->RegisterFuncdef(
                        "void ImcTopicCallback(int status, const ImcRecord &in record)"),
                    "funcdef BML::Detail::ImcTopicCallback");
    BML_AS_REGISTER(engine->RegisterFuncdef(
                        "void ImcRpcHandler(const ImcRecord &in request, ImcReply &inout reply)"),
                    "funcdef BML::Detail::ImcRpcHandler");

    for (const auto &[owner, methods] : kImcMethods)
        for (const auto &[decl, fn, convention] : methods)
            BML_AS_REGISTER_FOR(owner, engine->RegisterObjectMethod(owner, decl, fn, convention), decl);
    return asSUCCESS;
}
