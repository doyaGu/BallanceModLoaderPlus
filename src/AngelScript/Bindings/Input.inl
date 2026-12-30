static bool BMLAS_InputHookIsValid(InputHook *input) { return BML::ScriptFacadeAccess::IsInputValid(input); }
static void BMLAS_InputHookEnableKeyboardRepetition(InputHook *input, bool enable) {
    BML::ScriptFacadeAccess::EnableKeyboardRepetition(input, enable);
}
static bool BMLAS_InputHookIsKeyboardRepetitionEnabled(InputHook *input) { return BML::ScriptFacadeAccess::IsKeyboardRepetitionEnabled(input); }
static bool BMLAS_InputHookIsKeyboardAttached(InputHook *input) { return BML::ScriptFacadeAccess::IsKeyboardAttached(input); }
static bool BMLAS_InputHookIsMouseAttached(InputHook *input) { return BML::ScriptFacadeAccess::IsMouseAttached(input); }
static bool BMLAS_InputHookIsJoystickAttached(InputHook *input, int joystick) { return BML::ScriptFacadeAccess::IsJoystickAttached(input, joystick); }
static bool BMLAS_InputHookIsKeyDown(InputHook *input, CKKEYBOARD key) { return BML::ScriptFacadeAccess::IsKeyDown(input, key); }
static bool BMLAS_InputHookIsKeyDownWithStamp(InputHook *input, CKKEYBOARD key, unsigned int &stamp) { return BML::ScriptFacadeAccess::IsKeyDown(input, key, stamp); }
static bool BMLAS_InputHookIsKeyUp(InputHook *input, CKKEYBOARD key) { return BML::ScriptFacadeAccess::IsKeyUp(input, key); }
static bool BMLAS_InputHookIsKeyPressed(InputHook *input, CKKEYBOARD key) { return BML::ScriptFacadeAccess::IsKeyPressed(input, key); }
static bool BMLAS_InputHookIsKeyReleased(InputHook *input, CKKEYBOARD key) { return BML::ScriptFacadeAccess::IsKeyReleased(input, key); }
static bool BMLAS_InputHookIsKeyToggled(InputHook *input, CKKEYBOARD key) { return BML::ScriptFacadeAccess::IsKeyToggled(input, key); }
static bool BMLAS_InputHookIsKeyToggledWithStamp(InputHook *input, CKKEYBOARD key, unsigned int &stamp) { return BML::ScriptFacadeAccess::IsKeyToggled(input, key, stamp); }
static std::string BMLAS_InputHookGetKeyName(InputHook *input, CKKEYBOARD key) {
    return BML::ScriptFacadeAccess::GetKeyName(input, key);
}
static int BMLAS_InputHookGetKeyFromName(InputHook *input, const std::string &name) {
    return BML::ScriptFacadeAccess::GetKeyFromName(input, name);
}
static int BMLAS_InputHookGetKeyboardState(InputHook *input, CKKEYBOARD key) { return BML::ScriptFacadeAccess::GetKeyboardState(input, key); }
static bool BMLAS_InputHookIsKeyboardStateDown(InputHook *input, CKKEYBOARD key) { return BML::ScriptFacadeAccess::IsKeyboardStateDown(input, key); }
static int BMLAS_InputHookGetNumberOfKeyInBuffer(InputHook *input) { return BML::ScriptFacadeAccess::GetNumberOfKeyInBuffer(input); }
static int BMLAS_InputHookGetKeyFromBuffer(InputHook *input, int index, CKKEYBOARD &key, unsigned int &timestamp) {
    return BML::ScriptFacadeAccess::GetKeyFromBuffer(input, index, key, timestamp);
}
static bool BMLAS_InputHookIsMouseButtonDown(InputHook *input, CK_MOUSEBUTTON button) { return BML::ScriptFacadeAccess::IsMouseButtonDown(input, button); }
static bool BMLAS_InputHookIsMouseClicked(InputHook *input, CK_MOUSEBUTTON button) { return BML::ScriptFacadeAccess::IsMouseClicked(input, button); }
static bool BMLAS_InputHookIsMouseToggled(InputHook *input, CK_MOUSEBUTTON button) { return BML::ScriptFacadeAccess::IsMouseToggled(input, button); }
static int BMLAS_InputHookGetMouseButtonState(InputHook *input, CK_MOUSEBUTTON button) { return BML::ScriptFacadeAccess::GetMouseButtonState(input, button); }
static Vx2DVector BMLAS_InputHookGetMousePosition(InputHook *input, bool absolute) {
    return BML::ScriptFacadeAccess::GetMousePosition(input, absolute);
}
static Vx2DVector BMLAS_InputHookGetLastMousePosition(InputHook *input) {
    return BML::ScriptFacadeAccess::GetLastMousePosition(input);
}
static VxVector BMLAS_InputHookGetMouseRelativePosition(InputHook *input) {
    return BML::ScriptFacadeAccess::GetMouseRelativePosition(input);
}
static VxVector BMLAS_InputHookGetJoystickPosition(InputHook *input, int joystick) {
    return BML::ScriptFacadeAccess::GetJoystickPosition(input, joystick);
}
static VxVector BMLAS_InputHookGetJoystickRotation(InputHook *input, int joystick) {
    return BML::ScriptFacadeAccess::GetJoystickRotation(input, joystick);
}
static Vx2DVector BMLAS_InputHookGetJoystickSliders(InputHook *input, int joystick) {
    return BML::ScriptFacadeAccess::GetJoystickSliders(input, joystick);
}
static float BMLAS_InputHookGetJoystickPointOfViewAngle(InputHook *input, int joystick) {
    return BML::ScriptFacadeAccess::GetJoystickPointOfViewAngle(input, joystick);
}
static unsigned int BMLAS_InputHookGetJoystickButtonsState(InputHook *input, int joystick) {
    return BML::ScriptFacadeAccess::GetJoystickButtonsState(input, joystick);
}
static bool BMLAS_InputHookIsJoystickButtonDown(InputHook *input, int joystick, int button) {
    return BML::ScriptFacadeAccess::IsJoystickButtonDown(input, joystick, button);
}
static void BMLAS_InputHookPause(InputHook *input, bool pause) {
    BML::ScriptFacadeAccess::PauseInput(input, pause);
}
static void BMLAS_InputHookShowCursor(InputHook *input, bool show) {
    BML::ScriptFacadeAccess::ShowCursor(input, show);
}
static bool BMLAS_InputHookGetCursorVisibility(InputHook *input) { return BML::ScriptFacadeAccess::GetCursorVisibility(input); }
static int BMLAS_InputHookGetSystemCursor(InputHook *input) { return BML::ScriptFacadeAccess::GetSystemCursor(input); }
static void BMLAS_InputHookSetSystemCursor(InputHook *input, int cursor) {
    BML::ScriptFacadeAccess::SetSystemCursor(input, cursor);
}
static bool BMLAS_InputHookIsBlock(InputHook *input) { return BML::ScriptFacadeAccess::IsBlock(input); }
static void BMLAS_InputHookSetBlock(InputHook *input, bool block) {
    BML::ScriptFacadeAccess::SetBlock(input, block);
}
static int BMLAS_InputHookIsBlocked(InputHook *input, int device) { return BML::ScriptFacadeAccess::IsBlocked(input, device); }
static void BMLAS_InputHookBlock(InputHook *input, int device) {
    BML::ScriptFacadeAccess::Block(input, device);
}
static void BMLAS_InputHookUnblock(InputHook *input, int device) {
    BML::ScriptFacadeAccess::Unblock(input, device);
}
static uint64_t BMLAS_InputHookAcquireBlock(InputHook *input, unsigned int mask) {
    return BML::ScriptFacadeAccess::AcquireBlock(input, mask);
}
static void BMLAS_InputHookReleaseBlock(InputHook *input, uint64_t token) {
    BML::ScriptFacadeAccess::ReleaseBlock(input, token);
}

