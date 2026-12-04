#ifndef BML_ANGELSCRIPT_BINDINGS_ENGINE_H
#define BML_ANGELSCRIPT_BINDINGS_ENGINE_H

#include <memory>

namespace BML {
class ScriptRegistrationContext;
struct ScriptRuntimeScope;
class ScriptEngineView;
class ScriptPhysicsView;
class ScriptTextView;

ScriptEngineView *AttachScriptEngineView(ScriptRuntimeScope &scope,
                                         const std::shared_ptr<ScriptRuntimeScope> &self);
ScriptPhysicsView *AttachScriptPhysicsView(ScriptRuntimeScope &scope,
                                           const std::shared_ptr<ScriptRuntimeScope> &self);
ScriptTextView *AttachScriptTextView(ScriptRuntimeScope &scope,
                                     const std::shared_ptr<ScriptRuntimeScope> &self);

int RegisterScriptEngineTypes(ScriptRegistrationContext &reg);
int RegisterScriptEngineFuncdefs(ScriptRegistrationContext &reg);
int RegisterScriptEngineMembers(ScriptRegistrationContext &reg);

} // namespace BML

#endif // BML_ANGELSCRIPT_BINDINGS_ENGINE_H
