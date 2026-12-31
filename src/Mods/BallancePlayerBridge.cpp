#include "Mods/BallancePlayerBridge.h"

#include <algorithm>
#include <charconv>
#include <cstring>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

namespace {
    const char *SafeText(const char *text) {
        return text ? text : "";
    }

    const char *StatusErrorText(bp_int32_t status) {
        switch (status) {
        case BP_ERROR_INVALID_ARGUMENT:
            return "The pending Player settings batch is invalid.";
        case BP_ERROR_NOT_FOUND:
            return "A Player setting was not found.";
        case BP_ERROR_NOT_READY:
            return "BallancePlayer host is not ready.";
        case BP_ERROR_WRONG_THREAD:
            return "Player settings can only be changed on the game thread.";
        case BP_ERROR_TYPE_MISMATCH:
            return "A Player setting type mismatch prevented saving.";
        case BP_ERROR_OUT_OF_RANGE:
            return "One or more Player setting values are out of range.";
        case BP_ERROR_CONFLICT:
            return "A Player setting changed outside this menu. Review and try again.";
        case BP_ERROR_IO_FAILED:
            return "Failed to save Player.ini to disk.";
        case BP_ERROR_UNSUPPORTED:
            return "This Player setting or action is unsupported.";
        case BP_ERROR_BUSY:
            return "BallancePlayer is busy (another transition or dialog is active).";
        case BP_OK:
            return "";
        default:
            return "Unable to apply Player settings.";
        }
    }

    std::string FormatSettingValue(const BP_SettingValue &val) {
        if (val.Type == BP_VALUE_BOOL)
            return val.Data.BoolValue != 0 ? "Yes" : "No";
        if (val.Type == BP_VALUE_INT)
            return std::to_string(val.Data.IntValue);
        return {};
    }

    std::string FormatModeLabel(const BP_DisplayModeInfo &mode) {
        return std::to_string(mode.Width) + "x" +
               std::to_string(mode.Height) + "x" +
               std::to_string(mode.Bpp);
    }

    std::string BmlOverlapNote(std::string_view section, std::string_view key) {
        if (section == "Game" && key == "UnlockFramerate") {
            return "While BML+ is active, BML's Graphics -> UnlockFrameRate and SetMaxFrameRate override frame-rate limits.";
        }
        if (section == "Game" && key == "UnlockWidescreen") {
            return "Unlocks non-4:3 modes in the native graphics menu; pair with BML's Graphics -> WidescreenFix for aspect-ratio projection.";
        }
        return {};
    }

    bool SettingValueFromVariant(const BP_SettingSchema &schema,
                                 const ModMenuSettingValue &value,
                                 BP_SettingValue &outVal) {
        std::memset(&outVal, 0, sizeof(outVal));
        if (schema.Type == BP_VALUE_BOOL) {
            const auto *b = std::get_if<bool>(&value);
            if (!b)
                return false;
            outVal.Type = BP_VALUE_BOOL;
            outVal.Data.BoolValue = *b ? 1 : 0;
            return true;
        }
        if (schema.Type == BP_VALUE_INT && schema.Semantic != BP_SEMANTIC_CHOICE) {
            const auto *i = std::get_if<int>(&value);
            if (!i)
                return false;
            outVal.Type = BP_VALUE_INT;
            outVal.Data.IntValue = static_cast<bp_int32_t>(*i);
            return true;
        }
        return false;
    }

    bool ResolveProcessInterfaces(const BP_HostInterface *&outHost,
                                  const BP_ConfigInterface *&outConfig,
                                  const BP_DisplayInterface *&outDisplay) {
        outHost = nullptr;
        outConfig = nullptr;
        outDisplay = nullptr;

        HMODULE exeModule = ::GetModuleHandleW(nullptr);
        if (!exeModule)
            return false;

        auto *getHostInterface = reinterpret_cast<BP_GetHostInterfaceFn>(
            ::GetProcAddress(exeModule, BP_HOST_ENTRY_SYMBOL));
        if (!getHostInterface)
            return false;

        const void *rawHost = nullptr;
        const void *rawConfig = nullptr;
        const void *rawDisplay = nullptr;
        if (getHostInterface(BP_HOST_INTERFACE_ID, BP_HOST_INTERFACE_MAJOR, &rawHost) != BP_OK ||
            getHostInterface(BP_CONFIG_INTERFACE_ID, BP_CONFIG_INTERFACE_MAJOR, &rawConfig) != BP_OK) {
            return false;
        }
        (void) getHostInterface(BP_DISPLAY_INTERFACE_ID, BP_DISPLAY_INTERFACE_MAJOR, &rawDisplay);

        outHost = static_cast<const BP_HostInterface *>(rawHost);
        outConfig = static_cast<const BP_ConfigInterface *>(rawConfig);
        outDisplay = static_cast<const BP_DisplayInterface *>(rawDisplay);
        return BP_IFACE_HAS(outHost, BP_HostInterface, GetHostInfo) &&
               BP_IFACE_HAS(outConfig, BP_ConfigInterface, GetSettingCount) &&
               BP_IFACE_HAS(outConfig, BP_ConfigInterface, GetSettingSchema) &&
               BP_IFACE_HAS(outConfig, BP_ConfigInterface, GetSettingState) &&
               BP_IFACE_HAS(outConfig, BP_ConfigInterface, ApplyEdits);
    }
} // namespace

