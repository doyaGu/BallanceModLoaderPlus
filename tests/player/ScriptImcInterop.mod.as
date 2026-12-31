#include "test_scriptinterop_imc.as"

[bml.mod id="bml.script.imc.interop"
         name="BML Script IMC Interop"
         version="1.0.0"
         author="BML"
         description="Exercises generated IMC bindings from an ASMod"
         bml="0.3.14"]
class ScriptImcInterop {
    Test::Scriptinterop::Provider provider;
    BML::ImcSubscriptionRef@ nativeNotice;
    BML::ImcRequestRef@ initialCall;
    BML::ImcRequestRef@ noticeAck;
    BML::ImcRequestRef@ scriptLoopback;
    BML::ImcRequestRef@ dynamicLoopback;
    bool providerReady = false;
    bool routeLifecycleReady = false;
    bool nativeCallerServed = false;
    bool initialReply = false;
    bool nativeNoticeReceived = false;
    bool noticeAcknowledged = false;
    bool scriptLoopbackReply = false;
    bool dynamicLoopbackReply = false;
    bool providerSelfClosed = false;
    bool scriptNoticePublished = false;
    bool lifecycleNoticePublished = false;
    bool reported = false;
    BML::ImcRequestRef@ busyCall;
    BML::ImcRequestRef@ failedCall;
    int busyRuns = 0, failRuns = 0;
    int busyReplies = 0, failReplies = 0;
    int rejectedCalls = 0;
    int rawCalls = 0;

    void OnRawCall(const BML::Detail::ImcRecord &in request,
                   BML::Detail::ImcReply &inout reply) {
        ++rawCalls;
        reply.Complete(BML::ERROR_OK);
    }

    void OnRejected(int status, const BML::Detail::ImcRecord &in result) {
        if (status == BML::ERROR_INVALID_PARAMETER)
            ++rejectedCalls;
    }

    bool CheckNames(const BML::ModContext &in ctx) {
        const int invalid = BML::ERROR_INVALID_PARAMETER;
        string suffix = "\x00trailing";
        string route = "test.scriptinterop/v1/rpc/empty";
        string topic = "test.scriptinterop/v1/topic/empty";
        string payload = "test.scriptinterop/v1/payload/empty";
        BML::Detail::ImcRecord record;
        BML::Detail::ImcProviderRef@ raw = ctx._OpenImcProvider();
        BML::Detail::ImcRpcHandler@ handler = BML::Detail::ImcRpcHandler(this.OnRawCall);
        bool available = true;
        if (raw is null || suffix.length() != 9 ||
            raw._RegisterRpc(route + suffix, "", "", handler) != invalid ||
            raw._RegisterRpc(route, payload + suffix, "", handler) != invalid ||
            raw._RegisterRpc(route, "", payload + suffix, handler) != invalid ||
            raw._RegisterRpc(route, "", "", handler) != BML::ERROR_OK ||
            raw._UnregisterRpc(route + suffix) != invalid ||
            ctx._IsImcRpcAvailable(route + suffix, available) != invalid || available ||
            BML::Detail::IsImcRpcAvailable(ctx, route + suffix, available) != invalid || available ||
            ctx._IsImcRpcAvailable(route, available) != BML::ERROR_OK || !available)
            return false;

        BML::Detail::ImcCompletion@ callback = BML::Detail::ImcCompletion(this.OnRejected);
        BML::ImcRequestRef@ a = ctx._CallImc(route + suffix, "", "", record, callback);
        BML::ImcRequestRef@ b = BML::Detail::CallImc(ctx, route, payload + suffix, "", record, callback);
        BML::ImcRequestRef@ c = ctx._CallImc(route, "", payload + suffix, record, callback);
        if (a is null || b is null || c is null || a.Status != invalid ||
            b.Status != invalid || c.Status != invalid || rawCalls != 0 ||
            raw._UnregisterRpc(route) != BML::ERROR_OK)
            return false;

        BML::Detail::ImcTopicCallback@ receive = BML::Detail::ImcTopicCallback(this.OnRejected);
        BML::ImcSubscriptionRef@ badTopic = ctx._SubscribeImc(topic + suffix, payload, receive);
        BML::ImcSubscriptionRef@ badType = BML::Detail::SubscribeImc(ctx, topic, payload + suffix, receive);
        uint64 count = 1;
        return badTopic !is null && badType !is null &&
            badTopic.Status == invalid && !badTopic.IsValid &&
            badType.Status == invalid && !badType.IsValid &&
            ctx._GetImcSubscriberCount(topic + suffix, count) == invalid && count == 0 &&
            raw._GetSubscriberCount(topic + suffix, count) == invalid && count == 0 &&
            raw._GetSubscriberCount(topic, count) == BML::ERROR_OK && count == 0 &&
            ctx._PublishImc(topic + suffix, payload, record, count) == invalid && count == 0 &&
            raw._Publish(topic, payload + suffix, record, count) == invalid && count == 0 &&
            raw.Close() == BML::ERROR_OK;
    }

