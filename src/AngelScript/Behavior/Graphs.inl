// Symbols always go through the SDK. An Edit is the only draft that accepts
// the snapshot's original symbols alongside newly created ones.
namespace GraphBinding {
template <class T> T &Draft(T *g) {
    return *g;
}

Edit &Draft(Editing *e) {
    return Live(e);
}

template <class T, class K> void PortsBy(Bind b, S port, S key) {
    b(port + " In(" + key + ") const", [](T *v, K k) { return Draft(v).In(k); });
    b(port + " Out(" + key + ") const", [](T *v, K k) { return Draft(v).Out(k); });
    b(port + " Pin(" + key + ") const", [](T *v, K k) { return Draft(v).Pin(k); });
    b(port + " Pout(" + key + ") const", [](T *v, K k) { return Draft(v).Pout(k); });
    b(port + " Local(" + key + ") const", [](T *v, K k) { return Draft(v).Local(k); });
}

template <class T> void Ports(Bind b, S port) {
    PortsBy<T, uint32_t>(b, port, "uint");
    PortsBy<T, S>(b, port, "const string &in");
    b(port + " Target() const", [](T *v) { return Draft(v).Target(); });
}

template <class T> void Endpoints(Bind b, S port) {
    CheckedPort<T>(b);
    b(port + " From() const", [](T *e) { return e->From(); });
    b(port + " To() const", [](T *e) { return e->To(); });
    b("int Delay() const", [](T *e) { return e->Delay(); });
}

template <class T, class P> void Set(Bind b, S dest) {
    Inputs([&]<class V>(S, S arg) {
        using A = std::conditional_t<std::is_arithmetic_v<V>, V, const V &>;
        b("void Set(" + dest + "," + arg + ")",
          [](T *g, const P &p, A value) { Draft(g).Set(p, value); });
    });
    b("void Disconnect(" + dest + ")", [](T *g, const P &p) { Draft(g).Disconnect(p); });
}

template <class T, class E, class A, class B> void Redirect(Bind b, S edge, S pair) {
    b("void Reconnect(" + edge + "," + pair + ",FlowMode mode=BML::Normal)",
      [](T *g, const E &e, const A &a, const B &z, FlowMode m) { Draft(g).Reconnect(e, a, z, m); });
}

template <class T, class A, class B> void Connect(Bind b, S from, S to) {
    const auto pair = from + "," + to;
    b("Link Flow(" + pair + ",int frames=0,FlowMode mode=BML::Normal)",
      [](T *g, const A &a, const B &z, int delay, FlowMode m) {
          return Draft(g).Flow(a, z, delay, m);
      });
    b("void BindTo(" + pair + ")", [](T *g, const A &a, const B &z) { Draft(g).BindTo(a, z); });
    b("void ShareTo(" + pair + ")", [](T *g, const A &a, const B &z) { Draft(g).ShareTo(a, z); });
    b("void Push(" + pair + ")", [](T *g, const A &a, const B &z) { Draft(g).Push(a, z); });
    Redirect<T, Link, A, B>(b, "const Link &in", pair);
    if constexpr (std::is_same_v<T, Editing>)
        Redirect<T, LinkView, A, B>(b, "const LinkView &in", pair);
}

template <class T, class N> void Insert(Bind b, S node) {
    b("Node Refresh(" + node + ")", [](T *g, const N &n) { return Draft(g).Refresh(n); });
    b("void Insert(const Link &in," + node + ")",
      [](T *g, const Link &e, const N &n) { Draft(g).Insert(e, n); });
    if constexpr (std::is_same_v<T, Editing>) {
        b("void Insert(const LinkView &in," + node + ")",
          [](T *g, const LinkView &e, const N &n) { Draft(g).Insert(e, n); });
        b("Port AppendIn(" + node + ",const string &in)",
          [](T *g, const N &n, S name) { return Draft(g).AppendIn(n, name); });
        b("Port AppendOut(" + node + ",const string &in)",
          [](T *g, const N &n, S name) { return Draft(g).AppendOut(n, name); });
        b("Port AppendPin(" + node + ",const string &in,const Guid &in)",
          [](T *g, const N &n, S name, const Guid &type) {
              return Draft(g).AppendPin(n, name, type);
          });
        b("Port AppendPout(" + node + ",const string &in,const Guid &in)",
          [](T *g, const N &n, S name, const Guid &type) {
              return Draft(g).AppendPout(n, name, type);
          });
    }
}

template <class T> void DraftMethods(Bind b) {
    Ports<T>(b, "Port");
    b("Node Add(const Behavior &in)", [](T *g, const Behavior &v) { return Draft(g).Add(v); });
    b("Port AddInput(const string &in)", [](T *g, S n) { return Draft(g).AddInput(n); });
    b("Port AddOutput(const string &in)", [](T *g, S n) { return Draft(g).AddOutput(n); });
    b("Port AddPout(const string &in,const Guid &in)",
      [](T *g, S n, const Guid &type) { return Draft(g).AddPout(n, type); });
    Inputs([&]<class V>(S, S arg) {
        using A = std::conditional_t<std::is_arithmetic_v<V>, V, const V &>;
        b("Port AddLocal(const string &in," + arg + ",Access access=BML::Private)",
          [](T *g, S n, A value, Access access) { return Draft(g).AddLocal(n, value, access); });
        b("Port AddPin(const string &in," + arg + ")",
          [](T *g, S n, A value) { return Draft(g).AddPin(n, value); });
    });
    const char *p = "const Port &in", *v = "const PortView &in";
    Connect<T, Port, Port>(b, p, p);
    Set<T, Port>(b, p);
    Insert<T, Node>(b, "const Node &in");
    if constexpr (std::is_same_v<T, Editing>) {
        Connect<T, Port, PortView>(b, p, v);
        Connect<T, PortView, Port>(b, v, p);
        Connect<T, PortView, PortView>(b, v, v);
        Set<T, PortView>(b, v);
        Insert<T, NodeView>(b, "const NodeView &in");
    }
}

template <class From> void Neighbors(Bind b, S start) {
    const auto query = start + ",NodeView &out,const string &in filter=\"\") const";
    const auto link = start + ",LinkView &out,const string &in filter=\"\") const";
    b("int Next(" + query, [](GraphSnapshot *s, const From &f, NodeView &n, S filter) {
        return PublishResult(s->Next(f, filter), n);
    });
    b("int Previous(" + query, [](GraphSnapshot *s, const From &f, NodeView &n, S filter) {
        return PublishResult(s->Previous(f, filter), n);
    });
    b("int NextLink(" + link, [](GraphSnapshot *s, const From &f, LinkView &l, S filter) {
        return PublishResult(s->NextLink(f, filter), l);
    });
    b("int PreviousLink(" + link, [](GraphSnapshot *s, const From &f, LinkView &l, S filter) {
        return PublishResult(s->PreviousLink(f, filter), l);
    });
    b("int FindEndOfChain(" + start + ",NodeView &out) const",
      [](GraphSnapshot *s, const From &f, NodeView &out) {
          return PublishResult(s->FindEndOfChain(f), out);
      });
}

template<class T> void Sources(Bind b) {
    b("PortRef DirectSource() const", [](T *p) { return p->DirectSource(); });
    b("PortRef RealSource() const", [](T *p) { return p->RealSource(); });
    b("PortRef Destination(uint index=0) const", [](T *p,uint32_t i) { return p->Destination(i); });
}

void Snapshots(ScriptRegistrationContext &r) {
    Bind b{r, "GraphSnapshot"}, n{r, "NodeView"}, p{r, "PortView"};
    CheckedPort<GraphSnapshot>(b);
    b("int Ref(NodeRef &out) const",
      [](GraphSnapshot *s, NodeRef &out) { return PublishResult(s->Ref(), out); });
    CheckedPort<NodeView>(n);
    CheckedPort<PortView>(p);
    Sources<PortView>(p);
    Ports<GraphSnapshot>(b, "PortView");
    Ports<NodeView>(n, "PortView");
    Endpoints<LinkView>({r, "LinkView"}, "PortView");
    b("string Name() const", [](GraphSnapshot *s) { return s->Name(); });
    b("array<NodeView>@ Nodes() const", [](GraphSnapshot *s) {
        return Array(ScriptExecutionOwner(), "array<BML::NodeView>", s->Nodes());
    });
    b("array<LinkView>@ Links() const", [](GraphSnapshot *s) {
        return Array(ScriptExecutionOwner(), "array<BML::LinkView>", s->Links());
    });
    b("int FindFirst(const string &in,NodeView &out) const",
      [](GraphSnapshot *s, S key, NodeView &out) { return PublishResult(s->FindFirst(key), out); });
    b("int FindFirst(const string &in,NodeView &out,const Guid &in) const",
      [](GraphSnapshot *s, S key, NodeView &out, const Guid &type) {
          return PublishResult(s->FindFirst(key, type), out);
      });
    b("int FindUnique(const string &in,NodeView &out) const",
      [](GraphSnapshot *s, S key, NodeView &out) {
          return PublishResult(s->FindUnique(key), out);
      });
    b("int FindUnique(const string &in,NodeView &out,const Guid &in) const",
      [](GraphSnapshot *s, S key, NodeView &out, const Guid &type) {
          return PublishResult(s->FindUnique(key, type), out);
      });
    b("array<NodeView>@ FindAll(const string &in) const", [](GraphSnapshot *s, S key) {
        return Array(ScriptExecutionOwner(), "array<BML::NodeView>", s->FindAll(key));
    });
    b("array<NodeView>@ FindAll(const string &in,const Guid &in) const",
      [](GraphSnapshot *s, S key, const Guid &type) {
          return Array(ScriptExecutionOwner(), "array<BML::NodeView>", s->FindAll(key, type));
      });
    Neighbors<NodeView>(b, "const NodeView &in");
    Neighbors<PortView>(b, "const PortView &in");
    b("Edit@ Edit() const",
      [](GraphSnapshot *s) { return new Editing(ScriptExecutionOwner(), s->Edit()); });
    n("string Name() const", [](NodeView *node) { return node->Name(); });
    n("int Inspect(GraphSnapshot &out) const",
      [](NodeView *node, GraphSnapshot &out) { return PublishResult(node->Inspect(), out); });
    n("int Ref(NodeRef &out) const",
      [](NodeView *node, NodeRef &out) { return PublishResult(node->Ref(), out); });
    p("int Ref(PortRef &out) const",
      [](PortView *port, PortRef &out) { return PublishResult(port->Ref(), out); });
}

void References(ScriptRegistrationContext &r) {
    Bind n{r, "NodeRef"}, p{r, "PortRef"};
    CheckedPort<NodeRef>(n);
    Parameters<PortRef>(p);
    Sources<PortRef>(p);
    Ports<NodeRef>(n, "PortRef");
    n("bool IsActive() const", [](NodeRef *node) { return node->IsActive(); });
    n("int Activate(uint input=0,Activation mode=BML::Default) const",
      [](NodeRef *node, uint32_t input, Activation mode) {
          return node->Activate(input, mode).Code();
      });
    n("int Activate(const string &in,Activation mode=BML::Default) const",
      [](NodeRef *node, S key, Activation mode) { return node->Activate(key, mode).Code(); });
    n("int ActivateSceneReset() const",
      [](NodeRef *node) { return node->ActivateSceneReset().Code(); });
    p("bool IsActive() const", [](PortRef *port) { return port->IsActive(); });
}

// Borrow each array element only while the script argument is live. Copies
// retain the same draft; validation and atomic publication stay in the SDK.
template <class F> int Batch(Owner owner, void *array, F apply) {
    auto *state = Current(owner);
    if (!state)
        return BML_ERROR_ACCESS_DENIED;
    CKDWORD count{};
    if (!array || state->GetRuntimeForFacade().GetApi().ArrayGetSize(array, &count) != CKAS_OK || !count)
        return BML_ERROR_INVALID_PARAMETER;
    std::vector<Edit> edits;
    edits.reserve(count);
    for (CKDWORD i = 0; i < count; ++i) {
        const void *address = nullptr;
        if (state->GetRuntimeForFacade().GetApi().ArrayGetConstElementAddress(array, i, &address) != CKAS_OK || !address)
            return BML_ERROR_INVALID_PARAMETER;
        auto *e = *static_cast<Editing *const *>(address);
        if (!e || !e->Active())
            return BML_ERROR_INVALID_HANDLE;
        edits.emplace_back(e->value);
    }
    return apply(std::span<const Edit>(edits));
}

void Patches(ScriptRegistrationContext &r) {
    Bind b{r, "BehaviorService"}, p{r, "Patch"};
    b("int Commit(Edit@+ edit,Patch@ &out result,const string &in name=\"\") const",
      [](Service *s, Editing *edit, Installed *&out, S name) -> int {
          out = nullptr;
          if (!edit || !edit->Active())
              return BML_ERROR_INVALID_HANDLE;
          return Publish(s->Get().Commit(edit->value, name), s->issuer, out);
      });
    b("int Commit(const array<Edit@> &in edits,Patch@ &out result,const string &in name=\"\") "
      "const",
      [](Service *s, void *edits, Installed *&out, S name) {
          out = nullptr;
          return Batch(s->issuer, edits, [&](std::span<const Edit> drafts) {
              return Publish(s->Get().Commit(drafts, name), s->issuer, out);
          });
      });
    p("bool IsValid() const", [](Installed *h) { return h->Active() && h->value.IsValid(); });
    p("int Close()", [](Installed *h) { return Live(h).Close().Code(); });
    p("int SetEnabled(bool)",
      [](Installed *h, bool enabled) { return Live(h).SetEnabled(enabled).Code(); });
    p("int Replace(Edit@+ edit)", [](Installed *h, Editing *e) -> int {
        if (!e || !e->Active())
            return BML_ERROR_INVALID_HANDLE;
        return Live(h).Replace(e->value).Code();
    });
    p("int Replace(const array<Edit@> &in edits)", [](Installed *h, void *edits) {
        return Batch(h->owner, edits,
                     [&](std::span<const Edit> drafts) { return Live(h).Replace(drafts).Code(); });
    });
    p("int Resolve(const Node &in,NodeRef &out) const",
      [](Installed *h, const Node &node, NodeRef &out) {
          return PublishResult(Live(h).Resolve(node), out);
      });
    p("int Resolve(const Port &in,PortRef &out) const",
      [](Installed *h, const Port &port, PortRef &out) {
          return PublishResult(Live(h).Resolve(port), out);
      });
}

struct HookDelegate {
    std::shared_ptr<Delegate> callback;

