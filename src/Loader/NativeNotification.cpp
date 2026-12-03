#include "Loader/NativeNotification.h"
#include "Loader/ModContext.h"
#include <cassert>

struct NativeNotification::Storage {
    enum Kind {
        None,
        Process,
        Render,
    } Type = None;

    BML_RenderEvent RenderValue{};
};

namespace {
struct Pool {
    std::vector<std::unique_ptr<NativeNotification::Storage>> Frames;
    size_t Depth = 0;

    NativeNotification::Storage *Acquire() {
        if (Depth == Frames.size())
            Frames.push_back(std::make_unique<NativeNotification::Storage>());
        auto *frame = Frames[Depth++].get();
        frame->Type = NativeNotification::Storage::None;
        return frame;
    }
};

thread_local Pool s_Pool;
} // namespace

NativeNotification::NativeNotification(ModContext &context)
    : m_Context(context), m_Storage(s_Pool.Acquire()) {}

NativeNotification::~NativeNotification() {
    assert(s_Pool.Depth);
    --s_Pool.Depth;
}

void NativeNotification::Prepare(ModEvent event) {
    if (event == ModEvent::OnProcess)
        m_Storage->Type = Storage::Process;
}

void NativeNotification::Prepare(ModEvent event, CK_RENDER_FLAGS flags) {
    if (event == ModEvent::OnRender) {
        m_Storage->Type = Storage::Render;
        m_Storage->RenderValue = {sizeof(BML_RenderEvent), static_cast<uint32_t>(flags)};
    }
}

int NativeNotification::Dispatch(NativeMod &mod) const {
    const auto &c = mod.Callbacks();
    const auto &s = *m_Storage;
    void *p = mod.Instance();
    const auto h = mod.Context();
    if (!p)
        return BML_OK;
    switch (s.Type) {
    case Storage::Process:
        return c.OnProcess ? c.OnProcess(p, h) : BML_OK;
    case Storage::Render:
        return c.OnRender ? c.OnRender(p, h, &s.RenderValue) : BML_OK;
    default:
        return BML_OK;
    }
}

const char *NativeNotification::Name() const noexcept {
    static constexpr const char *names[] = {"none", "OnProcess", "OnRender"};
    return names[m_Storage->Type];
}
