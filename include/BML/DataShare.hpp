// Thread-safe C++ DataShare facade and ModSlot-managed async requests/watches.
// Typed serialization is strictly opt-in via BML::DataShareCodec<T> or the
// explicit fixed-width scalar whitelist; pointers and raw structs are rejected.
#ifndef BML_DATA_SHARE_HPP
#define BML_DATA_SHARE_HPP

#include "BML/Context.hpp"
#include "BML/DataShare.h"
#include "BML/Detail/ModRuntime.hpp"
#include "BML/Types.hpp"

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace BML {

// Customize via template specialization for structured domain types shared over DataShare.
template <class T> struct DataShareCodec;

} // namespace BML

namespace BML::DataShare {

template <class T>
concept DataShareScalar =
    std::same_as<T, bool> || std::same_as<T, int32_t> || std::same_as<T, uint32_t> ||
    std::same_as<T, int64_t> || std::same_as<T, uint64_t> || std::same_as<T, float> ||
    std::same_as<T, double>;

// Non-Mod RAII wrapper for a single DataShare C store (context-free, usable from any thread).
class Store final {
public:
    explicit Store(const char *name = nullptr) noexcept : m_Handle(BML_GetDataShare(name)) {}
    ~Store() { Reset(); }

    Store(const Store &other) noexcept : m_Handle(other.m_Handle) {
        if (m_Handle)
            BML_DataShare_AddRef(m_Handle);
    }

    Store &operator=(const Store &other) noexcept {
        if (this == &other)
            return *this;
        BML_DataShare *replacement = other.m_Handle;
        if (replacement)
            BML_DataShare_AddRef(replacement);
        Reset();
        m_Handle = replacement;
        return *this;
    }

    Store(Store &&other) noexcept : m_Handle(std::exchange(other.m_Handle, nullptr)) {}

    Store &operator=(Store &&other) noexcept {
        if (this == &other)
            return *this;
        Reset();
        m_Handle = std::exchange(other.m_Handle, nullptr);
        return *this;
    }

    [[nodiscard]] explicit operator bool() const noexcept { return m_Handle != nullptr; }
    [[nodiscard]] BML_DataShare *Get() const noexcept { return m_Handle; }

    void Reset() noexcept {
        if (m_Handle) {
            BML_DataShare_Release(m_Handle);
            m_Handle = nullptr;
        }
    }

    [[nodiscard]] bool Set(const char *key, const void *data, std::size_t size) const noexcept {
        return BML_DataShare_Set(m_Handle, key, data, size) != 0;
    }

    void Remove(const char *key) const noexcept { BML_DataShare_Remove(m_Handle, key); }

    [[nodiscard]] const void *Get(const char *key, std::size_t *outSize = nullptr) const noexcept {
        return BML_DataShare_Get(m_Handle, key, outSize);
    }

    [[nodiscard]] bool Copy(const char *key, void *dst, std::size_t dstSize) const noexcept {
        return BML_DataShare_Copy(m_Handle, key, dst, dstSize) != 0;
    }

    [[nodiscard]] int CopyEx(const char *key, void *dst, std::size_t dstSize,
                              std::size_t *outFullSize = nullptr) const noexcept {
        return BML_DataShare_CopyEx(m_Handle, key, dst, dstSize, outFullSize);
    }

    [[nodiscard]] bool Has(const char *key) const noexcept {
        return BML_DataShare_Has(m_Handle, key) != 0;
    }

