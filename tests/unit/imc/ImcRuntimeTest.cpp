#include "AngelScript/ScriptImcCompletion.h"
#include "Imc/ImcRuntime.h"
#include "Loader/ModInvocationGate.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <future>
#include <thread>
#include <utility>
#include <vector>

namespace {

int EchoRpc(BML_ImcRpcId, const BML_ImcMessage *request,
            BML_ImcResponse *response, void *) {
    return BML::ImcRuntime::ResponseWrite(response, request->Data,
                                           request->DataSize,
                                           request->PayloadType);
}

int CountingRpc(BML_ImcRpcId, const BML_ImcMessage *,
                BML_ImcResponse *, void *userdata) {
    static_cast<std::atomic<int> *>(userdata)->fetch_add(1,
                                                        std::memory_order_relaxed);
    return BML_OK;
}

struct RpcMetadataObservation {
    std::atomic<std::uint64_t> MessageId{0};
    std::atomic<std::uint64_t> TimestampNs{0};
};

int ObserveRpcMetadata(BML_ImcRpcId, const BML_ImcMessage *request,
                       BML_ImcResponse *, void *userdata) {
    auto *observation = static_cast<RpcMetadataObservation *>(userdata);
    observation->MessageId.store(request->MessageId, std::memory_order_relaxed);
    observation->TimestampNs.store(request->TimestampNs,
                                   std::memory_order_relaxed);
    return BML_OK;
}

int ReserveResponseWithoutCommit(BML_ImcRpcId, const BML_ImcMessage *,
                                 BML_ImcResponse *response, void *) {
    void *data = nullptr;
    const int status = BML::ImcRuntime::ResponseReserve(response, sizeof(uint32_t),
                                                        &data);
    if (status != BML_OK)
        return status;
    const uint32_t partial = 0xdeadbeefu;
    std::memcpy(data, &partial, sizeof(partial));
    return BML_OK;
}

void CountTopic(BML_ImcTopicId, const BML_ImcMessage *message, void *userdata) {
    auto *count = static_cast<std::atomic<int> *>(userdata);
    count->fetch_add(static_cast<int>(message->DataSize),
                     std::memory_order_relaxed);
}

void ThrowingTopic(BML_ImcTopicId, const BML_ImcMessage *, void *) {
    throw 1;
}

struct CompletionObservation {
    std::atomic<int> Calls{0};
    BML_ImcFuture Future = nullptr;
};

struct CompletionChain {
    BML::ImcRuntime *Runtime = nullptr;
    BML_ImcClient Client = nullptr;
    BML_ImcRpcId Rpc = BML_IMC_INVALID_ID;
    int Limit = 0;
    std::atomic<int> Calls{0};
    std::atomic<int> HandlerCalls{0};
    std::atomic<int> Errors{0};
};

void CountCompletion(BML_ImcFuture future, void *userdata) {
    auto *observation = static_cast<CompletionObservation *>(userdata);
    observation->Future = future;
    observation->Calls.fetch_add(1, std::memory_order_relaxed);
}

void ContinueCompletionChain(BML_ImcFuture future, void *userdata) {
    auto *chain = static_cast<CompletionChain *>(userdata);
    if (chain->Runtime->FutureRelease(future) != BML_OK)
        chain->Errors.fetch_add(1, std::memory_order_relaxed);
    const int completed = chain->Calls.fetch_add(1, std::memory_order_relaxed) + 1;
    if (completed >= chain->Limit)
        return;

    BML_ImcFuture next = nullptr;
    if (chain->Runtime->CallRpc(chain->Client, chain->Rpc, nullptr, nullptr,
                                &next) != BML_OK) {
        chain->Errors.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    if (chain->Runtime->FutureOnComplete(chain->Client, next,
                                         ContinueCompletionChain,
                                         chain) != BML_OK) {
        chain->Errors.fetch_add(1, std::memory_order_relaxed);
        (void)chain->Runtime->FutureRelease(next);
    }
}

class ImcRuntimeTest : public testing::Test {
protected:
    void SetUp() override {
        ASSERT_EQ(m_Runtime.OpenClient("test.provider", &m_Provider), BML_OK);
        ASSERT_EQ(m_Runtime.OpenClient("test.consumer", &m_Consumer), BML_OK);
    }

    void TearDown() override {
        if (m_Consumer)
            m_Runtime.CloseClient(m_Consumer);
        if (m_Provider)
            m_Runtime.CloseClient(m_Provider);
    }

    BML::ImcRuntime m_Runtime;
    BML_ImcClient m_Provider = nullptr;
    BML_ImcClient m_Consumer = nullptr;
};

TEST_F(ImcRuntimeTest, ResolvesStableIdsAndRejectsInvalidNames) {
    BML_ImcRpcId providerId = 0;
    BML_ImcRpcId consumerId = 0;
    EXPECT_EQ(m_Runtime.GetRpcId(m_Provider, "sample/v1/rpc/echo", &providerId),
              BML_OK);
    EXPECT_EQ(m_Runtime.GetRpcId(m_Consumer, "sample/v1/rpc/echo", &consumerId),
              BML_OK);
    EXPECT_NE(providerId, BML_IMC_INVALID_ID);
    EXPECT_EQ(providerId, consumerId);
    EXPECT_EQ(m_Runtime.GetRpcId(m_Consumer, "", &consumerId),
              BML_ERROR_INVALID_PARAMETER);
}

TEST_F(ImcRuntimeTest, RpcAvailabilityTracksTheCurrentHandlerWithoutInvokingIt) {
    BML_ImcRpcId rpc = BML_IMC_INVALID_ID;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Consumer, "sample/v1/rpc/optional", &rpc),
              BML_OK);

    int available = -1;
    ASSERT_EQ(m_Runtime.IsRpcAvailable(m_Consumer, rpc, &available), BML_OK);
    EXPECT_EQ(available, 0);
    EXPECT_EQ(m_Runtime.IsRpcAvailable(m_Consumer, BML_IMC_INVALID_ID, &available),
              BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(m_Runtime.IsRpcAvailable(m_Consumer, rpc, nullptr),
              BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(m_Runtime.IsRpcAvailable(nullptr, rpc, &available),
              BML_ERROR_INVALID_HANDLE);

    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, nullptr, EchoRpc, nullptr),
              BML_OK);
    ASSERT_EQ(m_Runtime.IsRpcAvailable(m_Consumer, rpc, &available), BML_OK);
    EXPECT_EQ(available, 1);

    ASSERT_EQ(m_Runtime.UnregisterRpc(m_Provider, rpc), BML_OK);
    ASSERT_EQ(m_Runtime.IsRpcAvailable(m_Consumer, rpc, &available), BML_OK);
    EXPECT_EQ(available, 0);
}

TEST_F(ImcRuntimeTest, UnregisterRpcRejectsClosedClientsRegardlessOfFutureLifetime) {
    BML_ImcRpcId rpc{};
    ASSERT_EQ(m_Runtime.GetRpcId(m_Consumer, "sample/v1/rpc/reuse", &rpc), BML_OK);
    for (bool retainFuture : {false, true}) {
        SCOPED_TRACE(retainFuture);
        BML_ImcClient original{};
        ASSERT_EQ(m_Runtime.OpenClient("original", &original), BML_OK);
        ASSERT_EQ(m_Runtime.RegisterRpc(original, rpc, nullptr, EchoRpc, nullptr), BML_OK);
        BML_ImcFuture future{};
        if (retainFuture)
            ASSERT_EQ(m_Runtime.CallRpc(original, rpc, nullptr, nullptr, &future), BML_OK);

        ASSERT_EQ(m_Runtime.CloseClient(original), BML_OK);
        EXPECT_EQ(m_Runtime.UnregisterRpc(original, rpc), BML_ERROR_INVALID_HANDLE);
        EXPECT_EQ(m_Runtime.UnregisterRpc(m_Consumer, rpc), BML_ERROR_NOT_FOUND);

        ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, nullptr, EchoRpc, nullptr), BML_OK);
        EXPECT_EQ(m_Runtime.UnregisterRpc(original, rpc), BML_ERROR_INVALID_HANDLE);
        EXPECT_EQ(m_Runtime.UnregisterRpc(m_Consumer, rpc), BML_ERROR_ACCESS_DENIED);
        if (retainFuture) {
            EXPECT_EQ(m_Runtime.FutureAwait(future, 0), BML_OK);
            EXPECT_EQ(m_Runtime.FutureRelease(future), BML_OK);
            EXPECT_EQ(m_Runtime.UnregisterRpc(original, rpc), BML_ERROR_INVALID_HANDLE);
        }
        int available = 0;
        EXPECT_EQ(m_Runtime.IsRpcAvailable(m_Consumer, rpc, &available), BML_OK);
        EXPECT_EQ(available, 1);
        EXPECT_EQ(m_Runtime.UnregisterRpc(m_Provider, rpc), BML_OK);
    }
}

TEST_F(ImcRuntimeTest, UnsubscribeRejectsClosedClientsRegardlessOfFutureLifetime) {
    BML_ImcRpcId rpc{};
    BML_ImcTopicId topic{};
    ASSERT_EQ(m_Runtime.GetRpcId(m_Consumer, "sample/v1/rpc/sub-reuse", &rpc), BML_OK);
    ASSERT_EQ(m_Runtime.GetTopicId(m_Consumer, "sample/v1/topic/sub-reuse", &topic), BML_OK);
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, nullptr, EchoRpc, nullptr), BML_OK);

    std::atomic<int> count{0};
    BML_ImcSubscription consumerSub{};
    ASSERT_EQ(m_Runtime.Subscribe(m_Consumer, topic, nullptr,
                                  CountTopic, &count, &consumerSub),
              BML_OK);

    for (bool retainFuture : {false, true}) {
        SCOPED_TRACE(retainFuture);
        BML_ImcClient original{};
        ASSERT_EQ(m_Runtime.OpenClient("original", &original), BML_OK);
        BML_ImcFuture future{};
        if (retainFuture)
            ASSERT_EQ(m_Runtime.CallRpc(original, rpc, nullptr, nullptr, &future), BML_OK);

        ASSERT_EQ(m_Runtime.CloseClient(original), BML_OK);
        EXPECT_EQ(m_Runtime.Unsubscribe(original, consumerSub), BML_ERROR_INVALID_HANDLE);
        if (retainFuture) {
            EXPECT_EQ(m_Runtime.FutureAwait(future, 0), BML_OK);
            EXPECT_EQ(m_Runtime.FutureRelease(future), BML_OK);
            EXPECT_EQ(m_Runtime.Unsubscribe(original, consumerSub), BML_ERROR_INVALID_HANDLE);
        }
    }

    EXPECT_EQ(m_Runtime.Unsubscribe(m_Consumer, consumerSub), BML_OK);
    EXPECT_EQ(m_Runtime.UnregisterRpc(m_Provider, rpc), BML_OK);
}

TEST(ImcClientHandleTest, ClosedHandleNeverAliasesANewerClient) {
    BML::ImcRuntime runtime;
    BML_ImcClient stale = nullptr;
    ASSERT_EQ(runtime.OpenClient("stale.client", &stale), BML_OK);
    ASSERT_EQ(runtime.CloseClient(stale), BML_OK);

    for (int index = 0; index < 64; ++index) {
        BML_ImcClient live = nullptr;
        ASSERT_EQ(runtime.OpenClient("live.client", &live), BML_OK);
        ASSERT_NE(live, stale);
        BML_ImcRpcId id = BML_IMC_INVALID_ID;
        ASSERT_EQ(runtime.GetRpcId(stale, "sample/v1/rpc/stale-client", &id),
                  BML_ERROR_INVALID_HANDLE);
        EXPECT_EQ(runtime.CloseClient(live), BML_OK);
    }
}

