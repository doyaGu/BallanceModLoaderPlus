#include "Config/Config.h"

#include <algorithm>
#include <cstring>
#include <iomanip>
#include <iterator>
#include <limits>
#include <locale>
#include <memory>
#include <sstream>
#include <string_view>
#include <unordered_set>
#include <utility>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include "PathUtils.h"
#include "StringUtils.h"

namespace {
    struct PreparedConfigEdit {
        Property *property = nullptr;
        Property::Value value = 0;
        std::size_t hash = 0;
    };

    bool ReadConfigEntry(const std::string &type, std::istringstream &line, ConfigData::Entry &entry) {
        if (type == "S") {
            std::string value;
            std::getline(line, value);
            utils::TrimString(value);
            entry = {IProperty::STRING, std::move(value)};
            return true;
        }

        std::string token;
        if (!(line >> token))
            return false;
        std::istringstream number(token);
        number.imbue(std::locale::classic());
        if (type == "B") {
            bool value;
            if (!(number >> value))
                return false;
            entry = {IProperty::BOOLEAN, value};
        } else if (type == "I" || type == "K") {
            int value;
            if (!(number >> value))
                return false;
            entry = {type == "I" ? IProperty::INTEGER : IProperty::KEY, value};
        } else if (type == "F") {
            float value;
            if (!(number >> value) || !std::isfinite(value))
                return false;
            entry = {IProperty::FLOAT, value};
        } else {
            return false;
        }
        number >> std::ws;
        return number.eof();
    }
}

bool ConfigData::Load(const wchar_t *path, std::uint32_t &error) {
    error = ERROR_INVALID_NAME;
    if (!path || !*path)
        return false;

    std::string bytes;
    if (!utils::ReadFileBytesW(path, bytes, error))
        return false;
    error = ERROR_INVALID_DATA;
    if (bytes.empty() || bytes.find('\0') != std::string::npos)
        return false;

    const bool hasUtf8Bom = bytes.compare(0, 3, "\xEF\xBB\xBF") == 0;
    if (hasUtf8Bom)
        bytes.erase(0, 3);
    if (bytes.empty())
        return false;

    if (!utils::IsValidUtf8(bytes)) {
        if (hasUtf8Bom)
            return false;
        // BML 0.3.13 accepted configuration files written in the active ANSI
        // code page. Convert those documents once so the next save publishes
        // canonical UTF-8. CP_UTF8 has no distinct legacy encoding to recover.
        if (GetACP() == CP_UTF8 ||
            bytes.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)())) {
            return false;
        }
        bytes = utils::Utf16ToUtf8(utils::AnsiToUtf16(bytes));
        if (bytes.empty() || !utils::IsValidUtf8(bytes))
            return false;
    }

    ConfigData parsed;
    std::istringstream input(bytes);
    input.imbue(std::locale::classic());
    std::string text, category, pendingCategory;
    bool insideCategory = false;
    while (std::getline(input, text)) {
        std::istringstream line(text);
        line.imbue(std::locale::classic());
        std::string token;
        while (line >> token) {
            if (token[0] == '#')
                break;
            if (token == "{") {
                if (insideCategory || pendingCategory.empty())
                    return false;
                category = std::move(pendingCategory);
                pendingCategory.clear();
                parsed.m_Categories.try_emplace(category);
                insideCategory = true;
            } else if (token == "}") {
                if (!insideCategory)
                    return false;
                insideCategory = false;
                category.clear();
            } else if (!insideCategory) {
                if (!pendingCategory.empty())
                    return false;
                pendingCategory = token;
            } else {
                std::string key;
                if (!(line >> key))
                    break;
                if (key == "{" || key == "}")
                    return false;
                Entry entry;
                // An invalid or unknown entry only discards its own line.
                if (!ReadConfigEntry(token, line, entry))
                    break;
                parsed.m_Categories[category].insert_or_assign(key, std::move(entry));
            }
        }
    }
    if (insideCategory || !pendingCategory.empty() || input.bad())
        return false;
    m_Categories.swap(parsed.m_Categories);
    error = ERROR_SUCCESS;
    return true;
}

