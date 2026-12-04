// A byte store shared by every Mod, keyed by name, and the way two Mods exchange
// data without either one linking against the other. It is plain C, so what one Mod
// writes another can read whatever language or standard library either was built
// with, as long as both agree on what the bytes mean: nothing here describes a
// value's layout.
//
// BML_GetDataShare(nullptr) is the instance the loader itself uses, where it
// publishes CustomMapName while a custom map loads. Any other name gives a separate
// store, created on the first call for that name, which is how a group of Mods keeps
// its keys out of everyone else's way. An instance is never destroyed by releasing
// the last handle: the registry holds one reference of its own, so a value outlives
// the Mod that wrote it and stays readable for the rest of the process. Remove what
// should not be seen again rather than expecting it to go away with the handle.
//
// Every handle from BML_GetDataShare carries a reference of its own and has to reach
// BML_DataShare_Release, and BML_DataShare_AddRef adds another for a copy of the
// handle. Both return the new count, and 0 for a null handle.
//
// Keys are 1 to 255 bytes and compared byte for byte, case included. A key outside
// that range is refused by every function here, which reports it the same way as a
// key that is simply absent (or BML_ERROR_INVALID_PARAMETER for BML_DataShare_Watch).
//
// Values are copied in and out and may be any size, zero included. Synchronous
// reads and writes may be called from any thread under the store's internal lock.
//
// Asynchronous readiness and change observation use BML_DataShare_Watch with an
// explicit BML_ModContextHandle owner capability. By default, events are snapshot-copied
// and delivered on the game-thread safepoint (coalescing rapid continuous updates to the
// latest version per key); native callers may explicitly opt in to
// BML_DATASHARE_EXEC_CALLER_THREAD for synchronous inline delivery under a non-blocking
// host lease (with the caller honoring worker-thread CK/UI restrictions).
#ifndef BML_DATASHARE_H
#define BML_DATASHARE_H

#include "BML/Defines.h"
#include "BML/Types.h"

BML_BEGIN_CDECLS

typedef struct BML_DataShare BML_DataShare;
typedef uint64_t BML_DataShareWatch;

#define BML_DATASHARE_INVALID_WATCH ((BML_DataShareWatch) 0)

typedef enum BML_DataShareEventKind {
    BML_DATASHARE_EVENT_SET = 1,
    BML_DATASHARE_EVENT_REMOVE = 2,
} BML_DataShareEventKind;

typedef enum BML_DataShareEventFlags {
    BML_DATASHARE_EVENT_NONE = 0,
    BML_DATASHARE_EVENT_INITIAL = 1u << 0,
    BML_DATASHARE_EVENT_FINAL = 1u << 1,
} BML_DataShareEventFlags;

typedef enum BML_DataShareWatchMode {
    BML_DATASHARE_WATCH_ONCE = 1,
    BML_DATASHARE_WATCH_CONTINUOUS = 2,
} BML_DataShareWatchMode;

typedef enum BML_DataShareExecution {
    BML_DATASHARE_EXEC_GAME_THREAD = 0,
    BML_DATASHARE_EXEC_CALLER_THREAD = 1,
} BML_DataShareExecution;

typedef enum BML_DataShareWatchFlags {
    BML_DATASHARE_WATCH_FLAG_NONE = 0,
    BML_DATASHARE_WATCH_FLAG_EMIT_INITIAL = 1u << 0,
    // Continuous watches coalesce pending updates by default.
    BML_DATASHARE_WATCH_FLAG_COALESCE_LATEST = 1u << 1,
    BML_DATASHARE_WATCH_FLAG_DELIVER_ALL = 1u << 2,
} BML_DataShareWatchFlags;

typedef enum BML_DataShareWatchOutcome {
    BML_DATASHARE_WATCH_ACTIVE = 0,
    BML_DATASHARE_WATCH_ALREADY_COMPLETED = 1,
} BML_DataShareWatchOutcome;

#pragma pack(push, 8)

typedef struct BML_DataShareEvent {
    size_t StructSize;
    const char *Key;
    uint64_t Version;
    const void *Data;
    size_t DataSize;
    uint32_t Kind;
    uint32_t Flags;
} BML_DataShareEvent;

typedef void (BML_CDECL *BML_DataShareWatchCallback)(
    const BML_DataShareEvent *event, void *userData);
typedef void (BML_CDECL *BML_DataShareReleaseCallback)(void *userData);

typedef struct BML_DataShareWatchDesc {
    size_t StructSize;
    const char *Key;
    uint32_t Mode;
    uint32_t Execution;
    uint32_t Flags;
    uint32_t Reserved;
    BML_DataShareWatchCallback Callback;
    BML_DataShareReleaseCallback Release;
    void *UserData;
} BML_DataShareWatchDesc;

#pragma pack(pop)

