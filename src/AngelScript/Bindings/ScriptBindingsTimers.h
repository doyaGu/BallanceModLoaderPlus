#ifndef BML_ANGELSCRIPT_BINDINGS_TIMERS_H
#define BML_ANGELSCRIPT_BINDINGS_TIMERS_H

#include <memory>

namespace BML {
class ScriptRegistrationContext;
struct ScriptRuntimeScope;
class ScriptTimersView;

ScriptTimersView *AttachScriptTimersView(ScriptRuntimeScope &scope,
                                         const std::shared_ptr<ScriptRuntimeScope> &self);

int RegisterScriptTimersTypes(ScriptRegistrationContext &reg);
int RegisterScriptTimersFuncdefs(ScriptRegistrationContext &reg);
int RegisterScriptTimersMembers(ScriptRegistrationContext &reg);

} // namespace BML

#endif // BML_ANGELSCRIPT_BINDINGS_TIMERS_H
