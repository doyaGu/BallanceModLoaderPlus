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

enum class ScriptDataShareEventKind : int {
    Set = BML_DATASHARE_EVENT_SET,
    Remove = BML_DATASHARE_EVENT_REMOVE,
};

enum class ScriptDataShareOutcome {
    AlreadyCompleted = 0,
    Queued = 1,
};

class ScriptDataShareEventView {
public:
    ScriptDataShareEventView(const std::string *key = nullptr,
                             const void *data = nullptr,
                             size_t size = 0,
                             uint64_t version = 0,
                             ScriptDataShareEventKind kind = ScriptDataShareEventKind::Set,
                             uint32_t flags = BML_DATASHARE_EVENT_NONE);

    ScriptDataShareEventKind Kind() const { return m_Kind; }
    uint64_t Version() const { return m_Version; }
    bool HasValue() const { return m_Kind == ScriptDataShareEventKind::Set; }
    bool IsRemoved() const { return m_Kind == ScriptDataShareEventKind::Remove; }
    bool HasBytes() const { return HasValue() && !m_Data.empty(); }
    bool IsInitial() const { return (m_Flags & BML_DATASHARE_EVENT_INITIAL) != 0; }
    bool IsFinal() const { return (m_Flags & BML_DATASHARE_EVENT_FINAL) != 0; }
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
    uint64_t m_Version = 0;
    ScriptDataShareEventKind m_Kind = ScriptDataShareEventKind::Set;
    uint32_t m_Flags = BML_DATASHARE_EVENT_NONE;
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
    int Watch(const std::string &scope,
              const std::string &key,
              asIScriptFunction *callback,
              bool emitInitial,
              ScriptDataShareHandle *&outHandle);
    void ProcessQueuedCallbacks();
    bool Release(ScriptDiagnostic *diagnostic = nullptr, bool *outRetryable = nullptr);
    size_t GetActiveCount() const;
    size_t GetQueuedCallbackCount() const;

#ifdef BML_TEST
    void SetTestOwnerContextHandle(BML_ModContextHandle handle);
    ScriptDataShareHandle *AddTestRequestForRelease(
        const std::string &key,
        std::function<void(const ScriptDataShareEventView &)> callback = {},
        const std::string &scope = {},
        ScriptDataShareOutcome *outOutcome = nullptr,
        int *outCode = nullptr,
        BML_ModContextHandle ownerContextHandle = 0);
    ScriptDataShareHandle *AddTestWatchForRelease(
        const std::string &key,
        std::function<void(const ScriptDataShareEventView &)> callback = {},
        bool emitInitial = false,
        const std::string &scope = {},
        int *outCode = nullptr,
        BML_ModContextHandle ownerContextHandle = 0);
#endif

private:
    std::shared_ptr<ScriptDataShareServiceState> m_State;
};

} // namespace BML

#endif
