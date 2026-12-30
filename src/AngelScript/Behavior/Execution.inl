// The SDK owns registrations. An EventHandle retained by the script only
// observes a ticket, including during the synchronous first step of Start.
ScriptEventHandle *Ticket(Owner owner, Events::Handle handle) {
    return new ScriptEventHandle(owner, std::move(handle));
}

template <class T> auto Local(T *ptr) {
    return std::unique_ptr<T, void (*)(T *)>(ptr, [](T *p) { p->Release(); });
}

enum class Observe { Output, Source, Subscription };

template <class Source, Observe Mode> auto Observer(Fn *fn) {
    return [d = Capture(fn)](const Source &self, const Outputs &o, Events::Handle sub) {
        auto event = Local(Mode == Observe::Subscription ? Ticket(d->issuer, sub) : nullptr);
        auto task = Local<Handle<Task>>(nullptr);
        void *source = nullptr;
        if constexpr (Mode != Observe::Output) {
            if constexpr (std::is_same_v<Source, Task>) {
                task.reset(new Handle<Task>(d->issuer, self));
                source = task.get();
            } else
                source = const_cast<InstanceRef *>(&self);
        }
        d->Invoke([&](auto &vm, auto &) {
            unsigned index = 0;
            if (source && vm.SetArgObject(index++, source) < 0)
                return false;
            if (vm.SetArgObject(index++, const_cast<Outputs *>(&o)) < 0)
                return false;
            return !event || vm.SetArgObject(index, event.get()) >= 0;
        });
    };
}

template <class T> auto &AccessObject(T *t) {
    if constexpr (std::is_same_v<T, InstanceRef>)
        return *t;
    else
        return Live(t);
}

template <class T, class Source, Observe Mode> void SubscribeTo(Bind b, S type) {
    auto signature = "int OnOutput(" + type + "@+ fn";
    b(signature + ") const", [](T *self, Fn *fn) {
        return fn ? AccessObject(self).OnOutput(Observer<Source, Mode>(fn)).Code()
                  : BML_ERROR_INVALID_PARAMETER;
    });
    b(signature + ",EventHandle@ &out) const", [](T *self, Fn *fn, ScriptEventHandle *&out) {
        out = nullptr;
        if (!fn)
            return BML_ERROR_INVALID_PARAMETER;
        auto result = AccessObject(self).OnOutput(Observer<Source, Mode>(fn));
        if (result)
            out = Ticket(ScriptExecutionOwner(), *result);
        return result.Code();
    });
}

template <class T, class Source> void Observers(Bind b, S name) {
    SubscribeTo<T, Source, Observe::Output>(b, "Observer");
    SubscribeTo<T, Source, Observe::Source>(b, name + "Observer");
    SubscribeTo<T, Source, Observe::Subscription>(b, name + "SubscriptionObserver");
}

template <class B, class T, Observe Mode> void Launch(Bind b, S sig, S fnName) {
    using H = Handle<T>;
    b(sig + "," + fnName + "@+ fn) const", [](Service *s, const B &v, H *&out, Fn *fn) {
        out = nullptr;
        if (!fn)
            return BML_ERROR_INVALID_PARAMETER;
        return Publish(s->Get().Start(v, Observer<Task, Mode>(fn)), s->issuer, out);
    });
    b(sig + "," + fnName + "@+ fn,EventHandle@ &out) const",
      [](Service *s, const B &v, H *&out, Fn *fn, ScriptEventHandle *&event) {
          out = nullptr;
          event = nullptr;
          if (!fn)
              return BML_ERROR_INVALID_PARAMETER;
          Events::Handle ticket;
          auto result = s->Get().Start(v, Observer<Task, Mode>(fn), ticket);
          if (result)
              event = Ticket(s->issuer, ticket);
          return Publish(std::move(result), s->issuer, out);
      });
}

template <class B, class T, class R> void Tasks(ScriptRegistrationContext &r, S name, S type) {
    using H = Handle<T>;
    std::string task = name + "Task";
    Bind b{r, "BehaviorService"}, t{r, task.c_str()};
    auto sig = "int Start(const " + name + "Behavior &in," + task + "@ &out";
    b(sig + ") const",
      [](Service *s, const B &v, H *&out) { return Publish(s->Get().Start(v), s->issuer, out); });
    Launch<B, T, Observe::Output>(b, sig, "Observer");
    Launch<B, T, Observe::Source>(b, sig, "TaskObserver");
    Launch<B, T, Observe::Subscription>(b, sig, "TaskSubscriptionObserver");
    t("TaskState State() const", [](H *h) { return Live(h).State(); });
    t("bool IsFinished() const", [](H *h) { return Live(h).IsFinished(); });
    t("int Cancel() const", [](H *h) { return Live(h).Cancel().Code(); });
    if constexpr (std::is_void_v<R>)
        t("int GetResult() const", [](H *h) { return Live(h).GetResult().Code(); });
    else
        t("int GetResult(" + type + " &out) const",
          [](H *h, R &out) { return PublishResult(Live(h).GetResult(), out); });
    Observers<H, Task>(t, "Task");
}