TEST(ImcOpaqueHandleTokenTest, DoesNotAliasAcrossRuntimeLifetimes) {
    BML_ImcClient staleClient = nullptr;
    BML_ImcSubscription staleSubscription = nullptr;
    {
        BML::ImcRuntime runtime;
        BML_ImcClient provider = nullptr;
        ASSERT_EQ(runtime.OpenClient("first.provider", &provider), BML_OK);
        ASSERT_EQ(runtime.OpenClient("first.consumer", &staleClient), BML_OK);
        BML_ImcTopicId topic = BML_IMC_INVALID_ID;
        ASSERT_EQ(runtime.GetTopicId(provider, "sample/v1/topic/runtime-token", &topic),
                  BML_OK);
        std::atomic<int> delivered{0};
        ASSERT_EQ(runtime.Subscribe(staleClient, topic, nullptr, CountTopic,
                                    &delivered, &staleSubscription), BML_OK);
        ASSERT_EQ(runtime.Unsubscribe(staleClient, staleSubscription), BML_OK);
        ASSERT_EQ(runtime.CloseClient(staleClient), BML_OK);
        ASSERT_EQ(runtime.CloseClient(provider), BML_OK);
    }

    BML::ImcRuntime runtime;
    BML_ImcClient provider = nullptr;
    BML_ImcClient liveClient = nullptr;
    ASSERT_EQ(runtime.OpenClient("second.provider", &provider), BML_OK);
    ASSERT_EQ(runtime.OpenClient("second.consumer", &liveClient), BML_OK);
    EXPECT_NE(liveClient, staleClient);
    BML_ImcRpcId rpc = BML_IMC_INVALID_ID;
    EXPECT_EQ(runtime.GetRpcId(staleClient, "sample/v1/rpc/stale-runtime", &rpc),
              BML_ERROR_INVALID_HANDLE);
    std::uint64_t dropped = 0;
    EXPECT_EQ(runtime.GetSubscriptionDroppedCount(liveClient, staleSubscription,
                                                  &dropped),
              BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(runtime.CloseClient(liveClient), BML_OK);
    EXPECT_EQ(runtime.CloseClient(provider), BML_OK);
}

TEST_F(ImcRuntimeTest, CallerThreadRpcReturnsTypedPayloadWithoutQueueing) {
    BML_ImcRpcId rpc = 0;
    BML_ImcPayloadTypeId payloadType = 0;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "sample/v1/rpc/echo", &rpc), BML_OK);
    ASSERT_EQ(m_Runtime.GetPayloadTypeId(m_Provider, "sample/v1/payload/bytes",
                                        &payloadType), BML_OK);
    BML_ImcRpcRegistrationOptions registration =
        BML_IMC_RPC_REGISTRATION_OPTIONS_INIT;
    registration.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, &registration, EchoRpc, nullptr),
              BML_OK);

    const uint32_t value = 0x1234abcdu;
    BML_ImcMessage request = BML_IMC_MESSAGE_INIT;
    request.Data = &value;
    request.DataSize = sizeof(value);
    request.PayloadType = payloadType;
    BML_ImcFuture future = nullptr;
    ASSERT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, &request, nullptr, &future), BML_OK);

    BML_ImcFutureState state = BML_IMC_FUTURE_PENDING;
    EXPECT_EQ(m_Runtime.FutureGetState(future, &state), BML_OK);
    EXPECT_EQ(state, BML_IMC_FUTURE_READY);
    BML_ImcMessage result = BML_IMC_MESSAGE_INIT;
    ASSERT_EQ(m_Runtime.FutureGetResult(future, &result), BML_OK);
    ASSERT_EQ(result.DataSize, sizeof(value));
    EXPECT_EQ(result.PayloadType, payloadType);
    EXPECT_EQ(std::memcmp(result.Data, &value, sizeof(value)), 0);
    EXPECT_EQ(m_Runtime.FutureRelease(future), BML_OK);
    EXPECT_EQ(m_Runtime.UnregisterRpc(m_Provider, rpc), BML_OK);
}

TEST_F(ImcRuntimeTest, UncommittedResponseBytesAreNotPublished) {
    BML_ImcRpcId rpc = BML_IMC_INVALID_ID;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider,
                                "sample/v1/rpc/uncommitted-response", &rpc),
              BML_OK);
    BML_ImcRpcRegistrationOptions registration =
        BML_IMC_RPC_REGISTRATION_OPTIONS_INIT;
    registration.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, &registration,
                                    ReserveResponseWithoutCommit, nullptr),
              BML_OK);

    BML_ImcFuture future = nullptr;
    ASSERT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &future),
              BML_OK);
    BML_ImcMessage result = BML_IMC_MESSAGE_INIT;
    ASSERT_EQ(m_Runtime.FutureGetResult(future, &result), BML_OK);
    EXPECT_EQ(result.DataSize, 0u);
    EXPECT_EQ(result.PayloadType, BML_IMC_INVALID_ID);
    EXPECT_EQ(m_Runtime.FutureRelease(future), BML_OK);
}

TEST_F(ImcRuntimeTest, GameThreadRpcQueuesWorkersAndMainThreadNeverBlocks) {
    BML_ImcRpcId rpc = 0;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "sample/v1/rpc/queued", &rpc), BML_OK);
    std::atomic<int> calls{0};
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, nullptr, CountingRpc, &calls),
              BML_OK);

    BML_ImcFuture future = nullptr;
    std::thread worker([&] {
        EXPECT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &future),
                  BML_OK);
    });
    worker.join();
    ASSERT_NE(future, nullptr);
    EXPECT_EQ(m_Runtime.FutureAwait(future, 0), BML_ERROR_BUSY);
    EXPECT_EQ(m_Runtime.FutureAwait(future, 100), BML_ERROR_WRONG_THREAD);
    EXPECT_EQ(calls.load(std::memory_order_relaxed), 0);
    m_Runtime.Pump();
    EXPECT_EQ(calls.load(std::memory_order_relaxed), 1);
    EXPECT_EQ(m_Runtime.FutureAwait(future, 0), BML_OK);
    EXPECT_EQ(m_Runtime.FutureRelease(future), BML_OK);
}

TEST_F(ImcRuntimeTest, QueuedRpcPreservesCallerMessageMetadata) {
    BML_ImcRpcId rpc = 0;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "sample/v1/rpc/metadata", &rpc),
              BML_OK);
    RpcMetadataObservation observation;
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, nullptr, ObserveRpcMetadata,
                                    &observation), BML_OK);

    constexpr std::uint64_t MessageId = UINT64_C(0x123456789abcdef0);
    constexpr std::uint64_t Timestamp = UINT64_C(0x0fedcba987654321);
    BML_ImcMessage request = BML_IMC_MESSAGE_INIT;
    request.MessageId = MessageId;
    request.TimestampNs = Timestamp;
    BML_ImcFuture future = nullptr;
    std::thread worker([&] {
        EXPECT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, &request, nullptr, &future),
                  BML_OK);
    });
    worker.join();

    m_Runtime.Pump();
    EXPECT_EQ(observation.MessageId.load(std::memory_order_relaxed), MessageId);
    EXPECT_EQ(observation.TimestampNs.load(std::memory_order_relaxed), Timestamp);
    EXPECT_EQ(m_Runtime.FutureRelease(future), BML_OK);
}

TEST_F(ImcRuntimeTest, ReleasedQueuedFutureIsImmediatelyInvalid) {
    BML_ImcRpcId rpc = 0;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "sample/v1/rpc/released", &rpc),
              BML_OK);
    std::atomic<int> calls{0};
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, nullptr, CountingRpc, &calls),
              BML_OK);

    BML_ImcFuture future = nullptr;
    std::thread worker([&] {
        EXPECT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &future),
                  BML_OK);
    });
    worker.join();
    ASSERT_NE(future, nullptr);
    ASSERT_EQ(m_Runtime.FutureRelease(future), BML_OK);
    BML_ImcFutureState state = BML_IMC_FUTURE_PENDING;
    EXPECT_EQ(m_Runtime.FutureGetState(future, &state), BML_ERROR_INVALID_HANDLE);
    m_Runtime.Pump();
    EXPECT_EQ(calls.load(std::memory_order_relaxed), 1);
}

TEST_F(ImcRuntimeTest, RecycledFuturePoolSlotDoesNotReviveStaleHandle) {
    BML_ImcRpcId rpc = 0;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "sample/v1/rpc/future-generation", &rpc),
              BML_OK);
    BML_ImcRpcRegistrationOptions options = BML_IMC_RPC_REGISTRATION_OPTIONS_INIT;
    options.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    std::atomic<int> calls{0};
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, &options, CountingRpc, &calls),
              BML_OK);

    BML_ImcFuture stale = nullptr;
    ASSERT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &stale), BML_OK);
    ASSERT_EQ(m_Runtime.FutureRelease(stale), BML_OK);
    for (int index = 0; index < 4095; ++index) {
        BML_ImcFuture intermediate = nullptr;
        ASSERT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &intermediate),
                  BML_OK);
        ASSERT_EQ(m_Runtime.FutureRelease(intermediate), BML_OK);
    }
    BML_ImcFuture live = nullptr;
    ASSERT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &live), BML_OK);
    EXPECT_NE(live, stale);
    BML_ImcFutureState state = BML_IMC_FUTURE_PENDING;
    EXPECT_EQ(m_Runtime.FutureGetState(stale, &state), BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(m_Runtime.FutureRelease(live), BML_OK);
}

TEST(ImcFutureTokenTest, DoesNotAliasAcrossRuntimeLifetimes) {
    BML_ImcFuture stale = nullptr;
    {
        BML::ImcRuntime runtime;
        BML_ImcClient provider = nullptr;
        BML_ImcClient consumer = nullptr;
        ASSERT_EQ(runtime.OpenClient("first.provider", &provider), BML_OK);
        ASSERT_EQ(runtime.OpenClient("first.consumer", &consumer), BML_OK);
        BML_ImcRpcId rpc = 0;
        ASSERT_EQ(runtime.GetRpcId(provider, "sample/v1/rpc/runtime-generation", &rpc),
                  BML_OK);
        BML_ImcRpcRegistrationOptions options = BML_IMC_RPC_REGISTRATION_OPTIONS_INIT;
        options.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
        std::atomic<int> calls{0};
        ASSERT_EQ(runtime.RegisterRpc(provider, rpc, &options, CountingRpc, &calls),
                  BML_OK);
        ASSERT_EQ(runtime.CallRpc(consumer, rpc, nullptr, nullptr, &stale), BML_OK);
        ASSERT_EQ(runtime.FutureRelease(stale), BML_OK);
        ASSERT_EQ(runtime.CloseClient(consumer), BML_OK);
        ASSERT_EQ(runtime.CloseClient(provider), BML_OK);
    }

    BML::ImcRuntime runtime;
    BML_ImcClient provider = nullptr;
    BML_ImcClient consumer = nullptr;
    ASSERT_EQ(runtime.OpenClient("second.provider", &provider), BML_OK);
    ASSERT_EQ(runtime.OpenClient("second.consumer", &consumer), BML_OK);
    BML_ImcRpcId rpc = 0;
    ASSERT_EQ(runtime.GetRpcId(provider, "sample/v1/rpc/runtime-generation", &rpc),
              BML_OK);
    BML_ImcRpcRegistrationOptions options = BML_IMC_RPC_REGISTRATION_OPTIONS_INIT;
    options.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    std::atomic<int> calls{0};
    ASSERT_EQ(runtime.RegisterRpc(provider, rpc, &options, CountingRpc, &calls),
              BML_OK);
    BML_ImcFuture live = nullptr;
    ASSERT_EQ(runtime.CallRpc(consumer, rpc, nullptr, nullptr, &live), BML_OK);
    EXPECT_NE(live, stale);
    BML_ImcFutureState state = BML_IMC_FUTURE_PENDING;
    EXPECT_EQ(runtime.FutureGetState(stale, &state), BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(runtime.FutureRelease(live), BML_OK);
    EXPECT_EQ(runtime.CloseClient(consumer), BML_OK);
    EXPECT_EQ(runtime.CloseClient(provider), BML_OK);
}

TEST_F(ImcRuntimeTest, QueuedRpcCanBeCancelledOrExpireBeforeDispatch) {
    BML_ImcRpcId rpc = 0;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "sample/v1/rpc/cancellable", &rpc),
              BML_OK);
    std::atomic<int> calls{0};
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, nullptr, CountingRpc, &calls),
              BML_OK);

    BML_ImcFuture cancelled = nullptr;
    std::thread cancelWorker([&] {
        EXPECT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &cancelled),
                  BML_OK);
    });
    cancelWorker.join();
    ASSERT_EQ(m_Runtime.FutureCancel(cancelled), BML_OK);
    m_Runtime.Pump();
    EXPECT_EQ(calls.load(std::memory_order_relaxed), 0);
    EXPECT_EQ(m_Runtime.FutureAwait(cancelled, 0), BML_ERROR_CANCELLED);
    EXPECT_EQ(m_Runtime.FutureRelease(cancelled), BML_OK);

    BML_ImcCallOptions immediateTimeout = BML_IMC_CALL_OPTIONS_INIT;
    immediateTimeout.TimeoutMs = 0;
    BML_ImcFuture expired = nullptr;
    std::thread timeoutWorker([&] {
        EXPECT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, &immediateTimeout,
                                   &expired), BML_OK);
    });
    timeoutWorker.join();
    m_Runtime.Pump();
    EXPECT_EQ(calls.load(std::memory_order_relaxed), 0);
    EXPECT_EQ(m_Runtime.FutureAwait(expired, 0), BML_ERROR_TIMEOUT);
    EXPECT_EQ(m_Runtime.FutureRelease(expired), BML_OK);
}

