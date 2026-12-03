#ifndef BML_API_EVENTAPI_H
#define BML_API_EVENTAPI_H

#include <CKAll.h>

#include <string>
#include <utility>
#include <vector>

#include "Api/EventRegistry.h"
#include "BML/Events.h"

class ModContext;
class ModRecord;
class Property;

namespace BML {
struct CommandRecord;
}

namespace BML::Api {

const BML_EventInterface &EventInterface();

class EventApi final {
public:
    explicit EventApi(ModContext &context);
    ~EventApi() = default;

    EventApi(const EventApi &) = delete;
    EventApi &operator=(const EventApi &) = delete;

    EventRegistry &Registry() noexcept { return m_Registry; }
    const EventRegistry &Registry() const noexcept { return m_Registry; }

    [[nodiscard]] int SubscribeScript(EventFamily family,
                                      ModRecord *owner,
                                      BML_ModContextHandle ownerContext,
                                      uint32_t filterCode,
                                      EventRegistry::ScriptAdapterFn adapter,
                                      void *userData,
                                      BML_EventReleaseCallback release,
                                      BML_EventHandle &outHandle) noexcept;
    [[nodiscard]] int Unsubscribe(BML_ModContextHandle ownerContext,
                                  BML_EventHandle handle) noexcept;

    bool CleanupOwner(const std::string &ownerId) noexcept;
    bool CleanupOwner(ModRecord *owner) noexcept;
    bool CleanupContext(BML_ModContextHandle ownerContext) noexcept;

    void DispatchGame(BML_GameEvent event, const char *logMessage = nullptr);
    void DispatchCheat(bool enabled);
    void DispatchLoadObject(const char *filename, CKBOOL isMap, const char *masterName,
                            CK_CLASSID filterClass, CKBOOL addToScene, CKBOOL reuseMeshes,
                            CKBOOL reuseMaterials, CKBOOL dynamic, XObjectArray *objects,
                            CKObject *master);
    void DispatchLoadScript(const char *filename, CKBehavior *script);
    void DispatchCommand(BML_CommandEventPhase phase, BML::CommandRecord *command,
                         const std::vector<std::string> &args);
    void DispatchConfig(ModRecord *owner, const char *category, const char *key,
                        Property *property);
    void DispatchPhysicalize(CK3dEntity *target, CKBOOL fixed, float friction, float elasticity,
                             float mass, const char *group, CKBOOL frozen, CKBOOL collision,
                             CKBOOL center, float linear, float rot, const char *surface,
                             VxVector massCenter, int convexCount, CKMesh **convex, int sphereCount,
                             VxVector *centers, float *radii, int concaveCount, CKMesh **concave);
    void DispatchUnphysicalize(CK3dEntity *object);
    void DispatchUiDraw(BML_Vec2 viewportPos, BML_Vec2 viewportSize,
                        bool wantCaptureMouse, bool wantCaptureKeyboard);

private:
    void DispatchToOwners(EventFamily family,
                          const std::vector<ModRecord *> &owners,
                          const void *payload);
    void DispatchBroadcast(EventFamily family, const void *payload);

    ModContext &m_Context;
    EventRegistry m_Registry;
    std::vector<std::pair<ModRecord *, std::pair<std::string, std::string>>> m_ActiveConfigEvents;
};

} // namespace BML::Api

#endif // BML_API_EVENTAPI_H
