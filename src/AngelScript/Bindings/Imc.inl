static BML::ScriptImcRecord *BMLAS_CreateImcRecord() {
    return BMLAS_ReportOutOfMemory(
        BML::CreateScriptImcRecord(),
        "Unable to allocate generated IMC record storage.");
}

static void BMLAS_ReleaseBorrowedImcReply(BML::ScriptImcReply *) {}

int RegisterScriptImcBridge(asIScriptEngine *engine, const char **errorMessage) {
    BML_AS_REGISTER(engine->SetDefaultNamespace("BML::Detail"),
                    "namespace BML::Detail");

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
                        "ImcRecord", asBEHAVE_ADDREF, "void f()",
                        asMETHOD(BML::ScriptImcRecord, AddRef), asCALL_THISCALL),
                    "BML::Detail::ImcRecord addref");
    BML_AS_REGISTER(engine->RegisterObjectBehaviour(
                        "ImcRecord", asBEHAVE_RELEASE, "void f()",
                        asMETHOD(BML::ScriptImcRecord, Release), asCALL_THISCALL),
                    "BML::Detail::ImcRecord release");
    BML_AS_REGISTER(engine->RegisterObjectBehaviour(
                        "ImcReply", asBEHAVE_RELEASE, "void f()",
                        asFUNCTION(BMLAS_ReleaseBorrowedImcReply), asCALL_CDECL_OBJLAST),
                    "BML::Detail::ImcReply release");
    BML_AS_REGISTER(engine->RegisterObjectBehaviour(
                        "ImcProviderRef", asBEHAVE_ADDREF, "void f()",
                        asMETHOD(BML::ScriptImcProviderRef, AddRef), asCALL_THISCALL),
                    "BML::Detail::ImcProviderRef addref");
    BML_AS_REGISTER(engine->RegisterObjectBehaviour(
                        "ImcProviderRef", asBEHAVE_RELEASE, "void f()",
                        asMETHOD(BML::ScriptImcProviderRef, Release), asCALL_THISCALL),
                    "BML::Detail::ImcProviderRef release");

    BML_AS_REGISTER(engine->RegisterFuncdef(
                        "void ImcCompletion(int status, const ImcRecord &in record)"),
                    "funcdef BML::Detail::ImcCompletion");
    BML_AS_REGISTER(engine->RegisterFuncdef(
                        "void ImcTopicCallback(int status, const ImcRecord &in record)"),
                    "funcdef BML::Detail::ImcTopicCallback");
    BML_AS_REGISTER(engine->RegisterFuncdef(
                        "void ImcRpcHandler(const ImcRecord &in request, ImcReply &inout reply)"),
                    "funcdef BML::Detail::ImcRpcHandler");

    BML_AS_REGISTER(engine->RegisterObjectMethod(
                        "ImcRecord", "int get_Status() const",
                        asMETHOD(BML::ScriptImcRecord, GetStatus), asCALL_THISCALL),
                    "int BML::Detail::ImcRecord::get_Status() const");
    BML_AS_REGISTER(engine->RegisterObjectMethod(
                        "ImcRecord", "bool Has(uint id) const",
                        asMETHOD(BML::ScriptImcRecord, Has), asCALL_THISCALL),
                    "bool BML::Detail::ImcRecord::Has(uint) const");

