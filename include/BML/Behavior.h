// Native Behavior authoring. This pure C header requires no Virtools headers;
// consumers obtain the major-2 function table through BML_GetInterface.
// It uses Virtools' own author-facing vocabulary: a Block is created from a
// Prototype, configured through Settings, Pins, Locals, and a Target, and driven
// through its Ins and Outs. Values passed in are borrowed for the duration of a
// call. Run frames returned by TakeFrames are copied into caller-owned buffers
// and contain no process pointers.
//
// The data-record layouts inherited from bml.behavior 1.0 are immutable. Their
// StructSize fields identify the complete 1.0 record and let the loader reject
// truncated storage; fields are not appended to these nested records. A later
// minor version grows only BML_BehaviorInterfaceV2 by appending function pointers
// that use newly named record types. This keeps arrays, nested records, and
// caller-provided strides unambiguous across SDK versions.
#ifndef BML_BEHAVIOR_H
#define BML_BEHAVIOR_H

#include "BML/Interface.h"
#include "BML/Types.h"

#if defined(_WIN64)
#error "bml.behavior.v2 requires Win32 Virtools 2.1"
#endif

typedef uint64_t BML_ModContextHandle;

#define BML_BEHAVIOR_CALL BML_CDECL

#define BML_BEHAVIOR_INTERFACE_ID "bml.behavior.v2"
#define BML_BEHAVIOR_INTERFACE_MAJOR 2u
#define BML_BEHAVIOR_INTERFACE_MINOR 1u
#define BML_BEHAVIOR_STATUS_MESSAGE_CAPACITY 256u
#define BML_BEHAVIOR_VALUE_ALIGNMENT 4u

BML_BEGIN_CDECLS

typedef struct BML_BehaviorSession__ *BML_BehaviorSession;
typedef struct BML_BehaviorRun__ *BML_BehaviorRun;
typedef struct BML_BehaviorWatch__ *BML_BehaviorWatch;
typedef struct BML_BehaviorPlan__ *BML_BehaviorPlan;
typedef struct BML_BehaviorPatch__ *BML_BehaviorPatch;
typedef struct BML_BehaviorScript__ *BML_BehaviorScript;
typedef struct BML_BehaviorSubmission__ *BML_BehaviorSubmission;

#pragma pack(push, 8)

typedef struct BML_BehaviorGuid {
    uint32_t Data1;
    uint32_t Data2;
} BML_BehaviorGuid;

typedef struct BML_BehaviorString {
    const char *Data;
    uint32_t Length;
} BML_BehaviorString;

// Text returned inside a caller-owned payload buffer. Offset is relative to
// the first payload byte and Length excludes any terminator.
typedef struct BML_BehaviorText {
    uint32_t Offset;
    uint32_t Length;
} BML_BehaviorText;

typedef enum BML_BehaviorSelectorKind {
    BML_BEHAVIOR_SELECTOR_INDEX = 1,
    BML_BEHAVIOR_SELECTOR_NAME = 2,
    BML_BEHAVIOR_SELECTOR_UNIQUE_NAME = 3,
    BML_BEHAVIOR_SELECTOR_ONLY = 4
} BML_BehaviorSelectorKind;

typedef struct BML_BehaviorSelector {
    uint32_t StructSize;
    uint32_t Kind;
    int32_t Index;
    int32_t Occurrence;
    BML_BehaviorString Name;
} BML_BehaviorSelector;

typedef enum BML_BehaviorValueKind {
    BML_BEHAVIOR_VALUE_BOOL = 1,
    BML_BEHAVIOR_VALUE_INT32 = 2,
    BML_BEHAVIOR_VALUE_FLOAT32 = 3,
    BML_BEHAVIOR_VALUE_UTF8 = 4,
    BML_BEHAVIOR_VALUE_VEC2 = 5,
    BML_BEHAVIOR_VALUE_VEC3 = 6,
    BML_BEHAVIOR_VALUE_QUATERNION = 7,
    BML_BEHAVIOR_VALUE_EULER = 8,
    BML_BEHAVIOR_VALUE_RECT = 9,
    BML_BEHAVIOR_VALUE_COLOR = 10,
    BML_BEHAVIOR_VALUE_BOX = 11,
    BML_BEHAVIOR_VALUE_MAT4 = 12,
    BML_BEHAVIOR_VALUE_OBJECT = 13,
    // An owned sequence of capture-time ObjectRefs. This kind is currently
    // produced by Frame Pouts; it is not accepted as a Block literal.
    BML_BEHAVIOR_VALUE_OBJECT_LIST = 14
} BML_BehaviorValueKind;

typedef union BML_BehaviorValueData {
    uint32_t Bool;
    int32_t Int32;
    float Float32;
    BML_BehaviorString Utf8;
    BML_Vec2 Vec2;
    BML_Vec3 Vec3;
    BML_Quaternion Quaternion;
    BML_Euler Euler;
    BML_Rect Rect;
    BML_Color Color;
    BML_Box Box;
    BML_Mat4 Mat4;
    BML_ObjectRef Object;
} BML_BehaviorValueData;

typedef struct BML_BehaviorValue {
    uint32_t StructSize;
    uint32_t Kind;
    BML_BehaviorGuid Type;
    BML_BehaviorValueData Data;
} BML_BehaviorValue;

typedef struct BML_BehaviorBinding {
    uint32_t StructSize;
    BML_BehaviorSelector Slot;
    BML_BehaviorValue Value;
} BML_BehaviorBinding;

typedef struct BML_BehaviorSettingStage {
    uint32_t StructSize;
    const BML_BehaviorBinding *Settings;
    uint32_t SettingCount;
} BML_BehaviorSettingStage;

// A slot in one live Layout generation. Index selectors require a non-zero
// LayoutGeneration; named selectors may use zero to resolve the current live
// Layout at the time of the call.
typedef struct BML_BehaviorSlotRef {
    uint32_t StructSize;
    uint32_t Kind;
    uint64_t LayoutGeneration;
    BML_BehaviorGuid Type;
    BML_BehaviorSelector Slot;
} BML_BehaviorSlotRef;

// A parameter exposed by a live CKBehavior. Node is a Scene object reference,
// while Kind and Slot identify one of its Pin, Pout, Setting, Local, or Target
// parameters.
typedef struct BML_BehaviorValueRef {
    uint32_t StructSize;
    uint32_t Kind;
    uint64_t LayoutGeneration;
    BML_ObjectRef Node;
    BML_BehaviorSelector Slot;
} BML_BehaviorValueRef;

typedef enum BML_BehaviorTargetKind {
    BML_BEHAVIOR_TARGET_OWNER = 1,
    BML_BEHAVIOR_TARGET_OBJECT = 2,
    BML_BEHAVIOR_TARGET_NULL = 3
} BML_BehaviorTargetKind;

typedef struct BML_BehaviorTarget {
    uint32_t StructSize;
    uint32_t Kind;
    BML_BehaviorGuid Type;
    BML_ObjectRef Object;
} BML_BehaviorTarget;

typedef enum BML_BehaviorFramePolicyKind {
    // Keep the first Execute, every Execute that activates an Out, the final
    // non-continuing Execute, and every failed Execute, up to Limit. Reaching
    // Limit stops the Run instead of discarding an older Frame.
    BML_BEHAVIOR_FRAMES_SIGNALS = 1,
    // Keep every native Execute, up to Limit. A Run executes at most once in a
    // game frame. Reaching Limit stops the Run instead of overwriting a Frame.
    BML_BEHAVIOR_FRAMES_EACH_FRAME = 2,
    // Keep the latest continuing Execute plus the most recent failed and final
    // non-continuing Executes. Consequently TakeFrames may return up to three
    // Frames for this policy, ordered by Sequence.
    BML_BEHAVIOR_FRAMES_LATEST = 3,
    // Do not keep ordinary continuing Executes. Failed and final
    // non-continuing Executes remain observable through TakeFrames.
    BML_BEHAVIOR_FRAMES_NONE = 4
} BML_BehaviorFramePolicyKind;

typedef enum BML_BehaviorFramePolicyFlags {
    BML_BEHAVIOR_FRAME_POLICY_NONE = 0,
    // Copy every readable Pout into each retained Frame. Without this flag a
    // Frame reports execution and active Outs without reading Pouts.
    BML_BEHAVIOR_FRAME_POLICY_POUTS = 1u << 0
} BML_BehaviorFramePolicyFlags;

typedef struct BML_BehaviorFramePolicy {
    uint32_t StructSize;
    uint32_t Kind;
    uint32_t Limit;
    uint32_t Flags;
} BML_BehaviorFramePolicy;

// Selects the native parameter type of one existing variable Pin or Pout.
// The containing Block determines which parameter family Slot addresses.
typedef struct BML_BehaviorParameterType {
    uint32_t StructSize;
    BML_BehaviorSelector Slot;
    BML_BehaviorGuid Type;
} BML_BehaviorParameterType;

typedef struct BML_BehaviorBlock {
    uint32_t StructSize;
    BML_BehaviorGuid Prototype;
    BML_BehaviorTarget Target;
    const BML_BehaviorSettingStage *SettingStages;
    uint32_t SettingStageCount;
    const BML_BehaviorBinding *Pins;
    uint32_t PinCount;
    const BML_BehaviorBinding *Locals;
    uint32_t LocalCount;
    const BML_BehaviorParameterType *PinTypes;
    uint32_t PinTypeCount;
    const BML_BehaviorParameterType *PoutTypes;
    uint32_t PoutTypeCount;
    // Zero selects the current provider. A nonzero generation pins the
    // Prototype provider selected by FindPrototypes.
    uint64_t PrototypeGeneration;
} BML_BehaviorBlock;