    explicit HookDelegate(Fn *f) : callback(Capture(f)) {}

    void operator()(HookContext &frame) const {
        // Each nested invocation receives a distinct borrow. Invalidate it on
        // normal return and exception alike, even if script retains the handle.
        const auto release = [](Frame *f) {
            f->value = nullptr;
            f->Release();
        };
        std::unique_ptr<Frame, decltype(release)> view(new Frame(callback->issuer, &frame),
                                                       release);
        callback->Run(view.get());
    }
};

template <class L, class N, class P> void Attach(Bind e, S edge, S node, S port) {
    e("void Hook(" + edge + ",HookCallback@+)",
      [](Editing *h, const L &l, Fn *f) { Live(h).Hook(l, HookDelegate(f)); });
    e("void HookBefore(" + node + ",HookCallback@+)",
      [](Editing *h, const N &n, Fn *f) { Live(h).HookBefore(n, HookDelegate(f)); });
    e("void HookAfter(" + node + ",HookCallback@+)",
      [](Editing *h, const N &n, Fn *f) { Live(h).HookAfter(n, HookDelegate(f)); });
    e("void Tap(" + port + ",HookCallback@+)",
      [](Editing *h, const P &p, Fn *f) { Live(h).Tap(p, HookDelegate(f)); });
}

void Hooks(ScriptRegistrationContext &r) {
    Bind e{r, "Edit"}, f{r, "HookContext"};
    Attach<Link, Node, Port>(e, "const Link &in", "const Node &in", "const Port &in");
    Attach<LinkView, NodeView, PortView>(e, "const LinkView &in", "const NodeView &in",
                                         "const PortView &in");
    e("Node CreateHook(const string &in,uint,uint,HookCallback@+)",
      [](Editing *h, S name, uint32_t inputs, uint32_t outputs, Fn *fn) {
          return Live(h).CreateHook(name, inputs, outputs, HookDelegate(fn));
      });
    f("float DeltaTime() const",
      [](Frame *v) { return v->Active() && v->value ? v->value->DeltaTime() : 0.f; });
    f("NodeRef Node() const",
      [](Frame *v) { return v->Active() && v->value ? v->value->Node() : NodeRef{}; });
    f("bool IsInputActive(uint) const",
      [](Frame *v, uint32_t i) { return v->Active() && v->value && v->value->IsInputActive(i); });
    f("bool IsSkipped() const",
      [](Frame *v) { return v->Active() && v->value && v->value->IsSkipped(); });
    f("int Skip()", [](Frame *v) -> int {
        return v->Active() && v->value ? v->value->Skip().Code() : BML_ERROR_INVALID_HANDLE;
    });
    f("int ActivateOutput(uint)", [](Frame *v, uint32_t i) -> int {
        return v->Active() && v->value ? v->value->ActivateOutput(i).Code()
                                       : BML_ERROR_INVALID_HANDLE;
    });
    f("int ActivateAllOutputs()", [](Frame *v) -> int {
        return v->Active() && v->value ? v->value->ActivateAllOutputs().Code()
                                       : BML_ERROR_INVALID_HANDLE;
    });
}

void Text(ScriptRegistrationContext &r) {
    using T = Text2DOptions;
    Bind b{r, "Text2DOptions"}, e{r, "Edit"};
    b("string get_Text() const property", [](T *v) { return v->Text; });
    b("void set_Text(const string &in) property", [](T *v, S s) { v->Text = s; });
    Field<T>(r, b.name, "int FontIndex", offsetof(T, FontIndex));
    Field<T>(r, b.name, "int Alignment", offsetof(T, Alignment));
    Field<T>(r, b.name, "int Flags", offsetof(T, Flags));
    Field<T>(r, b.name, "VxRect Margin", offsetof(T, Margin));
    Field<T>(r, b.name, "Vec2 Offset", offsetof(T, Offset));
    Field<T>(r, b.name, "Vec2 ParagraphIndentation", offsetof(T, ParagraphIndentation));
    Field<T>(r, b.name, "ObjectRef BackgroundMaterial", offsetof(T, BackgroundMaterial));
    Field<T>(r, b.name, "ObjectRef CaretMaterial", offsetof(T, CaretMaterial));
    Field<T>(r, b.name, "float CaretSize", offsetof(T, CaretSize));
    e("Node CreateText2D(const ObjectRef &in,const string &in)",
      [](Editing *h, const Ref &target, S text) { return Live(h).CreateText2D(target, text); });
    e("Node CreateText2D(const ObjectRef &in,const Text2DOptions &in)",
      [](Editing *h, const Ref &target, const T &o) { return Live(h).CreateText2D(target, o); });
}
} // namespace GraphBinding

void Graphs(ScriptRegistrationContext &r) {
    using namespace GraphBinding;
    Bind g{r, "Graph"};
    g("array<Node>@ Nodes() const",
      [](Graph *v) { return Array(ScriptExecutionOwner(), "array<BML::Node>", v->Nodes()); });
    g("array<Link>@ Links() const",
      [](Graph *v) { return Array(ScriptExecutionOwner(), "array<BML::Link>", v->Links()); });
    CheckedPort<Node>({r, "Node"});
    CheckedPort<Port>({r, "Port"});
    Ports<Node>({r, "Node"}, "Port");
    Endpoints<Link>({r, "Link"}, "Port");
    DraftMethods<Graph>(g);
    DraftMethods<Editing>({r, "Edit"});
    Snapshots(r);
    References(r);
    Patches(r);
    Hooks(r);
    Text(r);
}
