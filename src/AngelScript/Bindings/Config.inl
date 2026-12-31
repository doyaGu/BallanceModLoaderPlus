static BML::ScriptMod *BMLAS_ResolveScriptModOwner(const std::string &modId) {
    ModContext *ctx = nullptr;
    if (!RequireContext(ctx))
        return nullptr;
    IMod *mod = ctx->FindMod(modId.c_str());
    return dynamic_cast<BML::ScriptMod *>(mod);
}

class BMLAS_LoggerRef {
public:
    explicit BMLAS_LoggerRef(std::string modId) : m_ModId(std::move(modId)) {}

    void AddRef() { ++m_RefCount; }

    void Release() {
        if (--m_RefCount == 0)
            delete this;
    }

    bool IsValid() const { return Resolve() != nullptr; }

    void Info(const std::string &message) const {
        if (BML::ScriptMod *owner = Resolve())
            owner->LogInfo(message);
    }

    void Warn(const std::string &message) const {
        if (BML::ScriptMod *owner = Resolve())
            owner->LogWarn(message);
    }

    void Error(const std::string &message) const {
        if (BML::ScriptMod *owner = Resolve())
            owner->LogError(message);
    }

private:
    BML::ScriptMod *Resolve() const { return BMLAS_ResolveScriptModOwner(m_ModId); }

    int m_RefCount = 1;
    std::string m_ModId;
};

class BMLAS_ConfigPropertyRef {
public:
    BMLAS_ConfigPropertyRef(std::string modId, std::string category, std::string key)
        : m_ModId(std::move(modId)), m_Category(std::move(category)), m_Key(std::move(key)) {}

    void AddRef() { ++m_RefCount; }

    void Release() {
        if (--m_RefCount == 0)
            delete this;
    }

    bool IsValid() const { return ResolveProperty() != nullptr; }

    int GetType() const {
        IProperty *property = ResolveProperty();
        return property ? static_cast<int>(property->GetType()) : static_cast<int>(IProperty::NONE);
    }

    int GetEditor() const {
        IProperty *property = ResolveProperty();
        return static_cast<int>(BML_GetConfigPropertyEditor(property));
    }

    std::string GetString(const std::string &defaultValue) const {
        IProperty *property = ResolveProperty();
        if (!property || property->GetType() != IProperty::STRING)
            return defaultValue;
        const char *value = property->GetString();
        return value ? value : "";
    }

    bool GetBoolean(bool defaultValue) const {
        IProperty *property = ResolveProperty();
        return property && property->GetType() == IProperty::BOOLEAN ? property->GetBoolean() : defaultValue;
    }

    int GetInteger(int defaultValue) const {
        IProperty *property = ResolveProperty();
        return property && property->GetType() == IProperty::INTEGER ? property->GetInteger() : defaultValue;
    }

    float GetFloat(float defaultValue) const {
        IProperty *property = ResolveProperty();
        return property && property->GetType() == IProperty::FLOAT ? property->GetFloat() : defaultValue;
    }

    CKKEYBOARD GetKey(CKKEYBOARD defaultValue) const {
        IProperty *property = ResolveProperty();
        return property && property->GetType() == IProperty::KEY ? property->GetKey() : defaultValue;
    }

    void SetString(const std::string &value) const {
        if (IProperty *property = ResolveProperty())
            property->SetString(value.c_str());
    }

    void SetBoolean(bool value) const {
        if (IProperty *property = ResolveProperty())
            property->SetBoolean(value);
    }

    void SetInteger(int value) const {
        if (IProperty *property = ResolveProperty())
            property->SetInteger(value);
    }

    void SetFloat(float value) const {
        if (IProperty *property = ResolveProperty())
            property->SetFloat(value);
    }

    void SetKey(CKKEYBOARD value) const {
        if (IProperty *property = ResolveProperty())
            property->SetKey(value);
    }

    void SetComment(const std::string &comment) const {
        if (IProperty *property = ResolveProperty())
            property->SetComment(comment.c_str());
    }

    void SetEditor(int editor) const {
        if (IProperty *property = ResolveProperty())
            BML_SetConfigPropertyEditor(property, static_cast<BML_ConfigPropertyEditor>(editor));
    }

