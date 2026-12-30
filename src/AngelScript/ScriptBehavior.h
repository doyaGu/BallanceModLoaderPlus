#pragma once

#include <memory>
#include <cstdint>
#include "ScriptDiagnostic.h"

class ModContext;
class asIScriptEngine;

namespace BML {
class ScriptMod;
namespace ScriptBehaviorSupport { struct Registrations; }

class ScriptBehaviorService {
public:
    ScriptBehaviorService();
    ~ScriptBehaviorService();

    bool Bind(ModContext *context, ScriptMod *owner);
    void Release(ScriptDiagnostic *diagnostic = nullptr);
    [[nodiscard]] uint64_t Handle() const;
    [[nodiscard]] ScriptBehaviorSupport::Registrations *Bindings() const { return m_State.get(); }

private:
    std::unique_ptr<ScriptBehaviorSupport::Registrations> m_State;
};

bool RegisterBehaviorSnapshots(asIScriptEngine *engine);
int RegisterScriptBehavior(asIScriptEngine *engine, const char **errorMessage);
} // namespace BML