typedef enum BML_BehaviorError {
    BML_BEHAVIOR_ERROR_NONE = 0,
    BML_BEHAVIOR_ERROR_OWNER_UNAVAILABLE = 1,
    BML_BEHAVIOR_ERROR_PROTOTYPE_NOT_FOUND = 2,
    BML_BEHAVIOR_ERROR_REQUIRED_MANAGER_MISSING = 3,
    BML_BEHAVIOR_ERROR_CREATION_FAILED = 4,
    BML_BEHAVIOR_ERROR_INITIALIZATION_FAILED = 5,
    BML_BEHAVIOR_ERROR_TARGET_INVALID = 6,
    BML_BEHAVIOR_ERROR_CALLBACK_FAILED = 7,
    BML_BEHAVIOR_ERROR_SLOT_NOT_FOUND = 8,
    BML_BEHAVIOR_ERROR_SLOT_AMBIGUOUS = 9,
    BML_BEHAVIOR_ERROR_LAYOUT_CHANGED = 10,
    BML_BEHAVIOR_ERROR_TYPE_MISMATCH = 11,
    BML_BEHAVIOR_ERROR_VALUE_INVALID = 12,
    BML_BEHAVIOR_ERROR_STATE_INVALID = 13,
    BML_BEHAVIOR_ERROR_NATIVE_ERROR = 14,
    BML_BEHAVIOR_ERROR_BREAK_UNSUPPORTED = 15,
    BML_BEHAVIOR_ERROR_POUT_UNSUPPORTED = 16,
    BML_BEHAVIOR_ERROR_POUT_UNAVAILABLE = 17,
    BML_BEHAVIOR_ERROR_FRAME_QUEUE_FULL = 18,
    BML_BEHAVIOR_ERROR_CANCELLED = 19,
    BML_BEHAVIOR_ERROR_PROTOTYPE_CHANGED = 20,
    BML_BEHAVIOR_ERROR_PROTOTYPE_LOAD_FAILED = 21,
    BML_BEHAVIOR_ERROR_LAYOUT_UNAVAILABLE = 22,
    BML_BEHAVIOR_ERROR_PARAMETER_TYPE_UNAVAILABLE = 23,
    BML_BEHAVIOR_ERROR_PARAMETER_TYPE_UNSUPPORTED = 24,
    BML_BEHAVIOR_ERROR_DETACHED_UNSUPPORTED = 25,
    BML_BEHAVIOR_ERROR_OBSERVER_UNAVAILABLE = 26,
    BML_BEHAVIOR_ERROR_GRAPH_CHANGED = 27,
    BML_BEHAVIOR_ERROR_GRAPH_LOCALITY_INVALID = 28,
    BML_BEHAVIOR_ERROR_DELAY_INVALID = 29,
    BML_BEHAVIOR_ERROR_SAME_FRAME_CYCLE = 30,
    BML_BEHAVIOR_ERROR_SHARED_SOURCE_CYCLE = 31,
    BML_BEHAVIOR_ERROR_PUSH_CYCLE = 32,
    BML_BEHAVIOR_ERROR_INTERFACE_UNSUPPORTED = 33,
    BML_BEHAVIOR_ERROR_SOURCE_CONFLICT = 34,
    BML_BEHAVIOR_ERROR_SOURCE_ORDER_CYCLE = 35,
    BML_BEHAVIOR_ERROR_ORDERING_TARGET_MISMATCH = 36,
    BML_BEHAVIOR_ERROR_OVERLAY_ORDER_CYCLE = 37,
    BML_BEHAVIOR_ERROR_LINK_NOT_FOUND = 38,
    BML_BEHAVIOR_ERROR_PATH_AMBIGUOUS = 39,
    BML_BEHAVIOR_ERROR_PATH_CYCLE = 40,
    BML_BEHAVIOR_ERROR_QUERY_NOT_FOUND = 41,
    BML_BEHAVIOR_ERROR_QUERY_AMBIGUOUS = 42,
    BML_BEHAVIOR_ERROR_WORLD_BOUND_VALUE = 43,
    BML_BEHAVIOR_ERROR_REVERT_CONFLICT = 44,
    BML_BEHAVIOR_ERROR_TARGET_CARDINALITY = 45,
    BML_BEHAVIOR_ERROR_SOURCE_INVALID = 46,
    BML_BEHAVIOR_ERROR_OPERATION_INVALID = 47,
    BML_BEHAVIOR_ERROR_BUSY = 48,
    BML_BEHAVIOR_ERROR_UNAVAILABLE = 49,
    BML_BEHAVIOR_ERROR_WRONG_THREAD = 50,
    BML_BEHAVIOR_ERROR_REDIRECT_CONFLICT = 51
} BML_BehaviorError;

typedef enum BML_BehaviorPhase {
    BML_BEHAVIOR_PHASE_NONE = 0,
    BML_BEHAVIOR_PHASE_PROTOTYPE = 1,
    BML_BEHAVIOR_PHASE_MANAGER = 2,
    BML_BEHAVIOR_PHASE_CREATION = 3,
    BML_BEHAVIOR_PHASE_INITIALIZATION = 4,
    BML_BEHAVIOR_PHASE_LAYOUT = 5,
    BML_BEHAVIOR_PHASE_OWNER = 6,
    BML_BEHAVIOR_PHASE_TARGET = 7,
    BML_BEHAVIOR_PHASE_SETTINGS = 8,
    BML_BEHAVIOR_PHASE_CALLBACK = 9,
    BML_BEHAVIOR_PHASE_BINDING = 10,
    BML_BEHAVIOR_PHASE_EXECUTION = 11,
    BML_BEHAVIOR_PHASE_TEARDOWN = 12,
    BML_BEHAVIOR_PHASE_EDIT = 13
} BML_BehaviorPhase;

typedef struct BML_BehaviorStatus {
    uint32_t StructSize;
    uint32_t Error;
    uint32_t Phase;
    int32_t CkError;
    int32_t NativeResult;
    BML_BehaviorGuid Prototype;
    BML_BehaviorGuid Type;
    uint32_t MessageLength;
    char Message[BML_BEHAVIOR_STATUS_MESSAGE_CAPACITY];
} BML_BehaviorStatus;

// A caller that supplies Status initializes StructSize to sizeof(Status). The
// same rule applies to every 1.0 record containing StructSize; those layouts are
// fixed for interface major version 1.
// Whenever that size is valid, a Behavior function which accepts Status clears
// and writes it before returning. Error == BML_BEHAVIOR_ERROR_NONE means the
// outer BML_* result alone describes a generic argument, thread, availability,
// handle, or buffer condition. A nonzero Error is the stable Behavior-domain
// diagnostic; Message is explanatory text and must not be parsed for control
// flow. MessageLength follows the truncation rule in BML/Interface.h.

// Prototype discovery names one provider registration, not only a GUID.
// Generation is process-local and never denotes a CK pointer or DLL handle.
typedef struct BML_BehaviorPrototypeRef {
    uint32_t StructSize;
    BML_BehaviorGuid Prototype;
    uint64_t Generation;
} BML_BehaviorPrototypeRef;

typedef enum BML_BehaviorRunKind {
    BML_BEHAVIOR_RUN_CALL = 1,
    BML_BEHAVIOR_RUN_TASK = 2,
    BML_BEHAVIOR_RUN_INSTANCE = 3
} BML_BehaviorRunKind;

typedef enum BML_BehaviorRunState {
    // No native or queued continuation is waiting. The Run still owns its
    // native Behavior instance and any state established by that instance.
    BML_BEHAVIOR_RUN_READY = 1,
    BML_BEHAVIOR_RUN_PENDING = 2,
    // Mutation or execution cannot continue. Native execution failure, Frame
    // overflow, and a failed live Setting stage are terminal. This does not
    // release the native instance; CloseRun or the enclosing ownership
    // boundary performs teardown.
    BML_BEHAVIOR_RUN_FAILED = 3
} BML_BehaviorRunState;

typedef enum BML_BehaviorRunFlags {
    BML_BEHAVIOR_RUN_UNVERIFIED_DETACHED = 1u << 0
} BML_BehaviorRunFlags;

typedef struct BML_BehaviorRunInfo {
    uint32_t StructSize;
    uint32_t Kind;
    uint32_t State;
    uint32_t Flags;
    // The exact Prototype provider used to create this native Behavior.
    // Generation may be zero only when provider identity is unavailable.
    BML_BehaviorPrototypeRef Prototype;
    BML_BehaviorStatus Status;
} BML_BehaviorRunInfo;

// A top-level Script is a graph-backed CKBehavior owned by one CKBeObject and
// participating in the Scene that was current when it was created. It starts
// inactive so its graph can be authored before Virtools schedules it.
typedef enum BML_BehaviorScriptState {
    BML_BEHAVIOR_SCRIPT_READY = 1,
    BML_BEHAVIOR_SCRIPT_CLOSING = 2,
    BML_BEHAVIOR_SCRIPT_FAILED = 3
} BML_BehaviorScriptState;

typedef struct BML_BehaviorScriptInfo {
    uint32_t StructSize;
    uint32_t State;
    // Active is the current Scene state. RequestedActive is the state that
    // will be applied at the next Behavior safe point.
    uint32_t Active;
    uint32_t RequestedActive;
    BML_ObjectRef Root;
    BML_ObjectRef Owner;
    BML_ObjectRef Scene;
    int32_t Priority;
    BML_BehaviorStatus Status;
} BML_BehaviorScriptInfo;

typedef enum BML_BehaviorAdmission {
    BML_BEHAVIOR_ADMISSION_EXECUTED = 1,
    BML_BEHAVIOR_ADMISSION_QUEUED = 2
} BML_BehaviorAdmission;

typedef enum BML_BehaviorContinuation {
    BML_BEHAVIOR_CONTINUATION_NONE = 0,
    // The native CKBehavior remains active after Execute.  CK2 computes this
    // for both function-backed and graph-backed Behaviors.
    BML_BEHAVIOR_CONTINUATION_NATIVE = 1u << 0,
    // BML accepted a Pulse which cannot execute before a later game frame.
    BML_BEHAVIOR_CONTINUATION_QUEUED_INPUT = 1u << 1
} BML_BehaviorContinuation;

// Every offset below is relative to the first byte of the payload buffer passed
// to TakeFrames. Record arrays are naturally aligned. Every Pout ValueOffset is
// a multiple of BML_BEHAVIOR_VALUE_ALIGNMENT, including UTF-8 values.
//
// PoutRecord.Kind is a BML_BehaviorValueKind. Values use the following owned
// wire representation; integer words and IEEE-754 binary32 words are little
// endian and strings have no trailing NUL:
//   BOOL, INT32, FLOAT32                       4 bytes
//   UTF8                                      ValueSize bytes
//   VEC2                                      x,y (8 bytes)
//   VEC3, EULER                               x,y,z (12 bytes)
//   QUATERNION                                x,y,z,w (16 bytes)
//   RECT                                      left,top,right,bottom (16 bytes)
//   COLOR                                     r,g,b,a (16 bytes)
//   BOX                                       Min.x,y,z, Max.x,y,z (24 bytes)
//   MAT4                                      row-major m00..m33 (64 bytes)
//   OBJECT                                    Domain,Slot,Generation (12 bytes)
//   OBJECT_LIST                               zero or more consecutive OBJECTs
typedef struct BML_BehaviorRunFrame {
    uint32_t StructSize;
    uint64_t Sequence;
    uint64_t Frame;
    int32_t NativeResult;
    uint32_t Continuation;
    uint32_t Error;
    uint32_t OutOffset;
    uint32_t OutCount;
    uint32_t PoutOffset;
    uint32_t PoutCount;
    uint32_t DiagnosticOffset;
    uint32_t DiagnosticCount;
} BML_BehaviorRunFrame;

typedef struct BML_BehaviorOutRecord {
    uint32_t StructSize;
    int32_t Index;
    int32_t Occurrence;
    uint32_t NameOffset;
    uint32_t NameLength;
} BML_BehaviorOutRecord;

typedef struct BML_BehaviorPoutRecord {
    uint32_t StructSize;
    int32_t Index;
    int32_t Occurrence;
    BML_BehaviorGuid Type;
    uint32_t Kind;
    uint32_t NameOffset;
    uint32_t NameLength;
    uint32_t ValueOffset;
    uint32_t ValueSize;
} BML_BehaviorPoutRecord;

