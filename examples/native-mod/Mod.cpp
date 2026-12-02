#include <BML/Mod.hpp>
#include <chrono>
using namespace std::chrono_literals;

// The common authoring surface needs only Mod.hpp and the core BML::BML target.
class MyMod final : public BML::Mod::Instance {
public:
    void OnLoad(const BML::Context &ctx) override {
        m_Enabled = ctx.Config().Bool("General", "Enabled", true, "Enable the example");
        m_Message = ctx.Config().String("General", "Message", "Hello from BML+");

        if (auto res = ctx.Commands().Register("native-example", "Print the configured message",
                [this](const BML::Command::Call &call) {
                    call.ReplyRaw(m_Message.Get());
                }); !res) {
            ctx.Log().Warn(res.Error().Text());
        }

        if (auto res = ctx.Timers().After(1s, [ctx] {
                ctx.Log().Info("Press F3 or run native-example in the console");
            }); !res) {
            ctx.Log().Warn(res.Error().Text());
        }

        if (auto res = ctx.Events().OnStartLevel([this, ctx] {
                ctx.HUD().ShowMessage(m_Message.Get());
            }); !res) {
            ctx.Log().Warn(res.Error().Text());
        }
    }

    void OnProcess(const BML::Context &ctx) override {
        if (m_Enabled.Get() && ctx.Input().IsKeyPressed(BML::Key::F3))
            ctx.Log().Info(m_Message.Get());
    }

private:
    BML::Config::Bool m_Enabled;
    BML::Config::String m_Message;
};

BML_DEFINE_MOD(MyMod, {
    .Id = "example.friendly",
    .Name = "Native example",
    .Version = "1.0.0",
    .Author = "BML",
    .Description = "Config, command, timer, event and input",
    .MinimumLoaderVersion = BML_VERSION,
})