    bool SetChoices(const void *array) const {
        IProperty *property = ResolveProperty();
        BML::ScriptMod *owner = BMLAS_ResolveScriptModOwner(m_ModId);
        if (!property || !owner || !array)
            return false;

        const CKAngelScriptAdapter::Api &api =
            owner->GetRuntimeForFacade().GetApi();
        if (!api.ArrayGetSize || !api.ArrayGetConstElementAddress)
            return false;

        CKDWORD count = 0;
        if (api.ArrayGetSize(const_cast<void *>(array), &count) != CKAS_OK)
            return false;

        BML::ScriptDiagnostic diagnostic;
        asIScriptEngine *engine = count ? owner->GetRuntimeForFacade().BorrowEngine(diagnostic) : nullptr;
        if (count && !engine)
            return false;

        try {
            std::vector<std::string> choices;
            choices.reserve(count);
            for (CKDWORD index = 0; index < count; ++index) {
                const void *address = nullptr;
                if (api.ArrayGetConstElementAddress(array, index, &address) != CKAS_OK ||
                    !address ||
                    !BML::ScriptStringInterop::ReadStringObject(engine, address, choices.emplace_back())) {
                    return false;
                }
            }

            std::vector<const char *> values;
            values.reserve(choices.size());
            for (const std::string &choice : choices)
                values.push_back(choice.c_str());
            return BML_SetConfigPropertyChoices(
                       property, values.data(), values.size()) != 0;
        } catch (const std::bad_alloc &) {
            BMLAS_SetActiveContextException(
                "Out of memory copying configuration choices.");
            return false;
        } catch (...) {
            BMLAS_SetActiveContextException(
                "Unable to copy configuration choices.");
            return false;
        }
    }

    void SetDefaultString(const std::string &value) const {
        if (IProperty *property = ResolveProperty())
            property->SetDefaultString(value.c_str());
    }

    void SetDefaultBoolean(bool value) const {
        if (IProperty *property = ResolveProperty())
            property->SetDefaultBoolean(value);
    }

    void SetDefaultInteger(int value) const {
        if (IProperty *property = ResolveProperty())
            property->SetDefaultInteger(value);
    }

    void SetDefaultFloat(float value) const {
        if (IProperty *property = ResolveProperty())
            property->SetDefaultFloat(value);
    }

    void SetDefaultKey(CKKEYBOARD value) const {
        if (IProperty *property = ResolveProperty())
            property->SetDefaultKey(value);
    }

private:
    IProperty *ResolveProperty() const {
        BML::ScriptMod *owner = BMLAS_ResolveScriptModOwner(m_ModId);
        return owner ? owner->GetConfigProperty(m_Category, m_Key) : nullptr;
    }

    int m_RefCount = 1;
    std::string m_ModId;
    std::string m_Category;
    std::string m_Key;
};

class BMLAS_ConfigRef {
public:
    explicit BMLAS_ConfigRef(std::string modId) : m_ModId(std::move(modId)) {}

    void AddRef() { ++m_RefCount; }

    void Release() {
        if (--m_RefCount == 0)
            delete this;
    }

    bool IsValid() const { return Resolve() != nullptr; }

    bool HasCategory(const std::string &category) const {
        BML::ScriptMod *owner = Resolve();
        return owner && owner->HasConfigCategory(category);
    }

    bool HasKey(const std::string &category, const std::string &key) const {
        BML::ScriptMod *owner = Resolve();
        return owner && owner->HasConfigKey(category, key);
    }

    BMLAS_ConfigPropertyRef *GetProperty(const std::string &category, const std::string &key) const {
        BML::ScriptMod *owner = Resolve();
        if (!owner || !owner->GetConfigProperty(category, key))
            return nullptr;
        return BMLAS_ReportOutOfMemory(new (std::nothrow) BMLAS_ConfigPropertyRef(m_ModId, category, key),
                                       "Out of memory creating BML::ConfigProperty.");
    }

    void SetCategoryComment(const std::string &category, const std::string &comment) const {
        if (BML::ScriptMod *owner = Resolve())
            owner->SetConfigCategoryComment(category, comment);
    }

private:
    BML::ScriptMod *Resolve() const { return BMLAS_ResolveScriptModOwner(m_ModId); }

