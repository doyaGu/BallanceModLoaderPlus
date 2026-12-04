#ifndef BML_SCRIPT_BEHAVIOR_H
#define BML_SCRIPT_BEHAVIOR_H

#include <cstddef>
#include <memory>
#include <string>

#include "CKAll.h"
#include "ScriptDiagnostic.h"

class ModContext;
class asIScriptEngine;

namespace BML {

class ScriptRegistrationContext;
struct ScriptRuntimeScope;
class ScriptBehaviorView;

namespace Behavior {
class Session;
} // namespace Behavior

class ScriptMod;
class ScriptBehaviorBlock;
class ScriptBehaviorLayout;
class ScriptBehaviorGraph;
class ScriptBehaviorEdit;
class ScriptBehaviorPlan;
class ScriptBehaviorScript;
class ScriptBehaviorState;

// Owns the Behavior authoring objects created by one physical Script Mod
// runtime. Script handles only refer back to this state, so Release can close
// every native Behavior before CKAngelScript unloads or replaces the module.
class ScriptBehaviorService {
public:
    ScriptBehaviorService();
    ~ScriptBehaviorService();

    bool Bind(ModContext *context, ScriptMod *owner);
    void Freeze();
    bool Release(ScriptDiagnostic *diagnostic = nullptr, bool *outRetryable = nullptr);
    [[nodiscard]] std::size_t GetActiveCount() const;
    [[nodiscard]] std::shared_ptr<void> AcquireCallbackHolder() const;
    // The Script Mod's Behavior session, or nullptr while the service is not
    // bound or the session could not be opened. Other script services place
    // their Behavior work through it.
    [[nodiscard]] const Behavior::Session *GetSession() const;

    ScriptBehaviorBlock *Use(CKGUID prototype);
    ScriptBehaviorBlock *Find(const std::string &name,
                              const std::string &category,
                              const std::string &provider);
    ScriptBehaviorLayout *Layout(CKGUID prototype);
    ScriptBehaviorEdit *Edit();
    ScriptBehaviorGraph *Inspect(CKBehavior *graph, bool live);
    ScriptBehaviorPlan *Plan(const std::string &name,
                             const std::string &script, bool each,
                             ScriptBehaviorEdit *edit);
    ScriptBehaviorScript *CreateScript(CKBeObject *owner,
                                       const std::string &name,
                                       ScriptBehaviorEdit *body,
                                       int priority);

private:
    std::shared_ptr<ScriptBehaviorState> m_State;
};

ScriptBehaviorView *AttachScriptBehaviorView(ScriptRuntimeScope &scope,
                                             const std::shared_ptr<ScriptRuntimeScope> &self);

// Registers only BML's owner-scoped authoring model. CKAngelScript's raw
// Behavior/BB/Param API remains the low-level engine surface.
int RegisterScriptBehaviorTypes(ScriptRegistrationContext &reg);
int RegisterScriptBehaviorMembers(ScriptRegistrationContext &reg);

} // namespace BML

#endif // BML_SCRIPT_BEHAVIOR_H
