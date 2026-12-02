#include <BML/Mod.hpp>
#include <BML/Engine.hpp>
#include <cstdio>
#include <BML/Time.hpp>

#include "smoke_native_imc.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace {

namespace Smoke = BML::Imc::Generated::Smoke::Native;

bool IsNull(BML_ObjectRef reference) {
    return reference.Domain == 0 && reference.Slot == 0 && reference.Generation == 0;
}

bool IsOkOrUnavailable(int status) {
    return status == BML_OK || status == BML_ERROR_UNAVAILABLE;
}

class BMLNativeImcSmoke final : public BML::Mod::Instance {
public:
    static BML::Mod::Definition Define(){
        return {"BMLNativeImcSmoke","BML Native IMC Smoke","1.0.0","BML","Validates BML native IMC interfaces in Player",BML_VERSION,{{"BML","",false},{"BMLNativeOptionalDependencySmoke","",true}}};
    }
    void OnLoad(const BML::Mod::Context &context) override {
        m_Context=context;
        (void)m_Context.Events().OnExitGame([this] {
            Log("BML native IMC smoke exit callback: received=true passed=%s",
                              Text(m_Passed));
        });
        m_StateClockPassed = CheckStateAndClock();
        m_UiPassed = CheckUi();
        m_SpeedrunPassed = CheckSpeedrun();
        m_ImcPassed = CheckImc();
    }

    void OnProcess(const BML::Mod::Context &context) override {
        if (m_ExitRequested)
            return;

        if (++m_ProcessCount != 30)
            return;

        const bool scene = CheckScene();
        const bool gameplay = CheckGameplay();
        const bool imc = m_ImcPassed && CheckImcNotice();
        Log(
            "BML native IMC smoke: state_clock=%s scene=%s gameplay=%s ui=%s speedrun=%s imc=%s",
            Text(m_StateClockPassed), Text(scene), Text(gameplay), Text(m_UiPassed),
            Text(m_SpeedrunPassed), Text(imc));
        m_Passed = m_StateClockPassed && scene && gameplay && m_UiPassed &&
                   m_SpeedrunPassed && imc;

        Log("BML native IMC smoke requesting exit");
        m_ExitRequested = true;
        (void)m_Context.Gameplay().ExitGame();
    }

    void OnUnload(const BML::Mod::Context &context) override {
        (void)m_ImcNotices.Close();
        (void)m_ImcClient.Close();
        (void)m_ImcProvider.Close();
        Log("BML native IMC smoke unloaded");
    }

private:
    BML::Mod::Context m_Context;
    void Log(const char *message) { m_Context.Log().Info(message); }
    template <class... Args>
        requires (sizeof...(Args) > 0)
    void Log(const char *format, Args... args) {
        char text[2048];
        std::snprintf(text, sizeof text, format, args...);
        m_Context.Log().Info(text);
    }
    static const char *Text(bool value) { return value ? "true" : "false"; }

    bool CheckStateAndClock() {
        auto clock = m_Context.Time().Clock();
        auto cheatEnabled = m_Context.Gameplay().CheatEnabled();
        if (!clock || !cheatEnabled) {
            return false;
        }

        if (!std::isfinite(clock.Value().TimeMs) || !std::isfinite(clock.Value().AbsoluteMs) ||
            !std::isfinite(clock.Value().DeltaMs)) {
            return false;
        }

        auto score = m_Context.Gameplay().HighScore();
        auto state = m_Context.Gameplay().ReadState();
        if(!state)return false;
        if (state.Value().Playing || state.Value().Paused) {
            if (!score || score.Value() < 0)
                return false;
        } else if (score.Code() != BML_ERROR_UNAVAILABLE) {
            return false;
        }

        constexpr int sampleCount = 5000;
        const auto start = std::chrono::steady_clock::now();
        for (int sample = 0; sample < sampleCount; ++sample) {
            if (!m_Context.Gameplay().CheatEnabled())
                return false;
        }
        const auto elapsed = std::chrono::steady_clock::now() - start;
        const double seconds = std::chrono::duration<double>(elapsed).count();
        const double callsPerSecond = seconds > 0.0 ? sampleCount / seconds : 0.0;
        Log("BML native IMC smoke gameplay read throughput: %.0f calls/s", callsPerSecond);
        return true;
    }

    bool CheckScene() {
        auto scene = m_Context.Scene();
        if (!scene.IsValid())
            return false;

        auto missing = scene.FindObject("__bml_native_imc_smoke_missing__");
        if (!missing || !IsNull(missing.Value())) {
            return false;
        }

        if (scene.ReadObject({}).Code() != BML_ERROR_OBJECT_INVALID)
            return false;

        CKContext *context = BML::Engine::BorrowContext(m_Context).Value();
        if (!context)
            return false;

        for (const char *name : {"M_Start_But_01", "Menu_Start", "AllLevel"}) {
            CKObject *expected = context->GetObjectByName(const_cast<char *>(name));
            if (!expected)
                continue;

            auto reference = scene.FindObject(name);
            auto info = reference ? scene.ReadObject(reference.Value())
                                  : BML::Result<BML::Scene::ObjectInfo>::Failure(reference.Code(), reference.Error());
            auto typedReference = scene.FindObject(name, expected->GetClassID());
            return reference && !IsNull(reference.Value()) &&
                   info && info.Value().Id == expected->GetID() &&
                   typedReference &&
                   typedReference.Value().Domain == reference.Value().Domain &&
                   typedReference.Value().Slot == reference.Value().Slot &&
                   typedReference.Value().Generation == reference.Value().Generation;
        }

        return true;
    }

