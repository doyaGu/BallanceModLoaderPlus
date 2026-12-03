#ifndef BML_ANGELSCRIPT_BINDINGS_H
#define BML_ANGELSCRIPT_BINDINGS_H

class ModContext;

bool BML_RegisterAngelScriptBindingsForContext(ModContext *context);
bool BML_TryRegisterAngelScriptBindings(ModContext *context);
[[nodiscard]] bool BML_UnregisterAngelScriptBindings(ModContext *context);

#endif // BML_ANGELSCRIPT_BINDINGS_H
