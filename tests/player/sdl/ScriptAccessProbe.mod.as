[bml.mod id="SdlScriptAccessProbe" name="Script access regression" version="1.0.0"]
class ScriptAccessProbe {
    private CKObject@ borrowed;
    private BML::Config@ config;
    private BML::Input@ input;
    private BML::Timers@ timers;
    private BML::Commands@ commands;
    private BML::KeyboardState@ held;
    private BML::TimerHandle@ once;
    private uint timerCalls = 0;


    void OnLoad(const BML::Context &in ctx) {
        @config = ctx.Config(); @input = ctx.Input(); @timers = ctx.Timers(); @commands = ctx.Commands();
        if (!CheckAuthoring(ctx)) { ctx.Log().Error("Script authoring contract failed"); return; }
        ctx.Events().OnPostStartMenu(BML::EventCallback(this.HandlePostStartMenu));
        ctx.Events().OnPreCommand(BML::CommandEventCallback(this.HandlePreCommand));
        ctx.Events().OnPostCommand(BML::CommandEventCallback(this.HandlePostCommand));
        if (timers.AfterTicks(0, BML::TimerCallback(this.OnTimer), once, "zero") != BML::ERROR_OK || timerCalls != 0) {
            ctx.Log().Error("Zero delay timer was rejected or ran synchronously"); return;
        }
        Mark(ctx, "bml_probe_script_access", BML::CommandHandler(this.OnCommand));
    }

    uint notices = 0;
    private void HandlePostStartMenu(const BML::Context &in ctx) { Mark(ctx, "bml_probe_individual_event", BML::CommandHandler(this.OnMarker)); }
    private void HandlePreCommand(const BML::Context &in ctx, const BML::CommandEvent &in event) {
        if (event.Name != "bml_probe_command") return;
        string argument;
        if (!event.IsPre || event.InvokedAs != "bpcheck" || event.ArgumentCount != 2 ||
            event.ReadArgument(1, argument) != BML::ERROR_OK || argument != "two words") throw("pre command event changed");
        ++notices;
    }
    private void HandlePostCommand(const BML::Context &in ctx, const BML::CommandEvent &in event) {
        if (event.Name != "bml_probe_command") return;
        if (!event.IsPost) throw("post command event changed");
        if (++notices == 4) Mark(ctx, "bml_probe_individual_command", BML::CommandHandler(this.OnMarker));
    }

    void OnTimer(const BML::Context &in ctx, const BML::TimerEvent &in event) {
        BML::TimerInfo info;
        if (event.Read(info) == BML::ERROR_OK && info.Name == "zero" && info.Handle != 0) ++timerCalls;
    }

    bool CheckAuthoring(const BML::Context &in ctx) {
        BML::ConfigValue empty;
        string text; bool boolean = false; int integer = 0; float number = 0; CKKEYBOARD key = CKKEY_A;
        if (empty.Type != BML::CONFIG_PROPERTY_NONE || empty.ReadString(text) != BML::ERROR_TYPE_MISMATCH) return false;
        BML::ConfigValue stringValue("你好"); BML::ConfigValue boolValue(true);
        BML::ConfigValue intValue(42); BML::ConfigValue floatValue(1.25f); BML::ConfigValue keyValue(CKKEY_A);
        if (stringValue.ReadString(text) != BML::ERROR_OK || text != "你好" ||
            boolValue.ReadBoolean(boolean) != BML::ERROR_OK || !boolean ||
            intValue.ReadInteger(integer) != BML::ERROR_OK || integer != 42 ||
            floatValue.ReadFloat(number) != BML::ERROR_OK || number != 1.25f ||
            keyValue.ReadKey(key) != BML::ERROR_OK || key != CKKEY_A ||
            intValue.ReadKey(key) != BML::ERROR_TYPE_MISMATCH) return false;
        BML::ConfigPropertyDefinition definition;
        definition.Category = "Regression"; definition.Key = "Enabled";
        definition.DefaultValue = BML::ConfigValue(true); definition.Comment = "owned";
        definition.Choices.insertLast("a");
        BML::ConfigProperty@ property;
        if (config.DeclareProperty(definition, property) != BML::ERROR_OK) return false;
        BML::ConfigPropertyInfo info;
        if (property.Read(info) != BML::ERROR_OK || info.Definition.Category != "Regression" ||
            info.CurrentValue.ReadBoolean(boolean) != BML::ERROR_OK || !boolean ||
            info.Definition.Choices.length() != 1) return false;
        definition.Choices[0] = "changed";
        if (info.Definition.Choices[0] != "a" || property.Set(BML::ConfigValue(false)) != BML::ERROR_OK ||
            property.GetBoolean(true)) return false;
        @definition.Choices = null;
        BML::ModList@ mods; BML::CommandList@ list;
        if (ctx.Mods().List(mods) != BML::ERROR_OK || mods is null || mods.Length < 3 ||
            commands.List(list) != BML::ERROR_OK || list is null || list.IsEmpty)
            return false;
        BML::ModInfo modInfo;
        BML::CommandInfo cmdInfo;
        return mods.Get(0, modInfo) == BML::ERROR_OK && list.Get(0, cmdInfo) == BML::ERROR_OK;
    }

