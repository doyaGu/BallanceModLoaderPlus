#include "ModMenu/ModsMenuEntry.h"

#include "BML/Guids/Interface.h"
#include "BML/Guids/TT_Toolbox_RT.h"
#include "Behavior/Calls.h"
#include "Behavior/World.h"
#include "Gameplay/ScriptTarget.h"
#include "Loader/ModContext.h"
#include "Logging/Logger.h"

using namespace BML;

namespace {

template <class T>
T *Live(CKContext *context, CK_ID id) {
    return context && id ? T::Cast(context->GetObject(id)) : nullptr;
}

CKObject *RowItem(CKDataArray &table, int row) {
    if (!table.GetColumnCount())
        return nullptr;
    if (table.GetColumnType(0) == CKARRAYTYPE_OBJECT)
        return table.GetElementObject(row, 0);
    // The stock table stores a parameter pointer whose value is the entity ID.
    if (table.GetColumnType(0) != CKARRAYTYPE_PARAMETER)
        return nullptr;
    auto *cell = table.GetElement(row, 0);
    auto *parameter = cell ? reinterpret_cast<CKParameter *>(*cell) : nullptr;
    return parameter && parameter->GetDataSize() == sizeof(CK_ID)
        ? parameter->GetValueObject(FALSE) : nullptr;
}

void OpenModsMenu() {
    if (ModContext *context = BML_GetModContext())
        context->OpenModsMenu();
}

NodeView FindNeighbor(const GraphSnapshot &graph, std::string_view name,
                      std::string_view adjacent, bool previous) {
    NodeView match;
    for (auto node : graph.FindAll(name)) {
        if (!(previous ? graph.Previous(node, adjacent) : graph.Next(node, adjacent)))
            continue;
        if (match.IsValid())
            return {};
        match = node;
    }
    return match;
}
} // namespace

void ModsMenuEntry::Load(CKBehavior *script, ModContext &bml, ILogger &logger) {
    if (!script)
        return;
    if (!UniqueGameScript(bml.GetCKContext(), script)) {
        logger.Error("Ambiguous Menu_Options script");
        m_PendingLoad = {};
        Retire(true);
        return;
    }
    if (m_Patch.IsValid() && !m_Retiring && bml.ObjectRefs().Resolve(m_Script) == script)
        return;
    m_PendingLoad = {bml.ObjectRefs().Issue(script), &bml, &logger};
    Retire(true);
}

