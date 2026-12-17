#include "ModMenu/PlayerHostBridge.h"

#include <algorithm>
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
                                 const PlayerHostBridge &bridge,
                                 bp_uint32_t settingIndex,
                                 BP_SettingValue &outVal) {
        (void) bridge;
        (void) settingIndex;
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
} // namespace

bool PlayerHostBridge::ConnectProcessHost() {
    if (IsAvailable())
        return true;

    HMODULE exeModule = ::GetModuleHandleW(nullptr);
    if (!exeModule)
        return false;

    auto *getHostInterface = reinterpret_cast<BP_GetHostInterfaceFn>(
        ::GetProcAddress(exeModule, BP_HOST_ENTRY_SYMBOL));
    m_ProbedProcess = true;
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

    AttachInterfaces(
        static_cast<const BP_HostInterface *>(rawHost),
        static_cast<const BP_ConfigInterface *>(rawConfig),
        static_cast<const BP_DisplayInterface *>(rawDisplay));
    return IsAvailable();
}

void PlayerHostBridge::AttachInterfaces(const BP_HostInterface *host,
                                        const BP_ConfigInterface *config,
                                        const BP_DisplayInterface *display) {
    m_Host = host;
    m_Config = config;
    m_Display = display;
    m_ProbedProcess = true;
    m_DisplayDraft = {};
}

void PlayerHostBridge::Detach() {
    m_Host = nullptr;
    m_Config = nullptr;
    m_Display = nullptr;
    m_DisplayDraft = {};
}

bool PlayerHostBridge::IsAvailable() const {
    return BP_IFACE_HAS(m_Host, BP_HostInterface, GetHostInfo) &&
           BP_IFACE_HAS(m_Config, BP_ConfigInterface, GetSettingCount) &&
           BP_IFACE_HAS(m_Config, BP_ConfigInterface, GetSettingSchema) &&
           BP_IFACE_HAS(m_Config, BP_ConfigInterface, GetSettingState) &&
           BP_IFACE_HAS(m_Config, BP_ConfigInterface, ApplyEdits);
}

bool PlayerHostBridge::HasDisplay() const {
    return BP_IFACE_HAS(m_Display, BP_DisplayInterface, GetState) &&
           BP_IFACE_HAS(m_Display, BP_DisplayInterface, GetDriverCount) &&
           BP_IFACE_HAS(m_Display, BP_DisplayInterface, GetDriverInfo) &&
           BP_IFACE_HAS(m_Display, BP_DisplayInterface, GetDisplayModeCount) &&
           BP_IFACE_HAS(m_Display, BP_DisplayInterface, GetDisplayModeInfo) &&
           BP_IFACE_HAS(m_Display, BP_DisplayInterface, ApplyDisplay);
}

bool PlayerHostBridge::IsRestartSupported() const {
    const BP_RestartState state = QueryRestartState();
    return state.RestartSupported != 0;
}

bool PlayerHostBridge::IsRestartRequired() const {
    const BP_RestartState state = QueryRestartState();
    return state.RestartRequired != 0;
}

ModMenuOwner PlayerHostBridge::GetOwner() const {
    return {HostOwnerId, HostRegistration, 0};
}

