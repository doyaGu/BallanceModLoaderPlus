#include "Api/InteropApi.h"
#include "Api/ModApi.h"
#include "UI/BuiHost.h"
#include "UI/Overlay.h"
#include "imgui_internal.h"

namespace BML::Api {
namespace {
int BML_CDECL Context(BML_ModContextHandle h, void **out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = nullptr;
    return WithModContext(h, [&](ModContext &ctx, ModRecord &) {
        *out = ctx.GetCKContext();
        return *out ? BML_OK : BML_ERROR_UNAVAILABLE;
    });
}

int BML_CDECL Reference(BML_ModContextHandle h, const void *object, BML_ObjectRef *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = {};
    return WithModContext(h, [&](ModContext &ctx, ModRecord &) {
        *out =
            ctx.ObjectRefs().Issue(const_cast<CKObject *>(static_cast<const CKObject *>(object)));
        return !object || out->Domain ? BML_OK : BML_ERROR_OBJECT_INVALID;
    });
}

int BML_CDECL Object(BML_ModContextHandle h, BML_ObjectRef object, uint32_t expectedClass,
                     void **out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = nullptr;
    return WithModContext(h, [&](ModContext &ctx, ModRecord &) {
        auto *value = ctx.ObjectRefs().Resolve(object);
        if (!value ||
            !CKIsChildClassOf(value->GetClassID(), static_cast<CK_CLASSID>(expectedClass)))
            return BML_ERROR_OBJECT_INVALID;
        *out = value;
        return BML_OK;
    });
}

int BML_CDECL SetCameraFovOverride(BML_ModContextHandle h, BML_ObjectRef camera,
                                   float fov, float restoreFov) {
    return WithModContext(h, [&](ModContext &ctx, ModRecord &owner) {
        return ctx.SetCameraFovOverride(h, owner.GetID(), camera, fov, restoreFov);
    });
}

int BML_CDECL ClearCameraFovOverride(BML_ModContextHandle h, BML_ObjectRef camera) {
    return WithModContext(h, [&](ModContext &ctx, ModRecord &) {
        ctx.ClearCameraFovOverride(h, camera);
        return BML_OK;
    });
}

int BorrowImGuiContextImpl(BML_ModContextHandle h, const BML_UiFrame *explicitFrame, void **out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = nullptr;
    return WithModContext(h, [&](ModContext &ctx, ModRecord &owner) {
        const int guard = Overlay::ValidateUiDrawBorrow(ctx, h, &owner, explicitFrame, true);
        if (guard != BML_OK)
            return guard;
        auto *imgui = Overlay::GetImGuiContext();
        if (!imgui)
            return BML_ERROR_UNAVAILABLE;
        *out = imgui;
        return BML_OK;
    });
}

int BML_CDECL ImGuiContext(BML_ModContextHandle h, void **out) {
    return BorrowImGuiContextImpl(h, nullptr, out);
}

int BML_CDECL ImGuiContextForFrame(BML_ModContextHandle h, BML_UiFrame frame, void **out) {
    return BorrowImGuiContextImpl(h, &frame, out);
}

int AddButtonImageImpl(BML_ModContextHandle h, const BML_UiFrame *explicitFrame, void *drawList,
                       BML_Vec2 position, uint32_t kind, int32_t state, const char *text,
                       BML_Vec2 alignment) {
    if (!drawList || !text || kind > static_cast<uint32_t>(BuiHost::BUTTON_MINUS))
        return BML_ERROR_INVALID_PARAMETER;
    return WithModContext(h, [&](ModContext &ctx, ModRecord &owner) {
        const int guard = Overlay::ValidateUiDrawBorrow(ctx, h, &owner, explicitFrame, true);
        if (guard != BML_OK)
            return guard;
        auto *context = Overlay::GetImGuiContext();
        if (!context || !context->WithinFrameScope)
            return BML_ERROR_FROZEN;
        Overlay::ImGuiContextScope scope;
        auto *list = static_cast<ImDrawList *>(drawList);
        if (list->_Data != &context->DrawListSharedData)
            return BML_ERROR_INVALID_PARAMETER;
        BuiHost::AddButtonImage(list, {position.x, position.y},
                                static_cast<BuiHost::ButtonType>(kind), state, text,
                                {alignment.x, alignment.y});
        return BML_OK;
    });
}

int BML_CDECL Image(BML_ModContextHandle h, void *drawList, BML_Vec2 position, uint32_t kind,
                    int32_t state, const char *text, BML_Vec2 alignment) {
    return AddButtonImageImpl(h, nullptr, drawList, position, kind, state, text, alignment);
}

int BML_CDECL ImageForFrame(BML_ModContextHandle h, BML_UiFrame frame, void *drawList,
                            BML_Vec2 position, uint32_t kind, int32_t state, const char *text,
                            BML_Vec2 alignment) {
    return AddButtonImageImpl(h, &frame, drawList, position, kind, state, text, alignment);
}

int BML_CDECL AddDeferredDrawCommand(BML_ModContextHandle h, BML_UiFrame frame, void *drawList,
                                     const BML_ImGuiDeferredDrawCommand *command) {
    if (!drawList || !command)
        return BML_ERROR_INVALID_PARAMETER;
    return WithModContext(h, [&](ModContext &ctx, ModRecord &owner) {
        return Overlay::RegisterDeferredDrawCommand(ctx, h, &owner, frame,
                                                    static_cast<ImDrawList *>(drawList), *command);
    });
}

const BML_EngineInterface engine{
    BML_IFACE_HEADER(BML_EngineInterface, BML_ENGINE_INTERFACE_ID, BML_ENGINE_INTERFACE_MAJOR,
                     BML_ENGINE_INTERFACE_MINOR),
    Context, Reference, Object, SetCameraFovOverride, ClearCameraFovOverride};
const BML_ImGuiInterface imgui{
    BML_IFACE_HEADER(BML_ImGuiInterface, BML_IMGUI_INTERFACE_ID, BML_IMGUI_INTERFACE_MAJOR,
                     BML_IMGUI_INTERFACE_MINOR),
    ImGuiContext,
    Image,
    ImGuiContextForFrame,
    ImageForFrame,
    AddDeferredDrawCommand};
} // namespace

const BML_EngineInterface &EngineInterface() {
    return engine;
}

const BML_ImGuiInterface &ImGuiInterface() {
    return imgui;
}
} // namespace BML::Api
