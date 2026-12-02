#include <BML/Mod.hpp>
#include <BML/Gui.hpp>
#include <BML/Bui/ImGui.hpp>
#include <BML/Behavior.hpp>
#include <BML/Engine.hpp>
#include <BML/ImGui.hpp>
#include <BML/Imc.hpp>

namespace {

struct ProbeImcClient final : public BML::Imc::ClientBase<1> {
    static constexpr BML::Imc::RouteBinding kRoutes[1] = {
        {BML::Imc::RouteKind::Topic, "phase2.coexistence.topic"},
    };
    ProbeImcClient() noexcept : BML::Imc::ClientBase<1>(kRoutes) {}
};

class CoexistenceWindow final : public BML::Bui::Window {
public:
    explicit CoexistenceWindow(const BML::Context &ctx)
        : BML::Bui::Window(ctx, "phase2.coexistence") {}

    void OnDraw() override {}
};

class LegacyAliasedWindow final : public Bui::Window {
public:
    explicit LegacyAliasedWindow(const BML::Context &ctx)
        : Bui::Window(ctx, "phase2.coexistence.alias") {}

    void OnDraw() override {}
};

class Phase2CoexistenceMod final : public BML::Mod::Instance {
public:
    void OnLoad(const BML::Context &ctx) override {
        auto session = BML::Behavior::Session::Open(ctx);
        (void)session;
        auto imguiCtx = BML::ImGui::BorrowContext(ctx);
        (void)imguiCtx;
        BML::Engine::ObjectRef<CKObject> objRef{};
        (void)objRef;
        ProbeImcClient imcClient;
        (void)imcClient;
        BML::Gui::Element legacyElement(ctx, "phase2.legacy.gui");
        (void)legacyElement;
        CoexistenceWindow w1(ctx);
        LegacyAliasedWindow w2(ctx);
        (void)w1;
        (void)w2;
    }
};

} // namespace

BML_DEFINE_MOD(Phase2CoexistenceMod, {
    .Id = "phase2.coexistence",
    .Name = "Phase 2 Coexistence Compile Gate",
    .Version = "1.0.0",
    .Author = "BML",
})