TEST_F(ImcRuntimeTest, CompletionCallbacksRunFromPump) {
    BML_ImcRpcId rpc = 0;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "sample/v1/rpc/callback", &rpc),
              BML_OK);
    BML_ImcRpcRegistrationOptions registration =
        BML_IMC_RPC_REGISTRATION_OPTIONS_INIT;
    registration.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, &registration, EchoRpc, nullptr),
              BML_OK);
    BML_ImcFuture future = nullptr;
    ASSERT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &future), BML_OK);
    CompletionObservation callbacks;
    ASSERT_EQ(m_Runtime.FutureOnComplete(m_Consumer, future, CountCompletion,
                                        &callbacks), BML_OK);
    EXPECT_EQ(callbacks.Calls.load(std::memory_order_relaxed), 0);
    m_Runtime.Pump();
    EXPECT_EQ(callbacks.Calls.load(std::memory_order_relaxed), 1);
    EXPECT_EQ(callbacks.Future, future);
    EXPECT_EQ(m_Runtime.FutureRelease(future), BML_OK);
}

TEST_F(ImcRuntimeTest, ReleasedFuturesNeverDispatchPendingCompletions) {
    BML_ImcRpcId rpc{};
    std::atomic<int> calls{0};
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "release", &rpc), BML_OK);
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, nullptr, CountingRpc, &calls), BML_OK);
    enum Scenario { Pending, AlreadyQueued, Cancelled, Retained };
    for (auto scenario : {Pending, AlreadyQueued, Cancelled, Retained}) {
        SCOPED_TRACE(scenario);
        CompletionObservation observed;
        BML_ImcFuture future{};
        ASSERT_EQ(std::async(std::launch::async, [&] {
            return m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &future);
        }).get(), BML_OK);
        ASSERT_EQ(m_Runtime.FutureOnComplete(m_Consumer, future, CountCompletion, &observed), BML_OK);
        if (scenario == AlreadyQueued)
            m_Runtime.Pump(1, 0, 0);
        if (scenario == Cancelled)
            ASSERT_EQ(m_Runtime.FutureCancel(future), BML_OK);
        if (scenario != Retained)
            ASSERT_EQ(m_Runtime.FutureRelease(future), BML_OK);
        m_Runtime.Pump();
        EXPECT_EQ(observed.Calls.load(), scenario == Retained ? 1 : 0);
        if (scenario == Retained) {
            EXPECT_EQ(observed.Future, future);
            EXPECT_EQ(m_Runtime.FutureAwait(future, 0), BML_OK);
            EXPECT_EQ(m_Runtime.FutureRelease(future), BML_OK);
        }
        EXPECT_EQ(m_Runtime.FutureRelease(future), BML_ERROR_INVALID_HANDLE);
    }
    // Releasing observation does not cancel the actual work.
    EXPECT_EQ(calls.load(), 3);
}

TEST_F(ImcRuntimeTest, CompletionCanFinishDuringConcurrentFutureRelease) {
    BML_ImcRpcId rpc{};
    std::atomic<int> calls{0};
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "in-flight", &rpc), BML_OK);
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, nullptr, CountingRpc, &calls), BML_OK);
    BML_ImcFuture future{};
    ASSERT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &future), BML_OK);
    struct Data {
        BML::ImcRuntime *Runtime;
        bool Finished = false;
    } data{&m_Runtime};
    ASSERT_EQ(m_Runtime.FutureOnComplete(m_Consumer, future,
        [](BML_ImcFuture handle, void *userdata) {
            auto &data = *static_cast<Data *>(userdata);
            EXPECT_EQ(data.Runtime->FutureAwait(handle, 0), BML_OK);
            EXPECT_EQ(std::async(std::launch::async, [&] {
                return data.Runtime->FutureRelease(handle);
            }).get(), BML_OK);
            data.Finished = true;
        }, &data), BML_OK);
    m_Runtime.Pump();
    EXPECT_TRUE(data.Finished);
    EXPECT_EQ(m_Runtime.FutureAwait(future, 0), BML_ERROR_INVALID_HANDLE);
}

TEST_F(ImcRuntimeTest, PumpBoundsSelfReplenishingCompletionCallbacks) {
    BML_ImcRpcId rpc = BML_IMC_INVALID_ID;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider,
                                "sample/v1/rpc/completion-chain", &rpc),
              BML_OK);
    BML_ImcRpcRegistrationOptions registration =
        BML_IMC_RPC_REGISTRATION_OPTIONS_INIT;
    registration.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    CompletionChain chain;
    chain.Runtime = &m_Runtime;
    chain.Client = m_Consumer;
    chain.Rpc = rpc;
    chain.Limit = 600;
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, &registration, CountingRpc,
                                    &chain.HandlerCalls), BML_OK);

    BML_ImcFuture first = nullptr;
    ASSERT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &first), BML_OK);
    ASSERT_EQ(m_Runtime.FutureOnComplete(m_Consumer, first,
                                        ContinueCompletionChain, &chain),
              BML_OK);

    m_Runtime.Pump();
    EXPECT_EQ(chain.Calls.load(std::memory_order_relaxed), 256);
    while (chain.Calls.load(std::memory_order_relaxed) < chain.Limit)
        m_Runtime.Pump();
    EXPECT_EQ(chain.Calls.load(std::memory_order_relaxed), chain.Limit);
    EXPECT_EQ(chain.HandlerCalls.load(std::memory_order_relaxed), chain.Limit);
    EXPECT_EQ(chain.Errors.load(std::memory_order_relaxed), 0);
}

TEST_F(ImcRuntimeTest, TopicBackpressureDropsOldestAndChecksPayloadType) {
    BML_ImcTopicId topic = 0;
    BML_ImcPayloadTypeId acceptedType = 0;
    BML_ImcPayloadTypeId rejectedType = 0;
    ASSERT_EQ(m_Runtime.GetTopicId(m_Provider, "sample/v1/topic/updates", &topic),
              BML_OK);
    ASSERT_EQ(m_Runtime.GetPayloadTypeId(m_Provider, "sample/v1/payload/update",
                                        &acceptedType), BML_OK);
    ASSERT_EQ(m_Runtime.GetPayloadTypeId(m_Provider, "sample/v1/payload/other",
                                        &rejectedType), BML_OK);
    size_t subscribers = 99;
    ASSERT_EQ(m_Runtime.GetTopicSubscriberCount(m_Provider, topic, &subscribers), BML_OK);
    EXPECT_EQ(subscribers, 0u);
    BML_ImcSubscribeOptions options = BML_IMC_SUBSCRIBE_OPTIONS_INIT;
    options.Capacity = 2;
    options.ExpectedPayloadType = acceptedType;
    std::atomic<int> bytes{0};
    BML_ImcSubscription subscription = nullptr;
    ASSERT_EQ(m_Runtime.Subscribe(m_Consumer, topic, &options, CountTopic, &bytes,
                                 &subscription), BML_OK);
    ASSERT_EQ(m_Runtime.GetTopicSubscriberCount(m_Provider, topic, &subscribers), BML_OK);
    EXPECT_EQ(subscribers, 1u);

    const uint8_t byte = 1;
    BML_ImcMessage message = BML_IMC_MESSAGE_INIT;
    message.Data = &byte;
    message.DataSize = sizeof(byte);
    message.PayloadType = acceptedType;
    for (int i = 0; i < 3; ++i)
        EXPECT_EQ(m_Runtime.Publish(m_Provider, topic, &message, nullptr), BML_OK);
    message.PayloadType = rejectedType;
    EXPECT_EQ(m_Runtime.Publish(m_Provider, topic, &message, nullptr), BML_OK);
    m_Runtime.Pump();
    EXPECT_EQ(bytes.load(std::memory_order_relaxed), 2);

    BML_ImcStats stats{sizeof(BML_ImcStats)};
    ASSERT_EQ(m_Runtime.GetStats(m_Consumer, &stats), BML_OK);
    EXPECT_EQ(stats.MessagesPublished, 4u);
    EXPECT_GE(stats.MessagesDropped, 2u);
    uint64_t subscriptionDropped = 0;
    ASSERT_EQ(m_Runtime.GetSubscriptionDroppedCount(m_Consumer, subscription, &subscriptionDropped), BML_OK);
    EXPECT_EQ(subscriptionDropped, 2u);
    EXPECT_EQ(m_Runtime.Unsubscribe(m_Consumer, subscription), BML_OK);
    ASSERT_EQ(m_Runtime.GetTopicSubscriberCount(m_Provider, topic, &subscribers), BML_OK);
    EXPECT_EQ(subscribers, 0u);
}

TEST_F(ImcRuntimeTest, CallerThreadTopicReportsHandlerFailureAccurately) {
    BML_ImcTopicId topic = BML_IMC_INVALID_ID;
    ASSERT_EQ(m_Runtime.GetTopicId(m_Provider,
                                  "sample/v1/topic/handler-failure", &topic),
              BML_OK);
    BML_ImcSubscribeOptions options = BML_IMC_SUBSCRIBE_OPTIONS_INIT;
    options.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    BML_ImcSubscription subscription = nullptr;
    ASSERT_EQ(m_Runtime.Subscribe(m_Consumer, topic, &options, ThrowingTopic,
                                  nullptr, &subscription), BML_OK);

    const std::uint8_t byte = 1;
    BML_ImcMessage message = BML_IMC_MESSAGE_INIT;
    message.Data = &byte;
    message.DataSize = sizeof(byte);
    std::size_t delivered = 99;
    EXPECT_EQ(m_Runtime.Publish(m_Provider, topic, &message, &delivered),
              BML_ERROR_IMC_TARGET_EXECUTION_FAILED);
    EXPECT_EQ(delivered, 0u);
    std::uint64_t dropped = 0;
    ASSERT_EQ(m_Runtime.GetSubscriptionDroppedCount(m_Consumer, subscription,
                                                    &dropped), BML_OK);
    EXPECT_EQ(dropped, 1u);
    EXPECT_EQ(m_Runtime.Unsubscribe(m_Consumer, subscription), BML_OK);
}

TEST_F(ImcRuntimeTest, UnsubscribedHandleNeverAliasesANewerSubscription) {
    BML_ImcTopicId topic = BML_IMC_INVALID_ID;
    ASSERT_EQ(m_Runtime.GetTopicId(m_Provider,
                                  "sample/v1/topic/stale-subscription", &topic),
              BML_OK);
    std::atomic<int> delivered{0};
    BML_ImcSubscription stale = nullptr;
    ASSERT_EQ(m_Runtime.Subscribe(m_Consumer, topic, nullptr, CountTopic,
                                  &delivered, &stale), BML_OK);
    ASSERT_EQ(m_Runtime.Unsubscribe(m_Consumer, stale), BML_OK);

    for (int index = 0; index < 64; ++index) {
        BML_ImcSubscription live = nullptr;
        ASSERT_EQ(m_Runtime.Subscribe(m_Consumer, topic, nullptr, CountTopic,
                                      &delivered, &live), BML_OK);
        ASSERT_NE(live, stale);
        std::uint64_t dropped = 0;
        ASSERT_EQ(m_Runtime.GetSubscriptionDroppedCount(m_Consumer, stale,
                                                        &dropped),
                  BML_ERROR_INVALID_HANDLE);
        EXPECT_EQ(m_Runtime.Unsubscribe(m_Consumer, live), BML_OK);
    }
}

TEST_F(ImcRuntimeTest, SubscribeValidatesBackpressureAndAcceptsCapacityOne) {
    BML_ImcTopicId topic = 0;
    ASSERT_EQ(m_Runtime.GetTopicId(m_Provider, "sample/v1/topic/options", &topic),
              BML_OK);
    BML_ImcSubscribeOptions options = BML_IMC_SUBSCRIBE_OPTIONS_INIT;
    options.Backpressure = static_cast<BML_ImcBackpressure>(99);
    BML_ImcSubscription subscription = nullptr;
    EXPECT_EQ(m_Runtime.Subscribe(m_Consumer, topic, &options, CountTopic, nullptr,
                                 &subscription),
              BML_ERROR_INVALID_PARAMETER);
    EXPECT_EQ(subscription, nullptr);

    std::atomic<int> bytes{0};
    options.Backpressure = BML_IMC_BACKPRESSURE_DROP_OLDEST;
    options.Capacity = 1;
    ASSERT_EQ(m_Runtime.Subscribe(m_Consumer, topic, &options, CountTopic, &bytes,
                                 &subscription),
              BML_OK);
    const std::uint8_t byte = 1;
    BML_ImcMessage message = BML_IMC_MESSAGE_INIT;
    message.Data = &byte;
    message.DataSize = sizeof(byte);
    EXPECT_EQ(m_Runtime.Publish(m_Provider, topic, &message, nullptr), BML_OK);
    EXPECT_EQ(m_Runtime.Publish(m_Provider, topic, &message, nullptr), BML_OK);
    std::uint64_t dropped = 0;
    EXPECT_EQ(m_Runtime.GetSubscriptionDroppedCount(m_Consumer, subscription,
                                                    &dropped), BML_OK);
    EXPECT_EQ(dropped, 1u);
    m_Runtime.Pump();
    EXPECT_EQ(bytes.load(std::memory_order_relaxed), 1);
    EXPECT_EQ(m_Runtime.Unsubscribe(m_Consumer, subscription), BML_OK);
}

