#include "Gameplay/GameEventHooks.h"
#include <algorithm>
#include "Behavior/Calls.h"
#include "Behavior/World.h"
#include "Gameplay/ScriptTarget.h"
#include "Loader/ModContext.h"
#include "Logging/Logger.h"

namespace {
using namespace BML;
using Event = void (ModContext::*)();
constexpr std::array names{"Event_handler", "Gameplay_Ingame", "Gameplay_Energy", "Gameplay_Events"};

using Edits = std::vector<Edit>;

auto Notify(ModContext &context, Event event) {
    return [&context, event](HookContext &) { (context.*event)(); };
}

// A Post notification belongs to the last node of the original chain.
// Preserve a graph exit edge and its delay. Only unconnected outputs need a Tap.
int After(const GraphSnapshot &graph, Edit &edit, NodeView node, auto notify) {
    auto tail = graph.FindEndOfChain(node.Out(0));
    if (!tail)
        return tail.Code();
    auto *last = GraphRuntime::Native(*tail);
    if (!last || (last != GraphRuntime::Native(node) && last->GetOutputCount() != 1))
        return BML_ERROR_AMBIGUOUS;
    auto output = tail->Out(0);
    auto edge = graph.NextLink(output);
    if (edge)
        edit.Hook(*edge, notify);
    else if (edge.Code() == BML_ERROR_NOT_FOUND)
        edit.Tap(output, notify);
    else
        return edge.Code();
    return BML_OK;
}

NodeView WaitFor(const GraphSnapshot &graph, ModContext &context, const char *name) {
    if (!context.GetMessageManager())
        return {};
    auto message = context.GetMessageManager()->AddMessageType(const_cast<CKSTRING>(name));
    NodeView match;
    for (auto node : graph.FindAll("Wait Message")) {
        auto *n = GraphRuntime::Native(node);
        auto *pin = n && n->GetInputParameterCount() ? n->GetInputParameter(0) : nullptr;
        auto *source = pin ? pin->GetRealSource() : nullptr;
        CKMessageType value{};
        if (!source || source->GetGUID() != CKPGUID_MESSAGE || source->GetDataSize() != sizeof value ||
            n->GetInputParameterValue(0, &value) != CK_OK || value != message)
            continue;
        if (match.IsValid())
            return {};
        match = node;
    }
    return match;
}

int MenuEvents(const GraphSnapshot &root, Edits &edits, ModContext &context) {
    NodeView dispatch;
    for (auto node : root.FindAll("Switch On Message")) {
        auto *n = GraphRuntime::Native(node);
        if (!n || n->GetInputCount() != 2 || n->GetOutputCount() != 11 ||
            n->GetInputParameterCount() != 11 || n->GetOutputParameterCount())
            continue;
        if (dispatch.IsValid())
            return BML_ERROR_AMBIGUOUS;
        dispatch = node;
    }
    if (!dispatch.IsValid())
        return BML_ERROR_NOT_FOUND;

    auto edit = root.Edit();
    auto branch = [&](unsigned n, unsigned steps = 0) {
        auto node = root.Next(dispatch.Out(n)).ValueOr({});
        for (unsigned j = 0; j < steps; ++j)
            node = root.Next(node).ValueOr({});
        return node;
    };
    auto before = [&](NodeView node, Event event) {
        edit.HookAfter(node, Notify(context, event));
    };
    int status = BML_OK;
    auto after = [&](unsigned n, Event event) {
        if (!status)
            status = After(root, edit, branch(n), Notify(context, event));
    };
    before(branch(0), &ModContext::OnPreStartMenu);
    after(0, &ModContext::OnPostStartMenu);
    before(branch(1), &ModContext::OnExitGame);
    before(branch(2, 2), &ModContext::OnPreLoadLevel);
    after(2, &ModContext::OnPostLoadLevel);
    after(3, &ModContext::OnStartLevel);
    after(4, &ModContext::OnPostResetLevel);
    after(5, &ModContext::OnPauseLevel);
    after(6, &ModContext::OnUnpauseLevel);

    auto collision = root.FindUnique("DeleteCollisionSurfaces");
    if (!collision)
        return collision.Code();
    auto exits = root.Next(*collision).ValueOr({});
    before(branch(7, 4), &ModContext::OnPreExitLevel);
    before(root.Next(exits.Out(0)).ValueOr({}), &ModContext::OnPostExitLevel);
    before(branch(8, 4), &ModContext::OnPreNextLevel);
    before(root.Next(exits.Out(1)).ValueOr({}), &ModContext::OnPostNextLevel);
    after(9, &ModContext::OnDead);
    before(branch(10), &ModContext::OnPreEndLevel);
    if (status)
        return status;
    edits.push_back(edit);

    auto reset = GameScript::Child(root, "reset Level");
    auto first = reset.Next(reset.In(0)).ValueOr({});
    auto pre = reset.Edit();
    pre.HookAfter(reset.Next(first).ValueOr({}), Notify(context, &ModContext::OnPreResetLevel));
    edits.push_back(pre);

    // All activators converge on one sink. Simultaneous signals are consumed
    // once, just like the original shared graph output.
    auto score = GameScript::Child(root, "Highscore");
    auto activators = score.FindAll("Activate Script");
    if (activators.empty())
        return BML_ERROR_NOT_FOUND;
    auto end = score.Edit();
    auto done = end.CreateHook("PostEndLevel", 1, 0, Notify(context, &ModContext::OnPostEndLevel));
    for (auto &child : activators)
        end.Flow(child.Out(0), done.In(0));
    edits.push_back(end);
    return BML_OK;
}

void Navigation(const GraphSnapshot &graph, Edits &edits, ModContext &context,
                const char *on, Event active, const char *off, Event inactive) {
    auto edit = graph.Edit();
    edit.Tap(WaitFor(graph, context, on).Out(0), Notify(context, active));
    edit.Tap(WaitFor(graph, context, off).Out(0), Notify(context, inactive));
    edits.push_back(edit);
}

int Install(const GraphSnapshot &root, Edits &edits, ModContext &context, size_t target) {
    if (target == 0)
        return MenuEvents(root, edits, context);
    if (target == 1) {
        Navigation(GameScript::Child(root, "CamNav On/Off"), edits, context,
                   "CamNav activate", &ModContext::OnCamNavActive,
                   "CamNav deactivate", &ModContext::OnCamNavInactive);
        Navigation(GameScript::Child(root, "BallNav On/Off"), edits, context,
                   "BallNav activate", &ModContext::OnBallNavActive,
                   "BallNav deactivate", &ModContext::OnBallNavInactive);
        return BML_OK;
    }

    int status = BML_OK;
    auto edit = root.Edit();
    auto message = [&](const char *name, const char *next, Event pre, Event post = nullptr) {
        if (status)
            return;
        auto port = WaitFor(root, context, name).Out(0);
        auto edge = root.NextLink(port, next);
        if (!edge) {
            status = edge.Code();
            return;
        }
        edit.Hook(*edge, Notify(context, pre));
        if (post)
            status = After(root, edit, root.Next(port, next).ValueOr({}), Notify(context, post));
    };
    if (target == 2) {
        auto dispatch = root.FindUnique("Switch On Message");
        if (!dispatch)
            return dispatch.Code();
        edit.Hook(root.NextLink(dispatch->Out(3)).ValueOr({}), Notify(context, &ModContext::OnCounterActive));
        edit.Hook(root.NextLink(dispatch->Out(1)).ValueOr({}), Notify(context, &ModContext::OnCounterInactive));
        message("Life_Up", "add Life", &ModContext::OnPreLifeUp, &ModContext::OnPostLifeUp);
        message("Ball Off", "Delayer", &ModContext::OnBallOff);
        message("Sub Life", "sub Life", &ModContext::OnPreSubLife, &ModContext::OnPostSubLife);
        message("Extrapoint", "Show", &ModContext::OnExtraPoint);
    } else {
        message("Checkpoint reached", "set Resetpoint", &ModContext::OnPreCheckpointReached,
                &ModContext::OnPostCheckpointReached);
        message("Game Over", "Send Message", &ModContext::OnGameOver);
        message("Level_Finish", "Send Message", &ModContext::OnLevelFinish);
    }
    edits.push_back(edit);
    return status;
}
} // namespace

