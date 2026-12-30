void BMLAS_UI_AddMessage(const std::string &message) {
    ModContext *ctx = nullptr;
    if (RequireLoadedContext(ctx))
        ctx->SendIngameMessage(message.c_str());
}

void BMLAS_UI_ClearMessages() {
    ModContext *ctx = nullptr;
    if (RequireLoadedContext(ctx))
        ctx->ClearIngameMessages();
}

void BMLAS_UI_OpenModsMenu() {
    ModContext *ctx = nullptr;
    if (RequireLoadedContext(ctx))
        ctx->OpenModsMenu();
}

void BMLAS_UI_CloseModsMenu() {
    ModContext *ctx = nullptr;
    if (RequireLoadedContext(ctx))
        ctx->CloseModsMenu();
}

void BMLAS_UI_OpenMapMenu() {
    ModContext *ctx = nullptr;
    if (RequireLoadedContext(ctx))
        ctx->OpenMapMenu();
}

void BMLAS_UI_CloseMapMenu() {
    ModContext *ctx = nullptr;
    if (RequireLoadedContext(ctx))
        ctx->CloseMapMenu();
}

int BMLAS_UI_GetHUDMode() {
    ModContext *ctx = nullptr;
    return RequireLoadedContext(ctx) ? ctx->GetHUD() : 0;
}

void BMLAS_UI_SetHUDMode(int mode) {
    ModContext *ctx = nullptr;
    if (RequireLoadedContext(ctx))
        ctx->SetHUD(mode);
}

void BMLAS_UI_ShowTitle(bool show) {
    ModContext *ctx = nullptr;
    if (RequireLoadedContext(ctx))
        ctx->ShowTitle(show);
}

void BMLAS_UI_ShowFPS(bool show) {
    ModContext *ctx = nullptr;
    if (RequireLoadedContext(ctx))
        ctx->ShowFPS(show);
}

void BMLAS_Speedrun_SetTimerVisible(bool visible) {
    ModContext *ctx = nullptr;
    if (RequireLoadedContext(ctx))
        ctx->ShowSRTimer(visible);
}

void BMLAS_Speedrun_StartTimer() {
    ModContext *ctx = nullptr;
    if (RequireLoadedContext(ctx))
        ctx->StartSRTimer();
}

void BMLAS_Speedrun_PauseTimer() {
    ModContext *ctx = nullptr;
    if (RequireLoadedContext(ctx))
        ctx->PauseSRTimer();
}

void BMLAS_Speedrun_ResetTimer() {
    ModContext *ctx = nullptr;
    if (RequireLoadedContext(ctx))
        ctx->ResetSRTimer();
}

float BMLAS_Speedrun_GetElapsedTime() {
    ModContext *ctx = nullptr;
    return RequireLoadedContext(ctx) ? ctx->GetSRTime() : 0.0f;
}

bool BMLAS_UI_BeginRenderCall() {
    if (Bui::GetImGuiContext() && Overlay::IsImGuiReady() && Overlay::IsImGuiFrameActive())
        return true;

    static bool logged = false;
    if (!logged) {
        logged = true;
        ModContext *ctx = GetActiveContext();
        if (ctx && ctx->GetLogger()) {
            ctx->GetLogger()->Warn("BML::UI drawing calls require an active BML ImGui frame.");
        }
    }
    return false;
}

Bui::ButtonType BMLAS_UI_ToButtonType(int type) {
    return type >= 0 && type < Bui::BUTTON_COUNT
               ? static_cast<Bui::ButtonType>(type)
               : Bui::BUTTON_COUNT;
}

void BMLAS_UI_SetCursorCoord(float x, float y) {
    if (!BMLAS_UI_BeginRenderCall())
        return;
    Bui::ImGuiContextScope scope;
    ImGui::SetCursorScreenPos(Bui::CoordToPixel(ImVec2(x, y)));
}

