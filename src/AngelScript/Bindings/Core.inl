std::string BMLAS_GetVersion() { return BML_VERSION; }
int BMLAS_GetVersionMajor() { return BML_MAJOR_VERSION; }
int BMLAS_GetVersionMinor() { return BML_MINOR_VERSION; }
int BMLAS_GetVersionPatch() { return BML_PATCH_VERSION; }

std::string BMLAS_GetErrorString(int errorCode) {
    const char *message = BML_GetErrorString(errorCode);
    return message ? message : "";
}

static void BMLAS_SetActiveContextException(const char *message) {
    const CKAngelScriptAdapter::Api &api = g_AngelScriptHost.GetApi();
    CKAngelScript *angelScript = g_AngelScriptHost.GetAngelScript();
    if (!api.InitResult || !api.SetActiveContextException || !angelScript)
        return;

    CKAngelScriptResult result = {};
    api.InitResult(&result);
    api.SetActiveContextException(angelScript, message ? message : "AngelScript host call failed.", &result);
}

template <typename T>
static T *BMLAS_ReportOutOfMemory(T *value, const char *message) {
    if (!value)
        BMLAS_SetActiveContextException(message);
    return value;
}

std::string BMLAS_GetGameEventName(int event) {
    return BML::GetScriptGameEventName(event);
}

bool BMLAS_FileExistsUtf8(const std::string &path) { return BML_FileExistsUtf8(path.c_str()) != 0; }
bool BMLAS_DirectoryExistsUtf8(const std::string &path) { return BML_DirectoryExistsUtf8(path.c_str()) != 0; }
bool BMLAS_PathExistsUtf8(const std::string &path) { return BML_PathExistsUtf8(path.c_str()) != 0; }
bool BMLAS_IsPathValidUtf8(const std::string &path) { return BML_IsPathValidUtf8(path.c_str()) != 0; }
bool BMLAS_IsAbsolutePathUtf8(const std::string &path) { return BML_IsAbsolutePathUtf8(path.c_str()) != 0; }
bool BMLAS_IsRelativePathUtf8(const std::string &path) { return BML_IsRelativePathUtf8(path.c_str()) != 0; }
std::string BMLAS_CombinePathUtf8(const std::string &left, const std::string &right) { return CopyAndFree(BML_CombinePathUtf8(left.c_str(), right.c_str())); }
std::string BMLAS_NormalizePathUtf8(const std::string &path) { return CopyAndFree(BML_NormalizePathUtf8(path.c_str())); }
std::string BMLAS_GetFileNameUtf8(const std::string &path) { return CopyAndFree(BML_GetFileNameUtf8(path.c_str())); }
std::string BMLAS_GetExtensionUtf8(const std::string &path) { return CopyAndFree(BML_GetExtensionUtf8(path.c_str())); }
std::string BMLAS_RemoveExtensionUtf8(const std::string &path) { return CopyAndFree(BML_RemoveExtensionUtf8(path.c_str())); }

bool BMLAS_DataShareSetString(const std::string &key, const std::string &value, const std::string &name) {
    BML_DataShare *share = BML_GetDataShare(name.empty() ? nullptr : name.c_str());
    if (!share)
        return false;
    const int result = BML_DataShare_Set(share, key.c_str(), value.c_str(), value.size() + 1);
    BML_DataShare_Release(share);
    return result != 0;
}

template <typename T>
bool BMLAS_DataShareSetValue(const std::string &key, T value, const std::string &name) {
    BML_DataShare *share = BML_GetDataShare(name.empty() ? nullptr : name.c_str());
    if (!share)
        return false;

    const int result = BML_DataShare_Set(share, key.c_str(), &value, sizeof(value));
    BML_DataShare_Release(share);
    return result != 0;
}

template <typename T>
T BMLAS_DataShareGetValue(const std::string &key, T defaultValue, const std::string &name) {
    BML_DataShare *share = BML_GetDataShare(name.empty() ? nullptr : name.c_str());
    if (!share)
        return defaultValue;

    T value = {};
    size_t fullSize = 0;
    const int result = BML_DataShare_CopyEx(share, key.c_str(), &value, sizeof(value), &fullSize);
    BML_DataShare_Release(share);
    if (result != 1 || fullSize != sizeof(value))
        return defaultValue;

    return value;
}

bool BMLAS_DataShareSetBool(const std::string &key, bool value, const std::string &name) {
    return BMLAS_DataShareSetValue(key, value, name);
}