typedef struct BML_BehaviorDiagnosticRecord {
    uint32_t StructSize;
    uint32_t Error;
    uint32_t Phase;
    int32_t CkError;
    int32_t NativeResult;
    BML_BehaviorGuid Prototype;
    BML_BehaviorGuid Type;
    uint32_t MessageOffset;
    uint32_t MessageLength;
} BML_BehaviorDiagnosticRecord;

typedef enum BML_BehaviorPrototypeMatch {
    BML_BEHAVIOR_MATCH_PROTOTYPE = 1u << 0,
    BML_BEHAVIOR_MATCH_NAME = 1u << 1,
    BML_BEHAVIOR_MATCH_CATEGORY = 1u << 2,
    BML_BEHAVIOR_MATCH_PROVIDER = 1u << 3,
    BML_BEHAVIOR_MATCH_PROVIDER_GUID = 1u << 4,
    BML_BEHAVIOR_MATCH_COMPATIBLE_CLASS = 1u << 5,
    BML_BEHAVIOR_MATCH_REQUIRED_MANAGERS = 1u << 6
} BML_BehaviorPrototypeMatch;

typedef struct BML_BehaviorPrototypeQuery {
    uint32_t StructSize;
    uint32_t Match;
    BML_BehaviorGuid Prototype;
    BML_BehaviorString Name;
    BML_BehaviorString Category;
    BML_BehaviorString Provider;
    BML_BehaviorGuid ProviderGuid;
    int32_t CompatibleClass;
    uint32_t Reserved;
    const BML_BehaviorGuid *RequiredManagers;
    uint32_t RequiredManagerCount;
} BML_BehaviorPrototypeQuery;

typedef struct BML_BehaviorManagerInfo {
    uint32_t StructSize;
    BML_BehaviorGuid Guid;
    uint32_t Available;
} BML_BehaviorManagerInfo;

typedef struct BML_BehaviorPrototypeInfo {
    uint32_t StructSize;
    BML_BehaviorPrototypeRef Ref;
    BML_BehaviorGuid Provider;
    uint32_t Version;
    int32_t CompatibleClass;
    BML_BehaviorText Name;
    BML_BehaviorText Category;
    BML_BehaviorText ProviderName;
    BML_BehaviorText Author;
    BML_BehaviorText Description;
    uint32_t ManagerOffset;
    uint32_t ManagerCount;
} BML_BehaviorPrototypeInfo;

typedef enum BML_BehaviorLayoutOrigin {
    BML_BEHAVIOR_LAYOUT_DECLARED = 1,
    BML_BEHAVIOR_LAYOUT_LIVE = 2
} BML_BehaviorLayoutOrigin;

typedef enum BML_BehaviorKind {
    BML_BEHAVIOR_KIND_FUNCTION = 1,
    // The Prototype contributes lifecycle callbacks but no Execute function.
    // A live instance may remain callback-only or become graph-backed in CREATE.
    BML_BEHAVIOR_KIND_CALLBACK = 2,
    BML_BEHAVIOR_KIND_GRAPH = 3
} BML_BehaviorKind;

typedef enum BML_BehaviorSlotKind {
    BML_BEHAVIOR_SLOT_IN = 1,
    BML_BEHAVIOR_SLOT_OUT = 2,
    BML_BEHAVIOR_SLOT_PIN = 3,
    BML_BEHAVIOR_SLOT_POUT = 4,
    BML_BEHAVIOR_SLOT_SETTING = 5,
    BML_BEHAVIOR_SLOT_LOCAL = 6,
    BML_BEHAVIOR_SLOT_TARGET = 7
} BML_BehaviorSlotKind;

typedef enum BML_BehaviorSlotFlags {
    BML_BEHAVIOR_SLOT_DYNAMIC = 1u << 0,
    BML_BEHAVIOR_SLOT_VALUE_SUPPORTED = 1u << 1
} BML_BehaviorSlotFlags;

typedef struct BML_BehaviorSlotRecord {
    uint32_t StructSize;
    uint32_t Kind;
    uint32_t Flags;
    int32_t Index;
    int32_t Occurrence;
    BML_BehaviorGuid Type;
    uint32_t ValueKind;
    BML_BehaviorText Name;
    BML_BehaviorText TypeName;
} BML_BehaviorSlotRecord;

typedef struct BML_BehaviorLayout {
    uint32_t StructSize;
    uint32_t Origin;
    BML_BehaviorPrototypeRef Prototype;
    uint64_t LayoutGeneration;
    uint32_t Kind;
    // Reserved for future Layout facts; must be zero in v1.
    uint32_t Flags;
    int32_t CompatibleClass;
    uint32_t PrototypeFlags;
    uint32_t BehaviorFlags;
    BML_BehaviorGuid TargetType;
    BML_BehaviorText Name;
    BML_BehaviorText Category;
    BML_BehaviorText ProviderName;
    BML_BehaviorText Author;
    BML_BehaviorText Description;
    uint32_t ManagerOffset;
    uint32_t ManagerCount;
    uint32_t SlotOffset;
    uint32_t SlotCount;
} BML_BehaviorLayout;

typedef enum BML_BehaviorGraphView {
    BML_BEHAVIOR_GRAPH_LOGICAL = 1,
    BML_BEHAVIOR_GRAPH_LIVE = 2
} BML_BehaviorGraphView;

typedef enum BML_BehaviorTruth {
    BML_BEHAVIOR_FALSE = 0,
    BML_BEHAVIOR_TRUE = 1,
    BML_BEHAVIOR_UNKNOWN = 2
} BML_BehaviorTruth;

typedef struct BML_BehaviorGraphPort {
    uint32_t StructSize;
    uint64_t Node;
    uint64_t LayoutGeneration;
    uint32_t Kind;
    uint32_t Flags;
    int32_t Index;
    int32_t Occurrence;
    BML_BehaviorGuid Type;
    uint32_t Active;
    BML_BehaviorText Name;
} BML_BehaviorGraphPort;

// Why a Node appears in a snapshot. The Logical view reports only LOGICAL
// Nodes; the Live view also reports the Nodes Patches and Plans own.
typedef enum BML_BehaviorNodeRole {
    BML_BEHAVIOR_NODE_LOGICAL = 1,
    // A Block a Patch or Plan inserted as plumbing, such as a Hook Block.
    BML_BEHAVIOR_NODE_INFRASTRUCTURE = 2,
    // Infrastructure a Patch or Plan no longer uses but could not destroy,
    // such as a Node a revert conflict left behind.
    BML_BEHAVIOR_NODE_RETIRED = 3
} BML_BehaviorNodeRole;

typedef struct BML_BehaviorGraphNode {
    uint32_t StructSize;
    uint64_t Id;
    BML_ObjectRef Object;
    uint64_t Parent;
    // Zero-based position in the parent graph. The inspected root is -1.
    int32_t Index;
    // Zero-based occurrence among siblings with the same name.
    int32_t Occurrence;
    // A BML_BehaviorKind. Graph-backed Nodes are navigable with Inspect.
    uint32_t Kind;
    // A BML_BehaviorNodeRole.
    uint32_t Role;
    uint64_t LayoutGeneration;
    // Hash of the ordered port list: kind, index, occurrence, type, and name
    // of every port. A Node Pattern copies it to detect a changed interface.
    uint64_t Shape;
    BML_BehaviorGuid Prototype;
    int32_t Priority;
    uint32_t Active;
    BML_BehaviorText Name;
    uint32_t PortOffset;
    uint32_t PortCount;
} BML_BehaviorGraphNode;

typedef struct BML_BehaviorGraphLink {
    uint32_t StructSize;
    uint64_t Id;
    BML_ObjectRef Object;
    uint64_t SourceNode;
    uint32_t SourceKind;
    int32_t SourceIndex;
    uint64_t TargetNode;
    uint32_t TargetKind;
    int32_t TargetIndex;
    // Position in the source IO's traversal list. This order is independent
    // from the graph's Link collection order.
    int32_t SourceOrder;
    int32_t InitialDelay;
    int32_t RemainingDelay;
    uint32_t Pending;
} BML_BehaviorGraphLink;

// One CKParameterOperation owned by the graph. Function and the parameter
// type tuple identify the exact registered Virtools operation overload.
typedef struct BML_BehaviorGraphOperation {
    uint32_t StructSize;
    uint64_t Id;
    BML_ObjectRef Object;
    uint64_t Owner;
    BML_BehaviorGuid Function;
    BML_BehaviorGuid Result;
    BML_BehaviorGuid Input1;
    BML_BehaviorGuid Input2;
    BML_BehaviorText Name;
} BML_BehaviorGraphOperation;

// All offsets are relative to the payload passed to Inspect.
typedef struct BML_BehaviorGraph {
    uint32_t StructSize;
    uint32_t View;
    BML_ObjectRef Root;
    uint64_t Generation;
    uint64_t Fingerprint;
    uint32_t NodeOffset;
    uint32_t NodeCount;
    uint32_t LinkOffset;
    uint32_t LinkCount;
    uint32_t OperationOffset;
    uint32_t OperationCount;
} BML_BehaviorGraph;

typedef enum BML_BehaviorReadMode {
    BML_BEHAVIOR_READ_NON_FORCING = 1
} BML_BehaviorReadMode;

typedef enum BML_BehaviorValueState {
    BML_BEHAVIOR_VALUE_AVAILABLE = 1,
    BML_BEHAVIOR_VALUE_INDETERMINATE = 2,
    BML_BEHAVIOR_VALUE_UNSUPPORTED = 3
} BML_BehaviorValueState;

typedef enum BML_BehaviorValueRelation {
    BML_BEHAVIOR_VALUE_STORED = 1,
    BML_BEHAVIOR_VALUE_DIRECT = 2,
    BML_BEHAVIOR_VALUE_SHARED = 3,
    BML_BEHAVIOR_VALUE_OPERATION = 4
} BML_BehaviorValueRelation;

typedef struct BML_BehaviorGraphValue {
    uint32_t StructSize;
    uint32_t State;
    uint32_t Relation;
    BML_BehaviorGuid Type;
    uint32_t Kind;
    uint32_t ValueOffset;
    uint32_t ValueSize;
} BML_BehaviorGraphValue;

// When State is AVAILABLE, Kind is a BML_BehaviorValueKind and ValueOffset /
// ValueSize use the same aligned wire representation documented for
// BML_BehaviorPoutRecord. Other states carry no value bytes.

typedef enum BML_BehaviorWatchKind {
    BML_BEHAVIOR_WATCH_GRAPH = 1,
    BML_BEHAVIOR_WATCH_LAYOUT = 2,
    BML_BEHAVIOR_WATCH_SAMPLED_VALUE = 3
} BML_BehaviorWatchKind;

typedef struct BML_BehaviorWatchValue {
    uint32_t StructSize;
    uint32_t State;
    uint32_t Relation;
    BML_BehaviorValue Value;
} BML_BehaviorWatchValue;

typedef struct BML_BehaviorWatchEvent {
    uint32_t StructSize;
    uint32_t Kind;
    uint64_t Sequence;
    uint64_t Frame;
    uint64_t Before;
    uint64_t After;
    BML_BehaviorWatchValue PreviousValue;
    BML_BehaviorWatchValue CurrentValue;
} BML_BehaviorWatchEvent;