TEST_F(ImcRuntimeTest, NonPowerOfTwoCapacityIsAnExactLogicalBound) {
    BML_ImcTopicId topic = 0;
    ASSERT_EQ(m_Runtime.GetTopicId(m_Provider, "sample/v1/topic/capacity-three",
                                  &topic), BML_OK);
    BML_ImcSubscribeOptions options = BML_IMC_SUBSCRIBE_OPTIONS_INIT;
    options.Capacity = 3;
    std::atomic<int> bytes{0};
    BML_ImcSubscription subscription = nullptr;
    ASSERT_EQ(m_Runtime.Subscribe(m_Consumer, topic, &options, CountTopic, &bytes,
                                 &subscription), BML_OK);
    const std::uint8_t byte = 1;
    BML_ImcMessage message = BML_IMC_MESSAGE_INIT;
    message.Data = &byte;
    message.DataSize = sizeof(byte);
    for (int index = 0; index < 4; ++index)
        EXPECT_EQ(m_Runtime.Publish(m_Provider, topic, &message, nullptr), BML_OK);
    std::uint64_t dropped = 0;
    EXPECT_EQ(m_Runtime.GetSubscriptionDroppedCount(m_Consumer, subscription,
                                                    &dropped), BML_OK);
    EXPECT_EQ(dropped, 1u);
    m_Runtime.Pump();
    EXPECT_EQ(bytes.load(std::memory_order_relaxed), 3);
    EXPECT_EQ(m_Runtime.Unsubscribe(m_Consumer, subscription), BML_OK);
}

TEST_F(ImcRuntimeTest, TopicWithoutSubscribersDoesNotConsumeMessagePool) {
    BML_ImcTopicId saturatedTopic = BML_IMC_INVALID_ID;
    BML_ImcTopicId emptyTopic = BML_IMC_INVALID_ID;
    ASSERT_EQ(m_Runtime.GetTopicId(m_Provider,
                                  "sample/v1/topic/saturated-pool",
                                  &saturatedTopic), BML_OK);
    ASSERT_EQ(m_Runtime.GetTopicId(m_Provider,
                                  "sample/v1/topic/no-subscribers",
                                  &emptyTopic), BML_OK);
    BML_ImcSubscribeOptions options = BML_IMC_SUBSCRIBE_OPTIONS_INIT;
    options.Capacity = 4096;
    options.Backpressure = BML_IMC_BACKPRESSURE_DROP_NEWEST;
    std::atomic<int> deliveredBytes{0};
    BML_ImcSubscription subscription = nullptr;
    ASSERT_EQ(m_Runtime.Subscribe(m_Consumer, saturatedTopic, &options,
                                  CountTopic, &deliveredBytes, &subscription),
              BML_OK);

    BML_ImcMessage message = BML_IMC_MESSAGE_INIT;
    for (int index = 0; index < 4096; ++index) {
        const int status = m_Runtime.Publish(m_Provider, saturatedTopic,
                                             &message, nullptr);
        ASSERT_EQ(status, BML_OK) << "message index " << index;
    }

    std::size_t delivered = 99;
    EXPECT_EQ(m_Runtime.Publish(m_Provider, emptyTopic, &message, &delivered),
              BML_OK);
    EXPECT_EQ(delivered, 0u);
    EXPECT_EQ(m_Runtime.Unsubscribe(m_Consumer, subscription), BML_OK);
}

TEST_F(ImcRuntimeTest, TopicBackpressurePoliciesHaveDistinctOverflowResults) {
    BML_ImcTopicId topic = 0;
    ASSERT_EQ(m_Runtime.GetTopicId(m_Provider, "sample/v1/topic/policies", &topic),
              BML_OK);
    const std::uint8_t byte = 1;
    BML_ImcMessage message = BML_IMC_MESSAGE_INIT;
    message.Data = &byte;
    message.DataSize = sizeof(byte);

    for (const auto [policy, overflowStatus] : {
             std::pair{BML_IMC_BACKPRESSURE_DROP_NEWEST, BML_OK},
             std::pair{BML_IMC_BACKPRESSURE_FAIL, BML_ERROR_WOULD_BLOCK}}) {
        BML_ImcSubscribeOptions options = BML_IMC_SUBSCRIBE_OPTIONS_INIT;
        options.Capacity = 2;
        options.Backpressure = policy;
        std::atomic<int> bytes{0};
        BML_ImcSubscription subscription = nullptr;
        ASSERT_EQ(m_Runtime.Subscribe(m_Consumer, topic, &options, CountTopic, &bytes,
                                     &subscription), BML_OK);
        EXPECT_EQ(m_Runtime.Publish(m_Provider, topic, &message, nullptr), BML_OK);
        EXPECT_EQ(m_Runtime.Publish(m_Provider, topic, &message, nullptr), BML_OK);
        EXPECT_EQ(m_Runtime.Publish(m_Provider, topic, &message, nullptr),
                  overflowStatus);
        std::uint64_t dropped = 0;
        EXPECT_EQ(m_Runtime.GetSubscriptionDroppedCount(m_Consumer, subscription,
                                                        &dropped), BML_OK);
        EXPECT_EQ(dropped, 1u);
        m_Runtime.Pump();
        EXPECT_EQ(bytes.load(std::memory_order_relaxed), 2);
        EXPECT_EQ(m_Runtime.Unsubscribe(m_Consumer, subscription), BML_OK);
    }
}

TEST_F(ImcRuntimeTest, ConcurrentDropOldestKeepsNewestAndAccountsEveryDrop) {
    BML_ImcTopicId topic = 0;
    ASSERT_EQ(m_Runtime.GetTopicId(m_Provider, "sample/v1/topic/concurrent-drop", &topic),
              BML_OK);
    BML_ImcSubscribeOptions options = BML_IMC_SUBSCRIBE_OPTIONS_INIT;
    options.Capacity = 3;
    options.Backpressure = BML_IMC_BACKPRESSURE_DROP_OLDEST;
    std::atomic<int> bytes{0};
    BML_ImcSubscription subscription = nullptr;
    ASSERT_EQ(m_Runtime.Subscribe(m_Consumer, topic, &options, CountTopic, &bytes,
                                 &subscription),
              BML_OK);

    const std::uint8_t byte = 1;
    BML_ImcMessage message = BML_IMC_MESSAGE_INIT;
    message.Data = &byte;
    message.DataSize = sizeof(byte);
    ASSERT_EQ(m_Runtime.Publish(m_Provider, topic, &message, nullptr), BML_OK);
    ASSERT_EQ(m_Runtime.Publish(m_Provider, topic, &message, nullptr), BML_OK);
    ASSERT_EQ(m_Runtime.Publish(m_Provider, topic, &message, nullptr), BML_OK);

    constexpr int ThreadCount = 8;
    constexpr int Iterations = 2000;
    std::atomic<bool> start{false};
    std::atomic<int> failures{0};
    std::vector<std::thread> publishers;
    publishers.reserve(ThreadCount);
    for (int thread = 0; thread < ThreadCount; ++thread) {
        publishers.emplace_back([&] {
            while (!start.load(std::memory_order_acquire))
                std::this_thread::yield();
            for (int index = 0; index < Iterations; ++index) {
                if (m_Runtime.Publish(m_Provider, topic, &message, nullptr) != BML_OK)
                    failures.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    start.store(true, std::memory_order_release);
    for (auto &publisher : publishers) publisher.join();

    std::uint64_t dropped = 0;
    ASSERT_EQ(m_Runtime.GetSubscriptionDroppedCount(m_Consumer, subscription, &dropped),
              BML_OK);
    EXPECT_EQ(failures.load(std::memory_order_relaxed), 0);
    EXPECT_EQ(dropped, static_cast<std::uint64_t>(ThreadCount * Iterations));
    EXPECT_EQ(m_Runtime.Unsubscribe(m_Consumer, subscription), BML_OK);
}

TEST_F(ImcRuntimeTest, ConcurrentPublishAndPumpPreserveEveryMessageOutcome) {
    BML_ImcTopicId topic = 0;
    ASSERT_EQ(m_Runtime.GetTopicId(m_Provider, "sample/v1/topic/concurrent-pump",
                                  &topic), BML_OK);
    BML_ImcSubscribeOptions options = BML_IMC_SUBSCRIBE_OPTIONS_INIT;
    options.Capacity = 3;
    options.Backpressure = BML_IMC_BACKPRESSURE_DROP_OLDEST;
    std::atomic<int> delivered{0};
    BML_ImcSubscription subscription = nullptr;
    ASSERT_EQ(m_Runtime.Subscribe(m_Consumer, topic, &options, CountTopic,
                                 &delivered, &subscription), BML_OK);

    const std::uint8_t byte = 1;
    BML_ImcMessage message = BML_IMC_MESSAGE_INIT;
    message.Data = &byte;
    message.DataSize = sizeof(byte);
    constexpr int ThreadCount = 4;
    constexpr int Iterations = 5000;
    std::atomic<bool> start{false};
    std::atomic<int> active{ThreadCount};
    std::atomic<int> failures{0};
    std::vector<std::thread> publishers;
    publishers.reserve(ThreadCount);
    for (int thread = 0; thread < ThreadCount; ++thread) {
        publishers.emplace_back([&] {
            while (!start.load(std::memory_order_acquire))
                std::this_thread::yield();
            for (int index = 0; index < Iterations; ++index) {
                if (m_Runtime.Publish(m_Provider, topic, &message, nullptr) != BML_OK)
                    failures.fetch_add(1, std::memory_order_relaxed);
            }
            active.fetch_sub(1, std::memory_order_release);
        });
    }
    start.store(true, std::memory_order_release);
    while (active.load(std::memory_order_acquire) != 0)
        m_Runtime.Pump(0, 2);
    for (auto &publisher : publishers) publisher.join();
    m_Runtime.Pump(0, 16);

    std::uint64_t dropped = 0;
    ASSERT_EQ(m_Runtime.GetSubscriptionDroppedCount(m_Consumer, subscription,
                                                    &dropped), BML_OK);
    EXPECT_EQ(failures.load(std::memory_order_relaxed), 0);
    EXPECT_EQ(static_cast<std::uint64_t>(delivered.load(std::memory_order_relaxed)) +
                  dropped,
              static_cast<std::uint64_t>(ThreadCount * Iterations));
    EXPECT_EQ(m_Runtime.Unsubscribe(m_Consumer, subscription), BML_OK);
}

TEST_F(ImcRuntimeTest, CleanupOwnerRevokesRegistrationsBeforeDispatch) {
    BML_ImcRpcId rpc = 0;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "sample/v1/rpc/unload", &rpc), BML_OK);
    std::atomic<int> calls{0};
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, nullptr, CountingRpc, &calls),
              BML_OK);

    BML_ImcTopicId topic = 0;
    ASSERT_EQ(m_Runtime.GetTopicId(m_Provider, "sample/v1/topic/unload", &topic),
              BML_OK);
    std::atomic<int> delivered{0};
    BML_ImcSubscription subscription = nullptr;
    ASSERT_EQ(m_Runtime.Subscribe(m_Provider, topic, nullptr, CountTopic, &delivered,
                                  &subscription),
              BML_OK);

    m_Runtime.CleanupOwner("test.provider");
    m_Provider = nullptr;

    BML_ImcFuture future = nullptr;
    EXPECT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &future),
              BML_ERROR_IMC_ENDPOINT_NOT_FOUND);
    EXPECT_EQ(future, nullptr);
    EXPECT_EQ(calls.load(std::memory_order_relaxed), 0);

    const std::uint8_t byte = 1;
    BML_ImcMessage message = BML_IMC_MESSAGE_INIT;
    message.Data = &byte;
    message.DataSize = sizeof(byte);
    std::uint32_t recipients = 1;
    EXPECT_EQ(m_Runtime.Publish(m_Consumer, topic, &message, &recipients), BML_OK);
    EXPECT_EQ(recipients, 0u);
    EXPECT_EQ(delivered.load(std::memory_order_relaxed), 0);
}

struct HeldRpc {
    std::promise<void> Entered;
    std::promise<void> Resume;