const ConfigData::Entry *ConfigData::Find(const char *category, const char *key) const {
    if (!category || !key)
        return nullptr;
    const auto group = m_Categories.find(category);
    if (group == m_Categories.end())
        return nullptr;
    const auto entry = group->second.find(key);
    return entry == group->second.end() ? nullptr : &entry->second;
}

bool ConfigData::HasCategory(const char *category) const {
    return category && m_Categories.find(category) != m_Categories.end();
}

bool ConfigData::HasKey(const char *category, const char *key) const {
    return Find(category, key) != nullptr;
}

bool ConfigData::Set(const char *category, const char *key, IProperty::PropertyType type, ConfigValue value) {
    if (!category || !key || !ConfigValueMatchesType(type, value))
        return false;
    m_Categories[category].insert_or_assign(key, Entry{type, std::move(value)});
    return true;
}

bool ConfigData::Remove(const char *category, const char *key) {
    if (!category || !key)
        return false;
    const auto group = m_Categories.find(category);
    return group != m_Categories.end() && group->second.erase(key) != 0;
}

Config::Config(IMod *mod) : m_Mod(mod) {
    if (mod) {
        const char *id = mod->GetID();
        if (id)
            m_ModID = id;
    }
}

void Config::DetachOwner() {
    m_Mod = nullptr;
    m_PendingNotifications.clear();
}

void Config::RestoreUnsavedValues(const Config &previous) {
    // Recreate only the document a successful save would have written.
    // The new owner supplies its own property schema and editor metadata.
    ConfigData values;
    bool hasUnsaved = false;
    for (const auto *category : previous.m_Categories) {
        for (const auto *property : category->m_Properties) {
            if (property->m_Type == IProperty::FLOAT &&
                !std::isfinite(std::get<float>(property->m_Value))) {
                if (const auto *saved =
                        m_LoadedValues.Find(category->GetName(), property->GetName())) {
                    values.Set(category->GetName(), property->GetName(), saved->Type,
                               saved->Value);
                }
                continue;
            }
            const auto *saved =
                m_LoadedValues.Find(category->GetName(), property->GetName());
            if (!saved || saved->Type != property->m_Type ||
                !ConfigValuesEqual(property->m_Type, saved->Value, property->m_Value)) {
                hasUnsaved = true;
            }
            values.Set(category->GetName(), property->GetName(), property->m_Type,
                       property->m_Value);
        }
    }
    m_LoadedValues = std::move(values);
    for (auto *category : m_Categories) {
        for (auto *property : category->m_Properties)
            RestoreProperty(*property);
    }
    if (hasUnsaved)
        MarkDirty();
}

void Config::SnapshotModMetadata() {
    if (!m_Mod)
        return;
    if (const char *name = m_Mod->GetName())
        m_ModName = name;
    if (const char *version = m_Mod->GetVersion())
        m_ModVersion = version;
}

Config::~Config() {
    for (Category *cate : m_Categories) {
        delete cate;
    }
    m_Categories.clear();
    m_CategoryMap.clear();
}

bool Config::Load(const wchar_t *path) {
    // Fail closed, including allocation exceptions. Only an actual missing
    // file or a complete successful load permits subsequent automatic saving.
    m_LoadStatus = LoadStatus::Failed;
    m_LoadError = ERROR_INVALID_DATA;
    if (!m_LoadedValues.Load(path, m_LoadError)) {
        if (m_LoadError == ERROR_FILE_NOT_FOUND || m_LoadError == ERROR_PATH_NOT_FOUND)
            m_LoadStatus = LoadStatus::Missing;
        m_SavePending = m_Dirty;
        return false;
    }
    for (Category *category : m_Categories) {
        for (Property *property : category->m_Properties)
            RestoreProperty(*property);
    }
    m_LoadStatus = LoadStatus::Loaded;
    m_SavePending = m_Dirty;
    return true;
}