    [[nodiscard]] std::size_t SizeOf(const char *key) const noexcept {
        return BML_DataShare_SizeOf(m_Handle, key);
    }

private:
    BML_DataShare *m_Handle = nullptr;
};

enum class EventKind : uint32_t {
    Set = BML_DATASHARE_EVENT_SET,
    Remove = BML_DATASHARE_EVENT_REMOVE,
};

enum class Execution : uint32_t {
    GameThread = BML_DATASHARE_EXEC_GAME_THREAD,
    CallerThread = BML_DATASHARE_EXEC_CALLER_THREAD,
};

enum class RequestOutcome : uint32_t {
    Queued = BML_DATASHARE_WATCH_ACTIVE,
    AlreadyCompleted = BML_DATASHARE_WATCH_ALREADY_COMPLETED,
};

struct RequestOptions {
    Execution ExecutionMode = Execution::GameThread;
};

struct WatchOptions {
    Execution ExecutionMode = Execution::GameThread;
    bool EmitInitial = false;
    bool CoalesceLatest = true;
};

namespace Detail {

template <class Codec, class T>
concept HasEncode = requires(const T &v) {
    { Codec::Encode(v) };
} && (std::same_as<decltype(Codec::Encode(std::declval<const T &>())), std::vector<uint8_t>> ||
      std::same_as<decltype(Codec::Encode(std::declval<const T &>())),
                   Result<std::vector<uint8_t>>>);

template <class Codec, class T>
concept HasDecode = requires(std::span<const uint8_t> bytes) {
    { Codec::Decode(bytes) };
} && (std::same_as<decltype(Codec::Decode(std::declval<std::span<const uint8_t>>())),
                   Result<T>> ||
      std::same_as<decltype(Codec::Decode(std::declval<std::span<const uint8_t>>())),
                   std::optional<T>>);

template <class T>
concept CodecType = HasEncode<BML::DataShareCodec<T>, T> && HasDecode<BML::DataShareCodec<T>, T>;

inline bool IsValidKey(std::string_view key) noexcept {
    return !key.empty() && key.size() <= 255u && BML::Detail::IsText(key);
}

[[nodiscard]] inline Result<std::string> DecodeString(std::span<const uint8_t> bytes) {
    if (bytes.empty())
        return Result<std::string>::Success(std::string{});
    size_t len = bytes.size();
    if (bytes.back() == 0)
        --len;
    const std::string_view text(reinterpret_cast<const char *>(bytes.data()), len);
    if (!BML::Detail::IsText(text))
        return Result<std::string>::Failure(BML_ERROR_TYPE_MISMATCH);
    return Result<std::string>::Success(std::string(text));
}

template <class T>
    requires (std::same_as<T, bool> || std::same_as<T, int32_t> || std::same_as<T, uint32_t> ||
              std::same_as<T, int64_t> || std::same_as<T, uint64_t> || std::same_as<T, float> ||
              std::same_as<T, double>)
[[nodiscard]] inline Result<T> DecodeScalar(std::span<const uint8_t> bytes) noexcept {
    if constexpr (std::same_as<T, bool>) {
        if (bytes.size() != 1u || bytes[0] > 1u)
            return Result<T>::Failure(BML_ERROR_TYPE_MISMATCH);
        return Result<T>::Success(bytes[0] != 0u);
    } else {
        if (bytes.size() != sizeof(T))
            return Result<T>::Failure(BML_ERROR_TYPE_MISMATCH);
        T value{};
        std::memcpy(&value, bytes.data(), sizeof(T));
        return Result<T>::Success(value);
    }
}

template <class T>
    requires CodecType<T>
[[nodiscard]] inline Result<T> DecodeCodec(std::span<const uint8_t> bytes) {
    auto decoded = BML::DataShareCodec<T>::Decode(bytes);
    if constexpr (std::same_as<decltype(decoded), Result<T>>) {
        return decoded;
    } else {
        return decoded ? Result<T>::Success(std::move(*decoded))
                       : Result<T>::Failure(BML_ERROR_TYPE_MISMATCH);
    }
}

} // namespace Detail

struct Event {
    std::string_view Key;
    uint64_t Version = 0;
    std::span<const uint8_t> Data;
    EventKind Kind = EventKind::Set;
    uint32_t Flags = BML_DATASHARE_EVENT_NONE;

    [[nodiscard]] bool HasValue() const noexcept { return Kind == EventKind::Set; }
    [[nodiscard]] bool IsRemoved() const noexcept { return Kind == EventKind::Remove; }
    [[nodiscard]] bool HasBytes() const noexcept { return HasValue() && !Data.empty(); }
    [[nodiscard]] bool IsInitial() const noexcept {
        return (Flags & BML_DATASHARE_EVENT_INITIAL) != 0;
    }
    [[nodiscard]] bool IsFinal() const noexcept {
        return (Flags & BML_DATASHARE_EVENT_FINAL) != 0;
    }

