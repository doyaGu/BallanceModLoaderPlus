#pragma once

#include <BML/Mod.hpp>

class DebugUtilities;

namespace DebugCommands {
void Register(const BML::Context &ctx, DebugUtilities &mod);
}