bool BallancePlayerBridge::IsProcessHostAvailable() {
    const BP_HostInterface *host = nullptr;
    const BP_ConfigInterface *config = nullptr;
    const BP_DisplayInterface *display = nullptr;
    return ResolveProcessInterfaces(host, config, display);
}

bool BallancePlayerBridge::ConnectProcessHost() {
    if (IsAvailable())
        return true;

    const BP_HostInterface *host = nullptr;
    const BP_ConfigInterface *config = nullptr;
    const BP_DisplayInterface *display = nullptr;
    if (!ResolveProcessInterfaces(host, config, display))
        return false;

    AttachInterfaces(host, config, display);
    return IsAvailable();
}

void BallancePlayerBridge::AttachInterfaces(const BP_HostInterface *host,
                                            const BP_ConfigInterface *config,
                                            const BP_DisplayInterface *display) {
    m_Host = host;
    m_Config = config;
    m_Display = display;
    m_DisplayDraft = {};
}

void BallancePlayerBridge::Detach() {
    m_Host = nullptr;
    m_Config = nullptr;
    m_Display = nullptr;
    m_DisplayDraft = {};
}

bool BallancePlayerBridge::IsAvailable() const {
    return BP_IFACE_HAS(m_Host, BP_HostInterface, GetHostInfo) &&
           BP_IFACE_HAS(m_Config, BP_ConfigInterface, GetSettingCount) &&
           BP_IFACE_HAS(m_Config, BP_ConfigInterface, GetSettingSchema) &&
           BP_IFACE_HAS(m_Config, BP_ConfigInterface, GetSettingState) &&
           BP_IFACE_HAS(m_Config, BP_ConfigInterface, ApplyEdits);
}

bool BallancePlayerBridge::HasDisplay() const {
    return BP_IFACE_HAS(m_Display, BP_DisplayInterface, GetState) &&
           BP_IFACE_HAS(m_Display, BP_DisplayInterface, GetDriverCount) &&
           BP_IFACE_HAS(m_Display, BP_DisplayInterface, GetDriverInfo) &&
           BP_IFACE_HAS(m_Display, BP_DisplayInterface, GetDisplayModeCount) &&
           BP_IFACE_HAS(m_Display, BP_DisplayInterface, GetDisplayModeInfo) &&
           BP_IFACE_HAS(m_Display, BP_DisplayInterface, ApplyDisplay);
}

bool BallancePlayerBridge::IsRestartSupported() const {
    return QueryRestartState().RestartSupported != 0;
}

bool BallancePlayerBridge::IsRestartRequired() const {
    return QueryRestartState().RestartRequired != 0;
}

std::string BallancePlayerBridge::GetDisplayName() const {
    if (BP_IFACE_HAS(m_Host, BP_HostInterface, GetHostInfo)) {
        BP_HostInfo info{};
        info.StructSize = sizeof(info);
        if (m_Host->GetHostInfo(&info) == BP_OK && info.HostName && info.HostName[0] != '\0') {
            if (std::strcmp(info.HostName, "BallancePlayer") == 0)
                return "Ballance Player";
            return info.HostName;
        }
    }
    return "Ballance Player";
}

std::string BallancePlayerBridge::GetAuthor() const {
    if (BP_IFACE_HAS(m_Host, BP_HostInterface, GetHostInfo)) {
        BP_HostInfo info{};
        info.StructSize = sizeof(info);
        if (m_Host->GetHostInfo(&info) == BP_OK && info.Author && info.Author[0] != '\0')
            return info.Author;
    }
    return "doyaGu";
}

std::string BallancePlayerBridge::GetVersionString() const {
    if (BP_IFACE_HAS(m_Host, BP_HostInterface, GetHostInfo)) {
        BP_HostInfo info{};
        info.StructSize = sizeof(info);
        if (m_Host->GetHostInfo(&info) == BP_OK &&
            info.VersionString && info.VersionString[0] != '\0') {
            return info.VersionString;
        }
    }
    return {};
}