    [[nodiscard]] Result<std::string> ReadString() const try {
        if (IsRemoved())
            return Result<std::string>::Failure(BML_ERROR_NOT_FOUND);
        return Detail::DecodeString(Data);
    } catch (const std::bad_alloc &) {
        return Result<std::string>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<std::string>::Failure(BML_ERROR_FAIL);
    }

    template <DataShareScalar T> [[nodiscard]] Result<T> ReadScalar() const noexcept {
        if (IsRemoved())
            return Result<T>::Failure(BML_ERROR_NOT_FOUND);
        return Detail::DecodeScalar<T>(Data);
    }

    template <class T>
        requires Detail::CodecType<T>
    [[nodiscard]] Result<T> Read() const try {
        if (IsRemoved())
            return Result<T>::Failure(BML_ERROR_NOT_FOUND);
        return Detail::DecodeCodec<T>(Data);
    } catch (const std::bad_alloc &) {
        return Result<T>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<T>::Failure(BML_ERROR_FAIL);
    }
};

using RequestEvent = Event;

namespace Detail {

struct BML_DETAIL_MODULE_LOCAL WatchState final {
    using CallbackFn = std::function<void(const Event &)>;

    std::optional<Store> StoreRef;
    BML_ModContextHandle ContextHandle = 0;
    BML_DataShareWatch WatchId = BML_DATASHARE_INVALID_WATCH;
    CallbackFn Callback;
};

struct BML_DETAIL_MODULE_LOCAL CancelWatchFn final {
    int operator()(const WatchState &state) const noexcept {
        return BML_DataShare_CancelWatch(state.StoreRef ? state.StoreRef->Get() : nullptr,
                                         state.ContextHandle, state.WatchId);
    }
};

using WatchControl = Mod::Detail::HostRegistrationControl<WatchState, CancelWatchFn>;

BML_DETAIL_MODULE_LOCAL inline void BML_CDECL OnWatchCallback(const BML_DataShareEvent *rawEvent,
                                                              void *userdata) noexcept {
    if (!userdata || !rawEvent || rawEvent->StructSize < sizeof(BML_DataShareEvent))
        return;
    auto control = static_cast<WatchControl *>(userdata)->weak_from_this().lock();
    if (!control)
        return;
    WatchControl::CallbackScope scope(control);
    if (!scope.Entered())
        return;

    const auto &state = control->StateRef();
    if (!state.Callback)
        return;

    Event event;
    event.Key = rawEvent->Key ? std::string_view(rawEvent->Key) : std::string_view{};
    event.Version = rawEvent->Version;
    event.Kind = rawEvent->Kind == BML_DATASHARE_EVENT_REMOVE ? EventKind::Remove : EventKind::Set;
    event.Flags = rawEvent->Flags;
    if (event.HasValue() && rawEvent->Data && rawEvent->DataSize > 0) {
        event.Data = std::span<const uint8_t>(static_cast<const uint8_t *>(rawEvent->Data),
                                              rawEvent->DataSize);
    }

    (void)Mod::Detail::GuardCallback(state.ContextHandle, [&] {
        state.Callback(event);
        return BML_OK;
    });
}

BML_DETAIL_MODULE_LOCAL inline void BML_CDECL OnWatchRelease(void *userdata) noexcept {
    if (!userdata)
        return;
    auto control = static_cast<WatchControl *>(userdata)->weak_from_this().lock();
    if (control)
        control->OnHostRelease();
}

} // namespace Detail

class View;

// Copyable weak handle to a ModSlot-managed async DataShare request or watch.
class BML_DETAIL_MODULE_LOCAL Handle final {
public:
    Handle() noexcept = default;

    [[nodiscard]] bool IsValid() const noexcept {
        std::shared_ptr<Detail::WatchControl> control;
        return m_Ticket.WithControlAnyThread(control) == BML_OK && control->IsActive();
    }

    [[nodiscard]] Result<void> Cancel() noexcept {
        std::shared_ptr<Detail::WatchControl> control;
        const int check = m_Ticket.WithControlAnyThread(control);
        if (check != BML_OK) {
            if (check == BML_ERROR_INVALID_HANDLE)
                m_Ticket.Clear();
            return BML::Detail::ToResult(check);
        }
        const int code = control->CancelFromHandle();
        if (code == BML_OK || code == BML_ERROR_INVALID_HANDLE)
            m_Ticket.Clear();
        return BML::Detail::ToResult(code);
    }

private:
    friend class View;

