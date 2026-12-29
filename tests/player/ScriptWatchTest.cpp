#include <BML/BML.h>
#include <BML/Command.hpp>
#include <BML/IBML.h>
#include <BML/ILogger.h>
#include <BML/IMod.h>
#include "PlayerProbe.h"

#include <cstdlib>
#include <filesystem>
#include <string>

namespace {
using BML::PlayerTest::ProbeReport;

class ScriptWatchTest final : public IMod {
public:
    explicit ScriptWatchTest(IBML *bml) : IMod(bml) {}
    const char *GetID() override { return "ScriptWatchTest"; }
    const char *GetVersion() override { return "1.0.0"; }
    const char *GetName() override { return "Script Watch Test"; }
    const char *GetAuthor() override { return "BML"; }
    const char *GetDescription() override { return "Checks script watch demand across reloads"; }
    DECLARE_BML_VERSION;

    void OnLoad() override {
        ProbeReport::Reset();
        BML::Command::Definition command;
        command.Name = "watch_sample";
        command.Hidden = true;
        if (m_Command.Register(command, [this](const BML::Command::Invocation &call) {
                if (call.HasInput())
                    GetLogger()->Info("Watch sample %d: %s", m_Step, std::string(call.Input()).c_str());
                else
                    m_Loaded = call.Argument(0);
                return BML_OK;
            }, {}, GetID()) != BML_OK)
            ProbeReport::Fail("sample-command-unavailable");
    }

    void OnProcess() override {
        if (!ProbeReport::Started() || ProbeReport::Reported())
            return;
        const wchar_t *fixtures = _wgetenv(L"BML_TEST_WATCH_FIXTURES");
        // Each source or library edit must reach the new script's OnLoad before sampling.
        if ((m_Step == 3 && m_Loaded != "library1") ||
            (m_Step == 4 && m_Loaded != "library2") ||
            (m_Step == 5 && m_Loaded != "standalone"))
            return;
        m_BML->ExecuteCommand("script status | watch_sample");
        if (m_Step == 0)
            m_BML->ExecuteCommand("script watch off");
        else if (m_Step == 1)
            m_BML->ExecuteCommand("script watch on");
        else if (m_Step == 5 || !fixtures || !*fixtures)
            ProbeReport::Pass("watch-samples-complete");
        else {
            const auto *root = BML_GetLoaderPathW(BML_DIR_LOADER);
            if (!root || !*root)
                return ProbeReport::Fail("loader-path-unavailable");
            const std::filesystem::path loader(root);
            const auto target = m_Step == 3 ? loader / "ScriptLibs/bml.watch.test/1.0.0/api.as"
                                            : loader / "Mods/Watch/main.mod.as";
            const char *file = m_Step == 2 ? "consumer.as" : m_Step == 3 ? "next.as" : "standalone.as";
            std::error_code error;
            if (!std::filesystem::copy_file(std::filesystem::path(fixtures) / file, target,
                                            std::filesystem::copy_options::overwrite_existing, error))
                ProbeReport::Fail("fixture-copy-failed");
        }
        ++m_Step;
    }

private:
    BML::Command::Registration m_Command;
    std::string m_Loaded;
    int m_Step = 0;
};
} // namespace

BML_PLAYER_PROBE_EXPORTS()
BML_MOD_ENTRY(IMod *) BMLEntry(IBML *bml) { return new ScriptWatchTest(bml); }
BML_MOD_ENTRY(void) BMLExit(IMod *mod) { delete mod; }
