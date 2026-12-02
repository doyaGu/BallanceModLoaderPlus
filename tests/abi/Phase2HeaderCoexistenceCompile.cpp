#include <BML/Mod.hpp>
#include <BML/Gui.h>
#include <BML/ModMenu.hpp>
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
        BML_GuiElementInfo guiInfo = BML_GUI_ELEMENT_INFO_INIT;
        (void)guiInfo;
        CoexistenceWindow w1(ctx);
        (void)w1;
    }
};

} // namespace

BML_DEFINE_MOD(Phase2CoexistenceMod, {
    .Id = "phase2.coexistence",
    .Name = "Phase 2 Coexistence Compile Gate",
    .Version = "1.0.0",
    .Author = "BML",
})
