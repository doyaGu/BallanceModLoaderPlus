#include "Loader/ModContext.h"
#include "UI/Overlay.h"

#include "BML/ImGui.h"
#include "Loader/ModResourceRegistry.h"
#include "Logging/Logger.h"
#include "UI/Ime/Presentation.h"
#include "UI/OverlayPlatformInput.h"

#include "CKContext.h"

#include "imgui_internal.h"
#include "UI/imgui_impl_ck2.h"
#if BML_RUNTIME_SDL
#include <SDL3/SDL.h>
#include "backends/imgui_impl_sdl3.h"
#else
#include "backends/imgui_impl_win32.h"
#endif

#include <atomic>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Overlay {
namespace {

enum class UiCallKind : uint8_t {
    Ordinary = 0,
    UiDraw = 1,
};

struct UiCallStackEntry {
    UiCallKind Kind = UiCallKind::Ordinary;
    uint64_t Token = 0;
    ModRecord *Owner = nullptr;
    BML_ModContextHandle OwnerContext = 0;
    uint64_t OwnerGeneration = 0;
    uint64_t FrameSequence = 0;
    uint64_t ListenerId = 0;
    bool CanNavigatePage = false;
    ImGuiContext *SavedContext = nullptr;
    bool ClearedContext = false;
};

struct DeferredDrawRecord {
    BML_ImGuiDeferredDrawCallback Callback = nullptr;
    void *UserData = nullptr;
    BML_ImGuiDeferredDrawRelease Release = nullptr;
    std::string OwnerId;
    uint64_t FrameSequence = 0;
    BML::ModResourceRegistry::OwnerLease Lease;
    bool Released = false;
};

struct FrameResourceState {
    uint64_t FrameSequence = 0;
    std::unordered_map<BML_ModContextHandle, BML::ModResourceRegistry::OwnerLease> Contributors;
    std::unordered_set<std::string> ContributorOwnerIds;
    std::vector<std::unique_ptr<DeferredDrawRecord>> DeferredCommands;
    std::unordered_set<const void *> RegisteredRecords;
};

ImGuiContext *g_ImGuiContext = nullptr;
bool g_PlatformInitialized = false;
bool g_RendererInitialized = false;
bool g_DrawDataReady = false;
bool g_NewFrame = false;
std::atomic<int> g_RenderInFlight{0};
std::atomic<bool> g_FrameProductionBlocked{false};

uint64_t g_FrameSequence = 0;
std::atomic<uint64_t> g_NextFrameToken{1};
InputCaptureSnapshot g_PublishedCapture{};

bool g_FrameCorrupted = false;
std::string g_CorruptedOwner;
std::string g_CorruptedReason;
std::string g_LastActiveDrawOwner;

std::shared_ptr<FrameResourceState> g_BuildingFrame;
std::shared_ptr<FrameResourceState> g_PublishedFrame;
FrameResourceState *g_RenderingFrame = nullptr;

thread_local std::vector<UiCallStackEntry> g_UiCallStack;

struct RenderInFlightGuard final {
    RenderInFlightGuard() noexcept { g_RenderInFlight.fetch_add(1, std::memory_order_acq_rel); }
    ~RenderInFlightGuard() { g_RenderInFlight.fetch_sub(1, std::memory_order_acq_rel); }
    RenderInFlightGuard(const RenderInFlightGuard &) = delete;
    RenderInFlightGuard &operator=(const RenderInFlightGuard &) = delete;
};

uint64_t AllocateFrameToken() noexcept {
    uint64_t token = g_NextFrameToken.fetch_add(1, std::memory_order_relaxed);
    if (token == 0)
        token = g_NextFrameToken.fetch_add(1, std::memory_order_relaxed);
    return token;
}

bool HasEnclosingUiDrawOnStack() noexcept {
    for (const UiCallStackEntry &entry : g_UiCallStack) {
        if (entry.Kind == UiCallKind::UiDraw)
            return true;
    }
    return false;
}

void RetireFrameState(std::shared_ptr<FrameResourceState> &slot) noexcept {
    if (!slot)
        return;
    std::shared_ptr<FrameResourceState> retiring = std::move(slot);
    slot.reset();

    for (auto &record : retiring->DeferredCommands) {
        if (!record || !record->Release || record->Released)
            continue;
        record->Released = true;
        try {
            record->Release(record->UserData);
        } catch (...) {
        }
    }
    // Owner leases inside DeferredCommands and Contributors drop here after
    // all Release callbacks have returned.
}

void HostDeferredDrawTrampoline(const ImDrawList *drawList, const ImDrawCmd *cmd) {
    if (!cmd || !g_RenderingFrame)
        return;
    if (g_RenderingFrame->RegisteredRecords.count(cmd->UserCallbackData) == 0)
        return;
    auto *record = static_cast<DeferredDrawRecord *>(cmd->UserCallbackData);
    if (!record || !record->Callback || record->FrameSequence != g_RenderingFrame->FrameSequence)
        return;
    try {
        record->Callback(record->UserData, drawList, cmd);
    } catch (...) {
        if (ModContextLease ctx; ctx && ctx->GetLogger()) {
            ctx->GetLogger()->Error(
                "Exception in deferred ImGui draw callback owned by %s",
                record->OwnerId.empty() ? "<unknown>" : record->OwnerId.c_str());
        }
    }
}

FrameResourceState &EnsureBuildingFrame() {
    if (!g_BuildingFrame || g_BuildingFrame->FrameSequence != g_FrameSequence) {
        g_BuildingFrame = std::make_shared<FrameResourceState>();
        g_BuildingFrame->FrameSequence = g_FrameSequence;
    }
    return *g_BuildingFrame;
}

int RecordContributorLease(ModContext &context, BML_ModContextHandle ownerContext,
                           ModRecord *owner) noexcept {
    if (ownerContext == 0)
        return BML_OK;
    try {
        FrameResourceState &frame = EnsureBuildingFrame();
        if (owner && owner->GetID())
            g_LastActiveDrawOwner = owner->GetID();
        if (frame.Contributors.find(ownerContext) != frame.Contributors.end())
            return BML_OK;

        BML::ModResourceRegistry::OwnerLease lease;
        const int status =
            context.GetModLoader().Resources().TryAcquireOwnerLease(ownerContext, true, lease);
        if (status != BML_OK)
            return status;
        const std::string ownerId = lease.OwnerId();
        frame.Contributors.emplace(ownerContext, std::move(lease));
        if (!ownerId.empty())
            frame.ContributorOwnerIds.insert(ownerId);
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

bool ValidateSubmittedDrawData(ImDrawData *drawData) noexcept {
    if (!drawData || !drawData->Valid)
        return true;

    for (int listIdx = 0; listIdx < drawData->CmdListsCount; ++listIdx) {
        const ImDrawList *cmdList = drawData->CmdLists[listIdx];
        if (!cmdList)
            continue;
        for (int cmdIdx = 0; cmdIdx < cmdList->CmdBuffer.Size; ++cmdIdx) {
            const ImDrawCmd &cmd = cmdList->CmdBuffer[cmdIdx];
            if (!cmd.UserCallback || cmd.UserCallback == ImDrawCallback_ResetRenderState)
                continue;
            if (cmd.UserCallback == &HostDeferredDrawTrampoline && g_BuildingFrame &&
                g_BuildingFrame->RegisteredRecords.count(cmd.UserCallbackData) != 0) {
                const auto *record = static_cast<const DeferredDrawRecord *>(cmd.UserCallbackData);
                if (record && record->FrameSequence == g_FrameSequence)
                    continue;
            }
            if (ModContextLease ctx; ctx && ctx->GetLogger()) {
                ctx->GetLogger()->Error(
                    "Rejected ImGui frame submission containing an unregistered custom draw "
                    "callback (last active owner: %s).",
                    g_LastActiveDrawOwner.empty() ? "<unknown>" : g_LastActiveDrawOwner.c_str());
            }
            return false;
        }
    }
    return true;
}

bool FinalizeAndPublishCurrentFrame() {
    ImGuiContext *context = ImGui::GetCurrentContext();
    if (!context) {
        g_NewFrame = false;
        g_DrawDataReady = false;
        g_PublishedCapture = {};
        RetireFrameState(g_BuildingFrame);
        return false;
    }

    if (g_FrameCorrupted) {
        if (ModContextLease modCtx; modCtx && modCtx->GetLogger()) {
            modCtx->GetLogger()->Error(
                "Discarding corrupted ImGui frame (owner: %s, reason: %s).",
                g_CorruptedOwner.empty() ? "<unknown>" : g_CorruptedOwner.c_str(),
                g_CorruptedReason.empty() ? "unrecoverable state corruption"
                                          : g_CorruptedReason.c_str());
        }
        if (context->FrameCount != 0 && context->FrameCountEnded != context->FrameCount) {
            ImGui::EndFrame();
        }
        g_NewFrame = false;
        g_DrawDataReady = false;
        g_PublishedCapture = {};
        if (ImDrawData *data = ImGui::GetDrawData())
            data->Valid = false;
        RetireFrameState(g_BuildingFrame);
        if (!IsImGuiRenderingInFlight())
            RetireFrameState(g_PublishedFrame);
        return false;
    }

    Ime::Presentation::Draw(context->PlatformImeData);
    ImGui::Render();
    // Render() completes the ImGui frame. Update frame state before any
    // subsequent reset or test automation callback can re-enter.
    g_NewFrame = false;

    ImDrawData *drawData = ImGui::GetDrawData();
    if (!ValidateSubmittedDrawData(drawData)) {
        if (drawData)
            drawData->Valid = false;
        g_DrawDataReady = false;
        g_PublishedCapture = {};
        RetireFrameState(g_BuildingFrame);
        if (!IsImGuiRenderingInFlight())
            RetireFrameState(g_PublishedFrame);
        return false;
    }

    if (!IsImGuiRenderingInFlight())
        RetireFrameState(g_PublishedFrame);
    g_PublishedFrame = std::move(g_BuildingFrame);
    g_BuildingFrame.reset();

    const ImGuiIO &io = context->IO;
    g_PublishedCapture.WantCaptureMouse = io.WantCaptureMouse;
    g_PublishedCapture.WantCaptureKeyboard = io.WantCaptureKeyboard;
    g_DrawDataReady = true;
    return true;
}

} // namespace

ImGuiContext *GetImGuiContext() {
    return g_ImGuiContext;
}

bool IsImGuiReady() {
    return g_RendererInitialized;
}

bool IsImGuiFrameActive() {
    return g_NewFrame;
}

bool IsImGuiRenderingInFlight() noexcept {
    return g_RenderInFlight.load(std::memory_order_acquire) > 0;
}

bool IsFrameProductionBlocked() noexcept {
    return g_FrameProductionBlocked.load(std::memory_order_acquire);
}

void SetFrameProductionBlocked(bool blocked) noexcept {
    g_FrameProductionBlocked.store(blocked, std::memory_order_release);
}

uint64_t GetCurrentFrameSequence() noexcept {
    return g_FrameSequence;
}

InputCaptureSnapshot GetPublishedCaptureSnapshot() noexcept {
    return g_PublishedCapture;
}

void ResetPublishedCaptureSnapshot() noexcept {
    g_PublishedCapture = {};
}

bool IsCurrentFrameCorrupted() noexcept {
    return g_FrameCorrupted;
}

void MarkCurrentFrameCorrupted(std::string_view ownerId, std::string_view reason) noexcept {
    g_FrameCorrupted = true;
    try {
        if (g_CorruptedOwner.empty() && !ownerId.empty())
            g_CorruptedOwner.assign(ownerId);
        if (g_CorruptedReason.empty() && !reason.empty())
            g_CorruptedReason.assign(reason);
    } catch (...) {
    }
}

std::string GetCorruptedFrameOwner() noexcept {
    try {
        return g_CorruptedOwner;
    } catch (...) {
        return {};
    }
}

std::string GetCorruptedFrameReason() noexcept {
    try {
        return g_CorruptedReason;
    } catch (...) {
        return {};
    }
}

ImGuiContextScope::ImGuiContextScope() noexcept
    : m_PreviousContext(ImGui::GetCurrentContext()), m_Active(g_ImGuiContext != nullptr) {
    if (m_Active)
        ImGui::SetCurrentContext(g_ImGuiContext);
}

ImGuiContextScope::~ImGuiContextScope() {
    if (m_Active)
        ImGui::SetCurrentContext(m_PreviousContext);
}

UiDrawCapabilityScope::UiDrawCapabilityScope(const UiDrawCapabilityDesc &desc) noexcept {
    if (!g_NewFrame || !g_ImGuiContext || !g_ImGuiContext->WithinFrameScope || g_FrameCorrupted)
        return;

    const uint64_t token = AllocateFrameToken();
    try {
        UiCallStackEntry entry;
        entry.Kind = UiCallKind::UiDraw;
        entry.Token = token;
        entry.Owner = desc.Owner;
        entry.OwnerContext = desc.OwnerContext;
        entry.OwnerGeneration = desc.OwnerGeneration;
        entry.FrameSequence = g_FrameSequence;
        entry.ListenerId = desc.ListenerId;
        entry.CanNavigatePage = desc.CanNavigatePage;
        g_UiCallStack.push_back(entry);
    } catch (...) {
        return;
    }

    m_PreviousContext = ImGui::GetCurrentContext();
    if (m_PreviousContext != g_ImGuiContext) {
        ImGui::SetCurrentContext(g_ImGuiContext);
        m_ContextChanged = true;
    }
    m_Token = BML_UiFrame{token};
    m_FrameSequence = g_FrameSequence;
    m_Active = true;
}

UiDrawCapabilityScope::~UiDrawCapabilityScope() {
    if (!m_Active)
        return;
    if (!g_UiCallStack.empty())
        g_UiCallStack.pop_back();
    if (m_ContextChanged || ImGui::GetCurrentContext() != m_PreviousContext)
        ImGui::SetCurrentContext(m_PreviousContext);
}

ScopedSuspendUiDraw::ScopedSuspendUiDraw() noexcept {
    const bool hadUiDraw = HasEnclosingUiDrawOnStack();
    try {
        UiCallStackEntry entry;
        entry.Kind = UiCallKind::Ordinary;
        g_UiCallStack.push_back(entry);
        m_Pushed = true;
    } catch (...) {
        return;
    }
    if (hadUiDraw && g_ImGuiContext && ImGui::GetCurrentContext() == g_ImGuiContext) {
        m_SavedContext = g_ImGuiContext;
        ImGui::SetCurrentContext(nullptr);
        m_ClearedContext = true;
    }
}

ScopedSuspendUiDraw::~ScopedSuspendUiDraw() {
    if (m_ClearedContext)
        ImGui::SetCurrentContext(m_SavedContext);
    if (m_Pushed && !g_UiCallStack.empty())
        g_UiCallStack.pop_back();
}

bool EnterOrdinaryCallbackSuspension() noexcept {
    if (!HasEnclosingUiDrawOnStack())
        return false;
    UiCallStackEntry entry;
    entry.Kind = UiCallKind::Ordinary;
    if (g_ImGuiContext && ImGui::GetCurrentContext() == g_ImGuiContext) {
        entry.SavedContext = g_ImGuiContext;
        entry.ClearedContext = true;
    }
    try {
        g_UiCallStack.push_back(entry);
    } catch (...) {
        return false;
    }
    if (entry.ClearedContext)
        ImGui::SetCurrentContext(nullptr);
    return true;
}

void LeaveOrdinaryCallbackSuspension() noexcept {
    if (g_UiCallStack.empty())
        return;
    const UiCallStackEntry entry = g_UiCallStack.back();
    g_UiCallStack.pop_back();
    if (entry.ClearedContext)
        ImGui::SetCurrentContext(entry.SavedContext);
}

int ValidateUiDrawBorrow(ModContext &context,
                         BML_ModContextHandle ownerContext,
                         ModRecord *owner,
                         const BML_UiFrame *explicitFrame,
                         bool recordContributor) noexcept {
    if (!context.IsMainThread())
        return BML_ERROR_WRONG_THREAD;

    const uint64_t ownerGen = owner ? context.GetModLoader().GetModGeneration(owner) : 0;

    if (explicitFrame != nullptr) {
        if (explicitFrame->Token == 0)
            return BML_ERROR_INVALID_HANDLE;

        if (g_UiCallStack.empty())
            return BML_ERROR_INVALID_HANDLE;

        const UiCallStackEntry &top = g_UiCallStack.back();
        if (top.Kind != UiCallKind::UiDraw) {
            // If the explicit token matches an active suspended outer draw capability
            // for this owner, report FROZEN (suspended during nested ordinary event);
            // otherwise it is a stale or cross-listener token -> INVALID_HANDLE.
            for (auto it = g_UiCallStack.rbegin(); it != g_UiCallStack.rend(); ++it) {
                if (it->Kind == UiCallKind::UiDraw && it->Token == explicitFrame->Token &&
                    it->Owner == owner && it->OwnerContext == ownerContext &&
                    it->OwnerGeneration == ownerGen && it->FrameSequence == g_FrameSequence) {
                    return BML_ERROR_FROZEN;
                }
            }
            return BML_ERROR_INVALID_HANDLE;
        }

        if (!g_NewFrame || !g_ImGuiContext || !g_ImGuiContext->WithinFrameScope || g_FrameCorrupted)
            return BML_ERROR_FROZEN;

        if (top.Token != explicitFrame->Token || top.Owner != owner ||
            top.OwnerContext != ownerContext || top.OwnerGeneration != ownerGen ||
            top.FrameSequence != g_FrameSequence) {
            return BML_ERROR_INVALID_HANDLE;
        }

        if (recordContributor) {
            const int leaseStatus = RecordContributorLease(context, ownerContext, owner);
            if (leaseStatus != BML_OK)
                return leaseStatus;
        }
        return BML_OK;
    }

    // Compatibility path without an explicit BML_UiFrame token: verifies game thread,
    // active ImGui frame, innermost call kind == UiDraw, and owner/generation match.
    if (!g_NewFrame || !g_ImGuiContext || !g_ImGuiContext->WithinFrameScope || g_FrameCorrupted)
        return BML_ERROR_FROZEN;

    if (g_UiCallStack.empty() || g_UiCallStack.back().Kind != UiCallKind::UiDraw)
        return BML_ERROR_FROZEN;

    const UiCallStackEntry &top = g_UiCallStack.back();
    if (top.Owner != owner || top.OwnerContext != ownerContext ||
        top.OwnerGeneration != ownerGen || top.FrameSequence != g_FrameSequence) {
        return BML_ERROR_INVALID_HANDLE;
    }

    if (recordContributor) {
        const int leaseStatus = RecordContributorLease(context, ownerContext, owner);
        if (leaseStatus != BML_OK)
            return leaseStatus;
    }
    return BML_OK;
}

bool ValidateActiveUiDrawForScript(ModContext &context,
                                   ModRecord *owner,
                                   BML_ModContextHandle ownerContext) noexcept {
    return ValidateUiDrawBorrow(context, ownerContext, owner, nullptr, true) == BML_OK;
}

int RegisterDeferredDrawCommand(ModContext &context,
                                BML_ModContextHandle ownerContext,
                                ModRecord *owner,
                                BML_UiFrame frame,
                                ImDrawList *drawList,
                                const BML_ImGuiDeferredDrawCommand &command) noexcept {
    if (!drawList || command.StructSize < BML_IMGUI_DEFERRED_DRAW_COMMAND_1_0_SIZE ||
        !command.Callback) {
        return BML_ERROR_INVALID_PARAMETER;
    }

    const int borrowStatus = ValidateUiDrawBorrow(context, ownerContext, owner, &frame, true);
    if (borrowStatus != BML_OK)
        return borrowStatus;

    if (!g_ImGuiContext || drawList->_Data != &g_ImGuiContext->DrawListSharedData)
        return BML_ERROR_INVALID_PARAMETER;

    BML::ModResourceRegistry::OwnerLease lease;
    const int leaseStatus =
        context.GetModLoader().Resources().TryAcquireOwnerLease(ownerContext, false, lease);
    if (leaseStatus != BML_OK)
        return leaseStatus;

    auto &loader = context.GetModLoader();
    if (!loader.OwnerOwnsAddress(lease, reinterpret_cast<const void *>(command.Callback)))
        return BML_ERROR_ACCESS_DENIED;
    if (command.Release &&
        !loader.OwnerOwnsAddress(lease, reinterpret_cast<const void *>(command.Release))) {
        return BML_ERROR_ACCESS_DENIED;
    }

    try {
        FrameResourceState &building = EnsureBuildingFrame();
        auto record = std::make_unique<DeferredDrawRecord>();
        record->Callback = command.Callback;
        record->UserData = command.UserData;
        record->Release = command.Release;
        record->OwnerId = lease.OwnerId();
        record->FrameSequence = g_FrameSequence;
        record->Lease = std::move(lease);

        DeferredDrawRecord *raw = record.get();
        building.RegisteredRecords.insert(raw);
        building.DeferredCommands.push_back(std::move(record));
        if (!raw->OwnerId.empty())
            building.ContributorOwnerIds.insert(raw->OwnerId);

        try {
            ImGuiContextScope scope;
            drawList->AddCallback(&HostDeferredDrawTrampoline, raw);
        } catch (...) {
            building.RegisteredRecords.erase(raw);
            building.DeferredCommands.pop_back();
            return BML_ERROR_FAIL;
        }
        return BML_OK;
    } catch (const std::bad_alloc &) {
        return BML_ERROR_OUT_OF_MEMORY;
    } catch (...) {
        return BML_ERROR_FAIL;
    }
}

bool HasPublishedContributor(std::string_view ownerId) noexcept {
    if (ownerId.empty())
        return false;
    const std::string key(ownerId);
    if (g_PublishedFrame && g_PublishedFrame->ContributorOwnerIds.count(key) != 0)
        return true;
    if (g_BuildingFrame && g_BuildingFrame->ContributorOwnerIds.count(key) != 0)
        return true;
    return false;
}

bool ImGuiDiscardDrawDataForOwner(std::string_view ownerId) {
    if (!HasPublishedContributor(ownerId))
        return true;
    if (IsImGuiRenderingInFlight())
        return false;
    return ImGuiDiscardDrawData();
}

ImGuiContext *ImGuiCreateContext() {
    if (g_ImGuiContext)
        return g_ImGuiContext;

    // Setup Dear ImGui context
    IMGUI_CHECKVERSION();

    ImGuiContext *previousContext = ImGui::GetCurrentContext();
    g_ImGuiContext = ImGui::CreateContext();

    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    ImGui::SetCurrentContext(previousContext);

    g_DrawDataReady = false;
    g_NewFrame = false;
    g_FrameCorrupted = false;
    g_CorruptedOwner.clear();
    g_CorruptedReason.clear();
    g_LastActiveDrawOwner.clear();
    g_PublishedCapture = {};
    g_FrameProductionBlocked.store(false, std::memory_order_release);
    return g_ImGuiContext;
}

bool ImGuiDestroyContext() {
    if (IsImGuiRenderingInFlight())
        return false;

    ImGuiContext *context = g_ImGuiContext;
    if (!context)
        return true;

    if (!ImGuiDiscardDrawData())
        return false;
    if (!ImGuiShutdownRenderer(nullptr))
        return false;
    if (!ImGuiShutdownPlatform(nullptr))
        return false;

    g_ImGuiContext = nullptr;
    g_DrawDataReady = false;
    g_NewFrame = false;
    g_FrameCorrupted = false;
    g_CorruptedOwner.clear();
    g_CorruptedReason.clear();
    g_LastActiveDrawOwner.clear();
    g_PublishedCapture = {};
    g_FrameProductionBlocked.store(false, std::memory_order_release);

    ImGui::DestroyContext(context);
    return true;
}

bool ImGuiInitPlatform(CKContext *context) {
    if (g_PlatformInitialized)
        return true;
    if (!g_ImGuiContext)
        return false;

    ImGuiContextScope scope;

#if BML_RUNTIME_SDL
    auto *window = context ? static_cast<SDL_Window *>(context->GetMainWindow()) : nullptr;
    if (!window || !ImGui_ImplSDL3_InitForOther(window))
        return false;
#else
    void *window = context ? context->GetMainWindow() : nullptr;
    if (!window || !ImGui_ImplWin32_Init(window))
        return false;
#endif
    if (!PlatformInput::Attach(window)) {
#if BML_RUNTIME_SDL
        ImGui_ImplSDL3_Shutdown();
#else
        ImGui_ImplWin32_Shutdown();
#endif
        return false;
    }

    g_PlatformInitialized = true;
    return true;
}

bool ImGuiInitRenderer(CKContext *context) {
    if (g_RendererInitialized) {
        g_FrameProductionBlocked.store(false, std::memory_order_release);
        return true;
    }
    if (!g_ImGuiContext)
        return false;

    ImGuiContextScope scope;

    if (!ImGui_ImplCK2_Init(context))
        return false;

    g_DrawDataReady = false;
    g_PublishedCapture = {};
    g_FrameProductionBlocked.store(false, std::memory_order_release);
    g_RendererInitialized = true;

    return true;
}

bool ImGuiShutdownPlatform(CKContext *context) {
    (void)context;
    if (IsImGuiRenderingInFlight() || g_RendererInitialized)
        return false;
    if (!PlatformInput::Detach())
        return false;
    if (!g_PlatformInitialized)
        return true;

    ImGuiContextScope scope;
#if BML_RUNTIME_SDL
    ImGui_ImplSDL3_Shutdown();
#else
    ImGui_ImplWin32_Shutdown();
#endif
    g_PlatformInitialized = false;
    return true;
}

bool ImGuiShutdownRenderer(CKContext *context) {
    (void)context;
    if (IsImGuiRenderingInFlight())
        return false;
    if (!g_RendererInitialized) {
        g_DrawDataReady = false;
        g_PublishedCapture = {};
        RetireFrameState(g_BuildingFrame);
        RetireFrameState(g_PublishedFrame);
        return true;
    }
    if (!ImGuiDiscardDrawData())
        return false;

    ImGuiContextScope scope;

    ImGui_ImplCK2_Shutdown();

    g_DrawDataReady = false;
    g_PublishedCapture = {};
    g_RendererInitialized = false;
    return true;
}

void ImGuiNewFrame() {
    if (IsFrameProductionBlocked() || IsImGuiRenderingInFlight())
        return;
    if (g_RendererInitialized && !g_NewFrame) {
        g_DrawDataReady = false;
        RetireFrameState(g_BuildingFrame);
        RetireFrameState(g_PublishedFrame);

        // ImGui's counters are the source of truth. If a Virtools manager
        // callback escaped before Render(), finish that old frame before
        // starting the next one instead of hitting imgui.cpp's hard
        // "Forgot to call Render() or EndFrame()" assertion.
        ImGuiContext *context = ImGui::GetCurrentContext();
        if (context && context->FrameCount != 0 &&
            context->FrameCountEnded != context->FrameCount) {
            ImGui::EndFrame();
        }

        // Old draw data has now been discarded and no business callback is
        // active. Fault cleanup may release code/resources used by that data.
        if (ModContextLease modCtx; modCtx)
            modCtx->GetModLoader().ProcessFailedNativeMods();

        PlatformInput::ProcessEvents();
#if BML_RUNTIME_SDL
        ImGui_ImplSDL3_NewFrame();
#else
        ImGui_ImplWin32_NewFrame();
#endif
        ImGui_ImplCK2_NewFrame();
        ImGui::NewFrame();

        ++g_FrameSequence;
        if (g_FrameSequence == 0)
            g_FrameSequence = 1;
        g_FrameCorrupted = false;
        g_CorruptedOwner.clear();
        g_CorruptedReason.clear();
        g_LastActiveDrawOwner.clear();
        g_NewFrame = true;
    }
}

void ImGuiEndFrame() {
    if (g_NewFrame) {
        ImGuiContext *context = ImGui::GetCurrentContext();
        if (context && context->FrameCount != 0 &&
            context->FrameCountEnded != context->FrameCount) {
            ImGui::EndFrame();
        }
        g_NewFrame = false;
        RetireFrameState(g_BuildingFrame);
    }
}

bool ImGuiRender() {
    if (!g_NewFrame)
        return false;
    return FinalizeAndPublishCurrentFrame();
}

bool ImGuiDiscardDrawData() {
    if (IsImGuiRenderingInFlight())
        return false;
    ImGuiContextScope scope;
    if (!scope.IsActive()) {
        g_DrawDataReady = false;
        g_NewFrame = false;
        g_FrameCorrupted = false;
        g_CorruptedOwner.clear();
        g_CorruptedReason.clear();
        g_LastActiveDrawOwner.clear();
        g_PublishedCapture = {};
        RetireFrameState(g_BuildingFrame);
        RetireFrameState(g_PublishedFrame);
        return true;
    }
    ImGuiEndFrame();
    g_DrawDataReady = false;
    g_FrameCorrupted = false;
    g_CorruptedOwner.clear();
    g_CorruptedReason.clear();
    g_LastActiveDrawOwner.clear();
    g_PublishedCapture = {};
    if (ImDrawData *data = ImGui::GetDrawData())
        data->Valid = false;
    RetireFrameState(g_BuildingFrame);
    RetireFrameState(g_PublishedFrame);
    return true;
}

struct RenderingFrameGuard final {
    FrameResourceState *Previous = nullptr;
    explicit RenderingFrameGuard(FrameResourceState *frame) noexcept : Previous(g_RenderingFrame) {
        g_RenderingFrame = frame;
    }
    ~RenderingFrameGuard() { g_RenderingFrame = Previous; }
    RenderingFrameGuard(const RenderingFrameGuard &) = delete;
    RenderingFrameGuard &operator=(const RenderingFrameGuard &) = delete;
};

void ImGuiOnRender() {
    ModContextLease context;
    if (!context)
        return;
    // Custom draw callbacks are module code too. A reentrant Stop may not
    // unload them while the backend is consuming their command list.
    auto invocation = context->GetModLoader().EnterModCall();
    RenderInFlightGuard renderGuard;
    if (g_DrawDataReady && g_RendererInitialized) {
        std::shared_ptr<FrameResourceState> published = g_PublishedFrame;
        RenderingFrameGuard renderingGuard(published.get());
        ImGuiContextScope scope;
        ImGui_ImplCK2_RenderDrawData(ImGui::GetDrawData());
    }
}

ScopedRenderInFlightForTest::ScopedRenderInFlightForTest() noexcept {
    g_RenderInFlight.fetch_add(1, std::memory_order_acq_rel);
}

ScopedRenderInFlightForTest::~ScopedRenderInFlightForTest() {
    g_RenderInFlight.fetch_sub(1, std::memory_order_acq_rel);
}

bool IsPlatformInitializedForTest() noexcept {
    return g_PlatformInitialized;
}

bool HasDrawDataReadyForTest() noexcept {
    return g_DrawDataReady;
}

void SetDrawDataReadyForTest(bool ready) noexcept {
    g_DrawDataReady = ready;
}

bool BeginHeadlessFrameForTest(float width, float height) {
    if (IsFrameProductionBlocked() || IsImGuiRenderingInFlight() || !g_ImGuiContext || g_NewFrame)
        return false;
    g_DrawDataReady = false;
    RetireFrameState(g_BuildingFrame);
    RetireFrameState(g_PublishedFrame);

    ImGuiContextScope scope;
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(width, height);
    io.DeltaTime = 1.0f / 60.0f;
    if (io.Fonts->Fonts.empty())
        io.Fonts->AddFontDefault();
    if (!io.Fonts->IsBuilt()) {
        unsigned char *pixels = nullptr;
        int texWidth = 0;
        int texHeight = 0;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &texWidth, &texHeight);
    }
    ImGui::NewFrame();

    ++g_FrameSequence;
    if (g_FrameSequence == 0)
        g_FrameSequence = 1;
    g_FrameCorrupted = false;
    g_CorruptedOwner.clear();
    g_CorruptedReason.clear();
    g_LastActiveDrawOwner.clear();
    g_NewFrame = true;
    return true;
}

bool RenderHeadlessFrameForTest() {
    if (!g_NewFrame || !g_ImGuiContext)
        return false;
    ImGuiContextScope scope;
    return FinalizeAndPublishCurrentFrame();
}

bool ExecutePublishedDrawCallbacksForTest() {
    if (!g_DrawDataReady || !g_ImGuiContext)
        return false;
    RenderInFlightGuard renderGuard;
    std::shared_ptr<FrameResourceState> published = g_PublishedFrame;
    RenderingFrameGuard renderingGuard(published.get());
    ImGuiContextScope scope;
    ImDrawData *drawData = ImGui::GetDrawData();
    bool executed = false;
    if (drawData && drawData->Valid) {
        executed = true;
        for (int listIdx = 0; listIdx < drawData->CmdListsCount; ++listIdx) {
            const ImDrawList *cmdList = drawData->CmdLists[listIdx];
            if (!cmdList)
                continue;
            for (int cmdIdx = 0; cmdIdx < cmdList->CmdBuffer.Size; ++cmdIdx) {
                const ImDrawCmd &cmd = cmdList->CmdBuffer[cmdIdx];
                if (cmd.UserCallback && cmd.UserCallback != ImDrawCallback_ResetRenderState)
                    cmd.UserCallback(cmdList, &cmd);
            }
        }
    }
    return executed;
}

} // namespace Overlay
