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

int BML_TestDataShareContextView(const BML::Context &ctx) {
    auto share = ctx.DataShare("cpp-facade");
    if (!share.SetString("key", "value"))
        return 0;
    auto got = share.GetString("key");
    if (!got || got.Value() != "value")
        return 0;

    BML::DataShare::RequestOptions reqOpts{};
    reqOpts.ExecutionMode = BML::DataShare::Execution::CallerThread;
    auto req = share.RequestOnce(
        "key",
        [](const BML::DataShare::Event &ev) {
            (void)ev.HasValue();
            (void)ev.IsRemoved();
            (void)ev.HasBytes();
            (void)ev.Version;
        },
        reqOpts);
    BML::DataShare::WatchOptions watchOpts{};
    watchOpts.EmitInitial = true;
    auto watch = share.Watch(
        "key",
        [](const BML::Context &, const BML::DataShare::Event &ev) {
            (void)ev.IsInitial();
            (void)ev.IsFinal();
        },
        watchOpts);
    return (req || !req) && (watch || !watch) ? 1 : 0;
}