std::string BallancePlayerBridge::BuildDescription() const {
    std::string description;
    if (BP_IFACE_HAS(m_Host, BP_HostInterface, GetHostInfo)) {
        BP_HostInfo info{};
        info.StructSize = sizeof(info);
        if (m_Host->GetHostInfo(&info) == BP_OK)
            description = SafeText(info.Description);
    }

    const std::string configPath = GetConfigPath();
    if (!configPath.empty()) {
        if (!description.empty())
            description += "\n\n";
        description += "Config: " + configPath;
    }
    return description;
}

std::string BallancePlayerBridge::GetConfigPath() const {
    if (!BP_IFACE_HAS(m_Host, BP_HostInterface, GetPath))
        return {};

    size_t required = 0;
    if (m_Host->GetPath(BP_PATH_CONFIG, nullptr, 0, &required) != BP_OK || required == 0)
        return {};

    std::string path(required, '\0');
    size_t actual = 0;
    if (m_Host->GetPath(BP_PATH_CONFIG, path.data(), path.size() + 1, &actual) != BP_OK)
        return {};
    path.resize(actual);
    return path;
}

BP_RestartState BallancePlayerBridge::QueryRestartState() const {
    BP_RestartState state{};
    state.StructSize = sizeof(state);
    if (BP_IFACE_HAS(m_Host, BP_HostInterface, GetRestartState)) {
        (void) m_Host->GetRestartState(&state);
    }
    return state;
}

bool BallancePlayerBridge::QueryRevisions(std::uint64_t &schemaRevision,
                                          std::uint64_t &valueRevision) const {
    if (!IsAvailable() || !BP_IFACE_HAS(m_Config, BP_ConfigInterface, GetRevisions))
        return false;

    BP_ConfigRevisions rev{};
    rev.StructSize = sizeof(rev);
    if (m_Config->GetRevisions(&rev) != BP_OK)
        return false;

    schemaRevision = rev.SchemaRevision;
    valueRevision = rev.ValueRevision;
    if (HasDisplay() && BP_IFACE_HAS(m_Display, BP_DisplayInterface, GetRevision)) {
        bp_uint64_t dispRev = 0;
        if (m_Display->GetRevision(&dispRev) == BP_OK)
            valueRevision += dispRev;
    }
    return true;
}

bool BallancePlayerBridge::ResolveChoiceLabel(bp_uint32_t settingIndex, bp_int32_t intValue,
                                              std::string &outLabel) const {
    if (!BP_IFACE_HAS(m_Config, BP_ConfigInterface, GetSettingSchema) ||
        !BP_IFACE_HAS(m_Config, BP_ConfigInterface, GetChoiceInfo)) {
        return false;
    }

    BP_SettingSchema schema{};
    schema.StructSize = sizeof(schema);
    if (m_Config->GetSettingSchema(settingIndex, &schema) != BP_OK)
        return false;

    for (bp_uint32_t i = 0; i < schema.ChoiceCount; ++i) {
        BP_SettingChoice choice{};
        choice.StructSize = sizeof(choice);
        if (m_Config->GetChoiceInfo(settingIndex, i, &choice) == BP_OK &&
            choice.Value == intValue) {
            outLabel = SafeText(choice.Label);
            return true;
        }
    }
    outLabel = std::to_string(intValue);
    return false;
}

bool BallancePlayerBridge::ResolveChoiceValue(bp_uint32_t settingIndex, std::string_view label,
                                              bp_int32_t &outValue) const {
    if (!BP_IFACE_HAS(m_Config, BP_ConfigInterface, GetSettingSchema) ||
        !BP_IFACE_HAS(m_Config, BP_ConfigInterface, GetChoiceInfo)) {
        return false;
    }

    BP_SettingSchema schema{};
    schema.StructSize = sizeof(schema);
    if (m_Config->GetSettingSchema(settingIndex, &schema) != BP_OK)
        return false;

    for (bp_uint32_t i = 0; i < schema.ChoiceCount; ++i) {
        BP_SettingChoice choice{};
        choice.StructSize = sizeof(choice);
        if (m_Config->GetChoiceInfo(settingIndex, i, &choice) == BP_OK &&
            choice.Label && label == choice.Label) {
            outValue = choice.Value;
            return true;
        }
    }
    return false;
}

