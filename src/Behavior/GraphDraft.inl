// Pure authoring operations never enter CK. A single critical section checks
// symbol ownership and updates the draft. Copies detach on the first write.
template <class T> T *DraftItem(Id id, ContextId ctx = 0) {
    auto it = items.find(id);
    return it != items.end() && it->second.owner == ctx ? std::get_if<T>(&it->second.data)
                                                        : nullptr;
}

GraphData *Draft(Id id, ContextId ctx = 0) {
    auto *d = DraftItem<Description>(id, ctx);
    return d ? d->graph.get() : nullptr;
}

Symbol *LiveSymbol(Id id, ContextId ctx = 0) {
    auto *s = DraftItem<Symbol>(id, ctx);
    auto *g = s ? Draft(s->graph, ctx) : nullptr;
    if (!g)
        return nullptr;
    auto index = s->address.node;
    if (s->role == Role::Link)
        return index < g->links.size() ? s : nullptr;
    return !index || g->revisions[index - 1] == s->revision ? s : nullptr;
}

const Address *GetAddress(Id graph, Id symbol, Role role = Role::Port) {
    auto ctx = items.at(graph).owner;
    auto *g = Draft(graph, ctx);
    if (auto *v = DraftItem<View>(symbol, ctx); v && v->image == g->base && v->role == role) {
        if (role == Role::Link || !v->address.node || !g->revisions[v->address.node - 1])
            return &v->address;
    }
    auto *s = LiveSymbol(symbol, ctx);
    return s && s->graph == graph && s->role == role ? &s->address : nullptr;
}

int Publish(Id graph, Role role, const Address &address, Id *out) {
    auto &item = items.at(graph);
    auto &g = std::get<Description>(item.data).graph;
    auto revision = role == Role::Link || !address.node ? 0 : g->revisions[address.node - 1];
    return StoreLocked(item.owner, Symbol{graph, role, address, revision, g}, out);
}

template <class F> int Author(ContextId ctx, Id id, F fn) {
    if (int rc = SceneAccess(ctx))
        return rc;
    return Runtime::Guard([&]() -> int {
        std::lock_guard lock(mutex);
        auto *d = DraftItem<Description>(id, ctx);
        if (!d || !d->graph)
            return BML_ERROR_INVALID_HANDLE;
        if (d->graph->sealed)
            return BML_ERROR_FROZEN;
        if (!ctx && d->graph.use_count() != 1)
            d->graph = std::make_shared<GraphData>(*d->graph);
        return fn(*d->graph);
    });
}

int BML_CDECL CreateGraph(const char *name, Id *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    if (!name || !utils::IsValidUtf8(name))
        return BML_ERROR_INVALID_PARAMETER;
    return Runtime::Guard([&] {
        Description d;
        d.graph = std::make_shared<GraphData>();
        d.graph->name = name;
        return Store(0, std::move(d), out);
    });
}

int BML_CDECL Add(ContextId ctx, Id id, Id child, Id *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    return Author(ctx, id, [&](GraphData &g) {
        auto *d = DraftItem<Description>(child);
        if (!d || child == id)
            return BML_ERROR_INVALID_HANDLE;
        g.revisions.reserve(g.nodes.size() + 1);
        g.nodes.push_back(*d);
        g.revisions.push_back(0);
        return Publish(id, Role::Node, {g.nodes.size()}, out);
    });
}

