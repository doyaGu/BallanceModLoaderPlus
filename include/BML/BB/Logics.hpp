#pragma once
#include <BML/BB/Logics.h>
#include <BML/Behavior.hpp>

namespace BML::BB {
inline TypedBehavior<float> PerSecond(float rate) {
    return Block(BML_BBPerSecondGuid()).Pin(0, rate).Returns<float>(0);
}
} // namespace BML::BB