void Config::RestoreProperty(Property &property) {
    const ConfigData::Entry *source = m_LoadedValues.Find(property.m_Category.c_str(), property.m_Key.c_str());
    if (!source || (property.m_Type != IProperty::NONE && property.m_Type != source->Type))
        return;
    const bool typeChanged = property.m_Type != source->Type;
    const bool valueChanged = !ConfigValuesEqual(source->Type, property.m_Value, source->Value);
    if (!typeChanged && !valueChanged)
        return;
    property.m_Value = source->Value;
    property.m_Type = source->Type;
    if (source->Type == IProperty::STRING)
        property.m_Hash = utils::HashString(std::get<std::string>(source->Value).c_str());
    if (typeChanged)
        TouchSchema();
    else if (valueChanged)
        TouchValue();
}

bool Config::TakeSaveRequest(bool force) {
    if (!CanSave() || (!force && !m_SavePending))
        return false;
    m_SavePending = false;
    return true;
}

bool Config::Save(const wchar_t *path) {
    m_SavePending = false;
    if (!CanSave()) {
        m_SaveError = m_LoadError;
        return false;
    }
    m_SaveError = ERROR_INVALID_NAME;
    if (!path || path[0] == L'\0')
        return false;

    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(std::numeric_limits<float>::max_digits10);

    out << "# Configuration File for Mod: " << m_ModName
        << " - " << m_ModVersion << std::endl << std::endl;

    for (auto *category : m_Categories) {
        if (!category || category->GetPropertyCount() == 0)
            continue;

        out << "# " << category->m_Comment << std::endl;
        out << category->m_Name << " {" << std::endl << std::endl;

        for (auto *property : category->m_Properties) {
            if (!property) continue;

            out << "\t# " << property->GetComment() << std::endl;
            out << "\t";
            switch (property->GetType()) {
            case IProperty::STRING:
                out << "S ";
                break;
            case IProperty::BOOLEAN:
                out << "B ";
                break;
            case IProperty::FLOAT:
                out << "F ";
                break;
            case IProperty::KEY:
                out << "K ";
                break;
            case IProperty::INTEGER:
            default:
                out << "I ";
                break;
            }

            out << property->m_Key << " ";
            switch (property->GetType()) {
            case IProperty::STRING:
                out << property->GetString();
                break;
            case IProperty::BOOLEAN:
                out << property->GetBoolean();
                break;
            case IProperty::FLOAT:
                // The CFG reader rejects non-finite floats. Preserve the last
                // readable file until the owner supplies a serializable value.
                if (!std::isfinite(property->GetFloat())) {
                    m_SaveError = ERROR_INVALID_DATA;
                    return false;
                }
                out << property->GetFloat();
                break;
            case IProperty::KEY:
                out << static_cast<int>(property->GetKey());
                break;
            case IProperty::INTEGER:
            default:
                out << property->GetInteger();
                break;
            }

            out << std::endl << std::endl;
        }

        out << "}" << std::endl << std::endl;
    }

    // Publication is a single same-directory rename after the complete write
    // has been flushed and closed; the live file is never opened for truncation.
    if (!out) {
        m_SaveError = ERROR_WRITE_FAULT;
        return false;
    }
    const std::string buf = out.str();
    const bool success = utils::WriteFileBytesAtomicW(path, buf, m_SaveError, m_LoadStatus != LoadStatus::Missing);
    if (success) {
        m_Dirty = false;
        m_LoadStatus = LoadStatus::Loaded;
    }
    return success;
}

std::vector<Config::PendingNotification> Config::TakePendingNotifications() {
    std::vector<PendingNotification> pending;
    pending.swap(m_PendingNotifications);
    return pending;
}