    static int Handle(BML_ImcRpcId, const BML_ImcMessage *, BML_ImcResponse *, void *data) {
        auto &self = *static_cast<HeldRpc *>(data);
        self.Entered.set_value();
        return self.Resume.get_future().wait_for(std::chrono::seconds(10)) ==
                       std::future_status::ready ? BML_OK : BML_ERROR_TIMEOUT;
    }
};

TEST_F(ImcRuntimeTest, PendingTeardownCannotBlockQueueOnlySubmissions) {
    using namespace std::chrono_literals;
    BML::ModInvocationGate gate;
    m_Runtime.SetInvocationGate(&gate);
    BML_ImcRpcId blocking{}, queued{};
    BML_ImcTopicId empty{}, topic{};
    ASSERT_EQ(m_Runtime.GetRpcId(m_Consumer, "hold", &blocking), BML_OK);
    ASSERT_EQ(m_Runtime.GetRpcId(m_Consumer, "queued", &queued), BML_OK);
    ASSERT_EQ(m_Runtime.GetTopicId(m_Consumer, "empty", &empty), BML_OK);
    ASSERT_EQ(m_Runtime.GetTopicId(m_Consumer, "messages", &topic), BML_OK);
    std::atomic<int> calls{0}, messages{0};
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Consumer, queued, nullptr, CountingRpc, &calls), BML_OK);
    BML_ImcSubscription live{};
    ASSERT_EQ(m_Runtime.Subscribe(m_Consumer, topic, nullptr, CountTopic, &messages, &live), BML_OK);
    BML_ImcRpcRegistrationOptions options = BML_IMC_RPC_REGISTRATION_OPTIONS_INIT;
    options.Execution = BML_IMC_EXECUTION_CALLER_THREAD;

    enum class Action { None, Close, Unsubscribe };
    for (Action action : {Action::None, Action::Close, Action::Unsubscribe}) {
        SCOPED_TRACE(static_cast<int>(action));
        HeldRpc held;
        ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, blocking, &options, HeldRpc::Handle, &held),
                  BML_OK);
        BML_ImcClient other{};
        BML_ImcSubscription sub{};
        ASSERT_EQ(m_Runtime.OpenClient("other", &other), BML_OK);
        BML_ImcTopicId unrelated{};
        ASSERT_EQ(m_Runtime.GetTopicId(other, "unrelated", &unrelated), BML_OK);
        ASSERT_EQ(m_Runtime.Subscribe(other, unrelated, nullptr, CountTopic, &messages, &sub), BML_OK);
        BML_ImcFuture outer{}, pending{};
        auto running = std::async(std::launch::async, [&] {
            return m_Runtime.CallRpc(m_Consumer, blocking, nullptr, nullptr, &outer);
        });
        ASSERT_EQ(held.Entered.get_future().wait_for(2s), std::future_status::ready);
        std::promise<void> started;
        std::future<int> writer;
        if (action != Action::None) {
            writer = std::async(std::launch::async, [&] {
                started.set_value();
                return action == Action::Close ? m_Runtime.CloseClient(other)
                                               : m_Runtime.Unsubscribe(other, sub);
            });
            started.get_future().wait();
            EXPECT_EQ(writer.wait_for(30ms), std::future_status::timeout);
        }
        auto publish = std::async(std::launch::async, [&] {
            BML_ImcMessage message = BML_IMC_MESSAGE_INIT;
            message.Data = "x";
            message.DataSize = 1;
            size_t delivered = 99;
            EXPECT_EQ(m_Runtime.Publish(m_Consumer, empty, &message, &delivered), BML_OK);
            EXPECT_EQ(delivered, 0u);
            EXPECT_EQ(m_Runtime.Publish(m_Consumer, topic, &message, &delivered), BML_OK);
            EXPECT_EQ(delivered, 1u);
        });
        CompletionObservation completion{};
        auto call = std::async(std::launch::async, [&] {
            ASSERT_EQ(m_Runtime.CallRpc(m_Consumer, queued, nullptr, nullptr, &pending), BML_OK);
            EXPECT_EQ(m_Runtime.FutureOnComplete(m_Consumer, pending, CountCompletion, &completion),
                      BML_OK);
        });
        const auto limit = std::chrono::steady_clock::now() + 2s;
        EXPECT_EQ(publish.wait_until(limit), std::future_status::ready);
        EXPECT_EQ(call.wait_until(limit), std::future_status::ready);
        if (writer.valid())
            EXPECT_EQ(writer.wait_for(0s), std::future_status::timeout);
        held.Resume.set_value();
        EXPECT_EQ(running.get(), BML_OK);
        if (writer.valid())
            EXPECT_EQ(writer.get(), BML_OK);
        publish.get();
        call.get();
        EXPECT_EQ(completion.Calls.load(), 0);
        EXPECT_EQ(m_Runtime.FutureAwait(outer, 0), BML_OK);
        EXPECT_EQ(m_Runtime.FutureRelease(outer), BML_OK);
        EXPECT_EQ(calls.load(), 0);
        EXPECT_EQ(messages.load(), 0);
        m_Runtime.Pump();
        EXPECT_EQ(calls.exchange(0), 1);
        EXPECT_EQ(messages.exchange(0), 1);
        EXPECT_EQ(completion.Calls.load(), 1);
        EXPECT_EQ(completion.Future, pending);
        EXPECT_EQ(m_Runtime.FutureRelease(pending), BML_OK);
        EXPECT_EQ(m_Runtime.UnregisterRpc(m_Provider, blocking), BML_OK);
        if (action != Action::Close)
            EXPECT_EQ(m_Runtime.CloseClient(other), BML_OK);
    }
    m_Runtime.SetInvocationGate(nullptr);
}

TEST_F(ImcRuntimeTest, UnloadDoesNotBlockQueuedRpcOrPublishers) {
    BML::ModInvocationGate gate;
    m_Runtime.SetInvocationGate(&gate);
    BML_ImcRpcId rpc{};
    BML_ImcTopicId topic{}, empty{};
    std::atomic<int> calls{0}, messages{0};
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "queued", &rpc), BML_OK);
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, nullptr, CountingRpc, &calls), BML_OK);
    ASSERT_EQ(m_Runtime.GetTopicId(m_Consumer, "queued", &topic), BML_OK);
    ASSERT_EQ(m_Runtime.GetTopicId(m_Consumer, "empty", &empty), BML_OK);
    BML_ImcSubscription sub{};
    ASSERT_EQ(m_Runtime.Subscribe(m_Provider, topic, nullptr, CountTopic, &messages, &sub), BML_OK);
    BML_ImcFuture future{};
    auto unload = gate.LockMutation();
    auto worker = std::async(std::launch::async, [&] {
        BML_ImcMessage message = BML_IMC_MESSAGE_INIT;
        message.Data = "x";
        message.DataSize = 1;
        size_t delivered = 99;
        EXPECT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &future), BML_OK);
        EXPECT_EQ(m_Runtime.Publish(m_Consumer, empty, &message, &delivered), BML_OK);
        EXPECT_EQ(delivered, 0u);
        EXPECT_EQ(m_Runtime.Publish(m_Consumer, topic, &message, &delivered), BML_OK);
        EXPECT_EQ(delivered, 1u);
    });
    EXPECT_EQ(worker.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    unload.unlock();
    worker.get();
    EXPECT_EQ(calls.load(), 0);
    EXPECT_EQ(messages.load(), 0);
    m_Runtime.Pump();
    EXPECT_EQ(calls.load(), 1);
    EXPECT_EQ(messages.load(), 1);
    EXPECT_EQ(m_Runtime.FutureRelease(future), BML_OK);
    m_Runtime.SetInvocationGate(nullptr);
}

TEST_F(ImcRuntimeTest, InlineDispatchRefusesContentionBeforeAnyDeliveryAndRecovers) {
    BML::ModInvocationGate gate;
    m_Runtime.SetInvocationGate(&gate);
    BML_ImcRpcId rpc{};
    BML_ImcTopicId topic{};
    std::atomic<int> calls{0}, messages{0};
    BML_ImcRpcRegistrationOptions reg = BML_IMC_RPC_REGISTRATION_OPTIONS_INIT;
    reg.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "inline", &rpc), BML_OK);
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, &reg, CountingRpc, &calls), BML_OK);
    ASSERT_EQ(m_Runtime.GetTopicId(m_Consumer, "mixed", &topic), BML_OK);
    BML_ImcSubscribeOptions options = BML_IMC_SUBSCRIBE_OPTIONS_INIT;
    BML_ImcSubscription queued{}, immediate{};
    ASSERT_EQ(m_Runtime.Subscribe(m_Provider, topic, &options, CountTopic, &messages, &queued), BML_OK);
    options.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    ASSERT_EQ(m_Runtime.Subscribe(m_Provider, topic, &options, CountTopic, &messages, &immediate), BML_OK);
    auto dispatch = [&](int expected) {
        BML_ImcFuture future{};
        EXPECT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &future), expected);
        if (expected == BML_OK)
            EXPECT_EQ(m_Runtime.FutureRelease(future), BML_OK);
        else
            EXPECT_EQ(future, nullptr);
        BML_ImcMessage message = BML_IMC_MESSAGE_INIT;
        message.Data = "x";
        message.DataSize = 1;
        size_t delivered = 99;
        EXPECT_EQ(m_Runtime.Publish(m_Consumer, topic, &message, &delivered), expected);
        EXPECT_EQ(delivered, expected == BML_OK ? 2u : 0u);
    };
    auto unload = gate.LockMutation();
    auto worker = std::async(std::launch::async, dispatch, BML_ERROR_BUSY);
    EXPECT_EQ(worker.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    unload.unlock();
    worker.get();
    m_Runtime.Pump();
    EXPECT_EQ(calls.load(), 0);
    EXPECT_EQ(messages.load(), 0);
    std::async(std::launch::async, dispatch, BML_OK).get();
    EXPECT_EQ(calls.load(), 1);
    EXPECT_EQ(messages.load(), 1);
    m_Runtime.Pump();
    EXPECT_EQ(messages.load(), 2);
    m_Runtime.SetInvocationGate(nullptr);
}

TEST_F(ImcRuntimeTest, ScriptPollDistinguishesPendingFromBusyAtSubmissionAndCompletion) {
    BML::ModInvocationGate gate;
    m_Runtime.SetInvocationGate(&gate);
    BML_ImcRpcId rpc = 0;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "busy", &rpc), BML_OK);
    auto busy = [](BML_ImcRpcId, const BML_ImcMessage *, BML_ImcResponse *, void *) {
        return BML_ERROR_BUSY;
    };
    BML_ImcFuture future = nullptr;
    BML_ImcMessage message = BML_IMC_MESSAGE_INIT;
    auto submit = [&] { return m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &future); };
    auto poll = [&](std::optional<int> status) {
        return BML::PollScriptImcRequest(m_Runtime, status, future, message);
    };
    EXPECT_FALSE(poll(std::nullopt));
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, nullptr, busy, nullptr), BML_OK);
    ASSERT_EQ(std::async(std::launch::async, submit).get(), BML_OK);
    EXPECT_FALSE(poll(BML_OK));
    m_Runtime.Pump();
    EXPECT_EQ(poll(BML_OK), BML_ERROR_BUSY);
    EXPECT_EQ(m_Runtime.FutureRelease(future), BML_OK);
    ASSERT_EQ(m_Runtime.UnregisterRpc(m_Provider, rpc), BML_OK);
    BML_ImcRpcRegistrationOptions options = BML_IMC_RPC_REGISTRATION_OPTIONS_INIT;
    options.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, &options, busy, nullptr), BML_OK);
    auto unload = gate.LockMutation();
    auto submission = std::async(std::launch::async, submit);
    EXPECT_EQ(submission.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    unload.unlock();
    const int status = submission.get();
    EXPECT_EQ(status, BML_ERROR_BUSY);
    EXPECT_EQ(future, nullptr);
    EXPECT_EQ(poll(status), BML_ERROR_BUSY);
    m_Runtime.SetInvocationGate(nullptr);
}

