#include "BML/Mod.h"

#include <cstdio>

namespace {
struct ConstructorMarker {
    ConstructorMarker() {
        if (auto *file = std::fopen("gate-a-constructors.txt", "ab")) {
            std::fputs(FIXTURE_NAME "\n", file);
            std::fclose(file);
        }
    }
} marker;

int BML_CDECL Create(BML_ModContextHandle, void **instance) {
    *instance = &marker;
    return BML_OK;
}
void BML_CDECL Destroy(void *) {}
const BML_ModDefinition definition{sizeof(BML_ModDefinition), FIXTURE_NAME, FIXTURE_NAME,
                                    "1.0.0", "BML", "Gate A constructor probe", BML_VERSION};
const BML_ModCallbacks callbacks{sizeof(BML_ModCallbacks)};
const BML_ModInterface api{BML_IFACE_HEADER(BML_ModInterface, BML_MOD_INTERFACE_ID, FIXTURE_MAJOR, 0),
                           &definition, &callbacks, Create, Destroy};
}

BML_MOD_ENTRY(int) BML_GetModInterface(uint16_t major, const BML_ModInterface **out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = major == FIXTURE_MAJOR ? &api : nullptr;
    return *out ? BML_OK : BML_ERROR_VERSION_MISMATCH;
}