void ModsMenuEntry::BeginLoad(CKBehavior *script, ModContext &bml, ILogger &logger) {
    m_Context = bml.GetCKContext();
    m_BML = &bml;
    m_Logger = &logger;
    m_Script = bml.ObjectRefs().Issue(script);
    auto b = GraphRuntime::System(m_Context);
    auto outer = b.Inspect(m_Script).ValueOr({});
    auto menuNode = outer.FindUnique("Options Menu").ValueOr({});
    auto menu = menuNode.Inspect().ValueOr({});
    auto textReference = menu.FindFirst("2D Text").ValueOr({});
    auto nop = menu.FindFirst("Nop").ValueOr({});
    auto keyboard = GameScript::Child(menu, "Keyboard");
    auto upSwitch = FindNeighbor(menu, "Switch On Parameter", "Set 2D Material", true);
    auto downSwitch = FindNeighbor(menu, "Switch On Parameter", "Send Message", true);
    auto upSelector = FindNeighbor(menu, "Parameter Selector", "Keyboard", false);
    auto downSelector = FindNeighbor(menu, "Parameter Selector", "Send Message", false);
    auto *style = GraphRuntime::Native(textReference);
    if (!upSwitch.IsValid() || !downSwitch.IsValid() || !upSelector.IsValid() ||
        !downSelector.IsValid() || !style || !nop.IsValid() || !keyboard.IsValid()) {
        logger.Error("Cannot identify the Options menu selection loop and presentation");
        return;
    }

    const int upSwitchOutputs = GraphRuntime::Native(upSwitch)->GetOutputCount();
    const int downSwitchOutputs = GraphRuntime::Native(downSwitch)->GetOutputCount();
    const int upSelectorInputs = GraphRuntime::Native(upSelector)->GetInputCount();
    const int downSelectorInputs = GraphRuntime::Native(downSelector)->GetInputCount();
    const int menuOutputs = GraphRuntime::Native(menuNode)->GetOutputCount();
    if (upSelectorInputs < 1 ||
        upSelectorInputs != downSelectorInputs ||
        menuOutputs != upSelectorInputs ||
        downSwitchOutputs != upSelectorInputs + 1 ||
        upSwitchOutputs != downSwitchOutputs + 1) {
        logger.Error("Cannot edit the Options menu because its selection interfaces are inconsistent");
        return;
    }

    m_ModsRow = upSelectorInputs - 1;
    m_BackRow = upSelectorInputs;
    const int previousBackBranch = downSwitchOutputs - 1;
    const int backBranch = upSwitchOutputs - 1;
    const int previousBackOutput = menuOutputs - 1;
    const std::string switchOutputName = "Out " +
        std::to_string(backBranch);
    const std::string switchPinName = "Pin " +
        std::to_string(backBranch);
    const std::string selectorInputName = "In " +
        std::to_string(m_BackRow);
    const std::string selectorPinName = "pIn " +
        std::to_string(m_BackRow);
    const std::string backOutputName = "Button " +
        std::to_string(menuOutputs + 1) + " Pressed";

    auto nativeBack = outer.Next(menuNode.Out(previousBackOutput)).ValueOr({});
    auto exit = outer.Next(nativeBack.Out(0)).ValueOr({});
    if (nativeBack.Name() != "back" || exit.Name() != "Exit") {
        logger.Error("Cannot identify the Options menu Back route");
        return;
    }
    int32_t flags = 0;
    bool haveStyle = false;
    for (int i = 0; i < style->GetLocalParameterCount(); ++i) {
        if (!style->IsLocalParameterSetting(i))
            continue;
        auto *setting = style->GetLocalParameter(i);
        haveStyle = setting && setting->GetGUID() == CKPGUID_TEXTPROPERTIES &&
                    setting->GetDataSize() == sizeof flags &&
                    style->GetLocalParameterValue(i, &flags) == CK_OK;
        break;
    }
    if (!haveStyle) {
        logger.Error("Cannot read the Options menu text style");
        return;
    }

    NodeView escape;
    for (auto secure : keyboard.FindAll("Secure Key")) {
        auto *node = GraphRuntime::Native(secure);
        auto *input = node && node->GetInputParameterCount() ? node->GetInputParameter(0) : nullptr;
        auto *key = input ? input->GetRealSource() : nullptr;
        int32_t code{};
        if (key && key->GetGUID() == CKPGUID_KEY && key->GetDataSize() == sizeof code &&
            node->GetInputParameterValue(0, &code) == CK_OK && code == CKKEY_ESCAPE) {
            if (escape.IsValid()) {
                logger.Error("Ambiguous Options menu Escape route");
                return;
            }
            escape = secure;
        }
    }
    auto index = keyboard.Next(escape).ValueOr({});
    if (!index.Pin(0).RealSource().IsValid()) {
        logger.Error("Cannot find the Options menu Escape route");
        return;
    }

    CK2dEntity *items[6] = {nullptr};
    items[0] = bml.Get2dEntityByName("M_Options_Title");
    char name[] = "M_Options_But_X";
    for (int i = 1; i < 4; ++i) {
        name[14] = static_cast<char>('0' + i);
        items[i] = bml.Get2dEntityByName(name);
    }
    items[5] = bml.Get2dEntityByName("M_Options_But_Back");
    CKDataArray *showHide = bml.GetArrayByName("Menu_Options_ShowHide");
    if (!items[0] || !items[1] || !items[2] || !items[3] || !items[5] ||
        !showHide) {
        logger.Error("Cannot edit the Options menu because its presentation is incomplete");
        Clear(false);
        return;
    }

    items[4] = CK2dEntity::Cast(m_Context->CopyObject(items[1]));
    if (!items[4]) {
        logger.Error("Cannot create the Mods button entity");
        Clear(false);
        return;
    }
    items[4]->SetName("M_Options_But_4");
    for (int i = 0; i < 6; ++i) {
        m_Items[static_cast<std::size_t>(i)] = items[i]->GetID();
        Vx2DVector position;
        items[i]->GetPosition(position, TRUE);
        m_OriginalY[static_cast<std::size_t>(i)] = position.y;
    }
    m_ShowHide = showHide->GetID();

    auto button = bml.ObjectRefs().Issue(items[4]);
    auto route = menu.NextLink(upSwitch.Out(previousBackBranch)).ValueOr({});
    auto up = menu.PreviousLink(upSelector.In(m_ModsRow)).ValueOr({});
    auto down = menu.PreviousLink(downSelector.In(m_ModsRow)).ValueOr({});

    auto edit = menu.Edit();
    auto backRow = edit.AddLocal("Back Row", m_BackRow);
    edit.AppendOut(downSwitch, switchOutputName);
    auto refreshed = edit.Refresh(downSwitch);
    edit.BindTo(backRow, refreshed.Pin(switchPinName));
    auto appendRow = [&](const NodeView &selector) {
        edit.AppendIn(selector, selectorInputName);
        auto row = edit.Refresh(selector);
        edit.BindTo(backRow, row.Pin(selectorPinName));
        return row;
    };
    auto upRow = appendRow(upSelector);
    auto downRow = appendRow(downSelector);
    auto label = edit.Add(Block(GameScript::Type(VT_INTERFACE_2DTEXT)).Target(button)
                              .Setting(0, Value::As(BML_BehaviorTextFlagsType(), flags)));
    auto buttonNode = edit.Add(Block(GameScript::Type(TT_TOOLBOX_RT_TTPUSHBUTTON2)).Target(button));
    edit.ShareTo(textReference.Pin(0), label.Pin(0));
    edit.Set(label.Pin(1), std::string("Mods"));
    for (int i = 2; i < 6; ++i)
        edit.ShareTo(textReference.Pin(i), label.Pin(i));

    // Extend the existing same-frame interaction loop.
    constexpr auto loop = FlowMode::AllowCycle;
    edit.Reconnect(route, upSwitch.Out(backBranch), route.To(), loop);
    edit.Flow(upSwitch.Out(previousBackBranch), label.In(0), 0, loop);
    edit.Flow(label.Out(0), nop.In(0), 0, loop);
    edit.Flow(label.Out(0), buttonNode.In(0), 0, loop);
    edit.Reconnect(up, up.From(), upRow.In(m_BackRow), loop);
    edit.Reconnect(down, down.From(), downRow.In(m_BackRow), loop);
    edit.Flow(buttonNode.Out(1), upRow.In(m_ModsRow), 0, loop);
    edit.Flow(buttonNode.Out(2), downRow.In(m_ModsRow), 0, loop);
    edit.Flow(refreshed.Out(downSwitchOutputs), edit.AddOutput(backOutputName));

    auto openEdit = outer.Edit();
    auto open = openEdit.Flow(menuNode.Out(previousBackOutput), exit.In(0));
    openEdit.Hook(open, [](HookContext &) { OpenModsMenu(); });

    // The new graph output only exists on the parent after the child edit.
    // Redirect the old Back edge and Escape value under the same undo record.
    int rc = GraphRuntime::Extend(edit, [menuNode, nativeBack, index, previousBackOutput,
                                         menuOutputs, row = m_BackRow](uint64_t key) -> int {
        auto *api = GraphRuntime::Api();
        auto *options = GraphRuntime::Native(menuNode);
        auto *back = GraphRuntime::Native(nativeBack);
        auto *parent = options ? options->GetParent() : nullptr;
        auto *source = GraphRuntime::Native(index);
        auto *pin = source && source->GetInputParameterCount() ? source->GetInputParameter(0) : nullptr;
        auto *selection = pin ? pin->GetRealSource() : nullptr;
        if (!selection || !parent || !back || options->GetOutputCount() != menuOutputs + 1)
            return BML_ERROR_NOT_FOUND;
        CKBehaviorLink *match = nullptr;
        for (int i = 0; i < parent->GetSubBehaviorLinkCount(); ++i) {
            auto *link = parent->GetSubBehaviorLink(i);
            GraphDetail::Edge edge{};
            if (api->Endpoints(link, &edge) && edge.from == options->GetOutput(previousBackOutput) &&
                edge.to == back->GetInput(0)) {
                if (match)
                    return BML_ERROR_AMBIGUOUS;
                match = link;
            }
        }
        if (!match)
            return BML_ERROR_NOT_FOUND;
        if (int error = api->Redirect(key, match, options->GetOutput(menuOutputs), back->GetInput(0),
                                      Flow::Normal))
            return error;
        return api->Assign(key, selection, {CKPGUID_INT, &row, sizeof row});
    });
    auto applied = rc ? Result<Patch>::Failure(rc) : b.Commit({openEdit, edit}, "Mods menu");
    if (!applied) {
        if (applied.Code() == BML_ERROR_BUSY)
            m_PendingLoad = {m_Script, &bml, &logger};
        else
            logger.Error("Cannot apply the Mods button patch (%d)", applied.Code());
        Clear(true);
        return;
    }
    m_Patch = applied.Take();
    Publish();
}