    void OnLoad(const BML::ModContext &in ctx) {
        if (!CheckNames(ctx)) {
            ctx.LogError("Script IMC name validation failed");
            return;
        }
        BML::ModContext copy = ctx;
        BML::ModContext empty;
        bool available = true;
        uint64 subscribers = 1;
        string route = "test.scriptinterop/v1/rpc/script_echo";
        if (BML::Detail::IsImcRpcAvailable(empty, route, available) != BML::ERROR_INVALID_HANDLE ||
            available || empty._GetImcSubscriberCount(route, subscribers) != BML::ERROR_INVALID_HANDLE ||
            subscribers != 0 || empty._OpenImcProvider() !is null ||
            BML::Detail::OpenImcProvider(empty) !is null)
            return;

        Test::Scriptinterop::Handlers handlers;
        @handlers.ScriptEcho = Test::Scriptinterop::ScriptEchoHandler(this.OnScriptEcho);
        if (provider.Start(empty, handlers) != BML::ERROR_INVALID_HANDLE)
            return;
        int providerStatus = provider.Start(copy, handlers);
        providerReady = providerStatus == BML::ERROR_OK &&
            copy._IsImcRpcAvailable(route, available) == BML::ERROR_OK && available &&
            BML::Detail::IsImcRpcAvailable(ctx, route, available) == BML::ERROR_OK && available;

        Test::Scriptinterop::DynamicEchoHandler@ dynamicHandler =
            Test::Scriptinterop::DynamicEchoHandler(this.OnDynamicEcho);
        int registerStatus = providerReady
            ? provider.RegisterDynamicEcho(dynamicHandler)
            : BML::ERROR_INVALID_HANDLE;
        int unregisterStatus = registerStatus == BML::ERROR_OK
            ? provider.UnregisterDynamicEcho()
            : BML::ERROR_INVALID_HANDLE;
        int reregisterStatus = unregisterStatus == BML::ERROR_OK
            ? provider.RegisterDynamicEcho(dynamicHandler)
            : BML::ERROR_INVALID_HANDLE;
        routeLifecycleReady = registerStatus == BML::ERROR_OK &&
            unregisterStatus == BML::ERROR_OK &&
            reregisterStatus == BML::ERROR_OK;

        Test::Scriptinterop::NativeNoticeCallback@ notice =
            Test::Scriptinterop::NativeNoticeCallback(this.OnNativeNotice);
        @nativeNotice = Test::Scriptinterop::SubscribeNativeNotice(ctx, notice, 8);

        int subscriptionStatus = nativeNotice is null
            ? BML::ERROR_INVALID_HANDLE : nativeNotice.Status;
        ctx.LogInfo("Script IMC setup: provider=" + providerStatus +
                    " subscription=" + subscriptionStatus +
                    " register=" + registerStatus +
                    " unregister=" + unregisterStatus +
                    " reregister=" + reregisterStatus);
    }

    string LargeLabel() {
        string text = "0123456789abcdef";
        for (int i = 0; i < 8; ++i)
            text += text;
        return text;
    }

    int OnScriptEcho(const Test::Scriptinterop::Number &in request,
                     Test::Scriptinterop::Number &out response) {
        if (request.Value == 888) {
            ++busyRuns;
            return BML::ERROR_BUSY;
        }
        if (request.Value == 889) {
            ++failRuns;
            return BML::ERROR_FAIL;
        }
        response.Value = request.Value + 1;
        if (request.Value == 30)
            nativeCallerServed = !request.HasLabels;
        if (request.Value == 60) {
            if (!request.HasLabels || request.Labels.length() != 5 ||
                request.Labels[0] != "" || request.Labels[1] != "short" ||
                request.Labels[2] != "a label longer than a small string" ||
                request.Labels[3] != "一段文本\x00中文测试语句" || request.Labels[4] != LargeLabel())
                return BML::ERROR_INVALID_PARAMETER;
            response.HasLabels = true;
            response.Labels = request.Labels;
            response.Labels[1] = "reply";
        }
        return BML::ERROR_OK;
    }

