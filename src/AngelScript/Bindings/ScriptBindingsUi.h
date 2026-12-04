#ifndef BML_ANGELSCRIPT_BINDINGS_UI_H
#define BML_ANGELSCRIPT_BINDINGS_UI_H

#include <memory>

namespace BML {
class ScriptRegistrationContext;
struct ScriptRuntimeScope;
class ScriptHudView;
class ScriptMenuView;

ScriptHudView *AttachScriptHudView(ScriptRuntimeScope &scope,
                                   const std::shared_ptr<ScriptRuntimeScope> &self);
ScriptMenuView *AttachScriptMenuView(ScriptRuntimeScope &scope,
                                     const std::shared_ptr<ScriptRuntimeScope> &self);

int RegisterScriptUiTypes(ScriptRegistrationContext &reg);
int RegisterScriptUiFuncdefs(ScriptRegistrationContext &reg);
int RegisterScriptUiMembers(ScriptRegistrationContext &reg);

} // namespace BML

#endif // BML_ANGELSCRIPT_BINDINGS_UI_H
