#if FIXTURE_MAJOR == 1
#include "LegacyModAbi.h"
using FixtureInterface = BML_ModInterface;
using FixtureCallbacks = BML_ModCallbacks;
#elif FIXTURE_MAJOR == 2
#include "BML/Mod.h"
using FixtureInterface = BML_ModInterfaceV2;
using FixtureCallbacks = BML_ModCallbacksV2;
#else
#error Unsupported fixture ABI major
#endif

#include <cstdio>

namespace {
static_assert(BML_MOD_INTERFACE_MAJOR == FIXTURE_MAJOR);
static_assert(sizeof(FixtureCallbacks) == (FIXTURE_MAJOR == 1 ? 13u : 5u) * sizeof(void *));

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
const FixtureCallbacks callbacks{sizeof(FixtureCallbacks)};
const FixtureInterface api{
    BML_IFACE_HEADER(FixtureInterface, BML_MOD_INTERFACE_ID, BML_MOD_INTERFACE_MAJOR, 0),
    &definition, &callbacks, Create, Destroy,
};
}

BML_MOD_ENTRY(int) BML_GetModInterface(uint16_t major, const FixtureInterface **out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = major == BML_MOD_INTERFACE_MAJOR ? &api : nullptr;
    return *out ? BML_OK : BML_ERROR_VERSION_MISMATCH;
}
