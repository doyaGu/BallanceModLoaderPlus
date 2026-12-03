# Communication from script mods

Choose the smallest existing mechanism that matches the data and execution
model. For cross-mod services, scripts use the generated AngelScript facade;
the raw message codec and transport handles remain generated-only details.

## Mod identity and dependencies

`ModRef` reports another mod's id, version, load state, and diagnostic. Declare
required and optional load-order relationships with `[bml.require]` and
`[bml.optional]`; use `ModRef` to inspect the result, not to build a second
runtime dependency graph.

## DataShare

Use DataShare for small named scalar or byte values in the same process.

Synchronous typed read:

```angelscript
bool enabled = false;
ctx.DataShare("BML").ReadBool("feature.enabled", enabled);
uint size = 0;
ctx.DataShare("BML").SizeOf("feature.enabled", size);
```

Use a one-shot request when waiting for a value that may not exist yet, or `Watch`
to keep observing sets and removals continuously:

```angelscript
void ReceiveGreeting(const BML::Context &in ctx,
                     const BML::DataShareEvent &in event) {
  string text;
  if (event.HasValue && event.HasBytes && event.ReadString(text) == BML::ERROR_OK) {
    ctx.Log().Info("demo.greeting = " + text);
  } else if (event.IsRemoved) {
    ctx.Log().Info("removed " + event.Key);
  } else {
    ctx.Log().Info("empty " + event.Key);
  }
}

void OnLoad(const BML::Context &in ctx) {
  BML::DataShareHandle@ request;
  if (ctx.DataShare("remote").RequestOnce("greeting",
          BML::DataShareCallback(this.ReceiveGreeting), request) != BML::ERROR_OK)
    ctx.Log().Warn("failed to request remote.greeting");
}
```

Callbacks execute at a BML+ game-thread safepoint; continuous `Watch` coalesces
rapid updates to the latest `Version` per key. A request/watch becomes inert
after natural completion (`ONCE`), cancellation, unload, or reload replacement.
Pending callbacks are cancelled when their owner unloads.

`BML::DataShareEvent` inspects the entry in callback (`Key`, `Kind`, `Version`,
`HasValue`, `IsRemoved`, `HasBytes`, `IsInitial`, `IsFinal`, `ReadBytes`,
`ReadString`, `ReadInt`, and the remaining typed readers). Call
`handle.Cancel()` to stop a pending request or active watch.

For scoped stores call `ctx.DataShare("MyScope")` instead of the global loader store.

DataShare is not a schema system. Both sides must agree on the name, namespace,
and value type. Use it for a small piece of state, not request routing, event
streams, large payloads, or a protocol that must evolve independently.

## Built-in typed services

For BML+ runtime, gameplay, event, UI, and speedrun features, use the existing
typed script APIs. They project the loader's own interface structs, which is
where loader capability lives; IMC carries none of it, and no transport handle or
payload decoding is involved.

For communication among CKAngelScript runtime scripts and components, use
CKAngelScript `Message` or `Async` when that execution model fits. A BML+ fixed
callback cannot suspend.

## Generated IMC services

IMC is for an API one mod publishes for other mods. Use generated IMC when such a
service needs one or more of these properties:

- typed request and response messages;
- asynchronous completion;
- ordered Topic delivery with bounded capacity and dropped-message reporting;
- stable field and endpoint identities across versions;
- explicit thread policy; or
- throughput that should stay in native code.

A service author writes one `.imc` interface and commits its `.imc.lock`.
Codegen can emit both `*_imc.hpp` and `*_imc.as`; both describe the same records,
routes, status codes, and compatibility rules. Native and script mods may be
mixed in any Client/Provider pairing.

The generated script facade provides:

- `Is*Available(ctx, available)` and asynchronous `BeginCall*` RPC calls;
- `Subscribe*`, `Publish*`, and `Get*SubscriberCount` Topic operations;
- a typed `Handlers` object and `Provider::Start/Open/Close`; and
- `ImcRequestRef` and `ImcSubscriptionRef` lifetime handles.

Include the generated file before the `[bml.mod]` metadata. Do not call the
internal `BML::Detail` IMC helpers or codec types yourself;
they are the stable bridge used by generated code. See
[Inter-mod communication](../imc.md) and
[Create a typed IMC API](../imc-author-guide.md).

## Design a script-facing native service

A useful split for performance-sensitive services is:

```text
generated IMC interface
     /             \
native Provider   generated AS Client
native hot path   script policy and UI
```

No CKAngelScript extension is needed for that boundary. Add one only when a
script must directly borrow plugin-specific native objects or use engine
primitives that cannot be represented by IMC records.

Avoid a new service when DataShare or an existing BML+/CKAngelScript API already
owns the operation. Avoid a script façade when no script consumer exists.

## Performance rules

- Script IMC handlers and callbacks execute on the game thread; keep them
  bounded. Caller-thread handlers are native-only.
- Move parsing, preparation, and large native work out of per-frame script
  callbacks.
- Do not rebuild stable gameplay snapshots or repeat scene scans every frame.
- Give Topics a bounded capacity, drain them regularly, and inspect dropped
  counts.
- Keep high-rate native data in native structures. Cross into script at a lower
  rate with the values the script actually uses.
- Do not hand-write JSON, byte codecs, or numeric field ids for a typed service;
  generated IMC already supplies the schema and bindings.

Return to [Script mods](index.md) or open the
[script API reference](api.md).