typedef enum BML_BehaviorWatchState {
    BML_BEHAVIOR_WATCH_ACTIVE = 1,
    BML_BEHAVIOR_WATCH_FAILED = 2
} BML_BehaviorWatchState;

typedef struct BML_BehaviorWatchInfo {
    uint32_t StructSize;
    uint32_t State;
    // Set when State is FAILED. The first callback or observation failure is
    // retained until CloseWatch; Message follows the Status truncation rule.
    BML_BehaviorStatus Diagnostic;
} BML_BehaviorWatchInfo;

typedef void (BML_BEHAVIOR_CALL *BML_BehaviorWatchRetain)(void *state);
typedef void (BML_BEHAVIOR_CALL *BML_BehaviorWatchRelease)(void *state);

typedef enum BML_BehaviorWatchResult {
    BML_BEHAVIOR_WATCH_OK = 0,
    // Stop this Watch. The Loader never allows an exception to escape through
    // the callback seam; any other return value is treated as ERROR as well.
    BML_BEHAVIOR_WATCH_ERROR = 1
} BML_BehaviorWatchResult;

typedef int (BML_BEHAVIOR_CALL *BML_BehaviorWatchCallback)(
    void *state, const BML_BehaviorWatchEvent *event);

// One callback owned by a Watch. Retain and Release are either both null for
// static State, or both non-null. A successful Watch retains once before the
// caller may release its reference, and releases once after CloseWatch or an
// automatic failure has reached a game-thread safe point and no invocation is
// active. Invoke runs on the game thread. It may call CloseWatch; that closes
// admission immediately without waiting for the current invocation. None of
// Retain, Release, or Invoke may unwind an exception through this C interface.
typedef struct BML_BehaviorWatchFunction {
    uint32_t StructSize;
    void *State;
    BML_BehaviorWatchRetain Retain;
    BML_BehaviorWatchRelease Release;
    BML_BehaviorWatchCallback Invoke;
} BML_BehaviorWatchFunction;

typedef struct BML_BehaviorWatchSpec {
    uint32_t StructSize;
    uint32_t Kind;
    uint32_t View;
    BML_ObjectRef Root;
    BML_ObjectRef Node;
    uint32_t SlotKind;
    uint64_t LayoutGeneration;
    BML_BehaviorSelector Slot;
    uint32_t Read;
} BML_BehaviorWatchSpec;

// A Plan owns a symbolic edit selected by an exact script name and applies it
// to every matching live instance. The
// Loader owns the installed edits and reconciles them as scripts load, reload,
// or are deleted, so a Plan outlives a level change while a Run does not.
typedef enum BML_BehaviorTargetSet {
    // Install into every live script that carries the name.
    BML_BEHAVIOR_TARGETS_EACH = 1,
    // Install into the single live script that carries the name. More than one
    // live match leaves the Plan Unsatisfied instead of choosing one.
    BML_BEHAVIOR_TARGETS_ONE = 2
} BML_BehaviorTargetSet;

typedef enum BML_BehaviorPlanState {
    // Accepted, and waiting for its first reconciliation pass. A Plan reads
    // this way between the call that submits it and the next frame.
    BML_BEHAVIOR_PLAN_RECONCILING = 1,
    // Installed into every current match.
    BML_BEHAVIOR_PLAN_ACTIVE = 2,
    // A pass ran and found no live match, or an ambiguous match under
    // BML_BEHAVIOR_TARGETS_ONE. The Plan is retained and reconsidered against
    // later worlds.
    BML_BEHAVIOR_PLAN_UNSATISFIED = 3,
    // At least one Script rule is installed while another rule is still
    // reconciling or unsatisfied.
    BML_BEHAVIOR_PLAN_PARTIAL = 4,
    BML_BEHAVIOR_PLAN_DISABLED = 5,
    // An instance could not be reverted. The Plan keeps its Hook state
    // alive because the game graph still refers to it.
    BML_BEHAVIOR_PLAN_CONFLICTED = 6,
    BML_BEHAVIOR_PLAN_RETIRING = 7
} BML_BehaviorPlanState;

// Failures retained by a Patch or Plan independently of its latest state.
// Apply is the first failure for the current requested definition. Restore is
// the failure currently preventing an installed definition from being
// restored. Either Status has Error == NONE when that fact is absent.
typedef struct BML_BehaviorFailures {
    uint32_t StructSize;
    BML_BehaviorStatus Apply;
    BML_BehaviorStatus Restore;
} BML_BehaviorFailures;

typedef struct BML_BehaviorPlanInfo {
    uint32_t StructSize;
    uint32_t State;
    // The world epoch this Plan was last reconciled against.
    uint64_t World;
    uint32_t Matches;
    uint32_t Instances;
    // Result of the most recent reconciliation pass, not why ReadPlan failed.
    // ReadPlanFailures preserves the rejected definition separately from a
    // later restoration conflict.
    BML_BehaviorStatus LastStatus;
} BML_BehaviorPlanInfo;

// A revisioned view of one live instance owned by a Plan rule. The
// record is opaque outside this Interface: pass it back unchanged when
// resolving a Node or reading/writing a Port. Any Plan replacement, world
// change, or instance rebuild makes an older record stale.
typedef struct BML_BehaviorPlanInstance {
    uint32_t StructSize;
    uint32_t Rule;
    uint64_t PlanRevision;
    // Opaque identity of the Edit definition installed for Rule.
    uint64_t Binding;
    uint64_t World;
    uint64_t Revision;
    uint64_t Identity;
    BML_ObjectRef Script;
} BML_BehaviorPlanInstance;

// State of one Patch applied to a specific live graph. Unlike a Plan, a Patch
// is not matched again after its graph is deleted or the world is reset.
typedef enum BML_BehaviorPatchState {
    BML_BEHAVIOR_PATCH_PENDING = 1,
    BML_BEHAVIOR_PATCH_ACTIVE = 2,
    BML_BEHAVIOR_PATCH_DISABLED = 3,
    BML_BEHAVIOR_PATCH_CLOSING = 4,
    BML_BEHAVIOR_PATCH_CONFLICTED = 5,
    BML_BEHAVIOR_PATCH_CLOSED = 6,
    BML_BEHAVIOR_PATCH_FAILED = 7
} BML_BehaviorPatchState;

typedef struct BML_BehaviorPatchInfo {
    uint32_t StructSize;
    uint32_t State;
    // Number of graph relations that could not be restored exactly.
    uint32_t Conflicts;
    uint32_t Reserved;
    // Result of the most recent reconciliation pass, not why ReadPatch failed.
    // ReadPatchFailures preserves the rejected definition separately from a
    // later restoration conflict.
    BML_BehaviorStatus LastStatus;
} BML_BehaviorPatchInfo;

typedef struct BML_BehaviorHookContext {
    uint32_t StructSize;
    uint32_t Flags;
    float DeltaTime;
    uint32_t Reserved;
    // The Hook Block instance being executed.
    BML_ObjectRef Block;
    // The root script that owns the Block, when the Loader can name it.
    BML_ObjectRef Script;
    // The object the Block is attached to.
    BML_ObjectRef Owner;
} BML_BehaviorHookContext;

// Return codes an author callback may report. Any other value is an explicit
// error and stops the enclosing chain: the Hook Block leaves every Out inactive
// and reports a behavior error to Virtools. CK2 itself discards a
// sub-behavior's return code, so inactive Outs are the only way to stop a chain.
typedef enum BML_BehaviorHookResult {
    BML_BEHAVIOR_HOOK_OK = 0,
    // Keep the Hook Block active for one more frame. Its Outs still activate.
    BML_BEHAVIOR_HOOK_AGAIN_NEXT_FRAME = 1,
    // The callback did not complete (for example it threw). The Loader keeps
    // the first fault as the Hook diagnostic, stops invoking this callback
    // occurrence, and lets the Hook Block stay transparent: its Outs activate
    // as if no callback ran, so one Mod's bug does not stop the host script's
    // chain. An explicit error return keeps stopping the chain and keeps the
    // callback installed.
    BML_BEHAVIOR_HOOK_FAULT = 2
} BML_BehaviorHookResult;

typedef void (BML_BEHAVIOR_CALL *BML_BehaviorHookRetain)(void *state);
typedef void (BML_BEHAVIOR_CALL *BML_BehaviorHookRelease)(void *state);
typedef int (BML_BEHAVIOR_CALL *BML_BehaviorHookCallback)(
    void *state, const BML_BehaviorHookContext *context);

// One author callback occurrence in an edit. Retain runs once while a Patch or
// Plan accepts the Hook, so the caller may drop its own reference as soon as
// the call returns, and Release runs once the Loader has retired the occurrence
// and dropped every instance of it. A rejected edit retains nothing it has
// not already released. Invoke runs on the game thread inside the behavior
// execution the game itself drives. It may close the Patch, Plan, or Session
// that owns it: admission closes immediately, the request never waits for the
// current invocation, and native teardown plus Release finish later at a
// game-thread safe point.
typedef struct BML_BehaviorHookFunction {
    uint32_t StructSize;
    void *State;
    BML_BehaviorHookRetain Retain;
    BML_BehaviorHookRelease Release;
    BML_BehaviorHookCallback Invoke;
} BML_BehaviorHookFunction;

// A Hook Block activates every Out after a callback that did not report an
// error. MANUAL_OUTPUTS leaves the Outs to the callback, which activates the
// ones it chooses on the Block its Hook context names. Either way a Block
// whose callback did not complete, because it faulted or its Run is closing,
// passes the activation through to every Out.
typedef enum BML_BehaviorHookBlockFlags {
    BML_BEHAVIOR_HOOK_BLOCK_MANUAL_OUTPUTS = 1u << 0
} BML_BehaviorHookBlockFlags;

// The shape of one Hook Block a Session places in a live graph. Inputs and
// Outputs are port counts of at most BML_BEHAVIOR_HOOK_BLOCK_MAX_PORTS each.
#define BML_BEHAVIOR_HOOK_BLOCK_MAX_PORTS 256u
typedef struct BML_BehaviorHookBlock {
    uint32_t StructSize;
    uint32_t Inputs;
    uint32_t Outputs;
    uint32_t Flags;
} BML_BehaviorHookBlock;

// Cross-Mod overlay ordering on one spliced link, by Patch identity. A Patch
// no one submitted does not constrain anything.
typedef enum BML_BehaviorOrderKind {
    BML_BEHAVIOR_ORDER_BEFORE = 1,
    BML_BEHAVIOR_ORDER_AFTER = 2
} BML_BehaviorOrderKind;

typedef struct BML_BehaviorEditOrder {
    uint32_t StructSize;
    uint32_t Kind;
    BML_BehaviorString Owner;
    BML_BehaviorString Name;
} BML_BehaviorEditOrder;

// One native CKParameterOperation overload. Operation identifies the
// registered Virtools operation type; the three parameter type GUIDs select
// its concrete function. A zero input type means that input is absent.
typedef struct BML_BehaviorOperationSpec {
    uint32_t StructSize;
    BML_BehaviorGuid Operation;
    BML_BehaviorGuid Result;
    BML_BehaviorGuid Input1;
    BML_BehaviorGuid Input2;
} BML_BehaviorOperationSpec;

