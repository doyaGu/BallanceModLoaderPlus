#include <BML/Behavior.h>
#include <BML/BB/Force.h>
#include <BML/BB/Logics.h>
#include <BML/BB/Messages.h>
#include <BML/BB/Objects.h>
#include <BML/BB/Physics.h>
#include <BML/BB/Text.h>

#define CHECK(name, test) typedef char name[(test) ? 1 : -1]
CHECK(BehaviorMajor, BML_BEHAVIOR_INTERFACE_MAJOR == 2u);
CHECK(BehaviorMinor, BML_BEHAVIOR_INTERFACE_MINOR == 0u);
CHECK(BehaviorGuid, sizeof(BML_BehaviorGuid) == 8);
CHECK(BehaviorToken, sizeof(BML_ModContextHandle) == 8);
CHECK(BehaviorObjectRef, sizeof(BML_ObjectRef) == 12);
CHECK(BehaviorTable, sizeof(BML_BehaviorInterface) == sizeof(BML_InterfaceHeader) + 85 * sizeof(void *));
CHECK(BehaviorDataSource, offsetof(BML_BehaviorInterface, DataSource) ==
                          sizeof(BML_InterfaceHeader) + 84 * sizeof(void *));

int BML_CDECL CheckDescription(const BML_BehaviorInterface *api, BML_BehaviorGuid probe) {
    BML_BehaviorHandle block = 0;
    int rc = BML_BehaviorCheck(api);
    if (rc != BML_OK)
        return rc;
    rc = api->CreateBlock(probe, &block);
    return rc ? rc : api->Release(0, block);
}
