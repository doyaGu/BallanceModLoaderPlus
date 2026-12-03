#include "ModMenu/ModMenuModel.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <new>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "BML/Version.h"
#include "Config/Config.h"
#include "Loader/LoaderServices.h"
#include "Loader/ModContext.h"
#include "Logging/Logger.h"
#include "UI/ImGuiStateRecovery.h"
#include "UI/Overlay.h"

#if BML_ENABLE_ANGELSCRIPT
#include "AngelScript/ScriptMod.h"
#endif

namespace {
    const char *SafeText(const char *text) {
        return text ? text : "";
    }

    std::string DisplayLabel(const char *id) {
        const char *label = SafeText(id);
        return label[0] == '@' ? label + 1 : label;
    }

    std::uint32_t ScriptContentGeneration(ModRecord *mod) {
#if BML_ENABLE_ANGELSCRIPT
        const auto *scriptMod = (mod ? mod->Script : nullptr);
        return scriptMod ? scriptMod->GetModGeneration() : 0;
#else
        (void) mod;
        return 0;
#endif
    }

    std::string ScriptStatus(ModRecord *mod) {
#if BML_ENABLE_ANGELSCRIPT
        const auto *scriptMod = (mod ? mod->Script : nullptr);
        if (!scriptMod)
            return {};
        if (scriptMod->IsFailed())
            return "failed";
        return scriptMod->IsLoaded() ? "loaded" : "registered";
#else
        (void) mod;
        return {};
#endif
    }

    std::string ScriptDiagnostic(ModRecord *mod) {
#if BML_ENABLE_ANGELSCRIPT
        const auto *scriptMod = (mod ? mod->Script : nullptr);
        return scriptMod ? scriptMod->GetLastDiagnostic() : std::string();
#else
        (void) mod;
        return {};
#endif
    }

    const char *ApplyErrorText(Config::ApplyError error) {
        switch (error) {
        case Config::ApplyError::OwnerChanged:
            return "The Mod was replaced before its settings could be applied.";
        case Config::ApplyError::SchemaChanged:
            return "The settings structure changed. Review the current values and try again.";
        case Config::ApplyError::PropertyMissing:
        case Config::ApplyError::TypeChanged:
            return "A setting changed or disappeared. Review the current values and try again.";
        case Config::ApplyError::BaseChanged:
            return "A setting was changed elsewhere. Resolve the highlighted conflict first.";
        case Config::ApplyError::DuplicateTarget:
        case Config::ApplyError::InvalidValue:
            return "The pending settings batch is invalid and was not applied.";
        case Config::ApplyError::None:
        default:
            return "Settings could not be applied.";
        }
    }

}

ModMenuModel::ModMenuModel(ModContext &context) : m_Context(context) {}

void ModMenuModel::OnOpen() {
    m_Session.Revert();
    m_Session.ClearSelection();
    m_SelectedStamp.reset();
    m_PendingCommand = Command::None;
    m_Error.clear();
}

void ModMenuModel::OnClose() {
    OnOpen();
}

const std::vector<ModMenuModSummary> &ModMenuModel::GetMods() {
    RefreshMods();
    return m_Mods;
}

bool ModMenuModel::SelectMod(const ModMenuOwner &owner) {
    if (!m_Session.SelectMod(owner))
        return false;

    m_SelectedStamp.reset();
    m_Error.clear();
    SynchronizeSelected(true);
    return true;
}

bool ModMenuModel::ClearSelection() {
    if (!m_Session.ClearSelection())
        return false;
    m_SelectedStamp.reset();
    return true;
}

bool ModMenuModel::SelectDetailsAction(const ModMenuDetailsActionKey &action) {
    return m_Session.SelectDetailsAction(action);
}

ModMenuEditResult ModMenuModel::EditSetting(const ModMenuSettingKey &key,
                                            ModMenuSettingValue value) {
    const ModMenuEditResult result = m_Session.Edit(key, std::move(value));
    if (result == ModMenuEditResult::Changed)
        m_Error.clear();
    return result;
}

const ModMenuDetailsActionDocument *ModMenuModel::GetSelectedDetailsAction() const {
    return m_Session.GetSelectedDetailsAction();
}

