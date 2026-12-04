#ifndef BML_ANGELSCRIPT_BINDINGS_COMMANDS_H
#define BML_ANGELSCRIPT_BINDINGS_COMMANDS_H

#include <memory>

namespace BML {
class ScriptRegistrationContext;
struct ScriptRuntimeScope;
class ScriptCommandsView;

ScriptCommandsView *AttachScriptCommandsView(ScriptRuntimeScope &scope,
                                             const std::shared_ptr<ScriptRuntimeScope> &self);

int RegisterScriptCommandsTypes(ScriptRegistrationContext &reg);
int RegisterScriptCommandsFuncdefs(ScriptRegistrationContext &reg);
int RegisterScriptCommandsMembers(ScriptRegistrationContext &reg);

} // namespace BML

#endif // BML_ANGELSCRIPT_BINDINGS_COMMANDS_H
