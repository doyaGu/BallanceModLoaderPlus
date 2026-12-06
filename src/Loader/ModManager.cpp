#include "Loader/ModManager.h"

#include "Loader/ModContext.h"

#include "Hooks/InputHook.h"
#include "Hooks/HookLifecycle.h"
#include "Hooks/InputCursor.h"
#include "Hooks/RenderHook.h"
#include "UI/BuiInternal.h"
#include "UI/Overlay.h"
#include "UI/FontRuntime.h"
#if BML_RUNTIME_SDL
#include <SDL3/SDL.h>
#endif
#if BML_ENABLE_UI_AUTOMATION
#include "player/UiAutomation.h"
#endif

namespace {
class TickCompletionGuard {
public:
    explicit TickCompletionGuard(ModContext &context) noexcept : m_Context(&context) {}

    void FinishInput() {
        ModContext *context = m_Context;
        m_Context = nullptr;
        if (context) {
            if (auto *input = context->GetInputManager())
                input->Process();
        }
    }

    void MarkFrameCompleted() noexcept { m_FrameCompleted = true; }

    ~TickCompletionGuard() {
        if (!m_FrameCompleted) {
            if (!Overlay::IsImGuiRenderingInFlight())
                (void)Overlay::ImGuiDiscardDrawData();
            Overlay::ResetPublishedCaptureSnapshot();
            SetOverlayCursorVisible(false);
        }
        FinishInput();
    }

private:
    ModContext *m_Context;
    bool m_FrameCompleted = false;
};
} // namespace

ModManager::ModManager(CKContext *context)
    : CKBaseManager(context, MOD_MANAGER_GUID, (CKSTRING) "Mod Manager") {
    m_ModContext = new ModContext(m_Context);
    context->RegisterNewManager(this);
}

ModManager::~ModManager() {
    StopRuntime();
    ModContext::Destroy(m_ModContext);
}

CKERROR ModManager::OnCKInit() {
    return m_ModContext->Init() ? CK_OK : CKERR_NOTINITIALIZED;
}

CKERROR ModManager::OnCKEnd() {
    m_PendingStop = PendingStop::End;
    return CompletePendingStop();
}

CKERROR ModManager::OnCKPlay() {
    if (m_PendingStop != PendingStop::None) {
        const bool ending = m_PendingStop == PendingStop::End;
        const CKERROR status = CompletePendingStop();
        if (status != CK_OK || ending)
            return status;
    }
    if (m_Context->IsReseted() && m_Context->GetCurrentLevel() != nullptr &&
        !IsRuntimeRunning() && !StartRuntime())
        return CKERR_NOTINITIALIZED;

    return CK_OK;
}

CKERROR ModManager::OnCKReset() {
    if (m_PendingStop != PendingStop::End)
        m_PendingStop = PendingStop::Reset;
    return CompletePendingStop();
}

CKERROR ModManager::CompletePendingStop() {
    if (!StopRuntime())
        return CKERR_NOTINITIALIZED;
    if (m_PendingStop == PendingStop::End) {
        if (!m_ModContext->Shutdown())
            return CKERR_NOTINITIALIZED;
    } else {
        m_ModContext->ResetVirtoolsWorld();
    }
    m_PendingStop = PendingStop::None;
    return CK_OK;
}

CKERROR ModManager::PreClearAll() {
    if (m_PendingStop != PendingStop::None)
        return CompletePendingStop();
    if (m_ModContext)
        m_ModContext->ResetVirtoolsWorld();
    return CK_OK;
}

CKERROR ModManager::SequenceToBeDeleted(CK_ID *objids, int count) {
    if (m_ModContext)
        m_ModContext->VirtoolsObjectsToBeDeleted(objids, count);
    return CK_OK;
}

CKERROR ModManager::PreProcess() {
    if (m_PendingStop != PendingStop::None)
        return CK_OK;
    if (!IsRuntimeRunning())
        return CK_OK;

    // Advance the host tick sequence before Virtools behaviors run so menu open
    // requests triggered during this tick defer navigation to the next draw tick.
    // ImGui stays closed throughout Virtools processing and ordinary OnProcess.
    m_ModContext->AdvanceHostTickSequence();
    m_TickStartedInPreProcess = true;
    return CK_OK;
}