bool ModMenuModel::IsCurrentOwner(const ModMenuOwner &owner) const {
    const ResolvedOwner resolved = ResolveOwner(owner.id);
    return resolved.owner.registration != 0 && resolved.owner == owner;
}

std::uint64_t ModMenuModel::GetPageRevision(const ModMenuOwner &owner) const {
    return IsCurrentOwner(owner) ? m_Context.GetModMenuPages().Revision(owner.id) : 0;
}

ModMenuPageCatalog ModMenuModel::GetPages(const ModMenuOwner &owner) const {
    return IsCurrentOwner(owner) ? m_Context.GetModMenuPages().Snapshot(owner.id)
                                 : ModMenuPageCatalog{};
}

std::optional<ModMenuPageInfo> ModMenuModel::FindPage(
    const ModMenuOwner &owner, std::string_view id) const {
    return IsCurrentOwner(owner) ? m_Context.GetModMenuPages().Lookup(owner.id, id)
                                 : std::nullopt;
}

bool ModMenuModel::HasPage(const ModMenuOwner &owner,
                           const ModMenuPageKey &key) const {
    return key.owner == owner.id && IsCurrentOwner(owner) &&
           m_Context.GetModMenuPages().Contains(key);
}

int ModMenuModel::EnterPage(const ModMenuOwner &owner, const ModMenuPageKey &key,
                            BML_ModMenuPageEnterReason reason) const noexcept {
    try {
        if (!HasPage(owner, key))
            return BML_ERROR_NOT_FOUND;
        Overlay::ScopedSuspendUiDraw suspendUiDraw;
        auto invocation = m_Context.GetModLoader().EnterModCall();
        return m_Context.GetModMenuPages().Enter(key, reason);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

int ModMenuModel::DrawPage(const ModMenuOwner &owner, const ModMenuPageKey &key,
                           ModMenuPageNavigation &navigation) const noexcept {
    try {
        if (!HasPage(owner, key))
            return BML_ERROR_NOT_FOUND;
        if (!Overlay::IsImGuiFrameActive() || Overlay::IsCurrentFrameCorrupted())
            return BML_ERROR_FROZEN;

        auto &loader = m_Context.GetModLoader();
        auto invocation = loader.EnterModCall();
        ModRecord *ownerMod = loader.FindMod(owner.id.c_str());
        const BML_ModContextHandle ownerContext = m_Context.GetModMenuPages().OwnerContext(key);
        const uint64_t ownerGen = ownerMod ? loader.GetModGeneration(ownerMod) : 0;

        Overlay::ImGuiContextScope imguiScope;
        const Overlay::ImGuiStateSnapshot imguiState = Overlay::CaptureImGuiState();
        int status = BML_ERROR_FAIL;
        {
            Overlay::UiDrawCapabilityDesc capDesc;
            capDesc.Owner = ownerMod;
            capDesc.OwnerContext = ownerContext;
            capDesc.OwnerGeneration = ownerGen;
            capDesc.ListenerId = key.generation;
            capDesc.CanNavigatePage = true;

            Overlay::UiDrawCapabilityScope capScope(capDesc);
            if (!capScope.IsActive())
                return BML_ERROR_FROZEN;

            if (ownerMod) {
                status = loader.InvokeAs(ownerMod, [&] {
                    return m_Context.GetModMenuPages().Draw(key, navigation, capScope.Token());
                });
            } else {
                status = m_Context.GetModMenuPages().Draw(key, navigation, capScope.Token());
            }
        }

        const Overlay::ImGuiRecoveryStatus recovery =
            Overlay::RecoverAndVerifyImGuiState(imguiState);
        if (recovery == Overlay::ImGuiRecoveryStatus::Recovered) {
            if (m_Context.GetLogger()) {
                m_Context.GetLogger()->Warn(
                    "Recovered unbalanced ImGui state after mod %s menu page '%s' draw",
                    owner.id.c_str(), key.id.c_str());
            }
        } else if (recovery == Overlay::ImGuiRecoveryStatus::Corrupted) {
            Overlay::MarkCurrentFrameCorrupted(
                owner.id, "unrecoverable ImGui state corruption in Mod Menu page");
            if (m_Context.GetLogger()) {
                m_Context.GetLogger()->Error(
                    "Unrecoverable ImGui frame corruption after mod %s menu page '%s' draw; "
                    "discarding frame",
                    owner.id.c_str(), key.id.c_str());
            }
            return BML_ERROR_FAIL;
        }

        return status;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

int ModMenuModel::LeavePage(const ModMenuOwner &owner, const ModMenuPageKey &key,
                            BML_ModMenuPageLeaveReason reason) const noexcept {
    try {
        if (!HasPage(owner, key))
            return BML_ERROR_NOT_FOUND;
        Overlay::ScopedSuspendUiDraw suspendUiDraw;
        auto invocation = m_Context.GetModLoader().EnterModCall();
        return m_Context.GetModMenuPages().Leave(key, reason);
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

void ModMenuModel::SynchronizeSelected(bool force) {
    const ModMenuOwner *selected = m_Session.GetSelectedMod();
    if (!selected)
        return;

    const ResolvedOwner resolved = ResolveOwner(selected->id);
    if (resolved.owner.id.empty() || resolved.owner.registration == 0) {
        m_SelectedStamp.reset();
        m_Session.Reconcile(std::nullopt);
        return;
    }

    auto buildDoc = [&] {
        return resolved.mod ? BuildDocument(resolved.mod, resolved.owner)
                            : BuildLoaderDocument(resolved.owner);
    };

    if (resolved.owner != *selected) {
        if (m_Session.IsDirty()) {
            m_SelectedStamp.reset();
            m_Session.Reconcile(buildDoc());
            return;
        }

        m_Session.ClearSelection();
        m_Session.SelectMod(resolved.owner);
    }

    SourceStamp stamp;
    stamp.owner = resolved.owner;
    if (resolved.config) {
        stamp.schemaRevision = resolved.config->GetSchemaRevision();
        stamp.valueRevision = resolved.config->GetValueRevision();
    }
    stamp.pageRevision = m_Context.GetModMenuPages().Revision(resolved.owner.id);

    if (!force && m_SelectedStamp && *m_SelectedStamp == stamp)
        return;

    ModMenuDocument document = buildDoc();
    stamp.schemaRevision = document.schemaRevision;
    stamp.valueRevision = document.valueRevision;
    stamp.pageRevision = document.pageRevision;
    if (m_Session.Reconcile(std::move(document)))
        m_SelectedStamp = std::move(stamp);
}

void ModMenuModel::RequestApply() {
    m_PendingCommand = Command::Apply;
}

void ModMenuModel::RequestRevert() {
    m_PendingCommand = Command::Revert;
}

void ModMenuModel::ProcessPendingCommand() {
    const Command command = std::exchange(m_PendingCommand, Command::None);
    if (command == Command::Apply)
        (void) Apply();
    else if (command == Command::Revert)
        Revert();
}

bool ModMenuModel::ResolveEditsForShutdown() {
    const Command command = std::exchange(m_PendingCommand, Command::None);
    if (command == Command::Revert) {
        Revert();
        return true;
    }
    if (command == Command::Apply)
        return Apply();
    return !m_Session.IsDirty() || Apply();
}

const ModMenuSession &ModMenuModel::GetSession() const {
    return m_Session;
}

const std::string &ModMenuModel::GetError() const {
    return m_Error;
}

ModMenuOwner ModMenuModel::MakeLoaderOwner() const {
    if (!m_Context.GetLoaderServices())
        return {};
    return {"BML", 1, 0};
}

ModMenuOwner ModMenuModel::MakeOwner(ModRecord *mod) const {
    if (!mod)
        return {};

    const char *id = mod->GetID();
    const std::uint64_t registration = m_Context.GetModLoader().GetModGeneration(mod);
    if (!id || !*id || registration == 0)
        return {};

    return {id, registration, ScriptContentGeneration(mod)};
}

ModMenuModel::ResolvedOwner ModMenuModel::ResolveOwner(const std::string &id) const {
    if (id == "BML") {
        BML::LoaderServices *services = m_Context.GetLoaderServices();
        if (!services)
            return {};
        return {nullptr, &services->GetConfig(), MakeLoaderOwner()};
    }

    ModRecord *mod = m_Context.GetModLoader().FindMod(id.c_str());
    if (!mod)
        return {};
    return {mod, m_Context.GetConfig(mod), MakeOwner(mod)};
}

ModMenuDocument ModMenuModel::BuildLoaderDocument(const ModMenuOwner &owner) const {
    ModMenuDocument document;
    document.owner = owner;
    document.name = "Ballance Mod Loader";
    document.version = BML_VERSION;
    document.description = "Loader configuration and runtime services.";
    BML::LoaderServices *services = m_Context.GetLoaderServices();
    PopulateDocument(services ? &services->GetConfig() : nullptr, owner, document);
    return document;
}

ModMenuDocument ModMenuModel::BuildDocument(ModRecord *mod, const ModMenuOwner &owner) const {
    ModMenuDocument document;
    document.owner = owner;
    document.name = SafeText(mod->GetName());
    if (document.name.empty())
        document.name = owner.id;
    document.author = SafeText(mod->GetAuthor());
    document.version = SafeText(mod->GetVersion());
    document.description = SafeText(mod->GetDescription());
    document.status = ScriptStatus(mod);
    document.diagnostic = ScriptDiagnostic(mod);
    PopulateDocument(m_Context.GetConfig(mod), owner, document);
    return document;
}

void ModMenuModel::PopulateDocument(Config *config, const ModMenuOwner &owner,
                                    ModMenuDocument &document) const {
    ModMenuPageCatalog pages = m_Context.GetModMenuPages().Snapshot(owner.id);
    document.pageRevision = pages.revision;

    const std::size_t categoryCount = config ? config->GetCategoryCount() : 0;
    document.detailsActions.reserve(categoryCount + pages.pages.size());
    if (config) {
        document.schemaRevision = config->GetSchemaRevision();
        document.valueRevision = config->GetValueRevision();
        for (std::size_t categoryIndex = 0;
             categoryIndex < categoryCount; ++categoryIndex) {
            Category *sourceCategory = config->GetCategory(categoryIndex);
            if (!sourceCategory)
                continue;

            ModMenuCategoryDocument category;
            category.key.id = SafeText(sourceCategory->GetName());
            category.label = DisplayLabel(sourceCategory->GetName());
            category.description = SafeText(sourceCategory->GetComment());
            const std::size_t settingCount = sourceCategory->GetPropertyCount();
            category.settings.reserve(settingCount);
            for (std::size_t settingIndex = 0;
                 settingIndex < settingCount; ++settingIndex) {
                Property *sourceSetting = sourceCategory->GetProperty(settingIndex);
                if (!sourceSetting || sourceSetting->GetType() == PropertyType::NONE)
                    continue;

                ModMenuSettingDocument setting;
                setting.key = {owner, category.key.id, SafeText(sourceSetting->GetName())};
                setting.label = DisplayLabel(sourceSetting->GetName());
                setting.description = SafeText(sourceSetting->GetComment());
                setting.type = sourceSetting->GetType();
                setting.value = sourceSetting->GetValue();
                setting.editor = BML::ConfigMetadata::GetEditor(sourceSetting);
                if (setting.editor == BML_CONFIG_EDITOR_CHOICE &&
                    setting.type == PropertyType::STRING) {
                    const std::size_t choiceCount =
                        BML::ConfigMetadata::ChoiceCount(sourceSetting);
                    setting.choices.reserve(choiceCount + 1);
                    for (std::size_t choiceIndex = 0;
                         choiceIndex < choiceCount; ++choiceIndex) {
                        const char *choice = BML::ConfigMetadata::Choice(
                            sourceSetting, choiceIndex);
                        if (choice)
                            setting.choices.emplace_back(choice);
                    }
                    const std::string &current =
                        std::get<std::string>(setting.value);
                    if (std::find(setting.choices.begin(), setting.choices.end(),
                                  current) == setting.choices.end()) {
                        setting.choices.push_back(current);
                    }
                }
                category.settings.push_back(std::move(setting));
            }

            document.detailsActions.emplace_back(std::move(category));
        }
    }

    for (ModMenuPageInfo &page : pages.pages) {
        if (page.showInDetails)
            document.detailsActions.emplace_back(std::move(page));
    }
}

void ModMenuModel::RefreshMods() {
    const bool hasServices = (m_Context.GetLoaderServices() != nullptr);
    const std::uint64_t registryRevision = m_Context.GetModLoader().GetModRegistryRevision();
    bool changed = !m_ObservedModRegistryRevision ||
                   *m_ObservedModRegistryRevision != registryRevision ||
                   m_ObservedLoaderServices != hasServices;
#if BML_ENABLE_ANGELSCRIPT
    if (!changed) {
        for (const ModListSource &source : m_ModSources) {
            if (ScriptContentGeneration(source.mod) != source.contentGeneration) {
                changed = true;
                break;
            }
        }
    }
#endif
    if (!changed)
        return;

    const int count = m_Context.GetModLoader().GetModCount();
    const std::size_t reserveCount = static_cast<std::size_t>(std::max(count, 0)) + (hasServices ? 1u : 0u);
    std::vector<ModMenuModSummary> mods;
    std::vector<ModListSource> sources;
    mods.reserve(reserveCount);
    sources.reserve(reserveCount);

    if (hasServices) {
        ModMenuModSummary summary;
        summary.owner = MakeLoaderOwner();
        summary.name = "Ballance Mod Loader";
        mods.push_back(std::move(summary));
        sources.push_back({nullptr, 1, 0});
    }

    for (int index = 0; index < count; ++index) {
        ModRecord *mod = m_Context.GetModLoader().GetMod(index);
        const ModMenuOwner owner = MakeOwner(mod);
        if (!mod || owner.id.empty() || owner.registration == 0)
            continue;

        ModMenuModSummary summary;
        summary.owner = owner;
        summary.name = SafeText(mod->GetName());
        if (summary.name.empty())
            summary.name = owner.id;
        mods.push_back(std::move(summary));
        sources.push_back({mod, owner.registration, owner.contentGeneration});
    }

    m_Mods = std::move(mods);
    m_ModSources = std::move(sources);
    m_ObservedModRegistryRevision = registryRevision;
    m_ObservedLoaderServices = hasServices;
}

bool ModMenuModel::Apply() {
    std::optional<ModMenuSession::PreparedEdits> prepared = m_Session.PrepareEdits();
    if (!prepared) {
        m_Error.clear();
        return !m_Session.IsDirty();
    }
    const ModMenuEditBatch &batch = prepared->GetBatch();

    const ResolvedOwner resolved = ResolveOwner(batch.owner.id);
    if (resolved.owner != batch.owner) {
        m_Error = "The Mod changed before its settings could be applied.";
        SynchronizeSelected(true);
        return false;
    }

    if (!resolved.config) {
        m_Error = "The Mod no longer owns a configuration.";
        SynchronizeSelected(true);
        return false;
    }

    std::vector<Config::Edit> edits;
    edits.reserve(batch.edits.size());
    for (const ModMenuEdit &source : batch.edits) {
        Config::Edit edit;
        edit.Category = source.key.category;
        edit.Key = source.key.property;
        edit.ExpectedType = source.type;
        edit.BaseValue = source.baseline;
        edit.NewValue = source.value;
        edits.push_back(std::move(edit));
    }
    const Config::ApplyResult result =
        resolved.config->ApplyEdits(resolved.mod, batch.expectedSchemaRevision, edits);
    if (!result) {
        m_Error = ApplyErrorText(result.Error);
        SynchronizeSelected(true);
        return false;
    }

    const std::uint64_t valueRevision = resolved.config->GetValueRevision();
    m_Session.AcceptEdits(std::move(*prepared), valueRevision);

    if (m_SelectedStamp)
        m_SelectedStamp->valueRevision = valueRevision;
    m_Error.clear();
    return true;
}

void ModMenuModel::Revert() {
    m_Session.Revert();
    m_Error.clear();
    SynchronizeSelected(true);
}
