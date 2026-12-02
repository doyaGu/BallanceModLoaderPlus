#ifndef BML_CONFIG_INTERNAL_H
#define BML_CONFIG_INTERNAL_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "CKEnums.h"

#include "Config/ConfigValue.h"

class Property;

namespace BML::ConfigMetadata {
BML_ConfigPropertyEditor GetEditor(const Property *property);
int SetEditor(Property *property, BML_ConfigPropertyEditor editor);
std::size_t ChoiceCount(const Property *property);
const char *Choice(const Property *property, std::size_t index);
int SetChoices(Property *property, const char *const choices[], std::size_t count);
} // namespace BML::ConfigMetadata

namespace BML::Api { class ConfigApi; }

class ModRecord;
class Config;

// Persisted values have no Mod owner, callbacks, revisions, or editor metadata.
class ConfigData {
public:
    struct Entry {
        PropertyType Type = PropertyType::NONE;
        ConfigValue Value = 0;
    };

    bool Load(const wchar_t *path, std::uint32_t &error);
    const Entry *Find(const char *category, const char *key) const;
    bool HasCategory(const char *category) const;
    bool HasKey(const char *category, const char *key) const;
    bool Set(const char *category, const char *key, PropertyType type, ConfigValue value);
    bool Remove(const char *category, const char *key);

private:
    std::unordered_map<std::string, std::unordered_map<std::string, Entry>> m_Categories;
};

class Property {
    friend class BML::Api::ConfigApi;
    friend class Config;
    friend class Category;
    friend BML_ConfigPropertyEditor BML::ConfigMetadata::GetEditor(const Property *property);
    friend int BML::ConfigMetadata::SetEditor(Property *property, BML_ConfigPropertyEditor editor);
    friend std::size_t BML::ConfigMetadata::ChoiceCount(const Property *property);
    friend const char *BML::ConfigMetadata::Choice(const Property *property, std::size_t index);
    friend int BML::ConfigMetadata::SetChoices(Property *property, const char *const choices[],
                                               std::size_t count);

public:
    using Value = ConfigValue;

    Property() = default;
    Property(Config *config, std::string category, std::string key);
    ~Property() = default;

    const char *GetName() const { return m_Key.c_str(); }

    const char *GetString();
    std::size_t GetStringSize();
    bool GetBoolean();
    int GetInteger();
    float GetFloat();
    CKKEYBOARD GetKey();

    void SetString(const char *value);
    void SetBoolean(bool value);
    void SetInteger(int value);
    void SetFloat(float value);
    void SetKey(CKKEYBOARD value);

    const char *GetComment() const { return m_Comment.c_str(); }

    void SetComment(const char *comment);

    void SetDefaultString(const char *value);
    void SetDefaultBoolean(bool value);
    void SetDefaultInteger(int value);
    void SetDefaultFloat(float value);
    void SetDefaultKey(CKKEYBOARD value);

    PropertyType GetType() { return m_Type; }
    const Value &GetValue() const { return m_Value; }
    void SetValue(const Value &value);
    std::size_t GetHash() const;

    void CopyValue(Property *o);

    void SetModified(PropertyType previousType);

private:
    bool SetEditorMetadata(BML_ConfigPropertyEditor editor);
    bool SetChoiceMetadata(const char *const choices[], std::size_t count);

    uint64_t m_Identity = 0;
    Value m_Value = 0;
    PropertyType m_Type = PropertyType::INTEGER;
    BML_ConfigPropertyEditor m_Editor = BML_CONFIG_EDITOR_DEFAULT;
    std::vector<std::string> m_Choices;
    std::size_t m_Hash = 0;
    std::string m_Comment;
    std::string m_Category;
    std::string m_Key;
    Config *m_Config = nullptr;
};

class Category {
    friend class BML::Api::ConfigApi;
    friend class Config;

public:
    Category() = default;
    Category(Config *config, std::string name);
    ~Category();

    const char *GetName() const { return m_Name.c_str(); }

    const char *GetComment() const { return m_Comment.c_str(); }
    void SetComment(const char *comment);

    std::size_t GetPropertyCount() const { return m_Properties.size(); }
    Property *GetProperty(std::size_t i);
    Property *GetProperty(const char *key);

    bool HasKey(const char *key) const;

private:
    std::string m_Name;
    std::string m_Comment;
    Config *m_Config = nullptr;

    std::vector<Property *> m_Properties;
    std::unordered_map<std::string, Property *> m_PropertyMap;
};

