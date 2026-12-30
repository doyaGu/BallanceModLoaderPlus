#include "BehaviorCProbe.h"
#include "BehaviorTransportFixtureApi.h"
#include <BML/Behavior.hpp>
#include <BML/IMod.h>
#include <BML/IBML.h>
#include <BML/ILogger.h>
#include "PlayerProbe.h"

namespace {
using BML::PlayerTest::ProbeReport;

class BehaviorTransportTest final : public IMod {
public:
    explicit BehaviorTransportTest(IBML *bml) : IMod(bml) { AddDependency("BML"); }

    const char *GetID() override { return "BehaviorTransportTest"; }
    const char *GetVersion() override { return "1.0.0"; }
    const char *GetName() override { return GetID(); }
    const char *GetAuthor() override { return "BML"; }
    const char *GetDescription() override { return "Exercises the public Behavior API in CK2"; }
    DECLARE_BML_VERSION;

    void OnLoad() override { ProbeReport::Reset(); }

    void OnProcess() override {
        if (!ProbeReport::Started() || ProbeReport::Reported())
            return;
        if (++m_Frames > 180) {
            ProbeReport::Fail("timeout");
            return;
        }
        BML::Context ctx(this);
        auto *level = m_BML->GetCKContext()->GetCurrentLevel();
        auto owner = level ? ctx.Reference(level->GetID()).ValueOr({}) : BML_ObjectRef{};
        if (!ctx.Handle() || !owner.Domain) {
            ProbeReport::Fail("context");
            return;
        }
        const char *result = Step(ctx, ctx.Behavior().WithOwner(owner), owner);
        if (!result)
            return;
        GetLogger()->Info("BehaviorTransportTest: %s", result);
        if (std::string_view(result) == "complete")
            ProbeReport::Pass(result);
        else
            ProbeReport::Fail(result);
    }

private:
    int m_Frames = 0;
    BML::Outputs m_First;
    BML::Task m_Run;
    BML::Instance m_ObjectProbe;
    BML::Outputs m_Created;
    BML_ObjectRef m_Object{};
    int m_DeleteFrame = 0;

    const char *Step(BML::Context ctx, BML::BehaviorService api, BML_ObjectRef owner) {
        const auto guid = BML_BEHAVIOR_TRANSPORT_FIXTURE_GUID;
        BML::Guid type{guid.d1, guid.d2};
        if (m_Frames == 1) {
            BML_BehaviorCProbeResult report{sizeof report};
            auto rc = BML_TestBehaviorFromC(reinterpret_cast<uintptr_t>(static_cast<IMod *>(this)),
                                             ctx.Resolve(owner).ValueOr(0), type, &report);
            GetLogger()->Info("Behavior C interface: checks=%u code=%d", report.Checks, rc);
            if (rc != BML_OK || report.Checks != BML_BEHAVIOR_C_PROBE_ALL)
                return "c-api";

            auto values = api.Call(BML::Block(type).Target(owner));
            if (!values || !values->IsActive("Done") || values->IsActive("Deleted") ||
                values->Out("missing") || !values->Get<bool>("Bool").ValueOr(false) ||
                values->Get<int>(1).ValueOr(0) != 42 || values->Get<float>(2).ValueOr(0) != 1.5f ||
                values->Get<std::string>("Text").ValueOr("") != "transport" ||
                values->Get<int>("Number").Code() != BML_ERROR_AMBIGUOUS ||
                values->Get<int>(2).Code() != BML_ERROR_TYPE_MISMATCH ||
                !values->Get<BML_Vec2>("Vec2") || !values->Get<BML_Vec3>("Vector") ||
                !values->Get<BML_Rect>("Rect"))
                return "snapshot";
            auto uv = values->Get<BML_Vec2>("Vec2").ValueOr({});
            auto vector = values->Get<BML_Vec3>("Vector").ValueOr({});
            auto rectangle = values->Get<BML_Rect>("Rect").ValueOr({});
            if (uv.x != 4 || uv.y != 5 || vector.x != 1 || vector.y != 2 || vector.z != 3 ||
                rectangle.left != 1 || rectangle.top != 2 || rectangle.right != 3 || rectangle.bottom != 4)
                return "vector-values";
            auto target = values->Get<BML_ObjectRef>("Target");
            if (!target || !ctx.Resolve(*target) || ctx.Resolve(*target).ValueOr(0) != ctx.Resolve(owner).ValueOr(0))
                return "object-ref";
            m_First = values.Take();
            auto echoed = api.Call(BML::Block(type).Entry("Echo Number").Pin(1, 123));
            if (!echoed || echoed->Get<int>(1).ValueOr(0) != 123)
                return "echo";
            auto extended = api.Call(BML::Block(type).Setting("Extended Layout", true)
                .Refresh().Pin("Dynamic Value", 53).Entry("Dynamic Run"));
            if (!extended || !extended->IsActive("Dynamic Done") ||
                extended->Get<int>("Dynamic Value").ValueOr(0) != 53)
                return "refresh";
            auto delayed = BML::Block(type).Setting("Retry", true);
            if (api.Call(delayed).Code() != BML_ERROR_REQUIRES_CONTINUATION)
                return "continuation";
            auto run = api.Start(delayed);
            if (!run || run->IsFinished() || run->GetResult())
                return "start";
            m_Run = run.Take();
            auto probe = api.Spawn(BML::Block(type).Target(owner));
            if (!probe)
                return "object-spawn";
            m_ObjectProbe = probe.Take();
            auto binding = m_ObjectProbe.OnOutput([this](const BML::Outputs &out) {
                if (out.IsActive("Deleted"))
                    m_DeleteFrame = m_Frames;
                else if (out.IsActive("Done"))
                    m_Created = out;
            });
            if (!binding || !m_ObjectProbe.Activate("Make Object"))
                return "object-create";
            return nullptr;
        }
        if (!m_Object.Domain) {
            auto object = m_Created.Get<BML_ObjectRef>("Object");
            if (!object)
                return nullptr;
            if (!ctx.Resolve(*object) || !m_ObjectProbe.Activate("Delete Object"))
                return "object-delete";
            m_Object = *object;
            return nullptr;
        }
        // The block queues destruction during CK execution. Wait through
        // the next engine deletion pass before checking the old reference.
        if (!m_DeleteFrame || m_Frames <= m_DeleteFrame + 1 || !m_Run.IsFinished())
            return nullptr;
        if (ctx.Resolve(m_Object))
            return "retired-object";
        if (!m_ObjectProbe.Close())
            return "object-close";
        if (!m_Created.IsActive("Done") || m_Created.Get<int>(1).ValueOr(0) != 42)
            return "object-snapshot";
        auto outputs = m_Run.GetResult();
        if (!outputs || !outputs->IsActive("Done") || !m_Run.Cancel() || !m_Run.GetResult() ||
            m_First.Get<int>(1).ValueOr(0) != 42)
            return "terminal";
        return "complete";
    }
};
} // namespace

BML_PLAYER_PROBE_EXPORTS()

BML_MOD_ENTRY(IMod *) BMLEntry(IBML *bml) {
    return new BehaviorTransportTest(bml);
}

BML_MOD_ENTRY(void) BMLExit(IMod *mod) {
    delete mod;
}
