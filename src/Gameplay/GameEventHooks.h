#pragma once

#include <array>
#include <memory>
#include "BML/Behavior.hpp"

class CKBehavior;
class ModContext;
class ILogger;

class GameEventHooks {
public:
    void OnLoad(ModContext &bml, ILogger &logger);
    void OnLoadScript(CKBehavior *script);
    void OnProcess();
    void OnUnload();

private:
    struct Target {
        BML_ObjectRef script{};
        std::shared_ptr<BML::Patch> patch;
        bool pending = false;
    };
    std::array<Target, 4> m_Targets;
    ModContext *m_Receiver = nullptr;
    ILogger *m_Logger = nullptr;
};