    explicit Handle(Mod::Detail::RegistrationTicket ticket) noexcept : m_Ticket(ticket) {}

    Mod::Detail::RegistrationTicket m_Ticket;
};

struct RequestResult {
    RequestOutcome Outcome = RequestOutcome::AlreadyCompleted;
    BML::DataShare::Handle Handle;

    [[nodiscard]] bool IsQueued() const noexcept { return Outcome == RequestOutcome::Queued; }
    [[nodiscard]] bool CompletedImmediately() const noexcept {
        return Outcome == RequestOutcome::AlreadyCompleted;
    }
};

// Scoped DataShare service view returned by ctx.DataShare(scope = {}).
// Keys are compared verbatim within the named store (empty scope uses the loader store).
// Thread-safety: Set*/Get*/Has/SizeOf/Remove are internally locked and usable from any thread.
// RequestOnce and Watch bind ModSlot ownership via ctx; by default callbacks execute on the
// game thread safepoint, with Execution::CallerThread available for native opt-in.
class BML_DETAIL_MODULE_LOCAL View final {
public:
    explicit View(const BML::Context &context, std::string_view scope = {}) noexcept
        : m_Context(context) {
        if (!BML::Detail::IsText(scope)) {
            m_InitError = BML_ERROR_INVALID_PARAMETER;
            return;
        }
        if (scope.empty()) {
            m_Store = Store(nullptr);
        } else {
            try {
                const std::string ownedScope(scope);
                m_Store = Store(ownedScope.c_str());
            } catch (const std::bad_alloc &) {
                m_InitError = BML_ERROR_OUT_OF_MEMORY;
            } catch (...) {
                m_InitError = BML_ERROR_FAIL;
            }
        }
    }

    [[nodiscard]] bool IsValid() const noexcept {
        return m_InitError == BML_OK && static_cast<bool>(m_Store);
    }

