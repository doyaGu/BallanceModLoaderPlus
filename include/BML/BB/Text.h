#pragma once

#include <BML/Behavior.h>
#include <string.h>

BML_BEGIN_CDECLS
#pragma pack(push, 8)

typedef struct BML_BBText2DOptions {
    size_t StructSize;
    const char *Text;
    int32_t FontIndex, Alignment, Flags;
    BML_Rect Margin;
    BML_Vec2 Offset, ParagraphIndentation;
    BML_ObjectRef BackgroundMaterial, CaretMaterial;
    float CaretSize;
} BML_BBText2DOptions;

#pragma pack(pop)

// A 2D text node is an ordinary graph block. All parameters are copied by
// the description before Add, so a failed conversion leaves the edit intact.
static inline int BML_CDECL BML_CreateText2DEx(const BML_BehaviorInterface *api,
                                               BML_ModContextHandle ctx, BML_BehaviorHandle edit,
                                               BML_ObjectRef target, const BML_BBText2DOptions *o,
                                               BML_BehaviorHandle *node) {
    const BML_BehaviorGuid prototype = {0x055b29fe, 0x662d5ca0};
    BML_BehaviorHandle block = 0;
    int rc;
    if (!node)
        return BML_ERROR_INVALID_PARAMETER;
    *node = 0;
    if (!ctx || !o || o->StructSize < sizeof(*o) || !o->Text)
        return BML_ERROR_INVALID_PARAMETER;
    if (!target.Domain)
        return BML_ERROR_INVALID_TARGET;
    rc = BML_BehaviorCheck(api);
    if (rc)
        return rc;
    const BML_BehaviorValue setting = {BML_BehaviorTextFlagsType(), &o->Flags, sizeof o->Flags};
    const BML_BehaviorValue pins[] = {
        {BML_BehaviorFontType(), &o->FontIndex, sizeof o->FontIndex},
        {BML_BehaviorStringType(), o->Text, strlen(o->Text)},
        {BML_BehaviorAlignmentType(), &o->Alignment, sizeof o->Alignment},
        {BML_BehaviorRectType(), &o->Margin, sizeof o->Margin},
        {BML_BehaviorVec2Type(), &o->Offset, sizeof o->Offset},
        {BML_BehaviorVec2Type(), &o->ParagraphIndentation, sizeof o->ParagraphIndentation},
        {BML_BehaviorObjectType(), &o->BackgroundMaterial, sizeof o->BackgroundMaterial},
        {BML_BehaviorPercentageType(), &o->CaretSize, sizeof o->CaretSize},
        {BML_BehaviorObjectType(), &o->CaretMaterial, sizeof o->CaretMaterial}};
    rc = api->CreateBlock(prototype, &block);
    if (rc)
        return rc;
    rc = api->SetTarget(block, target);
    if (!rc)
        rc = api->SetSetting(block, BML_BehaviorIndex(0), &setting);
    for (uint32_t i = 0; !rc && i < sizeof pins / sizeof pins[0]; ++i)
        rc = api->SetPin(block, BML_BehaviorIndex(i), &pins[i]);
    if (!rc)
        rc = api->Add(ctx, edit, block, node);
    api->Release(0, block);
    return rc;
}

static inline int BML_CDECL BML_CreateText2D(const BML_BehaviorInterface *api,
                                             BML_ModContextHandle ctx, BML_BehaviorHandle edit,
                                             BML_ObjectRef target, const char *text,
                                             BML_BehaviorHandle *node) {
    BML_BBText2DOptions o = {0};
    o.StructSize = sizeof o;
    o.Text = text;
    o.Flags = 1;
    o.Margin.left = o.Margin.top = o.Margin.right = o.Margin.bottom = 2.f;
    o.CaretSize = 0.1f;
    return BML_CreateText2DEx(api, ctx, edit, target, &o, node);
}

BML_END_CDECLS
