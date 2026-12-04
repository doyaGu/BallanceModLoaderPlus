#ifndef BML_ANGELSCRIPT_BINDINGS_CONFIG_H
#define BML_ANGELSCRIPT_BINDINGS_CONFIG_H

#include <memory>

namespace BML {
class ScriptRegistrationContext;
struct ScriptRuntimeScope;
class ScriptConfigView;

ScriptConfigView *AttachScriptConfigView(ScriptRuntimeScope &scope,
                                         const std::shared_ptr<ScriptRuntimeScope> &self);

int RegisterScriptConfigTypes(ScriptRegistrationContext &reg);
int RegisterScriptConfigMembers(ScriptRegistrationContext &reg);

} // namespace BML

#endif // BML_ANGELSCRIPT_BINDINGS_CONFIG_H
