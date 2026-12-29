#include <BML/BML.h>
#include <BML/Command.hpp>
#include <BML/IBML.h>
#include <BML/ILogger.h>
#include <BML/IMod.h>
#include "PlayerProbe.h"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <windows.h>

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
        if (const auto *scenario = std::getenv("BML_TEST_WATCH_CASE"))
            m_Case = scenario;
        if (const auto *fixtures = _wgetenv(L"BML_TEST_WATCH_FIXTURES"))
            m_Fixtures = fixtures;
        BML::Command::Definition command;
        command.Name = "watch_sample";
        command.Hidden = true;
        if (m_Command.Register(command, [this](const BML::Command::Invocation &call) {
                if (call.HasInput())
                    GetLogger()->Info("Watch sample %d: %s", m_Step, std::string(call.Input()).c_str());
                else {
                    m_Loaded = call.Argument(0);
                    // The candidate has read the library but has not registered its first watch yet.
                    if (m_Step == 3 && m_Loaded == "library1" && !m_Changed) {
                        m_Changed = true;
                        if (m_Case == "Race")
                            Copy("next.as");
                        else if (m_Case == "Same")
                            Copy("api.as");
                        else if (m_Case == "Lock" || m_Case == "LockToggle" || m_Case == "LockDrop")
                            LockLibrary(true);
                    }
                }
                return BML_OK;
            }, {}, GetID()) != BML_OK)
            ProbeReport::Fail("sample-command-unavailable");
    }

    void OnUnload() override { UnlockLibrary(); }

    void OnProcess() override {
        if (!ProbeReport::Started() || ProbeReport::Reported())
            return;
        if (!m_Step)
            m_Deadline = Clock::now() + std::chrono::seconds(12);
        if (Clock::now() > m_Deadline)
            return ProbeReport::Fail("watch-reload-timeout");
        if (Clock::now() < m_WaitUntil)
            return;
        if (m_Resume) {
            m_Resume = false;
            UnlockLibrary();
            if (m_Case == "LockToggle") {
                m_BML->ExecuteCommand("script status | watch_sample");
                m_BML->ExecuteCommand("script watch on");
            } else if (m_Case != "Lock" && m_Case != "LockDrop")
                Copy("next.as");
            return;
        }
        // A later save must still arrive through the live watch after catch-up.
        if (m_Step == 4 && m_Loaded == "library2") {
            m_Loaded.clear();
            Copy("final.as");
            return;
        }
        // Each source or library edit must reach the new script's OnLoad before sampling.
        if ((m_Step == 3 && m_Loaded != "library1") ||
            (m_Step == 4 && m_Loaded != (m_Case == "LockDrop" ? "standalone" : "library3")) ||
            (m_Step == 5 && m_Loaded != "standalone"))
            return;
        m_BML->ExecuteCommand("script status | watch_sample");
        if (m_Step == 0)
            m_BML->ExecuteCommand("script watch off");
        else if (m_Step == 1)
            m_BML->ExecuteCommand("script watch on");
        else if (m_Step == 5 || m_Fixtures.empty() || (m_Step == 4 && m_Case == "LockDrop"))
            ProbeReport::Pass("watch-samples-complete");
        else if (m_Step == 2)
            Copy("consumer.as", true);
        else if (m_Step == 3)
            ExerciseLibrary();
        else
            Copy("standalone.as", true);
        ++m_Step;
    }

private:
    using Clock = std::chrono::steady_clock;

    void Copy(const char *file, bool entry = false) {
        const auto *root = BML_GetLoaderPathW(BML_DIR_LOADER);
        if (!root || !*root || m_Fixtures.empty())
            return ProbeReport::Fail("fixture-path-unavailable");
        const auto target = std::filesystem::path(root) /
            (entry ? "Mods/Watch/main.mod.as" : "ScriptLibs/bml.watch.test/1.0.0/api.as");
        std::error_code error;
        if (!std::filesystem::copy_file(m_Fixtures / file, target,
                                        std::filesystem::copy_options::overwrite_existing, error))
            ProbeReport::Fail("fixture-copy-failed");
    }

    void LockLibrary(bool expected) {
        const auto *root = BML_GetLoaderPathW(BML_DIR_LOADER);
        if (!root || !*root)
            return ProbeReport::Fail("loader-path-unavailable");
        m_Lock = CreateFileW((std::filesystem::path(root) / "ScriptLibs").c_str(), GENERIC_READ, 0,
                             nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if ((m_Lock != INVALID_HANDLE_VALUE) != expected || (!expected && GetLastError() != ERROR_SHARING_VIOLATION))
            ProbeReport::Fail("unexpected-library-sharing");
    }

    void UnlockLibrary() {
        if (m_Lock != INVALID_HANDLE_VALUE)
            CloseHandle(m_Lock);
        m_Lock = INVALID_HANDLE_VALUE;
    }

    void ExerciseLibrary() {
        if (m_Case == "Race")
            return;
        if (m_Case == "Established")
            LockLibrary(false);
        if (m_Case == "Repair")
            Copy("invalid.as");
        else if (m_Case == "LockDrop")
            Copy("standalone.as", true);
        else if (m_Case != "Same")
            Copy("next.as");
        if (m_Case == "LockToggle")
            m_BML->ExecuteCommand("script watch off");
        if (m_Case == "Repair" || m_Case == "Same" || m_Lock != INVALID_HANDLE_VALUE) {
            m_Resume = true;
            m_WaitUntil = Clock::now() + std::chrono::milliseconds(m_Case == "Lock" ? 250 : 1200);
        }
    }

    Clock::time_point m_WaitUntil{};
    Clock::time_point m_Deadline{};
    HANDLE m_Lock = INVALID_HANDLE_VALUE;
    std::filesystem::path m_Fixtures;
    std::string m_Case;
    bool m_Changed = false;
    bool m_Resume = false;
    BML::Command::Registration m_Command;
    std::string m_Loaded;
    int m_Step = 0;
};
} // namespace

BML_PLAYER_PROBE_EXPORTS()
BML_MOD_ENTRY(IMod *) BMLEntry(IBML *bml) { return new ScriptWatchTest(bml); }
BML_MOD_ENTRY(void) BMLExit(IMod *mod) { delete mod; }