    int m_RefCount = 1;
    std::string m_ModId;
};

static BMLAS_LoggerRef *BMLAS_ContextBorrowLogger(BML::ScriptModContextView *view) {
    if (!view || !view->HasContext())
        return nullptr;
    BML::ScriptMod *owner = BMLAS_ResolveScriptModOwner(view->GetModId());
    return owner ? BMLAS_ReportOutOfMemory(new (std::nothrow) BMLAS_LoggerRef(owner->GetID()),
                                           "Out of memory creating BML::Logger.")
                 : nullptr;
}

static BMLAS_ConfigRef *BMLAS_ContextBorrowConfig(BML::ScriptModContextView *view) {
    if (!view || !view->HasContext())
        return nullptr;
    BML::ScriptMod *owner = BMLAS_ResolveScriptModOwner(view->GetModId());
    return owner ? BMLAS_ReportOutOfMemory(new (std::nothrow) BMLAS_ConfigRef(owner->GetID()),
                                           "Out of memory creating BML::Config.")
                 : nullptr;
}

static BMLAS_ConfigPropertyRef *BMLAS_ConfigEventBorrowProperty(const BML::ScriptConfigEventView *event) {
    if (!event || !event->HasProperty())
        return nullptr;
    return BMLAS_ReportOutOfMemory(new (std::nothrow) BMLAS_ConfigPropertyRef(event->GetModId(),
                                                                              event->GetCategory(),
                                                                              event->GetKey()),
                                   "Out of memory creating BML::ConfigProperty.");
}

static const ScriptFunction kLoggerMethods[] = {
    {"bool get_IsValid() const", asMETHOD(BMLAS_LoggerRef, IsValid), asCALL_THISCALL},
    {"bool IsValid() const", asMETHOD(BMLAS_LoggerRef, IsValid), asCALL_THISCALL},
    {"void Info(const string &in message) const", BML_AS_GENERIC_METHOD(&BMLAS_LoggerRef::Info), asCALL_GENERIC},
    {"void Warn(const string &in message) const", BML_AS_GENERIC_METHOD(&BMLAS_LoggerRef::Warn), asCALL_GENERIC},
    {"void Error(const string &in message) const", BML_AS_GENERIC_METHOD(&BMLAS_LoggerRef::Error), asCALL_GENERIC},
};

static const ScriptFunction kConfigMethods[] = {
    {"bool get_IsValid() const", asMETHOD(BMLAS_ConfigRef, IsValid), asCALL_THISCALL},
    {"bool IsValid() const", asMETHOD(BMLAS_ConfigRef, IsValid), asCALL_THISCALL},
    {"bool HasCategory(const string &in category) const", BML_AS_GENERIC_METHOD(&BMLAS_ConfigRef::HasCategory), asCALL_GENERIC},
    {"bool HasKey(const string &in category, const string &in key) const", BML_AS_GENERIC_METHOD(&BMLAS_ConfigRef::HasKey), asCALL_GENERIC},
    {"ConfigProperty@ GetProperty(const string &in category, const string &in key) const", BML_AS_GENERIC_METHOD(&BMLAS_ConfigRef::GetProperty), asCALL_GENERIC},
    {"void SetCategoryComment(const string &in category, const string &in comment) const", BML_AS_GENERIC_METHOD(&BMLAS_ConfigRef::SetCategoryComment), asCALL_GENERIC},
};