void ModsMenuEntry::OnProcess() {
    if (m_Retiring || m_PendingLoad.Bml)
        Retire(true);
}

void ModsMenuEntry::Publish() {
    std::array<CK2dEntity *, 6> items{};
    for (std::size_t i = 0; i < items.size(); ++i) {
        items[i] = Live<CK2dEntity>(m_Context, m_Items[i]);
        if (!items[i]) {
            Fail("An Options menu entity disappeared before the Patch became active.");
            return;
        }
    }
    CKDataArray *showHide = Live<CKDataArray>(m_Context, m_ShowHide);
    if (!showHide || m_ModsRow < 0 || m_BackRow <= 0 ||
        !showHide->InsertRow(m_ModsRow)) {
        Fail("Menu_Options_ShowHide cannot publish the Mods entry.");
        return;
    }

    CKBOOL visible = TRUE;
    if (!showHide->SetElementObject(m_ModsRow, 0, items[4]) ||
        RowItem(*showHide, m_ModsRow) != items[4] ||
        !showHide->SetElementValue(m_ModsRow, 1, &visible, sizeof(visible))) {
        showHide->RemoveRow(m_ModsRow);
        Fail("Menu_Options_ShowHide rejected the Mods entry.");
        return;
    }

    Vx2DVector first;
    Vx2DVector back;
    items[1]->GetPosition(first, TRUE);
    items[5]->GetPosition(back, TRUE);
    const float rowStep = (back.y - first.y) /
        static_cast<float>(m_BackRow);
    for (int i = 1; i <= 5; ++i) {
        Vx2DVector position;
        items[i]->GetPosition(position, TRUE);
        position.y = first.y + rowStep * static_cast<float>(i - 1);
        items[i]->SetPosition(position, TRUE);
    }
    m_BML->SetIC(showHide, false);
    m_Published = true;
    m_Logger->Info("Mods Button inserted");
}

