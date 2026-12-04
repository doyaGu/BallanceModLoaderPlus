// Type-safe C++ authoring for ModMenu.h. This layer owns C++ strings, enum
// conversions, exception containment, and ModSlot-managed registration cleanup;
// the C header remains the complete stable ABI seam.
#ifndef BML_MENU_HPP
#define BML_MENU_HPP

#include "BML/Bui.hpp"
#include "BML/Context.hpp"
#include "BML/Detail/ModRuntime.hpp"
#include "BML/ModMenu.h"
#include "BML/Types.hpp"

#include <cstddef>
#include <cstring>
#include <functional>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <utility>

namespace BML::Menu {

enum class EnterReason : uint32_t {
    Push = BML_MOD_MENU_PAGE_ENTER_PUSH,
    Replace = BML_MOD_MENU_PAGE_ENTER_REPLACE,
    Back = BML_MOD_MENU_PAGE_ENTER_BACK,
};

enum class LeaveReason : uint32_t {
    Back = BML_MOD_MENU_PAGE_LEAVE_BACK,
    Close = BML_MOD_MENU_PAGE_LEAVE_CLOSE,
    Push = BML_MOD_MENU_PAGE_LEAVE_PUSH,
    Replace = BML_MOD_MENU_PAGE_LEAVE_REPLACE,
};

class View;

class BML_DETAIL_MODULE_LOCAL PageContext final {
public:
    [[nodiscard]] const BML::Context &Context() const noexcept { return m_Context; }
    [[nodiscard]] BML::Bui::Frame &Frame() noexcept { return m_UiFrame; }
    [[nodiscard]] const BML::Bui::Frame &Frame() const noexcept { return m_UiFrame; }
    [[nodiscard]] BML_UiFrame NativeUiFrame() const noexcept { return m_UiFrame.NativeHandle(); }

    void Push(std::string_view targetPageId) noexcept {
        SetTargetAction(BML_MOD_MENU_PAGE_PUSH, targetPageId);
    }

    void Replace(std::string_view targetPageId) noexcept {
        SetTargetAction(BML_MOD_MENU_PAGE_REPLACE, targetPageId);
    }

    void Back() noexcept {
        if (!m_Frame) {
            m_Status = BML_ERROR_INVALID_PARAMETER;
            return;
        }
        m_Frame->TargetPageId[0] = '\0';
        m_Frame->Action = BML_MOD_MENU_PAGE_BACK;
        m_Status = BML_OK;
    }

    void Close() noexcept {
        if (!m_Frame) {
            m_Status = BML_ERROR_INVALID_PARAMETER;
            return;
        }
        m_Frame->TargetPageId[0] = '\0';
        m_Frame->Action = BML_MOD_MENU_PAGE_CLOSE;
        m_Status = BML_OK;
    }

    [[nodiscard]] int Status() const noexcept { return m_Status; }

private:
    friend class View;

    PageContext(const BML::Context &context, BML_ModMenuPageFrame *frame,
                BML::Bui::Frame &uiFrame) noexcept
        : m_Context(context), m_Frame(frame), m_UiFrame(uiFrame) {}

    void SetTargetAction(BML_ModMenuPageAction action, std::string_view targetPageId) noexcept {
        if (!m_Frame || targetPageId.empty() || !BML::Detail::IsText(targetPageId) ||
            targetPageId.size() >= sizeof(m_Frame->TargetPageId)) {
            m_Status = BML_ERROR_INVALID_PARAMETER;
            return;
        }
        std::memcpy(m_Frame->TargetPageId, targetPageId.data(), targetPageId.size());
        m_Frame->TargetPageId[targetPageId.size()] = '\0';
        m_Frame->Action = action;
        m_Status = BML_OK;
    }

    BML::Context m_Context;
    BML_ModMenuPageFrame *m_Frame = nullptr;
    BML::Bui::Frame &m_UiFrame;
    int m_Status = BML_OK;
};

struct BML_DETAIL_MODULE_LOCAL Definition {
    std::string Id;
    std::string Title;
    std::string Description;
    bool Hidden = false;
    std::function<void(PageContext &)> OnDraw;
    std::function<void(const BML::Context &, EnterReason)> OnEnter;
    std::function<void(const BML::Context &, LeaveReason)> OnLeave;
};

namespace Detail {

inline const BML_ModMenuInterfaceV2 *Api() noexcept {
    constexpr size_t kMinSize = offsetof(BML_ModMenuInterfaceV2, UnregisterPage) +
                                sizeof(((BML_ModMenuInterfaceV2 *)0)->UnregisterPage);
    return BML::Detail::Bind<BML_ModMenuInterfaceV2>(
        BML_MOD_MENU_INTERFACE_ID, BML_MOD_MENU_INTERFACE_MAJOR, kMinSize,
        +[](const BML_ModMenuInterfaceV2 *table) {
            return BML_IFACE_HAS(table, BML_ModMenuInterfaceV2, RegisterPage) &&
                   BML_IFACE_HAS(table, BML_ModMenuInterfaceV2, UnregisterPage);
        });
}

struct BML_DETAIL_MODULE_LOCAL MenuControlState {
    std::function<void(PageContext &)> OnDraw;
    std::function<void(const BML::Context &, EnterReason)> OnEnter;
    std::function<void(const BML::Context &, LeaveReason)> OnLeave;
    const BML_ModMenuInterfaceV2 *Api = nullptr;
    BML_ModContextHandle ContextHandle = 0;
    uint64_t SlotGeneration = 0;
    std::string PageId;
};

struct BML_DETAIL_MODULE_LOCAL CancelMenuHost {
    int operator()(const MenuControlState &state) const noexcept {
        if (!state.Api || state.PageId.empty())
            return BML_ERROR_INVALID_HANDLE;
        return state.Api->UnregisterPage(state.ContextHandle, state.PageId.c_str());
    }
};

using MenuControl = Mod::Detail::HostRegistrationControl<MenuControlState, CancelMenuHost>;

} // namespace Detail

// Copyable weak handle to a ModSlot-managed menu page.
class BML_DETAIL_MODULE_LOCAL Handle final {
public:
    Handle() noexcept = default;