static const ScriptFunction kConfigPropertyMethods[] = {
    {"bool get_IsValid() const", asMETHOD(BMLAS_ConfigPropertyRef, IsValid), asCALL_THISCALL},
    {"bool IsValid() const", asMETHOD(BMLAS_ConfigPropertyRef, IsValid), asCALL_THISCALL},
    {"ConfigPropertyType get_Type() const", asMETHOD(BMLAS_ConfigPropertyRef, GetType), asCALL_THISCALL},
    {"ConfigPropertyType GetType() const", asMETHOD(BMLAS_ConfigPropertyRef, GetType), asCALL_THISCALL},
    {"ConfigPropertyEditor get_Editor() const", asMETHOD(BMLAS_ConfigPropertyRef, GetEditor), asCALL_THISCALL},
    {"ConfigPropertyEditor GetEditor() const", asMETHOD(BMLAS_ConfigPropertyRef, GetEditor), asCALL_THISCALL},
    {"string GetString(const string &in defaultValue = \"\") const", BML_AS_GENERIC_METHOD(&BMLAS_ConfigPropertyRef::GetString), asCALL_GENERIC},
    {"bool GetBoolean(bool defaultValue = false) const", asMETHOD(BMLAS_ConfigPropertyRef, GetBoolean), asCALL_THISCALL},
    {"int GetInteger(int defaultValue = 0) const", asMETHOD(BMLAS_ConfigPropertyRef, GetInteger), asCALL_THISCALL},
    {"float GetFloat(float defaultValue = 0.0f) const", asMETHOD(BMLAS_ConfigPropertyRef, GetFloat), asCALL_THISCALL},
    {"CKKEYBOARD GetKey(CKKEYBOARD defaultValue = 0) const", asMETHOD(BMLAS_ConfigPropertyRef, GetKey), asCALL_THISCALL},
    {"void SetString(const string &in value) const", BML_AS_GENERIC_METHOD(&BMLAS_ConfigPropertyRef::SetString), asCALL_GENERIC},
    {"void SetBoolean(bool value) const", asMETHOD(BMLAS_ConfigPropertyRef, SetBoolean), asCALL_THISCALL},
    {"void SetInteger(int value) const", asMETHOD(BMLAS_ConfigPropertyRef, SetInteger), asCALL_THISCALL},
    {"void SetFloat(float value) const", asMETHOD(BMLAS_ConfigPropertyRef, SetFloat), asCALL_THISCALL},
    {"void SetKey(CKKEYBOARD value) const", asMETHOD(BMLAS_ConfigPropertyRef, SetKey), asCALL_THISCALL},
    {"void SetComment(const string &in comment) const", BML_AS_GENERIC_METHOD(&BMLAS_ConfigPropertyRef::SetComment), asCALL_GENERIC},
    {"void SetEditor(ConfigPropertyEditor editor) const", asMETHOD(BMLAS_ConfigPropertyRef, SetEditor), asCALL_THISCALL},
    {"bool SetChoices(const array<string> &in choices) const", BML_AS_GENERIC_METHOD(&BMLAS_ConfigPropertyRef::SetChoices), asCALL_GENERIC},
    {"void SetDefaultString(const string &in value) const", BML_AS_GENERIC_METHOD(&BMLAS_ConfigPropertyRef::SetDefaultString), asCALL_GENERIC},
    {"void SetDefaultBoolean(bool value) const", asMETHOD(BMLAS_ConfigPropertyRef, SetDefaultBoolean), asCALL_THISCALL},
    {"void SetDefaultInteger(int value) const", asMETHOD(BMLAS_ConfigPropertyRef, SetDefaultInteger), asCALL_THISCALL},
    {"void SetDefaultFloat(float value) const", asMETHOD(BMLAS_ConfigPropertyRef, SetDefaultFloat), asCALL_THISCALL},
    {"void SetDefaultKey(CKKEYBOARD value) const", asMETHOD(BMLAS_ConfigPropertyRef, SetDefaultKey), asCALL_THISCALL},
};

static const ScriptFunction kConfigEventMethods[] = {
    {"string get_ModId() const", BML_AS_GENERIC_METHOD(&BML::ScriptConfigEventView::GetModId), asCALL_GENERIC},
    {"string get_Category() const", BML_AS_GENERIC_METHOD(&BML::ScriptConfigEventView::GetCategory), asCALL_GENERIC},
    {"string get_Key() const", BML_AS_GENERIC_METHOD(&BML::ScriptConfigEventView::GetKey), asCALL_GENERIC},
    {"ConfigPropertyType get_Type() const", asMETHOD(BML::ScriptConfigEventView, GetType), asCALL_THISCALL},
    {"bool get_HasProperty() const", asMETHOD(BML::ScriptConfigEventView, HasProperty), asCALL_THISCALL},
    {"ConfigProperty@ BorrowProperty() const", asFUNCTION(BMLAS_ConfigEventBorrowProperty), asCALL_CDECL_OBJFIRST},
};