int AddDeclaration(ContextId ctx, Id id, uint32_t kind, const char *name, Guid type,
                   const BML_BehaviorValue *initial, uint32_t access, Id *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    if (kind > BML_BEHAVIOR_LOCAL || !name || !utils::IsValidUtf8(name) ||
        access > BML_BEHAVIOR_READ_WRITE)
        return BML_ERROR_INVALID_PARAMETER;
    return Author(ctx, id, [&](GraphData &g) -> int {
        Declaration port{name, {}, access};
        if (kind == BML_BEHAVIOR_PIN || kind == BML_BEHAVIOR_LOCAL) {
            if (!initial)
                return BML_ERROR_INVALID_PARAMETER;
            if (int rc = port.initial.Assign(*initial))
                return rc;
            if (int rc = port.initial.Convert(Type(type)))
                return rc;
        } else if (kind == BML_BEHAVIOR_POUT) {
            if (initial || !(type.Data1 || type.Data2))
                return BML_ERROR_INVALID_PARAMETER;
            port.initial.type = Type(type);
        } else if (initial || type.Data1 || type.Data2)
            return BML_ERROR_INVALID_PARAMETER;
        auto &list = g.ports[kind];
        if (list.size() >= INT_MAX)
            return BML_ERROR_OUT_OF_MEMORY;
        Address a{0, kind, Selector(BML_BehaviorIndex(static_cast<uint32_t>(list.size())))};
        list.push_back(std::move(port));
        return Publish(id, Role::Port, a, out);
    });
}

int BML_CDECL AddLocal(ContextId ctx, Id id, const char *name, const BML_BehaviorValue *v,
                       uint32_t access, Id *out) {
    return AddDeclaration(ctx, id, BML_BEHAVIOR_LOCAL, name, v ? v->Type : Guid{}, v, access, out);
}

int BML_CDECL AddGraphPort(ContextId ctx, Id id, Id node, uint32_t kind, const char *name, Guid type,
                      const BML_BehaviorValue *initial, Id *out) {
    if (ctx && node && out && name && utils::IsValidUtf8(name) && kind < BML_BEHAVIOR_LOCAL &&
        !initial && ((kind >= BML_BEHAVIOR_PIN) == bool(type.Data1 || type.Data2))) {
        *out = 0;
        return Author(ctx, id, [&](GraphData &g) {
            auto *a = GetAddress(id, node, Role::Node);
            if (!a || !a->node)
                return BML_ERROR_INVALID_HANDLE;
            // Positions on new BBs are not known until Settings run. Keep
            // those symbols separate from existing numeric indices.
            size_t i = UINT32_MAX - g.appended.size();
            if (a->node < g.base->nodes.size()) {
                i = g.base->nodes[a->node].ports[kind].size();
                for (auto &append : g.appended)
                    if (append.port.node == a->node && append.port.kind == kind)
                        ++i;
            }
            Address port{a->node, kind, Selector(BML_BehaviorIndex(uint32_t(i)))};
            g.appended.push_back({port, name, Type(type)});
            return Publish(id, Role::Port, port, out);
        });
    }
    if (node || kind >= BML_BEHAVIOR_LOCAL) {
        if (out)
            *out = 0;
        return BML_ERROR_INVALID_PARAMETER;
    }
    return AddDeclaration(ctx, id, kind, name, type, initial, BML_BEHAVIOR_PRIVATE, out);
}

int DraftPort(Id parent, uint32_t kind, Key key, Id *out, ContextId ctx = 0) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    if (kind > BML_BEHAVIOR_TARGET)
        return BML_ERROR_INVALID_PARAMETER;
    return Runtime::Guard([&]() -> int {
        std::lock_guard lock(mutex);
        Id id = parent;
        auto *g = Draft(parent, ctx);
        Address a{0, kind, kind == BML_BEHAVIOR_TARGET ? Selector{} : Selector(key)};
        if (!g) {
            auto *node = LiveSymbol(parent, ctx);
            if (!node || node->role != Role::Node)
                return BML_ERROR_INVALID_HANDLE;
            id = node->graph;
            a.node = node->address.node;
            g = Draft(id, ctx)->nodes[a.node - 1].graph.get();
        }
        // Graph interfaces are known; native BB positions depend on Settings.
        if (g) {
            if (kind == BML_BEHAVIOR_TARGET)
                return BML_ERROR_NOT_FOUND;
            const auto &ports = g->ports[kind];
            size_t pos{};
            if (int rc = a.key.Find(
                    ports.size(), [&](size_t i) -> const auto & { return ports[i].name; }, pos))
                return rc;
            a.key = Selector(BML_BehaviorIndex(static_cast<uint32_t>(pos)));
        }
        return Publish(id, Role::Port, a, out);
    });
}