bool BallancePlayerBridge::BuildSettings(const ModMenuOwner &owner,
                                         ModMenuSettingsSnapshot &outSnapshot) const {
    outSnapshot = {};
    if (!IsAvailable())
        return false;

    (void) QueryRevisions(outSnapshot.schemaRevision, outSnapshot.valueRevision);

    const BP_RestartState restart = QueryRestartState();
    if (restart.RestartRequired != 0) {
        outSnapshot.diagnostic = "Restart Ballance Player to apply " +
                                 std::to_string(restart.PendingSettingCount) +
                                 " pending setting change(s).";
    }

    bp_uint32_t categoryCount = 0;
    bp_uint32_t settingCount = 0;
    if (!BP_IFACE_HAS(m_Config, BP_ConfigInterface, GetCategoryCount) ||
        !BP_IFACE_HAS(m_Config, BP_ConfigInterface, GetCategoryInfo) ||
        m_Config->GetCategoryCount(&categoryCount) != BP_OK ||
        m_Config->GetSettingCount(&settingCount) != BP_OK) {
        return true;
    }

    const bool hasDisplay = HasDisplay();
    outSnapshot.categories.reserve(categoryCount);

    for (bp_uint32_t catIdx = 0; catIdx < categoryCount; ++catIdx) {
        BP_CategoryInfo catInfo{};
        catInfo.StructSize = sizeof(catInfo);
        if (m_Config->GetCategoryInfo(catIdx, &catInfo) != BP_OK)
            continue;

        const std::string catId = SafeText(catInfo.Id);
        // Dedicated Graphics ModMenuPage handles driver/mode/fullscreen coupling when Display is available.
        if (catId == "Graphics" && hasDisplay)
            continue;

        ModMenuCategoryDocument category;
        category.key.id = catId;
        category.label = SafeText(catInfo.Label);
        if (category.label.empty())
            category.label = catId;
        category.description = SafeText(catInfo.Description);

        for (bp_uint32_t sIdx = 0; sIdx < settingCount; ++sIdx) {
            BP_SettingSchema schema{};
            schema.StructSize = sizeof(schema);
            if (m_Config->GetSettingSchema(sIdx, &schema) != BP_OK)
                continue;
            if (schema.CategoryIndex != catIdx)
                continue;
            if (schema.Type != BP_VALUE_BOOL && schema.Type != BP_VALUE_INT)
                continue;
            if ((schema.Flags & BP_SETTING_READ_ONLY) != 0)
                continue;

            BP_SettingState state{};
            state.StructSize = sizeof(state);
            if (m_Config->GetSettingState(sIdx, &state) != BP_OK)
                continue;

            ModMenuSettingDocument setting;
            setting.key = {owner, catId, SafeText(schema.Key)};
            setting.label = SafeText(schema.Label);
            if (setting.label.empty())
                setting.label = setting.key.property;

            std::string desc = SafeText(schema.Description);
            if ((state.StateFlags & BP_SETTING_STATE_RESTART_PENDING) != 0) {
                desc += "\n\n[Restart pending: saved value will take effect on next launch]";
            } else if ((schema.Flags & BP_SETTING_REQUIRES_RESTART) != 0) {
                desc += "\n\n[Requires Player restart]";
            }
            if ((state.StateFlags & BP_SETTING_STATE_CLI_OVERRIDDEN) != 0) {
                std::string rtText;
                if (schema.Semantic == BP_SEMANTIC_CHOICE && schema.Type == BP_VALUE_INT)
                    (void) ResolveChoiceLabel(sIdx, state.RuntimeValue.Data.IntValue, rtText);
                else
                    rtText = FormatSettingValue(state.RuntimeValue);
                desc += "\n[CLI overridden this session: runtime=" + rtText + "]";
            }
            const std::string overlap = BmlOverlapNote(catId, setting.key.property);
            if (!overlap.empty())
                desc += "\n\n" + overlap;
            setting.description = std::move(desc);

            if (schema.Type == BP_VALUE_BOOL) {
                setting.type = IProperty::BOOLEAN;
                setting.value = (state.PersistentValue.Data.BoolValue != 0);
            } else if (schema.Type == BP_VALUE_INT &&
                       schema.Semantic == BP_SEMANTIC_CHOICE &&
                       schema.ChoiceCount > 0 &&
                       BP_IFACE_HAS(m_Config, BP_ConfigInterface, GetChoiceInfo)) {
                setting.type = IProperty::STRING;
                setting.editor = BML_CONFIG_EDITOR_CHOICE;
                std::string currentLabel;
                (void) ResolveChoiceLabel(sIdx, state.PersistentValue.Data.IntValue, currentLabel);
                setting.value = currentLabel;
                setting.choices.reserve(schema.ChoiceCount + 1);
                for (bp_uint32_t c = 0; c < schema.ChoiceCount; ++c) {
                    BP_SettingChoice choice{};
                    choice.StructSize = sizeof(choice);
                    if (m_Config->GetChoiceInfo(sIdx, c, &choice) == BP_OK && choice.Label)
                        setting.choices.emplace_back(choice.Label);
                }
                if (std::find(setting.choices.begin(), setting.choices.end(), currentLabel) ==
                    setting.choices.end()) {
                    setting.choices.push_back(currentLabel);
                }
            } else {
                setting.type = IProperty::INTEGER;
                setting.value = static_cast<int>(state.PersistentValue.Data.IntValue);
            }

            category.settings.push_back(std::move(setting));
        }

        outSnapshot.categories.push_back(std::move(category));
    }

    return true;
}

