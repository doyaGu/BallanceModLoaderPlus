// Pure C ABI for reading Ballance gameplay state and registering gameplay
// definitions. The type-safe C++ facade lives in Gameplay.hpp; this header
// provides the binary contract only.
//
// Interface.h explains the header, the version rules, BML_IFACE_HAS, and how text
// is written into a fixed-capacity buffer. Reads use game-thread state and
// answer BML_ERROR_WRONG_THREAD on any other thread.
//
// Those arrays are CurrentLevel, Energy, AllLevel, Checkpoints, and ResetPoints.
// The loader checks the expected column names before reading, so all of these
// answer BML_ERROR_UNAVAILABLE rather than garbage when the array is missing,
// which is the normal state outside a level, and when a custom level has changed
// the column layout. Treat that status as "not available right now" and retry.
//
// Each read fills its out parameter only when it answers BML_OK, and answers
// BML_ERROR_INVALID_PARAMETER for a null argument or BML_ERROR_FAIL before the
// loader has loaded its mods.
//
// The three collections are read as a count followed by one row at a time, and
// each row comes from the array as it is right then. A level change between two
// calls can shift what an index means and shorten the array, so a row index that
// was valid a moment ago answers BML_ERROR_NOT_FOUND. Read the count again rather
// than keeping it.
//
// Nothing here writes: changing gameplay state still goes through the Virtools
// arrays directly.
#ifndef BML_GAMEPLAY_H
#define BML_GAMEPLAY_H

#include "BML/Interface.h"
#include "BML/Types.h"
#include "BML/Mod.h"

BML_BEGIN_CDECLS
#define BML_BALL_TYPE_DEFINITION_1_0_SIZE (offsetof(BML_BallTypeDefinition, Radius) + sizeof(((BML_BallTypeDefinition *)0)->Radius))
#define BML_BALL_TYPE_DEFINITION_INIT { .StructSize = sizeof(BML_BallTypeDefinition) }
#define BML_FLOOR_TYPE_DEFINITION_1_0_SIZE (offsetof(BML_FloorTypeDefinition, EnableCollision) + sizeof(((BML_FloorTypeDefinition *)0)->EnableCollision))
#define BML_FLOOR_TYPE_DEFINITION_INIT { .StructSize = sizeof(BML_FloorTypeDefinition) }
#define BML_MODULE_BALL_DEFINITION_1_0_SIZE (offsetof(BML_ModuleBallDefinition, Radius) + sizeof(((BML_ModuleBallDefinition *)0)->Radius))
#define BML_MODULE_BALL_DEFINITION_INIT { .StructSize = sizeof(BML_ModuleBallDefinition) }
#define BML_MODULE_CONVEX_DEFINITION_1_0_SIZE (offsetof(BML_ModuleConvexDefinition, RotDamp) + sizeof(((BML_ModuleConvexDefinition *)0)->RotDamp))
#define BML_MODULE_CONVEX_DEFINITION_INIT { .StructSize = sizeof(BML_ModuleConvexDefinition) }
#define BML_TRAFO_DEFINITION_1_0_SIZE (offsetof(BML_TrafoDefinition, Name) + sizeof(((BML_TrafoDefinition *)0)->Name))
#define BML_TRAFO_DEFINITION_INIT { .StructSize = sizeof(BML_TrafoDefinition) }
#define BML_MODULE_DEFINITION_1_0_SIZE (offsetof(BML_ModuleDefinition, Name) + sizeof(((BML_ModuleDefinition *)0)->Name))
#define BML_MODULE_DEFINITION_INIT { .StructSize = sizeof(BML_ModuleDefinition) }
#define BML_GAMEPLAY_STATE_1_0_SIZE (offsetof(BML_GameplayState, Playing) + sizeof(((BML_GameplayState *)0)->Playing))
#define BML_GAMEPLAY_STATE_INIT { .StructSize = sizeof(BML_GameplayState) }

#pragma pack(push, 8)

#define BML_GAMEPLAY_INTERFACE_ID "bml.gameplay"
#define BML_GAMEPLAY_INTERFACE_MAJOR 1
#define BML_GAMEPLAY_INTERFACE_MINOR 2

// Capacity of each of the three name buffers below, terminator included.
#define BML_GAMEPLAY_NAME_CAPACITY 128u

// From the CurrentLevel array. ActiveBall is null between levels. ResetMatrix is
// the Ball_Pos_Frame transform the game respawns the ball at. Points here is the
// level's own counter and is not the same column as the one in
// BML_GameplayEnergyState.
//
// These are C structs and have no default member initializers: zero them with
// BML_GameplayLevelState level = {0} in C, or with LevelState level{} in C++.
typedef struct BML_GameplayLevelState {
    int Id;
    BML_ObjectRef ActiveBall;
    BML_Mat4 ResetMatrix;
    int Points;
} BML_GameplayLevelState;

// From the Energy array, in its column order: current points and lives, the
// values the level started with, the time factor, and the per-life bonus.
typedef struct BML_GameplayEnergyState {
    int Points;
    int Lives;
    int StartPoints;
    int StartLives;
    float TimeFactor;
    int LifeBonus;
} BML_GameplayEnergyState;

