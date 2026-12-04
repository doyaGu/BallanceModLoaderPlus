#ifndef BML_ANGELSCRIPT_BINDINGS_IMC_H
#define BML_ANGELSCRIPT_BINDINGS_IMC_H

namespace BML {
class ScriptRegistrationContext;

int RegisterScriptImcTypes(ScriptRegistrationContext &reg);
int RegisterScriptImcFuncdefs(ScriptRegistrationContext &reg);
int RegisterScriptImcMembers(ScriptRegistrationContext &reg);

} // namespace BML

#endif // BML_ANGELSCRIPT_BINDINGS_IMC_H
