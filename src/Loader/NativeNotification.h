#ifndef BML_NATIVENOTIFICATION_H
#define BML_NATIVENOTIFICATION_H

#include "Loader/NativeMod.h"

class ModContext;

// One immutable payload per lifecycle/frame broadcast (OnProcess/OnRender),
// shared by all native subscribers. Nested broadcasts borrow another frame.
class NativeNotification {
public:
    explicit NativeNotification(ModContext &context);
    ~NativeNotification();
    NativeNotification(const NativeNotification &) = delete;
    NativeNotification &operator=(const NativeNotification &) = delete;
    void Prepare(ModEvent event);
    void Prepare(ModEvent event, CK_RENDER_FLAGS flags);
    int Dispatch(NativeMod &mod) const;
    const char *Name() const noexcept;
    struct Storage;

private:
    ModContext &m_Context;
    Storage *m_Storage;
};
#endif