ModMenuSettingsApplyResult BallancePlayerBridge::ApplyEdits(const ModMenuEditBatch &batch) {
    ModMenuSettingsApplyResult result;
    if (!IsAvailable()) {
        result.error = "BallancePlayer host interface is unavailable.";
        return result;
    }

    if (!BP_IFACE_HAS(m_Config, BP_ConfigInterface, FindSetting)) {
        result.error = "BallancePlayer config lookup is unavailable.";
        return result;
    }

    std::vector<BP_ConfigEdit> edits;
    edits.reserve(batch.edits.size());

    for (const ModMenuEdit &src : batch.edits) {
        bp_uint32_t settingIdx = 0;
        const bp_int32_t found = m_Config->FindSetting(
            src.key.category.c_str(), src.key.property.c_str(), &settingIdx);
        if (found != BP_OK) {
            result.error = StatusErrorText(found);
            return result;
        }

        BP_SettingSchema schema{};
        schema.StructSize = sizeof(schema);
        if (m_Config->GetSettingSchema(settingIdx, &schema) != BP_OK) {
            result.error = "Failed to inspect Player setting schema.";
            return result;
        }

        BP_ConfigEdit edit{};
        edit.StructSize = sizeof(edit);
        edit.Section = src.key.category.c_str();
        edit.Key = src.key.property.c_str();
        edit.HasBaseValue = 1;

        if (schema.Type == BP_VALUE_INT && schema.Semantic == BP_SEMANTIC_CHOICE) {
            const auto *newStr = std::get_if<std::string>(&src.value);
            const auto *baseStr = std::get_if<std::string>(&src.baseline);
            if (!newStr || !baseStr) {
                result.error = StatusErrorText(BP_ERROR_TYPE_MISMATCH);
                return result;
            }
            bp_int32_t newInt = 0;
            bp_int32_t baseInt = 0;
            auto resolveBaselineChoice = [&](std::string_view text, bp_int32_t &out) {
                if (ResolveChoiceValue(settingIdx, text, out))
                    return true;
                const char *first = text.data();
                const char *last = first + text.size();
                bp_int32_t parsed = 0;
                const auto [ptr, ec] = std::from_chars(first, last, parsed);
                if (ec != std::errc{} || ptr != last || std::to_string(parsed) != text)
                    return false;
                std::string dummy;
                if (ResolveChoiceLabel(settingIdx, parsed, dummy))
                    return false;
                out = parsed;
                return true;
            };
            if (!ResolveChoiceValue(settingIdx, *newStr, newInt) ||
                !resolveBaselineChoice(*baseStr, baseInt)) {
                result.error = StatusErrorText(BP_ERROR_OUT_OF_RANGE);
                return result;
            }
            edit.NewValue.Type = BP_VALUE_INT;
            edit.NewValue.Data.IntValue = newInt;
            edit.BaseValue.Type = BP_VALUE_INT;
            edit.BaseValue.Data.IntValue = baseInt;
        } else {
            if (!SettingValueFromVariant(schema, src.value, edit.NewValue) ||
                !SettingValueFromVariant(schema, src.baseline, edit.BaseValue)) {
                result.error = StatusErrorText(BP_ERROR_TYPE_MISMATCH);
                return result;
            }
        }

        edits.push_back(edit);
    }

    BP_ConfigApplyRequest req{};
    req.StructSize = sizeof(req);
    req.Flags = BP_APPLY_DEFAULT;
    req.ExpectedSchemaRevision = batch.expectedSchemaRevision;
    req.ExpectedValueRevision = 0; // Fine-grained per-edit BaseValue CAS
    req.Edits = edits.empty() ? nullptr : edits.data();
    req.EditCount = edits.size();

    BP_ConfigApplyResult res{};
    res.StructSize = sizeof(res);
    const bp_int32_t status = m_Config->ApplyEdits(&req, &res);
    if (status != BP_OK) {
        result.error = StatusErrorText(status);
        return result;
    }

    std::uint64_t schemaRev = 0;
    if (!QueryRevisions(schemaRev, result.valueRevision))
        result.valueRevision = res.NewValueRevision;
    result.ok = true;
    return result;
}

void BallancePlayerBridge::EnterGraphicsPage() {
    m_DisplayDraft = {};
    RevertGraphicsDraft();
}