void ModManager::SynchronizeUiFonts() {
    if (!m_ModContext || !m_RenderContext)
        return;

    BML::UI::FontRuntime *fonts = m_ModContext->GetUiFontRuntime();
    ImGuiContext *imgui = Overlay::GetImGuiContext();
    if (!fonts || !imgui)
        return;

    float viewportHeight = static_cast<float>(m_RenderContext->GetHeight());
#if BML_RUNTIME_SDL
    if (CKContext *ckContext = m_ModContext->GetCKContext()) {
        if (auto *window = static_cast<SDL_Window *>(ckContext->GetMainWindow())) {
            int logicalWidth = 0;
            int logicalHeight = 0;
            if (SDL_GetWindowSize(window, &logicalWidth, &logicalHeight) && logicalHeight > 0)
                viewportHeight = static_cast<float>(logicalHeight);
        }
    }
#endif
    fonts->Synchronize(*imgui, viewportHeight);
    const BML::UI::FontRuntimeSnapshot &snapshot = fonts->Inspect();
    if (snapshot.Generation == 0 || snapshot.Generation == m_ReportedUiFontGeneration)
        return;

    m_ReportedUiFontGeneration = snapshot.Generation;
    m_ModContext->GetLogger()->Info(
        "Applied UI font generation %llu "
        "(Unicode scalars: %s, common emoji: %s, color emoji: %s)",
        static_cast<unsigned long long>(snapshot.Generation),
        snapshot.SupportsUnicodeScalars ? "yes" : "no",
        snapshot.SupportsCommonEmoji ? "yes" : "no",
        snapshot.SupportsColorEmoji ? "yes" : "no");
    for (const std::string &diagnostic : snapshot.Diagnostics)
        m_ModContext->GetLogger()->Warn("UI font: %s", diagnostic.c_str());
}

bool ModManager::IsRuntimeRunning() const noexcept {
    return m_RuntimeState == RuntimeState::Running && m_ModContext->IsInited();
}

bool ModManager::StartRuntime() {
    if (!m_ModContext || !m_ModContext->IsInited())
        return false;
    if (IsRuntimeRunning())
        return true;
    if (m_RuntimeState == RuntimeState::Starting ||
        (m_RuntimeState == RuntimeState::CleanupPending && !StopRuntime()))
        return false;

    Overlay::SetFrameProductionBlocked(true);
    CKRenderContext *renderContext = m_Context->GetPlayerRenderContext();
    if (!renderContext)
        return false;

    if (!m_ModContext->AttachRenderHook(renderContext)) {
        if (RenderHook::IsSkipRenderAvailable()) {
            m_ModContext->GetLogger()->Error("A render hook from an earlier context is still installed");
            return false;
        }
        m_ModContext->GetLogger()->Warn("Render skip is unavailable for this render context");
    }
#if BML_RUNTIME_SDL
    if (!RenderHook::IsWidescreenFixAvailable())
        m_ModContext->GetLogger()->Warn("Widescreen projection correction is unavailable for this CK2_3D implementation");
#endif

    if (!Overlay::ImGuiInitRenderer(m_Context)) {
        if (!m_ModContext->DetachRenderHook())
            m_RuntimeState = RuntimeState::CleanupPending;
        m_ModContext->GetLogger()->Error("Failed to initialize the ImGui renderer backend");
        return false;
    }

    return StartAttachedRuntime(renderContext);
}

bool ModManager::StartAttachedRuntime(CKRenderContext *renderContext) {
    m_RenderContext = renderContext;
    m_RuntimeState = RuntimeState::Starting;
    m_TickStartedInPreProcess = false;
    Overlay::ResetPublishedCaptureSnapshot();
    Overlay::SetFrameProductionBlocked(true);

    if (!m_ModContext->StartRuntime()) {
        (void)StopRuntime();
        return false;
    }

    if (auto *input = m_ModContext->GetInputManager())
        DeferInputPostProcess(*input, true);

    m_RuntimeState = RuntimeState::Running;
    Overlay::SetFrameProductionBlocked(false);
    return true;
}

