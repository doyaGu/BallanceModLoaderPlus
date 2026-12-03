#include "Loader/ModManager.h"

#include "Loader/ModContext.h"

#include "Hooks/InputHook.h"
#include "Hooks/HookLifecycle.h"
#include "Hooks/InputCursor.h"
#include "Hooks/RenderHook.h"
#include "UI/Overlay.h"
#include "UI/FontRuntime.h"
#if BML_RUNTIME_SDL
#include <SDL3/SDL.h>
#endif
#if BML_ENABLE_UI_AUTOMATION
#include "player/UiAutomation.h"
#endif

namespace {
class ImGuiFrameCompletion {
public:
    explicit ImGuiFrameCompletion(ModContext &context) : m_Context(&context) {}

    void FinishInput() {
        ModContext *context = m_Context;
        m_Context = nullptr;
        if (context) {
            if (auto *input = context->GetInputManager())
                input->Process();
        }
    }
    ~ImGuiFrameCompletion() {
        FinishInput();
        Overlay::ImGuiEndFrame();
    }
private:
    ModContext *m_Context;
};
} // namespace

ModManager::ModManager(CKContext *context) : CKBaseManager(context, MOD_MANAGER_GUID, (CKSTRING) "Mod Manager") {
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
    if (!StopRuntime())
        return CKERR_NOTINITIALIZED;
    return m_ModContext->Shutdown() ? CK_OK : CKERR_NOTINITIALIZED;
}

CKERROR ModManager::OnCKPlay() {
    if (m_Context->IsReseted() && m_Context->GetCurrentLevel() != nullptr &&
        !m_RenderContext && !StartRuntime())
        return CKERR_NOTINITIALIZED;

    return CK_OK;
}

CKERROR ModManager::OnCKReset() {
    if (!StopRuntime())
        return CKERR_NOTINITIALIZED;
    if (m_ModContext)
        m_ModContext->ResetVirtoolsWorld();

    return CK_OK;
}

CKERROR ModManager::PreClearAll() {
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
    if (!m_ModContext || !m_ModContext->IsInited() || !m_RenderContext)
        return CK_OK;

    Overlay::ImGuiContextScope scope;

    SynchronizeUiFonts();
    Overlay::ImGuiNewFrame();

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

bool ModManager::StartRuntime() {
    if (!m_ModContext || !m_ModContext->IsInited())
        return false;
    if (m_RenderContext)
        return true;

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
        m_ModContext->DetachRenderHook();
        m_ModContext->GetLogger()->Error("Failed to initialize the ImGui renderer backend");
        return false;
    }

    m_RenderContext = renderContext;
    Overlay::SetFrameProductionBlocked(false);
    Overlay::ImGuiContextScope scope;
    if (!m_ModContext->StartRuntime()) {
        const bool fullyRolledBack =
            !m_ModContext->AreModsLoaded() &&
            !m_ModContext->AreModsInited() &&
            m_ModContext->GetModLoader().GetModCount() == 0 &&
            m_ModContext->GetLoaderServices() == nullptr &&
            m_ModContext->GetGameplayTypeRegistry() == nullptr &&
            m_ModContext->LoaderContextHandle() == 0;
        if (fullyRolledBack && Overlay::ImGuiShutdownRenderer(m_Context)) {
            if (m_ModContext->DetachRenderHook())
                m_RenderContext = nullptr;
        }
        return false;
    }

    if (auto *input = m_ModContext->GetInputManager())
        DeferInputPostProcess(*input, true);

    SynchronizeUiFonts();
    Overlay::ImGuiNewFrame();
    return true;
}

bool ModManager::StopRuntime() {
    if (!m_ModContext)
        return true;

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
        SetOverlayCursorVisible(false);
        m_RenderContext = nullptr;
    }

    if (auto *input = m_ModContext->GetInputManager())
        DeferInputPostProcess(*input, false);

    const bool detached = m_ModContext->DetachRenderHook();
    if (!detached && m_ModContext->GetLogger())
        m_ModContext->GetLogger()->Warn("Render skip hook could not be detached cleanly");
    return detached;
}

CKERROR ModManager::PostProcess() {
    if (!m_ModContext || !m_ModContext->IsInited() || !m_RenderContext)
        return CK_OK;

    // The scope covers the whole frame so that whatever a mod draws goes to the loader's
    // context, but the physics, mod, and input work below is not drawing and still has to
    // run on a frame that has no context to draw into.
    Overlay::ImGuiContextScope scope;
    ImGuiFrameCompletion frameCompletion(*m_ModContext);


#if !BML_RUNTIME_SDL
    m_ModContext->RunPhysicsPostProcess();
#endif
    m_ModContext->ProcessVirtoolsFrame();

    m_ModContext->OnProcess();

    auto *inputHook = m_ModContext->GetInputManager();
    if (!inputHook)
        return CK_OK;

    if (scope.IsActive()) {
        SetOverlayCursorVisible(ImGui::GetIO().WantCaptureMouse);
        Overlay::ImGuiRender();
    } else {
        SetOverlayCursorVisible(false);
    }

    frameCompletion.FinishInput();
#if BML_ENABLE_UI_AUTOMATION
    // Test actions can reset or exit Virtools. Run them only after Render and
    // after the final per-frame pointer use, never from inside ImGuiRender().
    UiAutomation::AdvanceFrame();
#endif
    return CK_OK;
}

CKERROR ModManager::OnPostRender(CKRenderContext *dev) {
    if (!m_ModContext || !m_ModContext->IsInited() || !m_RenderContext)
        return CK_OK;

    m_ModContext->OnRender(dev);

    return CK_OK;
}

CKERROR ModManager::OnPostSpriteRender(CKRenderContext *dev) {
    if (!m_ModContext || !m_ModContext->IsInited() || !m_RenderContext)
        return CK_OK;

    Overlay::ImGuiOnRender();
    return CK_OK;
}