TEST_F(ImcRuntimeTest, SelfClosedRpcCanBeReplacedWhileAnotherCallbackIsActive) {
    using namespace std::chrono_literals;
    BML_ImcRpcId rpc{}, blocking{};
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "replace", &rpc), BML_OK);
    ASSERT_EQ(m_Runtime.GetRpcId(m_Consumer, "independent", &blocking), BML_OK);
    HeldRpc held;
    BML_ImcRpcRegistrationOptions options = BML_IMC_RPC_REGISTRATION_OPTIONS_INIT;
    options.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Consumer, blocking, &options, HeldRpc::Handle, &held), BML_OK);
    struct Provider {
        BML::ImcRuntime &Runtime;
        BML_ImcClient Client;
        int Calls = 0;
    } original{m_Runtime, m_Provider};
    auto retire = [](BML_ImcRpcId, const BML_ImcMessage *, BML_ImcResponse *, void *data) {
        auto &p = *static_cast<Provider *>(data);
        ++p.Calls;
        return p.Runtime.CloseClient(p.Client);
    };
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, nullptr, retire, &original), BML_OK);
    std::atomic<int> replacements{0};
    auto replace = [&] {
        return m_Runtime.RegisterRpc(m_Consumer, rpc, nullptr, CountingRpc, &replacements);
    };
    EXPECT_EQ(replace(), BML_ERROR_ALREADY_EXISTS);
    BML_ImcFuture oldRequest{}, other{};
    ASSERT_EQ(std::async(std::launch::async, [&] {
        return m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &oldRequest);
    }).get(), BML_OK);
    auto running = std::async(std::launch::async, [&] {
        return m_Runtime.CallRpc(m_Consumer, blocking, nullptr, nullptr, &other);
    });
    ASSERT_EQ(held.Entered.get_future().wait_for(2s), std::future_status::ready);
    auto invoke = [&] {
        BML_ImcFuture result{};
        ASSERT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &result), BML_OK);
        EXPECT_EQ(m_Runtime.FutureAwait(result, 0), BML_OK);
        EXPECT_EQ(m_Runtime.FutureRelease(result), BML_OK);
    };
    invoke();
    m_Provider = nullptr;
    int available = 1;
    EXPECT_EQ(m_Runtime.IsRpcAvailable(m_Consumer, rpc, &available), BML_OK);
    EXPECT_EQ(available, 0);
    EXPECT_EQ(replace(), BML_OK);
    EXPECT_EQ(replace(), BML_ERROR_ALREADY_EXISTS);
    m_Runtime.Pump();
    EXPECT_EQ(m_Runtime.FutureAwait(oldRequest, 0), BML_ERROR_IMC_ENDPOINT_NOT_FOUND);
    EXPECT_EQ(m_Runtime.FutureRelease(oldRequest), BML_OK);
    EXPECT_EQ(original.Calls, 1);
    EXPECT_EQ(replacements.load(), 0);
    invoke();
    EXPECT_EQ(replacements.load(), 1);
    held.Resume.set_value();
    EXPECT_EQ(running.get(), BML_OK);
    EXPECT_EQ(m_Runtime.FutureAwait(other, 0), BML_OK);
    EXPECT_EQ(m_Runtime.FutureRelease(other), BML_OK);
    m_Runtime.Pump();
    EXPECT_EQ(m_Runtime.IsRpcAvailable(m_Consumer, rpc, &available), BML_OK);
    EXPECT_EQ(available, 1);
    invoke();
    EXPECT_EQ(replacements.load(), 2);
    EXPECT_EQ(replace(), BML_ERROR_ALREADY_EXISTS);
}

TEST_F(ImcRuntimeTest, QueuedRpcKeepsOriginalRegistrationWhenEndpointIsReplaced) {
    BML_ImcRpcId rpc = BML_IMC_INVALID_ID;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "sample/v1/rpc/restart", &rpc), BML_OK);
    std::atomic<int> originalCalls{0};
    std::atomic<int> replacementCalls{0};
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, nullptr, CountingRpc, &originalCalls),
              BML_OK);

    BML_ImcFuture queued = nullptr;
    std::thread caller([&] {
        EXPECT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &queued), BML_OK);
    });
    caller.join();
    ASSERT_NE(queued, nullptr);

    ASSERT_EQ(m_Runtime.UnregisterRpc(m_Provider, rpc), BML_OK);
    BML_ImcRpcRegistrationOptions options = BML_IMC_RPC_REGISTRATION_OPTIONS_INIT;
    options.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, &options, CountingRpc, &replacementCalls),
              BML_OK);

    m_Runtime.Pump();
    EXPECT_EQ(m_Runtime.FutureAwait(queued, 0), BML_ERROR_IMC_ENDPOINT_NOT_FOUND);
    EXPECT_EQ(m_Runtime.FutureRelease(queued), BML_OK);
    EXPECT_EQ(originalCalls.load(), 0);
    EXPECT_EQ(replacementCalls.load(), 0);

    BML_ImcFuture current = nullptr;
    ASSERT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &current), BML_OK);
    EXPECT_EQ(m_Runtime.FutureAwait(current, 0), BML_OK);
    EXPECT_EQ(m_Runtime.FutureRelease(current), BML_OK);
    EXPECT_EQ(replacementCalls.load(), 1);
}

TEST_F(ImcRuntimeTest, DequeuedRpcRechecksCancellationAndConsumerAtAdmission) {
    BML::ModInvocationGate gate;
    m_Runtime.SetInvocationGate(&gate);
    BML_ImcRpcId rpc{};
    std::atomic<int> calls{0};
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "admission", &rpc), BML_OK);
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, nullptr, CountingRpc, &calls), BML_OK);

    enum Action { Continue, Cancel, Close, Cleanup };
    for (auto action : {Continue, Cancel, Close, Cleanup}) {
        SCOPED_TRACE(action);
        BML_ImcClient client{};
        ASSERT_EQ(m_Runtime.OpenClient("sender", &client), BML_OK);
        BML_ImcFuture future{};
        std::promise<void> locked;
        auto worker = std::async(std::launch::async, [&] {
            EXPECT_EQ(m_Runtime.CallRpc(client, rpc, nullptr, nullptr, &future), BML_OK);
            auto mutation = gate.LockMutation();
            locked.set_value();
            // Synchronize on dequeue, not on an assumed duration of Pump().
            const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            BML_ImcStats stats = BML_IMC_STATS_INIT;
            do {
                ASSERT_EQ(m_Runtime.GetStats(m_Provider, &stats), BML_OK);
                if (!stats.PendingRpcCalls) break;
                std::this_thread::yield();
            } while (std::chrono::steady_clock::now() < limit);
            ASSERT_EQ(stats.PendingRpcCalls, 0u);
            if (action == Cancel) {
                EXPECT_EQ(m_Runtime.FutureCancel(future), BML_OK);
            } else if (action == Close) {
                EXPECT_EQ(m_Runtime.CloseClient(client), BML_OK);
            } else if (action == Cleanup) {
                m_Runtime.CleanupOwner("sender");
            }
        });
        locked.get_future().wait();
        m_Runtime.Pump();
        worker.get();
        EXPECT_EQ(calls.load(), 1);
        if (action == Cleanup) {
            EXPECT_EQ(m_Runtime.FutureAwait(future, 0), BML_ERROR_INVALID_HANDLE);
        } else {
            EXPECT_EQ(m_Runtime.FutureAwait(future, 0),
                      action == Continue ? BML_OK : BML_ERROR_CANCELLED);
            EXPECT_EQ(m_Runtime.FutureRelease(future), BML_OK);
            if (action != Close)
                EXPECT_EQ(m_Runtime.CloseClient(client), BML_OK);
        }
    }
    m_Runtime.SetInvocationGate(nullptr);
}

TEST_F(ImcRuntimeTest, AdmittedRpcCannotBeCancelledFromInsideItsHandler) {
    BML_ImcRpcId rpc{};
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "running", &rpc), BML_OK);
    struct Call {
        BML::ImcRuntime *Runtime;
        BML_ImcFuture Future{};
        int Status = BML_ERROR_FAIL;
    } call{&m_Runtime};
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, nullptr,
        [](BML_ImcRpcId, const BML_ImcMessage *, BML_ImcResponse *, void *data) {
            auto &call = *static_cast<Call *>(data);
            call.Status = call.Runtime->FutureCancel(call.Future);
            return BML_OK;
        }, &call), BML_OK);
    ASSERT_EQ(std::async(std::launch::async, [&] {
        return m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &call.Future);
    }).get(), BML_OK);
    m_Runtime.Pump();
    EXPECT_EQ(call.Status, BML_ERROR_BUSY);
    EXPECT_EQ(m_Runtime.FutureAwait(call.Future, 0), BML_OK);
    EXPECT_EQ(m_Runtime.FutureRelease(call.Future), BML_OK);
}

TEST_F(ImcRuntimeTest, CleanupOwnerReleasesQueuedConsumerHandlesSafely) {
    BML_ImcRpcId rpc = 0;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "sample/v1/rpc/consumer-unload", &rpc),
              BML_OK);
    std::atomic<int> calls{0};
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, nullptr, CountingRpc, &calls),
              BML_OK);

    BML_ImcFuture future = nullptr;
    std::thread worker([&] {
        EXPECT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &future),
                  BML_OK);
    });
    worker.join();
    ASSERT_NE(future, nullptr);
    m_Runtime.CleanupOwner("test.consumer");
    m_Consumer = nullptr;
    m_Runtime.Pump();
    EXPECT_EQ(calls.load(std::memory_order_relaxed), 0);
    BML_ImcFutureState state = BML_IMC_FUTURE_PENDING;
    EXPECT_EQ(m_Runtime.FutureGetState(future, &state), BML_ERROR_INVALID_HANDLE);
}

TEST(ImcRuntimeShutdownTest, InvalidatesLeakedPublicHandlesWithoutCrashing) {
    BML::ImcRuntime runtime;
    BML_ImcClient provider = nullptr;
    BML_ImcClient consumer = nullptr;
    ASSERT_EQ(runtime.OpenClient("shutdown.provider", &provider), BML_OK);
    ASSERT_EQ(runtime.OpenClient("shutdown.consumer", &consumer), BML_OK);
    BML_ImcRpcId rpc = 0;
    ASSERT_EQ(runtime.GetRpcId(provider, "sample/v1/rpc/shutdown", &rpc), BML_OK);
    BML_ImcRpcRegistrationOptions registration =
        BML_IMC_RPC_REGISTRATION_OPTIONS_INIT;
    registration.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    ASSERT_EQ(runtime.RegisterRpc(provider, rpc, &registration, EchoRpc, nullptr),
              BML_OK);
    BML_ImcFuture future = nullptr;
    ASSERT_EQ(runtime.CallRpc(consumer, rpc, nullptr, nullptr, &future), BML_OK);
    runtime.Shutdown();
}

TEST_F(ImcRuntimeTest, ShutdownWakesQueuedRpcWaitersAndRevokesHandles) {
    BML_ImcRpcId rpc = 0;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "sample/v1/rpc/shutdown", &rpc), BML_OK);
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, nullptr, EchoRpc, nullptr), BML_OK);
    BML_ImcFuture future = nullptr;
    std::promise<int> queued;
    auto waiter = std::async(std::launch::async, [&] {
        queued.set_value(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &future));
        return m_Runtime.FutureAwait(future, 5000);
    });
    ASSERT_EQ(queued.get_future().get(), BML_OK);
    EXPECT_EQ(waiter.wait_for(std::chrono::milliseconds(20)), std::future_status::timeout);
    m_Runtime.Shutdown();
    const int status = waiter.get();
    // Shutdown may revoke the token before the worker enters Await.
    EXPECT_TRUE(status == BML_ERROR_FROZEN || status == BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(m_Runtime.FutureRelease(future), BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(m_Runtime.CloseClient(m_Provider), BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(m_Runtime.CloseClient(m_Consumer), BML_ERROR_INVALID_HANDLE);
    m_Provider = m_Consumer = nullptr;
}

TEST_F(ImcRuntimeTest, DeferredTeardownNeverMakesUnrelatedWorkersWaitForTheCallback) {
    BML::ModInvocationGate gate;
    m_Runtime.SetInvocationGate(&gate);
    BML_ImcRpcId trigger = 0, queued = 0;
    BML_ImcTopicId empty = 0, topic = 0;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Consumer, "trigger", &trigger), BML_OK);
    ASSERT_EQ(m_Runtime.GetRpcId(m_Consumer, "queued", &queued), BML_OK);
    ASSERT_EQ(m_Runtime.GetTopicId(m_Consumer, "empty", &empty), BML_OK);
    ASSERT_EQ(m_Runtime.GetTopicId(m_Consumer, "topic", &topic), BML_OK);
    std::atomic<int> calls{0};
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Consumer, queued, nullptr, CountingRpc, &calls), BML_OK);

    enum class Action { None, Unsubscribe, Close };
    struct Probe {
        BML::ImcRuntime &Runtime;
        BML_ImcClient Provider, Worker;
        BML_ImcTopicId Empty;
        BML_ImcRpcId Queued;
        Action Cleanup;
        BML_ImcSubscription Sub = nullptr;
        BML_ImcFuture Pending = nullptr;
        std::future<int> Publish, Call;
    };
    auto handler = [](BML_ImcRpcId, const BML_ImcMessage *, BML_ImcResponse *, void *data) {
        auto &p = *static_cast<Probe *>(data);
        if (p.Cleanup == Action::Close)
            EXPECT_EQ(p.Runtime.CloseClient(p.Provider), BML_OK);
        if (p.Cleanup == Action::Unsubscribe)
            EXPECT_EQ(p.Runtime.Unsubscribe(p.Provider, p.Sub), BML_OK);
        p.Publish = std::async(std::launch::async, [&p] {
            BML_ImcMessage message = BML_IMC_MESSAGE_INIT;
            return p.Runtime.Publish(p.Worker, p.Empty, &message, nullptr);
        });
        p.Call = std::async(std::launch::async, [&p] {
            return p.Runtime.CallRpc(p.Worker, p.Queued, nullptr, nullptr, &p.Pending);
        });
        // Join outside the callback so a regression fails instead of hanging the suite.
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        EXPECT_EQ(p.Publish.wait_until(deadline), std::future_status::ready);
        EXPECT_EQ(p.Call.wait_until(deadline), std::future_status::ready);
        return BML_OK;
    };

    for (Action action : {Action::None, Action::Unsubscribe, Action::Close}) {
        SCOPED_TRACE(static_cast<int>(action));
        Probe probe{m_Runtime, m_Provider, m_Consumer, empty, queued, action};
        ASSERT_EQ(m_Runtime.Subscribe(m_Provider, topic, nullptr,
            [](BML_ImcTopicId, const BML_ImcMessage *, void *) {}, nullptr, &probe.Sub), BML_OK);
        ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, trigger, nullptr, handler, &probe), BML_OK);
        BML_ImcFuture result = nullptr;
        ASSERT_EQ(m_Runtime.CallRpc(m_Consumer, trigger, nullptr, nullptr, &result), BML_OK);
        ASSERT_EQ(probe.Publish.get(), BML_OK);
        ASSERT_EQ(probe.Call.get(), BML_OK);
        EXPECT_EQ(m_Runtime.FutureRelease(result), BML_OK);
        EXPECT_EQ(calls.load(), 0);
        m_Runtime.Pump();
        EXPECT_EQ(calls.exchange(0), 1);
        EXPECT_EQ(m_Runtime.FutureRelease(probe.Pending), BML_OK);
        if (action == Action::None)
            EXPECT_EQ(m_Runtime.Unsubscribe(m_Provider, probe.Sub), BML_OK);
        if (action != Action::Close)
            EXPECT_EQ(m_Runtime.UnregisterRpc(m_Provider, trigger), BML_OK);
        else
            m_Provider = nullptr;
    }
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Consumer, trigger, nullptr, EchoRpc, nullptr), BML_OK);
    m_Runtime.SetInvocationGate(nullptr);
}