class Config {
    friend class BML::Api::ConfigApi;
    friend class Category;
    friend class Property;

public:
    enum class LoadStatus {
        NotLoaded,
        Loaded,
        Missing,
        Failed,
    };

    struct Edit {
        std::string Category;
        std::string Key;
        PropertyType ExpectedType = PropertyType::NONE;
        Property::Value BaseValue = 0;
        Property::Value NewValue = 0;
    };

    enum class ApplyError {
        None,
        OwnerChanged,
        SchemaChanged,
        PropertyMissing,
        TypeChanged,
        BaseChanged,
        DuplicateTarget,
        InvalidValue,
    };

    struct ApplyResult {
        static constexpr std::size_t NoEdit = static_cast<std::size_t>(-1);

        ApplyError Error = ApplyError::None;
        std::size_t EditIndex = NoEdit;
        std::size_t ChangedCount = 0;

        bool Succeeded() const { return Error == ApplyError::None; }
        explicit operator bool() const { return Succeeded(); }
    };

    struct PendingNotification {
        std::string Category;
        std::string Key;
        Property *ChangedProperty = nullptr;
    };

    explicit Config(ModRecord *mod);
    Config(std::string modId, std::string modName, std::string modVersion);
    ~Config();

    ModRecord *GetMod() const { return m_Mod; }
    const std::string &GetModID() const { return m_ModID; }
    void SnapshotModMetadata();

    void DetachMod() noexcept {
        m_Mod = nullptr;
        m_PendingNotifications.clear();
    }

    void AttachMod(ModRecord *mod);

    std::size_t GetCategoryCount() const { return m_Categories.size(); }
    Category *GetCategory(std::size_t i);
    Category *GetCategory(const char *name);

    bool HasCategory(const char *category);
    bool HasKey(const char *category, const char *key);
    bool RemoveProperty(const char *category, const char *key);

    Property *GetProperty(const char *category, const char *key);
    const char *GetCategoryComment(const char *category);
    void SetCategoryComment(const char *category, const char *comment);

    bool Load(const wchar_t *path);
    bool Save(const wchar_t *path);
    LoadStatus GetLoadStatus() const { return m_LoadStatus; }
    std::uint32_t GetLoadError() const { return m_LoadError; }
    std::uint32_t GetSaveError() const { return m_SaveError; }
    bool CanSave() const { return m_LoadStatus != LoadStatus::Failed; }
    // Compatibility migrations operate on the file values before Mod setup,
    // without declaring obsolete settings in the runtime schema.
    ConfigData &GetLoadedValues() { return m_LoadedValues; }

    bool IsDirty() const { return m_Dirty; }
    // Consume before invoking Mod metadata or doing I/O. A failed attempt keeps
    // dirty values, but only a new change or an explicit flush requests a retry.
    bool TakeSaveRequest(bool force = false);
    // Schema changes invalidate documents built from category, property, or type
    // metadata. Value changes can be reconciled independently by stable key.
    std::uint64_t GetSchemaRevision() const { return m_SchemaRevision; }
    std::uint64_t GetValueRevision() const { return m_ValueRevision; }

    // This is an implementation-only transaction boundary for loader-owned UI.
    // Every edit is validated before any property is changed.
    ApplyResult ApplyEdits(const ModRecord *expectedOwner, std::uint64_t expectedSchemaRevision,
                           const std::vector<Edit> &edits);
    std::vector<PendingNotification> TakePendingNotifications();

private:
    void RestoreProperty(Property &property);
    void MarkDirty() { m_Dirty = true; m_SavePending = true; }
    void TouchSchema() { ++m_SchemaRevision; }
    void TouchValue() { ++m_ValueRevision; }
    void QueueNotification(Property *property, const std::string &category, const std::string &key);

    ModRecord *m_Mod;
    std::string m_ModID;
    std::string m_ModName = "Unknown";
    std::string m_ModVersion = "Unknown";
    bool m_Dirty = false;
    bool m_SavePending = false;
    LoadStatus m_LoadStatus = LoadStatus::NotLoaded;
    std::uint32_t m_LoadError = 0;
    std::uint32_t m_SaveError = 0;
    std::uint64_t m_SchemaRevision = 0;
    std::uint64_t m_ValueRevision = 0;
    std::vector<PendingNotification> m_PendingNotifications;
    // File values are only imported when a Mod requests the corresponding key.
    // Enumeration and persistence use m_Categories, never this source document.
    ConfigData m_LoadedValues;

    std::vector<Category *> m_Categories;
    std::unordered_map<std::string, Category *> m_CategoryMap;
};

#endif // BML_CONFIG_INTERNAL_H