int BML_CDECL Count(ContextId ctx, Id id, uint32_t kind, size_t *count) {
    if (ctx)
        return count ? ReadCollection(ctx, id, kind, count, 0, nullptr)
                     : BML_ERROR_INVALID_PARAMETER;
    if (!count || kind > BML_BEHAVIOR_LINKS)
        return BML_ERROR_INVALID_PARAMETER;
    *count = 0;
    std::lock_guard lock(mutex);
    auto *g = Draft(id);
    if (ctx || !g)
        return BML_ERROR_INVALID_HANDLE;
    *count = kind == BML_BEHAVIOR_NODES ? g->nodes.size() : g->links.size();
    return BML_OK;
}

int BML_CDECL At(ContextId ctx, Id id, uint32_t kind, size_t i, Id *out) {
    if (ctx)
        return out ? ReadCollection(ctx, id, kind, nullptr, i, out) : BML_ERROR_INVALID_PARAMETER;
    if (!out || kind > BML_BEHAVIOR_LINKS)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    return Runtime::Guard([&] {
        std::lock_guard lock(mutex);
        auto *g = Draft(id);
        if (ctx || !g)
            return BML_ERROR_INVALID_HANDLE;
        bool node = kind == BML_BEHAVIOR_NODES;
        if (i >= (node ? g->nodes.size() : g->links.size()))
            return BML_ERROR_NOT_FOUND;
        return Publish(id, node ? Role::Node : Role::Link, {node ? i + 1 : i}, out);
    });
}

int BML_CDECL LinkInfo(ContextId ctx, Id id, Id *from, Id *to, int32_t *delay) {
    if (!from || !to || from == to || !delay)
        return BML_ERROR_INVALID_PARAMETER;
    *from = *to = 0;
    if (ctx)
        return ViewLink(ctx, id, from, to, delay);
    return Runtime::Guard([&]() -> int {
        std::lock_guard lock(mutex);
        auto *s = LiveSymbol(id);
        if (ctx || !s || s->role != Role::Link)
            return BML_ERROR_INVALID_HANDLE;
        const auto &e = Draft(s->graph)->links[s->address.node];
        if (int rc = Publish(s->graph, Role::Port, e.from, from))
            return rc;
        int rc = Runtime::Guard([&] { return Publish(s->graph, Role::Port, e.to, to); });
        if (rc) {
            items.erase(*from);
            *from = 0;
            return rc;
        }
        *delay = e.delay;
        return BML_OK;
    });
}

// Only the new edge needs permission to close a cycle. The two sides of
// the graph boundary do not form an implicit path back to one another.
int CheckFlow(const GraphData &g, const Address &from, const Address &to, uint32_t mode,
              size_t except = SIZE_MAX) {
    if (mode > BML_BEHAVIOR_ALLOW_CYCLE ||
        from.kind != (from.node ? BML_BEHAVIOR_OUT : BML_BEHAVIOR_IN) ||
        to.kind != (to.node ? BML_BEHAVIOR_IN : BML_BEHAVIOR_OUT))
        return BML_ERROR_INVALID_PARAMETER;
    if (mode || !from.node || !to.node)
        return BML_OK;
    std::vector<size_t> stack{to.node};
    std::vector<bool> seen(g.nodes.size() + 1);
    while (!stack.empty()) {
        auto n = stack.back();
        stack.pop_back();
        if (n == from.node)
            return BML_ERROR_INVALID_PARAMETER;
        if (seen[n])
            continue;
        seen[n] = true;
        for (size_t i = 0; i < g.links.size(); ++i) {
            const auto &edge = g.links[i];
            if (i != except && edge.from.node == n && edge.to.node)
                stack.push_back(edge.to.node);
        }
    }
    return BML_OK;
}

