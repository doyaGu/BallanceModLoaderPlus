#pragma once

#include <BML/Mod.hpp>

class TravelMode;

namespace TravelCommand {
void Register(const BML::Context &ctx, TravelMode &mod);
}
