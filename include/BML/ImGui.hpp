#ifndef BML_IMGUI_HPP
#define BML_IMGUI_HPP
// Opt-in host ImGui ABI. Link BML::ImGui; never compile a second ImGui runtime.
#include "BML/Bui.hpp"
#include "BML/Context.hpp"
#include "BML/ImGui.h"
#include "BML/Types.hpp"
#include <imgui.h>

#include <functional>
#include <new>
#include <string>
#include <string_view>
#include <utility>

namespace BML::ImGui {
namespace Detail {
inline const BML_ImGuiInterface *Api() noexcept {
    return BML::Detail::Bind<BML_ImGuiInterface>(
        BML_IMGUI_INTERFACE_ID, 1, BML_IMGUI_INTERFACE_1_0_SIZE,
        +[](const BML_ImGuiInterface *table) {
            return BML_IFACE_HAS(table, BML_ImGuiInterface, BorrowContext) &&
                   BML_IFACE_HAS(table, BML_ImGuiInterface, AddButtonImage);
        });
}
} // namespace Detail

// Borrows the host ImGuiContext* for the active UI draw callback.
// Enforces game thread (BML_ERROR_WRONG_THREAD), active UI draw callback
// (BML_ERROR_FROZEN outside a UI frame or while suspended by a nested ordinary
// event), and matching owner/generation (BML_ERROR_INVALID_HANDLE across
// listeners/owners). Never cache the returned pointer or call NewFrame/Render.
[[nodiscard]] inline Result<ImGuiContext *> BorrowContext(const BML::Context &ctx) try {
    void *value = nullptr;
    const auto *api = Detail::Api();
    const int code = api ? api->BorrowContext(ctx.Handle(), &value) : BML_ERROR_UNAVAILABLE;
    return code == BML_OK ? Result<ImGuiContext *>::Success(static_cast<ImGuiContext *>(value))
                          : Result<ImGuiContext *>::Failure(code);
} catch (const std::bad_alloc &) {
    return Result<ImGuiContext *>::Failure(BML_ERROR_OUT_OF_MEMORY);
} catch (...) {
    return Result<ImGuiContext *>::Failure(BML_ERROR_FAIL);
}

// Explicit frame-token overload. Rejects expired, cached, or cross-listener
// tokens with BML_ERROR_INVALID_HANDLE, suspended outer draw scopes with
// BML_ERROR_FROZEN, and off-thread calls with BML_ERROR_WRONG_THREAD.
[[nodiscard]] inline Result<ImGuiContext *> BorrowContext(const BML::Context &ctx,
                                                          BML_UiFrame frame) try {
    void *value = nullptr;
    const auto *api = Detail::Api();
    const int code = (api && BML_IFACE_HAS(api, BML_ImGuiInterface, BorrowContextForFrame))
                         ? api->BorrowContextForFrame(ctx.Handle(), frame, &value)
                         : BML_ERROR_UNAVAILABLE;
    return code == BML_OK ? Result<ImGuiContext *>::Success(static_cast<ImGuiContext *>(value))
                          : Result<ImGuiContext *>::Failure(code);
} catch (const std::bad_alloc &) {
    return Result<ImGuiContext *>::Failure(BML_ERROR_OUT_OF_MEMORY);
} catch (...) {
    return Result<ImGuiContext *>::Failure(BML_ERROR_FAIL);
}

[[nodiscard]] inline Result<ImGuiContext *> BorrowContext(const BML::Bui::Frame &frame) {
    return BorrowContext(frame.Context(), frame.NativeHandle());
}

// Lightweight RAII scope activating the borrowed host ImGui context for the
// current OnGUI or Mod Menu page draw callback (no Engine.hpp dependency).
class BML_DETAIL_MODULE_LOCAL ContextScope final {
public:
    explicit ContextScope(const BML::Bui::Frame &frame) noexcept {
        Activate(BorrowContext(frame));
    }

    ContextScope(const BML::Context &ctx, BML_UiFrame frame) noexcept {
        Activate(BorrowContext(ctx, frame));
    }

    explicit ContextScope(const BML::Context &ctx) noexcept {
        Activate(BorrowContext(ctx));
    }

    ~ContextScope() {
        if (m_Active)
            ::ImGui::SetCurrentContext(m_Previous);
    }

    ContextScope(const ContextScope &) = delete;
    ContextScope &operator=(const ContextScope &) = delete;

    [[nodiscard]] bool IsActive() const noexcept { return m_Active; }
    [[nodiscard]] explicit operator bool() const noexcept { return m_Active; }
    [[nodiscard]] int Status() const noexcept { return m_Status; }
    [[nodiscard]] ImGuiContext *Get() const noexcept { return m_Context; }

private:
    void Activate(const Result<ImGuiContext *> &borrowed) noexcept {
        if (!borrowed) {
            m_Status = borrowed.Code();
            return;
        }
        if (borrowed.Value() == nullptr) {
            m_Status = BML_ERROR_FAIL;
            return;
        }
        m_Previous = ::ImGui::GetCurrentContext();
        m_Context = borrowed.Value();
        ::ImGui::SetCurrentContext(m_Context);
        m_Status = BML_OK;
        m_Active = true;
    }

