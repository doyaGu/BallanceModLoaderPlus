#include "test_sample_imc.hpp"

#include "Imc/ImcRuntime.h"
#include "Loader/ModInvocationGate.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace {

BML::ImcRuntime *g_Runtime = nullptr;

BML::ImcRuntime *Runtime() noexcept {
    return g_Runtime;
}

namespace SampleApi = BML::Imc::Generated::Test::Sample;

struct ScalarStateSource {
    int Status = BML_OK;
    std::uint64_t Calls = 0;
};

int ReadScalarState(SampleApi::ScalarStateValue &out, void *userdata) {
    auto *source = static_cast<ScalarStateSource *>(userdata);
    if (!source)
        return BML_ERROR_INVALID_PARAMETER;
    ++source->Calls;
    if (source->Status != BML_OK)
        return source->Status;
    out.Flag = true;
    out.Count = 5;
    out.Ratio = 2.5f;
    return BML_OK;
}

struct SelfClosingScalarStateSource {
    std::unique_ptr<SampleApi::Provider> *Owner = nullptr;
    std::uint64_t Calls = 0;
};

int ReadScalarStateAndDestroyProvider(SampleApi::ScalarStateValue &out,
                                      void *userdata) {
    auto *source = static_cast<SelfClosingScalarStateSource *>(userdata);
    if (!source || !source->Owner)
        return BML_ERROR_INVALID_PARAMETER;
    ++source->Calls;
    out.Flag = true;
    out.Count = 1;
    out.Ratio = 1.0f;
    source->Owner->reset();
    return BML_OK;
}

class ImcGeneratedRuntimeIntegrationTest : public testing::Test {
protected:
    void SetUp() override {
        ASSERT_EQ(g_Runtime, nullptr);
        g_Runtime = &m_Runtime;
        ASSERT_EQ(m_Provider.Open(BML::Context(1)), BML_OK);
        ASSERT_EQ(m_Provider.RegisterState(
                          &ReadScalarState, &m_Source,
                          BML_IMC_EXECUTION_CALLER_THREAD),
                  BML_OK);
        ASSERT_EQ(m_Client.Open(BML::Context(2)), BML_OK);
    }

    void TearDown() override {
        EXPECT_EQ(m_Client.Close(), BML_OK);
        EXPECT_EQ(m_Provider.Close(), BML_OK);
        g_Runtime = nullptr;
    }

    BML::ModInvocationGate m_InvocationGate;
    BML::ImcRuntime m_Runtime{&m_InvocationGate};
    ScalarStateSource m_Source;
    SampleApi::Provider m_Provider;
    SampleApi::Client m_Client;
};

template <auto Method, class... Args>
int BML_CDECL Forward(Args... args) {
    return Runtime() ? (Runtime()->*Method)(args...) : BML_ERROR_FROZEN;
}
} // namespace

int BML_CDECL BML_GetInterface(const char *id, uint16_t major, const void **out) {
    static const auto api = [] {
        BML_Imc table{};
        table.Header = BML_IFACE_HEADER(BML_Imc, BML_IMC_INTERFACE_ID, 1, 0);
        table.OpenClient = [](BML_ModContextHandle token, BML_ImcClient *client) {
            if (!Runtime()) return BML_ERROR_FROZEN;
            switch (token) {
            case 1: return Runtime()->OpenClient("bml.core.test", client);
            case 2: return Runtime()->OpenClient("consumer.test", client);
            case 3: return Runtime()->OpenClient("self-closing.provider", client);
            default: return BML_ERROR_INVALID_HANDLE;
            }
        };
        table.CloseClient = Forward<&BML::ImcRuntime::CloseClient>;
        table.GetRpcId = Forward<&BML::ImcRuntime::GetRpcId>;
        table.GetPayloadTypeId = Forward<&BML::ImcRuntime::GetPayloadTypeId>;
        table.GetTopicId = Forward<&BML::ImcRuntime::GetTopicId>;
        table.IsRpcAvailable = Forward<&BML::ImcRuntime::IsRpcAvailable>;
        table.RegisterRpc = Forward<&BML::ImcRuntime::RegisterRpc>;
        table.CallRpc = Forward<&BML::ImcRuntime::CallRpc>;
        table.ResponseReserve = BML::ImcRuntime::ResponseReserve;
        table.ResponseCommit = BML::ImcRuntime::ResponseCommit;
        table.FutureAwait = Forward<&BML::ImcRuntime::FutureAwait>;
        table.FutureGetResult = Forward<&BML::ImcRuntime::FutureGetResult>;
        table.FutureRelease = Forward<&BML::ImcRuntime::FutureRelease>;
        return table;
    }();
    *out = nullptr;
    if (std::strcmp(id, BML_IMC_INTERFACE_ID) != 0 || major != 1) return BML_ERROR_NOT_FOUND;
    *out = &api;
    return BML_OK;
}