void BallancePlayerBridge::SynchronizeGraphicsDraft() {
    if (!HasDisplay())
        return;

    bp_uint64_t rev = 0;
    if (BP_IFACE_HAS(m_Display, BP_DisplayInterface, GetRevision) &&
        m_Display->GetRevision(&rev) == BP_OK) {
        if (rev == m_DisplayDraft.observedRevision)
            return;
    }

    BP_DisplayState state{};
    state.StructSize = sizeof(state);
    if (m_Display->GetState(&state) != BP_OK)
        return;

    m_DisplayDraft.observedRevision = state.Revision;
    m_DisplayDraft.transitionPending = (state.TransitionPending != 0);
    if (state.LastApplyStatus != BP_OK && state.LastApplyMessage[0] != '\0')
        m_DisplayDraft.errorMessage = state.LastApplyMessage;

    if (!m_DisplayDraft.dirty) {
        std::string preservedStatus =
            (state.LastApplyStatus == BP_OK) ? std::move(m_DisplayDraft.statusMessage) : std::string();
        RevertGraphicsDraft();
        if (m_DisplayDraft.errorMessage.empty())
            m_DisplayDraft.statusMessage = std::move(preservedStatus);
    }
}

void BallancePlayerBridge::ReloadModesForSelectedDriver(int preferredWidth,
                                                        int preferredHeight,
                                                        int preferredBpp) {
    m_DisplayDraft.modes.clear();
    m_DisplayDraft.selectedModePos = 0;

    if (!HasDisplay() || m_DisplayDraft.drivers.empty())
        return;

    const int drvPos = std::clamp(
        m_DisplayDraft.selectedDriverPos, 0,
        static_cast<int>(m_DisplayDraft.drivers.size()) - 1);
    const int driverIndex = m_DisplayDraft.drivers[static_cast<std::size_t>(drvPos)].driverIndex;

    bp_uint32_t modeCount = 0;
    if (m_Display->GetDisplayModeCount(driverIndex, BP_DISPLAY_MODE_FILTER_DEDUP_HIGHEST_HZ, &modeCount) != BP_OK)
        return;

    m_DisplayDraft.modes.reserve(modeCount);
    int exactMatch = -1;
    for (bp_uint32_t i = 0; i < modeCount; ++i) {
        BP_DisplayModeInfo info{};
        info.StructSize = sizeof(info);
        if (m_Display->GetDisplayModeInfo(
                driverIndex, i, BP_DISPLAY_MODE_FILTER_DEDUP_HIGHEST_HZ, &info) != BP_OK) {
            continue;
        }
        PlayerDisplayModeOption opt;
        opt.nativeModeIndex = info.NativeModeIndex;
        opt.width = info.Width;
        opt.height = info.Height;
        opt.bpp = info.Bpp;
        opt.refreshRate = info.RefreshRate;
        opt.flags = info.Flags;
        opt.label = FormatModeLabel(info);

        const int pos = static_cast<int>(m_DisplayDraft.modes.size());
        if (opt.width == preferredWidth && opt.height == preferredHeight && opt.bpp == preferredBpp)
            exactMatch = pos;
        m_DisplayDraft.modes.push_back(std::move(opt));
    }

    if (exactMatch < 0) {
        // A custom window size need not correspond to any enumerated mode.
        const auto &base = m_DisplayDraft.baseline;
        PlayerDisplayModeOption placeholder;
        placeholder.width = preferredWidth;
        placeholder.height = preferredHeight;
        placeholder.bpp = preferredBpp;
        placeholder.label = driverIndex == base.PersistentDriver
            ? std::to_string(preferredWidth) + "x" + std::to_string(preferredHeight) +
              "x" + std::to_string(preferredBpp) + " (saved)"
            : "Select a resolution";
        exactMatch = static_cast<int>(m_DisplayDraft.modes.size());
        m_DisplayDraft.modes.push_back(std::move(placeholder));
    }
    m_DisplayDraft.selectedModePos = exactMatch;
}