    [[nodiscard]] bool IsValid() const noexcept {
        std::shared_ptr<Detail::MenuControl> control;
        return m_Ticket.WithControl(control) == BML_OK && control->IsActive();
    }

    [[nodiscard]] Result<void> Cancel() noexcept {
        std::shared_ptr<Detail::MenuControl> control;
        const int check = m_Ticket.WithControl(control);
        if (check != BML_OK) {
            if (check == BML_ERROR_INVALID_HANDLE)
                m_Ticket.Clear();
            return BML::Detail::ToResult(check);
        }
        const int code = control->CancelFromHandle();
        if (code == BML_OK || code == BML_ERROR_INVALID_HANDLE)
            m_Ticket.Clear();
        return BML::Detail::ToResult(code);
    }

    [[nodiscard]] Result<void> Unregister() noexcept { return Cancel(); }

private:
    friend class View;

    explicit Handle(Mod::Detail::RegistrationTicket ticket) noexcept : m_Ticket(ticket) {}

    Mod::Detail::RegistrationTicket m_Ticket;
};

// Game-thread Mod menu page registration view backed by ModSlot OwnedRegistry.
class BML_DETAIL_MODULE_LOCAL View final {
public:
    explicit View(const BML::Context &context) noexcept : m_Context(context) {}

