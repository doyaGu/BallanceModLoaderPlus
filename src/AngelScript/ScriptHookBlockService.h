#ifndef BML_SCRIPTHOOKBLOCKSERVICE_H
#define BML_SCRIPTHOOKBLOCKSERVICE_H

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "CKAll.h"
#include "ScriptDiagnostic.h"

class ModContext;
class asIScriptFunction;

namespace BML {

class HookContext;
class ScriptBehaviorService;
class ScriptHookBlockServiceState;
class ScriptMod;
class ScriptModContextView;

class ScriptHookBlockEventView {
public:
    ScriptHookBlockEventView() = default;
    ScriptHookBlockEventView(CKBehavior *block, CKBehavior *ownerScript, HookContext &frame);

    bool IsValid() const { return m_Frame && *m_Frame; }
    void Expire() { *m_Frame = nullptr; }
    int GetBlockId() const;
    std::string GetBlockName() const;
    float GetDeltaTime() const { return m_DeltaTime; }
    int GetInputCount() const;
    int GetOutputCount() const;
    CKBehavior *BorrowBlock() const { return IsValid() ? m_Block : nullptr; }
    CKBehavior *BorrowOwnerScript() const { return IsValid() ? m_OwnerScript : nullptr; }
    bool ActivateOutput(int index) const;
    void ActivateAllOutputs() const;

private:
    CKBehavior *m_Block = nullptr;
    CKBehavior *m_OwnerScript = nullptr;
    float m_DeltaTime = 0.0f;
    std::shared_ptr<HookContext *> m_Frame;
};

class ScriptHookBlockRef {
public:
    ScriptHookBlockRef(std::weak_ptr<ScriptHookBlockServiceState> state,
                       unsigned int id,
                       unsigned int generation);

    void AddRef();
    void Release();

    bool IsValid() const;
    bool IsInstalled() const;
    bool IsEnabled() const;
    bool SetEnabled(bool enabled);
    bool GetAutoActivateOutputs() const;
    bool SetAutoActivateOutputs(bool enabled);
    int GetBlockId() const;
    std::string GetName() const;
    CKBehavior *BorrowBlock() const;
    CKBehavior *BorrowOwnerScript() const;
    bool Uninstall();

private:
    int m_RefCount = 1;
    std::weak_ptr<ScriptHookBlockServiceState> m_State;
    unsigned int m_Id = 0;
    unsigned int m_Generation = 0;
};

class ScriptHookBlockService {
public:
    ScriptHookBlockService();
    ~ScriptHookBlockService();

    // Close patches before the script releases its Behavior owner.
    bool Bind(ModContext *context, ScriptMod *owner, ScriptModContextView *contextView,
              const ScriptBehaviorService *behavior);
    ScriptHookBlockRef *Create(CKBehavior *ownerScript,
                               asIScriptFunction *callback,
                               const std::string &name,
                               int inputCount,
                               int outputCount);
    ScriptHookBlockRef *InsertAfter(CKBehavior *ownerScript,
                                    CKBehavior *source,
                                    asIScriptFunction *callback,
                                    const std::string &name,
                                    int sourceOutput,
                                    int targetInput);
    ScriptHookBlockRef *InsertBefore(CKBehavior *ownerScript,
                                     CKBehavior *target,
                                     asIScriptFunction *callback,
                                     const std::string &name,
                                     int sourceOutput,
                                     int targetInput);
    ScriptHookBlockRef *InsertBetween(CKBehavior *ownerScript,
                                      CKBehavior *source,
                                      CKBehavior *target,
                                      asIScriptFunction *callback,
                                      const std::string &name,
                                      int sourceOutput,
                                      int targetInput);
    void Release(ScriptDiagnostic *diagnostic = nullptr);
    void ProcessFrame();
    std::size_t GetActiveCount() const;

private:
    std::shared_ptr<ScriptHookBlockServiceState> m_State;
    std::vector<std::shared_ptr<ScriptHookBlockServiceState>> m_RetiredStates;
};

} // namespace BML

#endif