    int OnDynamicEcho(const Test::Scriptinterop::Number &in request,
                      Test::Scriptinterop::Number &out response) {
        if (request.Value != 70)
            return BML::ERROR_INVALID_PARAMETER;
        response.Value = request.Value + 1;
        int status = provider.Close();
        providerSelfClosed = status == BML::ERROR_OK && !provider.IsOpen();
        return status;
    }

    void OnNativeEcho(int status,
                      const Test::Scriptinterop::Number &in response) {
        if (status != BML::ERROR_OK)
            return;
        if (response.Value == 21)
            initialReply = true;
        else if (response.Value == 41)
            noticeAcknowledged = true;
    }

    void OnNativeNotice(int status,
                        const Test::Scriptinterop::Number &in message) {
        if (status != BML::ERROR_OK || message.Value != 40)
            return;
        nativeNoticeReceived = true;
        // The callback receives no ModContext, so the acknowledgement is
        // started from OnProcess after this flag is observed.
    }

    void OnScriptLoopback(int status,
                          const Test::Scriptinterop::Number &in response) {
        scriptLoopbackReply = status == BML::ERROR_OK && response.Value == 61 &&
            response.HasLabels && response.Labels.length() == 5 &&
            response.Labels[0] == "" && response.Labels[1] == "reply" &&
            response.Labels[2] == "a label longer than a small string" &&
            response.Labels[3] == "一段文本\x00中文测试语句" && response.Labels[4] == LargeLabel();
    }

    void OnDynamicLoopback(int status,
                           const Test::Scriptinterop::Number &in response) {
        dynamicLoopbackReply = status == BML::ERROR_OK && response.Value == 71;
    }

    void OnErrorReply(int status, const Test::Scriptinterop::Number &in response) {
        if (status == BML::ERROR_BUSY)
            ++busyReplies;
        if (status == BML::ERROR_FAIL)
            ++failReplies;
    }

    bool ErrorCallsComplete() {
        return busyRuns == 1 && failRuns == 1 && busyReplies == 1 && failReplies == 1 &&
            busyCall !is null && busyCall.IsComplete && !busyCall.IsValid &&
            busyCall.Status == BML::ERROR_BUSY && busyCall.Cancel() == BML::ERROR_INVALID_HANDLE &&
            failedCall !is null && failedCall.IsComplete && !failedCall.IsValid &&
            failedCall.Status == BML::ERROR_FAIL && failedCall.Cancel() == BML::ERROR_INVALID_HANDLE;
    }