    [[nodiscard]] Result<Handle> Register(Definition definition) const try {
        if (definition.Id.empty() || definition.Id.size() >= BML_MOD_MENU_PAGE_ID_CAPACITY ||
            !BML::Detail::IsText(definition.Id) || !BML::Detail::IsText(definition.Title) ||
            !BML::Detail::IsText(definition.Description) || !definition.OnDraw) {
            return Result<Handle>::Failure(BML_ERROR_INVALID_PARAMETER);
        }
        const BML_ModMenuInterfaceV2 *api = Detail::Api();
        if (!api)
            return Result<Handle>::Failure(BML_ERROR_UNAVAILABLE);

        const uint64_t slotGen = Mod::Detail::ContextAccess::SlotGeneration(m_Context);
        Mod::Detail::RegistrationTicket ticket{};
        const int code = Mod::Detail::ModSlotMap::Instance().WithGameThreadSlot(
            m_Context.Handle(), slotGen, [&](Mod::Detail::ModSlotBase &slot) -> int {
                const std::string pageId = definition.Id;
                const std::string title = definition.Title;
                const std::string description = definition.Description;
                const bool hidden = definition.Hidden;
                const bool hasEnter = static_cast<bool>(definition.OnEnter);
                const bool hasLeave = static_cast<bool>(definition.OnLeave);

                Detail::MenuControlState initialState{
                    std::move(definition.OnDraw),
                    std::move(definition.OnEnter),
                    std::move(definition.OnLeave),
                    api,
                    m_Context.Handle(),
                    slotGen,
                    pageId,
                };
                auto control = std::make_shared<Detail::MenuControl>(std::move(initialState),
                                                                     Detail::CancelMenuHost{});
                uint64_t regId = 0;
                uint64_t regGen = 0;
                const int reserveStatus = slot.Owned.Reserve(control, regId, regGen);
                if (reserveStatus != BML_OK)
                    return reserveStatus;
                control->BindReservation(&slot.Owned, regId);
                control->ArmSelfHostReference();

                const BML_ModMenuPage page{
                    sizeof(BML_ModMenuPage),
                    pageId.c_str(),
                    title.c_str(),
                    description.c_str(),
                    control.get(),
                    &DrawPage,
                    hasEnter ? &EnterPage : nullptr,
                    hasLeave ? &LeavePage : nullptr,
                    &ReleaseControl,
                    static_cast<unsigned int>(hidden ? BML_MOD_MENU_PAGE_HIDDEN
                                                     : BML_MOD_MENU_PAGE_VISIBLE),
                };
                const int status = api->RegisterPage(m_Context.Handle(), &page);
                if (status != BML_OK) {
                    control->AbortBeforeHostOwnership();
                    return status;
                }
                control->MarkHostRegistered([](Detail::MenuControlState &) {});
                ticket = {m_Context.Handle(), slotGen, regId, regGen};
                return BML_OK;
            });

        return code == BML_OK ? Result<Handle>::Success(Handle(ticket))
                              : Result<Handle>::Failure(code);
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<void> OpenModsMenu() const noexcept {
        const BML_ModMenuInterfaceV2 *api = Detail::Api();
        return BML::Detail::ToResult(
            (api && BML_IFACE_HAS(api, BML_ModMenuInterfaceV2, OpenModsMenu))
                ? api->OpenModsMenu(m_Context.Handle())
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> CloseModsMenu() const noexcept {
        const BML_ModMenuInterfaceV2 *api = Detail::Api();
        return BML::Detail::ToResult(
            (api && BML_IFACE_HAS(api, BML_ModMenuInterfaceV2, CloseModsMenu))
                ? api->CloseModsMenu(m_Context.Handle())
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> OpenMapMenu() const noexcept {
        const BML_ModMenuInterfaceV2 *api = Detail::Api();
        return BML::Detail::ToResult(
            (api && BML_IFACE_HAS(api, BML_ModMenuInterfaceV2, OpenMapMenu))
                ? api->OpenMapMenu(m_Context.Handle())
                : BML_ERROR_UNAVAILABLE);
    }

    [[nodiscard]] Result<void> CloseMapMenu() const noexcept {
        const BML_ModMenuInterfaceV2 *api = Detail::Api();
        return BML::Detail::ToResult(
            (api && BML_IFACE_HAS(api, BML_ModMenuInterfaceV2, CloseMapMenu))
                ? api->CloseMapMenu(m_Context.Handle())
                : BML_ERROR_UNAVAILABLE);
    }

private:
    static int BML_CDECL DrawPage(void *userData, BML_ModMenuPageFrame *frame) noexcept {
        if (!userData || !frame || frame->StructSize < BML_MOD_MENU_PAGE_FRAME_1_0_SIZE)
            return BML_ERROR_INVALID_PARAMETER;
        auto control = static_cast<Detail::MenuControl *>(userData)->weak_from_this().lock();
        Detail::MenuControl::CallbackScope scope(control);
        if (!scope.Entered())
            return BML_ERROR_NOT_FOUND;
        const auto &state = control->StateRef();
        return Mod::Detail::GuardCallback(state.ContextHandle, [&] {
            const BML::Context ctx =
                Mod::Detail::ContextAccess::Make(state.ContextHandle, state.SlotGeneration);
            const BML_UiFrame token = frame->StructSize >= BML_MOD_MENU_PAGE_FRAME_2_1_SIZE
                                          ? frame->UiFrame
                                          : BML_UiFrame BML_UI_FRAME_INVALID;
            BML::Bui::Detail::FrameAccess::ScopedFrame uiFrame(ctx, token, 0, {}, {}, false, false);
            PageContext pageContext(ctx, frame, uiFrame.Get());
            if (!state.OnDraw)
                return BML_ERROR_NOT_FOUND;
            state.OnDraw(pageContext);
            return pageContext.Status();
        });
    }

    static int BML_CDECL EnterPage(void *userData, BML_ModMenuPageEnterReason reason) noexcept {
        if (!userData)
            return BML_ERROR_INVALID_PARAMETER;
        auto control = static_cast<Detail::MenuControl *>(userData)->weak_from_this().lock();
        Detail::MenuControl::CallbackScope scope(control);
        if (!scope.Entered())
            return BML_ERROR_NOT_FOUND;
        const auto &state = control->StateRef();
        return Mod::Detail::GuardCallback(state.ContextHandle, [&] {
            const BML::Context ctx =
                Mod::Detail::ContextAccess::Make(state.ContextHandle, state.SlotGeneration);
            if (state.OnEnter)
                state.OnEnter(ctx, static_cast<EnterReason>(reason));
            return BML_OK;
        });
    }

    static int BML_CDECL LeavePage(void *userData, BML_ModMenuPageLeaveReason reason) noexcept {
        if (!userData)
            return BML_ERROR_INVALID_PARAMETER;
        auto control = static_cast<Detail::MenuControl *>(userData)->weak_from_this().lock();
        Detail::MenuControl::CallbackScope scope(control);
        if (!scope.Entered())
            return BML_ERROR_NOT_FOUND;
        const auto &state = control->StateRef();
        return Mod::Detail::GuardCallback(state.ContextHandle, [&] {
            const BML::Context ctx =
                Mod::Detail::ContextAccess::Make(state.ContextHandle, state.SlotGeneration);
            if (state.OnLeave)
                state.OnLeave(ctx, static_cast<LeaveReason>(reason));
            return BML_OK;
        });
    }

    static void BML_CDECL ReleaseControl(void *userData) noexcept {
        if (userData)
            static_cast<Detail::MenuControl *>(userData)->OnHostRelease();
    }

    BML::Context m_Context;
};

} // namespace BML::Menu

namespace BML {
using MenuPageHandle = Menu::Handle;
} // namespace BML

inline BML::Menu::View BML::Mod::Context::Menu() const noexcept {
    return BML::Menu::View(*this);
}

#endif // BML_MENU_HPP