#define BML_AS_REGISTER_IMC_RECORD_METHOD(declaration, method)                     \
    BML_AS_REGISTER(engine->RegisterObjectMethod(                                 \
                        "ImcRecord", declaration, method, asCALL_THISCALL),        \
                    declaration)

    BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteBool(uint id, bool value)", asMETHOD(BML::ScriptImcRecord, WriteBool));
    BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteInt(uint id, int value)", asMETHOD(BML::ScriptImcRecord, WriteInt));
    BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteFloat(uint id, float value)", asMETHOD(BML::ScriptImcRecord, WriteFloat));
    BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteInt64(uint id, int64 value)", asMETHOD(BML::ScriptImcRecord, WriteInt64));
    BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteUInt64(uint id, uint64 value)", asMETHOD(BML::ScriptImcRecord, WriteUInt64));
    BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteDouble(uint id, double value)", asMETHOD(BML::ScriptImcRecord, WriteDouble));
    BML_AS_REGISTER(engine->RegisterObjectMethod(
                        "ImcRecord", "void WriteString(uint id, const string &in value)",
                        BML_AS_GENERIC_METHOD(&BML::ScriptImcRecord::WriteString),
                        asCALL_GENERIC),
                    "void BML::Detail::ImcRecord::WriteString(uint, const string &in)");
    BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteBytes(uint id, const array<uint8> &in values)", asMETHOD(BML::ScriptImcRecord, WriteBytes));
    BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteObject(uint id, CKObject@ value)", asMETHOD(BML::ScriptImcRecord, WriteObject));
    BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteVec2(uint id, const BML::Vec2 &in value)", asMETHOD(BML::ScriptImcRecord, WriteVec2));
    BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteVec3(uint id, const BML::Vec3 &in value)", asMETHOD(BML::ScriptImcRecord, WriteVec3));
    BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteMat4(uint id, const BML::Mat4 &in value)", asMETHOD(BML::ScriptImcRecord, WriteMat4));
    BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteBoolArray(uint id, const array<bool> &in values)", asMETHOD(BML::ScriptImcRecord, WriteBoolArray));
    BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteIntArray(uint id, const array<int> &in values)", asMETHOD(BML::ScriptImcRecord, WriteIntArray));
    BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteFloatArray(uint id, const array<float> &in values)", asMETHOD(BML::ScriptImcRecord, WriteFloatArray));
    BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteInt64Array(uint id, const array<int64> &in values)", asMETHOD(BML::ScriptImcRecord, WriteInt64Array));
    BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteUInt64Array(uint id, const array<uint64> &in values)", asMETHOD(BML::ScriptImcRecord, WriteUInt64Array));
    BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteDoubleArray(uint id, const array<double> &in values)", asMETHOD(BML::ScriptImcRecord, WriteDoubleArray));
    BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteStringArray(uint id, const array<string> &in values)", asMETHOD(BML::ScriptImcRecord, WriteStringArray));
    BML_AS_REGISTER_IMC_RECORD_METHOD("void WriteObjectArray(uint id, const array<CKObject@> &in values)", asMETHOD(BML::ScriptImcRecord, WriteObjectArray));
    // AngelScript 2.38 config groups cannot be removed if they instantiated
    // array<BML::T> during registration. These methods take ? and still expect
    // array<Vec2/Vec3/Mat4> at the call site.
    BML_AS_REGISTER(engine->RegisterObjectMethod(
                        "ImcRecord", "void WriteVec2Array(uint id, const ? &in values)",
                        BML_AS_GENERIC_METHOD(&BML::ScriptImcRecord::WriteVec2Array),
                        asCALL_GENERIC),
                    "void BML::Detail::ImcRecord::WriteVec2Array(uint, const ? &in)");
    BML_AS_REGISTER(engine->RegisterObjectMethod(
                        "ImcRecord", "void WriteVec3Array(uint id, const ? &in values)",
                        BML_AS_GENERIC_METHOD(&BML::ScriptImcRecord::WriteVec3Array),
                        asCALL_GENERIC),
                    "void BML::Detail::ImcRecord::WriteVec3Array(uint, const ? &in)");
    BML_AS_REGISTER(engine->RegisterObjectMethod(
                        "ImcRecord", "void WriteMat4Array(uint id, const ? &in values)",
                        BML_AS_GENERIC_METHOD(&BML::ScriptImcRecord::WriteMat4Array),
                        asCALL_GENERIC),
                    "void BML::Detail::ImcRecord::WriteMat4Array(uint, const ? &in)");

    BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadBool(uint id, bool &out value) const", asMETHOD(BML::ScriptImcRecord, ReadBool));
    BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadInt(uint id, int &out value) const", asMETHOD(BML::ScriptImcRecord, ReadInt));
    BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadFloat(uint id, float &out value) const", asMETHOD(BML::ScriptImcRecord, ReadFloat));
    BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadInt64(uint id, int64 &out value) const", asMETHOD(BML::ScriptImcRecord, ReadInt64));
    BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadUInt64(uint id, uint64 &out value) const", asMETHOD(BML::ScriptImcRecord, ReadUInt64));
    BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadDouble(uint id, double &out value) const", asMETHOD(BML::ScriptImcRecord, ReadDouble));
    BML_AS_REGISTER(engine->RegisterObjectMethod(
                        "ImcRecord", "int ReadString(uint id, string &out value) const",
                        BML_AS_GENERIC_METHOD(&BML::ScriptImcRecord::ReadString),
                        asCALL_GENERIC),
                    "int BML::Detail::ImcRecord::ReadString(uint, string &out) const");
    BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadBytes(uint id, array<uint8> &out values) const", asMETHOD(BML::ScriptImcRecord, ReadBytes));
    BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadObject(uint id, CKObject@ &out value) const", asMETHOD(BML::ScriptImcRecord, ReadObject));
    BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadVec2(uint id, BML::Vec2 &out value) const", asMETHOD(BML::ScriptImcRecord, ReadVec2));
    BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadVec3(uint id, BML::Vec3 &out value) const", asMETHOD(BML::ScriptImcRecord, ReadVec3));
    BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadMat4(uint id, BML::Mat4 &out value) const", asMETHOD(BML::ScriptImcRecord, ReadMat4));
    BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadBoolArray(uint id, array<bool> &out values) const", asMETHOD(BML::ScriptImcRecord, ReadBoolArray));
    BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadIntArray(uint id, array<int> &out values) const", asMETHOD(BML::ScriptImcRecord, ReadIntArray));
    BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadFloatArray(uint id, array<float> &out values) const", asMETHOD(BML::ScriptImcRecord, ReadFloatArray));
    BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadInt64Array(uint id, array<int64> &out values) const", asMETHOD(BML::ScriptImcRecord, ReadInt64Array));
    BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadUInt64Array(uint id, array<uint64> &out values) const", asMETHOD(BML::ScriptImcRecord, ReadUInt64Array));
    BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadDoubleArray(uint id, array<double> &out values) const", asMETHOD(BML::ScriptImcRecord, ReadDoubleArray));
    BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadStringArray(uint id, array<string> &out values) const", asMETHOD(BML::ScriptImcRecord, ReadStringArray));
    BML_AS_REGISTER_IMC_RECORD_METHOD("int ReadObjectArray(uint id, array<CKObject@> &out values) const", asMETHOD(BML::ScriptImcRecord, ReadObjectArray));
    BML_AS_REGISTER(engine->RegisterObjectMethod(
                        "ImcRecord", "int ReadVec2Array(uint id, ? &out values) const",
                        BML_AS_GENERIC_METHOD(&BML::ScriptImcRecord::ReadVec2Array),
                        asCALL_GENERIC),
                    "int BML::Detail::ImcRecord::ReadVec2Array(uint, ? &out) const");
    BML_AS_REGISTER(engine->RegisterObjectMethod(
                        "ImcRecord", "int ReadVec3Array(uint id, ? &out values) const",
                        BML_AS_GENERIC_METHOD(&BML::ScriptImcRecord::ReadVec3Array),
                        asCALL_GENERIC),
                    "int BML::Detail::ImcRecord::ReadVec3Array(uint, ? &out) const");
    BML_AS_REGISTER(engine->RegisterObjectMethod(
                        "ImcRecord", "int ReadMat4Array(uint id, ? &out values) const",
                        BML_AS_GENERIC_METHOD(&BML::ScriptImcRecord::ReadMat4Array),
                        asCALL_GENERIC),
                    "int BML::Detail::ImcRecord::ReadMat4Array(uint, ? &out) const");

