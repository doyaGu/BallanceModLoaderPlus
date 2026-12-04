#include "AngelScriptBindings.h"

bool BML_RegisterAngelScriptBindingsForContext(ModContext *) {
    return false;
}

bool BML_TryRegisterAngelScriptBindings(ModContext *) {
    return false;
}

bool BML_UnregisterAngelScriptBindings(ModContext *) {
    return true;
}
