#include "BML/DataShare.hpp"

#include <cstdint>
#include <span>
#include <utility>

int BML_TestDataShareCppFacade() {
    const char value[] = "value";
    BML::DataShare::Store store("cpp-facade");
    BML::DataShare::Store copy = store;
    BML::DataShare::Store moved = std::move(copy);
    if (!moved.Set("key", value, sizeof(value)))
        return 0;

    return moved.Has("key") ? 1 : 0;
}

int BML_TestDataShareContextView(const BML::Mod::Context &ctx) {
    auto share = ctx.DataShare("cpp-facade");
    if (!share.SetString("key", "value"))
        return 0;
    auto got = share.GetString("key");
    return got && got.Value() == "value" ? 1 : 0;
}