bool ModManager::StopRuntime() {
    if (!m_ModContext)
        return true;

    m_RuntimeState = RuntimeState::CleanupPending;
    m_TickStartedInPreProcess = false;
    Overlay::SetFrameProductionBlocked(true);
    if (Overlay::IsImGuiRenderingInFlight()) {
        if (m_ModContext->GetLogger())
            m_ModContext->GetLogger()->Error(
                "Retaining ImGui renderer and hooks because overlay rendering is currently in flight.");
        return false;
    }

    if (!m_ModContext->StopRuntime()) {
        if (m_ModContext->GetLogger())
            m_ModContext->GetLogger()->Error(
                "Retaining ImGui renderer and hooks because Mod runtime stop did not complete.");
        return false;
    }

    if (m_RenderContext) {
        Overlay::ImGuiContextScope scope;
        if (!Overlay::ImGuiShutdownRenderer(m_Context)) {
            if (m_ModContext->GetLogger())
                m_ModContext->GetLogger()->Error(
                    "Retaining ImGui renderer and hooks because renderer shutdown is busy.");
            return false;
        }
        Overlay::ResetPublishedCaptureSnapshot();
        SetOverlayCursorVisible(false);
        m_RenderContext = nullptr;
    }

    if (auto *input = m_ModContext->GetInputManager())
        DeferInputPostProcess(*input, false);

    const bool detached = m_ModContext->DetachRenderHook();
    if (!detached && m_ModContext->GetLogger())
        m_ModContext->GetLogger()->Warn("Render skip hook could not be detached cleanly");
    if (detached)
        m_RuntimeState = RuntimeState::Stopped;
    return detached;
}

CKERROR ModManager::PostProcess() {
    if (m_PendingStop != PendingStop::None) {
        TickCompletionGuard tickCompletion(*m_ModContext);
        return CompletePendingStop();
    }
    if (m_RuntimeState == RuntimeState::CleanupPending)
        return StopRuntime() ? CK_OK : CKERR_NOTINITIALIZED;
    if (!IsRuntimeRunning())
        return CK_OK;

    if (!m_TickStartedInPreProcess)
        m_ModContext->AdvanceHostTickSequence();
    m_TickStartedInPreProcess = false;

    TickCompletionGuard tickCompletion(*m_ModContext);

    // Stage 1: Ordinary game tick runs strictly outside any ImGui frame.
#if !BML_RUNTIME_SDL
    m_ModContext->RunPhysicsPostProcess();
#endif
    m_ModContext->ProcessVirtoolsFrame();
    m_ModContext->OnProcess();

    // Stage 2: Dedicated UI draw frame (sync fonts -> platform input -> NewFrame
    // -> built-in UI -> OnGUI -> IME presentation -> Render & publish).
    auto *inputHook = m_ModContext->GetInputManager();
    const bool canProduceUiFrame = inputHook != nullptr && Overlay::IsImGuiReady() &&
                                   !Overlay::IsFrameProductionBlocked() &&
                                   !Overlay::IsImGuiRenderingInFlight();
    if (!canProduceUiFrame) {
        if (!Overlay::IsImGuiRenderingInFlight())
            (void)Overlay::ImGuiDiscardDrawData();
        Overlay::ResetPublishedCaptureSnapshot();
        SetOverlayCursorVisible(false);
        tickCompletion.MarkFrameCompleted();
        tickCompletion.FinishInput();
        return CK_OK;
    }

    {
        Overlay::ImGuiContextScope scope;
        if (scope.IsActive()) {
            SynchronizeUiFonts();
            Overlay::ImGuiNewFrame();
            if (Overlay::IsImGuiFrameActive()) {
                BuiHost::SyncImGuiNavigationKeyLocks(m_ModContext->GetHostTickSequence());
                m_ModContext->OnUiDraw();
                const bool published = Overlay::ImGuiRender();
                SetOverlayCursorVisible(published &&
                                        Overlay::GetPublishedCaptureSnapshot().WantCaptureMouse);
            } else {
                Overlay::ResetPublishedCaptureSnapshot();
                SetOverlayCursorVisible(false);
            }
        } else {
            Overlay::ResetPublishedCaptureSnapshot();
            SetOverlayCursorVisible(false);
        }
        tickCompletion.MarkFrameCompleted();
    }

    // Stage 3: Complete deferred CK Input PostProcess once, then advance UI
    // automation only after the final per-frame pointer use.
    tickCompletion.FinishInput();
#if BML_ENABLE_UI_AUTOMATION
    UiAutomation::AdvanceFrame();
#endif
    return CK_OK;
}

CKERROR ModManager::OnPostRender(CKRenderContext *dev) {
    if (!IsRuntimeRunning())
        return CK_OK;

    m_ModContext->OnRender(dev);

    return CK_OK;
}

CKERROR ModManager::OnPostSpriteRender(CKRenderContext *dev) {
    if (!IsRuntimeRunning())
        return CK_OK;

    Overlay::ImGuiOnRender();
    return CK_OK;
}