// Steps name each other through caller-assigned handles in one namespace per
// edit. Handle 1 always denotes the target graph itself; every other handle
// must be defined by an earlier step before a later step reads it.
#define BML_BEHAVIOR_EDIT_GRAPH 1u

// A node named by one Edit graph scope. Handle 1 names that scope's root, so
// Graph is part of the identity rather than optional context.
typedef struct BML_BehaviorNodeRef {
    uint32_t StructSize;
    uint32_t Graph;
    uint32_t Handle;
    // Opaque identity assigned to the Edit that owns Handle.
    uint64_t Binding;
} BML_BehaviorNodeRef;

// A port of a node. Kind is a BML_BehaviorSlotKind naming which interface of
// Handle to address. A zero Kind means Handle is itself a port defined by an
// earlier BML_BEHAVIOR_EDIT_APPEND_SLOT, which is the only way to address an
// appended slot: an appended slot has no author-visible index until the edit
// is compiled against a live graph.
typedef struct BML_BehaviorPortRef {
    uint32_t StructSize;
    // Graph scope containing Handle.
    uint32_t Graph;
    uint32_t Handle;
    uint32_t Kind;
    // Opaque identity assigned to the Edit that owns Handle.
    uint64_t Binding;
    // The Virtools parameter type expected of a Pin, Pout, or Local port. A
    // zero type accepts whatever the live slot declares.
    BML_BehaviorGuid Type;
    BML_BehaviorSelector Slot;
} BML_BehaviorPortRef;

// The conditions one Node must satisfy. Every nonzero field must match. A
// Node Pattern with no condition at all is rejected where one is required.
typedef struct BML_BehaviorNodePattern {
    uint32_t StructSize;
    // A BML_BehaviorKind, or zero for any kind.
    uint32_t Kind;
    // Which sibling to take. A name selector also filters by name before the
    // occurrence is counted.
    BML_BehaviorSelector Selector;
    // Prototype GUID, or zero for any Prototype.
    BML_BehaviorGuid Prototype;
    // A snapshot BML_BehaviorGraphNode Shape, or zero for any port list.
    uint64_t Shape;
    // Exact Node name, or empty. Used with an INDEX selector to check that a
    // snapshot position still holds the Behavior the author read.
    BML_BehaviorString Name;
} BML_BehaviorNodePattern;

typedef enum BML_BehaviorEditKind {
    // Result names the one existing node matching the Pattern in Operand.
    BML_BEHAVIOR_EDIT_REQUIRE_NODE = 1,
    // Result names the one existing link from Source to Sink.
    BML_BEHAVIOR_EDIT_REQUIRE_LINK = 2,
    // Result names the unique non-branching path leaving Source.
    BML_BEHAVIOR_EDIT_FOLLOW = 3,
    // Result names a new Block created from the Block in Operand.
    BML_BEHAVIOR_EDIT_ADD_BLOCK = 4,
    // Result names a slot appended to Target, of SlotKind, called Name. A
    // Local may be appended to the graph root or to a Block created by this
    // same edit, never to a borrowed child node.
    BML_BEHAVIOR_EDIT_APPEND_SLOT = 5,
    // Adds a behavior link from Source to Sink with a delay of Number.
    BML_BEHAVIOR_EDIT_FLOW = 6,
    // Writes the Value in Operand into Sink.
    BML_BEHAVIOR_EDIT_BIND_VALUE = 7,
    // Makes Sink read Source directly.
    BML_BEHAVIOR_EDIT_BIND_PORT = 8,
    // Makes Sink share the parameter Source reads.
    BML_BEHAVIOR_EDIT_SHARE = 9,
    // Copies Source into Sink after each execution of the node owning Source.
    BML_BEHAVIOR_EDIT_PUSH = 10,
    // Inserts the Hook in Operand on every link leaving Source.
    BML_BEHAVIOR_EDIT_TAP = 11,
    // Inserts the Hook in Operand at the end of the path named by Target.
    BML_BEHAVIOR_EDIT_AFTER = 12,
    // Reroutes the link named by Target through Node, or through the Sink and
    // Source ports when Node is zero, keeping the delay of that link.
    BML_BEHAVIOR_EDIT_SPLICE = 13,
    // Result names the existing node the Object in Operand refers to. The
    // node must live directly inside the target graph.
    BML_BEHAVIOR_EDIT_USE_NODE = 14,
    // Result names the existing behavior link the Object in Operand refers to.
    BML_BEHAVIOR_EDIT_USE_LINK = 15,
    // Inserts the Hook in Operand inside the link named by Target, so the
    // callback runs before the node that link feeds. The Hook Block is
    // infrastructure and does not appear in the Logical view of the graph.
    BML_BEHAVIOR_EDIT_BEFORE = 16,
    // Sends the link named by Target to Sink instead of its own destination.
    // Unlike a splice the original destination is dropped while the patch is
    // open, so the Logical view of the graph reports the new one. Only one
    // patch at a time may redirect one link.
    BML_BEHAVIOR_EDIT_REDIRECT = 17,
    // Result names a CKParameterOperation owned by the target graph, created
    // from the Operation in Operand. Its inputs and result are addressed as
    // Pin 0, Pin 1, and Pout 0 on Result.
    BML_BEHAVIOR_EDIT_ADD_OPERATION = 18,
    // Replaces the existing child Node named by Target with the Block in
    // Operand. Result names the replacement. The two Nodes must expose the
    // same public control and parameter interface; private Settings and
    // Locals are owned by their respective Blocks and are not copied.
    BML_BEHAVIOR_EDIT_REPLACE_BLOCK = 19,
    // Removes the existing child Node named by Target, together with every
    // behavior link entering or leaving it. The Patch keeps the exact native
    // objects, disconnects the Links while they are parked, and restores their
    // original endpoints when it closes; it does not destroy the Node.
    // The Node, its control ports, and every incident Link source must be idle.
    // A Link with an in-flight activation delay cannot be removed.
    BML_BEHAVIOR_EDIT_REMOVE_NODE = 20,
    // Result names a graph scope rooted at the graph-backed Node in Target.
    BML_BEHAVIOR_EDIT_ENTER_GRAPH = 21,
    // Result names a new graph-backed child Node in the current graph scope,
    // called Name, with a priority of Number.
    BML_BEHAVIOR_EDIT_ADD_GRAPH = 22,
    // Adds an exact port-count condition to the Node Pattern named by Target.
    // SlotKind selects the port family and Number carries the non-negative
    // count. The step defines no handle.
    BML_BEHAVIOR_EDIT_PATTERN_PORT_COUNT = 23,
    // Adds an observed-value condition to the Node Pattern owning Sink.
    // The Value in Operand is compared through the registered Virtools value
    // form of the port. The step defines no handle.
    BML_BEHAVIOR_EDIT_PATTERN_PORT_VALUE = 24,
    // Result names the Node reached by the unique Link leaving Source. When
    // Operand names a Node Pattern, only Links whose destination Node matches
    // that Pattern participate in the uniqueness check.
    BML_BEHAVIOR_EDIT_NEXT_NODE = 25,
    // Result names the Node feeding the unique Link entering Sink. When
    // Operand names a Node Pattern, only Links whose source Node matches that
    // Pattern participate in the uniqueness check.
    BML_BEHAVIOR_EDIT_PREVIOUS_NODE = 26,
    // Result names the unique Link leaving Source.
    BML_BEHAVIOR_EDIT_LEAVING_LINK = 27,
    // Result names the unique Link entering Sink.
    BML_BEHAVIOR_EDIT_ENTERING_LINK = 28,
    // Result names the unique Link leaving Source and entering any In of the
    // Node named by Target.
    BML_BEHAVIOR_EDIT_LINK_TO_NODE = 29,
    // Sends the Link named by Target to the same destination as the Link
    // named by Node. The destination Link itself is not changed.
    BML_BEHAVIOR_EDIT_REDIRECT_TO_LINK = 30,
    // Result names every child Node matching the Pattern in Operand, in
    // native child index order. At least one Node must match. Actions using
    // one of its ports are repeated for every matched Node.
    BML_BEHAVIOR_EDIT_EACH_NODE = 31,
    // Moves the existing Link named by Target to Source and Sink. The Link
    // object and its current activation delay are preserved. Like FLOW, a
    // newly introduced same-frame cycle requires CONFIRM_CYCLE.
    BML_BEHAVIOR_EDIT_RECONNECT = 32,
    // Writes the Value in Operand through the parameter currently read by
    // Sink without changing its direct/shared source relation. The previous
    // value is restored when the Patch closes.
    BML_BEHAVIOR_EDIT_SET_VALUE = 33,
    // Inserts the Hook in Operand in a new control-flow route from Source to
    // Sink. The callback runs after Source fires and before Sink is
    // activated. The Hook Block and both connecting Links are hidden from the
    // Logical view.
    BML_BEHAVIOR_EDIT_FLOW_HOOK = 34
} BML_BehaviorEditKind;

typedef enum BML_BehaviorEditFlags {
    // BML_BEHAVIOR_EDIT_REQUIRE_LINK matches Number as the delay as well as
    // its endpoints.
    BML_BEHAVIOR_EDIT_HAS_DELAY = 1u << 0,
    // BML_BEHAVIOR_EDIT_FLOW and BML_BEHAVIOR_EDIT_RECONNECT may close a
    // same-frame cycle. Without this the edit is rejected instead.
    BML_BEHAVIOR_EDIT_CONFIRM_CYCLE = 1u << 1,
} BML_BehaviorEditFlags;

// One step of an edit program. Only the fields its Kind documents are read,
// and the whole program is validated before any of it reaches a live graph.
// Source, Sink, and Operand are one-based indices into the pools of the
// owning BML_BehaviorEditProgram; zero means absent.
typedef struct BML_BehaviorEditStep {
    uint32_t StructSize;
    uint32_t Kind;
    // Graph scope containing this step. BML_BEHAVIOR_EDIT_GRAPH is the root.
    uint32_t Graph;
    // The handle this step defines, or zero for a step that defines none.
    uint32_t Result;
    uint32_t Flags;
    // The node, link, or path this step reads.
    uint32_t Target;
    // The Block a splice routes through, or the destination Link used by
    // REDIRECT_TO_LINK.
    uint32_t Node;
    // Entries in Ports.
    uint32_t Source;
    uint32_t Sink;
    // An entry in the pool the Kind reads: Patterns, Blocks, Values, Hooks,
    // Objects, or Operations. SPLICE, REDIRECT, and REDIRECT_TO_LINK name
    // their first entry in Orders and carry the entry count in Number.
    uint32_t Operand;
    // BML_BehaviorSlotKind of an appended slot or a port-count condition.
    uint32_t SlotKind;
    // A link delay, a graph priority, a port count, or an order count.
    int32_t Number;
    // Virtools parameter type of an appended Pin, Pout, or Local.
    BML_BehaviorGuid Type;
    // Name of an appended slot or an added graph.
    BML_BehaviorString Name;
} BML_BehaviorEditStep;

