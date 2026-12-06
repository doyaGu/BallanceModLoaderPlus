#ifndef BML_MODMANAGER_H
#define BML_MODMANAGER_H

#include <cstdint>
#include "CKBaseManager.h"
#include "CKContext.h"

#ifndef MOD_MANAGER_GUID
#define MOD_MANAGER_GUID CKGUID(0x32a40332, 0x3bf12a51)
#endif

class ModContext;

class ModManager : public CKBaseManager {
public:
    explicit ModManager(CKContext *context);
    ~ModManager() override;

    CKERROR OnCKInit() override;
    CKERROR OnCKEnd() override;

    CKERROR OnCKPlay() override;
    CKERROR OnCKReset() override;
    CKERROR PreClearAll() override;
    CKERROR SequenceToBeDeleted(CK_ID *objids, int count) override;

    CKERROR PreProcess() override;
    CKERROR PostProcess() override;

    CKERROR OnPostRender(CKRenderContext *dev) override;
    CKERROR OnPostSpriteRender(CKRenderContext *dev) override;

    CKDWORD GetValidFunctionsMask() override {
        return CKMANAGER_FUNC_OnCKInit |
               CKMANAGER_FUNC_OnCKEnd |
               CKMANAGER_FUNC_OnCKPlay |
               CKMANAGER_FUNC_OnCKReset |
               CKMANAGER_FUNC_PreClearAll |
               CKMANAGER_FUNC_OnSequenceToBeDeleted |
               CKMANAGER_FUNC_PreProcess |
               CKMANAGER_FUNC_PostProcess |
               CKMANAGER_FUNC_OnPostRender |
               CKMANAGER_FUNC_OnPostSpriteRender;
    }

    int GetFunctionPriority(CKMANAGER_FUNCTIONS Function) override {
        if (Function == CKMANAGER_FUNC_PreProcess)
            return -10000; // Low Priority
        else if (Function == CKMANAGER_FUNC_PostProcess)
            // The engine's built-in managers, including physics, use priority 0.
            return DEFAULT_MANAGERFUNC_PRIORITY - 1;
        else
            return 0;
    }

    static ModManager *GetManager(CKContext *context) {
        return (ModManager *)context->GetManagerByGuid(MOD_MANAGER_GUID);
    }

protected:
    bool StartRuntime();
    bool StartAttachedRuntime(CKRenderContext *renderContext);
    bool StopRuntime();
    void SynchronizeUiFonts();

    ModContext *m_ModContext;
    CKRenderContext *m_RenderContext = nullptr;
    std::uint64_t m_ReportedUiFontGeneration = 0;
    bool m_TickStartedInPreProcess = false;

private:
    enum class RuntimeState { Stopped, Starting, Running, CleanupPending };
    enum class PendingStop { None, Reset, End };
    bool IsRuntimeRunning() const noexcept;
    CKERROR CompletePendingStop();
    RuntimeState m_RuntimeState = RuntimeState::Stopped;
    PendingStop m_PendingStop = PendingStop::None;
};

#endif // BML_MODMANAGER_H
