#include "BML/Abi.h"
#if BML_NATIVE_MOD_MAJOR == 1
#include "LegacyModAbi.h"
using FixtureInterface = BML_ModInterface;
using FixtureCallbacks = BML_ModCallbacks;
constexpr const char *ExpectedId = "bml.mod";
#elif BML_NATIVE_MOD_MAJOR == 2
#include "BML/Mod.h"
using FixtureInterface = BML_ModInterfaceV2;
using FixtureCallbacks = BML_ModCallbacksV2;
constexpr const char *ExpectedId = "bml.mod.v2";
#else
#error Unsupported host ABI major
#endif
#include "Platform/ModAbi.h"
#include "Platform/Module.h"
#include "StringUtils.h"

#include <cstring>
#include <iostream>

int main(int argc, char **argv) {
    if (argc != 2)
        return 1;
    std::string error;
    auto module = BML::Platform::OpenNativeMod(utils::Utf8ToUtf16(argv[1]), error);
    if (!module) {
        std::cerr << error << '\n';
        return 2;
    }
    auto query = reinterpret_cast<decltype(&BML_GetModInterface)>(
        BML::Platform::ModuleSymbol(module, "BML_GetModInterface"));
    const FixtureInterface *table = nullptr;
    if (!query || query(BML_NATIVE_MOD_MAJOR, &table) != BML_OK || !table ||
        table->Header.MajorVersion != BML_NATIVE_MOD_MAJOR ||
        table->Header.StructSize != sizeof(FixtureInterface) ||
        !table->Header.InterfaceId || std::strcmp(table->Header.InterfaceId, ExpectedId) != 0 ||
        !table->Callbacks || table->Callbacks->StructSize != sizeof(FixtureCallbacks))
        return 3;
    const uint16_t otherMajor = BML_NATIVE_MOD_MAJOR == 1 ? 2 : 1;
    if (query(otherMajor, &table) != BML_ERROR_VERSION_MISMATCH || table)
        return 4;
    return 0;
}