bool BMLAS_DataShareGetBool(const std::string &key, bool defaultValue, const std::string &name) {
    return BMLAS_DataShareGetValue(key, defaultValue, name);
}

bool BMLAS_DataShareSetInt(const std::string &key, int value, const std::string &name) {
    return BMLAS_DataShareSetValue(key, value, name);
}

int BMLAS_DataShareGetInt(const std::string &key, int defaultValue, const std::string &name) {
    return BMLAS_DataShareGetValue(key, defaultValue, name);
}

bool BMLAS_DataShareSetFloat(const std::string &key, float value, const std::string &name) {
    return BMLAS_DataShareSetValue(key, value, name);
}

float BMLAS_DataShareGetFloat(const std::string &key, float defaultValue, const std::string &name) {
    return BMLAS_DataShareGetValue(key, defaultValue, name);
}

std::string BMLAS_DataShareGetString(const std::string &key,
                                     const std::string &defaultValue,
                                     const std::string &name) {
    BML_DataShare *share = BML_GetDataShare(name.empty() ? nullptr : name.c_str());
    if (!share)
        return defaultValue;

    size_t size = 0;
    const void *data = BML_DataShare_Get(share, key.c_str(), &size);
    std::string result = defaultValue;
    if (data && size > 0) {
        result.assign(static_cast<const char *>(data), strnlen(static_cast<const char *>(data), size));
    }

    BML_DataShare_Release(share);
    return result;
}

bool BMLAS_DataShareHas(const std::string &key, const std::string &name) {
    BML_DataShare *share = BML_GetDataShare(name.empty() ? nullptr : name.c_str());
    if (!share)
        return false;
    const int result = BML_DataShare_Has(share, key.c_str());
    BML_DataShare_Release(share);
    return result != 0;
}

void BMLAS_DataShareRemove(const std::string &key, const std::string &name) {
    BML_DataShare *share = BML_GetDataShare(name.empty() ? nullptr : name.c_str());
    if (!share)
        return;
    BML_DataShare_Remove(share, key.c_str());
    BML_DataShare_Release(share);
}

int BMLAS_DataShareSizeOf(const std::string &key, const std::string &name) {
    BML_DataShare *share = BML_GetDataShare(name.empty() ? nullptr : name.c_str());
    if (!share)
        return 0;
    const int size = static_cast<int>(BML_DataShare_SizeOf(share, key.c_str()));
    BML_DataShare_Release(share);
    return size;
}

static BML::ScriptMod *BMLAS_CurrentScriptMod() {
    return BML::ScriptModRuntime::GetCurrentScriptMod();
}

static BML::ScriptModContextView *BMLAS_CreateInvalidModContext() {
    BML::ScriptModContextView *view = new (std::nothrow) BML::ScriptModContextView();
    if (!view)
        BMLAS_SetActiveContextException("Out of memory creating BML::ModContext.");
    return view;
}

static void BMLAS_ReleaseModContext(BML::ScriptModContextView *view) {
    delete view;
}

static BML::ScriptModContextView &BMLAS_AssignModContext(const BML::ScriptModContextView &other,
                                                         BML::ScriptModContextView *self) {
    *self = other;
    return *self;
}

static bool BMLAS_BorrowCurrentContext(BML::ScriptModContextView &outContext) {
    outContext = BML::ScriptModContextView();
    BML::ScriptMod *owner = BMLAS_CurrentScriptMod();
    BML::ScriptModContextView *view = owner ? owner->BorrowContextView() : nullptr;
    if (!view || !view->HasContext())
        return false;
    outContext = *view;
    return true;
}

