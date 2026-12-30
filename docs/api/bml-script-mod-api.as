// Reflected from BML+ runtime registrations. Editor reference only. Do not include in Mods.

namespace BML {
enum GameEvent {
    GAME_EVENT_PRE_START_MENU = 0,
    GAME_EVENT_POST_START_MENU = 1,
    GAME_EVENT_EXIT_GAME = 2,
    GAME_EVENT_PRE_LOAD_LEVEL = 3,
    GAME_EVENT_POST_LOAD_LEVEL = 4,
    GAME_EVENT_START_LEVEL = 5,
    GAME_EVENT_PRE_RESET_LEVEL = 6,
    GAME_EVENT_POST_RESET_LEVEL = 7,
    GAME_EVENT_PAUSE_LEVEL = 8,
    GAME_EVENT_UNPAUSE_LEVEL = 9,
    GAME_EVENT_PRE_EXIT_LEVEL = 10,
    GAME_EVENT_POST_EXIT_LEVEL = 11,
    GAME_EVENT_PRE_NEXT_LEVEL = 12,
    GAME_EVENT_POST_NEXT_LEVEL = 13,
    GAME_EVENT_DEAD = 14,
    GAME_EVENT_PRE_END_LEVEL = 15,
    GAME_EVENT_POST_END_LEVEL = 16,
    GAME_EVENT_COUNTER_ACTIVE = 17,
    GAME_EVENT_COUNTER_INACTIVE = 18,
    GAME_EVENT_BALL_NAV_ACTIVE = 19,
    GAME_EVENT_BALL_NAV_INACTIVE = 20,
    GAME_EVENT_CAM_NAV_ACTIVE = 21,
    GAME_EVENT_CAM_NAV_INACTIVE = 22,
    GAME_EVENT_BALL_OFF = 23,
    GAME_EVENT_PRE_CHECKPOINT_REACHED = 24,
    GAME_EVENT_POST_CHECKPOINT_REACHED = 25,
    GAME_EVENT_LEVEL_FINISH = 26,
    GAME_EVENT_GAME_OVER = 27,
    GAME_EVENT_EXTRA_POINT = 28,
    GAME_EVENT_PRE_SUB_LIFE = 29,
    GAME_EVENT_POST_SUB_LIFE = 30,
    GAME_EVENT_PRE_LIFE_UP = 31,
    GAME_EVENT_POST_LIFE_UP = 32,
}
enum DirectoryType {
    DIR_WORKING = 0,
    DIR_TEMP = 1,
    DIR_GAME = 2,
    DIR_LOADER = 3,
    DIR_CONFIG = 4,
}
enum ModKind {
    MOD_KIND_UNKNOWN = 0,
    MOD_KIND_NATIVE = 1,
    MOD_KIND_SCRIPT = 2,
}
enum ModState {
    MOD_STATE_NOT_FOUND = 0,
    MOD_STATE_REGISTERED = 1,
    MOD_STATE_LOADED = 2,
    MOD_STATE_FAILED = 3,
}
enum ReloadPhase {
    RELOAD_NONE = 0,
    RELOAD_UNLOAD = 1,
    RELOAD_LOAD = 2,
    RELOAD_ROLLBACK = 3,
    RELOAD_RECOVERY = 4,
    RELOAD_CLEANUP = 5,
    RELOAD_SAVE_STATE = 6,
    RELOAD_MIGRATE_STATE = 7,
    RELOAD_RESTORE_STATE = 8,
}
enum MenuPageEnterReason {
    MENU_PAGE_ENTER_PUSH = 0,
    MENU_PAGE_ENTER_REPLACE = 1,
    MENU_PAGE_ENTER_BACK = 2,
}
enum MenuPageLeaveReason {
    MENU_PAGE_LEAVE_BACK = 0,
    MENU_PAGE_LEAVE_CLOSE = 1,
    MENU_PAGE_LEAVE_PUSH = 2,
    MENU_PAGE_LEAVE_REPLACE = 3,
}
enum HudFlag {
    HUD_TITLE = 1,
    HUD_FPS = 2,
    HUD_SR = 4,
}
enum InputDevice {
    INPUT_DEVICE_KEYBOARD = 0,
    INPUT_DEVICE_MOUSE = 1,
    INPUT_DEVICE_JOYSTICK = 2,
    INPUT_DEVICE_COUNT = 3,
}
enum InputBlockMask {
    INPUT_BLOCK_KEYBOARD = 1,
    INPUT_BLOCK_MOUSE = 2,
    INPUT_BLOCK_JOYSTICK = 4,
    INPUT_BLOCK_ALL = 7,
}
enum InputKeyEvent {
    INPUT_KEY_NONE = 0,
    INPUT_KEY_PRESSED = 1,
    INPUT_KEY_RELEASED = 2,
}
enum InputButtonState {
    INPUT_BUTTON_IDLE = 0,
    INPUT_BUTTON_PRESSED = 1,
    INPUT_BUTTON_RELEASED = 2,
}
enum CursorPointer {
    CURSOR_NORMALSELECT = 1,
    CURSOR_BUSY = 2,
    CURSOR_MOVE = 3,
    CURSOR_LINKSELECT = 4,
}
enum CommandEventPhase {
    COMMAND_EVENT_PRE = 0,
    COMMAND_EVENT_POST = 1,
    COMMAND_EVENT_EXECUTE = 2,
    COMMAND_EVENT_COMPLETE = 3,
}
enum ConfigPropertyType {
    CONFIG_PROPERTY_STRING = 0,
    CONFIG_PROPERTY_BOOLEAN = 1,
    CONFIG_PROPERTY_INTEGER = 2,
    CONFIG_PROPERTY_KEY = 3,
    CONFIG_PROPERTY_FLOAT = 4,
    CONFIG_PROPERTY_NONE = 5,
}
enum ConfigPropertyEditor {
    CONFIG_EDITOR_DEFAULT = 0,
    CONFIG_EDITOR_COLOR = 1,
    CONFIG_EDITOR_CHOICE = 2,
}
enum TimerState {
    TIMER_IDLE = 0,
    TIMER_RUNNING = 1,
    TIMER_PAUSED = 2,
    TIMER_COMPLETED = 3,
    TIMER_CANCELLED = 4,
}
enum TimerType {
    TIMER_ONCE = 0,
    TIMER_LOOP = 1,
    TIMER_REPEAT = 2,
    TIMER_INTERVAL = 3,
    TIMER_DEBOUNCE = 4,
    TIMER_THROTTLE = 5,
}
enum TimerTimeBase {
    TIMER_TIMEBASE_TICK = 0,
    TIMER_TIMEBASE_TIME = 1,
    TIMER_TIMEBASE_REALTIME = 2,
}
enum DataShareValueType {
    DATASHARE_STRING = 0,
    DATASHARE_BOOL = 1,
    DATASHARE_INT = 2,
    DATASHARE_FLOAT = 3,
}
enum StateValueType {
    STATE_VALUE_EMPTY = 0,
    STATE_VALUE_BOOL = 1,
    STATE_VALUE_INT = 2,
    STATE_VALUE_FLOAT = 3,
    STATE_VALUE_STRING = 4,
}
enum FontType {
    FONT_NONE = 0,
    FONT_GAME_NORMAL = 1,
    FONT_GAME_LARGE = 2,
    FONT_GAME_SMALL = 3,
    FONT_GAME_SMALL_GRAY = 4,
    FONT_GAME_HUGE = 5,
    FONT_CREDITS_SMALL = 6,
    FONT_CREDITS_BIG = 7,
}
enum OwnerPolicy {
    Optional = 0,
    Target = 1,
    Required = 2,
}
enum Access {
    Private = 0,
    ReadOnly = 1,
    ReadWrite = 2,
}
enum View {
    Logical = 0,
    Physical = 1,
}
enum Activation {
    Default = 0,
    InputOnly = 1,
    WithParent = 2,
}
enum FlowMode {
    Normal = 0,
    AllowCycle = 1,
}
enum TaskState {
    Running = 0,
    Succeeded = 1,
    Failed = 2,
    Cancelled = 3,
}
enum FloatResult {
    Float = 0,
}
funcdef void TimerCallback(const ModContext&in, const TimerEvent&in);
funcdef bool TimerLoopCallback(const ModContext&in, const TimerEvent&in);
funcdef void CommandCallback(const ModContext&in, const CommandEvent&in);
funcdef void CommandCompletionCallback(const ModContext&in, const CommandEvent&in, CommandCompletion&inout);
funcdef void MenuPageDraw(MenuPageFrame&inout);
funcdef void MenuPageEnter(MenuPageEnterReason);
funcdef void MenuPageLeave(MenuPageLeaveReason);
funcdef void DataShareCallback(const ModContext&in, const DataShareEvent&in);
funcdef int HookBlockCallback(const ModContext&in, const HookBlockEvent&in);
funcdef int FloatExtractor(const Outputs&in, float&out);
funcdef void HookCallback(const ModContext&in, HookContext@);
funcdef void Observer(const Outputs&in);
funcdef void TaskObserver(const Task@, const Outputs&in);
funcdef void TaskSubscriptionObserver(const Task@, const Outputs&in, EventHandle@);
funcdef void InstanceObserver(InstanceRef, const Outputs&in);
funcdef void InstanceSubscriptionObserver(InstanceRef, const Outputs&in, EventHandle@);
class ObjectRef {
    ObjectRef();
    ObjectRef(const BML::ObjectRef&in);
    BML::ObjectRef& opAssign(const BML::ObjectRef&in);
    uint get_Domain() const;
    uint get_Slot() const;
    uint get_Generation() const;
    bool get_IsNull() const;
    bool IsValid() const;
}
class Node {
    Node();
    Node(const BML::Node&in);
    BML::Node& opAssign(const BML::Node&in);
    bool IsValid() const;
    int Error() const;
    BML::Port In(uint) const;
    BML::Port Out(uint) const;
    BML::Port Pin(uint) const;
    BML::Port Pout(uint) const;
    BML::Port Local(uint) const;
    BML::Port In(const string&in) const;
    BML::Port Out(const string&in) const;
    BML::Port Pin(const string&in) const;
    BML::Port Pout(const string&in) const;
    BML::Port Local(const string&in) const;
    BML::Port Target() const;
}
class Link {
    Link();
    Link(const BML::Link&in);
    BML::Link& opAssign(const BML::Link&in);
    bool IsValid() const;
    int Error() const;
    BML::Port From() const;
    BML::Port To() const;
    int Delay() const;
}
class NodeView {
    NodeView();
    NodeView(const BML::NodeView&in);
    BML::NodeView& opAssign(const BML::NodeView&in);
    bool IsValid() const;
    int Error() const;
    BML::PortView In(uint) const;
    BML::PortView Out(uint) const;
    BML::PortView Pin(uint) const;
    BML::PortView Pout(uint) const;
    BML::PortView Local(uint) const;
    BML::PortView In(const string&in) const;
    BML::PortView Out(const string&in) const;
    BML::PortView Pin(const string&in) const;
    BML::PortView Pout(const string&in) const;
    BML::PortView Local(const string&in) const;
    BML::PortView Target() const;
    string Name() const;
    int Inspect(BML::GraphSnapshot&out) const;
    int Ref(BML::NodeRef&out) const;
}
class LinkView {
    LinkView();
    LinkView(const BML::LinkView&in);
    BML::LinkView& opAssign(const BML::LinkView&in);
    bool IsValid() const;
    int Error() const;
    BML::PortView From() const;
    BML::PortView To() const;
    int Delay() const;
}
class Edit {
    BML::Port In(uint) const;
    BML::Port Out(uint) const;
    BML::Port Pin(uint) const;
    BML::Port Pout(uint) const;
    BML::Port Local(uint) const;
    BML::Port In(const string&in) const;
    BML::Port Out(const string&in) const;
    BML::Port Pin(const string&in) const;
    BML::Port Pout(const string&in) const;
    BML::Port Local(const string&in) const;
    BML::Port Target() const;
    BML::Node Add(const BML::Behavior&in);
    BML::Port AddInput(const string&in);
    BML::Port AddOutput(const string&in);
    BML::Port AddPout(const string&in, const BML::Guid&in);
    BML::Port AddLocal(const string&in, int, BML::Access access = BML::Private);
    BML::Port AddPin(const string&in, int);
    BML::Port AddLocal(const string&in, bool, BML::Access access = BML::Private);
    BML::Port AddPin(const string&in, bool);
    BML::Port AddLocal(const string&in, float, BML::Access access = BML::Private);
    BML::Port AddPin(const string&in, float);
    BML::Port AddLocal(const string&in, const string&in, BML::Access access = BML::Private);
    BML::Port AddPin(const string&in, const string&in);
    BML::Port AddLocal(const string&in, const BML::Vec2&in, BML::Access access = BML::Private);
    BML::Port AddPin(const string&in, const BML::Vec2&in);
    BML::Port AddLocal(const string&in, const BML::VxRect&in, BML::Access access = BML::Private);
    BML::Port AddPin(const string&in, const BML::VxRect&in);
    BML::Port AddLocal(const string&in, const BML::Vec3&in, BML::Access access = BML::Private);
    BML::Port AddPin(const string&in, const BML::Vec3&in);
    BML::Port AddLocal(const string&in, const BML::ObjectRef&in, BML::Access access = BML::Private);
    BML::Port AddPin(const string&in, const BML::ObjectRef&in);
    BML::Port AddLocal(const string&in, const BML::Value&in, BML::Access access = BML::Private);
    BML::Port AddPin(const string&in, const BML::Value&in);
    BML::Link Flow(const BML::Port&in, const BML::Port&in, int frames = 0, BML::FlowMode mode = BML::Normal);
    void BindTo(const BML::Port&in, const BML::Port&in);
    void ShareTo(const BML::Port&in, const BML::Port&in);
    void Push(const BML::Port&in, const BML::Port&in);
    void Reconnect(const BML::Link&in, const BML::Port&in, const BML::Port&in, BML::FlowMode mode = BML::Normal);
    void Reconnect(const BML::LinkView&in, const BML::Port&in, const BML::Port&in, BML::FlowMode mode = BML::Normal);
    void Set(const BML::Port&in, int);
    void Set(const BML::Port&in, bool);
    void Set(const BML::Port&in, float);
    void Set(const BML::Port&in, const string&in);
    void Set(const BML::Port&in, const BML::Vec2&in);
    void Set(const BML::Port&in, const BML::VxRect&in);
    void Set(const BML::Port&in, const BML::Vec3&in);
    void Set(const BML::Port&in, const BML::ObjectRef&in);
    void Set(const BML::Port&in, const BML::Value&in);
    void Disconnect(const BML::Port&in);
    BML::Node Refresh(const BML::Node&in);
    void Insert(const BML::Link&in, const BML::Node&in);
    void Insert(const BML::LinkView&in, const BML::Node&in);
    BML::Port AppendIn(const BML::Node&in, const string&in);
    BML::Port AppendOut(const BML::Node&in, const string&in);
    BML::Port AppendPin(const BML::Node&in, const string&in, const BML::Guid&in);
    BML::Port AppendPout(const BML::Node&in, const string&in, const BML::Guid&in);
    BML::Link Flow(const BML::Port&in, const BML::PortView&in, int frames = 0, BML::FlowMode mode = BML::Normal);
    void BindTo(const BML::Port&in, const BML::PortView&in);
    void ShareTo(const BML::Port&in, const BML::PortView&in);
    void Push(const BML::Port&in, const BML::PortView&in);
    void Reconnect(const BML::Link&in, const BML::Port&in, const BML::PortView&in, BML::FlowMode mode = BML::Normal);
    void Reconnect(const BML::LinkView&in, const BML::Port&in, const BML::PortView&in, BML::FlowMode mode = BML::Normal);
    BML::Link Flow(const BML::PortView&in, const BML::Port&in, int frames = 0, BML::FlowMode mode = BML::Normal);
    void BindTo(const BML::PortView&in, const BML::Port&in);
    void ShareTo(const BML::PortView&in, const BML::Port&in);
    void Push(const BML::PortView&in, const BML::Port&in);
    void Reconnect(const BML::Link&in, const BML::PortView&in, const BML::Port&in, BML::FlowMode mode = BML::Normal);
    void Reconnect(const BML::LinkView&in, const BML::PortView&in, const BML::Port&in, BML::FlowMode mode = BML::Normal);
    BML::Link Flow(const BML::PortView&in, const BML::PortView&in, int frames = 0, BML::FlowMode mode = BML::Normal);
    void BindTo(const BML::PortView&in, const BML::PortView&in);
    void ShareTo(const BML::PortView&in, const BML::PortView&in);
    void Push(const BML::PortView&in, const BML::PortView&in);
    void Reconnect(const BML::Link&in, const BML::PortView&in, const BML::PortView&in, BML::FlowMode mode = BML::Normal);
    void Reconnect(const BML::LinkView&in, const BML::PortView&in, const BML::PortView&in, BML::FlowMode mode = BML::Normal);
    void Set(const BML::PortView&in, int);
    void Set(const BML::PortView&in, bool);
    void Set(const BML::PortView&in, float);
    void Set(const BML::PortView&in, const string&in);
    void Set(const BML::PortView&in, const BML::Vec2&in);
    void Set(const BML::PortView&in, const BML::VxRect&in);
    void Set(const BML::PortView&in, const BML::Vec3&in);
    void Set(const BML::PortView&in, const BML::ObjectRef&in);
    void Set(const BML::PortView&in, const BML::Value&in);
    void Disconnect(const BML::PortView&in);
    BML::Node Refresh(const BML::NodeView&in);
    void Insert(const BML::Link&in, const BML::NodeView&in);
    void Insert(const BML::LinkView&in, const BML::NodeView&in);
    BML::Port AppendIn(const BML::NodeView&in, const string&in);
    BML::Port AppendOut(const BML::NodeView&in, const string&in);
    BML::Port AppendPin(const BML::NodeView&in, const string&in, const BML::Guid&in);
    BML::Port AppendPout(const BML::NodeView&in, const string&in, const BML::Guid&in);
    void Hook(const BML::Link&in, BML::HookCallback@);
    void HookBefore(const BML::Node&in, BML::HookCallback@);
    void HookAfter(const BML::Node&in, BML::HookCallback@);
    void Tap(const BML::Port&in, BML::HookCallback@);
    void Hook(const BML::LinkView&in, BML::HookCallback@);
    void HookBefore(const BML::NodeView&in, BML::HookCallback@);
    void HookAfter(const BML::NodeView&in, BML::HookCallback@);
    void Tap(const BML::PortView&in, BML::HookCallback@);
    BML::Node CreateHook(const string&in, uint, uint, BML::HookCallback@);
    BML::Node CreateText2D(const BML::ObjectRef&in, const string&in);
    BML::Node CreateText2D(const BML::ObjectRef&in, const BML::Text2DOptions&in);
}
class ModContext {
    ModContext();
    BML::ModContext& opAssign(const BML::ModContext&in);
    bool get_HasContext() const;
    string get_ModId() const;
    string GetModId() const;
    string get_ModName() const;
    string GetModName() const;
    void LogInfo(const string&in message) const;
    void LogWarn(const string&in message) const;
    void LogError(const string&in message) const;
    bool get_IsReloading() const;
    BML::ReloadPhase get_ReloadPhase() const;
    BML::ReloadPhase GetReloadPhase() const;
    uint get_ReloadAttemptId() const;
    uint GetReloadAttemptId() const;
    uint get_ModGeneration() const;
    uint GetModGeneration() const;
    uint get_RuntimeGeneration() const;
    uint GetRuntimeGeneration() const;
    CKContext@ BorrowCKContext() const;
    CKRenderContext@ BorrowRenderContext() const;
    CKAttributeManager@ BorrowAttributeManager() const;
    CKBehaviorManager@ BorrowBehaviorManager() const;
    CKCollisionManager@ BorrowCollisionManager() const;
    BML::InputHook@ BorrowInputManager() const;
    CKMessageManager@ BorrowMessageManager() const;
    CKPathManager@ BorrowPathManager() const;
    CKParameterManager@ BorrowParameterManager() const;
    CKRenderManager@ BorrowRenderManager() const;
    CKSoundManager@ BorrowSoundManager() const;
    CKTimeManager@ BorrowTimeManager() const;
    bool get_IsInGame() const;
    bool GetIsInGame() const;
    bool get_IsInLevel() const;
    bool GetIsInLevel() const;
    bool get_IsPaused() const;
    bool GetIsPaused() const;
    bool get_IsPlaying() const;
    bool GetIsPlaying() const;
    bool get_IsCheatEnabled() const;
    bool GetIsCheatEnabled() const;
    void EnableCheat(bool enable) const;
    void ExitGame() const;
    float GetSRScore() const;
    int GetHSScore() const;
    string GetDirectoryUtf8(int type) const;
    float GetTimeMs() const;
    float GetAbsoluteTimeMs() const;
    float GetDeltaTimeMs() const;
    uint GetFrameCount() const;
    CKDataArray@ BorrowDataArrayByName(const string&in name) const;
    CKGroup@ BorrowGroupByName(const string&in name) const;
    CKMaterial@ BorrowMaterialByName(const string&in name) const;
    CKMesh@ BorrowMeshByName(const string&in name) const;
    CK2dEntity@ Borrow2dEntityByName(const string&in name) const;
    CK3dEntity@ Borrow3dEntityByName(const string&in name) const;
    CK3dObject@ Borrow3dObjectByName(const string&in name) const;
    CKCamera@ BorrowCameraByName(const string&in name) const;
    CKTargetCamera@ BorrowTargetCameraByName(const string&in name) const;
    CKLight@ BorrowLightByName(const string&in name) const;
    CKTargetLight@ BorrowTargetLightByName(const string&in name) const;
    CKSound@ BorrowSoundByName(const string&in name) const;
    CKTexture@ BorrowTextureByName(const string&in name) const;
    CKBehavior@ BorrowScriptByName(const string&in name) const;
    BML::TimerRef@ AddTimer(BML::Timer@ timer) const;
    BML::TimerRef@ SetTimeoutTicks(uint delayTicks, BML::TimerCallback@ callback, const string&in name = "") const;
    BML::TimerRef@ SetTimeout(float delayMs, BML::TimerCallback@ callback, const string&in name = "") const;
    BML::TimerRef@ SetIntervalTicks(uint delayTicks, BML::TimerLoopCallback@ callback, const string&in name = "") const;
    BML::TimerRef@ SetInterval(float delayMs, BML::TimerLoopCallback@ callback, const string&in name = "") const;
    BML::CommandRef@ RegisterCommand(BML::Command@ command) const;
    BML::CommandRef@ RegisterCommand(const BML::CommandDefinition&in definition, BML::CommandCallback@ execute, BML::CommandCompletionCallback@ complete = null) const;
    bool UnregisterCommand(const string&in name) const;
    BML::MenuPageRef@ RegisterMenuPage(const BML::MenuPageDefinition&in definition, BML::MenuPageDraw@ draw, BML::MenuPageEnter@ enter = null, BML::MenuPageLeave@ leave = null) const;
    bool UnregisterMenuPage(const string&in id) const;
    BML::DataShareRequestRef@ RequestDataShare(BML::DataShareRequest@ request) const;
    BML::DataShareRequestRef@ RequestDataShare(const string&in key, int type, BML::DataShareCallback@ callback, const string&in name = "") const;
    int _IsImcRpcAvailable(const string&in route, bool&out available) const;
    BML::ImcRequestRef@ _CallImc(const string&in route, const string&in requestPayload, const string&in responsePayload, const BML::Detail::ImcRecord&in request, BML::Detail::ImcCompletion@ callback, uint timeoutMs = 5000) const;
    BML::ImcSubscriptionRef@ _SubscribeImc(const string&in topic, const string&in payload, BML::Detail::ImcTopicCallback@ callback, uint capacity = 256) const;
    int _PublishImc(const string&in topic, const string&in payload, const BML::Detail::ImcRecord&in message, uint64&out delivered) const;
    int _GetImcSubscriberCount(const string&in topic, uint64&out count) const;
    BML::Detail::ImcProviderRef@ _OpenImcProvider() const;
    BML::HookBlockRef@ CreateHookBlock(CKBehavior@ ownerScript, BML::HookBlockCallback@ callback, const string&in name = "", int inputCount = 1, int outputCount = 1) const;
    BML::HookBlockRef@ InsertHookBlockAfter(CKBehavior@ ownerScript, CKBehavior@ source, BML::HookBlockCallback@ callback, const string&in name = "", int sourceOutput = 0, int targetInput = -1) const;
    BML::HookBlockRef@ InsertHookBlockBefore(CKBehavior@ ownerScript, CKBehavior@ target, BML::HookBlockCallback@ callback, const string&in name = "", int sourceOutput = -1, int targetInput = 0) const;
    BML::HookBlockRef@ InsertHookBlockBetween(CKBehavior@ ownerScript, CKBehavior@ source, CKBehavior@ target, BML::HookBlockCallback@ callback, const string&in name = "", int sourceOutput = 0, int targetInput = 0) const;
    bool RegisterBallType(const BML::BallTypeDefinition&in definition) const;
    bool RegisterFloorType(const BML::FloorTypeDefinition&in definition) const;
    bool RegisterModule(const BML::ModuleBallDefinition&in definition) const;
    bool RegisterModule(const BML::ModuleConvexDefinition&in definition) const;
    bool RegisterModule(const BML::TrafoDefinition&in definition) const;
    bool RegisterModule(const BML::ModuleDefinition&in definition) const;
    string GetModRootUtf8() const;
    string ResolveModPathUtf8(const string&in relativePath) const;
    bool ModFileExistsUtf8(const string&in relativePath) const;
    bool ModDirectoryExistsUtf8(const string&in relativePath) const;
    string ReadModTextFileUtf8(const string&in relativePath, const string&in defaultValue = "") const;
    int GetCommandCount() const;
    string GetCommandName(int index) const;
    string GetCommandAlias(int index) const;
    string GetCommandDescription(int index) const;
    bool HasCommand(const string&in name) const;
    bool IsCommandCheat(const string&in name) const;
    BML::ModRef@ FindMod(const string&in id) const;
    int GetModCount() const;
    string GetModId(int index) const;
    BML::ModRef@ GetMod(int index) const;
    BML::Logger@ BorrowLogger() const;
    BML::Config@ BorrowConfig() const;
    void ExecuteCommand(const string&in command) const;
    void SkipRenderForNextTick() const;
    BML::BehaviorService Behavior() const;
    BML::ObjectRef Reference(CKObject@ obj) const;
    int Reference(uint id, BML::ObjectRef&out) const;
    int Resolve(const BML::ObjectRef&in, uint&out) const;
}
class VxRect {
    VxRect();
    VxRect(const BML::VxRect&in);
    float Left;
    float Top;
    float Right;
    float Bottom;
    BML::VxRect& opAssign(const BML::VxRect&in);
}
class Vec2 {
    Vec2();
    Vec2(const BML::Vec2&in);
    float x;
    float y;
    BML::Vec2& opAssign(const BML::Vec2&in);
}
class Vec3 {
    Vec3();
    Vec3(const BML::Vec3&in);
    float x;
    float y;
    float z;
    BML::Vec3& opAssign(const BML::Vec3&in);
}
class Mat4 {
    Mat4();
    Mat4(const BML::Mat4&in);
    float m00;
    float m01;
    float m02;
    float m03;
    float m10;
    float m11;
    float m12;
    float m13;
    float m20;
    float m21;
    float m22;
    float m23;
    float m30;
    float m31;
    float m32;
    float m33;
    BML::Mat4& opAssign(const BML::Mat4&in);
}
class PhysicalizeDefinition {
    PhysicalizeDefinition();
    PhysicalizeDefinition(const BML::PhysicalizeDefinition&in);
    bool Fixed;
    float Friction;
    float Elasticity;
    float Mass;
    bool StartFrozen;
    bool EnableCollision;
    bool CalcMassCenter;
    float LinearDamp;
    float RotDamp;
    VxVector MassCenter;
    string get_CollisionGroup() const;
    void set_CollisionGroup(const string&in value);
    string get_CollisionSurface() const;
    void set_CollisionSurface(const string&in value);
    BML::PhysicalizeDefinition& opAssign(const BML::PhysicalizeDefinition&in);
}
class ObjectLoadOptions {
    ObjectLoadOptions();
    ObjectLoadOptions(const BML::ObjectLoadOptions&in);
    bool Rename;
    int FilterClass;
    bool AddToScene;
    bool ReuseMeshes;
    bool ReuseMaterials;
    bool Dynamic;
    string get_File() const;
    void set_File(const string&in value);
    string get_MasterName() const;
    void set_MasterName(const string&in value);
    BML::ObjectLoadOptions& opAssign(const BML::ObjectLoadOptions&in);
}
class ObjectLoadResult {
    bool get_Success() const;
    int get_Count() const;
    CKObject@ BorrowMainObject() const;
    CKObject@ BorrowObject(int index) const;
}
class Logger {
    bool get_IsValid() const;
    void Info(const string&in message) const;
    void Warn(const string&in message) const;
    void Error(const string&in message) const;
}
class Config {
    bool get_IsValid() const;
    bool HasCategory(const string&in category) const;
    bool HasKey(const string&in category, const string&in key) const;
    BML::ConfigProperty@ GetProperty(const string&in category, const string&in key) const;
    void SetCategoryComment(const string&in category, const string&in comment) const;
}
class ConfigProperty {
    bool get_IsValid() const;
    BML::ConfigPropertyType get_Type() const;
    BML::ConfigPropertyType GetType() const;
    BML::ConfigPropertyEditor get_Editor() const;
    BML::ConfigPropertyEditor GetEditor() const;
    string GetString(const string&in defaultValue = "") const;
    bool GetBoolean(bool defaultValue = false) const;
    int GetInteger(int defaultValue = 0) const;
    float GetFloat(float defaultValue = 0.0f) const;
    CKKEYBOARD GetKey(CKKEYBOARD defaultValue = 0) const;
    void SetString(const string&in value) const;
    void SetBoolean(bool value) const;
    void SetInteger(int value) const;
    void SetFloat(float value) const;
    void SetKey(CKKEYBOARD value) const;
    void SetComment(const string&in comment) const;
    void SetEditor(BML::ConfigPropertyEditor editor) const;
    bool SetChoices(const string[]&in choices) const;
    void SetDefaultString(const string&in value) const;
    void SetDefaultBoolean(bool value) const;
    void SetDefaultInteger(int value) const;
    void SetDefaultFloat(float value) const;
    void SetDefaultKey(CKKEYBOARD value) const;
}
class Text2DDefinition {
    Text2DDefinition();
    Text2DDefinition(const BML::Text2DDefinition&in);
    BML::FontType Font;
    int Align;
    BML::VxRect Margin;
    Vx2DVector Offset;
    Vx2DVector ParagraphIndent;
    float CaretSize;
    int Flags;
    string get_Text() const;
    void set_Text(const string&in value);
    BML::Text2DDefinition& opAssign(const BML::Text2DDefinition&in);
}
class BallTypeDefinition {
    BallTypeDefinition();
    BallTypeDefinition(const BML::BallTypeDefinition&in);
    float Friction;
    float Elasticity;
    float Mass;
    float LinearDamp;
    float RotDamp;
    float Force;
    float Radius;
    string get_BallFile() const;
    void set_BallFile(const string&in value);
    string get_BallId() const;
    void set_BallId(const string&in value);
    string get_BallName() const;
    void set_BallName(const string&in value);
    string get_ObjectName() const;
    void set_ObjectName(const string&in value);
    string get_CollisionGroup() const;
    void set_CollisionGroup(const string&in value);
    BML::BallTypeDefinition& opAssign(const BML::BallTypeDefinition&in);
}
class FloorTypeDefinition {
    FloorTypeDefinition();
    FloorTypeDefinition(const BML::FloorTypeDefinition&in);
    float Friction;
    float Elasticity;
    float Mass;
    bool EnableCollision;
    string get_Name() const;
    void set_Name(const string&in value);
    string get_CollisionGroup() const;
    void set_CollisionGroup(const string&in value);
    BML::FloorTypeDefinition& opAssign(const BML::FloorTypeDefinition&in);
}
class ModuleBallDefinition {
    ModuleBallDefinition();
    ModuleBallDefinition(const BML::ModuleBallDefinition&in);
    bool Fixed;
    float Friction;
    float Elasticity;
    float Mass;
    bool StartFrozen;
    bool EnableCollision;
    bool CalcMassCenter;
    float LinearDamp;
    float RotDamp;
    float Radius;
    string get_Name() const;
    void set_Name(const string&in value);
    string get_CollisionGroup() const;
    void set_CollisionGroup(const string&in value);
    BML::ModuleBallDefinition& opAssign(const BML::ModuleBallDefinition&in);
}
class ModuleConvexDefinition {
    ModuleConvexDefinition();
    ModuleConvexDefinition(const BML::ModuleConvexDefinition&in);
    bool Fixed;
    float Friction;
    float Elasticity;
    float Mass;
    bool StartFrozen;
    bool EnableCollision;
    bool CalcMassCenter;
    float LinearDamp;
    float RotDamp;
    string get_Name() const;
    void set_Name(const string&in value);
    string get_CollisionGroup() const;
    void set_CollisionGroup(const string&in value);
    BML::ModuleConvexDefinition& opAssign(const BML::ModuleConvexDefinition&in);
}
class TrafoDefinition {
    TrafoDefinition();
    TrafoDefinition(const BML::TrafoDefinition&in);
    string get_Name() const;
    void set_Name(const string&in value);
    BML::TrafoDefinition& opAssign(const BML::TrafoDefinition&in);
}
class ModuleDefinition {
    ModuleDefinition();
    ModuleDefinition(const BML::ModuleDefinition&in);
    string get_Name() const;
    void set_Name(const string&in value);
    BML::ModuleDefinition& opAssign(const BML::ModuleDefinition&in);
}
class InputHook {
    bool get_IsValid() const;
    void EnableKeyboardRepetition(bool enable = true) const;
    bool IsKeyboardRepetitionEnabled() const;
    bool IsKeyboardAttached() const;
    bool IsMouseAttached() const;
    bool IsJoystickAttached(int joystick) const;
    bool IsKeyDown(CKKEYBOARD key) const;
    bool IsKeyDown(CKKEYBOARD key, uint&out stamp) const;
    bool IsKeyUp(CKKEYBOARD key) const;
    bool IsKeyPressed(CKKEYBOARD key) const;
    bool IsKeyReleased(CKKEYBOARD key) const;
    bool IsKeyToggled(CKKEYBOARD key) const;
    bool IsKeyToggled(CKKEYBOARD key, uint&out stamp) const;
    string GetKeyName(CKKEYBOARD key) const;
    int GetKeyFromName(const string&in name) const;
    int GetKeyboardState(CKKEYBOARD key) const;
    bool IsKeyboardStateDown(CKKEYBOARD key) const;
    int GetNumberOfKeyInBuffer() const;
    int GetKeyFromBuffer(int index, CKKEYBOARD&out key, uint&out timestamp) const;
    bool IsMouseButtonDown(CK_MOUSEBUTTON button) const;
    bool IsMouseClicked(CK_MOUSEBUTTON button) const;
    bool IsMouseToggled(CK_MOUSEBUTTON button) const;
    int GetMouseButtonState(CK_MOUSEBUTTON button) const;
    Vx2DVector GetMousePosition(bool absolute = true) const;
    Vx2DVector GetLastMousePosition() const;
    VxVector GetMouseRelativePosition() const;
    VxVector GetJoystickPosition(int joystick) const;
    VxVector GetJoystickRotation(int joystick) const;
    Vx2DVector GetJoystickSliders(int joystick) const;
    float GetJoystickPointOfViewAngle(int joystick) const;
    uint GetJoystickButtonsState(int joystick) const;
    bool IsJoystickButtonDown(int joystick, int button) const;
    void Pause(bool pause) const;
    void ShowCursor(bool show) const;
    bool GetCursorVisibility() const;
    int GetSystemCursor() const;
    void SetSystemCursor(int cursor) const;
    bool IsBlock() const;
    void SetBlock(bool block) const;
    int IsBlocked(BML::InputDevice device) const;
    void Block(BML::InputDevice device) const;
    void Unblock(BML::InputDevice device) const;
    uint64 AcquireBlock(uint mask) const;
    void ReleaseBlock(uint64 token) const;
}
class TimerRef {
    bool get_IsValid() const;
    int get_Id() const;
    string get_Name() const;
    int get_State() const;
    int get_CompletedIterations() const;
    int get_RemainingIterations() const;
    float get_Progress() const;
    void Pause();
    void Resume();
    void Cancel();
}
class TimerEvent {
    TimerEvent();
    TimerEvent(const BML::TimerEvent&in);
    BML::TimerEvent& opAssign(const BML::TimerEvent&in);
    bool get_IsValid() const;
    int get_Id() const;
    string get_Name() const;
    int get_State() const;
    int get_Type() const;
    int get_TimeBase() const;
    int get_CompletedIterations() const;
    int get_RemainingIterations() const;
    float get_Progress() const;
}
class RenderEvent {
    RenderEvent();
    RenderEvent(const BML::RenderEvent&in);
    BML::RenderEvent& opAssign(const BML::RenderEvent&in);
    int get_Flags() const;
    int GetFlags() const;
}
class CheatEvent {
    CheatEvent();
    CheatEvent(const BML::CheatEvent&in);
    BML::CheatEvent& opAssign(const BML::CheatEvent&in);
    bool get_Enabled() const;
    bool IsEnabled() const;
}
class LoadObjectEvent {
    LoadObjectEvent();
    LoadObjectEvent(const BML::LoadObjectEvent&in);
    BML::LoadObjectEvent& opAssign(const BML::LoadObjectEvent&in);
    string get_Filename() const;
    bool get_IsMap() const;
    string get_MasterName() const;
    int get_FilterClass() const;
    bool get_AddToScene() const;
    bool get_ReuseMeshes() const;
    bool get_ReuseMaterials() const;
    bool get_IsDynamic() const;
    int get_ObjectCount() const;
    int GetObjectId(int index) const;
    CKObject@ BorrowObject(int index) const;
    CKObject@ BorrowMasterObject() const;
}
class LoadScriptEvent {
    LoadScriptEvent();
    LoadScriptEvent(const BML::LoadScriptEvent&in);
    BML::LoadScriptEvent& opAssign(const BML::LoadScriptEvent&in);
    string get_Filename() const;
    int get_ScriptId() const;
    CKBehavior@ BorrowScript() const;
    BML::ObjectRef get_Script() const property;
}
class CommandEvent {
    CommandEvent();
    CommandEvent(const BML::CommandEvent&in);
    BML::CommandEvent& opAssign(const BML::CommandEvent&in);
    BML::CommandEventPhase get_Phase() const;
    bool get_IsPre() const;
    bool get_IsPost() const;
    bool get_IsExecute() const;
    bool get_IsComplete() const;
    string get_CommandName() const;
    int get_ArgCount() const;
    string GetArg(int index) const;
    string get_ArgsText() const;
    bool get_IsCheat() const;
}
class CommandDefinition {
    CommandDefinition();
    CommandDefinition(const BML::CommandDefinition&in);
    bool Cheat;
    bool Hidden;
    bool Enabled;
    string get_Name() const;
    void set_Name(const string&in value);
    string get_Alias() const;
    void set_Alias(const string&in value);
    string get_Description() const;
    void set_Description(const string&in value);
    string get_Usage() const;
    void set_Usage(const string&in value);
    string get_Category() const;
    void set_Category(const string&in value);
    BML::CommandDefinition& opAssign(const BML::CommandDefinition&in);
}
class MenuPageDefinition {
    MenuPageDefinition();
    MenuPageDefinition(const BML::MenuPageDefinition&in);
    bool ShowInDetails;
    string get_Id() const;
    void set_Id(const string&in value);
    string get_Label() const;
    void set_Label(const string&in value);
    string get_Description() const;
    void set_Description(const string&in value);
    BML::MenuPageDefinition& opAssign(const BML::MenuPageDefinition&in);
}
class ConfigEvent {
    ConfigEvent();
    ConfigEvent(const BML::ConfigEvent&in);
    BML::ConfigEvent& opAssign(const BML::ConfigEvent&in);
    string get_ModId() const;
    string get_Category() const;
    string get_Key() const;
    BML::ConfigPropertyType get_Type() const;
    bool get_HasProperty() const;
    BML::ConfigProperty@ BorrowProperty() const;
}
class CommandCompletion {
    CommandCompletion();
    void Add(const string&in value) const;
    int get_Count() const;
    string At(int index) const;
}
class CommandRef {
    bool get_IsValid() const;
    string get_Name() const;
    string get_Alias() const;
    bool get_IsCheat() const;
    bool get_IsEnabled() const;
    bool SetEnabled(bool enabled);
    bool Unregister();
}
class MenuPageFrame {
    MenuPageFrame();
    bool Push(const string&in id);
    bool Replace(const string&in id);
    void Back();
    void Close();
}
class MenuPageRef {
    bool get_IsValid() const;
    string get_Id() const;
    bool Unregister();
}
class DataShareEvent {
    DataShareEvent();
    DataShareEvent(const BML::DataShareEvent&in);
    BML::DataShareEvent& opAssign(const BML::DataShareEvent&in);
    bool get_Exists() const;
    string get_Key() const;
    int get_Type() const;
    string get_StringValue() const;
    bool get_BoolValue() const;
    int get_IntValue() const;
    float get_FloatValue() const;
}
class DataShareRequestRef {
    bool get_IsValid() const;
    string get_Key() const;
    int get_Type() const;
    bool Cancel();
}
class ImcRequestRef {
    bool get_IsValid() const;
    bool get_IsComplete() const;
    int get_Status() const;
    int Cancel();
}
class ImcSubscriptionRef {
    bool get_IsValid() const;
    int get_Status() const;
    int GetDroppedCount(uint64&out count) const;
    int Cancel();
}
class HookBlockEvent {
    HookBlockEvent();
    HookBlockEvent(const BML::HookBlockEvent&in);
    BML::HookBlockEvent& opAssign(const BML::HookBlockEvent&in);
    bool get_IsValid() const;
    int get_BlockId() const;
    string get_BlockName() const;
    float get_DeltaTime() const;
    int get_InputCount() const;
    int get_OutputCount() const;
    CKBehavior@ BorrowBlock() const;
    CKBehavior@ BorrowOwnerScript() const;
    bool ActivateOutput(int index) const;
    void ActivateAllOutputs() const;
}
class HookBlockRef {
    bool get_IsValid() const;
    bool get_IsInstalled() const;
    bool get_Enabled() const;
    void set_Enabled(bool enabled);
    bool SetEnabled(bool enabled);
    bool get_AutoActivateOutputs() const;
    void set_AutoActivateOutputs(bool enabled);
    bool SetAutoActivateOutputs(bool enabled);
    int get_BlockId() const;
    string get_Name() const;
    CKBehavior@ BorrowBlock() const;
    CKBehavior@ BorrowOwnerScript() const;
    bool Uninstall();
}
class PhysicalizeEvent {
    PhysicalizeEvent();
    PhysicalizeEvent(const BML::PhysicalizeEvent&in);
    BML::PhysicalizeEvent& opAssign(const BML::PhysicalizeEvent&in);
    int get_TargetId() const;
    string get_TargetName() const;
    CK3dEntity@ BorrowTarget() const;
    bool get_Fixed() const;
    float get_Friction() const;
    float get_Elasticity() const;
    float get_Mass() const;
    string get_CollisionGroup() const;
    bool get_StartFrozen() const;
    bool get_EnableCollision() const;
    bool get_AutoCalcMassCenter() const;
    float get_LinearDamp() const;
    float get_RotDamp() const;
    string get_CollisionSurface() const;
    float get_MassCenterX() const;
    float get_MassCenterY() const;
    float get_MassCenterZ() const;
    VxVector get_MassCenter() const;
    int get_ConvexCount() const;
    CKMesh@ BorrowConvexMesh(int index) const;
    int get_BallCount() const;
    VxVector GetBallCenter(int index) const;
    float GetBallRadius(int index) const;
    int get_ConcaveCount() const;
    CKMesh@ BorrowConcaveMesh(int index) const;
}
class ObjectEvent {
    ObjectEvent();
    ObjectEvent(const BML::ObjectEvent&in);
    BML::ObjectEvent& opAssign(const BML::ObjectEvent&in);
    int get_TargetId() const;
    string get_TargetName() const;
    CK3dEntity@ BorrowTarget() const;
}
class ModRef {
    string get_Id() const;
    string GetId() const;
    string get_Name() const;
    string get_Version() const;
    string get_Author() const;
    string get_Description() const;
    string get_BMLVersion() const;
    int get_BMLVersionMajor() const;
    int get_BMLVersionMinor() const;
    int get_BMLVersionPatch() const;
    int get_Kind() const;
    int get_State() const;
    bool get_IsValid() const;
    bool get_IsScript() const;
    bool get_IsFailed() const;
    int CheckDependencies() const;
    int GetDependencyCount() const;
    string GetDependencyId(int index) const;
    string GetDependencyVersion(int index) const;
    int GetDependencyVersionMajor(int index) const;
    int GetDependencyVersionMinor(int index) const;
    int GetDependencyVersionPatch(int index) const;
    bool IsDependencyOptional(int index) const;
    string get_Diagnostic() const;
    string GetDiagnostic() const;
}
class StateBag {
    StateBag();
    bool Has(const string&in key) const;
    bool Remove(const string&in key);
    void Clear();
    int get_Count() const;
    int GetCount() const;
    bool get_IsReloadState() const;
    string GetKey(int index) const;
    BML::StateValueType GetType(const string&in key) const;
    void SetBool(const string&in key, bool value);
    bool GetBool(const string&in key, bool defaultValue = false) const;
    void SetInt(const string&in key, int value);
    int GetInt(const string&in key, int defaultValue = 0) const;
    void SetFloat(const string&in key, float value);
    float GetFloat(const string&in key, float defaultValue = 0.0f) const;
    void SetString(const string&in key, const string&in value);
    string GetString(const string&in key, const string&in defaultValue = "") const;
}
interface Command {
    string get_Name() const;
    void Execute(const BML::ModContext&in, const BML::CommandEvent&in);
}
interface Timer {
    bool Tick(const BML::ModContext&in, const BML::TimerEvent&in);
}
interface DataShareRequest {
    string get_Key() const;
    int get_Type() const;
    void Receive(const BML::ModContext&in, const BML::DataShareEvent&in);
}
class Value {
    Value();
    Value(const BML::Value&in);
    BML::Value& opAssign(const BML::Value&in);
}
class Guid {
    Guid();
    Guid(const BML::Guid&in);
    Guid(uint, uint);
    uint d1;
    uint d2;
    BML::Guid& opAssign(const BML::Guid&in);
}
class BehaviorService {
    BehaviorService();
    BehaviorService(const BML::BehaviorService&in);
    BML::BehaviorService& opAssign(const BML::BehaviorService&in);
    BML::BehaviorService WithOwner(const BML::ObjectRef&in) const;
    int Validate(const BML::Behavior&in) const;
    int Call(const BML::Behavior&in, BML::Outputs&out) const;
    int Call(const BML::FloatBehavior&in, float&out) const;
    int Call(const BML::VoidBehavior&in) const;
    int Spawn(const BML::Behavior&in, BML::Instance@&out) const;
    int CreateScript(const BML::Graph&in, BML::Script@&out, int priority = 0) const;
    int Inspect(const BML::ObjectRef&in, BML::GraphSnapshot&out, BML::View mode = BML::Logical) const;
    int Start(const BML::Behavior&in, BML::Task@&out) const;
    int Start(const BML::Behavior&in, BML::Task@&out, BML::Observer@ fn) const;
    int Start(const BML::Behavior&in, BML::Task@&out, BML::Observer@ fn, BML::EventHandle@&out) const;
    int Start(const BML::Behavior&in, BML::Task@&out, BML::TaskObserver@ fn) const;
    int Start(const BML::Behavior&in, BML::Task@&out, BML::TaskObserver@ fn, BML::EventHandle@&out) const;
    int Start(const BML::Behavior&in, BML::Task@&out, BML::TaskSubscriptionObserver@ fn) const;
    int Start(const BML::Behavior&in, BML::Task@&out, BML::TaskSubscriptionObserver@ fn, BML::EventHandle@&out) const;
    int Start(const BML::FloatBehavior&in, BML::FloatTask@&out) const;
    int Start(const BML::FloatBehavior&in, BML::FloatTask@&out, BML::Observer@ fn) const;
    int Start(const BML::FloatBehavior&in, BML::FloatTask@&out, BML::Observer@ fn, BML::EventHandle@&out) const;
    int Start(const BML::FloatBehavior&in, BML::FloatTask@&out, BML::TaskObserver@ fn) const;
    int Start(const BML::FloatBehavior&in, BML::FloatTask@&out, BML::TaskObserver@ fn, BML::EventHandle@&out) const;
    int Start(const BML::FloatBehavior&in, BML::FloatTask@&out, BML::TaskSubscriptionObserver@ fn) const;
    int Start(const BML::FloatBehavior&in, BML::FloatTask@&out, BML::TaskSubscriptionObserver@ fn, BML::EventHandle@&out) const;
    int Start(const BML::VoidBehavior&in, BML::VoidTask@&out) const;
    int Start(const BML::VoidBehavior&in, BML::VoidTask@&out, BML::Observer@ fn) const;
    int Start(const BML::VoidBehavior&in, BML::VoidTask@&out, BML::Observer@ fn, BML::EventHandle@&out) const;
    int Start(const BML::VoidBehavior&in, BML::VoidTask@&out, BML::TaskObserver@ fn) const;
    int Start(const BML::VoidBehavior&in, BML::VoidTask@&out, BML::TaskObserver@ fn, BML::EventHandle@&out) const;
    int Start(const BML::VoidBehavior&in, BML::VoidTask@&out, BML::TaskSubscriptionObserver@ fn) const;
    int Start(const BML::VoidBehavior&in, BML::VoidTask@&out, BML::TaskSubscriptionObserver@ fn, BML::EventHandle@&out) const;
    int Call(const BML::LoadBehavior&in, BML::LoadResult&out) const;
    int Start(const BML::LoadBehavior&in, BML::LoadTask@&out) const;
    int Start(const BML::LoadBehavior&in, BML::LoadTask@&out, BML::Observer@ fn) const;
    int Start(const BML::LoadBehavior&in, BML::LoadTask@&out, BML::Observer@ fn, BML::EventHandle@&out) const;
    int Start(const BML::LoadBehavior&in, BML::LoadTask@&out, BML::TaskObserver@ fn) const;
    int Start(const BML::LoadBehavior&in, BML::LoadTask@&out, BML::TaskObserver@ fn, BML::EventHandle@&out) const;
    int Start(const BML::LoadBehavior&in, BML::LoadTask@&out, BML::TaskSubscriptionObserver@ fn) const;
    int Start(const BML::LoadBehavior&in, BML::LoadTask@&out, BML::TaskSubscriptionObserver@ fn, BML::EventHandle@&out) const;
    int Commit(BML::Edit@ edit, BML::Patch@&out result, const string&in name = "") const;
    int Commit(const BML::Edit@[]&in edits, BML::Patch@&out result, const string&in name = "") const;
}
class Behavior {
    Behavior();
    Behavior(const BML::Behavior&in);
    BML::Behavior& opAssign(const BML::Behavior&in);
}
class Block {
    Block();
    Block(const BML::Block&in);
    Block(const BML::Guid&in);
    BML::Block& opAssign(const BML::Block&in);
    BML::Behavior opImplConv() const;
    BML::Block& OwnerPolicy(BML::OwnerPolicy p);
    BML::VoidBehavior Returns() const;
    BML::FloatBehavior Returns(BML::FloatExtractor@ fn) const;
    BML::Block& Entry(uint);
    BML::FloatBehavior Returns(uint, BML::FloatResult) const;
    BML::Block& Entry(const string&in);
    BML::FloatBehavior Returns(const string&in, BML::FloatResult) const;
    BML::Block& Target(const BML::ObjectRef&in obj);
    BML::Block& Refresh();
    BML::Block& Pin(uint, int);
    BML::Block& Local(uint, int);
    BML::Block& Setting(uint, int);
    BML::Block& Pin(uint, bool);
    BML::Block& Local(uint, bool);
    BML::Block& Setting(uint, bool);
    BML::Block& Pin(uint, float);
    BML::Block& Local(uint, float);
    BML::Block& Setting(uint, float);
    BML::Block& Pin(uint, const string&in);
    BML::Block& Local(uint, const string&in);
    BML::Block& Setting(uint, const string&in);
    BML::Block& Pin(uint, const BML::Vec2&in);
    BML::Block& Local(uint, const BML::Vec2&in);
    BML::Block& Setting(uint, const BML::Vec2&in);
    BML::Block& Pin(uint, const BML::VxRect&in);
    BML::Block& Local(uint, const BML::VxRect&in);
    BML::Block& Setting(uint, const BML::VxRect&in);
    BML::Block& Pin(uint, const BML::Vec3&in);
    BML::Block& Local(uint, const BML::Vec3&in);
    BML::Block& Setting(uint, const BML::Vec3&in);
    BML::Block& Pin(uint, const BML::ObjectRef&in);
    BML::Block& Local(uint, const BML::ObjectRef&in);
    BML::Block& Setting(uint, const BML::ObjectRef&in);
    BML::Block& Pin(uint, const BML::Value&in);
    BML::Block& Local(uint, const BML::Value&in);
    BML::Block& Setting(uint, const BML::Value&in);
    BML::Block& Pin(const string&in, int);
    BML::Block& Local(const string&in, int);
    BML::Block& Setting(const string&in, int);
    BML::Block& Pin(const string&in, bool);
    BML::Block& Local(const string&in, bool);
    BML::Block& Setting(const string&in, bool);
    BML::Block& Pin(const string&in, float);
    BML::Block& Local(const string&in, float);
    BML::Block& Setting(const string&in, float);
    BML::Block& Pin(const string&in, const string&in);
    BML::Block& Local(const string&in, const string&in);
    BML::Block& Setting(const string&in, const string&in);
    BML::Block& Pin(const string&in, const BML::Vec2&in);
    BML::Block& Local(const string&in, const BML::Vec2&in);
    BML::Block& Setting(const string&in, const BML::Vec2&in);
    BML::Block& Pin(const string&in, const BML::VxRect&in);
    BML::Block& Local(const string&in, const BML::VxRect&in);
    BML::Block& Setting(const string&in, const BML::VxRect&in);
    BML::Block& Pin(const string&in, const BML::Vec3&in);
    BML::Block& Local(const string&in, const BML::Vec3&in);
    BML::Block& Setting(const string&in, const BML::Vec3&in);
    BML::Block& Pin(const string&in, const BML::ObjectRef&in);
    BML::Block& Local(const string&in, const BML::ObjectRef&in);
    BML::Block& Setting(const string&in, const BML::ObjectRef&in);
    BML::Block& Pin(const string&in, const BML::Value&in);
    BML::Block& Local(const string&in, const BML::Value&in);
    BML::Block& Setting(const string&in, const BML::Value&in);
}
class Graph {
    Graph();
    Graph(const BML::Graph&in);
    Graph(const string&in);
    BML::Graph& opAssign(const BML::Graph&in);
    BML::Behavior opImplConv() const;
    BML::Graph& OwnerPolicy(BML::OwnerPolicy p);
    BML::VoidBehavior Returns() const;
    BML::FloatBehavior Returns(BML::FloatExtractor@ fn) const;
    BML::Graph& Entry(uint);
    BML::FloatBehavior Returns(uint, BML::FloatResult) const;
    BML::Graph& Entry(const string&in);
    BML::FloatBehavior Returns(const string&in, BML::FloatResult) const;
    BML::Node[]@ Nodes() const;
    BML::Link[]@ Links() const;
    BML::Port In(uint) const;
    BML::Port Out(uint) const;
    BML::Port Pin(uint) const;
    BML::Port Pout(uint) const;
    BML::Port Local(uint) const;
    BML::Port In(const string&in) const;
    BML::Port Out(const string&in) const;
    BML::Port Pin(const string&in) const;
    BML::Port Pout(const string&in) const;
    BML::Port Local(const string&in) const;
    BML::Port Target() const;
    BML::Node Add(const BML::Behavior&in);
    BML::Port AddInput(const string&in);
    BML::Port AddOutput(const string&in);
    BML::Port AddPout(const string&in, const BML::Guid&in);
    BML::Port AddLocal(const string&in, int, BML::Access access = BML::Private);
    BML::Port AddPin(const string&in, int);
    BML::Port AddLocal(const string&in, bool, BML::Access access = BML::Private);
    BML::Port AddPin(const string&in, bool);
    BML::Port AddLocal(const string&in, float, BML::Access access = BML::Private);
    BML::Port AddPin(const string&in, float);
    BML::Port AddLocal(const string&in, const string&in, BML::Access access = BML::Private);
    BML::Port AddPin(const string&in, const string&in);
    BML::Port AddLocal(const string&in, const BML::Vec2&in, BML::Access access = BML::Private);
    BML::Port AddPin(const string&in, const BML::Vec2&in);
    BML::Port AddLocal(const string&in, const BML::VxRect&in, BML::Access access = BML::Private);
    BML::Port AddPin(const string&in, const BML::VxRect&in);
    BML::Port AddLocal(const string&in, const BML::Vec3&in, BML::Access access = BML::Private);
    BML::Port AddPin(const string&in, const BML::Vec3&in);
    BML::Port AddLocal(const string&in, const BML::ObjectRef&in, BML::Access access = BML::Private);
    BML::Port AddPin(const string&in, const BML::ObjectRef&in);
    BML::Port AddLocal(const string&in, const BML::Value&in, BML::Access access = BML::Private);
    BML::Port AddPin(const string&in, const BML::Value&in);
    BML::Link Flow(const BML::Port&in, const BML::Port&in, int frames = 0, BML::FlowMode mode = BML::Normal);
    void BindTo(const BML::Port&in, const BML::Port&in);
    void ShareTo(const BML::Port&in, const BML::Port&in);
    void Push(const BML::Port&in, const BML::Port&in);
    void Reconnect(const BML::Link&in, const BML::Port&in, const BML::Port&in, BML::FlowMode mode = BML::Normal);
    void Set(const BML::Port&in, int);
    void Set(const BML::Port&in, bool);
    void Set(const BML::Port&in, float);
    void Set(const BML::Port&in, const string&in);
    void Set(const BML::Port&in, const BML::Vec2&in);
    void Set(const BML::Port&in, const BML::VxRect&in);
    void Set(const BML::Port&in, const BML::Vec3&in);
    void Set(const BML::Port&in, const BML::ObjectRef&in);
    void Set(const BML::Port&in, const BML::Value&in);
    void Disconnect(const BML::Port&in);
    BML::Node Refresh(const BML::Node&in);
    void Insert(const BML::Link&in, const BML::Node&in);
}
class FloatBehavior {
    FloatBehavior();
    FloatBehavior(const BML::FloatBehavior&in);
    BML::FloatBehavior& opAssign(const BML::FloatBehavior&in);
    BML::Behavior opImplConv() const;
}
class VoidBehavior {
    VoidBehavior();
    VoidBehavior(const BML::VoidBehavior&in);
    BML::VoidBehavior& opAssign(const BML::VoidBehavior&in);
    BML::Behavior opImplConv() const;
}
class OutputView {
    OutputView();
    OutputView(const BML::OutputView&in);
    BML::OutputView& opAssign(const BML::OutputView&in);
    bool IsActive() const;
}
class Outputs {
    Outputs();
    Outputs(const BML::Outputs&in);
    BML::Outputs& opAssign(const BML::Outputs&in);
    bool IsActive(uint) const;
    int Out(uint, BML::OutputView&out) const;
    int Get(uint, BML::ObjectRef[]@&out) const;
    int Get(uint, int&out) const;
    int Get(uint, bool&out) const;
    int Get(uint, float&out) const;
    int Get(uint, string&out) const;
    int Get(uint, BML::Vec2&out) const;
    int Get(uint, BML::VxRect&out) const;
    int Get(uint, BML::Vec3&out) const;
    int Get(uint, BML::ObjectRef&out) const;
    int Get(uint, const BML::Guid&in, int&out) const;
    int Get(uint, const BML::Guid&in, uint&out) const;
    int Get(uint, const BML::Guid&in, float&out) const;
    int Get(uint, const BML::Guid&in, string&out) const;
    int Get(uint, const BML::Guid&in, BML::ObjectRef&out) const;
    bool IsActive(const string&in) const;
    int Out(const string&in, BML::OutputView&out) const;
    int Get(const string&in, BML::ObjectRef[]@&out) const;
    int Get(const string&in, int&out) const;
    int Get(const string&in, bool&out) const;
    int Get(const string&in, float&out) const;
    int Get(const string&in, string&out) const;
    int Get(const string&in, BML::Vec2&out) const;
    int Get(const string&in, BML::VxRect&out) const;
    int Get(const string&in, BML::Vec3&out) const;
    int Get(const string&in, BML::ObjectRef&out) const;
    int Get(const string&in, const BML::Guid&in, int&out) const;
    int Get(const string&in, const BML::Guid&in, uint&out) const;
    int Get(const string&in, const BML::Guid&in, float&out) const;
    int Get(const string&in, const BML::Guid&in, string&out) const;
    int Get(const string&in, const BML::Guid&in, BML::ObjectRef&out) const;
}
class GraphSnapshot {
    GraphSnapshot();
    GraphSnapshot(const BML::GraphSnapshot&in);
    BML::GraphSnapshot& opAssign(const BML::GraphSnapshot&in);
    bool IsValid() const;
    int Error() const;
    int Ref(BML::NodeRef&out) const;
    BML::PortView In(uint) const;
    BML::PortView Out(uint) const;
    BML::PortView Pin(uint) const;
    BML::PortView Pout(uint) const;
    BML::PortView Local(uint) const;
    BML::PortView In(const string&in) const;
    BML::PortView Out(const string&in) const;
    BML::PortView Pin(const string&in) const;
    BML::PortView Pout(const string&in) const;
    BML::PortView Local(const string&in) const;
    BML::PortView Target() const;
    string Name() const;
    BML::NodeView[]@ Nodes() const;
    BML::LinkView[]@ Links() const;
    int FindFirst(const string&in, BML::NodeView&out) const;
    int FindFirst(const string&in, BML::NodeView&out, const BML::Guid&in) const;
    int FindUnique(const string&in, BML::NodeView&out) const;
    int FindUnique(const string&in, BML::NodeView&out, const BML::Guid&in) const;
    BML::NodeView[]@ FindAll(const string&in) const;
    BML::NodeView[]@ FindAll(const string&in, const BML::Guid&in) const;
    int Next(const BML::NodeView&in, BML::NodeView&out, const string&in filter = "") const;
    int Previous(const BML::NodeView&in, BML::NodeView&out, const string&in filter = "") const;
    int NextLink(const BML::NodeView&in, BML::LinkView&out, const string&in filter = "") const;
    int PreviousLink(const BML::NodeView&in, BML::LinkView&out, const string&in filter = "") const;
    int FindEndOfChain(const BML::NodeView&in, BML::NodeView&out) const;
    int Next(const BML::PortView&in, BML::NodeView&out, const string&in filter = "") const;
    int Previous(const BML::PortView&in, BML::NodeView&out, const string&in filter = "") const;
    int NextLink(const BML::PortView&in, BML::LinkView&out, const string&in filter = "") const;
    int PreviousLink(const BML::PortView&in, BML::LinkView&out, const string&in filter = "") const;
    int FindEndOfChain(const BML::PortView&in, BML::NodeView&out) const;
    BML::Edit@ Edit() const;
}
class NodeRef {
    NodeRef();
    NodeRef(const BML::NodeRef&in);
    BML::NodeRef& opAssign(const BML::NodeRef&in);
    bool IsValid() const;
    int Error() const;
    BML::PortRef In(uint) const;
    BML::PortRef Out(uint) const;
    BML::PortRef Pin(uint) const;
    BML::PortRef Pout(uint) const;
    BML::PortRef Local(uint) const;
    BML::PortRef In(const string&in) const;
    BML::PortRef Out(const string&in) const;
    BML::PortRef Pin(const string&in) const;
    BML::PortRef Pout(const string&in) const;
    BML::PortRef Local(const string&in) const;
    BML::PortRef Target() const;
    bool IsActive() const;
    int Activate(uint input = 0, BML::Activation mode = BML::Default) const;
    int Activate(const string&in, BML::Activation mode = BML::Default) const;
    int ActivateSceneReset() const;
}
class PortRef {
    PortRef();
    PortRef(const BML::PortRef&in);
    BML::PortRef& opAssign(const BML::PortRef&in);
    bool IsValid() const;
    int Error() const;
    int Get(BML::ObjectRef[]@&out) const;
    int Get(int&out) const;
    int Get(bool&out) const;
    int Get(float&out) const;
    int Get(string&out) const;
    int Get(BML::Vec2&out) const;
    int Get(BML::VxRect&out) const;
    int Get(BML::Vec3&out) const;
    int Get(BML::ObjectRef&out) const;
    int Get(const BML::Guid&in, int&out) const;
    int Get(const BML::Guid&in, uint&out) const;
    int Get(const BML::Guid&in, float&out) const;
    int Get(const BML::Guid&in, string&out) const;
    int Get(const BML::Guid&in, BML::ObjectRef&out) const;
    int Set(int) const;
    int Set(bool) const;
    int Set(float) const;
    int Set(const string&in) const;
    int Set(const BML::Vec2&in) const;
    int Set(const BML::VxRect&in) const;
    int Set(const BML::Vec3&in) const;
    int Set(const BML::ObjectRef&in) const;
    int Set(const BML::Value&in) const;
    BML::PortRef DirectSource() const;
    BML::PortRef RealSource() const;
    BML::PortRef Destination(uint index = 0) const;
    bool IsActive() const;
}
class PortView {
    PortView();
    PortView(const BML::PortView&in);
    BML::PortView& opAssign(const BML::PortView&in);
    bool IsValid() const;
    int Error() const;
    BML::PortRef DirectSource() const;
    BML::PortRef RealSource() const;
    BML::PortRef Destination(uint index = 0) const;
    int Ref(BML::PortRef&out) const;
}
class Port {
    Port();
    Port(const BML::Port&in);
    BML::Port& opAssign(const BML::Port&in);
    bool IsValid() const;
    int Error() const;
}
class SignalRef {
    SignalRef();
    SignalRef(const BML::SignalRef&in);
    BML::SignalRef& opAssign(const BML::SignalRef&in);
    bool IsValid() const;
    int Error() const;
    bool IsActive() const;
}
class InputRef {
    InputRef();
    InputRef(const BML::InputRef&in);
    BML::InputRef& opAssign(const BML::InputRef&in);
    bool IsValid() const;
    int Error() const;
    int Get(int&out) const;
    int Get(bool&out) const;
    int Get(float&out) const;
    int Get(string&out) const;
    int Get(BML::Vec2&out) const;
    int Get(BML::VxRect&out) const;
    int Get(BML::Vec3&out) const;
    int Get(BML::ObjectRef&out) const;
    int Get(const BML::Guid&in, int&out) const;
    int Get(const BML::Guid&in, uint&out) const;
    int Get(const BML::Guid&in, float&out) const;
    int Get(const BML::Guid&in, string&out) const;
    int Get(const BML::Guid&in, BML::ObjectRef&out) const;
    int Set(int) const;
    int Set(bool) const;
    int Set(float) const;
    int Set(const string&in) const;
    int Set(const BML::Vec2&in) const;
    int Set(const BML::VxRect&in) const;
    int Set(const BML::Vec3&in) const;
    int Set(const BML::ObjectRef&in) const;
    int Set(const BML::Value&in) const;
}
class OutputRef {
    OutputRef();
    OutputRef(const BML::OutputRef&in);
    BML::OutputRef& opAssign(const BML::OutputRef&in);
    bool IsValid() const;
    int Error() const;
    int Get(BML::ObjectRef[]@&out) const;
    int Get(int&out) const;
    int Get(bool&out) const;
    int Get(float&out) const;
    int Get(string&out) const;
    int Get(BML::Vec2&out) const;
    int Get(BML::VxRect&out) const;
    int Get(BML::Vec3&out) const;
    int Get(BML::ObjectRef&out) const;
    int Get(const BML::Guid&in, int&out) const;
    int Get(const BML::Guid&in, uint&out) const;
    int Get(const BML::Guid&in, float&out) const;
    int Get(const BML::Guid&in, string&out) const;
    int Get(const BML::Guid&in, BML::ObjectRef&out) const;
}
class LocalRef {
    LocalRef();
    LocalRef(const BML::LocalRef&in);
    BML::LocalRef& opAssign(const BML::LocalRef&in);
    bool IsValid() const;
    int Error() const;
    int Get(int&out) const;
    int Get(bool&out) const;
    int Get(float&out) const;
    int Get(string&out) const;
    int Get(BML::Vec2&out) const;
    int Get(BML::VxRect&out) const;
    int Get(BML::Vec3&out) const;
    int Get(BML::ObjectRef&out) const;
    int Get(const BML::Guid&in, int&out) const;
    int Get(const BML::Guid&in, uint&out) const;
    int Get(const BML::Guid&in, float&out) const;
    int Get(const BML::Guid&in, string&out) const;
    int Get(const BML::Guid&in, BML::ObjectRef&out) const;
    int Set(int) const;
    int Set(bool) const;
    int Set(float) const;
    int Set(const string&in) const;
    int Set(const BML::Vec2&in) const;
    int Set(const BML::VxRect&in) const;
    int Set(const BML::Vec3&in) const;
    int Set(const BML::ObjectRef&in) const;
    int Set(const BML::Value&in) const;
}
class TargetRef {
    TargetRef();
    TargetRef(const BML::TargetRef&in);
    BML::TargetRef& opAssign(const BML::TargetRef&in);
    bool IsValid() const;
    int Error() const;
    int Get(BML::ObjectRef&out) const;
    int Set(const BML::ObjectRef&in) const;
}
class InstanceRef {
    InstanceRef();
    InstanceRef(const BML::InstanceRef&in);
    BML::InstanceRef& opAssign(const BML::InstanceRef&in);
    bool IsValid() const;
    int Close() const;
    BML::TargetRef Target() const;
    int Activate(uint input = 0) const;
    BML::SignalRef In(uint) const;
    BML::SignalRef Out(uint) const;
    BML::InputRef Pin(uint) const;
    BML::OutputRef Pout(uint) const;
    BML::LocalRef Local(uint) const;
    int Activate(const string&in input) const;
    BML::SignalRef In(const string&in) const;
    BML::SignalRef Out(const string&in) const;
    BML::InputRef Pin(const string&in) const;
    BML::OutputRef Pout(const string&in) const;
    BML::LocalRef Local(const string&in) const;
    int OnOutput(BML::Observer@ fn) const;
    int OnOutput(BML::Observer@ fn, BML::EventHandle@&out) const;
    int OnOutput(BML::InstanceObserver@ fn) const;
    int OnOutput(BML::InstanceObserver@ fn, BML::EventHandle@&out) const;
    int OnOutput(BML::InstanceSubscriptionObserver@ fn) const;
    int OnOutput(BML::InstanceSubscriptionObserver@ fn, BML::EventHandle@&out) const;
    int Lock(BML::Instance@&out) const;
}
class Text2DOptions {
    Text2DOptions();
    Text2DOptions(const BML::Text2DOptions&in);
    int FontIndex;
    int Alignment;
    int Flags;
    BML::VxRect Margin;
    BML::Vec2 Offset;
    BML::Vec2 ParagraphIndentation;
    BML::ObjectRef BackgroundMaterial;
    BML::ObjectRef CaretMaterial;
    float CaretSize;
    BML::Text2DOptions& opAssign(const BML::Text2DOptions&in);
    string get_Text() const property;
    void set_Text(const string&in) property;
}
class Patch {
    bool IsValid() const;
    int Close();
    int SetEnabled(bool);
    int Replace(BML::Edit@ edit);
    int Replace(const BML::Edit@[]&in edits);
    int Resolve(const BML::Node&in, BML::NodeRef&out) const;
    int Resolve(const BML::Port&in, BML::PortRef&out) const;
}
class HookContext {
    float DeltaTime() const;
    BML::NodeRef Node() const;
    bool IsInputActive(uint) const;
    bool IsSkipped() const;
    int Skip();
    int ActivateOutput(uint);
    int ActivateAllOutputs();
}
class Script {
    bool IsValid() const;
    int Activate();
    int Deactivate();
    int Restart();
    int Inspect(BML::GraphSnapshot&out, BML::View mode = BML::Logical) const;
    int Close();
}
class Instance {
    bool IsValid() const;
    int Close() const;
    BML::TargetRef Target() const;
    int Activate(uint input = 0) const;
    BML::SignalRef In(uint) const;
    BML::SignalRef Out(uint) const;
    BML::InputRef Pin(uint) const;
    BML::OutputRef Pout(uint) const;
    BML::LocalRef Local(uint) const;
    int Activate(const string&in input) const;
    BML::SignalRef In(const string&in) const;
    BML::SignalRef Out(const string&in) const;
    BML::InputRef Pin(const string&in) const;
    BML::OutputRef Pout(const string&in) const;
    BML::LocalRef Local(const string&in) const;
    int OnOutput(BML::Observer@ fn) const;
    int OnOutput(BML::Observer@ fn, BML::EventHandle@&out) const;
    int OnOutput(BML::InstanceObserver@ fn) const;
    int OnOutput(BML::InstanceObserver@ fn, BML::EventHandle@&out) const;
    int OnOutput(BML::InstanceSubscriptionObserver@ fn) const;
    int OnOutput(BML::InstanceSubscriptionObserver@ fn, BML::EventHandle@&out) const;
    BML::InstanceRef Ref() const;
}
class Task {
    BML::TaskState State() const;
    bool IsFinished() const;
    int Cancel() const;
    int GetResult(BML::Outputs&out) const;
    int OnOutput(BML::Observer@ fn) const;
    int OnOutput(BML::Observer@ fn, BML::EventHandle@&out) const;
    int OnOutput(BML::TaskObserver@ fn) const;
    int OnOutput(BML::TaskObserver@ fn, BML::EventHandle@&out) const;
    int OnOutput(BML::TaskSubscriptionObserver@ fn) const;
    int OnOutput(BML::TaskSubscriptionObserver@ fn, BML::EventHandle@&out) const;
}
class FloatTask {
    BML::TaskState State() const;
    bool IsFinished() const;
    int Cancel() const;
    int GetResult(float&out) const;
    int OnOutput(BML::Observer@ fn) const;
    int OnOutput(BML::Observer@ fn, BML::EventHandle@&out) const;
    int OnOutput(BML::TaskObserver@ fn) const;
    int OnOutput(BML::TaskObserver@ fn, BML::EventHandle@&out) const;
    int OnOutput(BML::TaskSubscriptionObserver@ fn) const;
    int OnOutput(BML::TaskSubscriptionObserver@ fn, BML::EventHandle@&out) const;
}
class VoidTask {
    BML::TaskState State() const;
    bool IsFinished() const;
    int Cancel() const;
    int GetResult() const;
    int OnOutput(BML::Observer@ fn) const;
    int OnOutput(BML::Observer@ fn, BML::EventHandle@&out) const;
    int OnOutput(BML::TaskObserver@ fn) const;
    int OnOutput(BML::TaskObserver@ fn, BML::EventHandle@&out) const;
    int OnOutput(BML::TaskSubscriptionObserver@ fn) const;
    int OnOutput(BML::TaskSubscriptionObserver@ fn, BML::EventHandle@&out) const;
}
class EventHandle {
    bool IsValid() const;
    int Cancel();
}
class Shape {
    Shape();
    Shape(const BML::Shape&in);
    BML::Shape& opAssign(const BML::Shape&in);
}
class PhysicsOptions {
    PhysicsOptions();
    PhysicsOptions(const BML::PhysicsOptions&in);
    float Friction;
    float Elasticity;
    float Mass;
    float LinearDamping;
    float RotationalDamping;
    bool Fixed;
    bool StartFrozen;
    bool EnableCollision;
    bool CalculateMassCenter;
    BML::Vec3 MassCenter;
    BML::Vec3 Center;
    BML::PhysicsOptions& opAssign(const BML::PhysicsOptions&in);
    string get_CollisionGroup() const property;
    void set_CollisionGroup(const string&in) property;
    string get_CollisionSurface() const property;
    void set_CollisionSurface(const string&in) property;
}
class ForceOptions {
    ForceOptions();
    ForceOptions(const BML::ForceOptions&in);
    BML::Vec3 Position;
    BML::Vec3 Direction;
    BML::ObjectRef PositionReference;
    BML::ObjectRef DirectionReference;
    float Magnitude;
    BML::ForceOptions& opAssign(const BML::ForceOptions&in);
}
class ImpulseOptions {
    ImpulseOptions();
    ImpulseOptions(const BML::ImpulseOptions&in);
    BML::Vec3 Position;
    BML::Vec3 Direction;
    BML::ObjectRef PositionReference;
    BML::ObjectRef DirectionReference;
    float Magnitude;
    BML::ObjectRef Target;
    bool DirectionAsPoint;
    bool ConstantForce;
    BML::ImpulseOptions& opAssign(const BML::ImpulseOptions&in);
}
class LoadOptions {
    LoadOptions();
    LoadOptions(const BML::LoadOptions&in);
    int FilterClass;
    bool AddToScene;
    bool ReuseMeshes;
    bool ReuseMaterials;
    bool Dynamic;
    bool Rename;
    BML::LoadOptions& opAssign(const BML::LoadOptions&in);
    string get_File() const property;
    void set_File(const string&in) property;
    string get_MasterName() const property;
    void set_MasterName(const string&in) property;
}
class LoadResult {
    LoadResult();
    LoadResult(const BML::LoadResult&in);
    BML::LoadResult& opAssign(const BML::LoadResult&in);
    BML::ObjectRef get_MainObject() const property;
    BML::ObjectRef[]@ get_Objects() const property;
}
class LoadBehavior {
    LoadBehavior();
    LoadBehavior(const BML::LoadBehavior&in);
    BML::LoadBehavior& opAssign(const BML::LoadBehavior&in);
    BML::Behavior opImplConv() const;
}
class LoadTask {
    BML::TaskState State() const;
    bool IsFinished() const;
    int Cancel() const;
    int GetResult(BML::LoadResult&out) const;
    int OnOutput(BML::Observer@ fn) const;
    int OnOutput(BML::Observer@ fn, BML::EventHandle@&out) const;
    int OnOutput(BML::TaskObserver@ fn) const;
    int OnOutput(BML::TaskObserver@ fn, BML::EventHandle@&out) const;
    int OnOutput(BML::TaskSubscriptionObserver@ fn) const;
    int OnOutput(BML::TaskSubscriptionObserver@ fn, BML::EventHandle@&out) const;
}
string GetVersion();
int GetVersionMajor();
int GetVersionMinor();
int GetVersionPatch();
string GetErrorString(int errorCode);
string GetGameEventName(GameEvent event);
bool BorrowCurrentContext(ModContext&out context);
bool DataShareSetString(const string&in key, const string&in value, const string&in name = "BML");
string DataShareGetString(const string&in key, const string&in defaultValue = "", const string&in name = "BML");
bool DataShareSetBool(const string&in key, bool value, const string&in name = "BML");
bool DataShareGetBool(const string&in key, bool defaultValue = false, const string&in name = "BML");
bool DataShareSetInt(const string&in key, int value, const string&in name = "BML");
int DataShareGetInt(const string&in key, int defaultValue = 0, const string&in name = "BML");
bool DataShareSetFloat(const string&in key, float value, const string&in name = "BML");
float DataShareGetFloat(const string&in key, float defaultValue = 0.0f, const string&in name = "BML");
bool DataShareHas(const string&in key, const string&in name = "BML");
void DataShareRemove(const string&in key, const string&in name = "BML");
int DataShareSizeOf(const string&in key, const string&in name = "BML");
const int ERROR_OK;
const int ERROR_FAIL;
const int ERROR_FROZEN;
const int ERROR_NOT_FOUND;
const int ERROR_NOT_IMPLEMENTED;
const int ERROR_OUT_OF_MEMORY;
const int ERROR_INVALID_PARAMETER;
const int ERROR_ACCESS_DENIED;
const int ERROR_TIMEOUT;
const int ERROR_BUSY;
const int ERROR_ALREADY_EXISTS;
const int ERROR_INVALID_HANDLE;
const int ERROR_WOULD_BLOCK;
const int ERROR_CANCELLED;
const int ERROR_WRONG_THREAD;
const int ERROR_MALFORMED_MESSAGE;
const int ERROR_TYPE_MISMATCH;
const int ERROR_VERSION_MISMATCH;
const int ERROR_IMC_ENDPOINT_NOT_FOUND;
const int ERROR_IMC_HANDLE_STALE;
const int ERROR_IMC_UNSUPPORTED;
const int ERROR_IMC_API_MISMATCH;
const int ERROR_IMC_PROVIDER_UNLOADED;
const int ERROR_UNAVAILABLE;
const int ERROR_OBJECT_INVALID;
const int ERROR_BUFFER_TOO_SMALL;
const int ERROR_IMC_SCHEMA_MISMATCH;
const int ERROR_IMC_TARGET_EXECUTION_FAILED;
const int ERROR_AMBIGUOUS;
const int ERROR_REQUIRES_CONTINUATION;
const int ERROR_INVALID_OWNER;
const int ERROR_INVALID_TARGET;
const int ERROR_NOT_READY;
const int ERROR_ROLLBACK_CONFLICT;

namespace BB {
BML::FloatBehavior PerSecond(float rate);
BML::VoidBehavior WakeUp(BML::ObjectRef);
BML::VoidBehavior SendMessage(const string&in, const BML::ObjectRef&in);
BML::Shape Sphere(float);
BML::Shape Convex(BML::ObjectRef);
BML::Shape Concave(BML::ObjectRef);
BML::VoidBehavior Physicalize(const BML::ObjectRef&in, BML::Shape);
BML::VoidBehavior Physicalize(BML::ObjectRef, BML::Shape, const BML::PhysicsOptions&in);
BML::VoidBehavior Unphysicalize(BML::ObjectRef);
BML::VoidBehavior PhysicsImpulse(const BML::ImpulseOptions&in);
BML::VoidBehavior SetForce(BML::ObjectRef, const BML::ForceOptions&in);
BML::VoidBehavior ClearForce(BML::ObjectRef);
BML::LoadBehavior LoadObject(const string&in);
BML::LoadBehavior LoadObject(const string&in, const string&in);
BML::LoadBehavior LoadObject(const BML::LoadOptions&in);
}

namespace CK {
bool IsValid(CKObject@ object);
int GetId(CKObject@ object);
string GetName(CKObject@ object);
int GetClassId(CKObject@ object);
bool IsVisible(CKObject@ object);
bool IsDynamic(CKObject@ object);
int GetPriority(CKBeObject@ object);
int GetScriptCount(CKBeObject@ object);
int GetAttributeCount(CKBeObject@ object);
void SetIC(CKBeObject@ object, bool hierarchy = false);
void RestoreIC(CKBeObject@ object, bool hierarchy = false);
void Show(CKBeObject@ object, CK_OBJECT_SHOWOPTION show = CKSHOW, bool hierarchy = false);
VxVector GetPosition(CK3dEntity@ entity);
void SetPosition(CK3dEntity@ entity, const VxVector&in position);
VxVector GetScale(CK3dEntity@ entity, bool local = true);
void SetScale(CK3dEntity@ entity, const VxVector&in scale, bool local = true);
int GetChildCount(CK3dEntity@ entity);
CK3dEntity@ BorrowChild(CK3dEntity@ entity, int index);
CK3dEntity@ BorrowParent(CK3dEntity@ entity);
int GetRowCount(CKDataArray@ array);
int GetColumnCount(CKDataArray@ array);
string GetColumnName(CKDataArray@ array, int column);
int FindColumn(CKDataArray@ array, const string&in name);
string GetString(CKDataArray@ array, int row, int column, const string&in defaultValue = "");
bool GetBool(CKDataArray@ array, int row, int column, bool defaultValue = false);
int GetInt(CKDataArray@ array, int row, int column, int defaultValue = 0);
float GetFloat(CKDataArray@ array, int row, int column, float defaultValue = 0.0f);
bool SetString(CKDataArray@ array, int row, int column, const string&in value);
bool SetBool(CKDataArray@ array, int row, int column, bool value);
bool SetInt(CKDataArray@ array, int row, int column, int value);
bool SetFloat(CKDataArray@ array, int row, int column, float value);
BML::ObjectLoadResult@ LoadObject(const BML::ObjectLoadOptions&in options);
}

namespace Detail {
funcdef void ImcCompletion(int status, const ImcRecord&in record);
funcdef void ImcTopicCallback(int status, const ImcRecord&in record);
funcdef void ImcRpcHandler(const ImcRecord&in request, ImcReply&inout reply);
class ImcRecord {
    ImcRecord();
    int get_Status() const;
    bool Has(uint id) const;
    void WriteBool(uint id, bool value);
    void WriteInt(uint id, int value);
    void WriteFloat(uint id, float value);
    void WriteInt64(uint id, int64 value);
    void WriteUInt64(uint id, uint64 value);
    void WriteDouble(uint id, double value);
    void WriteString(uint id, const string&in value);
    void WriteBytes(uint id, const uint8[]&in values);
    void WriteObject(uint id, CKObject@ value);
    void WriteVec2(uint id, const BML::Vec2&in value);
    void WriteVec3(uint id, const BML::Vec3&in value);
    void WriteMat4(uint id, const BML::Mat4&in value);
    void WriteBoolArray(uint id, const bool[]&in values);
    void WriteIntArray(uint id, const int[]&in values);
    void WriteFloatArray(uint id, const float[]&in values);
    void WriteInt64Array(uint id, const int64[]&in values);
    void WriteUInt64Array(uint id, const uint64[]&in values);
    void WriteDoubleArray(uint id, const double[]&in values);
    void WriteStringArray(uint id, const string[]&in values);
    void WriteObjectArray(uint id, const CKObject@[]&in values);
    void WriteVec2Array(uint id, const array<BML::Vec2>&in values);
    void WriteVec3Array(uint id, const array<BML::Vec3>&in values);
    void WriteMat4Array(uint id, const array<BML::Mat4>&in values);
    int ReadBool(uint id, bool&out value) const;
    int ReadInt(uint id, int&out value) const;
    int ReadFloat(uint id, float&out value) const;
    int ReadInt64(uint id, int64&out value) const;
    int ReadUInt64(uint id, uint64&out value) const;
    int ReadDouble(uint id, double&out value) const;
    int ReadString(uint id, string&out value) const;
    int ReadBytes(uint id, uint8[]&out values) const;
    int ReadObject(uint id, CKObject@&out value) const;
    int ReadVec2(uint id, BML::Vec2&out value) const;
    int ReadVec3(uint id, BML::Vec3&out value) const;
    int ReadMat4(uint id, BML::Mat4&out value) const;
    int ReadBoolArray(uint id, bool[]&out values) const;
    int ReadIntArray(uint id, int[]&out values) const;
    int ReadFloatArray(uint id, float[]&out values) const;
    int ReadInt64Array(uint id, int64[]&out values) const;
    int ReadUInt64Array(uint id, uint64[]&out values) const;
    int ReadDoubleArray(uint id, double[]&out values) const;
    int ReadStringArray(uint id, string[]&out values) const;
    int ReadObjectArray(uint id, CKObject@[]&out values) const;
    int ReadVec2Array(uint id, array<BML::Vec2>&out values) const;
    int ReadVec3Array(uint id, array<BML::Vec3>&out values) const;
    int ReadMat4Array(uint id, array<BML::Mat4>&out values) const;
}
class ImcReply {
    void Complete(int status);
    void Complete(int status, const BML::Detail::ImcRecord&in record);
}
class ImcProviderRef {
    bool get_IsOpen() const;
    int get_Status() const;
    int _RegisterRpc(const string&in route, const string&in requestPayload, const string&in responsePayload, BML::Detail::ImcRpcHandler@ handler);
    int _UnregisterRpc(const string&in route);
    int _Publish(const string&in topic, const string&in payload, const BML::Detail::ImcRecord&in message, uint64&out delivered);
    int _GetSubscriberCount(const string&in topic, uint64&out count) const;
    int Close();
}
int IsImcRpcAvailable(const BML::ModContext&in ctx, const string&in route, bool&out available);
BML::ImcRequestRef@ CallImc(const BML::ModContext&in ctx, const string&in route, const string&in requestPayload, const string&in responsePayload, const ImcRecord&in request, ImcCompletion@ callback, uint timeoutMs = 5000);
BML::ImcSubscriptionRef@ SubscribeImc(const BML::ModContext&in ctx, const string&in topic, const string&in payload, ImcTopicCallback@ callback, uint capacity = 256);
int PublishImc(const BML::ModContext&in ctx, const string&in topic, const string&in payload, const ImcRecord&in message, uint64&out delivered);
int GetImcSubscriberCount(const BML::ModContext&in ctx, const string&in topic, uint64&out count);
ImcProviderRef@ OpenImcProvider(const BML::ModContext&in ctx);
}

namespace Gameplay {
class LevelState {
    LevelState();
    LevelState(const BML::Gameplay::LevelState&in);
    int Id;
    BML::Mat4 ResetMatrix;
    int Points;
    BML::Gameplay::LevelState& opAssign(const BML::Gameplay::LevelState&in);
    CKObject@ BorrowActiveBall() const;
}
class EnergyState {
    EnergyState();
    EnergyState(const BML::Gameplay::EnergyState&in);
    int Points;
    int Lives;
    int StartPoints;
    int StartLives;
    float TimeFactor;
    int LifeBonus;
    BML::Gameplay::EnergyState& opAssign(const BML::Gameplay::EnergyState&in);
}
class CatalogEntry {
    CatalogEntry();
    CatalogEntry(const BML::Gameplay::CatalogEntry&in);
    int Bonus;
    int Music;
    bool FileTruncated;
    bool StartBallTruncated;
    bool SkyTruncated;
    BML::Gameplay::CatalogEntry& opAssign(const BML::Gameplay::CatalogEntry&in);
    string get_File() const;
    string get_StartBall() const;
    string get_Sky() const;
}
class Checkpoint {
    Checkpoint();
    Checkpoint(const BML::Gameplay::Checkpoint&in);
    BML::Mat4 Matrix;
    BML::Gameplay::Checkpoint& opAssign(const BML::Gameplay::Checkpoint&in);
    CKObject@ BorrowObject() const;
}
class Resetpoint {
    Resetpoint();
    Resetpoint(const BML::Gameplay::Resetpoint&in);
    BML::Gameplay::Resetpoint& opAssign(const BML::Gameplay::Resetpoint&in);
    CKObject@ BorrowObject() const;
}
int ReadLevel(LevelState&out state);
int ReadEnergy(EnergyState&out state);
int ReadHighScore(int&out score);
int ReadCatalogCount(int&out count);
int ReadCatalogEntry(int index, CatalogEntry&out entry);
int ReadCheckpointCount(int&out count);
int ReadCheckpoint(int index, Checkpoint&out checkpoint);
int ReadResetpointCount(int&out count);
int ReadResetpoint(int index, Resetpoint&out resetpoint);
}

namespace Hook {
BML::HookBlockRef@ Create(CKBehavior@ ownerScript, BML::HookBlockCallback@ callback, const string&in name = "", int inputCount = 1, int outputCount = 1);
BML::HookBlockRef@ InsertAfter(CKBehavior@ ownerScript, CKBehavior@ source, BML::HookBlockCallback@ callback, const string&in name = "", int sourceOutput = 0, int targetInput = -1);
BML::HookBlockRef@ InsertBefore(CKBehavior@ ownerScript, CKBehavior@ target, BML::HookBlockCallback@ callback, const string&in name = "", int sourceOutput = -1, int targetInput = 0);
BML::HookBlockRef@ InsertBetween(CKBehavior@ ownerScript, CKBehavior@ source, CKBehavior@ target, BML::HookBlockCallback@ callback, const string&in name = "", int sourceOutput = 0, int targetInput = 0);
}

namespace Path {
bool Exists(const string&in path);
bool IsFile(const string&in path);
bool IsDirectory(const string&in path);
bool IsValid(const string&in path);
bool IsAbsolute(const string&in path);
bool IsRelative(const string&in path);
string Combine(const string&in left, const string&in right);
string Normalize(const string&in path);
string FileName(const string&in path);
string Extension(const string&in path);
string RemoveExtension(const string&in path);
}

namespace Physics {
bool PhysicalizeConvex(CK3dEntity@ target, const BML::PhysicalizeDefinition&in definition, CKMesh@ mesh = null);
bool PhysicalizeBall(CK3dEntity@ target, const BML::PhysicalizeDefinition&in definition, const VxVector&in center, float radius);
bool PhysicalizeConcave(CK3dEntity@ target, const BML::PhysicalizeDefinition&in definition, CKMesh@ mesh = null);
bool Unphysicalize(CK3dEntity@ target);
bool SetForce(CK3dEntity@ target, const VxVector&in position, CK3dEntity@ positionReference, const VxVector&in direction, CK3dEntity@ directionReference, float force);
bool ClearForce(CK3dEntity@ target);
bool Impulse(CK3dEntity@ target, const VxVector&in position, CK3dEntity@ positionReference, const VxVector&in direction, CK3dEntity@ directionReference, float impulse);
bool WakeUp(CK3dEntity@ target);
}

namespace Speedrun {
void SetTimerVisible(bool visible);
void StartTimer();
void PauseTimer();
void ResetTimer();
float GetElapsedTime();
}

namespace Text {
CKBehavior@ Create2DText(CKBehavior@ ownerScript, CK2dEntity@ target, const BML::Text2DDefinition&in definition);
CKBehavior@ Create2DText(CKBehavior@ ownerScript, CK2dEntity@ target, const BML::Text2DDefinition&in definition, CKMaterial@ backgroundMaterial, CKMaterial@ caretMaterial);
}

namespace Type {
const BML::Guid Float;
const BML::Guid Int;
const BML::Guid Bool;
const BML::Guid Object;
const BML::Guid ObjectArray;
const BML::Guid String;
const BML::Guid ClassId;
const BML::Guid Message;
const BML::Guid Key;
const BML::Guid Entity;
const BML::Guid Attribute;
const BML::Guid Time;
const BML::Guid Font;
const BML::Guid Alignment;
const BML::Guid TextFlags;
const BML::Guid Angle;
const BML::Guid Percentage;
const BML::Guid Rect;
const BML::Guid Vec2;
const BML::Guid Vec3;
}

namespace UI {
enum ButtonType {
    BUTTON_MAIN = 0,
    BUTTON_BACK = 1,
    BUTTON_OPTION = 2,
    BUTTON_LEVEL = 3,
    BUTTON_KEY = 4,
    BUTTON_SMALL = 5,
    BUTTON_LEFT = 6,
    BUTTON_RIGHT = 7,
    BUTTON_PLUS = 8,
    BUTTON_MINUS = 9,
}
void AddMessage(const string&in message);
void ClearMessages();
void OpenModsMenu();
void CloseModsMenu();
void OpenMapMenu();
void CloseMapMenu();
int GetHUDMode();
void SetHUDMode(int mode);
void ShowTitle(bool show);
void ShowFPS(bool show);
void SetCursorCoord(float x, float y);
float CoordToPixelX(float x);
float CoordToPixelY(float y);
float GetMenuPosX();
float GetMenuPosY();
float GetMenuSizeX();
float GetMenuSizeY();
int CalcPageCount(int totalCount, int pageSize);
bool CanPrevPage(int pageIndex);
bool CanNextPage(int pageIndex, int totalCount, int pageSize);
bool MainButton(const string&in label);
bool OkButton(const string&in label);
bool BackButton(const string&in label);
bool OptionButton(const string&in label);
bool LevelButton(const string&in label);
bool LevelButton(const string&in label, bool&inout selected);
bool SmallButton(const string&in label);
bool SmallButton(const string&in label, bool&inout selected);
bool LeftButton(const string&in label);
bool RightButton(const string&in label);
bool PlusButton(const string&in label);
bool MinusButton(const string&in label);
bool KeyButton(const string&in label, bool&inout toggled, int&inout keyChord);
void Title(const string&in text, float y = 0.13f, float scale = 1.5f);
void WrappedText(const string&in text, float width, float baseX = 0.0f, float scale = 1.0f);
bool NavLeft(float x = 0.36f, float y = 0.124f);
bool NavRight(float x = 0.6038f, float y = 0.124f);
bool NavBack(float x = 0.4031f, float y = 0.85f);
bool YesNoButton(const string&in label, bool&inout value);
bool RadioButtonText(const string&in label, int&inout currentItem, const string&in items);
bool InputTextButton(const string&in label, string&inout value, int maxLength = 256);
bool InputIntButton(const string&in label, int&inout value, int step = 1, int stepFast = 100);
bool InputFloatButton(const string&in label, float&inout value, float step = 0.0f, float stepFast = 0.0f);
bool ColorButton(const string&in label, ImVec4&inout color);
bool SearchBar(string&inout text, float x = 0.4f, float y = 0.18f, float width = 0.2f);
void PlayMenuClickSound();
int CKKeyToImGuiKey(CKKEYBOARD key);
CKKEYBOARD ImGuiKeyToCKKey(int key);
string KeyChordToString(int keyChord);
bool SetKeyChordFromIO(int&inout keyChord);
float GetButtonSizeX(ButtonType type);
float GetButtonSizeY(ButtonType type);
float GetButtonIndent(ButtonType type);
float GetButtonSizeCoordX(ButtonType type);
float GetButtonSizeCoordY(ButtonType type);
float GetButtonIndentCoord(ButtonType type);
}

namespace Value {
BML::Value As(const BML::Guid&in, int);
BML::Value As(const BML::Guid&in, bool);
BML::Value As(const BML::Guid&in, float);
BML::Value As(const BML::Guid&in, const string&in);
BML::Value As(const BML::Guid&in, const BML::Vec2&in);
BML::Value As(const BML::Guid&in, const BML::VxRect&in);
BML::Value As(const BML::Guid&in, const BML::Vec3&in);
BML::Value As(const BML::Guid&in, const BML::ObjectRef&in);
BML::Value As(const BML::Guid&in, uint);
}

} // namespace BML