template <class T> void Instances(Bind b) {
    b("bool IsValid() const", [](T *h) { return AccessObject(h).IsValid(); });
    b("int Close() const", [](T *h) { return AccessObject(h).Close().Code(); });
    b("TargetRef Target() const", [](T *h) { return AccessObject(h).Target(); });
    Keys([&]<class K>(S k) {
        b("int Activate(" + k + (std::is_integral_v<K> ? " input=0" : " input") + ") const",
          [](T *h, K key) { return AccessObject(h).Activate(key).Code(); });
        b("SignalRef In(" + k + ") const", [](T *h, K key) { return AccessObject(h).In(key); });
        b("SignalRef Out(" + k + ") const", [](T *h, K key) { return AccessObject(h).Out(key); });
        b("InputRef Pin(" + k + ") const", [](T *h, K key) { return AccessObject(h).Pin(key); });
        b("OutputRef Pout(" + k + ") const", [](T *h, K key) { return AccessObject(h).Pout(key); });
        b("LocalRef Local(" + k + ") const",
          [](T *h, K key) { return AccessObject(h).Local(key); });
    });
    Observers<T, InstanceRef>(b, "Instance");
}

template <class P> void CheckedPort(Bind b) {
    b("bool IsValid() const", [](P *v) { return v->IsValid(); });
    b("int Error() const", [](P *v) { return v->Error().Code; });
}

template <class P> void Parameters(Bind b) {
    CheckedPort<P>(b);
    if constexpr (std::is_same_v<P, OutputRef> || std::is_same_v<P, PortRef>)
        b("int Get(array<ObjectRef>@ &out) const",
          [](P *p, void *&v) { return PublishObjects(p->template Get<std::vector<Ref>>(), v); });
    Values([&]<class T>(S type, S) {
        b("int Get(" + type + " &out) const",
          [](P *p, T &v) { return PublishResult(p->template Get<T>(), v); });
    });
    TaggedValues([&]<class T>(S type, S) {
        b("int Get(const Guid &in," + type + " &out) const",
          [](P *p, const Guid &tag, T &v) { return PublishResult(p->template Get<T>(tag), v); });
    });
    if constexpr (!std::is_same_v<P, OutputRef>) {
        Inputs([&]<class T>(S, S arg) {
            using A = std::conditional_t<std::is_arithmetic_v<T>, T, const T &>;
            b("int Set(" + arg + ") const", [](P *p, A v) { return p->Set(v).Code(); });
        });
    }
}

void Execution(ScriptRegistrationContext &r) {
    Tasks<Behavior, Task, Outputs>(r, "", "Outputs");
    Tasks<FloatBehavior, TypedTask<float>, float>(r, "Float", "float");
    Tasks<VoidBehavior, TypedTask<void>, void>(r, "Void", "");
    Instances<LiveInstance>({r, "Instance"});
    Instances<InstanceRef>({r, "InstanceRef"});
    Bind{r, "Instance"}("InstanceRef Ref() const", [](LiveInstance *i) { return Live(i).Ref(); });
    Bind{r, "InstanceRef"}("int Lock(Instance@ &out) const",
                           [](InstanceRef *i, LiveInstance *&out) {
                               return Publish(i->Lock(), ScriptExecutionOwner(), out);
                           });
    Parameters<InputRef>({r, "InputRef"});
    Parameters<OutputRef>({r, "OutputRef"});
    Parameters<LocalRef>({r, "LocalRef"});
    CheckedPort<SignalRef>({r, "SignalRef"});
    Bind{r, "SignalRef"}("bool IsActive() const", [](SignalRef *s) { return s->IsActive(); });
    Bind t{r, "TargetRef"};
    CheckedPort<TargetRef>(t);
    t("int Get(ObjectRef &out) const",
      [](TargetRef *p, Ref &out) { return PublishResult(p->Get(), out); });
    t("int Set(const ObjectRef &in) const",
      [](TargetRef *p, const Ref &v) { return p->Set(v).Code(); });
    Bind s{r, "Script"};
    s("bool IsValid() const", [](Scene *h) { return Live(h).IsValid(); });
    s("int Activate()", [](Scene *h) { return Live(h).Activate().Code(); });
    s("int Deactivate()", [](Scene *h) { return Live(h).Deactivate().Code(); });
    s("int Restart()", [](Scene *h) { return Live(h).Restart().Code(); });
    s("int Inspect(GraphSnapshot &out, View mode=BML::Logical) const",
      [](Scene *h, GraphSnapshot &out, View view) {
          return PublishResult(Live(h).Inspect(view), out);
      });
    s("int Close()", [](Scene *h) { return Live(h).Close().Code(); });
}