int BML_CDECL Flow(ContextId ctx, Id id, Id from, Id to, int32_t delay, uint32_t mode, Id *out) {
    if (!out)
        return BML_ERROR_INVALID_PARAMETER;
    *out = 0;
    return Author(ctx, id, [&](GraphData &g) -> int {
        auto *a = GetAddress(id, from), *b = GetAddress(id, to);
        if (!a || !b)
            return BML_ERROR_INVALID_HANDLE;
        if (delay < 0)
            return BML_ERROR_INVALID_PARAMETER;
        if (int rc = CheckFlow(g, *a, *b, mode))
            return rc;
        g.links.push_back({*a, *b, delay});
        return Publish(id, Role::Link, {g.links.size() - 1}, out);
    });
}

int BML_CDECL Reconnect(ContextId ctx, Id id, Id link, Id from, Id to, uint32_t mode) {
    return Author(ctx, id, [&](GraphData &g) -> int {
        auto *e = GetAddress(id, link, Role::Link), *a = GetAddress(id, from),
             *b = GetAddress(id, to);
        if (!e || !a || !b)
            return BML_ERROR_INVALID_HANDLE;
        auto &edge = g.links[e->node];
        if (edge.redirected)
            return BML_ERROR_ALREADY_EXISTS;
        if (int rc = CheckFlow(g, *a, *b, mode, e->node))
            return rc;
        edge = Edge{*a, *b, edge.delay, true};
        return BML_OK;
    });
}

int BML_CDECL Insert(ContextId ctx, Id id, Id link, Id through) {
    return Author(ctx, id, [&](GraphData &g) -> int {
        auto *e = GetAddress(id, link, Role::Link), *n = GetAddress(id, through, Role::Node);
        if (!e || !n)
            return BML_ERROR_INVALID_HANDLE;
        auto &edge = g.links[e->node];
        if (edge.redirected)
            return BML_ERROR_ALREADY_EXISTS;
        Address in{n->node, BML_BEHAVIOR_IN}, out{n->node, BML_BEHAVIOR_OUT};
        if (int rc = CheckFlow(g, edge.from, in, 0, e->node))
            return rc;
        if (int rc = CheckFlow(g, out, edge.to, 0, e->node))
            return rc;
        g.links.push_back({out, edge.to, 0});
        g.links[e->node].to = in;
        g.links[e->node].redirected = true;
        return BML_OK;
    });
}

int BML_CDECL RefreshNode(ContextId ctx, Id id, Id node, Id *updated) {
    if (!updated)
        return BML_ERROR_INVALID_PARAMETER;
    *updated = 0;
    return Author(ctx, id, [&](GraphData &g) {
        auto *a = GetAddress(id, node, Role::Node);
        if (!a || !a->node)
            return BML_ERROR_INVALID_HANDLE;
        auto &child = g.nodes[a->node - 1];
        if (!child.graph && (!ctx || a->node >= g.base->nodes.size()))
            child.assignments.push_back({Kind::Refresh, {}, {}});
        ++g.revisions[a->node - 1];
        return Publish(id, Role::Node, *a, updated);
    });
}

bool InputPort(uint32_t kind) {
    return kind == BML_BEHAVIOR_PIN || kind == BML_BEHAVIOR_TARGET;
}

bool StoragePort(uint32_t kind) {
    return kind == BML_BEHAVIOR_POUT || kind == BML_BEHAVIOR_LOCAL;
}

