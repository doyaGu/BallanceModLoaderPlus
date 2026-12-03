#include "BML/Abi.h"
#include "BML/Mod.h"
#include "Platform/ModAbi.h"
#include "Platform/Module.h"
#include "StringUtils.h"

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
    const BML_ModInterface *table = nullptr;
    if (!query || query(BML_NATIVE_MOD_MAJOR, &table) != BML_OK || !table ||
        table->Header.MajorVersion != BML_NATIVE_MOD_MAJOR)
        return 3;
    return 0;
}
