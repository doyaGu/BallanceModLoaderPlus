// Thread-safe C++ DataShare facade and ModSlot-managed waiting requests.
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

BML_DETAIL_MODULE_LOCAL inline void BML_CDECL OnRequestCallback(const char *key,
                                                                const void *data, size_t size,
                                                                void *userdata) noexcept {
    if (!userdata)
        return;
    auto control =
        static_cast<Mod::Detail::DataShareRequestControl *>(userdata)->weak_from_this().lock();
    if (control)
        control->OnCallback(key, data, size);
}

BML_DETAIL_MODULE_LOCAL inline void BML_CDECL OnRequestCleanup(const char *,
                                                               void *userdata) noexcept {
    if (!userdata)
        return;
    auto control =
        static_cast<Mod::Detail::DataShareRequestControl *>(userdata)->weak_from_this().lock();
    if (control)
        control->OnCleanup();
}

} // namespace Detail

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
        if (this != &other) {
            Reset();
            m_Handle = std::exchange(other.m_Handle, nullptr);
        }
        return *this;
    }

    [[nodiscard]] explicit operator bool() const noexcept { return m_Handle != nullptr; }
    [[nodiscard]] BML_DataShare *Get() const noexcept { return m_Handle; }

    void Reset() noexcept {
        if (m_Handle)
            BML_DataShare_Release(m_Handle);
        m_Handle = nullptr;
    }

    [[nodiscard]] bool Set(const char *key, const void *data, std::size_t size) const noexcept {
        return BML_DataShare_Set(m_Handle, key, data, size) != 0;
    }

    void Remove(const char *key) const noexcept { BML_DataShare_Remove(m_Handle, key); }

    [[nodiscard]] const void *Get(const char *key,
                                  std::size_t *outSize = nullptr) const noexcept {
        return BML_DataShare_Get(m_Handle, key, outSize);
    }

    [[nodiscard]] bool Copy(const char *key, void *destination,
                            std::size_t destinationSize) const noexcept {
        return BML_DataShare_Copy(m_Handle, key, destination, destinationSize) != 0;
    }

    [[nodiscard]] int CopyEx(const char *key, void *destination, std::size_t destinationSize,
                             std::size_t *outFullSize = nullptr) const noexcept {
        return BML_DataShare_CopyEx(m_Handle, key, destination, destinationSize, outFullSize);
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

enum class RequestOutcome : uint8_t {
    AlreadyCompleted = 0,
    Queued = 1,
};

struct RequestEvent {
    std::string_view Key;
    std::span<const uint8_t> Data;

    // Indicates whether non-empty bytes were delivered; both 0-byte SetBytes() and Remove()
    // deliver an empty span, so use Has()/SizeOf()/GetBytes() to test key existence.
    [[nodiscard]] bool HasBytes() const noexcept { return !Data.empty(); }
};

class View;

// Copyable weak handle to a ModSlot-managed one-shot DataShare wait request.
class BML_DETAIL_MODULE_LOCAL Handle final {
public:
    Handle() noexcept = default;

    [[nodiscard]] bool IsValid() const noexcept {
        std::shared_ptr<Mod::Detail::DataShareRequestControl> control;
        return m_Ticket.WithControl(control) == BML_OK && control->IsActive();
    }

    [[nodiscard]] Result<void> Cancel() noexcept {
        std::shared_ptr<Mod::Detail::DataShareRequestControl> control;
        const int check = m_Ticket.WithControl(control);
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
// RequestOnce requires the game thread to bind ModSlot ownership; queued callbacks run on the
// thread calling Set() or Remove() (off-thread callbacks must not call game-thread-only ctx.Log()).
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
        auto &raw = bytes.Value();
        if (raw.empty())
            return Result<std::string>::Success(std::string{});
        if (raw.back() == 0)
            raw.pop_back();
        const std::string_view text(reinterpret_cast<const char *>(raw.data()), raw.size());
        if (!BML::Detail::IsText(text))
            return Result<std::string>::Failure(BML_ERROR_TYPE_MISMATCH);
        return Result<std::string>::Success(std::string(text));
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
        const auto &raw = bytes.Value();
        if constexpr (std::same_as<T, bool>) {
            if (raw.size() != 1u || raw[0] > 1u)
                return Result<T>::Failure(BML_ERROR_TYPE_MISMATCH);
            return Result<T>::Success(raw[0] != 0u);
        } else {
            if (raw.size() != sizeof(T))
                return Result<T>::Failure(BML_ERROR_TYPE_MISMATCH);
            T value{};
            std::memcpy(&value, raw.data(), sizeof(T));
            return Result<T>::Success(value);
        }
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
        auto decoded = BML::DataShareCodec<T>::Decode(bytes.Value());
        if constexpr (std::same_as<decltype(decoded), Result<T>>) {
            return decoded;
        } else {
            return decoded ? Result<T>::Success(std::move(*decoded))
                           : Result<T>::Failure(BML_ERROR_TYPE_MISMATCH);
        }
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
    [[nodiscard]] Result<RequestResult> RequestOnce(std::string_view key, Fn &&fn) const try {
        if constexpr (requires { static_cast<bool>(fn); }) {
            if (!static_cast<bool>(fn))
                return Result<RequestResult>::Failure(BML_ERROR_INVALID_PARAMETER);
        }
        if (m_InitError != BML_OK)
            return Result<RequestResult>::Failure(m_InitError);
        if (!Detail::IsValidKey(key))
            return Result<RequestResult>::Failure(BML_ERROR_INVALID_PARAMETER);
        if (!m_Store)
            return Result<RequestResult>::Failure(BML_ERROR_UNAVAILABLE);

        auto adapted = AdaptCallback(std::forward<Fn>(fn));
        const uint64_t slotGen = Mod::Detail::ContextAccess::SlotGeneration(m_Context);
        RequestResult out{};
        const int code = Mod::Detail::ModSlotMap::Instance().WithGameThreadSlot(
            m_Context.Handle(), slotGen, [&](Mod::Detail::ModSlotBase &slot) -> int {
                if (slot.OwnerId.empty())
                    return BML_ERROR_INVALID_PARAMETER;
                const std::string keyText(key);
                const std::string ownerId = slot.OwnerId;
                Store storeRef(m_Store);

                auto control = std::make_shared<Mod::Detail::DataShareRequestControl>(
                    std::move(adapted),
                    [storeRef, ownerId](BML_DataShareRequest request) -> int {
                        return BML_DataShare_CancelRequestForOwner(storeRef.Get(), ownerId.c_str(),
                                                                   request) != 0
                                   ? BML_OK
                                   : BML_ERROR_NOT_FOUND;
                    },
                    m_Context.Handle());
                uint64_t regId = 0;
                uint64_t regGen = 0;
                const int reserveStatus = slot.Owned.Reserve(control, regId, regGen);
                if (reserveStatus != BML_OK)
                    return reserveStatus;
                control->BindReservation(&slot.Owned, regId);
                control->ArmSelfHostReference();

                const BML_DataShareRequest req = BML_DataShare_RequestForOwner(
                    m_Store.Get(), ownerId.c_str(), keyText.c_str(), &Detail::OnRequestCallback,
                    control.get(), &Detail::OnRequestCleanup);
                const auto outcome = control->FinalizeSubmit(req);
                if (outcome == Mod::Detail::DataShareRequestControl::SubmitOutcome::Queued) {
                    out.Outcome = RequestOutcome::Queued;
                    out.Handle = Handle({m_Context.Handle(), slotGen, regId, regGen});
                    return BML_OK;
                }
                if (outcome ==
                    Mod::Detail::DataShareRequestControl::SubmitOutcome::AlreadyCompleted) {
                    out.Outcome = RequestOutcome::AlreadyCompleted;
                    out.Handle = Handle{};
                    return BML_OK;
                }
                return BML_ERROR_FAIL;
            });

        return code == BML_OK ? Result<RequestResult>::Success(std::move(out))
                              : Result<RequestResult>::Failure(code);
    } catch (const std::bad_alloc &) {
        return Result<RequestResult>::Failure(BML_ERROR_OUT_OF_MEMORY);
    } catch (...) {
        return Result<RequestResult>::Failure(BML_ERROR_FAIL);
    }

private:
    template <class Fn>
    Mod::Detail::DataShareRequestControl::CallbackFn AdaptCallback(Fn &&fn) const {
        if constexpr (std::is_invocable_v<Fn &, const BML::Context &, const RequestEvent &>) {
            return [ctx = m_Context, callback = std::forward<Fn>(fn)](
                       const char *cbKey, const void *data, size_t size) mutable {
                const RequestEvent event{
                    cbKey ? std::string_view(cbKey) : std::string_view{},
                    data ? std::span<const uint8_t>(static_cast<const uint8_t *>(data), size)
                         : std::span<const uint8_t>{}};
                std::invoke(callback, ctx, event);
            };
        } else {
            static_assert(std::is_invocable_v<Fn &, const RequestEvent &>,
                          "DataShare::RequestOnce callback must take (const RequestEvent &) or (const Context &, const RequestEvent &)");
            return [callback = std::forward<Fn>(fn)](const char *cbKey, const void *data,
                                                     size_t size) mutable {
                const RequestEvent event{
                    cbKey ? std::string_view(cbKey) : std::string_view{},
                    data ? std::span<const uint8_t>(static_cast<const uint8_t *>(data), size)
                         : std::span<const uint8_t>{}};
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