TEST_F(ImcRuntimeTest, DeferredCloseImmediatelyExcludesInactiveRoutesAndSubscribers) {
    BML_ImcRpcId rpc = 0;
    BML_ImcTopicId owned = 0, mixed = 0;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "close", &rpc), BML_OK);
    ASSERT_EQ(m_Runtime.GetTopicId(m_Consumer, "owned", &owned), BML_OK);
    ASSERT_EQ(m_Runtime.GetTopicId(m_Consumer, "mixed", &mixed), BML_OK);
    std::atomic<int> closedHits{0}, liveHits{0};
    BML_ImcSubscription sub{};
    for (auto topic : {owned, mixed}) {
        ASSERT_EQ(m_Runtime.Subscribe(m_Provider, topic, nullptr, CountTopic, &closedHits, &sub),
                  BML_OK);
    }
    BML_ImcSubscribeOptions options = BML_IMC_SUBSCRIBE_OPTIONS_INIT;
    options.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    ASSERT_EQ(m_Runtime.Subscribe(m_Provider, mixed, &options, CountTopic, &closedHits, &sub), BML_OK);
    ASSERT_EQ(m_Runtime.Subscribe(m_Consumer, mixed, nullptr, CountTopic, &liveHits, &sub), BML_OK);
    struct Probe {
        BML::ImcRuntime &Runtime;
        BML_ImcClient Provider, Caller;
        BML_ImcTopicId Owned, Mixed;
    } probe{m_Runtime, m_Provider, m_Consumer, owned, mixed};
    auto handler = [](BML_ImcRpcId id, const BML_ImcMessage *, BML_ImcResponse *, void *data) {
        auto &p = *static_cast<Probe *>(data);
        int available = 0;
        size_t count = 0;
        EXPECT_EQ(p.Runtime.IsRpcAvailable(p.Caller, id, &available), BML_OK);
        EXPECT_EQ(available, 1);
        EXPECT_EQ(p.Runtime.GetTopicSubscriberCount(p.Caller, p.Mixed, &count), BML_OK);
        EXPECT_EQ(count, 3u);
        EXPECT_EQ(p.Runtime.CloseClient(p.Provider), BML_OK);
        EXPECT_EQ(p.Runtime.IsRpcAvailable(p.Caller, id, &available), BML_OK);
        EXPECT_EQ(available, 0);
        BML_ImcFuture rejected = nullptr;
        EXPECT_EQ(p.Runtime.CallRpc(p.Caller, id, nullptr, nullptr, &rejected),
                  BML_ERROR_IMC_ENDPOINT_NOT_FOUND);
        EXPECT_EQ(rejected, nullptr);
        BML_ImcMessage message = BML_IMC_MESSAGE_INIT;
        message.Data = "x";
        message.DataSize = 1;
        for (auto topic : {p.Owned, p.Mixed}) {
            const size_t expected = topic == p.Owned ? 0u : 1u;
            EXPECT_EQ(p.Runtime.GetTopicSubscriberCount(p.Caller, topic, &count), BML_OK);
            EXPECT_EQ(count, expected);
            size_t delivered = 99;
            EXPECT_EQ(p.Runtime.Publish(p.Caller, topic, &message, &delivered), BML_OK);
            EXPECT_EQ(delivered, expected);
        }
        BML_ImcStats stats = BML_IMC_STATS_INIT;
        EXPECT_EQ(p.Runtime.GetStats(p.Caller, &stats), BML_OK);
        EXPECT_EQ(stats.ActiveRpcHandlers, 0u);
        EXPECT_EQ(stats.ActiveSubscriptions, 1u);
        EXPECT_EQ(stats.MessagesDelivered, 1u);
        return BML_OK;
    };
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, nullptr, handler, &probe), BML_OK);
    BML_ImcFuture result{};
    ASSERT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &result), BML_OK);
    m_Provider = nullptr;
    EXPECT_EQ(m_Runtime.FutureAwait(result, 0), BML_OK);
    EXPECT_EQ(m_Runtime.FutureRelease(result), BML_OK);
    EXPECT_EQ(liveHits.load(), 0);
    m_Runtime.Pump();
    EXPECT_EQ(closedHits.load(), 0);
    EXPECT_EQ(liveHits.load(), 1);
}

TEST_F(ImcRuntimeTest, InlineCloseSkipsLaterSubscriptionsInTheSameSnapshot) {
    BML_ImcTopicId topic = 0;
    ASSERT_EQ(m_Runtime.GetTopicId(m_Consumer, "close-inline", &topic), BML_OK);
    struct Probe {
        BML::ImcRuntime &Runtime;
        BML_ImcClient Provider;
        int Hits = 0;
    } probe{m_Runtime, m_Provider};
    auto close = [](BML_ImcTopicId, const BML_ImcMessage *, void *data) {
        auto &p = *static_cast<Probe *>(data);
        ++p.Hits;
        EXPECT_EQ(p.Runtime.CloseClient(p.Provider), BML_OK);
    };
    BML_ImcSubscribeOptions options = BML_IMC_SUBSCRIBE_OPTIONS_INIT;
    options.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    BML_ImcSubscription first{}, second{};
    ASSERT_EQ(m_Runtime.Subscribe(m_Provider, topic, &options, close, &probe, &first), BML_OK);
    ASSERT_EQ(m_Runtime.Subscribe(m_Provider, topic, &options, close, &probe, &second), BML_OK);
    BML_ImcMessage message = BML_IMC_MESSAGE_INIT;
    size_t delivered = 0;
    EXPECT_EQ(m_Runtime.Publish(m_Consumer, topic, &message, &delivered), BML_OK);
    EXPECT_EQ(probe.Hits, 1);
    EXPECT_EQ(delivered, 1u);
    m_Provider = nullptr;
}

TEST_F(ImcRuntimeTest, CloseClientCompletesAfterReentrantImcCallback) {
    BML_ImcRpcId rpc = 0;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "sample/v1/rpc/reentrant-close", &rpc),
              BML_OK);
    struct CallbackState {
        BML::ImcRuntime *Runtime;
        BML_ImcClient Client;
        int CloseStatus = BML_OK;
    } state{&m_Runtime, m_Provider};
    BML_ImcRpcRegistrationOptions options = BML_IMC_RPC_REGISTRATION_OPTIONS_INIT;
    options.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    ASSERT_EQ(m_Runtime.RegisterRpc(
                  m_Provider, rpc, &options,
                  [](BML_ImcRpcId id, const BML_ImcMessage *, BML_ImcResponse *, void *userdata) {
                      auto *callback = static_cast<CallbackState *>(userdata);
                      auto &runtime = *callback->Runtime;
                      const auto client = callback->Client;
                      EXPECT_EQ(runtime.UnregisterRpc(client, id), BML_ERROR_BUSY);
                      callback->CloseStatus = runtime.CloseClient(client);
                      EXPECT_EQ(runtime.UnregisterRpc(client, id), BML_ERROR_INVALID_HANDLE);
                      return BML_OK;
                  },
                  &state),
              BML_OK);

    BML_ImcFuture future = nullptr;
    ASSERT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &future), BML_OK);
    EXPECT_EQ(state.CloseStatus, BML_OK);
    EXPECT_EQ(m_Runtime.FutureRelease(future), BML_OK);
    int available = 1;
    EXPECT_EQ(m_Runtime.IsRpcAvailable(m_Consumer, rpc, &available), BML_OK);
    EXPECT_EQ(available, 0);
    m_Provider = nullptr;
}

TEST_F(ImcRuntimeTest, UnsubscribeCompletesAfterReentrantTopicCallback) {
    BML_ImcTopicId topic = 0;
    ASSERT_EQ(m_Runtime.GetTopicId(m_Provider, "sample/v1/topic/reentrant-close",
                                   &topic),
              BML_OK);
    struct CallbackState {
        BML::ImcRuntime *Runtime;
        BML_ImcClient Client;
        BML_ImcSubscription Subscription = nullptr;
        int CloseStatus = BML_ERROR_FAIL;
        int Calls = 0;
    } state{&m_Runtime, m_Consumer};
    BML_ImcSubscribeOptions options = BML_IMC_SUBSCRIBE_OPTIONS_INIT;
    options.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    ASSERT_EQ(m_Runtime.Subscribe(
                  m_Consumer, topic, &options,
                  [](BML_ImcTopicId, const BML_ImcMessage *, void *userdata) {
                      auto *callback = static_cast<CallbackState *>(userdata);
                      ++callback->Calls;
                      auto &runtime = *callback->Runtime;
                      const auto client = callback->Client;
                      const auto sub = callback->Subscription;
                      uint64_t dropped = 99;
                      EXPECT_EQ(runtime.GetSubscriptionDroppedCount(client, sub, &dropped), BML_OK);
                      EXPECT_EQ(dropped, 0u);
                      callback->CloseStatus = runtime.Unsubscribe(client, sub);
                      dropped = 99;
                      EXPECT_EQ(runtime.GetSubscriptionDroppedCount(client, sub, &dropped),
                                BML_ERROR_INVALID_HANDLE);
                      EXPECT_EQ(dropped, 0u);
                      EXPECT_EQ(runtime.Unsubscribe(client, sub), BML_ERROR_INVALID_HANDLE);
                  },
                  &state, &state.Subscription),
              BML_OK);
    uint64_t foreign = 99;
    EXPECT_EQ(m_Runtime.GetSubscriptionDroppedCount(m_Provider, state.Subscription, &foreign),
              BML_ERROR_ACCESS_DENIED);
    EXPECT_EQ(foreign, 0u);

    BML_ImcMessage message = BML_IMC_MESSAGE_INIT;
    std::size_t delivered = 0;
    ASSERT_EQ(m_Runtime.Publish(m_Provider, topic, &message, &delivered), BML_OK);
    EXPECT_EQ(state.CloseStatus, BML_OK);
    uint64_t dropped = 99;
    EXPECT_EQ(m_Runtime.GetSubscriptionDroppedCount(m_Consumer, state.Subscription, &dropped),
              BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(dropped, 0u);
    EXPECT_EQ(state.Calls, 1);
    EXPECT_EQ(delivered, 1u);

    delivered = 1;
    ASSERT_EQ(m_Runtime.Publish(m_Provider, topic, &message, &delivered), BML_OK);
    EXPECT_EQ(state.Calls, 1);
    EXPECT_EQ(delivered, 0u);
}

TEST_F(ImcRuntimeTest, CloseAndOwnerCleanupWaitForAnInFlightProviderThenPermitReuse) {
    BML_ImcRpcId rpc = 0;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "sample/v1/rpc/retire", &rpc), BML_OK);
    struct Barrier {
        std::promise<void> Entered;
        std::promise<void> Resume;
    } barrier;
    BML_ImcRpcRegistrationOptions options = BML_IMC_RPC_REGISTRATION_OPTIONS_INIT;
    options.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    ASSERT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, &options,
        [](BML_ImcRpcId, const BML_ImcMessage *, BML_ImcResponse *, void *user) {
            auto &barrier = *static_cast<Barrier *>(user);
            barrier.Entered.set_value();
            barrier.Resume.get_future().wait();
            return BML_OK;
        }, &barrier), BML_OK);

    BML_ImcFuture future = nullptr;
    auto call = std::async(std::launch::async, [&] {
        return m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &future);
    });
    auto entered = barrier.Entered.get_future().wait_for(std::chrono::seconds(5));
    if (entered != std::future_status::ready) {
        barrier.Resume.set_value();
        FAIL() << "Provider never entered";
    }
    auto close = std::async(std::launch::async, [&] { return m_Runtime.CloseClient(m_Provider); });
    auto cleanup = std::async(std::launch::async, [&] { m_Runtime.CleanupOwner("test.provider"); });
    EXPECT_EQ(close.wait_for(std::chrono::milliseconds(20)), std::future_status::timeout);
    EXPECT_EQ(cleanup.wait_for(std::chrono::milliseconds(20)), std::future_status::timeout);
    barrier.Resume.set_value();
    EXPECT_EQ(call.get(), BML_OK);
    cleanup.get();
    const int status = close.get();
    EXPECT_TRUE(status == BML_OK || status == BML_ERROR_INVALID_HANDLE);
    EXPECT_EQ(m_Runtime.FutureAwait(future, 0), BML_OK);
    EXPECT_EQ(m_Runtime.FutureRelease(future), BML_OK);
    EXPECT_EQ(m_Runtime.CloseClient(m_Provider), BML_ERROR_INVALID_HANDLE);
    ASSERT_EQ(m_Runtime.OpenClient("test.provider", &m_Provider), BML_OK);
    EXPECT_EQ(m_Runtime.RegisterRpc(m_Provider, rpc, nullptr, EchoRpc, nullptr), BML_OK);
}