// One row of the AllLevel array. File is the level filename, StartBall the ball
// type it starts with, Sky the sky material, and Music the track index. Each of
// the three names is always terminated and holds at most
// BML_GAMEPLAY_NAME_CAPACITY - 1 characters, and each has its own Length member
// saying how long that name actually is.
typedef struct BML_GameplayCatalogEntry {
    char File[BML_GAMEPLAY_NAME_CAPACITY];
    int FileLength;
    char StartBall[BML_GAMEPLAY_NAME_CAPACITY];
    int StartBallLength;
    char Sky[BML_GAMEPLAY_NAME_CAPACITY];
    int SkyLength;
    int Bonus;
    int Music;
} BML_GameplayCatalogEntry;

// One row of the Checkpoints array.
typedef struct BML_GameplayCheckpoint {
    BML_Mat4 Matrix;
    BML_ObjectRef Object;
} BML_GameplayCheckpoint;

// One row of the ResetPoints array.
typedef struct BML_GameplayResetpoint {
    BML_ObjectRef Object;
} BML_GameplayResetpoint;

typedef struct BML_BallTypeDefinition {
    size_t StructSize;
    const char *BallFile, *BallId, *BallName, *ObjectName;
    float Friction, Elasticity, Mass;
    const char *CollisionGroup;
    float LinearDamp, RotDamp, Force, Radius;
} BML_BallTypeDefinition;
typedef struct BML_FloorTypeDefinition {
    size_t StructSize;
    const char *Name;
    float Friction, Elasticity, Mass;
    const char *CollisionGroup;
    uint32_t EnableCollision;
} BML_FloorTypeDefinition;
typedef struct BML_ModuleBallDefinition {
    size_t StructSize;
    const char *Name;
    uint32_t Fixed;
    float Friction, Elasticity, Mass;
    const char *CollisionGroup;
    uint32_t StartFrozen, EnableCollision, CalcMassCenter;
    float LinearDamp, RotDamp, Radius;
} BML_ModuleBallDefinition;
typedef struct BML_ModuleConvexDefinition {
    size_t StructSize;
    const char *Name;
    uint32_t Fixed;
    float Friction, Elasticity, Mass;
    const char *CollisionGroup;
    uint32_t StartFrozen, EnableCollision, CalcMassCenter;
    float LinearDamp, RotDamp;
} BML_ModuleConvexDefinition;
typedef struct BML_TrafoDefinition {
    size_t StructSize;
    const char *Name;
} BML_TrafoDefinition;
typedef struct BML_ModuleDefinition {
    size_t StructSize;
    const char *Name;
} BML_ModuleDefinition;
typedef struct BML_GameplayState {
    size_t StructSize;
    uint32_t Ingame, Paused, Playing;
} BML_GameplayState;


typedef struct BML_GameplayInterface {
    BML_InterfaceHeader Header;

    int (BML_CDECL *ReadLevel)(BML_GameplayLevelState *out);
    int (BML_CDECL *ReadEnergy)(BML_GameplayEnergyState *out);

    // How many rows the AllLevel array has right now.
    int (BML_CDECL *ReadCatalogCount)(size_t *out);
    // Answers BML_ERROR_NOT_FOUND when index is past the last row.
    int (BML_CDECL *ReadCatalogEntry)(size_t index, BML_GameplayCatalogEntry *out);

    int (BML_CDECL *ReadCheckpointCount)(size_t *out);
    int (BML_CDECL *ReadCheckpoint)(size_t index, BML_GameplayCheckpoint *out);

    int (BML_CDECL *ReadResetpointCount)(size_t *out);
    int (BML_CDECL *ReadResetpoint)(size_t index, BML_GameplayResetpoint *out);

    // ReadCheatEnabled is available whenever the loader is active.
    // ReadHighScore validates Energy and answers
    // BML_ERROR_UNAVAILABLE outside a level.
    int (BML_CDECL *ReadHighScore)(int *out);
    int (BML_CDECL *ReadCheatEnabled)(int *out);
    int (BML_CDECL *RegisterBallType)(BML_ModContextHandle, const BML_BallTypeDefinition *);
    int (BML_CDECL *RegisterFloorType)(BML_ModContextHandle, const BML_FloorTypeDefinition *);
    int (BML_CDECL *RegisterModuleBall)(BML_ModContextHandle, const BML_ModuleBallDefinition *);
    int (BML_CDECL *RegisterModuleConvex)(BML_ModContextHandle, const BML_ModuleConvexDefinition *);
    int (BML_CDECL *RegisterTrafo)(BML_ModContextHandle, const BML_TrafoDefinition *);
    int (BML_CDECL *RegisterModule)(BML_ModContextHandle, const BML_ModuleDefinition *);
    int (BML_CDECL *ReadState)(BML_GameplayState *out);
    int (BML_CDECL *EnableCheat)(BML_ModContextHandle, uint32_t enabled);
    int (BML_CDECL *ExitGame)(BML_ModContextHandle);
} BML_GameplayInterface;

#pragma pack(pop)

BML_END_CDECLS

#endif // BML_GAMEPLAY_H