static const ScriptFunction kGlobalFunctions[] = {
    {"string GetVersion()", BML_AS_GENERIC_FUNCTION(&BMLAS_GetVersion), asCALL_GENERIC},
    {"int GetVersionMajor()", asFUNCTION(BMLAS_GetVersionMajor), asCALL_CDECL},
    {"int GetVersionMinor()", asFUNCTION(BMLAS_GetVersionMinor), asCALL_CDECL},
    {"int GetVersionPatch()", asFUNCTION(BMLAS_GetVersionPatch), asCALL_CDECL},
    {"string GetErrorString(int errorCode)", BML_AS_GENERIC_FUNCTION(&BMLAS_GetErrorString), asCALL_GENERIC},
    {"string GetGameEventName(GameEvent event)", BML_AS_GENERIC_FUNCTION(&BMLAS_GetGameEventName), asCALL_GENERIC},
    {"bool BorrowCurrentContext(ModContext &out context)", asFUNCTION(BMLAS_BorrowCurrentContext), asCALL_CDECL},
    {"bool DataShareSetString(const string &in key, const string &in value, const string &in name = \"BML\")", BML_AS_GENERIC_FUNCTION(&BMLAS_DataShareSetString), asCALL_GENERIC},
    {"string DataShareGetString(const string &in key, const string &in defaultValue = \"\", const string &in name = \"BML\")", BML_AS_GENERIC_FUNCTION(&BMLAS_DataShareGetString), asCALL_GENERIC},
    {"bool DataShareSetBool(const string &in key, bool value, const string &in name = \"BML\")", BML_AS_GENERIC_FUNCTION(&BMLAS_DataShareSetBool), asCALL_GENERIC},
    {"bool DataShareGetBool(const string &in key, bool defaultValue = false, const string &in name = \"BML\")", BML_AS_GENERIC_FUNCTION(&BMLAS_DataShareGetBool), asCALL_GENERIC},
    {"bool DataShareSetInt(const string &in key, int value, const string &in name = \"BML\")", BML_AS_GENERIC_FUNCTION(&BMLAS_DataShareSetInt), asCALL_GENERIC},
    {"int DataShareGetInt(const string &in key, int defaultValue = 0, const string &in name = \"BML\")", BML_AS_GENERIC_FUNCTION(&BMLAS_DataShareGetInt), asCALL_GENERIC},
    {"bool DataShareSetFloat(const string &in key, float value, const string &in name = \"BML\")", BML_AS_GENERIC_FUNCTION(&BMLAS_DataShareSetFloat), asCALL_GENERIC},
    {"float DataShareGetFloat(const string &in key, float defaultValue = 0.0f, const string &in name = \"BML\")", BML_AS_GENERIC_FUNCTION(&BMLAS_DataShareGetFloat), asCALL_GENERIC},
    {"bool DataShareHas(const string &in key, const string &in name = \"BML\")", BML_AS_GENERIC_FUNCTION(&BMLAS_DataShareHas), asCALL_GENERIC},
    {"void DataShareRemove(const string &in key, const string &in name = \"BML\")", BML_AS_GENERIC_FUNCTION(&BMLAS_DataShareRemove), asCALL_GENERIC},
    {"int DataShareSizeOf(const string &in key, const string &in name = \"BML\")", BML_AS_GENERIC_FUNCTION(&BMLAS_DataShareSizeOf), asCALL_GENERIC},
};

static const ScriptFunction kPathFunctions[] = {
    {"bool Exists(const string &in path)", BML_AS_GENERIC_FUNCTION(&BMLAS_PathExistsUtf8), asCALL_GENERIC},
    {"bool IsFile(const string &in path)", BML_AS_GENERIC_FUNCTION(&BMLAS_FileExistsUtf8), asCALL_GENERIC},
    {"bool IsDirectory(const string &in path)", BML_AS_GENERIC_FUNCTION(&BMLAS_DirectoryExistsUtf8), asCALL_GENERIC},
    {"bool IsValid(const string &in path)", BML_AS_GENERIC_FUNCTION(&BMLAS_IsPathValidUtf8), asCALL_GENERIC},
    {"bool IsAbsolute(const string &in path)", BML_AS_GENERIC_FUNCTION(&BMLAS_IsAbsolutePathUtf8), asCALL_GENERIC},
    {"bool IsRelative(const string &in path)", BML_AS_GENERIC_FUNCTION(&BMLAS_IsRelativePathUtf8), asCALL_GENERIC},
    {"string Combine(const string &in left, const string &in right)", BML_AS_GENERIC_FUNCTION(&BMLAS_CombinePathUtf8), asCALL_GENERIC},
    {"string Normalize(const string &in path)", BML_AS_GENERIC_FUNCTION(&BMLAS_NormalizePathUtf8), asCALL_GENERIC},
    {"string FileName(const string &in path)", BML_AS_GENERIC_FUNCTION(&BMLAS_GetFileNameUtf8), asCALL_GENERIC},
    {"string Extension(const string &in path)", BML_AS_GENERIC_FUNCTION(&BMLAS_GetExtensionUtf8), asCALL_GENERIC},
    {"string RemoveExtension(const string &in path)", BML_AS_GENERIC_FUNCTION(&BMLAS_RemoveExtensionUtf8), asCALL_GENERIC},
};
