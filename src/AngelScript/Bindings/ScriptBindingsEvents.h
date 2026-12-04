#ifndef BML_ANGELSCRIPT_BINDINGS_EVENTS_H
#define BML_ANGELSCRIPT_BINDINGS_EVENTS_H

#include <memory>

namespace BML {
class ScriptRegistrationContext;
struct ScriptRuntimeScope;
class ScriptEventsView;

ScriptEventsView *AttachScriptEventsView(ScriptRuntimeScope &scope,
                                         const std::shared_ptr<ScriptRuntimeScope> &self);

int RegisterScriptEventsTypes(ScriptRegistrationContext &reg);
int RegisterScriptEventsFuncdefs(ScriptRegistrationContext &reg);
int RegisterScriptEventsMembers(ScriptRegistrationContext &reg);

} // namespace BML

#endif // BML_ANGELSCRIPT_BINDINGS_EVENTS_H
