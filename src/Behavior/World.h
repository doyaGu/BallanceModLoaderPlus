#ifndef BML_BEHAVIOR_WORLD_H
#define BML_BEHAVIOR_WORLD_H

#include "Behavior/Blocks/PhysicsForce.h"
#include "Behavior/Install/Installations.h"
#include "Behavior/PrototypeCatalog.h"
#include "Behavior/Runtime.h"
#include "Behavior/Script.h"
#include "Behavior/Sessions.h"

class Logger;
namespace BML::Behavior::Internal {

enum class BehaviorRetirement {
    Report,
    Unload,
};

// Coordinates native Behavior state before the host invalidates public object references.
class World final {
public:
    using IssueObject = std::function<ObjectRef(const void *)>;
    World(CKContext *context, IssueObject issue, Installations::ResolveObject resolve,
          Logger *const &logger);

    Sessions &AuthoringSessions() noexcept { return m_Sessions; }
    Scripts &AuthoredScripts() noexcept { return m_Scripts; }
    Installations &GraphInstallations() noexcept { return m_Installations; }
    PrototypeCatalog &Prototypes() noexcept { return m_Prototypes; }
    PhysicsForce::Sessions &Physics() noexcept { return m_Physics; }

    void ObjectsToBeDeleted(const CK_ID *ids, int count, std::uint32_t domain);
    void ScriptLoaded(CKBehavior &script);
    void ProcessFrame();
    void Reset();
    Status RetireOwner(const std::string &ownerId, BehaviorRetirement mode) noexcept;

private:
    void PublishScript(std::string_view name, const ObjectRef &script);
    static GraphSource &RequireGraph(Sessions &sessions);

    IssueObject m_Issue;
    Logger *const &m_Logger;
    PrototypeCatalog m_Prototypes;
    Runtime m_Runtime;
    Sessions m_Sessions;
    Installations m_Installations;
    Scripts m_Scripts;
    PhysicsForce::Sessions m_Physics;
};

} // namespace BML::Behavior::Internal

#endif // BML_BEHAVIOR_WORLD_H