    bool CheckGameplay() {
        auto gameplay = m_Context.Gameplay();
        if (!gameplay.IsValid())
            return false;

        auto level = gameplay.Level();
        auto energy = gameplay.Energy();
        auto catalog = gameplay.Catalog();
        auto checkpoints = gameplay.Checkpoints();
        auto resetpoints = gameplay.Resetpoints();
        Log(
            "BML native IMC smoke gameplay: level=%d energy=%d catalog=%d checkpoints=%d resetpoints=%d",
            level.Code(), energy.Code(), catalog.Code(), checkpoints.Code(), resetpoints.Code());
        if (level.Code() == BML_ERROR_UNAVAILABLE)
            LogArraySchema("CurrentLevel");
        if (catalog.Code() == BML_ERROR_UNAVAILABLE)
            LogArraySchema("AllLevel");
        const bool catalogValues = catalog.Code() == BML_ERROR_UNAVAILABLE ||
                                   (catalog && catalog.Value().size() == 13 &&
                                    catalog.Value().front().File == "Level_01.nmo" &&
                                    catalog.Value().front().StartBall == "Ball_Wood" &&
                                    catalog.Value().front().Bonus == 100 &&
                                    catalog.Value().front().Music == 1);
        return IsOkOrUnavailable(level.Code()) && IsOkOrUnavailable(energy.Code()) &&
               catalogValues && IsOkOrUnavailable(checkpoints.Code()) &&
               IsOkOrUnavailable(resetpoints.Code());
    }

    void LogArraySchema(const char *name) {
        CKDataArray *array = static_cast<CKDataArray *>(BML::Engine::BorrowContext(m_Context).Value()->GetObjectByNameAndClass((CKSTRING)name,CKCID_DATAARRAY));
        if (!array) {
            Log("BML native IMC smoke array %s: missing", name);
            return;
        }

        std::string columns;
        for (int column = 0; column < array->GetColumnCount(); ++column) {
            if (!columns.empty())
                columns += '|';
            const char *columnName = array->GetColumnName(column);
            columns += columnName ? columnName : "<null>";
        }
        Log("BML native IMC smoke array %s: rows=%d columns=%s",
                          name, array->GetRowCount(), columns.c_str());
    }

    bool CheckUi() {
        return static_cast<bool>(m_Context.HUD().Mode());
    }

    bool CheckSpeedrun() {
        auto elapsed = m_Context.Speedrun().Elapsed();
        return elapsed && std::isfinite(elapsed.Value()) && elapsed.Value() >= 0.0f;
    }

    // The loader publishes no .imc interface of its own, so the only way a native
    // Mod exercises the loader's IMC exports is by publishing one itself. This one
    // plays both sides: the provider answers the RPC and publishes the topic, the
    // client calls and subscribes.
    bool CheckImc() {
        Smoke::Provider::Handlers handlers;
        handlers.Userdata = this;
        handlers.Echo = &EchoHandler;
        if (m_ImcProvider.Start(handlers) != BML_OK || m_ImcClient.Open() != BML_OK)
            return false;

        bool available = false;
        if (m_ImcClient.IsEchoAvailable(available) != BML_OK || !available)
            return false;

        Smoke::EchoRequestValue request;
        request.Value = 41;
        request.Label = "smoke";
        Smoke::EchoReplyValue reply;
        // OnLoad runs on the game thread, so the handler answers inside this call
        // rather than waiting for the next pump.
        if (m_ImcClient.CallEcho(request, reply) != BML_OK || reply.Value != 42 ||
            reply.Label != "smoke") {
            return false;
        }

        if (m_ImcClient.SubscribeNotices(m_ImcNotices, &NoticeHandler, this, 8) != BML_OK)
            return false;

        std::size_t subscribers = 0;
        std::size_t delivered = 0;
        Smoke::NoticeValue notice;
        notice.Count = kNoticeCount;
        // A game-thread subscription is queued here and drained by the pump, so the
        // notice itself is checked back in OnProcess.
        return m_ImcProvider.Transport().GetNoticesSubscriberCount(subscribers) == BML_OK &&
               subscribers == 1 &&
               m_ImcProvider.Transport().PublishNotices(notice, &delivered) == BML_OK &&
               delivered == 1;
    }

    bool CheckImcNotice() {
        std::uint64_t dropped = 1;
        return m_NoticesReceived == 1 && !m_NoticeMismatched &&
               m_ImcNotices.DroppedCount(dropped) == BML_OK && dropped == 0;
    }

    static int EchoHandler(const Smoke::EchoRequestValue &request,
                           Smoke::EchoReplyValue &reply, void *) {
        reply.Value = request.Value + 1;
        reply.Label = request.Label;
        return BML_OK;
    }

    static void NoticeHandler(int status, Smoke::NoticeValue *value, const BML_ImcMessage *,
                              void *userdata) {
        auto *self = static_cast<BMLNativeImcSmoke *>(userdata);
        if (!self)
            return;
        if (status == BML_OK && value && value->Count == kNoticeCount)
            ++self->m_NoticesReceived;
        else
            self->m_NoticeMismatched = true;
    }

    static constexpr int kNoticeCount = 7;

    // The subscription belongs to the client, so it is declared after it and torn
    // down first.
    Smoke::Provider m_ImcProvider;
    Smoke::Client m_ImcClient;
    Smoke::NoticesSubscription m_ImcNotices;
    int m_NoticesReceived = 0;
    bool m_NoticeMismatched = false;
    int m_ProcessCount = 0;
    bool m_StateClockPassed = false;
    bool m_UiPassed = false;
    bool m_SpeedrunPassed = false;
    bool m_ImcPassed = false;
    bool m_Passed = false;
    bool m_ExitRequested = false;
};

} // namespace

BML_DEFINE_MOD(BMLNativeImcSmoke, BMLNativeImcSmoke::Define)
