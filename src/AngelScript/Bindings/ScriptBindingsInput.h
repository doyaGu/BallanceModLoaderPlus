#ifndef BML_ANGELSCRIPT_BINDINGS_INPUT_H
#define BML_ANGELSCRIPT_BINDINGS_INPUT_H

#include <memory>

namespace BML {
class ScriptRegistrationContext;
struct ScriptRuntimeScope;
class ScriptInputView;

ScriptInputView *AttachScriptInputView(ScriptRuntimeScope &scope,
                                       const std::shared_ptr<ScriptRuntimeScope> &self);

int RegisterScriptInputTypes(ScriptRegistrationContext &reg);
int RegisterScriptInputMembers(ScriptRegistrationContext &reg);

} // namespace BML

#endif // BML_ANGELSCRIPT_BINDINGS_INPUT_H