    int OnCommand(const BML::CommandCall &in event) {
        BML::Context ctx;
        if (!event.BorrowContext(ctx)) return 1;
        if (!config.IsValid() || !input.IsValid() || !timers.IsValid() || !commands.IsValid() || timerCalls != 1 ||
            once.Cancel() != BML::ERROR_INVALID_HANDLE || once.Cancel() != BML::ERROR_INVALID_HANDLE) { ctx.Log().Error("Cached service or completed ticket invalid"); return 1; }
        string argument;
        event.ReadArgument(0, argument);
        if (argument == "deleted") {
            if (borrowed !is null && !ctx.Engine().IsValid(borrowed)) {
                @borrowed = null;
                Mark(ctx, "bml_probe_script_access_deleted", BML::CommandHandler(this.OnMarker));
            }
            return 0;
        }
        if (!CheckObjects(ctx)) {
            ctx.Log().Error("Script CK values or borrowing changed");
            return 0;
        }
        if (!CheckInput(ctx)) {
            ctx.Log().Error("Script input values, bounds or block ownership changed");
            return 0;
        }
        BML::Time::Clock clock;
        if (ctx.Time().ReadClock(clock) != BML::ERROR_OK || clock.MainTickCount == 0 ||
            clock.TimeMs < 0 || clock.AbsoluteMs < 0 || clock.DeltaMs < 0) {
            ctx.Log().Error("Script time values changed");
            return 0;
        }
        Mark(ctx, "bml_probe_script_access_live", BML::CommandHandler(this.OnMarker));
        return 0;
    }

    bool CheckObjects(const BML::Context &in ctx) {
        BML::Engine::View@ engine = ctx.Engine();
        if (engine is null || engine.IsValid(null) || engine.GetId(null) != 0 ||
            engine.GetName(null) != "" || engine.GetClassId(null) != 0 ||
            engine.IsVisible(null) || engine.IsDynamic(null) ||
            engine.GetPriority(null) != 0 || engine.GetScriptCount(null) != 0 ||
            engine.GetAttributeCount(null) != 0 || engine.GetChildCount(null) != 0 ||
            engine.BorrowParent(null) !is null)
            return false;
        VxVector zero = engine.GetPosition(null);
        VxVector scale = engine.GetScale(null);
        if (zero.x != 0 || zero.y != 0 || zero.z != 0 ||
            scale.x != 0 || scale.y != 0 || scale.z != 0)
            return false;
        BML::ObjectRef reference;
        CKObject@ object;
        if (ctx.Scene().FindObject("BML_ScriptAccess_借用", reference) != BML::ERROR_OK ||
            engine.BorrowObject(reference, CKCID_3DENTITY, object) != BML::ERROR_OK) return false;
        CK3dEntity@ entity = cast<CK3dEntity>(object);
        @borrowed = entity;
        if (entity is null || !engine.IsValid(entity) || engine.GetId(entity) <= 0 ||
            engine.GetName(entity) != "BML_ScriptAccess_借用" ||
            engine.GetClassId(entity) <= 0 || engine.GetPriority(entity) != 17 ||
            !engine.IsVisible(entity) || !engine.IsDynamic(entity) ||
            engine.GetScriptCount(entity) != 0 || engine.GetChildCount(entity) != 0 ||
            engine.BorrowParent(entity) !is null)
            return false;
        VxVector position = engine.GetPosition(entity);
        scale = engine.GetScale(entity);
        return position.x == 1 && position.y == 2 && position.z == 3 &&
               scale.x == 2 && scale.y == 3 && scale.z == 4;
    }

    bool CheckInput(const BML::Context &in ctx) {
        BML::Input@ input = ctx.Input();
        if (input is null || !input.IsValid()) return false;
        string name; BML::Key key = BML::Key::None;
        if (input.KeyName(BML::Key::A, name) != BML::ERROR_OK ||
            input.KeyFromName(name, key) != BML::ERROR_OK || key != BML::Key::A) return false;
        BML::JoystickState joystick;
        if (input.ReadJoystick(4, joystick) != BML::ERROR_INVALID_PARAMETER) return false;
        uint keyboard = 0, mouse = 0, count = 0;
        input.BlockCount(BML::INPUT_DEVICE_KEYBOARD, keyboard);
        input.BlockCount(BML::INPUT_DEVICE_MOUSE, mouse);
        BML::InputBlockHandle@ first; BML::InputBlockHandle@ second;
        if (input.AcquireBlock(uint(BML::INPUT_BLOCK_KEYBOARD) | uint(BML::INPUT_BLOCK_MOUSE), first) != BML::ERROR_OK ||
            input.AcquireBlock(uint(BML::INPUT_BLOCK_KEYBOARD), second) != BML::ERROR_OK) return false;
        BML::KeyboardState@ snapshot;
        if (input.ReadKeyboard(snapshot) != BML::ERROR_OK || snapshot.KeyCount != 256 || snapshot.EventCount != 0) return false;
        BML::KeyState state;
        if (snapshot.ReadKey(256, state) != BML::ERROR_INVALID_PARAMETER || !snapshot.IsKeyUp(256) || snapshot.IsKeyDown(256)) return false;
        input.BlockCount(BML::INPUT_DEVICE_KEYBOARD, count);
        bool ok = count == keyboard + 2;
        if (first.Release() != BML::ERROR_OK || first.Release() != BML::ERROR_INVALID_HANDLE) return false;
        input.BlockCount(BML::INPUT_DEVICE_MOUSE, count); ok = ok && count == mouse;
        if (second.Release() != BML::ERROR_OK) return false;
        input.BlockCount(BML::INPUT_DEVICE_KEYBOARD, count);
        @held = snapshot;
        BML::KeyboardState@ current;
        input.ReadKeyboard(current, uint(BML::INPUT_RAW));
        return ok && count == keyboard && held.EventCount == 0;
    }

    void Mark(const BML::Context &in ctx, const string &in name, BML::CommandHandler@ callback) {
        BML::CommandDefinition definition;
        definition.Name = name;
        BML::CommandHandle@ registration;
        ctx.Commands().Register(definition, callback, registration);
    }

    int OnMarker(const BML::CommandCall &in event) { return 0; }
}
