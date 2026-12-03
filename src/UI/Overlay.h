#ifndef BML_OVERLAY_H
#define BML_OVERLAY_H

#include <cstdint>
#include <string>
#include <string_view>

#include "BML/Types.h"

class CKContext;
class ModContext;
class ModRecord;
struct BML_ImGuiDeferredDrawCommand;
struct ImDrawList;
struct ImGuiContext;

namespace Overlay {
    struct InputCaptureSnapshot {
        bool WantCaptureMouse = false;
        bool WantCaptureKeyboard = false;
    };

    struct UiDrawCapabilityDesc {
        ModRecord *Owner = nullptr;
        BML_ModContextHandle OwnerContext = 0;
        uint64_t OwnerGeneration = 0;
        uint64_t ListenerId = 0;
        bool CanNavigatePage = false;
    };

    ImGuiContext *GetImGuiContext();
    bool IsImGuiReady();
    bool IsImGuiFrameActive();
    bool IsImGuiRenderingInFlight() noexcept;
    bool IsFrameProductionBlocked() noexcept;
    void SetFrameProductionBlocked(bool blocked) noexcept;

    uint64_t GetCurrentFrameSequence() noexcept;
    InputCaptureSnapshot GetPublishedCaptureSnapshot() noexcept;
    void ResetPublishedCaptureSnapshot() noexcept;

    bool IsCurrentFrameCorrupted() noexcept;
    void MarkCurrentFrameCorrupted(std::string_view ownerId, std::string_view reason) noexcept;
    std::string GetCorruptedFrameOwner() noexcept;
    std::string GetCorruptedFrameReason() noexcept;

    // Switches to the loader's ImGui context for as long as it lives, and switches
    // back on the way out. The loader has no context before ImGuiCreateContext and
    // none after ImGuiDestroyContext, so the scope does nothing at all in those
    // windows and IsActive reports false. Code inside a scope must not touch ImGui
    // unless the scope is active.
    class ImGuiContextScope {
    public:
        ImGuiContextScope() noexcept;

        ImGuiContextScope(const ImGuiContextScope &rhs) = delete;
        ImGuiContextScope(ImGuiContextScope &&rhs) noexcept = delete;

        ~ImGuiContextScope();

        ImGuiContextScope &operator=(const ImGuiContextScope &rhs) = delete;
        ImGuiContextScope &operator=(ImGuiContextScope &&rhs) noexcept = delete;

        bool IsActive() const noexcept { return m_Active; }

    private:
        ImGuiContext *m_PreviousContext = nullptr;
        bool m_Active = false;
    };

    // Issues a single callback-scoped UI draw capability bound to the active ImGui
    // frame, owner, generation, and listener/page. Expires permanently on return.
    class UiDrawCapabilityScope final {
    public:
        explicit UiDrawCapabilityScope(const UiDrawCapabilityDesc &desc) noexcept;
        ~UiDrawCapabilityScope();

        UiDrawCapabilityScope(const UiDrawCapabilityScope &) = delete;
        UiDrawCapabilityScope &operator=(const UiDrawCapabilityScope &) = delete;

        bool IsActive() const noexcept { return m_Active; }
        BML_UiFrame Token() const noexcept { return m_Token; }
        uint64_t FrameSequence() const noexcept { return m_FrameSequence; }

    private:
        ImGuiContext *m_PreviousContext = nullptr;
        BML_UiFrame m_Token = BML_UI_FRAME_INVALID;
        uint64_t m_FrameSequence = 0;
        bool m_Active = false;
        bool m_ContextChanged = false;
    };

    // Suspends any enclosing UI draw capability while a nested ordinary callback
    // executes, restoring the outer draw capability upon return.
    class ScopedSuspendUiDraw final {
    public:
        ScopedSuspendUiDraw() noexcept;
        ~ScopedSuspendUiDraw();

        ScopedSuspendUiDraw(const ScopedSuspendUiDraw &) = delete;
        ScopedSuspendUiDraw &operator=(const ScopedSuspendUiDraw &) = delete;

    private:
        ImGuiContext *m_SavedContext = nullptr;
        bool m_Pushed = false;
        bool m_ClearedContext = false;
    };

    // Lightweight function-pointer pair for runtime call frames that cannot
    // directly link Overlay (DataShare, IMC). Only pushes when an enclosing
    // UI draw capability is active on the current thread.
    bool EnterOrdinaryCallbackSuspension() noexcept;
    void LeaveOrdinaryCallbackSuspension() noexcept;

    // Validates that the calling thread and innermost callback own an active UI draw
    // capability. Returns BML_ERROR_WRONG_THREAD off the game thread, BML_ERROR_FROZEN
    // outside a UI frame or while suspended by a nested ordinary callback, and
    // BML_ERROR_INVALID_HANDLE for expired, cached, or cross-listener/owner tokens.
    int ValidateUiDrawBorrow(ModContext &context,
                             BML_ModContextHandle ownerContext,
                             ModRecord *owner,
                             const BML_UiFrame *explicitFrame,
                             bool recordContributor) noexcept;

    bool ValidateActiveUiDrawForScript(ModContext &context,
                                       ModRecord *owner,
                                       BML_ModContextHandle ownerContext) noexcept;

    int RegisterDeferredDrawCommand(ModContext &context,
                                    BML_ModContextHandle ownerContext,
                                    ModRecord *owner,
                                    BML_UiFrame frame,
                                    ImDrawList *drawList,
                                    const BML_ImGuiDeferredDrawCommand &command) noexcept;

    bool HasPublishedContributor(std::string_view ownerId) noexcept;
    bool ImGuiDiscardDrawDataForOwner(std::string_view ownerId);

    ImGuiContext *ImGuiCreateContext();
    bool ImGuiDestroyContext();

    bool ImGuiInitPlatform(CKContext *context);
    bool ImGuiInitRenderer(CKContext *context);
    bool ImGuiShutdownPlatform(CKContext *context);
    bool ImGuiShutdownRenderer(CKContext *context);

    void ImGuiNewFrame();
    void ImGuiEndFrame();
    bool ImGuiRender();
    void ImGuiOnRender();
    bool ImGuiDiscardDrawData();

    class ScopedRenderInFlightForTest final {
    public:
        ScopedRenderInFlightForTest() noexcept;
        ~ScopedRenderInFlightForTest();

        ScopedRenderInFlightForTest(const ScopedRenderInFlightForTest &) = delete;
        ScopedRenderInFlightForTest &operator=(const ScopedRenderInFlightForTest &) = delete;
    };

    bool IsPlatformInitializedForTest() noexcept;
    bool HasDrawDataReadyForTest() noexcept;
    void SetDrawDataReadyForTest(bool ready) noexcept;

    // Headless frame helpers for unit tests exercising the real frame validation,
    // deferred callback trampoline, and contributor lease lifecycle without a GPU.
    bool BeginHeadlessFrameForTest(float width = 800.0f, float height = 600.0f);
    bool RenderHeadlessFrameForTest();
    bool ExecutePublishedDrawCallbacksForTest();
}

#endif // BML_OVERLAY_H