TEST_F(ImcRuntimeTest, UnregisterWaitsForConcurrentCallerThreadRpc) {
    BML_ImcRpcId rpc = 0;
    ASSERT_EQ(m_Runtime.GetRpcId(m_Provider, "sample/v1/rpc/blocking", &rpc), BML_OK);
    std::promise<void> entered;
    std::promise<void> release;
    std::shared_future<void> releaseFuture = release.get_future().share();
    struct CallbackState {
        std::promise<void> *Entered;
        std::shared_future<void> *Release;
    } state{&entered, &releaseFuture};
    BML_ImcRpcRegistrationOptions options = BML_IMC_RPC_REGISTRATION_OPTIONS_INIT;
    options.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    ASSERT_EQ(m_Runtime.RegisterRpc(
                  m_Provider, rpc, &options,
                  [](BML_ImcRpcId, const BML_ImcMessage *, BML_ImcResponse *, void *userdata) {
                      auto *callback = static_cast<CallbackState *>(userdata);
                      callback->Entered->set_value();
                      callback->Release->wait();
                      return BML_OK;
                  },
                  &state),
              BML_OK);

    BML_ImcFuture future = nullptr;
    std::thread caller([&] {
        EXPECT_EQ(m_Runtime.CallRpc(m_Consumer, rpc, nullptr, nullptr, &future), BML_OK);
    });
    entered.get_future().wait();
    auto unregister = std::async(std::launch::async, [&] {
        return m_Runtime.UnregisterRpc(m_Provider, rpc);
    });
    EXPECT_EQ(unregister.wait_for(std::chrono::milliseconds(20)),
              std::future_status::timeout);
    release.set_value();
    caller.join();
    EXPECT_EQ(unregister.get(), BML_OK);
    ASSERT_NE(future, nullptr);
    EXPECT_EQ(m_Runtime.FutureRelease(future), BML_OK);
}

TEST_F(ImcRuntimeTest, UnsubscribeWaitsForConcurrentCallerThreadTopic) {
    BML_ImcTopicId topic = 0;
    ASSERT_EQ(m_Runtime.GetTopicId(m_Provider, "sample/v1/topic/blocking", &topic), BML_OK);
    std::promise<void> entered;
    std::promise<void> release;
    std::shared_future<void> releaseFuture = release.get_future().share();
    struct CallbackState {
        std::promise<void> *Entered;
        std::shared_future<void> *Release;
    } state{&entered, &releaseFuture};
    BML_ImcSubscribeOptions options = BML_IMC_SUBSCRIBE_OPTIONS_INIT;
    options.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    BML_ImcSubscription subscription = nullptr;
    ASSERT_EQ(m_Runtime.Subscribe(
                  m_Consumer, topic, &options,
                  [](BML_ImcTopicId, const BML_ImcMessage *, void *userdata) {
                      auto *callback = static_cast<CallbackState *>(userdata);
                      callback->Entered->set_value();
                      callback->Release->wait();
                  },
                  &state, &subscription),
              BML_OK);

    const std::uint8_t byte = 1;
    BML_ImcMessage message = BML_IMC_MESSAGE_INIT;
    message.Data = &byte;
    message.DataSize = sizeof(byte);
    std::thread publisher([&] {
        EXPECT_EQ(m_Runtime.Publish(m_Provider, topic, &message, nullptr), BML_OK);
    });
    entered.get_future().wait();
    auto unsubscribe = std::async(std::launch::async, [&] {
        return m_Runtime.Unsubscribe(m_Consumer, subscription);
    });
    EXPECT_EQ(unsubscribe.wait_for(std::chrono::milliseconds(20)),
              std::future_status::timeout);
    release.set_value();
    publisher.join();
    EXPECT_EQ(unsubscribe.get(), BML_OK);
}

TEST(ImcPerformanceGate, DirectRpcMeetsReleaseThreshold) {
#ifndef NDEBUG
    GTEST_SKIP() << "Performance gate runs only in Release builds";
#else
    BML::ModInvocationGate invocationGate;
    BML::ImcRuntime runtime(&invocationGate);
    BML_ImcClient provider = nullptr;
    BML_ImcClient consumer = nullptr;
    ASSERT_EQ(runtime.OpenClient("perf.provider", &provider), BML_OK);
    ASSERT_EQ(runtime.OpenClient("perf.consumer", &consumer), BML_OK);
    BML_ImcRpcId rpc = 0;
    ASSERT_EQ(runtime.GetRpcId(provider, "perf/v1/rpc/noop", &rpc), BML_OK);
    BML_ImcRpcRegistrationOptions registration = BML_IMC_RPC_REGISTRATION_OPTIONS_INIT;
    registration.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    ASSERT_EQ(runtime.RegisterRpc(provider, rpc, &registration,
        [](BML_ImcRpcId, const BML_ImcMessage *, BML_ImcResponse *, void *) {
            return BML_OK;
        }, nullptr), BML_OK);

    auto invoke = [&] {
        BML_ImcFuture future = nullptr;
        return runtime.CallRpc(consumer, rpc, nullptr, nullptr, &future) == BML_OK &&
               runtime.FutureRelease(future) == BML_OK;
    };
    for (int i = 0; i < 10000; ++i)
        ASSERT_TRUE(invoke());

    constexpr int ThroughputIterations = 200000;
    const auto throughputStart = std::chrono::steady_clock::now();
    for (int i = 0; i < ThroughputIterations; ++i)
        ASSERT_TRUE(invoke());
    const double seconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - throughputStart).count();
    const double callsPerSecond = ThroughputIterations / seconds;

    constexpr int LatencyIterations = 20000;
    std::vector<std::uint64_t> latencies;
    latencies.reserve(LatencyIterations);
    for (int i = 0; i < LatencyIterations; ++i) {
        const auto start = std::chrono::steady_clock::now();
        ASSERT_TRUE(invoke());
        latencies.push_back(static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - start).count()));
    }
    const auto percentile = latencies.begin() +
        static_cast<std::ptrdiff_t>(latencies.size() * 99 / 100);
    std::nth_element(latencies.begin(), percentile, latencies.end());
    const std::uint64_t p99Ns = *percentile;
    RecordProperty("calls_per_second", callsPerSecond);
    RecordProperty("p99_nanoseconds", p99Ns);
    EXPECT_GE(callsPerSecond, 1000000.0);
    EXPECT_LE(p99Ns, 5000u);
    EXPECT_EQ(runtime.UnregisterRpc(provider, rpc), BML_OK);
    EXPECT_EQ(runtime.CloseClient(consumer), BML_OK);
    EXPECT_EQ(runtime.CloseClient(provider), BML_OK);
#endif
}

TEST(ImcPerformanceGate, CallerThreadTopicMeetsReleaseThreshold) {
#ifndef NDEBUG
    GTEST_SKIP() << "Performance gate runs only in Release builds";
#else
    BML::ModInvocationGate invocationGate;
    BML::ImcRuntime runtime(&invocationGate);
    BML_ImcClient publisher = nullptr;
    BML_ImcClient consumer = nullptr;
    ASSERT_EQ(runtime.OpenClient("topic-perf.publisher", &publisher), BML_OK);
    ASSERT_EQ(runtime.OpenClient("topic-perf.consumer", &consumer), BML_OK);

    BML_ImcTopicId topic = 0;
    BML_ImcPayloadTypeId payloadType = 0;
    ASSERT_EQ(runtime.GetTopicId(publisher, "perf/v1/topic/noop", &topic), BML_OK);
    ASSERT_EQ(runtime.GetPayloadTypeId(publisher, "perf/v1/payload/noop", &payloadType),
              BML_OK);

    std::uint64_t deliveries = 0;
    BML_ImcSubscribeOptions options = BML_IMC_SUBSCRIBE_OPTIONS_INIT;
    options.Execution = BML_IMC_EXECUTION_CALLER_THREAD;
    options.ExpectedPayloadType = payloadType;
    BML_ImcSubscription subscription = nullptr;
    ASSERT_EQ(runtime.Subscribe(
                  consumer, topic, &options,
                  [](BML_ImcTopicId, const BML_ImcMessage *, void *userData) {
                      ++*static_cast<std::uint64_t *>(userData);
                  },
                  &deliveries, &subscription),
              BML_OK);

    const std::uint8_t byte = 1;
    BML_ImcMessage message = BML_IMC_MESSAGE_INIT;
    message.Data = &byte;
    message.DataSize = sizeof(byte);
    message.PayloadType = payloadType;
    auto publish = [&] {
        return runtime.Publish(publisher, topic, &message, nullptr) == BML_OK;
    };

    for (int i = 0; i < 10000; ++i)
        ASSERT_TRUE(publish());

    constexpr int ThroughputIterations = 200000;
    const auto throughputStart = std::chrono::steady_clock::now();
    for (int i = 0; i < ThroughputIterations; ++i)
        ASSERT_TRUE(publish());
    const double seconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - throughputStart).count();
    const double messagesPerSecond = ThroughputIterations / seconds;

    constexpr int LatencyIterations = 20000;
    std::vector<std::uint64_t> latencies;
    latencies.reserve(LatencyIterations);
    for (int i = 0; i < LatencyIterations; ++i) {
        const auto start = std::chrono::steady_clock::now();
        ASSERT_TRUE(publish());
        latencies.push_back(static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - start).count()));
    }
    const auto percentile = latencies.begin() +
        static_cast<std::ptrdiff_t>(latencies.size() * 99 / 100);
    std::nth_element(latencies.begin(), percentile, latencies.end());
    const std::uint64_t p99Ns = *percentile;
    RecordProperty("messages_per_second", messagesPerSecond);
    RecordProperty("p99_nanoseconds", p99Ns);
    EXPECT_GE(messagesPerSecond, 500000.0);
    EXPECT_LE(p99Ns, 10000u);
    EXPECT_EQ(deliveries,
              static_cast<std::uint64_t>(10000 + ThroughputIterations +
                                         LatencyIterations));

    EXPECT_EQ(runtime.Unsubscribe(consumer, subscription), BML_OK);
    EXPECT_EQ(runtime.CloseClient(consumer), BML_OK);
    EXPECT_EQ(runtime.CloseClient(publisher), BML_OK);
#endif
}
} // namespace