TEST_F(ImcGeneratedRuntimeIntegrationTest,
       GeneratedRuntimeInterfaceRoundTripsThroughActualTransport) {
    SampleApi::ScalarStateValue state{};
    ASSERT_EQ(m_Client.CallState(state), BML_OK);
    EXPECT_TRUE(state.Flag);
    EXPECT_EQ(state.Count, 5);
    EXPECT_FLOAT_EQ(state.Ratio, 2.5f);
    EXPECT_EQ(m_Source.Calls, 1u);

    BML_ImcStats stats{sizeof(BML_ImcStats)};
    ASSERT_EQ(m_Runtime.GetStats(m_Client.Handle(), &stats), BML_OK);
    EXPECT_EQ(stats.RpcCalls, 1u);
    EXPECT_EQ(stats.RpcCompleted, 1u);
    EXPECT_EQ(stats.RpcFailed, 0u);
}

TEST_F(ImcGeneratedRuntimeIntegrationTest,
       GeneratedRuntimeInterfacePreservesProviderFailure) {
    m_Source.Status = BML_ERROR_IMC_UNSUPPORTED;
    SampleApi::ScalarStateValue state{};
    EXPECT_EQ(m_Client.CallState(state), BML_ERROR_IMC_UNSUPPORTED);
    EXPECT_EQ(m_Source.Calls, 1u);

    BML_ImcStats stats{sizeof(BML_ImcStats)};
    ASSERT_EQ(m_Runtime.GetStats(m_Client.Handle(), &stats), BML_OK);
    EXPECT_EQ(stats.RpcCalls, 1u);
    EXPECT_EQ(stats.RpcCompleted, 0u);
    EXPECT_EQ(stats.RpcFailed, 1u);
}

TEST_F(ImcGeneratedRuntimeIntegrationTest,
       GeneratedRuntimeInterfaceObservesProviderUnload) {
    ASSERT_EQ(m_Provider.Close(), BML_OK);
    bool available = true;
    ASSERT_EQ(m_Client.IsStateAvailable(available), BML_OK);
    EXPECT_FALSE(available);

    SampleApi::ScalarStateValue state{};
    EXPECT_EQ(m_Client.CallState(state), BML_ERROR_IMC_ENDPOINT_NOT_FOUND);
    EXPECT_EQ(m_Source.Calls, 0u);
}

TEST_F(ImcGeneratedRuntimeIntegrationTest,
       GeneratedProviderCanBeDestroyedByItsOwnHandler) {
    ASSERT_EQ(m_Provider.Close(), BML_OK);
    auto provider = std::make_unique<SampleApi::Provider>();
    SelfClosingScalarStateSource source{&provider};
    SampleApi::Provider::Handlers handlers{};
    handlers.Userdata = &source;
    handlers.State = &ReadScalarStateAndDestroyProvider;
    ASSERT_EQ(provider->Start(handlers, BML::Context(3)), BML_OK);

    SampleApi::ScalarStateValue state{};
    EXPECT_EQ(m_Client.CallState(state), BML_OK);
    EXPECT_EQ(source.Calls, 1u);
    EXPECT_EQ(provider, nullptr);

    bool available = true;
    ASSERT_EQ(m_Client.IsStateAvailable(available), BML_OK);
    EXPECT_FALSE(available);
}