static const ScriptFunction kInputHookMethods[] = {
    {"bool get_IsValid() const", asFUNCTION(BMLAS_InputHookIsValid), asCALL_CDECL_OBJFIRST},
    {"bool IsValid() const", asFUNCTION(BMLAS_InputHookIsValid), asCALL_CDECL_OBJFIRST},
    {"void EnableKeyboardRepetition(bool enable = true) const", asFUNCTION(BMLAS_InputHookEnableKeyboardRepetition), asCALL_CDECL_OBJFIRST},
    {"bool IsKeyboardRepetitionEnabled() const", asFUNCTION(BMLAS_InputHookIsKeyboardRepetitionEnabled), asCALL_CDECL_OBJFIRST},
    {"bool IsKeyboardAttached() const", asFUNCTION(BMLAS_InputHookIsKeyboardAttached), asCALL_CDECL_OBJFIRST},
    {"bool IsMouseAttached() const", asFUNCTION(BMLAS_InputHookIsMouseAttached), asCALL_CDECL_OBJFIRST},
    {"bool IsJoystickAttached(int joystick) const", asFUNCTION(BMLAS_InputHookIsJoystickAttached), asCALL_CDECL_OBJFIRST},
    {"bool IsKeyDown(CKKEYBOARD key) const", asFUNCTION(BMLAS_InputHookIsKeyDown), asCALL_CDECL_OBJFIRST},
    {"bool IsKeyDown(CKKEYBOARD key, uint &out stamp) const", asFUNCTION(BMLAS_InputHookIsKeyDownWithStamp), asCALL_CDECL_OBJFIRST},
    {"bool IsKeyUp(CKKEYBOARD key) const", asFUNCTION(BMLAS_InputHookIsKeyUp), asCALL_CDECL_OBJFIRST},
    {"bool IsKeyPressed(CKKEYBOARD key) const", asFUNCTION(BMLAS_InputHookIsKeyPressed), asCALL_CDECL_OBJFIRST},
    {"bool IsKeyReleased(CKKEYBOARD key) const", asFUNCTION(BMLAS_InputHookIsKeyReleased), asCALL_CDECL_OBJFIRST},
    {"bool IsKeyToggled(CKKEYBOARD key) const", asFUNCTION(BMLAS_InputHookIsKeyToggled), asCALL_CDECL_OBJFIRST},
    {"bool IsKeyToggled(CKKEYBOARD key, uint &out stamp) const", asFUNCTION(BMLAS_InputHookIsKeyToggledWithStamp), asCALL_CDECL_OBJFIRST},
    {"string GetKeyName(CKKEYBOARD key) const", BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&BMLAS_InputHookGetKeyName), asCALL_GENERIC},
    {"int GetKeyFromName(const string &in name) const", BML_AS_GENERIC_OBJECT_FIRST_FUNCTION(&BMLAS_InputHookGetKeyFromName), asCALL_GENERIC},
    {"int GetKeyboardState(CKKEYBOARD key) const", asFUNCTION(BMLAS_InputHookGetKeyboardState), asCALL_CDECL_OBJFIRST},
    {"bool IsKeyboardStateDown(CKKEYBOARD key) const", asFUNCTION(BMLAS_InputHookIsKeyboardStateDown), asCALL_CDECL_OBJFIRST},
    {"int GetNumberOfKeyInBuffer() const", asFUNCTION(BMLAS_InputHookGetNumberOfKeyInBuffer), asCALL_CDECL_OBJFIRST},
    {"int GetKeyFromBuffer(int index, CKKEYBOARD &out key, uint &out timestamp) const", asFUNCTION(BMLAS_InputHookGetKeyFromBuffer), asCALL_CDECL_OBJFIRST},
    {"bool IsMouseButtonDown(CK_MOUSEBUTTON button) const", asFUNCTION(BMLAS_InputHookIsMouseButtonDown), asCALL_CDECL_OBJFIRST},
    {"bool IsMouseClicked(CK_MOUSEBUTTON button) const", asFUNCTION(BMLAS_InputHookIsMouseClicked), asCALL_CDECL_OBJFIRST},
    {"bool IsMouseToggled(CK_MOUSEBUTTON button) const", asFUNCTION(BMLAS_InputHookIsMouseToggled), asCALL_CDECL_OBJFIRST},
    {"int GetMouseButtonState(CK_MOUSEBUTTON button) const", asFUNCTION(BMLAS_InputHookGetMouseButtonState), asCALL_CDECL_OBJFIRST},
    {"Vx2DVector GetMousePosition(bool absolute = true) const", asFUNCTION(BMLAS_InputHookGetMousePosition), asCALL_CDECL_OBJFIRST},
    {"Vx2DVector GetLastMousePosition() const", asFUNCTION(BMLAS_InputHookGetLastMousePosition), asCALL_CDECL_OBJFIRST},
    {"VxVector GetMouseRelativePosition() const", asFUNCTION(BMLAS_InputHookGetMouseRelativePosition), asCALL_CDECL_OBJFIRST},
    {"VxVector GetJoystickPosition(int joystick) const", asFUNCTION(BMLAS_InputHookGetJoystickPosition), asCALL_CDECL_OBJFIRST},
    {"VxVector GetJoystickRotation(int joystick) const", asFUNCTION(BMLAS_InputHookGetJoystickRotation), asCALL_CDECL_OBJFIRST},
    {"Vx2DVector GetJoystickSliders(int joystick) const", asFUNCTION(BMLAS_InputHookGetJoystickSliders), asCALL_CDECL_OBJFIRST},
    {"float GetJoystickPointOfViewAngle(int joystick) const", asFUNCTION(BMLAS_InputHookGetJoystickPointOfViewAngle), asCALL_CDECL_OBJFIRST},
    {"uint GetJoystickButtonsState(int joystick) const", asFUNCTION(BMLAS_InputHookGetJoystickButtonsState), asCALL_CDECL_OBJFIRST},
    {"bool IsJoystickButtonDown(int joystick, int button) const", asFUNCTION(BMLAS_InputHookIsJoystickButtonDown), asCALL_CDECL_OBJFIRST},
    {"void Pause(bool pause) const", asFUNCTION(BMLAS_InputHookPause), asCALL_CDECL_OBJFIRST},
    {"void ShowCursor(bool show) const", asFUNCTION(BMLAS_InputHookShowCursor), asCALL_CDECL_OBJFIRST},
    {"bool GetCursorVisibility() const", asFUNCTION(BMLAS_InputHookGetCursorVisibility), asCALL_CDECL_OBJFIRST},
    {"int GetSystemCursor() const", asFUNCTION(BMLAS_InputHookGetSystemCursor), asCALL_CDECL_OBJFIRST},
    {"void SetSystemCursor(int cursor) const", asFUNCTION(BMLAS_InputHookSetSystemCursor), asCALL_CDECL_OBJFIRST},
    {"bool IsBlock() const", asFUNCTION(BMLAS_InputHookIsBlock), asCALL_CDECL_OBJFIRST},
    {"void SetBlock(bool block) const", asFUNCTION(BMLAS_InputHookSetBlock), asCALL_CDECL_OBJFIRST},
    {"int IsBlocked(InputDevice device) const", asFUNCTION(BMLAS_InputHookIsBlocked), asCALL_CDECL_OBJFIRST},
    {"void Block(InputDevice device) const", asFUNCTION(BMLAS_InputHookBlock), asCALL_CDECL_OBJFIRST},
    {"void Unblock(InputDevice device) const", asFUNCTION(BMLAS_InputHookUnblock), asCALL_CDECL_OBJFIRST},
    {"uint64 AcquireBlock(uint mask) const", asFUNCTION(BMLAS_InputHookAcquireBlock), asCALL_CDECL_OBJFIRST},
    {"void ReleaseBlock(uint64 token) const", asFUNCTION(BMLAS_InputHookReleaseBlock), asCALL_CDECL_OBJFIRST},
};