    [[nodiscard]] Result<void> SetBytes(std::string_view key,
                                        std::span<const uint8_t> data) const try {
        if (m_InitError != BML_OK)
            return BML::Detail::ToResult(m_InitError);
        if (!m_Store)
            return BML::Detail::ToResult(BML_ERROR_UNAVAILABLE);
        if (!Detail::IsValidKey(key) || (!data.empty() && !data.data()))
            return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
        const std::string keyText(key);
        return BML::Detail::ToResult(
            m_Store.Set(keyText.c_str(), data.empty() ? nullptr : data.data(), data.size())
                ? BML_OK
                : BML_ERROR_FAIL);
    } catch (const std::bad_alloc &) {
        return BML::Detail::ToResult(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return BML::Detail::ToResult(BML_ERROR_FAIL);
    }

    // Distinguishes a present 0-byte entry (Ok({})) from absent/removed (BML_ERROR_NOT_FOUND).
    [[nodiscard]] Result<std::vector<uint8_t>> GetBytes(std::string_view key) const try {
        if (m_InitError != BML_OK)
            return Result<std::vector<uint8_t>>::Failure(m_InitError);
        if (!m_Store)
            return Result<std::vector<uint8_t>>::Failure(BML_ERROR_UNAVAILABLE);
        if (!Detail::IsValidKey(key))
            return Result<std::vector<uint8_t>>::Failure(BML_ERROR_INVALID_PARAMETER);
        const std::string keyText(key);
        std::vector<uint8_t> buffer(256);
        for (unsigned attempt = 0; attempt < 4; ++attempt) {
            size_t fullSize = 0;
            const int status =
                m_Store.CopyEx(keyText.c_str(), buffer.empty() ? nullptr : buffer.data(),
                               buffer.size(), &fullSize);
            if (status == 1) {
                buffer.resize(fullSize);
                return Result<std::vector<uint8_t>>::Success(std::move(buffer));
            }
            if (status == 0)
                return Result<std::vector<uint8_t>>::Failure(BML_ERROR_NOT_FOUND);
            buffer.resize(fullSize);
        }
        return Result<std::vector<uint8_t>>::Failure(BML_ERROR_BUFFER_TOO_SMALL);
    } catch (const std::bad_alloc &) {
        return Result<std::vector<uint8_t>>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<std::vector<uint8_t>>::Failure(BML_ERROR_FAIL);
    }

    // C <-> C++ <-> AngelScript UTF-8 string wire protocol:
    // SetString stores UTF-8 bytes + trailing NUL (value.size() + 1) to stay compatible with
    // C readers and AngelScript (BMLAS_DataShareSetString/GetString).
    [[nodiscard]] Result<void> SetString(std::string_view key, std::string_view value) const try {
        if (!BML::Detail::IsText(value))
            return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
        const std::string owned(value);
        return SetBytes(key, std::span<const uint8_t>(
                                 reinterpret_cast<const uint8_t *>(owned.c_str()),
                                 owned.size() + 1u));
    } catch (const std::bad_alloc &) {
        return BML::Detail::ToResult(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return BML::Detail::ToResult(BML_ERROR_FAIL);
    }

    // Accepts both NUL-terminated strings (C/AS/C++ SetString) and raw UTF-8 byte payloads;
    // strips a single trailing NUL if present and rejects embedded NUL bytes as TYPE_MISMATCH.
    [[nodiscard]] Result<std::string> GetString(std::string_view key) const try {
        auto bytes = GetBytes(key);
        if (!bytes)
            return Result<std::string>::Failure(bytes.Code(), bytes.Error());
        return Detail::DecodeString(bytes.Value());
    } catch (const std::bad_alloc &) {
        return Result<std::string>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<std::string>::Failure(BML_ERROR_FAIL);
    }

    template <DataShareScalar T>
    [[nodiscard]] Result<void> SetScalar(std::string_view key, T value) const noexcept {
        if constexpr (std::same_as<T, bool>) {
            const uint8_t byte = value ? 1u : 0u;
            return SetBytes(key, std::span<const uint8_t>(&byte, 1));
        } else {
            std::array<uint8_t, sizeof(T)> bytes{};
            std::memcpy(bytes.data(), &value, sizeof(T));
            return SetBytes(key, bytes);
        }
    }

    template <DataShareScalar T>
    [[nodiscard]] Result<T> GetScalar(std::string_view key) const try {
        auto bytes = GetBytes(key);
        if (!bytes)
            return Result<T>::Failure(bytes.Code(), bytes.Error());
        return Detail::DecodeScalar<T>(bytes.Value());
    } catch (const std::bad_alloc &) {
        return Result<T>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<T>::Failure(BML_ERROR_FAIL);
    }

    template <class T>
        requires Detail::CodecType<T>
    [[nodiscard]] Result<void> Set(std::string_view key, const T &value) const try {
        auto encoded = BML::DataShareCodec<T>::Encode(value);
        if constexpr (std::same_as<decltype(encoded), Result<std::vector<uint8_t>>>) {
            if (!encoded)
                return BML::Detail::ToResult(encoded.Code());
            return SetBytes(key, encoded.Value());
        } else {
            return SetBytes(key, encoded);
        }
    } catch (const std::bad_alloc &) {
        return BML::Detail::ToResult(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return BML::Detail::ToResult(BML_ERROR_FAIL);
    }

    template <class T>
        requires Detail::CodecType<T>
    [[nodiscard]] Result<T> Get(std::string_view key) const try {
        auto bytes = GetBytes(key);
        if (!bytes)
            return Result<T>::Failure(bytes.Code(), bytes.Error());
        return Detail::DecodeCodec<T>(bytes.Value());
    } catch (const std::bad_alloc &) {
        return Result<T>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<T>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<bool> Has(std::string_view key) const try {
        if (m_InitError != BML_OK)
            return Result<bool>::Failure(m_InitError);
        if (!m_Store)
            return Result<bool>::Failure(BML_ERROR_UNAVAILABLE);
        if (!Detail::IsValidKey(key))
            return Result<bool>::Failure(BML_ERROR_INVALID_PARAMETER);
        const std::string keyText(key);
        return Result<bool>::Success(m_Store.Has(keyText.c_str()));
    } catch (const std::bad_alloc &) {
        return Result<bool>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<bool>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<std::size_t> SizeOf(std::string_view key) const try {
        if (m_InitError != BML_OK)
            return Result<std::size_t>::Failure(m_InitError);
        if (!m_Store)
            return Result<std::size_t>::Failure(BML_ERROR_UNAVAILABLE);
        if (!Detail::IsValidKey(key))
            return Result<std::size_t>::Failure(BML_ERROR_INVALID_PARAMETER);
        const std::string keyText(key);
        std::size_t fullSize = 0;
        if (m_Store.CopyEx(keyText.c_str(), nullptr, 0, &fullSize) == 0)
            return Result<std::size_t>::Failure(BML_ERROR_NOT_FOUND);
        return Result<std::size_t>::Success(fullSize);
    } catch (const std::bad_alloc &) {
        return Result<std::size_t>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<std::size_t>::Failure(BML_ERROR_FAIL);
    }

    [[nodiscard]] Result<void> Remove(std::string_view key) const try {
        if (m_InitError != BML_OK)
            return BML::Detail::ToResult(m_InitError);
        if (!m_Store)
            return BML::Detail::ToResult(BML_ERROR_UNAVAILABLE);
        if (!Detail::IsValidKey(key))
            return BML::Detail::ToResult(BML_ERROR_INVALID_PARAMETER);
        const std::string keyText(key);
        m_Store.Remove(keyText.c_str());
        return BML::Detail::ToResult(BML_OK);
    } catch (const std::bad_alloc &) {
        return BML::Detail::ToResult(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return BML::Detail::ToResult(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<RequestResult> RequestOnce(std::string_view key, Fn &&fn,
                                                    RequestOptions options = {}) const try {
        if (const int status = ValidateAsyncRequest(key, fn); status != BML_OK)
            return Result<RequestResult>::Failure(status);

        auto adapted = AdaptCallback(std::forward<Fn>(fn));
        RequestResult out{};
        const int code = RegisterImpl(
            key, std::move(adapted), BML_DATASHARE_WATCH_ONCE,
            static_cast<uint32_t>(options.ExecutionMode), BML_DATASHARE_WATCH_FLAG_NONE,
            out.Handle, out.Outcome);
        return code == BML_OK ? Result<RequestResult>::Success(std::move(out))
                              : Result<RequestResult>::Failure(code);
    } catch (const std::bad_alloc &) {
        return Result<RequestResult>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<RequestResult>::Failure(BML_ERROR_FAIL);
    }

    template <class Fn>
    [[nodiscard]] Result<Handle> Watch(std::string_view key, Fn &&fn,
                                       WatchOptions options = {}) const try {
        if (const int status = ValidateAsyncRequest(key, fn); status != BML_OK)
            return Result<Handle>::Failure(status);

        auto adapted = AdaptCallback(std::forward<Fn>(fn));
        uint32_t flags = BML_DATASHARE_WATCH_FLAG_NONE;
        if (options.EmitInitial)
            flags |= BML_DATASHARE_WATCH_FLAG_EMIT_INITIAL;
        if (options.CoalesceLatest)
            flags |= BML_DATASHARE_WATCH_FLAG_COALESCE_LATEST;
        else
            flags |= BML_DATASHARE_WATCH_FLAG_DELIVER_ALL;

        Handle handle;
        RequestOutcome outcome = RequestOutcome::Queued;
        const int code = RegisterImpl(
            key, std::move(adapted), BML_DATASHARE_WATCH_CONTINUOUS,
            static_cast<uint32_t>(options.ExecutionMode), flags, handle, outcome);
        return code == BML_OK ? Result<Handle>::Success(std::move(handle))
                              : Result<Handle>::Failure(code);
    } catch (const std::bad_alloc &) {
        return Result<Handle>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<Handle>::Failure(BML_ERROR_FAIL);
    }

private:
    template <class Fn>
    [[nodiscard]] int ValidateAsyncRequest(std::string_view key, const Fn &fn) const noexcept {
        if constexpr (requires { static_cast<bool>(fn); }) {
            if (!static_cast<bool>(fn))
                return BML_ERROR_INVALID_PARAMETER;
        }
        if (m_InitError != BML_OK)
            return m_InitError;
        if (!Detail::IsValidKey(key))
            return BML_ERROR_INVALID_PARAMETER;
        if (!m_Store)
            return BML_ERROR_UNAVAILABLE;
        return BML_OK;
    }

    int RegisterImpl(std::string_view key, Detail::WatchState::CallbackFn callback,
                     uint32_t mode, uint32_t execution, uint32_t flags,
                     Handle &outHandle, RequestOutcome &outOutcome) const {
        outHandle = Handle{};
        outOutcome = RequestOutcome::Queued;
        const uint64_t slotGen = Mod::Detail::ContextAccess::SlotGeneration(m_Context);
        std::shared_ptr<Mod::Detail::OwnedRegistry::State> ownedState;
        const int slotStatus = Mod::Detail::ModSlotMap::Instance().FindOwnedStateAnyThread(
            m_Context.Handle(), slotGen, ownedState);
        if (slotStatus != BML_OK)
            return slotStatus;

        const std::string keyText(key);
        Detail::WatchState state{
            m_Store,
            m_Context.Handle(),
            BML_DATASHARE_INVALID_WATCH,
            std::move(callback),
        };
        auto control = std::make_shared<Detail::WatchControl>(
            std::move(state), Detail::CancelWatchFn{});

        uint64_t regId = 0;
        uint64_t regGen = 0;
        const int reserveStatus = Mod::Detail::OwnedRegistry::ReserveInState(
            *ownedState, control, regId, regGen);
        if (reserveStatus != BML_OK)
            return reserveStatus;
        control->BindReservationState(ownedState, regId);
        control->ArmSelfHostReference();

        BML_DataShareWatchDesc desc{};
        desc.StructSize = sizeof(desc);
        desc.Key = keyText.c_str();
        desc.Mode = mode;
        desc.Execution = execution;
        desc.Flags = flags;
        desc.Callback = &Detail::OnWatchCallback;
        desc.Release = &Detail::OnWatchRelease;
        desc.UserData = control.get();

        BML_DataShareWatch watchId = BML_DATASHARE_INVALID_WATCH;
        uint32_t rawOutcome = BML_DATASHARE_WATCH_ACTIVE;
        const int code = BML_DataShare_Watch(
            m_Store.Get(), m_Context.Handle(), &desc, &watchId, &rawOutcome);
        if (code != BML_OK) {
            control->AbortBeforeHostOwnership();
            return code;
        }

        if (rawOutcome == BML_DATASHARE_WATCH_ALREADY_COMPLETED ||
            watchId == BML_DATASHARE_INVALID_WATCH) {
            control->MarkCompletedWithHostOwnedRelease();
            outOutcome = RequestOutcome::AlreadyCompleted;
            outHandle = Handle{};
            return BML_OK;
        }

        control->MarkHostRegistered(
            [watchId](Detail::WatchState &s) { s.WatchId = watchId; });
        outOutcome = RequestOutcome::Queued;
        outHandle = Handle({m_Context.Handle(), slotGen, regId, regGen});
        return BML_OK;
    }

    template <class Fn>
    Detail::WatchState::CallbackFn AdaptCallback(Fn &&fn) const {
        if constexpr (std::is_invocable_v<Fn &, const BML::Context &, const Event &>) {
            return [ctx = m_Context, callback = std::forward<Fn>(fn)](
                       const Event &event) mutable {
                std::invoke(callback, ctx, event);
            };
        } else {
            static_assert(std::is_invocable_v<Fn &, const Event &>,
                          "DataShare callback must take (const Event &) or (const Context &, const Event &)");
            return [callback = std::forward<Fn>(fn)](const Event &event) mutable {
                std::invoke(callback, event);
            };
        }
    }

    BML::Context m_Context;
    Store m_Store;
    int m_InitError = BML_OK;
};

} // namespace BML::DataShare

namespace BML {
using DataShareHandle = DataShare::Handle;
} // namespace BML

inline BML::DataShare::View BML::Mod::Context::DataShare(std::string_view scope) const noexcept {
    return BML::DataShare::View(*this, scope);
}

#endif // BML_DATA_SHARE_HPP
