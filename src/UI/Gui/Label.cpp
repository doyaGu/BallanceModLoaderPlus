#include "BML/Gui/Label.h"
#include "BML/Guids/Interface.h"

#include "Loader/ModContext.h"
#include "Api/ExecuteBBAdapter.h"

using namespace BGui;

namespace {
CKParameter *InputSource(CKBehavior *block, int index, CKGUID guid) {
    auto *pin = block && index < block->GetInputParameterCount() ? block->GetInputParameter(index) : nullptr;
    auto *source = pin ? pin->GetRealSource() : nullptr;
    return source && source->GetGUID() == guid ? source : nullptr;
}

CKParameter *TextFlags(CKBehavior *block) {
    for (int i = 0; block && i < block->GetLocalParameterCount(); ++i) {
        if (!block->IsLocalParameterSetting(i))
            continue;
        auto *value = block->GetLocalParameter(i);
        if (value && value->GetGUID() == CKPGUID_TEXTPROPERTIES)
            return value;
    }
    return nullptr;
}

int ReadInt(CKParameter *value) {
    int result{};
    return value && value->GetDataSize() == sizeof result && value->GetValue(&result, FALSE) == CK_OK
        ? result : 0;
}
} // namespace

Label::Label(const char *name) : Element(name) {
    ModContext *context = BML_GetModContext();
    if (!context)
        return;
    m_Text2d = context->ExecuteBB().CreateLabel(context->GetScriptByName("Level_Init"), m_2dEntity,
                                               context->GetGameFonts().Resolve(BML::GameFont::None));
}

Label::~Label() {
    if (m_Text2d) {
        if (ModContext *context = BML_GetModContext())
            context->ExecuteBB().DestroyLabel(m_Text2d);
    }
}

const char *Label::GetText() {
    auto *value = InputSource(m_Text2d, 1, CKPGUID_STRING);
    return value ? static_cast<const char *>(value->GetReadDataPtr()) : nullptr;
}

void Label::SetText(const char *text) {
    if (auto *value = InputSource(m_Text2d, 1, CKPGUID_STRING))
        value->SetStringValue(const_cast<CKSTRING>(text ? text : ""));
}

ExecuteBB::FontType Label::GetFont() {
    ModContext *context = BML_GetModContext();
    if (!context)
        return ExecuteBB::NOFONT;
    const BML::GameFontCatalog &fonts = context->GetGameFonts();
    return static_cast<ExecuteBB::FontType>(
        fonts.Identify(ReadInt(InputSource(m_Text2d, 0, CKPGUID_FONT))));
}

void Label::SetFont(ExecuteBB::FontType font) {
    ModContext *context = BML_GetModContext();
    if (!context)
        return;
    const BML::GameFontCatalog &fonts = context->GetGameFonts();
    int index = fonts.Resolve(static_cast<BML::GameFont>(font));
    if (auto *value = InputSource(m_Text2d, 0, CKPGUID_FONT))
        value->SetValue(&index, sizeof index);
}

void Label::SetAlignment(int align) {
    if (auto *value = InputSource(m_Text2d, 2, CKPGUID_ALIGNMENT))
        value->SetValue(&align, sizeof align);
}

int Label::GetTextFlags() {
    return ReadInt(TextFlags(m_Text2d));
}

void Label::SetTextFlags(int flags) {
    if (auto *value = TextFlags(m_Text2d))
        value->SetValue(&flags, sizeof flags);
}

void Label::SetOffset(Vx2DVector offset) {
    if (auto *value = InputSource(m_Text2d, 4, CKPGUID_2DVECTOR))
        value->SetValue(&offset, sizeof offset);
}

void Label::Process() {
    if (m_Text2d) {
        m_Text2d->ActivateInput(0);
        m_Text2d->Execute(0);
    }
}