#undef BML_AS_REGISTER_IMC_RECORD_METHOD

    BML_AS_REGISTER(engine->RegisterObjectMethod(
                        "ImcReply", "void Complete(int status)",
                        asMETHODPR(BML::ScriptImcReply, Complete, (int), void),
                        asCALL_THISCALL),
                    "void BML::Detail::ImcReply::Complete(int)");
    BML_AS_REGISTER(engine->RegisterObjectMethod(
                        "ImcReply", "void Complete(int status, const ImcRecord &in record)",
                        asMETHODPR(BML::ScriptImcReply, Complete,
                                   (int, const BML::ScriptImcRecord &), void),
                        asCALL_THISCALL),
                    "void BML::Detail::ImcReply::Complete(int, const ImcRecord &in)");

    BML_AS_REGISTER(engine->RegisterObjectMethod(
                        "ImcProviderRef", "bool get_IsOpen() const",
                        asMETHOD(BML::ScriptImcProviderRef, IsOpen), asCALL_THISCALL),
                    "bool BML::Detail::ImcProviderRef::get_IsOpen() const");
    BML_AS_REGISTER(engine->RegisterObjectMethod(
                        "ImcProviderRef", "int get_Status() const",
                        asMETHOD(BML::ScriptImcProviderRef, GetStatus), asCALL_THISCALL),
                    "int BML::Detail::ImcProviderRef::get_Status() const");
    BML_AS_REGISTER(engine->RegisterObjectMethod(
                        "ImcProviderRef",
                        "int _RegisterRpc(const string &in route, const string &in requestPayload, const string &in responsePayload, ImcRpcHandler@+ handler)",
                        BML_AS_GENERIC_METHOD(&BML::ScriptImcProviderRef::RegisterRpc),
                        asCALL_GENERIC),
                    "int BML::Detail::ImcProviderRef::_RegisterRpc(...)");
    BML_AS_REGISTER(engine->RegisterObjectMethod(
                        "ImcProviderRef",
                        "int _UnregisterRpc(const string &in route)",
                        BML_AS_GENERIC_METHOD(&BML::ScriptImcProviderRef::UnregisterRpc),
                        asCALL_GENERIC),
                    "int BML::Detail::ImcProviderRef::_UnregisterRpc(...)");
    BML_AS_REGISTER(engine->RegisterObjectMethod(
                        "ImcProviderRef",
                        "int _Publish(const string &in topic, const string &in payload, const ImcRecord &in message, uint64 &out delivered)",
                        BML_AS_GENERIC_METHOD(&BML::ScriptImcProviderRef::Publish),
                        asCALL_GENERIC),
                    "int BML::Detail::ImcProviderRef::_Publish(...)");
    BML_AS_REGISTER(engine->RegisterObjectMethod(
                        "ImcProviderRef",
                        "int _GetSubscriberCount(const string &in topic, uint64 &out count) const",
                        BML_AS_GENERIC_METHOD(&BML::ScriptImcProviderRef::GetSubscriberCount),
                        asCALL_GENERIC),
                    "int BML::Detail::ImcProviderRef::_GetSubscriberCount(...)");
    BML_AS_REGISTER(engine->RegisterObjectMethod(
                        "ImcProviderRef", "int Close()",
                        asMETHOD(BML::ScriptImcProviderRef, Close), asCALL_THISCALL),
                    "int BML::Detail::ImcProviderRef::Close()");

    BML_AS_REGISTER(engine->SetDefaultNamespace("BML"), "namespace BML");
    return asSUCCESS;
}
