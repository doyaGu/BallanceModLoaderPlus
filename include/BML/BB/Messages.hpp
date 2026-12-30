#pragma once
#include <BML/BB/Messages.h>
#include <BML/BB/Recipe.hpp>
#ifdef SendMessage
#undef SendMessage
#endif

namespace BML::BB {
inline TypedBehavior<void> SendMessage(std::string_view message, BML_ObjectRef receiver) {
    return BehaviorDetail::Action([&](auto *api, auto *out) -> int {
        if (!Detail::IsText(message))
            return BML_ERROR_INVALID_PARAMETER;
        return BML_BBSendMessage(api, std::string(message).c_str(), receiver, out);
    });
}
} // namespace BML::BB