std::string PlayerHostBridge::GetDisplayName() const {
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

std::string PlayerHostBridge::GetConfigPath() const {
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

BP_RestartState PlayerHostBridge::QueryRestartState() const {
    BP_RestartState state{};
    state.StructSize = sizeof(state);
    if (BP_IFACE_HAS(m_Host, BP_HostInterface, GetRestartState)) {
        (void) m_Host->GetRestartState(&state);
    }
    return state;
}

bool PlayerHostBridge::QueryRevisions(std::uint64_t &schemaRevision,
                                      std::uint64_t &valueRevision,
                                      std::uint64_t &pageRevision) const {
    if (!IsAvailable() || !BP_IFACE_HAS(m_Config, BP_ConfigInterface, GetRevisions))
        return false;

    BP_ConfigRevisions rev{};
    rev.StructSize = sizeof(rev);
    if (m_Config->GetRevisions(&rev) != BP_OK)
        return false;

    schemaRevision = rev.SchemaRevision;
    valueRevision = rev.ValueRevision;
    pageRevision = 1;
    if (HasDisplay() && BP_IFACE_HAS(m_Display, BP_DisplayInterface, GetRevision)) {
        bp_uint64_t dispRev = 0;
        if (m_Display->GetRevision(&dispRev) == BP_OK)
            valueRevision += dispRev;
    }
    return true;
}

bool PlayerHostBridge::ResolveChoiceLabel(bp_uint32_t settingIndex, bp_int32_t intValue,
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

bool PlayerHostBridge::ResolveChoiceValue(bp_uint32_t settingIndex, std::string_view label,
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

ModMenuPageCatalog PlayerHostBridge::GetPages() const {
    ModMenuPageCatalog catalog;
    catalog.revision = 1;
    if (!IsAvailable())
        return catalog;

    if (HasDisplay()) {
        ModMenuPageInfo graphics;
        graphics.key = {HostOwnerId, GraphicsPageId, GraphicsPageGeneration};
        graphics.label = "Graphics";
        graphics.description = "Configure render driver, resolution, color depth, and fullscreen mode.";
        graphics.showInDetails = true;
        catalog.pages.push_back(std::move(graphics));
    }

    ModMenuPageInfo actions;
    actions.key = {HostOwnerId, ActionsPageId, ActionsPageGeneration};
    actions.label = "Player Actions";
    actions.description = "Center window, reset Player.ini defaults, or restart Ballance Player.";
    actions.showInDetails = true;
    catalog.pages.push_back(std::move(actions));
    return catalog;
}

std::optional<ModMenuPageInfo> PlayerHostBridge::FindPage(std::string_view id) const {
    const ModMenuPageCatalog catalog = GetPages();
    for (const ModMenuPageInfo &page : catalog.pages) {
        if (page.key.id == id)
            return page;
    }
    return std::nullopt;
}

bool PlayerHostBridge::HasPage(const ModMenuPageKey &key) const {
    if (!IsAvailable() || key.owner != HostOwnerId)
        return false;
    const std::optional<ModMenuPageInfo> page = FindPage(key.id);
    return page && page->key == key;
}

ModMenuDocument PlayerHostBridge::BuildDocument() const {
    ModMenuDocument document;
    if (!IsAvailable())
        return document;

    document.owner = GetOwner();
    document.name = GetDisplayName();

    BP_HostInfo info{};
    info.StructSize = sizeof(info);
    if (m_Host->GetHostInfo(&info) == BP_OK) {
        document.author = SafeText(info.Author);
        document.version = SafeText(info.VersionString);
        document.description = SafeText(info.Description);
    }

    const std::string configPath = GetConfigPath();
    if (!configPath.empty()) {
        if (!document.description.empty())
            document.description += "\n\n";
        document.description += "Config: " + configPath;
    }

    const BP_RestartState restart = QueryRestartState();
    if (restart.RestartRequired != 0) {
        document.diagnostic = "Restart Ballance Player to apply " +
                              std::to_string(restart.PendingSettingCount) +
                              " pending setting change(s).";
    }

    (void) QueryRevisions(document.schemaRevision, document.valueRevision, document.pageRevision);

    bp_uint32_t categoryCount = 0;
    bp_uint32_t settingCount = 0;
    if (!BP_IFACE_HAS(m_Config, BP_ConfigInterface, GetCategoryCount) ||
        !BP_IFACE_HAS(m_Config, BP_ConfigInterface, GetCategoryInfo) ||
        m_Config->GetCategoryCount(&categoryCount) != BP_OK ||
        m_Config->GetSettingCount(&settingCount) != BP_OK) {
        return document;
    }

    const ModMenuPageCatalog pages = GetPages();
    const std::optional<ModMenuPageInfo> graphicsPage = FindPage(GraphicsPageId);
    const std::optional<ModMenuPageInfo> actionsPage = FindPage(ActionsPageId);

    for (bp_uint32_t catIdx = 0; catIdx < categoryCount; ++catIdx) {
        BP_CategoryInfo catInfo{};
        catInfo.StructSize = sizeof(catInfo);
        if (m_Config->GetCategoryInfo(catIdx, &catInfo) != BP_OK)
            continue;

        const std::string catId = SafeText(catInfo.Id);
        // Replace Graphics category with the dedicated coupled Display page when Display is available.
        if (catId == "Graphics" && graphicsPage) {
            document.detailsActions.emplace_back(*graphicsPage);
            continue;
        }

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
            // Forward-compatibility: skip unknown value types cleanly.
            if (schema.Type != BP_VALUE_BOOL && schema.Type != BP_VALUE_INT)
                continue;
            if ((schema.Flags & BP_SETTING_READ_ONLY) != 0)
                continue;

            BP_SettingState state{};
            state.StructSize = sizeof(state);
            if (m_Config->GetSettingState(sIdx, &state) != BP_OK)
                continue;

            ModMenuSettingDocument setting;
            setting.key = {document.owner, catId, SafeText(schema.Key)};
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

        document.detailsActions.emplace_back(std::move(category));
    }

    if (actionsPage)
        document.detailsActions.emplace_back(*actionsPage);

    return document;
}

bool PlayerHostBridge::ApplyEdits(const ModMenuEditBatch &batch,
                                  std::uint64_t &outValueRevision,
                                  std::string &outError) const {
    if (!IsAvailable()) {
        outError = "BallancePlayer host interface is unavailable.";
        return false;
    }

    if (!BP_IFACE_HAS(m_Config, BP_ConfigInterface, FindSetting)) {
        outError = "BallancePlayer config lookup is unavailable.";
        return false;
    }

    std::vector<BP_ConfigEdit> edits;
    edits.reserve(batch.edits.size());

    for (const ModMenuEdit &src : batch.edits) {
        bp_uint32_t settingIdx = 0;
        const bp_int32_t found = m_Config->FindSetting(
            src.key.category.c_str(), src.key.property.c_str(), &settingIdx);
        if (found != BP_OK) {
            outError = StatusErrorText(found);
            return false;
        }

        BP_SettingSchema schema{};
        schema.StructSize = sizeof(schema);
        if (m_Config->GetSettingSchema(settingIdx, &schema) != BP_OK) {
            outError = "Failed to inspect Player setting schema.";
            return false;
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
                outError = StatusErrorText(BP_ERROR_TYPE_MISMATCH);
                return false;
            }
            bp_int32_t newInt = 0;
            bp_int32_t baseInt = 0;
            if (!ResolveChoiceValue(settingIdx, *newStr, newInt) ||
                !ResolveChoiceValue(settingIdx, *baseStr, baseInt)) {
                outError = StatusErrorText(BP_ERROR_OUT_OF_RANGE);
                return false;
            }
            edit.NewValue.Type = BP_VALUE_INT;
            edit.NewValue.Data.IntValue = newInt;
            edit.BaseValue.Type = BP_VALUE_INT;
            edit.BaseValue.Data.IntValue = baseInt;
        } else {
            if (!SettingValueFromVariant(schema, src.value, *this, settingIdx, edit.NewValue) ||
                !SettingValueFromVariant(schema, src.baseline, *this, settingIdx, edit.BaseValue)) {
                outError = StatusErrorText(BP_ERROR_TYPE_MISMATCH);
                return false;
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
        outError = StatusErrorText(status);
        return false;
    }

    std::uint64_t schemaRev = 0;
    std::uint64_t pageRev = 0;
    if (!QueryRevisions(schemaRev, outValueRevision, pageRev))
        outValueRevision = res.NewValueRevision;
    outError.clear();
    return true;
}

void PlayerHostBridge::EnterGraphicsPage() {
    m_DisplayDraft = {};
    RevertGraphicsDraft();
}

void PlayerHostBridge::SynchronizeGraphicsDraft() {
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

    if (!m_DisplayDraft.dirty)
        RevertGraphicsDraft();
}

void PlayerHostBridge::ReloadModesForSelectedDriver(int preferredWidth,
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
    int resMatch = -1;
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
        if (opt.width == preferredWidth && opt.height == preferredHeight) {
            if (resMatch < 0)
                resMatch = pos;
            if (opt.bpp == preferredBpp)
                exactMatch = pos;
        }
        m_DisplayDraft.modes.push_back(std::move(opt));
    }

    if (exactMatch >= 0)
        m_DisplayDraft.selectedModePos = exactMatch;
    else if (resMatch >= 0)
        m_DisplayDraft.selectedModePos = resMatch;
    else
        m_DisplayDraft.selectedModePos = 0;
}

void PlayerHostBridge::RevertGraphicsDraft() {
    m_DisplayDraft.drivers.clear();
    m_DisplayDraft.modes.clear();
    m_DisplayDraft.selectedDriverPos = 0;
    m_DisplayDraft.selectedModePos = 0;
    m_DisplayDraft.fullscreen = false;
    m_DisplayDraft.dirty = false;
    m_DisplayDraft.statusMessage.clear();
    m_DisplayDraft.errorMessage.clear();

    if (!HasDisplay())
        return;

    BP_DisplayState state{};
    state.StructSize = sizeof(state);
    if (m_Display->GetState(&state) != BP_OK)
        return;

    m_DisplayDraft.observedRevision = state.Revision;
    m_DisplayDraft.fullscreen = (state.FullScreen != 0);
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

    ReloadModesForSelectedDriver(state.Width, state.Height, state.Bpp);
}

void PlayerHostBridge::SelectGraphicsDriver(int driverPos) {
    if (driverPos < 0 || driverPos >= static_cast<int>(m_DisplayDraft.drivers.size()))
        return;
    if (driverPos == m_DisplayDraft.selectedDriverPos)
        return;

    int prevW = 640;
    int prevH = 480;
    int prevBpp = 32;
    if (!m_DisplayDraft.modes.empty() &&
        m_DisplayDraft.selectedModePos >= 0 &&
        m_DisplayDraft.selectedModePos < static_cast<int>(m_DisplayDraft.modes.size())) {
        const auto &cur = m_DisplayDraft.modes[static_cast<std::size_t>(m_DisplayDraft.selectedModePos)];
        prevW = cur.width;
        prevH = cur.height;
        prevBpp = cur.bpp;
    }

    m_DisplayDraft.selectedDriverPos = driverPos;
    ReloadModesForSelectedDriver(prevW, prevH, prevBpp);
    m_DisplayDraft.dirty = true;
    m_DisplayDraft.errorMessage.clear();
    m_DisplayDraft.statusMessage.clear();
}

void PlayerHostBridge::SelectGraphicsMode(int modePos) {
    if (modePos < 0 || modePos >= static_cast<int>(m_DisplayDraft.modes.size()))
        return;
    if (modePos == m_DisplayDraft.selectedModePos)
        return;
    m_DisplayDraft.selectedModePos = modePos;
    m_DisplayDraft.dirty = true;
    m_DisplayDraft.errorMessage.clear();
    m_DisplayDraft.statusMessage.clear();
}

void PlayerHostBridge::SetGraphicsFullscreen(bool fullscreen) {
    if (m_DisplayDraft.fullscreen == fullscreen)
        return;
    m_DisplayDraft.fullscreen = fullscreen;
    m_DisplayDraft.dirty = true;
    m_DisplayDraft.errorMessage.clear();
    m_DisplayDraft.statusMessage.clear();
}

bool PlayerHostBridge::ApplyGraphicsDraft() {
    if (!HasDisplay()) {
        m_DisplayDraft.errorMessage = "Display interface unavailable.";
        return false;
    }

    BP_DisplayApplyRequest req{};
    req.StructSize = sizeof(req);
    req.ExpectedRevision = 0;
    req.ApplyFlags = BP_APPLY_DEFAULT;
    req.FieldMask = BP_DISPLAY_FIELD_FULLSCREEN;
    req.FullScreen = m_DisplayDraft.fullscreen ? 1 : 0;

    if (!m_DisplayDraft.drivers.empty() &&
        m_DisplayDraft.selectedDriverPos >= 0 &&
        m_DisplayDraft.selectedDriverPos < static_cast<int>(m_DisplayDraft.drivers.size())) {
        req.FieldMask |= BP_DISPLAY_FIELD_DRIVER;
        req.Driver = m_DisplayDraft.drivers[static_cast<std::size_t>(m_DisplayDraft.selectedDriverPos)].driverIndex;
    }
    if (!m_DisplayDraft.modes.empty() &&
        m_DisplayDraft.selectedModePos >= 0 &&
        m_DisplayDraft.selectedModePos < static_cast<int>(m_DisplayDraft.modes.size())) {
        const auto &m = m_DisplayDraft.modes[static_cast<std::size_t>(m_DisplayDraft.selectedModePos)];
        req.FieldMask |= BP_DISPLAY_FIELD_MODE;
        req.Width = m.width;
        req.Height = m.height;
        req.Bpp = m.bpp;
    }

    BP_DisplayApplyResult res{};
    res.StructSize = sizeof(res);
    const bp_int32_t status = m_Display->ApplyDisplay(&req, &res);
    if (status != BP_OK) {
        m_DisplayDraft.errorMessage = StatusErrorText(status);
        return false;
    }

    m_DisplayDraft.observedRevision = res.NewDisplayRevision;
    m_DisplayDraft.dirty = false;
    m_DisplayDraft.transitionPending = (res.Deferred != 0);
    m_DisplayDraft.restartRequired = (res.RestartRequired != 0) || IsRestartRequired();
    m_DisplayDraft.errorMessage.clear();
    m_DisplayDraft.statusMessage = res.RestartRequired != 0
        ? "Saved to Player.ini. Restart Player for driver/color depth changes to fully take effect."
        : "Display settings saved and applied.";
    return true;
}

bool PlayerHostBridge::CenterWindow(std::string &outMessage) {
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

bool PlayerHostBridge::ResetAllDefaults(std::string &outMessage) {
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

bool PlayerHostBridge::RequestRestart(std::string &outMessage) {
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
