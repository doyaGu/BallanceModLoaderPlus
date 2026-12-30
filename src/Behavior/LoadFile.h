#pragma once
#include "Behavior/Detached.h"

namespace BML::NamedBlocks {
// The 0.3.x runtime shares CK's data search paths between the game and Mods.
// Check the same lookup as Object Load, but preserve its original file name
// for notifications and relative resource lookups.
inline int ResolveLoadFile(Owner, const char *path, std::string &file) {
    ModContextLease host;
    if (!host || !host->GetPathManager())
        return BML_ERROR_UNAVAILABLE;
    if (!path || !*path)
        return BML_ERROR_INVALID_PARAMETER;
    auto native = NativeText(path);
    XString resolved(native.c_str());
    if (native.empty() ||
        host->GetPathManager()->ResolveFileName(resolved, DATA_PATH_IDX, -1) != CK_OK)
        return BML_ERROR_RESOURCE_NOT_FOUND;
    file = path;
    return BML_OK;
}
} // namespace BML::NamedBlocks