// One edit program. Steps read their operands from the pools by index, so a
// record appears once however many steps use it. The Loader deep-copies
// everything it keeps before the call that receives the program returns.
typedef struct BML_BehaviorEditProgram {
    uint32_t StructSize;
    const BML_BehaviorEditStep *Steps;
    uint32_t StepCount;
    const BML_BehaviorPortRef *Ports;
    uint32_t PortCount;
    const BML_BehaviorValue *Values;
    uint32_t ValueCount;
    const BML_BehaviorNodePattern *Patterns;
    uint32_t PatternCount;
    // Complete configured Blocks. Each Prototype provider generation must
    // already be resolved.
    const BML_BehaviorBlock *Blocks;
    uint32_t BlockCount;
    const BML_BehaviorHookFunction *Hooks;
    uint32_t HookCount;
    const BML_BehaviorEditOrder *Orders;
    uint32_t OrderCount;
    // Nodes and links a USE step names. Identity is resolved once, against
    // the graph this program is applied to, so a Plan cannot carry it across
    // worlds.
    const BML_ObjectRef *Objects;
    uint32_t ObjectCount;
    // Concrete native operation overloads created by ADD_OPERATION.
    const BML_BehaviorOperationSpec *Operations;
    uint32_t OperationCount;
} BML_BehaviorEditProgram;

// One exact live Graph and its owned Edit program. Fingerprint is the logical
// snapshot fingerprint observed by the author; Apply rejects a changed Graph
// instead of compiling the Edit against a different topology.
typedef struct BML_BehaviorGraphEdit {
    uint32_t StructSize;
    uint32_t Reserved;
    BML_ObjectRef Graph;
    uint64_t Fingerprint;
    // Nonzero caller identity copied into Node/Port bindings. It must not be
    // reused while the resulting Patch handle is alive.
    uint64_t Binding;
    BML_BehaviorEditProgram Program;
} BML_BehaviorGraphEdit;

// One Script rule and its owned Edit program.
typedef struct BML_BehaviorScriptEdit {
    uint32_t StructSize;
    uint32_t Targets;
    BML_BehaviorString Script;
    // Nonzero caller identity copied into Plan instance snapshots. It must not
    // be reused while the resulting Plan handle is alive.
    uint64_t Binding;
    BML_BehaviorEditProgram Program;
} BML_BehaviorScriptEdit;

typedef struct BML_BehaviorScriptSpec {
    uint32_t StructSize;
    BML_ObjectRef Owner;
    BML_BehaviorString Name;
    int32_t Priority;
    // The complete initial graph. Handle BML_BEHAVIOR_EDIT_GRAPH denotes the
    // new Script root. The Loader validates and applies every step before it
    // publishes the Script or returns its handle.
    BML_BehaviorEditProgram Program;
} BML_BehaviorScriptSpec;

typedef struct BML_BehaviorPlanSpec {
    uint32_t StructSize;
    uint32_t Reserved;
    // Names this Plan within the owner of the Session. Submitting a name that
    // is already live replaces the Plan carrying it.
    BML_BehaviorString Name;
    const BML_BehaviorScriptEdit *Edits;
    uint32_t EditCount;
    uint32_t Reserved2;
} BML_BehaviorPlanSpec;

// Applies one edit program to this exact live graph. The graph is resolved and
// the entire program is compiled before native mutation begins. Name identifies
// the Patch within the Session owner for ordering and conflict detection.
typedef struct BML_BehaviorPatchSpec {
    uint32_t StructSize;
    uint32_t Reserved;
    BML_BehaviorString Name;
    const BML_BehaviorGraphEdit *Edits;
    uint32_t EditCount;
    uint32_t Reserved2;
} BML_BehaviorPatchSpec;

typedef enum BML_BehaviorEditOwnership {
    BML_BEHAVIOR_EDIT_OWNED_BY_GRAPH = 1,
    BML_BEHAVIOR_EDIT_OWNED_BY_SUBMISSION = 2
} BML_BehaviorEditOwnership;

// Exactly one target array is supplied. Graphs form a single exact batch;
// Script rules apply once per matching graph instance.
#define BML_BEHAVIOR_SUBMIT_DISABLED 1u

typedef struct BML_BehaviorSubmissionSpec {
    uint32_t StructSize;
    uint32_t Ownership;
    BML_BehaviorString Name;
    const BML_BehaviorGraphEdit *Graphs;
    const BML_BehaviorScriptEdit *Scripts;
    uint32_t Count;
    uint32_t Reserved; // 1.3: may contain BML_BEHAVIOR_SUBMIT_DISABLED for SubmitEdit.
} BML_BehaviorSubmissionSpec;

typedef enum BML_BehaviorSubmissionState {
    BML_BEHAVIOR_SUBMISSION_PENDING = 1,
    BML_BEHAVIOR_SUBMISSION_APPLIED = 2,
    BML_BEHAVIOR_SUBMISSION_FAILED = 3,
    BML_BEHAVIOR_SUBMISSION_DISABLED = 4,
    BML_BEHAVIOR_SUBMISSION_PARTIAL = 5,
    BML_BEHAVIOR_SUBMISSION_CLOSING = 6,
    BML_BEHAVIOR_SUBMISSION_CONFLICTED = 7
} BML_BehaviorSubmissionState;

typedef struct BML_BehaviorSubmissionInfo {
    uint32_t StructSize;
    uint32_t State;
    BML_BehaviorStatus ApplyFailure;
    BML_BehaviorStatus RestoreFailure;
    uint32_t RequestedEnabled;
} BML_BehaviorSubmissionInfo;

#define BML_BEHAVIOR_SUBMISSION_INFO_1_2_SIZE offsetof(BML_BehaviorSubmissionInfo, RequestedEnabled)

// Initialized by FindInstallation. Every access validates this receipt
// against the submission, graph identity, and installation generation.
typedef struct BML_BehaviorInstallation {
    uint32_t StructSize;
    uint32_t Reserved;
    BML_ObjectRef Graph;
    uint64_t Id;
    uint64_t World;
    uint64_t Revision;
    uint64_t Binding;
} BML_BehaviorInstallation;

// Selects how ReadSlotValue / WriteSlotValue resolves a slot's parameter.
typedef enum BML_BehaviorSlotSource {
    // Slot's own stored parameter (Local/Setting/Pout) or Pin/Target's RealSource.
    BML_BEHAVIOR_SOURCE_REAL = 0,
    // Pin/Target's immediate CKParameterIn::GetDirectSource() only.
    BML_BEHAVIOR_SOURCE_DIRECT = 1,
    // Pin/Target's CKParameterIn::GetSharedSource()->GetRealSource() only.
    BML_BEHAVIOR_SOURCE_SHARED = 2,
    // Pout's outgoing destination CKParameterOut::GetDestination(DestinationIndex).
    BML_BEHAVIOR_SOURCE_DESTINATION = 3
} BML_BehaviorSlotSource;

typedef enum BML_BehaviorWriteFlag {
    BML_BEHAVIOR_WRITE_NONE = 0,
    // When writing a Pout, propagate the written value to all outgoing destinations.
    // When unset, writes only the Pout's own storage without pushing to destinations.
    BML_BEHAVIOR_WRITE_PROPAGATE = 1u << 0
} BML_BehaviorWriteFlag;

typedef enum BML_BehaviorActivateFlag {
    BML_BEHAVIOR_ACTIVATE_NONE = 0,
    // Activate the target node itself (CKBehavior::Activate(TRUE)).
    BML_BEHAVIOR_ACTIVATE_NODE = 1u << 0,
    // Activate the enclosing parent graph node (CKBehavior::GetParent()->Activate(TRUE)).
    BML_BEHAVIOR_ACTIVATE_PARENT = 1u << 1,
    // Activate a top-level script in the current scene with reset.
    BML_BEHAVIOR_ACTIVATE_SCENE_RESET = 1u << 2
} BML_BehaviorActivateFlag;

// Live activity snapshot of one Behavior node (game-thread, world-bound).
typedef struct BML_BehaviorNodeState {
    uint32_t StructSize;
    uint32_t Active;
    uint32_t InputCount;
    uint32_t OutputCount;
    uint64_t ActiveInputsMask;
    uint64_t ActiveOutputsMask;
    uint64_t LayoutGeneration;
    uint32_t QuerySlotActive;
    uint32_t Reserved;
} BML_BehaviorNodeState;

// Checked imperative activation request for an existing live Behavior node or script.
typedef struct BML_BehaviorActivateRequest {
    uint32_t StructSize;
    BML_ObjectRef Node;
    uint64_t LayoutGeneration;
    int32_t InputIndex;
    uint32_t Flags;
} BML_BehaviorActivateRequest;

// Checked target for ReadSlotValue / WriteSlotValue on a live Behavior node.
typedef struct BML_BehaviorSlotTarget {
    uint32_t StructSize;
    BML_ObjectRef Node;
    uint64_t LayoutGeneration;
    uint32_t SlotKind;
    uint32_t SourceMode;
    int32_t DestinationIndex;
    uint32_t Flags;
    BML_BehaviorSelector Slot;
} BML_BehaviorSlotTarget;

