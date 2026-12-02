#include <BML/Mod.hpp>

class HelloMod final : public BML::Mod::Instance {
public:
    void OnLoad(const BML::Context &ctx) override {
        if (auto res = ctx.Commands().Register(
                {.Name = "hello", .Description = "Print a greeting: hello [name]"},
                [](const BML::Command::Call &call) {
                    const std::string target(call.Args().empty() ? "world" : call.Arg(0));
                    const auto message = "\x1b[36mHello, " + target + "!\x1b[0m";
                    if (!call.TryReply(message))
                        throw BML::ResultError(BML_ERROR_FAIL, "Failed to write greeting");
                },
                [](const BML::Command::CompleteContext &complete) {
                    if (complete.Args().size() != 1)
                        return;
                    for (const char *name : {"world", "Ballance", "BML"})
                        (void)complete.AddCandidate(name);
                });
            !res) {
            ctx.Log().Warn(res.Error().Text());
        }
        ctx.Log().Info("HelloMod loaded");
        ctx.HUD().ShowMessage("\x1b[32mHelloMod loaded. Type 'hello' in command bar.\x1b[0m");
    }
};

BML_DEFINE_MOD(HelloMod, {
    .Id = "HelloMod",
    .Name = "Hello Mod",
    .Version = "1.0.0",
    .Author = "Template",
    .Description = "Minimal example mod for BML+",
    .MinimumLoaderVersion = BML_VERSION,
    .Dependencies = {{"BML"}},
})