// The instance called name, created on the first call for that name, with a
// reference already added for the returned handle. A null or empty name means the
// loader's own instance. Null is returned only when the instance could not be
// created at all.
BML_EXPORT BML_DataShare *BML_CDECL BML_GetDataShare(const char *name);
BML_EXPORT uint32_t BML_CDECL BML_DataShare_AddRef(BML_DataShare *handle);
BML_EXPORT uint32_t BML_CDECL BML_DataShare_Release(BML_DataShare *handle);

// Set copies size bytes out of data, advances the key's monotonic Version, replaces
// whatever the key held, and notifies active watches for it. It returns 0 for an
// invalid key and for a null data with a non-zero size; a null data with size 0
// stores a present empty value (SET event with DataSize=0), which reads back the
// same as an absent one through Get and SizeOf, so use BML_DataShare_Has (or
// BML_DATASHARE_EVENT_SET vs REMOVE in watch callbacks) to tell them apart.
//
// Remove drops the key, advances its monotonic Version when present or watched, and
// notifies active watches with BML_DATASHARE_EVENT_REMOVE (Data=NULL, DataSize=0).
BML_EXPORT int BML_CDECL BML_DataShare_Set(BML_DataShare *handle, const char *key,
                                            const void *data, size_t size);
BML_EXPORT void BML_CDECL BML_DataShare_Remove(BML_DataShare *handle,
                                                const char *key);

// NOTE: The pointer returned by Get() is BORROWED and only valid until the next
// Set()/Remove() for the same key or until the instance is destroyed. Since another
// thread may be the one doing that Set, prefer BML_DataShare_CopyEx unless the Mod
// knows nobody else writes the key. outSize is written on every path, 0 included,
// and may be null.
BML_EXPORT const void *BML_CDECL BML_DataShare_Get(
    const BML_DataShare *handle, const char *key, size_t *outSize);

// Copies if possible. Returns 1 on success, 0 if not present or invalid key.
// A dst too small for the value is a plain 0 as well, which is what CopyEx tells
// apart.
BML_EXPORT int BML_CDECL BML_DataShare_Copy(
    const BML_DataShare *handle, const char *key, void *dst, size_t dstSize);

// Single-call copy that reports required size: returns 1 on success, 0 if not present,
// or -N (negative required size) if dst is too small. When non-null, outFullSize is
// always set to the full size of the value (0 if key not present). A value larger
// than INT_MAX gives INT_MIN instead of a usable -N, so read the size from
// outFullSize rather than from the return value.
BML_EXPORT int BML_CDECL BML_DataShare_CopyEx(
    const BML_DataShare *handle, const char *key, void *dst, size_t dstSize,
    size_t *outFullSize);

// Whether the key is there, and how many bytes it holds. SizeOf answers 0 for an
// absent key, an invalid one, and a value that is genuinely empty alike. Neither
// says anything about the next call: another thread can remove the key in between,
// so use the return of a Copy rather than asking first and copying after.
BML_EXPORT int BML_CDECL BML_DataShare_Has(const BML_DataShare *handle,
                                            const char *key);
BML_EXPORT size_t BML_CDECL BML_DataShare_SizeOf(const BML_DataShare *handle,
                                                  const char *key);

// Registers an asynchronous one-shot readiness waiter (BML_DATASHARE_WATCH_ONCE) or
// continuous observer (BML_DATASHARE_WATCH_CONTINUOUS) owned by ctx.
//
// On entry, outWatch (if non-null) is set to BML_DATASHARE_INVALID_WATCH and
// outOutcome (if non-null) is set to BML_DATASHARE_WATCH_ACTIVE.
// On failure (invalid arguments, version mismatch, invalid/frozen ctx, missing host
// runtime, or foreign callback/release code address), returns BML_ERROR_* and invokes
// neither Callback nor Release; the caller keeps ownership of userData.
// On BML_OK, ownership of userData transfers to the host, which invokes Release
// (if non-null) on the game-thread safepoint after the final in-flight callback
// exits. If Mode is ONCE under CALLER_THREAD and the key is already present, Callback
// runs synchronously with INITIAL|FINAL, *outOutcome is ALREADY_COMPLETED, and *outWatch
// remains BML_DATASHARE_INVALID_WATCH (Release still runs on the safepoint).
BML_EXPORT int BML_CDECL BML_DataShare_Watch(
    BML_DataShare *handle, BML_ModContextHandle ctx,
    const BML_DataShareWatchDesc *desc, BML_DataShareWatch *outWatch,
    uint32_t *outOutcome);

// Logically cancels an active watch owned by ctx. Safe to call from any thread
// including from inside the watch's own callback. Closes admission immediately,
// drops still-queued undelivered game-thread events, and schedules Release once all
// in-flight callbacks finish. Returns BML_OK on first cancellation,
// BML_ERROR_ACCESS_DENIED when owned by a different ctx, and
// BML_ERROR_INVALID_HANDLE for zero/unknown/already-retired watches.
BML_EXPORT int BML_CDECL BML_DataShare_CancelWatch(
    BML_DataShare *handle, BML_ModContextHandle ctx, BML_DataShareWatch watch);

BML_END_CDECLS

#endif // BML_DATASHARE_H
