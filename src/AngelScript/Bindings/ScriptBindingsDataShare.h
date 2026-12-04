#ifndef BML_ANGELSCRIPT_BINDINGS_DATASHARE_H
#define BML_ANGELSCRIPT_BINDINGS_DATASHARE_H

#include <memory>
#include <string>

namespace BML {
class ScriptRegistrationContext;
struct ScriptRuntimeScope;
class ScriptDataShareView;

ScriptDataShareView *CreateScriptDataShareView(const std::shared_ptr<ScriptRuntimeScope> &scope,
                                               std::string scopeName);

int RegisterScriptDataShareTypes(ScriptRegistrationContext &reg);
int RegisterScriptDataShareFuncdefs(ScriptRegistrationContext &reg);
int RegisterScriptDataShareMembers(ScriptRegistrationContext &reg);

} // namespace BML

#endif // BML_ANGELSCRIPT_BINDINGS_DATASHARE_H