void ModsMenuEntry::Restore() {
    if (!m_Published)
        return;

    CK2dEntity *button = Live<CK2dEntity>(m_Context, m_Items[4]);
    for (int i : {1, 2, 3, 5}) {
        if (CK2dEntity *item = Live<CK2dEntity>(m_Context, m_Items[i])) {
            Vx2DVector position;
            item->GetPosition(position, TRUE);
            position.y = m_OriginalY[static_cast<std::size_t>(i)];
            item->SetPosition(position, TRUE);
        }
    }
    if (auto *showHide = Live<CKDataArray>(m_Context, m_ShowHide); button && showHide) {
        for (int row = 0; row < showHide->GetRowCount(); ++row) {
            if (RowItem(*showHide, row) != button)
                continue;
            showHide->RemoveRow(row);
            m_BML->SetIC(showHide, false);
            break;
        }
    }
    m_Published = false;
}

void ModsMenuEntry::Fail(const char *message) {
    if (m_Logger)
        m_Logger->Error("The Mods menu entry was not installed: %s", message);
    Retire(true);
}

void ModsMenuEntry::Unload() {
    m_PendingLoad = {};
    Retire(false);
}

void ModsMenuEntry::Retire(bool deferCleanup) {
    if (deferCleanup && !BehaviorRuntime::CanEditNow()) {
        HideButton();
        m_Retiring = true;
        return;
    }
    Restore();
    auto closed = m_Patch.Close();
    if (closed) {
        ResumePendingLoad();
        return;
    }
    HideButton();
    if (!deferCleanup) {
        Clear(false);
        return;
    }
    m_Retiring = GraphRuntime::RestorePending(closed.Code());
    if (!m_Retiring) {
        if (m_Logger)
            m_Logger->Error("Cannot restore the Mods menu entry (%d)", closed.Code());
        m_PendingLoad = {};
    }
}

void ModsMenuEntry::ResumePendingLoad() {
    const auto pending = m_PendingLoad;
    m_PendingLoad = {};
    Clear(true);
    if (!pending.Bml || !pending.Log)
        return;
    auto *script = CKBehavior::Cast(pending.Bml->ObjectRefs().Resolve(pending.Script));
    if (script)
        BeginLoad(script, *pending.Bml, *pending.Log);
}

void ModsMenuEntry::HideButton() {
    if (CK2dEntity *button = Live<CK2dEntity>(m_Context, m_Items[4]))
        button->Show(CKHIDE);
}

void ModsMenuEntry::Clear(bool destroyButton) {
    if (destroyButton) {
        if (CK2dEntity *button = Live<CK2dEntity>(m_Context, m_Items[4]))
            m_Context->DestroyObject(button);
    } else {
        HideButton();
    }
    m_Patch = {};
    m_Items = {};
    m_OriginalY = {};
    m_ShowHide = 0;
    m_ModsRow = -1;
    m_BackRow = -1;
    m_Published = false;
    m_Retiring = false;
    m_Script = {};
    m_Context = nullptr;
    m_BML = nullptr;
    m_Logger = nullptr;
}