    ImGuiContext *m_Previous = nullptr;
    ImGuiContext *m_Context = nullptr;
    int m_Status = BML_ERROR_UNAVAILABLE;
    bool m_Active = false;
};

template <class Fn>
inline Result<void> WithContext(const BML::Bui::Frame &frame, Fn &&fn) {
    ContextScope scope(frame);
    if (!scope)
        return BML::Detail::ToResult(scope.Status());
    std::invoke(std::forward<Fn>(fn));
    return Result<void>::Success();
}

template <class Fn>
inline Result<void> WithContext(const BML::Context &ctx, BML_UiFrame frame, Fn &&fn) {
    ContextScope scope(ctx, frame);
    if (!scope)
        return BML::Detail::ToResult(scope.Status());
    std::invoke(std::forward<Fn>(fn));
    return Result<void>::Success();
}

template <class Fn>
inline Result<void> WithContext(const BML::Context &ctx, Fn &&fn) {
    ContextScope scope(ctx);
    if (!scope)
        return BML::Detail::ToResult(scope.Status());
    std::invoke(std::forward<Fn>(fn));
    return Result<void>::Success();
}

// Renders a loader-styled button background into `list`. Enforces active host
// UI draw capability.
[[nodiscard]] inline Result<void> AddButtonImage(const BML::Context &ctx, ImDrawList *list,
                                                 BML_Vec2 position, uint32_t kind, int32_t state,
                                                 std::string_view text,
                                                 BML_Vec2 alignment) try {
    if (!BML::Detail::IsText(text))
        return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
    const std::string label(text);
    const auto *api = Detail::Api();
    return BML::Detail::ToResult(
        api ? api->AddButtonImage(ctx.Handle(), list, position, kind, state, label.c_str(),
                                  alignment)
            : BML_ERROR_UNAVAILABLE);
} catch (const std::bad_alloc &) {
    return BML::Detail::ToResult(BML_ERROR_OUT_OF_MEMORY);
} catch (...) {
    return BML::Detail::ToResult(BML_ERROR_FAIL);
}

[[nodiscard]] inline Result<void> AddButtonImage(const BML::Bui::Frame &frame, ImDrawList *list,
                                                 BML_Vec2 position, uint32_t kind, int32_t state,
                                                 std::string_view text,
                                                 BML_Vec2 alignment) try {
    if (!BML::Detail::IsText(text))
        return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
    const std::string label(text);
    const auto *api = Detail::Api();
    return BML::Detail::ToResult(
        (api && BML_IFACE_HAS(api, BML_ImGuiInterface, AddButtonImageForFrame))
            ? api->AddButtonImageForFrame(frame.Context().Handle(), frame.NativeHandle(), list,
                                          position, kind, state, label.c_str(), alignment)
            : BML_ERROR_UNAVAILABLE);
} catch (const std::bad_alloc &) {
    return BML::Detail::ToResult(BML_ERROR_OUT_OF_MEMORY);
} catch (...) {
    return BML::Detail::ToResult(BML_ERROR_FAIL);
}

// Registers a host-managed deferred draw callback on `list` for the current frame.
// `callback` and `release` must reside in the calling owner's module; `userData` is
// retained until this frame's published draw data is replaced or discarded and all
// backend renders have exited, at which point `release` runs once on the game thread.
[[nodiscard]] inline Result<void> AddDeferredDrawCommand(
    const BML::Context &ctx, BML_UiFrame frame, ImDrawList *list,
    BML_ImGuiDeferredDrawCallback callback, void *userData,
    BML_ImGuiDeferredDrawRelease release = nullptr) try {
    const auto *api = Detail::Api();
    if (!api || !BML_IFACE_HAS(api, BML_ImGuiInterface, AddDeferredDrawCommand))
        return BML::Detail::ToResult(BML_ERROR_UNAVAILABLE);
    const BML_ImGuiDeferredDrawCommand cmd{sizeof(BML_ImGuiDeferredDrawCommand), callback, userData,
                                           release};
    return BML::Detail::ToResult(api->AddDeferredDrawCommand(ctx.Handle(), frame, list, &cmd));
} catch (const std::bad_alloc &) {
    return BML::Detail::ToResult(BML_ERROR_OUT_OF_MEMORY);
} catch (...) {
    return BML::Detail::ToResult(BML_ERROR_FAIL);
}

[[nodiscard]] inline Result<void> AddDeferredDrawCommand(
    const BML::Bui::Frame &frame, ImDrawList *list, BML_ImGuiDeferredDrawCallback callback,
    void *userData, BML_ImGuiDeferredDrawRelease release = nullptr) {
    return AddDeferredDrawCommand(frame.Context(), frame.NativeHandle(), list, callback, userData,
                                  release);
}

} // namespace BML::ImGui
#endif