typedef struct BML_BehaviorInterfaceV2 {
    BML_InterfaceHeader Header;

    // Every function in this Interface must be called on the game thread. A
    // call from any other thread returns BML_ERROR_WRONG_THREAD and changes
    // nothing. The six Close functions close new admission immediately and
    // never wait for a running callback or Execute; native teardown and
    // callback Release finish at a later safe point. Repeating CloseSession,
    // CloseRun, or CloseWatch with the same non-null stale handle is harmless
    // and returns BML_OK.
    //
    // On BML+ 0.3, pass zero for a single-Mod DLL or the registered IMod*
    // converted through uintptr_t. The loader also verifies the caller module.
    // Every successful Call, Start, or Spawn returns a Run that owns one
    // native Behavior instance until CloseRun, session/owner retirement, or
    // world reset. Run state and TakeFrames never imply native teardown.
    int (BML_BEHAVIOR_CALL *OpenSession)(BML_ModContextHandle ctx,
                                          BML_BehaviorSession *outSession,
                                          BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *CloseSession)(BML_BehaviorSession session);
    int (BML_BEHAVIOR_CALL *Call)(BML_BehaviorSession session,
                                  BML_ObjectRef owner,
                                  const BML_BehaviorBlock *block,
                                  const BML_BehaviorFramePolicy *frames,
                                  const BML_BehaviorSelector *input,
                                  BML_BehaviorRun *outRun,
                                  BML_BehaviorRunInfo *info,
                                  BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *Start)(BML_BehaviorSession session,
                                   BML_ObjectRef owner,
                                   const BML_BehaviorBlock *block,
                                   const BML_BehaviorFramePolicy *frames,
                                   const BML_BehaviorSelector *input,
                                   BML_BehaviorRun *outRun,
                                   BML_BehaviorRunInfo *info,
                                   BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *Spawn)(BML_BehaviorSession session,
                                   BML_ObjectRef owner,
                                   const BML_BehaviorBlock *block,
                                   const BML_BehaviorFramePolicy *frames,
                                   BML_BehaviorRun *outRun,
                                   BML_BehaviorRunInfo *info,
                                   BML_BehaviorStatus *status);
    // Continue accepts only a pending Call. Once accepted, the same Run becomes
    // a managed Task; ReadRun subsequently reports BML_BEHAVIOR_RUN_TASK.
    int (BML_BEHAVIOR_CALL *Continue)(BML_BehaviorRun run,
                                      BML_BehaviorRunInfo *info,
                                      BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *Pulse)(BML_BehaviorRun run,
                                   const BML_BehaviorSelector *input,
                                   uint32_t *admission,
                                   BML_BehaviorRunInfo *info,
                                   BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *ReadRun)(BML_BehaviorRun run,
                                     BML_BehaviorRunInfo *info,
                                     BML_BehaviorStatus *status);
    // TakeFrames is all-or-nothing and consuming only on success. The first call
    // may pass zero capacities to obtain the complete required counts and size;
    // BML_ERROR_BUFFER_TOO_SMALL writes neither records nor payload and consumes
    // nothing. A successful call writes complete Frames in Sequence order and
    // atomically consumes exactly that batch.
    int (BML_BEHAVIOR_CALL *TakeFrames)(BML_BehaviorRun run,
                                        BML_BehaviorRunFrame *headers,
                                        uint32_t headerCapacity,
                                        uint32_t headerStride,
                                        void *payload,
                                        uint32_t payloadCapacity,
                                        uint32_t *outHeaderCount,
                                        uint32_t *outPayloadSize,
                                        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *CloseRun)(BML_BehaviorRun run);
    // Discovery and Layout reads use an all-or-nothing caller-buffer protocol.
    // On BML_ERROR_BUFFER_TOO_SMALL they report the complete required counts
    // and payload size without writing a partial record or payload.
    int (BML_BEHAVIOR_CALL *FindPrototypes)(
        BML_BehaviorSession session,
        const BML_BehaviorPrototypeQuery *query,
        BML_BehaviorPrototypeInfo *prototypes,
        uint32_t prototypeCapacity,
        uint32_t prototypeStride,
        void *payload,
        uint32_t payloadCapacity,
        uint32_t *outPrototypeCount,
        uint32_t *outPayloadSize,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *ReadDeclaredLayout)(
        BML_BehaviorSession session,
        const BML_BehaviorPrototypeRef *prototype,
        BML_BehaviorLayout *layout,
        void *payload,
        uint32_t payloadCapacity,
        uint32_t *outPayloadSize,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *ReadLiveLayout)(
        BML_BehaviorRun run,
        BML_BehaviorLayout *layout,
        void *payload,
        uint32_t payloadCapacity,
        uint32_t *outPayloadSize,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *Inspect)(
        BML_BehaviorSession session,
        BML_ObjectRef root,
        uint32_t view,
        BML_BehaviorGraph *graph,
        void *payload,
        uint32_t payloadCapacity,
        uint32_t *outPayloadSize,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *ReadNodeLayout)(
        BML_BehaviorSession session,
        BML_ObjectRef node,
        BML_BehaviorLayout *layout,
        void *payload,
        uint32_t payloadCapacity,
        uint32_t *outPayloadSize,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *ReadValue)(
        BML_BehaviorSession session,
        BML_ObjectRef node,
        uint32_t slotKind,
        uint64_t layoutGeneration,
        const BML_BehaviorSelector *slot,
        uint32_t read,
        BML_BehaviorGraphValue *value,
        void *payload,
        uint32_t payloadCapacity,
        uint32_t *outPayloadSize,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *Watch)(
        BML_BehaviorSession session,
        const BML_BehaviorWatchSpec *spec,
        const BML_BehaviorWatchFunction *callback,
        BML_BehaviorWatch *outWatch,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *CloseWatch)(BML_BehaviorWatch watch);
    // A Plan is submitted once and reconciled by the Loader from then on.
    // SubmitPlan validates the whole edit program before accepting it, so a
    // Plan that was accepted is well formed even while it is Unsatisfied.
    int (BML_BEHAVIOR_CALL *SubmitPlan)(BML_BehaviorSession session,
                                        const BML_BehaviorPlanSpec *spec,
                                        BML_BehaviorPlan *outPlan,
                                        BML_BehaviorPlanInfo *info,
                                        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *ReadPlan)(BML_BehaviorSession session,
                                      BML_BehaviorPlan plan,
                                      BML_BehaviorPlanInfo *info,
                                      BML_BehaviorStatus *status);
    // Retires every instance the Plan still owns. BML_ERROR_BUSY means an
    // inverse is waiting for the next safe point.
    // A graph conflict returns an error and leaves the Plan readable. Once
    // ClosePlan has been accepted, the Loader retries unfinished inverses at
    // safe points.
    int (BML_BEHAVIOR_CALL *ClosePlan)(BML_BehaviorSession session,
                                       BML_BehaviorPlan plan);
    // Reads the native Behavior owned by a Run as a graph. This avoids a
    // separate Scene lookup and names the same instance used by ReadLiveLayout,
    // Pulse, and TakeFrames.
    int (BML_BEHAVIOR_CALL *InspectRun)(
        BML_BehaviorRun run,
        uint32_t view,
        BML_BehaviorGraph *graph,
        void *payload,
        uint32_t payloadCapacity,
        uint32_t *outPayloadSize,
        BML_BehaviorStatus *status);
    // Set writes a Pin or Local. Bind connects a Pin to a live Virtools
    // parameter using direct-source or shared-source semantics.
    int (BML_BEHAVIOR_CALL *Set)(
        BML_BehaviorRun run,
        const BML_BehaviorSlotRef *slot,
        const BML_BehaviorValue *value,
        uint64_t *outLayoutGeneration,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *Bind)(
        BML_BehaviorRun run,
        const BML_BehaviorSlotRef *slot,
        const BML_BehaviorValueRef *source,
        uint32_t relation,
        uint64_t *outLayoutGeneration,
        BML_BehaviorStatus *status);
    // Each non-empty stage is written against the current Layout and followed
    // by one CKM_BEHAVIORSETTINGSEDITED. Existing Target, Pin, and Local
    // bindings are then restored against the resulting Layout. Once native
    // mutation begins, any failure makes the Run FAILED and closes further
    // mutation and execution admission while preserving the first Status.
    int (BML_BEHAVIOR_CALL *Configure)(
        BML_BehaviorRun run,
        const BML_BehaviorSettingStage *stages,
        uint32_t stageCount,
        uint64_t *outLayoutGeneration,
        BML_BehaviorStatus *status);
    // A Patch targets one live graph and is never reconciled against later
    // worlds. It uses the same edit program as a Plan.
    int (BML_BEHAVIOR_CALL *ApplyPatch)(
        BML_BehaviorSession session,
        const BML_BehaviorPatchSpec *spec,
        BML_BehaviorPatch *outPatch,
        BML_BehaviorPatchInfo *info,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *ReadPatch)(
        BML_BehaviorSession session,
        BML_BehaviorPatch patch,
        BML_BehaviorPatchInfo *info,
        BML_BehaviorStatus *status);
    // Stops callback admission immediately. BML_ERROR_BUSY means restoration
    // will continue at the next safe point. A revert conflict returns an error
    // and keeps the Patch readable; the Loader also retries the requested
    // retirement at later safe points.
    int (BML_BEHAVIOR_CALL *ClosePatch)(BML_BehaviorSession session,
                                        BML_BehaviorPatch patch);
    // Reads the retained state of a live Watch. A callback ERROR or exception
    // makes the Watch FAILED, closes further callback admission, and remains
    // observable here until CloseWatch retires the handle.
    int (BML_BEHAVIOR_CALL *ReadWatch)(BML_BehaviorWatch watch,
                                       BML_BehaviorWatchInfo *info,
                                       BML_BehaviorStatus *status);
    // Issues a reference for a CK object the caller already holds, named by
    // its CK_ID. This is how a Mod that received a CKBehavior from the game
    // enters the Behavior interface without searching for it by name. An
    // unknown or already destroyed ID is BML_ERROR_NOT_FOUND.
    int (BML_BEHAVIOR_CALL *Reference)(BML_BehaviorSession session,
                                       uint32_t object,
                                       BML_ObjectRef *outReference,
                                       BML_BehaviorStatus *status);
    // Reads back the live node an applied edit program named, by the handle
    // the program gave it. BML_ERROR_BUSY means the Patch has not reached its
    // safe point yet, so no live node exists to name.
    int (BML_BEHAVIOR_CALL *ResolvePatchNode)(BML_BehaviorSession session,
                                              BML_BehaviorPatch patch,
                                              const BML_BehaviorNodeRef *node,
                                              BML_ObjectRef *outNode,
                                              BML_BehaviorStatus *status);
    // Parks a Block inside the live graph Graph names and returns a Run for
    // it. The graph does not activate a parked Block, so this Run is what
    // drives it: Set writes its Pins, Pulse runs it once, and CloseRun removes
    // it from the graph again. Graph must name a CKBehavior that owns
    // sub-behaviors.
    int (BML_BEHAVIOR_CALL *AttachBlock)(BML_BehaviorSession session,
                                         BML_ObjectRef graph,
                                         const BML_BehaviorBlock *block,
                                         const BML_BehaviorFramePolicy *frames,
                                         BML_BehaviorRun *outRun,
                                         BML_BehaviorRunInfo *info,
                                         BML_BehaviorStatus *status);
    // Creates an inactive top-level Virtools Script and applies its initial
    // graph as one admission. Owner must be a live CKBeObject in the current
    // Scene. AddScript establishes both owner and scene membership. Failure
    // returns no Script handle and retires the unpublished root; success
    // leaves the initial graph owned by the Script until CloseScript,
    // Session/Mod retirement, external deletion, or world reset.
    int (BML_BEHAVIOR_CALL *CreateScript)(
        BML_BehaviorSession session,
        const BML_BehaviorScriptSpec *spec,
        BML_BehaviorScript *outScript,
        BML_BehaviorScriptInfo *info,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *ReadScript)(
        BML_BehaviorSession session,
        BML_BehaviorScript script,
        BML_BehaviorScriptInfo *info,
        BML_BehaviorStatus *status);
    // Activity changes are admitted immediately and applied at the next
    // game-thread Behavior safe point. The last request before that point wins.
    int (BML_BEHAVIOR_CALL *SetScriptActive)(
        BML_BehaviorSession session,
        BML_BehaviorScript script,
        uint32_t active,
        uint32_t reset,
        BML_BehaviorScriptInfo *info,
        BML_BehaviorStatus *status);
    // BML_ERROR_BUSY means teardown was admitted and will finish at a later
    // safe point. Repeating the call after retirement returns BML_OK.
    int (BML_BEHAVIOR_CALL *CloseScript)(BML_BehaviorSession session,
                                         BML_BehaviorScript script);
    // Patch and Plan definitions retain their handle while disabled. The last
    // active-state request made before a Behavior safe point wins.
    int (BML_BEHAVIOR_CALL *SetPatchActive)(
        BML_BehaviorSession session,
        BML_BehaviorPatch patch,
        uint32_t active,
        BML_BehaviorPatchInfo *info,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *ReplacePatch)(
        BML_BehaviorSession session,
        BML_BehaviorPatch patch,
        const BML_BehaviorGraphEdit *edits,
        uint32_t editCount,
        BML_BehaviorPatchInfo *info,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *SetPlanActive)(
        BML_BehaviorSession session,
        BML_BehaviorPlan plan,
        uint32_t active,
        BML_BehaviorPlanInfo *info,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *ReplacePlan)(
        BML_BehaviorSession session,
        BML_BehaviorPlan plan,
        const BML_BehaviorScriptEdit *edits,
        uint32_t editCount,
        BML_BehaviorPlanInfo *info,
        BML_BehaviorStatus *status);
    // These queries are separate from Info so the common healthy-state read
    // does not copy two large Status values. They return BML_OK even when one
    // or both retained failures are absent; inspect each Status.Error.
    int (BML_BEHAVIOR_CALL *ReadPatchFailures)(
        BML_BehaviorSession session,
        BML_BehaviorPatch patch,
        BML_BehaviorFailures *failures,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *ReadPlanFailures)(
        BML_BehaviorSession session,
        BML_BehaviorPlan plan,
        BML_BehaviorFailures *failures,
        BML_BehaviorStatus *status);
    // Snapshots every current Plan instance in rule order and then
    // script-reference order. The caller-buffer protocol is all-or-nothing:
    // BML_ERROR_BUFFER_TOO_SMALL reports the full count and writes no record.
    int (BML_BEHAVIOR_CALL *ReadPlanInstances)(
        BML_BehaviorSession session,
        BML_BehaviorPlan plan,
        BML_BehaviorPlanInstance *instances,
        uint32_t instanceCapacity,
        uint32_t instanceStride,
        uint32_t *outInstanceCount,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *ResolvePlanInstanceNode)(
        BML_BehaviorSession session,
        BML_BehaviorPlan plan,
        const BML_BehaviorPlanInstance *instance,
        const BML_BehaviorNodeRef *node,
        BML_ObjectRef *outNode,
        BML_BehaviorStatus *status);
    // Instance value reads are non-forcing. Writes replace only the
    // current stored value behind the selected parameter and never change its
    // direct/shared source relation. Control-flow In/Out ports are rejected.
    int (BML_BEHAVIOR_CALL *ReadPatchValue)(
        BML_BehaviorSession session,
        BML_BehaviorPatch patch,
        const BML_BehaviorPortRef *port,
        BML_BehaviorGraphValue *value,
        void *payload,
        uint32_t payloadCapacity,
        uint32_t *outPayloadSize,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *WritePatchValue)(
        BML_BehaviorSession session,
        BML_BehaviorPatch patch,
        const BML_BehaviorPortRef *port,
        const BML_BehaviorValue *value,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *ReadPlanInstanceValue)(
        BML_BehaviorSession session,
        BML_BehaviorPlan plan,
        const BML_BehaviorPlanInstance *instance,
        const BML_BehaviorPortRef *port,
        BML_BehaviorGraphValue *value,
        void *payload,
        uint32_t payloadCapacity,
        uint32_t *outPayloadSize,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *WritePlanInstanceValue)(
        BML_BehaviorSession session,
        BML_BehaviorPlan plan,
        const BML_BehaviorPlanInstance *instance,
        const BML_BehaviorPortRef *port,
        const BML_BehaviorValue *value,
        BML_BehaviorStatus *status);
    // Checks a configured Block against the declared Layout of its Prototype
    // without creating anything: selectors, value kinds, Setting types, the
    // Target, and Pin/Pout type selections. On success it writes the exact
    // Prototype reference a later Run or Edit should carry. It reports
    // BML_ERROR_UNAVAILABLE when the Prototype declares no Layout, in which
    // case the Block can still run and the native lifecycle checks it.
    int (BML_BEHAVIOR_CALL *ValidateBlock)(
        BML_BehaviorSession session,
        const BML_BehaviorBlock *block,
        BML_BehaviorPrototypeRef *outPrototype,
        BML_BehaviorStatus *status);
    // Places a Hook Block inside the live graph Graph names and returns an
    // Instance Run that owns it. The Block starts unlinked; a Patch splices
    // it into the graph, and each activation the graph delivers invokes Hook.
    // Retain runs once before this call returns. Closing the Run or its
    // Session closes callback admission at once and removes the Block at a
    // later safe point, after which Release runs.
    int (BML_BEHAVIOR_CALL *AttachHook)(
        BML_BehaviorSession session,
        BML_ObjectRef graph,
        const BML_BehaviorHookFunction *hook,
        const BML_BehaviorHookBlock *block,
        BML_BehaviorRun *outRun,
        BML_BehaviorRunInfo *info,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *SubmitEdit)(
        BML_BehaviorSession session, const BML_BehaviorSubmissionSpec *spec,
        BML_BehaviorSubmission *out, BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *ReadSubmission)(
        BML_BehaviorSession session, BML_BehaviorSubmission submission,
        BML_BehaviorSubmissionInfo *info, BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *CloseSubmission)(
        BML_BehaviorSession session, BML_BehaviorSubmission submission,
        BML_BehaviorStatus *status);
    // A null Graph requests the unique current installation. Binding selects
    // the authored Edit within the submission, or zero for any one Edit.
    int (BML_BEHAVIOR_CALL *FindInstallation)(
        BML_BehaviorSession session, BML_BehaviorSubmission submission,
        BML_ObjectRef graph, uint64_t binding, BML_BehaviorInstallation *out,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *ReadInstallationValue)(
        BML_BehaviorSession session, BML_BehaviorSubmission submission,
        const BML_BehaviorInstallation *installation,
        const BML_BehaviorPortRef *port, BML_BehaviorGraphValue *value,
        void *payload, uint32_t capacity, uint32_t *size,
        BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *WriteInstallationValue)(
        BML_BehaviorSession session, BML_BehaviorSubmission submission,
        const BML_BehaviorInstallation *installation,
        const BML_BehaviorPortRef *port, const BML_BehaviorValue *value,
        BML_BehaviorStatus *status);
    // An input is a Local declared by the Edit. Its stored value is applied
    // to both current and future installations of that Edit.
    int (BML_BEHAVIOR_CALL *SetSubmissionInput)(
        BML_BehaviorSession session, BML_BehaviorSubmission submission,
        const BML_BehaviorPortRef *port, const BML_BehaviorValue *value,
        BML_BehaviorStatus *status);
    // Atomically update the same authored Local across several target bindings.
    int (BML_BEHAVIOR_CALL *SetSubmissionInputs)(
        BML_BehaviorSession session, BML_BehaviorSubmission submission,
        const BML_BehaviorPortRef *ports, uint32_t count,
        const BML_BehaviorValue *value, BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *SetSubmissionEnabled)(
        BML_BehaviorSession session, BML_BehaviorSubmission submission,
        uint32_t enabled, BML_BehaviorStatus *status);
    // Replacement uses the same target kind and preserves name and ownership.
    // Only Graphs/Scripts and Count are used. Other fields must be zero.
    int (BML_BEHAVIOR_CALL *ReplaceSubmission)(
        BML_BehaviorSession session, BML_BehaviorSubmission submission,
        const BML_BehaviorSubmissionSpec *definition, BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *ListInstallations)(
        BML_BehaviorSession session, BML_BehaviorSubmission submission,
        BML_BehaviorInstallation *installations, uint32_t capacity,
        uint32_t *count, BML_BehaviorStatus *status);
    int (BML_BEHAVIOR_CALL *ResolveInstallationNode)(
        BML_BehaviorSession session, BML_BehaviorSubmission submission,
        const BML_BehaviorInstallation *installation,
        const BML_BehaviorNodeRef *node, BML_ObjectRef *outNode, BML_BehaviorStatus *status);
    // Bindings in the requested definition, including while it is disabled.
    int (BML_BEHAVIOR_CALL *ReadSubmissionBindings)(
        BML_BehaviorSession session, BML_BehaviorSubmission submission,
        uint64_t *bindings, uint32_t capacity, uint32_t *count,
        BML_BehaviorStatus *status);
    // Reads live active bits of Node without snapshotting the enclosing graph.
    // QuerySlotKind may be 0 (skip exact port query), BML_BEHAVIOR_SLOT_IN, or
    // BML_BEHAVIOR_SLOT_OUT with a non-negative QuerySlotIndex.
    int (BML_BEHAVIOR_CALL *ReadNodeState)(
        BML_BehaviorSession session,
        BML_ObjectRef node,
        uint64_t expectedLayoutGeneration,
        uint32_t querySlotKind,
        int32_t querySlotIndex,
        BML_BehaviorNodeState *outState,
        BML_BehaviorStatus *status);
    // Activates an existing live Behavior node, input IO, parent graph, or
    // scene script after validating world identity, layout generation, and bounds.
    int (BML_BEHAVIOR_CALL *ActivateNode)(
        BML_BehaviorSession session,
        const BML_BehaviorActivateRequest *request,
        BML_BehaviorStatus *status);
    // Reads a live parameter slot value with explicit indirection resolution
    // (Real, Direct, Shared, or Pout Destination).
    int (BML_BEHAVIOR_CALL *ReadSlotValue)(
        BML_BehaviorSession session,
        const BML_BehaviorSlotTarget *target,
        BML_BehaviorGraphValue *value,
        void *payload,
        uint32_t payloadCapacity,
        uint32_t *outPayloadSize,
        BML_BehaviorStatus *status);
    // Writes a typed value to a validated live parameter slot with explicit
    // indirection resolution and Pout propagation control.
    int (BML_BEHAVIOR_CALL *WriteSlotValue)(
        BML_BehaviorSession session,
        const BML_BehaviorSlotTarget *target,
        const BML_BehaviorValue *value,
        BML_BehaviorStatus *status);
} BML_BehaviorInterfaceV2;