Config::ApplyResult Config::ApplyEdits(const IMod *expectedOwner,
                                       std::uint64_t expectedSchemaRevision,
                                       const std::vector<Edit> &edits) {
    if (expectedOwner != m_Mod)
        return {ApplyError::OwnerChanged};
    if (expectedSchemaRevision != m_SchemaRevision)
        return {ApplyError::SchemaChanged};

    std::vector<PreparedConfigEdit> prepared;
    prepared.reserve(edits.size());
    std::vector<PendingNotification> notifications;
    notifications.reserve(edits.size());
    std::unordered_set<Property *> targets;
    targets.reserve(edits.size());

    for (std::size_t i = 0; i < edits.size(); ++i) {
        const Edit &edit = edits[i];
        const auto category = m_CategoryMap.find(edit.Category);
        if (category == m_CategoryMap.end())
            return {ApplyError::PropertyMissing, i};

        const auto propertyEntry = category->second->m_PropertyMap.find(edit.Key);
        if (propertyEntry == category->second->m_PropertyMap.end() || !propertyEntry->second)
            return {ApplyError::PropertyMissing, i};

        Property *property = propertyEntry->second;
        if (!targets.emplace(property).second)
            return {ApplyError::DuplicateTarget, i};
        if (property->m_Type != edit.ExpectedType)
            return {ApplyError::TypeChanged, i};
        if (!ConfigValueMatchesType(edit.ExpectedType, edit.BaseValue) ||
            !ConfigValueMatchesType(edit.ExpectedType, edit.NewValue) ||
            (edit.ExpectedType == IProperty::FLOAT &&
             !std::isfinite(std::get<float>(edit.NewValue)))) {
            return {ApplyError::InvalidValue, i};
        }
        if (!ConfigValuesEqual(edit.ExpectedType, property->m_Value, edit.BaseValue))
            return {ApplyError::BaseChanged, i};
        if (ConfigValuesEqual(edit.ExpectedType, property->m_Value, edit.NewValue))
            continue;

        PreparedConfigEdit preparedEdit;
        preparedEdit.property = property;
        preparedEdit.value = edit.NewValue;
        if (edit.ExpectedType == IProperty::STRING)
            preparedEdit.hash = utils::HashString(std::get<std::string>(preparedEdit.value).c_str());
        prepared.push_back(std::move(preparedEdit));

        bool alreadyQueued = false;
        for (const PendingNotification &pending : m_PendingNotifications) {
            if (pending.ChangedProperty == property) {
                alreadyQueued = true;
                break;
            }
        }
        if (!alreadyQueued)
            notifications.push_back({edit.Category, edit.Key, property});
    }

    m_PendingNotifications.reserve(m_PendingNotifications.size() + notifications.size());

    for (PreparedConfigEdit &edit : prepared) {
        edit.property->m_Value.swap(edit.value);
        if (edit.property->m_Type == IProperty::STRING)
            edit.property->m_Hash = edit.hash;
        TouchValue();
    }

    if (!prepared.empty()) {
        MarkDirty();
        m_PendingNotifications.insert(m_PendingNotifications.end(),
                                      std::make_move_iterator(notifications.begin()),
                                      std::make_move_iterator(notifications.end()));
    }
    return {ApplyError::None, ApplyResult::NoEdit, prepared.size()};
}

void Config::QueueNotification(Property *property, const std::string &category, const std::string &key) {
    if (!property)
        return;

    for (const PendingNotification &notification : m_PendingNotifications) {
        if (notification.ChangedProperty == property)
            return;
    }
    m_PendingNotifications.push_back({category, key, property});
}

bool Config::HasCategory(const char *category) {
    if (!category)
        return false;

    return m_CategoryMap.find(category) != m_CategoryMap.end() ||
           m_LoadedValues.HasCategory(category);
}

bool Config::HasKey(const char *category, const char *key) {
    if (!category || !key)
        return false;

    auto catIt = m_CategoryMap.find(category);
    return (catIt != m_CategoryMap.end() && catIt->second->HasKey(key)) ||
           m_LoadedValues.HasKey(category, key);
}

bool Config::RemoveProperty(const char *category, const char *key) {
    if (!category || !key)
        return false;

    const bool removedLoaded = m_LoadedValues.Remove(category, key);
    const auto categoryIt = m_CategoryMap.find(category);
    if (categoryIt == m_CategoryMap.end() || !categoryIt->second)
        return removedLoaded;

    Category *owner = categoryIt->second;
    const auto propertyIt = owner->m_PropertyMap.find(key);
    if (propertyIt == owner->m_PropertyMap.end() || !propertyIt->second)
        return removedLoaded;

    Property *property = propertyIt->second;
    const auto orderedIt = std::find(owner->m_Properties.begin(), owner->m_Properties.end(), property);
    if (orderedIt == owner->m_Properties.end())
        return false;

    auto notification = m_PendingNotifications.begin();
    while (notification != m_PendingNotifications.end()) {
        if (notification->ChangedProperty == property)
            notification = m_PendingNotifications.erase(notification);
        else
            ++notification;
    }
    owner->m_PropertyMap.erase(propertyIt);
    owner->m_Properties.erase(orderedIt);
    delete property;
    TouchSchema();
    MarkDirty();
    return true;
}