TEST_F(ImcGeneratedRuntimeIntegrationTest,
       GeneratedRuntimeInterfaceMeetsPerformanceBudget) {
#ifndef NDEBUG
    GTEST_SKIP() << "Performance gate runs only in Release builds";
#else
    SampleApi::ScalarStateValue state{};
    auto invokeGenerated = [&] { return m_Client.CallState(state) == BML_OK; };
    const BML_ImcCallOptions callOptions = BML_IMC_CALL_OPTIONS_INIT;
    const void *service = nullptr;
    ASSERT_EQ(BML_GetInterface(BML_IMC_INTERFACE_ID, 1, &service), BML_OK);
    const auto *api = static_cast<const BML_Imc *>(service);
    auto invokeTransport = [&] {
        BML_ImcFuture future = nullptr;
        int status = api->CallRpc(m_Client.Handle(), m_Client.StateRpcId(),
                                     nullptr, &callOptions, &future);
        if (status == BML_OK)
            status = api->FutureAwait(future, callOptions.TimeoutMs);

        BML_ImcMessage message = BML_IMC_MESSAGE_INIT;
        if (status == BML_OK)
            status = api->FutureGetResult(future, &message);
        if (status == BML_OK &&
            message.PayloadType != m_Client.ScalarStatePayloadType())
            status = BML_ERROR_TYPE_MISMATCH;

        const int releaseStatus = future
            ? api->FutureRelease(future)
            : BML_OK;
        return status == BML_OK && releaseStatus == BML_OK;
    };
    for (int index = 0; index < 10000; ++index)
        ASSERT_TRUE(invokeGenerated());
    for (int index = 0; index < 10000; ++index)
        ASSERT_TRUE(invokeTransport());

    struct ThroughputMeasurement {
        double CallsPerSecond;
        std::uint64_t Failures;
    };
    auto measureThroughput = [](auto &&invoke, int iterations) {
        std::uint64_t failures = 0;
        const auto start = std::chrono::steady_clock::now();
        for (int index = 0; index < iterations; ++index)
            failures += invoke() ? 0u : 1u;
        const double seconds = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - start).count();
        return ThroughputMeasurement{iterations / seconds, failures};
    };

    constexpr int ThroughputIterations = 1000000;
    const auto generated =
        measureThroughput(invokeGenerated, ThroughputIterations);
    const auto transport =
        measureThroughput(invokeTransport, ThroughputIterations);
    const double relativeThroughput =
        generated.CallsPerSecond / transport.CallsPerSecond;

    constexpr int LatencyIterations = 10000;
    std::uint64_t failedLatencyCalls = 0;
    std::vector<std::uint64_t> latencies;
    latencies.reserve(LatencyIterations);
    for (int index = 0; index < LatencyIterations; ++index) {
        const auto start = std::chrono::steady_clock::now();
        const bool succeeded = invokeGenerated();
        latencies.push_back(static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - start).count()));
        failedLatencyCalls += succeeded ? 0u : 1u;
    }
    const auto percentile = latencies.begin() +
        static_cast<std::ptrdiff_t>(latencies.size() * 99 / 100);
    std::nth_element(latencies.begin(), percentile, latencies.end());
    const std::uint64_t p99Ns = *percentile;

    RecordProperty("calls_per_second", generated.CallsPerSecond);
    RecordProperty("transport_calls_per_second", transport.CallsPerSecond);
    RecordProperty("relative_throughput", relativeThroughput);
    RecordProperty("p99_nanoseconds", p99Ns);
    EXPECT_EQ(generated.Failures, 0u);
    EXPECT_EQ(transport.Failures, 0u);
    EXPECT_EQ(failedLatencyCalls, 0u);
    // Shared runners may not sustain the absolute target. On those machines,
    // bound the generated facade's overhead against the same-process transport.
    constexpr double AbsoluteThroughputTarget = 1000000.0;
    constexpr double MinimumRelativeThroughput = 0.8;
    EXPECT_TRUE(generated.CallsPerSecond >= AbsoluteThroughputTarget ||
                relativeThroughput >= MinimumRelativeThroughput)
        << "generated=" << generated.CallsPerSecond
        << " calls/s, transport=" << transport.CallsPerSecond
        << " calls/s, ratio=" << relativeThroughput;
    EXPECT_LE(p99Ns, 5000u);
#endif
}