    void OnProcess(const BML::ModContext &in ctx) {
        if (busyCall is null && providerReady) {
            Test::Scriptinterop::Number request;
            Test::Scriptinterop::ScriptEchoCallback@ callback =
                Test::Scriptinterop::ScriptEchoCallback(this.OnErrorReply);
            request.Value = 888;
            @busyCall = Test::Scriptinterop::BeginCallScriptEcho(ctx, request, callback, 250);
            request.Value = 889;
            @failedCall = Test::Scriptinterop::BeginCallScriptEcho(ctx, request, callback, 250);
        }
        bool nativeEchoAvailable = false;
        if (initialCall is null &&
            Test::Scriptinterop::IsNativeEchoAvailable(
                ctx, nativeEchoAvailable) == BML::ERROR_OK &&
            nativeEchoAvailable) {
            Test::Scriptinterop::Number request;
            request.Value = 20;
            Test::Scriptinterop::NativeEchoCallback@ completion =
                Test::Scriptinterop::NativeEchoCallback(this.OnNativeEcho);
            @initialCall = Test::Scriptinterop::BeginCallNativeEcho(
                ctx, request, completion);
        }

        if (nativeNoticeReceived && noticeAck is null) {
            Test::Scriptinterop::Number request;
            request.Value = 40;
            Test::Scriptinterop::NativeEchoCallback@ completion =
                Test::Scriptinterop::NativeEchoCallback(this.OnNativeEcho);
            @noticeAck = Test::Scriptinterop::BeginCallNativeEcho(
                ctx, request, completion);
        }

        bool scriptEchoAvailable = false;
        if (scriptLoopback is null && nativeCallerServed &&
            Test::Scriptinterop::IsScriptEchoAvailable(
                ctx, scriptEchoAvailable) == BML::ERROR_OK &&
            scriptEchoAvailable) {
            Test::Scriptinterop::Number request;
            request.Value = 60;
            request.HasLabels = true;
            request.Labels = {"", "short", "a label longer than a small string", "一段文本\x00中文测试语句", LargeLabel()};
            Test::Scriptinterop::ScriptEchoCallback@ completion =
                Test::Scriptinterop::ScriptEchoCallback(this.OnScriptLoopback);
            @scriptLoopback = Test::Scriptinterop::BeginCallScriptEcho(
                ctx, request, completion);
            request.Labels[1] = "changed after dispatch";
        }

        bool dynamicEchoAvailable = false;
        if (dynamicLoopback is null && routeLifecycleReady &&
            scriptLoopbackReply &&
            Test::Scriptinterop::IsDynamicEchoAvailable(
                ctx, dynamicEchoAvailable) == BML::ERROR_OK &&
            dynamicEchoAvailable) {
            Test::Scriptinterop::Number request;
            request.Value = 70;
            Test::Scriptinterop::DynamicEchoCallback@ completion =
                Test::Scriptinterop::DynamicEchoCallback(this.OnDynamicLoopback);
            @dynamicLoopback = Test::Scriptinterop::BeginCallDynamicEcho(
                ctx, request, completion);
        }

        if (!scriptNoticePublished) {
            uint64 subscribers = 0;
            if (Test::Scriptinterop::GetScriptNoticeSubscriberCount(
                    ctx, subscribers) == BML::ERROR_OK && subscribers > 0) {
                Test::Scriptinterop::Number notice;
                notice.Value = 50;
                uint64 delivered = 0;
                scriptNoticePublished =
                    Test::Scriptinterop::PublishScriptNotice(
                        ctx, notice, delivered) == BML::ERROR_OK && delivered > 0;
            }
        }

        if (dynamicLoopbackReply && !lifecycleNoticePublished) {
            Test::Scriptinterop::Number notice;
            notice.Value = 71;
            uint64 delivered = 0;
            lifecycleNoticePublished =
                Test::Scriptinterop::PublishScriptNotice(
                    ctx, notice, delivered) == BML::ERROR_OK && delivered > 0;
        }

        if (!reported && providerReady && routeLifecycleReady &&
            providerSelfClosed && nativeNotice !is null &&
            initialReply && nativeNoticeReceived && noticeAcknowledged &&
            scriptLoopbackReply && dynamicLoopbackReply && scriptNoticePublished &&
            lifecycleNoticePublished) {
            uint64 dropped = 0;
            bool handlesOk = initialCall !is null && initialCall.IsComplete && !initialCall.IsValid &&
                initialCall.Cancel() == BML::ERROR_INVALID_HANDLE &&
                initialCall.Status == BML::ERROR_OK && noticeAck !is null &&
                noticeAck.IsComplete && noticeAck.Status == BML::ERROR_OK &&
                scriptLoopback !is null && scriptLoopback.IsComplete &&
                scriptLoopback.Status == BML::ERROR_OK &&
                dynamicLoopback !is null && dynamicLoopback.IsComplete &&
                dynamicLoopback.Status == BML::ERROR_OK &&
                nativeNotice.GetDroppedCount(dropped) == BML::ERROR_OK &&
                dropped == 0;
            if (!handlesOk || !ErrorCallsComplete() || rejectedCalls != 3 || rawCalls != 0)
                return;
            ctx.LogInfo("Script IMC interop: status=pass rpc_client=true " +
                        "rpc_provider=true topic_subscriber=true topic_publisher=true " +
                        "script_loopback=true dynamic_routes=true " +
                        "provider_self_close=true handles=true");
            reported = true;
        }
    }

    void OnUnload(const BML::ModContext &in ctx) {
        int subscriptionStatus = nativeNotice is null
            ? BML::ERROR_INVALID_HANDLE : nativeNotice.Cancel();
        uint64 dropped = 1;
        if (!ErrorCallsComplete() || nativeNotice is null || nativeNotice.IsValid ||
            nativeNotice.GetDroppedCount(dropped) != BML::ERROR_INVALID_HANDLE || dropped != 0 ||
            nativeNotice.Cancel() != BML::ERROR_INVALID_HANDLE)
            return;
        @nativeNotice = null;
        int providerStatus = provider.Close();
        ctx.LogInfo("Script IMC interop unload: provider_closed=" +
                    (providerStatus == BML::ERROR_OK ? "true" : "false") +
                    " subscription_cancelled=" +
                    (subscriptionStatus == BML::ERROR_OK ? "true" : "false"));
    }
}