#define BML_BEHAVIOR_INTERFACE_2_0_SIZE                                      \
    (offsetof(BML_BehaviorInterfaceV2, ReadSubmissionBindings) +               \
     sizeof(((BML_BehaviorInterfaceV2 *) 0)->ReadSubmissionBindings))

#define BML_BEHAVIOR_HAS_2_1(iface)                                          \
    BML_IFACE_HAS((iface), BML_BehaviorInterfaceV2, WriteSlotValue)

#define BML_BEHAVIOR_HAS_1_1(iface) \
    BML_IFACE_HAS((iface), BML_BehaviorInterfaceV2, SetSubmissionInput)

// Historical offset checkpoint within the V2 table. Check the table ID and
// major before probing a function. The original bml.behavior used a different
// OpenSession signature at the same offset.
#define BML_BEHAVIOR_INTERFACE_1_0_SIZE                                      \
    (offsetof(BML_BehaviorInterfaceV2, AttachHook) +                           \
     sizeof(((BML_BehaviorInterfaceV2 *) 0)->AttachHook))

// Probe the inherited prefix after negotiating the V2 table.
#define BML_BEHAVIOR_HAS_1_0(iface)                                          \
    BML_IFACE_HAS((iface), BML_BehaviorInterfaceV2, AttachHook)

#pragma pack(pop)

BML_END_CDECLS

#endif // BML_BEHAVIOR_H