// Repeat the checks on resolved positions after native Settings have run.
// In particular, a name and an index may denote the same CK parameter.
int Wire(std::vector<Wiring> &wires, Wiring op, bool symbolic = false) {
    auto &a = op.from;
    auto &b = op.to;
    bool input = InputPort(b.kind);
    switch (op.op) {
    case Connection::Disconnect:
        if (!input && !StoragePort(b.kind))
            return BML_ERROR_INVALID_PARAMETER;
        std::erase_if(wires, [&](const auto &e) {
            // A BB name can alias an index. Resolve the actual disconnect after
            // its Settings are applied, retaining the full instruction order.
            bool possible = symbolic && e.to.node == b.node && e.to.kind == b.kind &&
                            e.to.key.name.has_value() != b.key.name.has_value();
            return (input || e.op != Connection::Set) && (e.to == b || possible);
        });
        return BML_OK;
    case Connection::Set:
        if (!input && !StoragePort(b.kind))
            return BML_ERROR_INVALID_PARAMETER;
        break;
    case Connection::Bind:
        if (!StoragePort(a.kind) || !input)
            return BML_ERROR_INVALID_PARAMETER;
        break;
    case Connection::Share:
        if (!InputPort(a.kind) || !input)
            return BML_ERROR_INVALID_PARAMETER;
        break;
    case Connection::Push:
        if (a.kind != BML_BEHAVIOR_POUT || !StoragePort(b.kind))
            return BML_ERROR_INVALID_PARAMETER;
        break;
    }
    for (const auto &e : wires) {
        if (e.op == Connection::Set || !(e.to == b))
            continue;
        if (input || e.from == a)
            return BML_ERROR_ALREADY_EXISTS;
    }
    if (op.op == Connection::Push || op.op == Connection::Share) {
        std::vector<Address> pending{b}, visited;
        while (!pending.empty()) {
            Address current = std::move(pending.back());
            pending.pop_back();
            if (current == a)
                return BML_ERROR_INVALID_PARAMETER;
            if (std::find(visited.begin(), visited.end(), current) != visited.end())
                continue;
            for (const auto &e : wires)
                if (e.op == op.op && e.from == current)
                    pending.push_back(e.to);
            visited.push_back(std::move(current));
        }
    }
    if (input || op.op == Connection::Set)
        std::erase_if(wires, [&](const auto &e) { return e.op == Connection::Set && e.to == b; });
    wires.push_back(std::move(op));
    return BML_OK;
}

int Connect(ContextId ctx, Id id, Id src, Id dst, Connection operation,
            const BML_BehaviorValue *v = nullptr) {
    return Author(ctx, id, [&](GraphData &g) -> int {
        auto *a = GetAddress(id, src), *b = GetAddress(id, dst);
        if (!b || (NeedsSource(operation) && !a))
            return BML_ERROR_INVALID_HANDLE;
        Wiring op{operation, a ? *a : Address{}, *b, {}};
        if (operation == Connection::Set) {
            if (!v)
                return BML_ERROR_INVALID_PARAMETER;
            if (int rc = op.literal.Assign(*v))
                return rc;
        }
        g.instructions.reserve(g.instructions.size() + 1);
        if (int rc = Wire(g.wiring, op, true))
            return rc;
        g.instructions.push_back(std::move(op));
        return BML_OK;
    });
}

int BML_CDECL BindTo(ContextId ctx, Id id, Id src, Id dst) {
    return Connect(ctx, id, src, dst, Connection::Bind);
}

int BML_CDECL ShareTo(ContextId ctx, Id id, Id src, Id dst) {
    return Connect(ctx, id, src, dst, Connection::Share);
}

int BML_CDECL Push(ContextId ctx, Id id, Id src, Id dst) {
    return Connect(ctx, id, src, dst, Connection::Push);
}

int BML_CDECL Disconnect(ContextId ctx, Id id, Id dst) {
    return Connect(ctx, id, 0, dst, Connection::Disconnect);
}

int BML_CDECL Set(ContextId ctx, Id id, Id dst, const BML_BehaviorValue *v) {
    return Connect(ctx, id, 0, dst, Connection::Set, v);
}
