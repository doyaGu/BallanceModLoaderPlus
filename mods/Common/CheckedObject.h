#pragma once

#include <BML/Types.h>

// Keep CK_ID separate from the opaque interface reference. A recycled id
// must still match the original domain, slot and generation before borrowing.
template <class T>
class CheckedObject {
public:
    CheckedObject() = default;

    template <class Session>
    CheckedObject(const Session &session, T *value) {
        if (value) {
            m_Id = value->GetID();
            auto ref = session.Reference(m_Id);
            if (ref)
                m_Reference = ref.Value();
        }
    }

    template <class Session, class Context>
    T *Get(const Session &session, Context *context) const {
        if (!context || !m_Reference.Domain)
            return nullptr;
        auto ref = session.Reference(m_Id);
        if (!ref || ref.Value().Domain != m_Reference.Domain ||
            ref.Value().Slot != m_Reference.Slot || ref.Value().Generation != m_Reference.Generation)
            return nullptr;
        return static_cast<T *>(context->GetObject(m_Id));
    }

private:
    uint32_t m_Id = 0;
    BML_ObjectRef m_Reference{};
};