void BallancePlayerBridge::RevertGraphicsDraft() {
    m_DisplayDraft = {};
    if (!HasDisplay())
        return;

    BP_DisplayState state{};
    state.StructSize = sizeof(state);
    if (m_Display->GetState(&state) != BP_OK)
        return;

    m_DisplayDraft.observedRevision = state.Revision;
    auto &base = m_DisplayDraft.baseline;
    auto read = [&](const char *key, bp_int32_t &value, bool boolean = false) {
        bp_uint32_t index = 0;
        BP_SettingState setting{};
        setting.StructSize = sizeof(setting);
        if (!BP_IFACE_HAS(m_Config, BP_ConfigInterface, FindSetting) ||
            m_Config->FindSetting("Graphics", key, &index) != BP_OK ||
            m_Config->GetSettingState(index, &setting) != BP_OK ||
            setting.PersistentValue.Type != (boolean ? BP_VALUE_BOOL : BP_VALUE_INT))
            return false;
        value = boolean ? setting.PersistentValue.Data.BoolValue : setting.PersistentValue.Data.IntValue;
        return true;
    };
    if (!state.Revision || !read("Width", base.Width) || !read("Height", base.Height) ||
        !read("BitsPerPixel", base.Bpp) || !read("FullScreen", base.FullScreen, true)) {
        m_DisplayDraft.errorMessage = "Could not read saved display settings.";
        return;
    }
    base.PersistentDriver = state.PersistentDriver;
    base.Revision = state.Revision;
    m_DisplayDraft.fullscreen = base.FullScreen != 0;
    m_DisplayDraft.transitionPending = (state.TransitionPending != 0);
    m_DisplayDraft.restartRequired = (state.PersistentDriver != state.Driver) || IsRestartRequired();
    if (state.LastApplyStatus != BP_OK && state.LastApplyMessage[0] != '\0')
        m_DisplayDraft.errorMessage = state.LastApplyMessage;

    bp_uint32_t driverCount = 0;
    if (m_Display->GetDriverCount(&driverCount) == BP_OK) {
        m_DisplayDraft.drivers.reserve(driverCount);
        for (bp_uint32_t i = 0; i < driverCount; ++i) {
            BP_DriverInfo info{};
            info.StructSize = sizeof(info);
            if (m_Display->GetDriverInfo(static_cast<bp_int32_t>(i), &info) != BP_OK)
                continue;
            PlayerDisplayDriverOption opt;
            opt.driverIndex = info.DriverIndex;
            opt.label = std::to_string(info.DriverIndex) + ": " +
                        (info.Name[0] != '\0' ? std::string(info.Name) : std::string("Driver"));
            opt.description = info.Description;
            if (opt.driverIndex == state.PersistentDriver)
                m_DisplayDraft.selectedDriverPos = static_cast<int>(m_DisplayDraft.drivers.size());
            m_DisplayDraft.drivers.push_back(std::move(opt));
        }
    }

    if (m_DisplayDraft.drivers.empty() ||
        m_DisplayDraft.drivers[m_DisplayDraft.selectedDriverPos].driverIndex != base.PersistentDriver) {
        m_DisplayDraft.drivers.push_back({base.PersistentDriver, "Saved driver (unavailable)", {}});
        m_DisplayDraft.selectedDriverPos = static_cast<int>(m_DisplayDraft.drivers.size()) - 1;
    }
    ReloadModesForSelectedDriver(base.Width, base.Height, base.Bpp);
}

void BallancePlayerBridge::SelectGraphicsDriver(int driverPos) {
    if (driverPos < 0 || driverPos >= static_cast<int>(m_DisplayDraft.drivers.size()))
        return;
    if (driverPos == m_DisplayDraft.selectedDriverPos)
        return;

    const auto &base = m_DisplayDraft.baseline;
    m_DisplayDraft.selectedDriverPos = driverPos;
    ReloadModesForSelectedDriver(base.Width, base.Height, base.Bpp);
    m_DisplayDraft.dirty = true;
    m_DisplayDraft.errorMessage.clear();
    m_DisplayDraft.statusMessage.clear();
}

void BallancePlayerBridge::SelectGraphicsMode(int modePos) {
    if (modePos < 0 || modePos >= static_cast<int>(m_DisplayDraft.modes.size()))
        return;
    if (modePos == m_DisplayDraft.selectedModePos)
        return;
    m_DisplayDraft.selectedModePos = modePos;
    m_DisplayDraft.dirty = true;
    m_DisplayDraft.errorMessage.clear();
    m_DisplayDraft.statusMessage.clear();
}

void BallancePlayerBridge::SetGraphicsFullscreen(bool fullscreen) {
    if (m_DisplayDraft.fullscreen == fullscreen)
        return;
    m_DisplayDraft.fullscreen = fullscreen;
    m_DisplayDraft.dirty = true;
    m_DisplayDraft.errorMessage.clear();
    m_DisplayDraft.statusMessage.clear();
}

