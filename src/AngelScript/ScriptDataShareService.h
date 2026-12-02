#ifndef BML_SCRIPTDATASHARESERVICE_H
#define BML_SCRIPTDATASHARESERVICE_H

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "BML/DataShare.h"
#include "ScriptDiagnostic.h"
#include "ScriptModRuntime.h"
#include "ScriptRuntimeScope.h"

class ModContext;
class asIScriptFunction;

namespace BML {

class ScriptMod;
class ScriptModContextView;
class ScriptDataShareServiceState;

enum class ScriptDataShareOutcome {
    AlreadyCompleted = 0,
    Queued = 1,
};

class ScriptDataShareEventView {
public:
    ScriptDataShareEventView(const std::string *key = nullptr,
                             const void *data = nullptr,
                             size_t size = 0);

    bool HasBytes() const { return !m_Data.empty(); }
    uint32_t Size() const { return static_cast<uint32_t>(m_Data.size()); }
    std::string GetKey() const;
    const std::vector<uint8_t> &RawBytes() const { return m_Data; }

    int ReadString(std::string &out) const;
    int ReadBool(bool &out) const;
    int ReadInt(int32_t &out) const;
    int ReadInt64(int64_t &out) const;
    int ReadUInt(uint32_t &out) const;
    int ReadUInt64(uint64_t &out) const;
    int ReadFloat(float &out) const;
    int ReadDouble(double &out) const;

private:
    std::string m_Key;
    std::vector<uint8_t> m_Data;
};

class ScriptDataShareHandle {
public:
    ScriptDataShareHandle(std::weak_ptr<ScriptDataShareServiceState> state,
                          int id,
                          unsigned int generation);

    void AddRef();
    void Release();

    bool IsValid() const;
    std::string GetKey() const;
    int Cancel();

    std::shared_ptr<ScriptControlTicket> Ticket;

private:
    int m_RefCount = 1;
    std::weak_ptr<ScriptDataShareServiceState> m_State;
    int m_Id = 0;
    unsigned int m_Generation = 0;
};

class ScriptDataShareService {
public:
    ScriptDataShareService();
    ~ScriptDataShareService();

    bool Bind(ModContext *context,
              ScriptMod *owner,
              ScriptModRuntime *runtime,
              ScriptModContextView *contextView);
    void Freeze();
    int RequestOnce(const std::string &scope,
                    const std::string &key,
                    asIScriptFunction *callback,
                    ScriptDataShareHandle *&outHandle,
                    ScriptDataShareOutcome *outOutcome = nullptr);
    void ProcessQueuedCallbacks();
    void Release(ScriptDiagnostic *diagnostic = nullptr);
    size_t GetActiveCount() const;
    size_t GetQueuedCallbackCount() const;

#ifdef BML_TEST
    ScriptDataShareHandle *AddTestRequestForRelease(
        const std::string &key,
        std::function<void(const ScriptDataShareEventView &)> callback = {},
        const std::string &scope = {},
        ScriptDataShareOutcome *outOutcome = nullptr,
        int *outCode = nullptr,
        const char *ownerOverride = nullptr);
#endif

private:
    std::shared_ptr<ScriptDataShareServiceState> m_State;
};

} // namespace BML

#endif