float BMLAS_UI_CoordToPixelX(float x) {
    if (!BMLAS_UI_BeginRenderCall())
        return 0.0f;
    Bui::ImGuiContextScope scope;
    return Bui::CoordToPixel(ImVec2(x, 0.0f)).x;
}

float BMLAS_UI_CoordToPixelY(float y) {
    if (!BMLAS_UI_BeginRenderCall())
        return 0.0f;
    Bui::ImGuiContextScope scope;
    return Bui::CoordToPixel(ImVec2(0.0f, y)).y;
}

float BMLAS_UI_GetMenuPosX() {
    if (!BMLAS_UI_BeginRenderCall())
        return 0.0f;
    Bui::ImGuiContextScope scope;
    return Bui::GetMenuPos().x;
}

float BMLAS_UI_GetMenuPosY() {
    if (!BMLAS_UI_BeginRenderCall())
        return 0.0f;
    Bui::ImGuiContextScope scope;
    return Bui::GetMenuPos().y;
}

float BMLAS_UI_GetMenuSizeX() {
    if (!BMLAS_UI_BeginRenderCall())
        return 0.0f;
    Bui::ImGuiContextScope scope;
    return Bui::GetMenuSize().x;
}

float BMLAS_UI_GetMenuSizeY() {
    if (!BMLAS_UI_BeginRenderCall())
        return 0.0f;
    Bui::ImGuiContextScope scope;
    return Bui::GetMenuSize().y;
}

int BMLAS_UI_CalcPageCount(int totalCount, int pageSize) {
    return Bui::CalcPageCount(totalCount, pageSize);
}

bool BMLAS_UI_CanPrevPage(int pageIndex) {
    return Bui::CanPrevPage(pageIndex);
}

bool BMLAS_UI_CanNextPage(int pageIndex, int totalCount, int pageSize) {
    return Bui::CanNextPage(pageIndex, totalCount, pageSize);
}

bool BMLAS_UI_MainButton(const std::string &label) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    return Bui::MainButton(label.c_str());
}

bool BMLAS_UI_OkButton(const std::string &label) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    return Bui::OkButton(label.c_str());
}

bool BMLAS_UI_BackButton(const std::string &label) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    return Bui::BackButton(label.c_str());
}

bool BMLAS_UI_OptionButton(const std::string &label) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    return Bui::OptionButton(label.c_str());
}

bool BMLAS_UI_LevelButton(const std::string &label) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    return Bui::LevelButton(label.c_str());
}

bool BMLAS_UI_LevelButtonSelected(const std::string &label, bool &selected) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    return Bui::LevelButton(label.c_str(), &selected);
}

bool BMLAS_UI_SmallButton(const std::string &label) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    return Bui::SmallButton(label.c_str());
}

bool BMLAS_UI_SmallButtonSelected(const std::string &label, bool &selected) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    return Bui::SmallButton(label.c_str(), &selected);
}

bool BMLAS_UI_LeftButton(const std::string &label) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    return Bui::LeftButton(label.c_str());
}

bool BMLAS_UI_RightButton(const std::string &label) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    return Bui::RightButton(label.c_str());
}

bool BMLAS_UI_PlusButton(const std::string &label) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    return Bui::PlusButton(label.c_str());
}

bool BMLAS_UI_MinusButton(const std::string &label) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    return Bui::MinusButton(label.c_str());
}

bool BMLAS_UI_KeyButton(const std::string &label, bool &toggled, int &keyChord) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    ImGuiKeyChord nativeChord = static_cast<ImGuiKeyChord>(keyChord);
    const bool changed = Bui::KeyButton(label.c_str(), &toggled, &nativeChord);
    keyChord = static_cast<int>(nativeChord);
    return changed;
}

void BMLAS_UI_Title(const std::string &text, float y, float scale) {
    if (!BMLAS_UI_BeginRenderCall())
        return;
    Bui::ImGuiContextScope scope;
    Bui::Title(text.c_str(), y, scale);
}