bool BallancePlayerBridge::ApplyGraphicsDraft() {
    if (!HasDisplay()) {
        m_DisplayDraft.errorMessage = "Display interface unavailable.";
        return false;
    }

    BP_DisplayApplyRequest req{};
    req.StructSize = sizeof(req);
    const auto &base = m_DisplayDraft.baseline;
    if (!base.Revision || m_DisplayDraft.transitionPending) {
        m_DisplayDraft.errorMessage = "Display settings are unavailable or a transition is pending.";
        return false;
    }
    req.ExpectedRevision = base.Revision;
    req.ApplyFlags = BP_APPLY_DEFAULT;
    req.FullScreen = m_DisplayDraft.fullscreen ? 1 : 0;
    if (req.FullScreen != base.FullScreen)
        req.FieldMask |= BP_DISPLAY_FIELD_FULLSCREEN;
    req.Driver = m_DisplayDraft.drivers[m_DisplayDraft.selectedDriverPos].driverIndex;
    if (req.Driver != base.PersistentDriver)
        req.FieldMask |= BP_DISPLAY_FIELD_DRIVER;
    if (!m_DisplayDraft.modes.empty()) {
        const auto &mode = m_DisplayDraft.modes[m_DisplayDraft.selectedModePos];
        if (mode.nativeModeIndex < 0 && req.Driver != base.PersistentDriver) {
            m_DisplayDraft.errorMessage = "Select a resolution for the new driver.";
            return false;
        }
        if (mode.width != base.Width || mode.height != base.Height || mode.bpp != base.Bpp) {
            req.FieldMask |= BP_DISPLAY_FIELD_MODE;
            req.Width = mode.width;
            req.Height = mode.height;
            req.Bpp = mode.bpp;
        }
    } else if (req.Driver != base.PersistentDriver) {
        m_DisplayDraft.errorMessage = "No modes available for the new driver.";
        return false;
    }
    if (!req.FieldMask) {
        RevertGraphicsDraft();
        return true;
    }

    BP_DisplayApplyResult res{};
    res.StructSize = sizeof(res);
    const bp_int32_t status = m_Display->ApplyDisplay(&req, &res);
    if (status != BP_OK) {
        m_DisplayDraft.errorMessage = StatusErrorText(status);
        return false;
    }

    RevertGraphicsDraft();
    m_DisplayDraft.dirty = false;
    m_DisplayDraft.transitionPending = (res.Deferred != 0);
    m_DisplayDraft.restartRequired = (res.RestartRequired != 0) || IsRestartRequired();
    m_DisplayDraft.errorMessage.clear();
    m_DisplayDraft.statusMessage = res.RestartRequired != 0
        ? "Saved to Player.ini. Restart Player for driver/color depth changes to fully take effect."
        : "Display settings saved and applied.";
    return true;
}

bool BallancePlayerBridge::CenterWindow(std::string &outMessage) {
    if (!IsAvailable()) {
        outMessage = "BallancePlayer host interface is unavailable.";
        return false;
    }

    BP_ConfigEdit edits[2]{};
    edits[0].StructSize = sizeof(BP_ConfigEdit);
    edits[0].Section = "Window";
    edits[0].Key = "X";
    edits[0].NewValue.Type = BP_VALUE_INT;
    edits[0].NewValue.Data.IntValue = BP_WINDOW_COORD_AUTO;
    edits[1].StructSize = sizeof(BP_ConfigEdit);
    edits[1].Section = "Window";
    edits[1].Key = "Y";
    edits[1].NewValue.Type = BP_VALUE_INT;
    edits[1].NewValue.Data.IntValue = BP_WINDOW_COORD_AUTO;

    BP_ConfigApplyRequest req{};
    req.StructSize = sizeof(req);
    req.Flags = BP_APPLY_DEFAULT;
    req.Edits = edits;
    req.EditCount = 2;

    BP_ConfigApplyResult res{};
    res.StructSize = sizeof(res);
    const bp_int32_t status = m_Config->ApplyEdits(&req, &res);
    if (status != BP_OK) {
        outMessage = StatusErrorText(status);
        return false;
    }

    outMessage = "Window centered and saved.";
    return true;
}

bool BallancePlayerBridge::ResetAllDefaults(std::string &outMessage) {
    if (!IsAvailable() || !BP_IFACE_HAS(m_Config, BP_ConfigInterface, ResetDefaults)) {
        outMessage = "ResetDefaults is unavailable.";
        return false;
    }

    BP_ConfigApplyResult res{};
    res.StructSize = sizeof(res);
    const bp_int32_t status = m_Config->ResetDefaults(nullptr, BP_APPLY_DEFAULT, &res);
    if (status != BP_OK) {
        outMessage = StatusErrorText(status);
        return false;
    }

    RevertGraphicsDraft();
    outMessage = res.RestartRequired != 0
        ? "Player.ini reset to defaults. Restart Player to apply startup changes."
        : "Player.ini reset to defaults.";
    return true;
}

bool BallancePlayerBridge::RequestRestart(std::string &outMessage) {
    if (!BP_IFACE_HAS(m_Host, BP_HostInterface, RequestRestart)) {
        outMessage = "Restart is not supported by this Player.";
        return false;
    }

    BP_RestartRequest req{};
    req.StructSize = sizeof(req);
    req.Flags = BP_RESTART_DROP_RUNTIME_CLI_ARGS;
    const bp_int32_t status = m_Host->RequestRestart(&req);
    if (status != BP_OK) {
        outMessage = StatusErrorText(status);
        return false;
    }

    outMessage = "Restarting Ballance Player...";
    return true;
}
