#ifndef BML_ANGELSCRIPT_BINDINGS_CORE_H
#define BML_ANGELSCRIPT_BINDINGS_CORE_H

#include <memory>

#include "VxRect.h"

namespace BML {
class ScriptRegistrationContext;
struct ScriptRuntimeScope;
class ScriptLogView;
class ScriptModsView;
class ScriptResourcesView;

struct ScriptVxRect {
    float Left = 0.0f;
    float Top = 0.0f;
    float Right = 0.0f;
    float Bottom = 0.0f;

    VxRect ToNative() const { return VxRect(Left, Top, Right, Bottom); }
};

ScriptLogView *AttachScriptLogView(ScriptRuntimeScope &scope,
                                   const std::shared_ptr<ScriptRuntimeScope> &self);
ScriptModsView *AttachScriptModsView(ScriptRuntimeScope &scope,
                                     const std::shared_ptr<ScriptRuntimeScope> &self);
ScriptResourcesView *AttachScriptResourcesView(ScriptRuntimeScope &scope,
                                               const std::shared_ptr<ScriptRuntimeScope> &self);

bool CheckScriptApiRegistrationSurface(ScriptRegistrationContext &reg);
int RegisterScriptCoreTypes(ScriptRegistrationContext &reg);
int RegisterScriptCoreMembers(ScriptRegistrationContext &reg);
int RegisterScriptContextAccessors(ScriptRegistrationContext &reg);

} // namespace BML

#endif // BML_ANGELSCRIPT_BINDINGS_CORE_H