IProperty *Config::GetProperty(const char *category, const char *key) {
    if (!category || !key)
        return nullptr;

    return GetCategory(category)->GetProperty(key);
}

Category *Config::GetCategory(std::size_t i) {
    if (i >= m_Categories.size())
        return nullptr;
    return m_Categories[i];
}

Category *Config::GetCategory(const char *name) {
    if (!name)
        return nullptr;

    std::string n = name;
    auto it = m_CategoryMap.find(n);
    if (it != m_CategoryMap.end())
        return it->second;

    auto category = std::make_unique<Category>(this, name);
    m_Categories.reserve(m_Categories.size() + 1);
    const auto inserted = m_CategoryMap.emplace(n, category.get());
    if (!inserted.second)
        return inserted.first->second;
    m_Categories.push_back(category.release());
    TouchSchema();
    return m_Categories.back();
}

const char *Config::GetCategoryComment(const char *category) {
    if (!category)
        return nullptr;

    auto *cate = GetCategory(category);
    return cate->GetComment();
}

void Config::SetCategoryComment(const char *category, const char *comment) {
    if (!category)
        return;

    auto *cate = GetCategory(category);
    cate->SetComment(comment);
}

Category::Category(Config *config, std::string name) : m_Config(config), m_Name(std::move(name)) {}

Category::~Category() {
    for (Property *prop : m_Properties) {
        delete prop;
    }
    m_Properties.clear();
    m_PropertyMap.clear();
}

void Category::SetComment(const char *comment) {
    const std::string value = comment ? comment : "";
    if (m_Comment == value)
        return;
    m_Comment = value;
    if (m_Config)
        m_Config->TouchSchema();
}

Property *Category::GetProperty(std::size_t i) {
    if (i >= m_Properties.size())
        return nullptr;
    return m_Properties[i];
}

Property *Category::GetProperty(const char *key) {
    if (!key)
        return nullptr;

    std::string k = key;
    auto it = m_PropertyMap.find(k);
    if (it != m_PropertyMap.end()) {
        if (it->second)
            return it->second;
        m_PropertyMap.erase(it);
    }

    auto property = std::make_unique<Property>(m_Config, m_Name, k);
    if (m_Config)
        m_Config->RestoreProperty(*property);
    m_Properties.reserve(m_Properties.size() + 1);
    const auto inserted = m_PropertyMap.emplace(k, property.get());
    if (!inserted.second)
        return inserted.first->second;
    m_Properties.push_back(property.release());
    if (m_Config)
        m_Config->TouchSchema();
    return m_Properties.back();
}

bool Category::HasKey(const char *key) const {
    if (!key)
        return false;
    const auto property = m_PropertyMap.find(key);
    return property != m_PropertyMap.end() && property->second;
}

Property::Property(Config *config, std::string category, std::string key) {
    m_Type = NONE;
    m_Value = 0;
    m_Config = config;
    m_Category = std::move(category);
    m_Key = std::move(key);
}

void Property::SetComment(const char *comment) {
    const std::string value = comment ? comment : "";
    if (m_Comment == value)
        return;
    m_Comment = value;
    if (m_Config)
        m_Config->TouchSchema();
}

BML_ConfigPropertyEditor BML_CDECL BML_GetConfigPropertyEditor(const IProperty *property) {
    const auto *concrete = dynamic_cast<const Property *>(property);
    return concrete ? concrete->GetEditorMetadata() : BML_CONFIG_EDITOR_DEFAULT;
}

int BML_CDECL BML_SetConfigPropertyEditor(IProperty *property, BML_ConfigPropertyEditor editor) {
    auto *concrete = dynamic_cast<Property *>(property);
    return concrete && concrete->SetEditorMetadata(editor) ? 1 : 0;
}