void BMLAS_UI_WrappedText(const std::string &text, float width, float baseX, float scale) {
    if (!BMLAS_UI_BeginRenderCall())
        return;
    Bui::ImGuiContextScope scope;
    Bui::WrappedText(text.c_str(), width, baseX, scale);
}

bool BMLAS_UI_NavLeft(float x, float y) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    return Bui::NavLeft(x, y);
}

bool BMLAS_UI_NavRight(float x, float y) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    return Bui::NavRight(x, y);
}

bool BMLAS_UI_NavBack(float x, float y) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    return Bui::NavBack(x, y);
}

bool BMLAS_UI_YesNoButton(const std::string &label, bool &value) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    return Bui::YesNoButton(label.c_str(), &value);
}

bool BMLAS_UI_RadioButtonText(const std::string &label, int &currentItem, const std::string &itemsText) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    std::vector<std::string> items;
    std::size_t start = 0;
    while (start <= itemsText.size()) {
        const std::size_t end = itemsText.find('\n', start);
        std::string item = end == std::string::npos
                               ? itemsText.substr(start)
                               : itemsText.substr(start, end - start);
        if (!item.empty() && item.back() == '\r')
            item.pop_back();
        if (!item.empty())
            items.push_back(std::move(item));
        if (end == std::string::npos)
            break;
        start = end + 1;
    }
    if (items.empty())
        return false;

    std::vector<const char *> itemPointers;
    itemPointers.reserve(items.size());
    for (const std::string &item : items)
        itemPointers.push_back(item.c_str());
    return Bui::RadioButton(label.c_str(), &currentItem, itemPointers.data(), static_cast<int>(itemPointers.size()));
}

bool BMLAS_UI_InputTextButton(const std::string &label, std::string &text, int maxLength) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    if (maxLength < 1)
        maxLength = 1;
    if (maxLength > 4096)
        maxLength = 4096;
    std::vector<char> buffer(static_cast<std::size_t>(maxLength) + 1, '\0');
    std::strncpy(buffer.data(), text.c_str(), buffer.size() - 1);
    const bool changed = Bui::InputTextButton(label.c_str(), buffer.data(), buffer.size());
    if (changed)
        text = buffer.data();
    return changed;
}

bool BMLAS_UI_InputIntButton(const std::string &label, int &value, int step, int stepFast) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    return Bui::InputIntButton(label.c_str(), &value, step, stepFast);
}

bool BMLAS_UI_InputFloatButton(const std::string &label, float &value, float step, float stepFast) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    return Bui::InputFloatButton(label.c_str(), &value, step, stepFast);
}

bool BMLAS_UI_ColorButton(const std::string &label, ImVec4 &color) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    return Bui::ColorButton(label.c_str(), &color);
}

bool BMLAS_UI_SearchBar(std::string &text, float x, float y, float width) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    char buffer[512] = {};
    std::strncpy(buffer, text.c_str(), sizeof(buffer) - 1);
    const bool changed = Bui::SearchBar(buffer, sizeof(buffer), x, y, width);
    if (changed)
        text = buffer;
    return changed;
}

void BMLAS_UI_PlayMenuClickSound() {
    Bui::PlayMenuClickSound();
}

int BMLAS_UI_CKKeyToImGuiKey(CKKEYBOARD key) {
    return static_cast<int>(Bui::CKKeyToImGuiKey(key));
}

CKKEYBOARD BMLAS_UI_ImGuiKeyToCKKey(int key) {
    return Bui::ImGuiKeyToCKKey(static_cast<ImGuiKey>(key));
}

std::string BMLAS_UI_KeyChordToString(int keyChord) {
    if (!BMLAS_UI_BeginRenderCall())
        return {};
    Bui::ImGuiContextScope scope;
    char buffer[128] = {};
    return Bui::KeyChordToString(static_cast<ImGuiKeyChord>(keyChord), buffer, sizeof(buffer)) ? buffer : "";
}

