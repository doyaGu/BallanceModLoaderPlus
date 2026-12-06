#include "Behavior/World.h"

#include <stdexcept>

#include "Logging/Logger.h"

namespace BML::Behavior::Internal {

World::World(CKContext *context, IssueObject issue, Installations::ResolveObject resolve,
             Logger *const &logger)
    : m_Issue(std::move(issue)),
      m_Logger(logger),
      m_Prototypes(MakeCKPrototypeSource(context)),
      m_Runtime(context, m_Issue, &m_Prototypes),
      m_Sessions(m_Runtime, &m_Prototypes, MakeCKGraphSource(context, m_Runtime, m_Issue)),
      m_Installations(context, m_Runtime, &m_Prototypes, RequireGraph(m_Sessions),
                      std::move(resolve), m_Issue),
      m_Scripts(MakeCKScriptWorld(context, m_Installations, m_Issue),
                [this](std::string_view name, const ObjectRef &script) { PublishScript(name, script); }),
      m_Physics(context, m_Runtime) {}

GraphSource &World::RequireGraph(Sessions &sessions) {
    auto *graph = sessions.Graph();
    if (!graph)
        throw std::runtime_error("Behavior graph adapter is unavailable.");
    return *graph;
}

void World::PublishScript(std::string_view name, const ObjectRef &script) {
    const Status status = m_Installations.LoadScript(std::string(name), script);
    if (!status && m_Logger)
        m_Logger->Error("Failed to publish a Behavior Script: %s", status.Message.c_str());
}

void World::ScriptLoaded(CKBehavior &script) {
    const char *name = script.GetName();
    PublishScript(name ? name : "", m_Issue(&script));
}

void World::ProcessFrame() {
    m_Prototypes.ProcessFrame();
    m_Physics.ProcessFrame();
    m_Runtime.ProcessFrame();
    m_Sessions.ProcessFrame();
    const Status plans = m_Installations.ProcessFrame();
    if (!plans && m_Logger)
        m_Logger->Error("Failed to reconcile Behavior Plans: %s", plans.Message.c_str());
    m_Scripts.ProcessFrame();
}

void World::ObjectsToBeDeleted(const CK_ID *ids, int count, std::uint32_t domain) {
    m_Physics.ObjectsToBeDeleted(ids, count);
    if (ids && count > 0) {
        for (int index = 0; index < count; ++index)
            m_Scripts.ObjectToBeDeleted(static_cast<std::uint32_t>(ids[index]));
    }
    m_Installations.ObjectsToBeDeleted(ids, count, domain);
    m_Sessions.ObjectsToBeDeleted(ids, count);
    m_Runtime.ObjectsToBeDeleted(ids, count);
}

void World::Reset() {
    m_Physics.Reset();
    const Status plans = m_Installations.LeaveWorld();
    if (!plans && m_Logger)
        m_Logger->Error("Failed to leave the current Behavior Plan world: %s", plans.Message.c_str());
    m_Scripts.ResetWorld();
    m_Installations.ResetWorld();
    m_Sessions.ResetWorld();
}

Status World::RetireOwner(
    const std::string &ownerId, BehaviorRetirement mode) noexcept {
    // Every Behavior owner retires through this one sequence. Graph
    // installations go first because Script bodies are installations too,
    // then the Scripts, then the owner's Sessions with their Runs and Watches.
    // Unless a Behavior call encloses this one, the owner's author Releases
    // run before it returns, and the Mod can be unloaded right after. Mod
    // unloading is refused inside a Mod call.
    ReleaseScope releases;
    Status first;
    const auto retire = [&](const char *step, auto &&action) noexcept {
        if (!first && mode == BehaviorRetirement::Unload)
            return;
        Status status;
        bool thrown = false;
        try {
            status = action();
        } catch (...) {
            thrown = true;
            status = Status(Error::InvalidState, CKERR_INVALIDPARAMETER,
                            CKBR_OK, {});
        }
        if (status)
            return;
        if (mode != BehaviorRetirement::Report && m_Logger) {
            if (thrown)
                m_Logger->Error("Failed to retire Behavior %s for Mod %s.",
                                step, ownerId.c_str());
            else
                m_Logger->Error("Failed to retire Behavior %s for Mod %s: %s",
                                step, ownerId.c_str(), status.Message.c_str());
        }
        if (first)
            first = std::move(status);
    };
    retire("edits", [&] {
        return m_Installations.RetireOwner(ownerId);
    });
    retire("Scripts", [&] { return m_Scripts.RetireOwner(ownerId); });
    retire("sessions", [&] { return m_Sessions.RetireOwner(ownerId); });
    return first;
}

} // namespace BML::Behavior::Internal
