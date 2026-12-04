#ifndef BML_ANGELSCRIPT_BINDINGS_GAMEPLAY_H
#define BML_ANGELSCRIPT_BINDINGS_GAMEPLAY_H

#include <memory>

namespace BML {
class ScriptRegistrationContext;
struct ScriptRuntimeScope;
class ScriptGameplayView;
class ScriptSceneView;
class ScriptSpeedrunView;
class ScriptTimeView;

ScriptGameplayView *AttachScriptGameplayView(ScriptRuntimeScope &scope,
                                             const std::shared_ptr<ScriptRuntimeScope> &self);
ScriptSceneView *AttachScriptSceneView(ScriptRuntimeScope &scope,
                                       const std::shared_ptr<ScriptRuntimeScope> &self);
ScriptSpeedrunView *AttachScriptSpeedrunView(ScriptRuntimeScope &scope,
                                             const std::shared_ptr<ScriptRuntimeScope> &self);
ScriptTimeView *AttachScriptTimeView(ScriptRuntimeScope &scope,
                                     const std::shared_ptr<ScriptRuntimeScope> &self);

int RegisterScriptGameplayTypes(ScriptRegistrationContext &reg);
int RegisterScriptGameplayMembers(ScriptRegistrationContext &reg);

} // namespace BML

#endif // BML_ANGELSCRIPT_BINDINGS_GAMEPLAY_H