bool BMLAS_UI_SetKeyChordFromIO(int &keyChord) {
    if (!BMLAS_UI_BeginRenderCall())
        return false;
    Bui::ImGuiContextScope scope;
    ImGuiKeyChord nativeChord = static_cast<ImGuiKeyChord>(keyChord);
    const bool changed = Bui::SetKeyChordFromIO(&nativeChord);
    keyChord = static_cast<int>(nativeChord);
    return changed;
}

float BMLAS_UI_GetButtonSizeX(int type) {
    if (!BMLAS_UI_BeginRenderCall())
        return 0.0f;
    Bui::ImGuiContextScope scope;
    return Bui::GetButtonSize(BMLAS_UI_ToButtonType(type)).x;
}

float BMLAS_UI_GetButtonSizeY(int type) {
    if (!BMLAS_UI_BeginRenderCall())
        return 0.0f;
    Bui::ImGuiContextScope scope;
    return Bui::GetButtonSize(BMLAS_UI_ToButtonType(type)).y;
}

float BMLAS_UI_GetButtonIndent(int type) {
    if (!BMLAS_UI_BeginRenderCall())
        return 0.0f;
    Bui::ImGuiContextScope scope;
    return Bui::GetButtonIndent(BMLAS_UI_ToButtonType(type));
}

float BMLAS_UI_GetButtonSizeCoordX(int type) {
    return Bui::GetButtonSizeInCoord(BMLAS_UI_ToButtonType(type)).x;
}

float BMLAS_UI_GetButtonSizeCoordY(int type) {
    return Bui::GetButtonSizeInCoord(BMLAS_UI_ToButtonType(type)).y;
}

float BMLAS_UI_GetButtonIndentCoord(int type) {
    return Bui::GetButtonIndentInCoord(BMLAS_UI_ToButtonType(type));
}

static const ScriptEnumValue kUiButtonTypeRegistrations[] = {
    {"BUTTON_MAIN", Bui::BUTTON_MAIN},
    {"BUTTON_BACK", Bui::BUTTON_BACK},
    {"BUTTON_OPTION", Bui::BUTTON_OPTION},
    {"BUTTON_LEVEL", Bui::BUTTON_LEVEL},
    {"BUTTON_KEY", Bui::BUTTON_KEY},
    {"BUTTON_SMALL", Bui::BUTTON_SMALL},
    {"BUTTON_LEFT", Bui::BUTTON_LEFT},
    {"BUTTON_RIGHT", Bui::BUTTON_RIGHT},
    {"BUTTON_PLUS", Bui::BUTTON_PLUS},
    {"BUTTON_MINUS", Bui::BUTTON_MINUS},
};

static const ScriptEnumValue kFontTypeRegistrations[] = {
    {"FONT_NONE", static_cast<int>(BML::GameFont::None)},
    {"FONT_GAME_NORMAL", static_cast<int>(BML::GameFont::Normal)},
    {"FONT_GAME_LARGE", static_cast<int>(BML::GameFont::Large)},
    {"FONT_GAME_SMALL", static_cast<int>(BML::GameFont::Small)},
    {"FONT_GAME_SMALL_GRAY", static_cast<int>(BML::GameFont::SmallGray)},
    {"FONT_GAME_HUGE", static_cast<int>(BML::GameFont::Huge)},
    {"FONT_CREDITS_SMALL", static_cast<int>(BML::GameFont::CreditsSmall)},
    {"FONT_CREDITS_BIG", static_cast<int>(BML::GameFont::CreditsBig)},
};