size_t BML_CDECL BML_GetConfigPropertyChoiceCount(const IProperty *property) {
    const auto *concrete = dynamic_cast<const Property *>(property);
    return concrete ? concrete->m_Choices.size() : 0;
}

const char *BML_CDECL BML_GetConfigPropertyChoice(const IProperty *property, size_t index) {
    const auto *concrete = dynamic_cast<const Property *>(property);
    return concrete && index < concrete->m_Choices.size()
        ? concrete->m_Choices[index].c_str()
        : nullptr;
}

int BML_CDECL BML_SetConfigPropertyChoices(IProperty *property,
                                 const char *const choices[], size_t count) {
    auto *concrete = dynamic_cast<Property *>(property);
    if (!concrete)
        return 0;
    try {
        return concrete->SetChoiceMetadata(choices, count) ? 1 : 0;
    } catch (...) {
        return 0;
    }
}

BML_ConfigPropertyEditor Property::GetEditorMetadata() const {
    return m_Editor;
}

bool Property::SetEditorMetadata(BML_ConfigPropertyEditor editor) {
    if (editor != BML_CONFIG_EDITOR_DEFAULT &&
        editor != BML_CONFIG_EDITOR_COLOR &&
        editor != BML_CONFIG_EDITOR_CHOICE) {
        return false;
    }
    if (m_Editor == editor)
        return true;
    m_Editor = editor;
    if (m_Config)
        m_Config->TouchSchema();
    return true;
}

bool Property::SetChoiceMetadata(const char *const choices[], std::size_t count) {
    if (!choices && count != 0)
        return false;

    std::vector<std::string> next;
    next.reserve(count);
    std::unordered_set<std::string_view> seen;
    seen.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        if (!choices[index])
            return false;
        const std::string_view choice(choices[index]);
        if (!seen.emplace(choice).second)
            return false;
        next.emplace_back(choice);
    }

    if (m_Choices == next)
        return true;
    m_Choices = std::move(next);
    if (m_Config)
        m_Config->TouchSchema();
    return true;
}

const char *Property::GetString() {
    if (m_Type != STRING)
        return "";
    const auto *value = std::get_if<std::string>(&m_Value);
    return value ? value->c_str() : "";
}

std::size_t Property::GetStringSize() {
    if (GetType() != STRING)
        return 0;
    const auto *value = std::get_if<std::string>(&m_Value);
    return value ? value->size() : 0;
}

bool Property::GetBoolean() {
    if (m_Type != BOOLEAN)
        return false;
    const auto *value = std::get_if<bool>(&m_Value);
    return value ? *value : false;
}

int Property::GetInteger() {
    if (m_Type != INTEGER)
        return 0;
    const auto *value = std::get_if<int>(&m_Value);
    return value ? *value : 0;
}

float Property::GetFloat() {
    if (m_Type != FLOAT)
        return 0.0f;
    const auto *value = std::get_if<float>(&m_Value);
    return value ? *value : 0.0f;
}

CKKEYBOARD Property::GetKey() {
    if (m_Type != KEY)
        return static_cast<CKKEYBOARD>(0);
    const auto *value = std::get_if<int>(&m_Value);
    return value ? static_cast<CKKEYBOARD>(*value) : static_cast<CKKEYBOARD>(0);
}

void Property::SetString(const char *value) {
    if (!value)
        value = "";
    std::string newValue = value;

    const PropertyType previousType = m_Type;
    const auto *current = std::get_if<std::string>(&m_Value);
    if (m_Type != STRING || !current || *current != newValue) {
        m_Value = newValue;
        m_Type = STRING;
        m_Hash = utils::HashString(value);
        SetModified(previousType);
    }
}

void Property::SetBoolean(bool value) {
    const PropertyType previousType = m_Type;
    const auto *current = std::get_if<bool>(&m_Value);
    if (m_Type != BOOLEAN || !current || *current != value) {
        m_Value = value;
        m_Type = BOOLEAN;
        SetModified(previousType);
    }
}

void Property::SetInteger(int value) {
    const PropertyType previousType = m_Type;
    const auto *current = std::get_if<int>(&m_Value);
    if (m_Type != INTEGER || !current || *current != value) {
        m_Value = value;
        m_Type = INTEGER;
        SetModified(previousType);
    }
}