void GameEventHooks::OnLoad(ModContext &bml, ILogger &logger) {
    m_Receiver = &bml;
    m_Logger = &logger;
}

void GameEventHooks::OnLoadScript(CKBehavior *script) {
    if (!m_Receiver || !script || !script->GetName())
        return;
    for (size_t i = 0; i < names.size(); ++i) {
        if (std::strcmp(names[i], script->GetName()))
            continue;
        auto &target = m_Targets[i];
        if (!UniqueGameScript(m_Receiver->GetCKContext(), script)) {
            m_Logger->Error("Ambiguous game event script: %s", names[i]);
            target.script = {};
            target.pending = true;
            OnProcess();
            return;
        }
        if (m_Receiver->ObjectRefs().Resolve(target.script) == script && target.patch && target.patch->IsValid())
            return;
        target.script = m_Receiver->ObjectRefs().Issue(script);
        target.pending = true;
        OnProcess();
        return;
    }
}

void GameEventHooks::OnProcess() {
    if (!m_Receiver || !BehaviorRuntime::CanEditNow() ||
        std::none_of(m_Targets.begin(), m_Targets.end(), [](const auto &t) { return t.pending; }))
        return;
    // Event_handler is available before Gameplay.nmo. Install every graph
    // ready at this point atomically, without delaying the initial menu.
    for (auto &target : m_Targets) {
        if (!target.pending || !target.patch)
            continue;
        auto previous = target.patch;
        auto retired = previous->Close();
        if (!retired && GraphRuntime::RestorePending(retired.Code()))
            return;
        for (auto &slot : m_Targets)
            if (slot.patch == previous) {
                slot.patch.reset();
                slot.pending = slot.script.Domain != 0 && bool(retired);
            }
        if (!retired) {
            m_Logger->Error("Cannot retire game event hooks (%d)", retired.Code());
            return;
        }
    }
    auto b = GraphRuntime::System(m_Receiver->GetCKContext());
    Edits edits;
    int code = BML_OK;
    size_t index = 0;
    for (size_t i = 0; i < names.size(); ++i) {
        auto &target = m_Targets[i];
        if (!target.pending || !target.script.Domain)
            continue;
        index = i;
        auto root = b.Inspect(target.script);
        code = root ? Install(*root, edits, *m_Receiver, i) : root.Code();
        if (code)
            break;
    }
    std::shared_ptr<Patch> patch;
    if (!code && !edits.empty()) {
        auto result = b.Commit(edits, "Game events");
        code = result.Code();
        if (result)
            patch = std::make_shared<Patch>(result.Take());
    }
    if (code == BML_ERROR_BUSY)
        return;
    if (code)
        m_Logger->Error("Cannot install game event hooks for %s (%d)", names[index], code);
    for (auto &target : m_Targets)
        if (target.pending) {
            if (target.script.Domain)
                target.patch = patch;
            target.pending = false;
        }
}

void GameEventHooks::OnUnload() {
    m_Targets = {};
    m_Logger = nullptr;
    m_Receiver = nullptr;
}