static const ScriptFunction kUiFunctions[] = {
    {"void AddMessage(const string &in message)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_AddMessage), asCALL_GENERIC},
    {"void ClearMessages()", asFUNCTION(BMLAS_UI_ClearMessages), asCALL_CDECL},
    {"void OpenModsMenu()", asFUNCTION(BMLAS_UI_OpenModsMenu), asCALL_CDECL},
    {"void CloseModsMenu()", asFUNCTION(BMLAS_UI_CloseModsMenu), asCALL_CDECL},
    {"void OpenMapMenu()", asFUNCTION(BMLAS_UI_OpenMapMenu), asCALL_CDECL},
    {"void CloseMapMenu()", asFUNCTION(BMLAS_UI_CloseMapMenu), asCALL_CDECL},
    {"int GetHUDMode()", asFUNCTION(BMLAS_UI_GetHUDMode), asCALL_CDECL},
    {"void SetHUDMode(int mode)", asFUNCTION(BMLAS_UI_SetHUDMode), asCALL_CDECL},
    {"void ShowTitle(bool show)", asFUNCTION(BMLAS_UI_ShowTitle), asCALL_CDECL},
    {"void ShowFPS(bool show)", asFUNCTION(BMLAS_UI_ShowFPS), asCALL_CDECL},
    {"void SetCursorCoord(float x, float y)", asFUNCTION(BMLAS_UI_SetCursorCoord), asCALL_CDECL},
    {"float CoordToPixelX(float x)", asFUNCTION(BMLAS_UI_CoordToPixelX), asCALL_CDECL},
    {"float CoordToPixelY(float y)", asFUNCTION(BMLAS_UI_CoordToPixelY), asCALL_CDECL},
    {"float GetMenuPosX()", asFUNCTION(BMLAS_UI_GetMenuPosX), asCALL_CDECL},
    {"float GetMenuPosY()", asFUNCTION(BMLAS_UI_GetMenuPosY), asCALL_CDECL},
    {"float GetMenuSizeX()", asFUNCTION(BMLAS_UI_GetMenuSizeX), asCALL_CDECL},
    {"float GetMenuSizeY()", asFUNCTION(BMLAS_UI_GetMenuSizeY), asCALL_CDECL},
    {"int CalcPageCount(int totalCount, int pageSize)", asFUNCTION(BMLAS_UI_CalcPageCount), asCALL_CDECL},
    {"bool CanPrevPage(int pageIndex)", asFUNCTION(BMLAS_UI_CanPrevPage), asCALL_CDECL},
    {"bool CanNextPage(int pageIndex, int totalCount, int pageSize)", asFUNCTION(BMLAS_UI_CanNextPage), asCALL_CDECL},
    {"bool MainButton(const string &in label)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_MainButton), asCALL_GENERIC},
    {"bool OkButton(const string &in label)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_OkButton), asCALL_GENERIC},
    {"bool BackButton(const string &in label)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_BackButton), asCALL_GENERIC},
    {"bool OptionButton(const string &in label)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_OptionButton), asCALL_GENERIC},
    {"bool LevelButton(const string &in label)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_LevelButton), asCALL_GENERIC},
    {"bool LevelButton(const string &in label, bool &inout selected)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_LevelButtonSelected), asCALL_GENERIC},
    {"bool SmallButton(const string &in label)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_SmallButton), asCALL_GENERIC},
    {"bool SmallButton(const string &in label, bool &inout selected)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_SmallButtonSelected), asCALL_GENERIC},
    {"bool LeftButton(const string &in label)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_LeftButton), asCALL_GENERIC},
    {"bool RightButton(const string &in label)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_RightButton), asCALL_GENERIC},
    {"bool PlusButton(const string &in label)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_PlusButton), asCALL_GENERIC},
    {"bool MinusButton(const string &in label)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_MinusButton), asCALL_GENERIC},
    {"bool KeyButton(const string &in label, bool &inout toggled, int &inout keyChord)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_KeyButton), asCALL_GENERIC},
    {"void Title(const string &in text, float y = 0.13f, float scale = 1.5f)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_Title), asCALL_GENERIC},
    {"void WrappedText(const string &in text, float width, float baseX = 0.0f, float scale = 1.0f)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_WrappedText), asCALL_GENERIC},
    {"bool NavLeft(float x = 0.36f, float y = 0.124f)", asFUNCTION(BMLAS_UI_NavLeft), asCALL_CDECL},
    {"bool NavRight(float x = 0.6038f, float y = 0.124f)", asFUNCTION(BMLAS_UI_NavRight), asCALL_CDECL},
    {"bool NavBack(float x = 0.4031f, float y = 0.85f)", asFUNCTION(BMLAS_UI_NavBack), asCALL_CDECL},
    {"bool YesNoButton(const string &in label, bool &inout value)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_YesNoButton), asCALL_GENERIC},
    {"bool RadioButtonText(const string &in label, int &inout currentItem, const string &in items)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_RadioButtonText), asCALL_GENERIC},
    {"bool InputTextButton(const string &in label, string &inout value, int maxLength = 256)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_InputTextButton), asCALL_GENERIC},
    {"bool InputIntButton(const string &in label, int &inout value, int step = 1, int stepFast = 100)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_InputIntButton), asCALL_GENERIC},
    {"bool InputFloatButton(const string &in label, float &inout value, float step = 0.0f, float stepFast = 0.0f)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_InputFloatButton), asCALL_GENERIC},
    {"bool ColorButton(const string &in label, ImVec4 &inout color)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_ColorButton), asCALL_GENERIC},
    {"bool SearchBar(string &inout text, float x = 0.4f, float y = 0.18f, float width = 0.2f)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_SearchBar), asCALL_GENERIC},
    {"void PlayMenuClickSound()", asFUNCTION(BMLAS_UI_PlayMenuClickSound), asCALL_CDECL},
    {"int CKKeyToImGuiKey(CKKEYBOARD key)", asFUNCTION(BMLAS_UI_CKKeyToImGuiKey), asCALL_CDECL},
    {"CKKEYBOARD ImGuiKeyToCKKey(int key)", asFUNCTION(BMLAS_UI_ImGuiKeyToCKKey), asCALL_CDECL},
    {"string KeyChordToString(int keyChord)", BML_AS_GENERIC_FUNCTION(&BMLAS_UI_KeyChordToString), asCALL_GENERIC},
    {"bool SetKeyChordFromIO(int &inout keyChord)", asFUNCTION(BMLAS_UI_SetKeyChordFromIO), asCALL_CDECL},
    {"float GetButtonSizeX(ButtonType type)", asFUNCTION(BMLAS_UI_GetButtonSizeX), asCALL_CDECL},
    {"float GetButtonSizeY(ButtonType type)", asFUNCTION(BMLAS_UI_GetButtonSizeY), asCALL_CDECL},
    {"float GetButtonIndent(ButtonType type)", asFUNCTION(BMLAS_UI_GetButtonIndent), asCALL_CDECL},
    {"float GetButtonSizeCoordX(ButtonType type)", asFUNCTION(BMLAS_UI_GetButtonSizeCoordX), asCALL_CDECL},
    {"float GetButtonSizeCoordY(ButtonType type)", asFUNCTION(BMLAS_UI_GetButtonSizeCoordY), asCALL_CDECL},
    {"float GetButtonIndentCoord(ButtonType type)", asFUNCTION(BMLAS_UI_GetButtonIndentCoord), asCALL_CDECL},
};

static const ScriptFunction kSpeedrunFunctions[] = {
    {"void SetTimerVisible(bool visible)", asFUNCTION(BMLAS_Speedrun_SetTimerVisible), asCALL_CDECL},
    {"void StartTimer()", asFUNCTION(BMLAS_Speedrun_StartTimer), asCALL_CDECL},
    {"void PauseTimer()", asFUNCTION(BMLAS_Speedrun_PauseTimer), asCALL_CDECL},
    {"void ResetTimer()", asFUNCTION(BMLAS_Speedrun_ResetTimer), asCALL_CDECL},
    {"float GetElapsedTime()", asFUNCTION(BMLAS_Speedrun_GetElapsedTime), asCALL_CDECL},
};