void Property::SetFloat(float value) {
    const PropertyType previousType = m_Type;
    if (m_Type != FLOAT || !ConfigValuesEqual(FLOAT, m_Value, ConfigValue(value))) {
        m_Value = value;
        m_Type = FLOAT;
        SetModified(previousType);
    }
}

void Property::SetKey(CKKEYBOARD value) {
    const PropertyType previousType = m_Type;
    const int newValue = static_cast<int>(value);
    const auto *current = std::get_if<int>(&m_Value);
    if (m_Type != KEY || !current || *current != newValue) {
        m_Value = newValue;
        m_Type = KEY;
        SetModified(previousType);
    }
}

void Property::SetValue(const Value &value) {
    switch (m_Type) {
    case STRING: {
        const auto *typed = std::get_if<std::string>(&value);
        if (typed)
            SetString(typed->c_str());
        break;
    }
    case BOOLEAN: {
        const auto *typed = std::get_if<bool>(&value);
        if (typed)
            SetBoolean(*typed);
        break;
    }
    case INTEGER:
    case KEY: {
        const auto *typed = std::get_if<int>(&value);
        if (!typed)
            break;
        if (m_Type == INTEGER)
            SetInteger(*typed);
        else
            SetKey(static_cast<CKKEYBOARD>(*typed));
        break;
    }
    case FLOAT: {
        const auto *typed = std::get_if<float>(&value);
        if (typed)
            SetFloat(*typed);
        break;
    }
    case NONE:
    default:
        break;
    }
}

void Property::SetDefaultString(const char *value) {
    if (!value)
        value = "";

    if (m_Type != STRING) {
        m_Type = STRING;
        m_Hash = utils::HashString(value);
        m_Value = value;
        if (m_Config)
            m_Config->TouchSchema();
    }
}

void Property::SetDefaultBoolean(bool value) {
    if (m_Type != BOOLEAN) {
        m_Type = BOOLEAN;
        m_Value = value;
        if (m_Config)
            m_Config->TouchSchema();
    }
}

void Property::SetDefaultInteger(int value) {
    if (m_Type != INTEGER) {
        m_Type = INTEGER;
        m_Value = value;
        if (m_Config)
            m_Config->TouchSchema();
    }
}

void Property::SetDefaultFloat(float value) {
    if (m_Type != FLOAT) {
        m_Type = FLOAT;
        m_Value = value;
        if (m_Config)
            m_Config->TouchSchema();
    }
}

void Property::SetDefaultKey(CKKEYBOARD value) {
    if (m_Type != KEY) {
        m_Type = KEY;
        m_Value = static_cast<int>(value);
        if (m_Config)
            m_Config->TouchSchema();
    }
}

std::size_t Property::GetHash() const {
    switch (m_Type) {
    case STRING:
        return m_Hash;
    case INTEGER:
    case KEY:
        return static_cast<std::size_t>(std::get<int>(m_Value));
    case BOOLEAN:
        return std::get<bool>(m_Value) ? 1 : 0;
    case FLOAT: {
        float f = std::get<float>(m_Value);
        std::uint32_t bits;
        std::memcpy(&bits, &f, sizeof(bits));
        return static_cast<std::size_t>(bits);
    }
    default:
        return 0;
    }
}

void Property::CopyValue(Property *o) {
    if (!o) return;

    switch (o->GetType()) {
    case INTEGER:
        SetInteger(o->GetInteger());
        break;
    case FLOAT:
        SetFloat(o->GetFloat());
        break;
    case BOOLEAN:
        SetBoolean(o->GetBoolean());
        break;
    case KEY:
        SetKey(o->GetKey());
        break;
    case STRING:
        SetString(o->GetString());
        break;
    case NONE:
    default:
        break;
    }
}

void Property::SetModified(PropertyType previousType) {
    if (!m_Config)
        return;

    if (previousType == m_Type)
        m_Config->TouchValue();
    else
        m_Config->TouchSchema();
    m_Config->MarkDirty();
    m_Config->QueueNotification(this, m_Category, m_Key);
}
