#ifndef BML_MOD_MENU_MODEL_H
#define BML_MOD_MENU_MODEL_H

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "BML/ModMenu.h"

#include "ModMenu/ModMenuSession.h"

class ModRecord;
class ModContext;

struct ModMenuModSummary {
    ModMenuOwner owner;
    std::string name;
};

class ModMenuModel final {
public:
    explicit ModMenuModel(ModContext &context);

    void OnOpen();
    void OnClose();

    const std::vector<ModMenuModSummary> &GetMods();
    bool SelectMod(const ModMenuOwner &owner);
    bool ClearSelection();
    bool SelectDetailsAction(const ModMenuDetailsActionKey &action);
    ModMenuEditResult EditSetting(const ModMenuSettingKey &key, ModMenuSettingValue value);
    const ModMenuDetailsActionDocument *GetSelectedDetailsAction() const;
    void SynchronizeSelected(bool force = false);
    bool IsCurrentOwner(const ModMenuOwner &owner) const;
    std::uint64_t GetPageRevision(const ModMenuOwner &owner) const;
    ModMenuPageCatalog GetPages(const ModMenuOwner &owner) const;
    std::optional<ModMenuPageInfo> FindPage(const ModMenuOwner &owner,
                                            std::string_view id) const;
    bool HasPage(const ModMenuOwner &owner, const ModMenuPageKey &key) const;
    int EnterPage(const ModMenuOwner &owner, const ModMenuPageKey &key,
                  BML_ModMenuPageEnterReason reason) const noexcept;
    int DrawPage(const ModMenuOwner &owner, const ModMenuPageKey &key,
                 ModMenuPageNavigation &navigation) const noexcept;
    int LeavePage(const ModMenuOwner &owner, const ModMenuPageKey &key,
                  BML_ModMenuPageLeaveReason reason) const noexcept;

    void RequestApply();
    void RequestRevert();
    void ProcessPendingCommand();
    bool ResolveEditsForShutdown();

    const ModMenuSession &GetSession() const;
    const std::string &GetError() const;

private:
    struct SourceStamp {
        ModMenuOwner owner;
        std::uint64_t schemaRevision = 0;
        std::uint64_t valueRevision = 0;
        std::uint64_t pageRevision = 0;

        bool operator==(const SourceStamp &) const = default;
    };

    struct ModListSource {
        ModRecord *mod = nullptr;
        std::uint64_t registration = 0;
        std::uint32_t contentGeneration = 0;

        bool operator==(const ModListSource &) const = default;
    };

    struct ResolvedOwner {
        ModRecord *mod = nullptr;
        Config *config = nullptr;
        ModMenuOwner owner;
    };

    enum class Command {
        None,
        Apply,
        Revert,
    };

    ModMenuOwner MakeLoaderOwner() const;
    ModMenuOwner MakeOwner(ModRecord *mod) const;
    ResolvedOwner ResolveOwner(const std::string &id) const;
    ModMenuDocument BuildLoaderDocument(const ModMenuOwner &owner) const;
    ModMenuDocument BuildDocument(ModRecord *mod, const ModMenuOwner &owner) const;
    void PopulateDocument(::Config *config, const ModMenuOwner &owner,
                          ModMenuDocument &document) const;
    void RefreshMods();
    bool Apply();
    void Revert();

    ModContext &m_Context;
    ModMenuSession m_Session;
    std::vector<ModMenuModSummary> m_Mods;
    std::vector<ModListSource> m_ModSources;
    std::optional<SourceStamp> m_SelectedStamp;
    std::optional<std::uint64_t> m_ObservedModRegistryRevision;
    bool m_ObservedLoaderServices = false;
    Command m_PendingCommand = Command::None;
    std::string m_Error;
};

#endif // BML_MOD_MENU_MODEL_H
