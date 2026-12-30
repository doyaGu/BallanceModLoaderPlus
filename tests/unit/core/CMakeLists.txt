add_bml_test(LevelLifetimeTest SOURCES LevelLifetimeTest.cpp)

add_bml_test(SpiritTrailTest SOURCES SpiritTrailTest.cpp DEPENDENCIES zip)

add_bml_test(DualBallControlTest SOURCES DualBallControlTest.cpp)

add_bml_test(DynamicFovTest SOURCES DynamicFovTest.cpp)

add_bml_test(RuntimeLifecycleTest SOURCES RuntimeLifecycleTest.cpp)

add_bml_test(ResultTest
        SOURCES ResultTest.cpp
)

add_bml_test(ConfigTest
        SOURCES
        ConfigTest.cpp
        ${BML_SOURCE_DIR}/Config/Config.cpp
        ${BML_SOURCE_DIR}/Config/Config.h
        ${BML_SOURCE_DIR}/Config/ConfigStore.cpp
        ${BML_SOURCE_DIR}/Config/ConfigStore.h
        ${BML_SOURCE_DIR}/Mods/BMLConfigMigration.cpp
        ${BML_SOURCE_DIR}/Mods/BMLConfigMigration.h
        DEPENDENCIES
        BMLUtils
        VirtoolsSDK::CK2
        VirtoolsSDK::VxMath
)
target_compile_definitions(ConfigTest PRIVATE
        BML_TEST_FONT_DIRECTORY="${PROJECT_SOURCE_DIR}/packaging/runtime/ModLoader/Fonts"
)

add_bml_test(NativeModRegistryTest
        SOURCES
        NativeModRegistryTest.cpp
        ${BML_SOURCE_DIR}/Loader/NativeModRegistry.cpp
        ${BML_SOURCE_DIR}/Loader/NativeModRegistry.h
)

add_bml_test(ObjectRefsTest
        SOURCES
        ObjectRefsTest.cpp
        ${BML_SOURCE_DIR}/Api/ObjectRefs.cpp
)
target_include_directories(ObjectRefsTest PRIVATE "${VIRTOOLS_SDK_INCLUDE_DIR}")

add_bml_test(DataShareTest
        SOURCES
        DataShareTest.cpp
        ${BML_SOURCE_DIR}/DataShare/DataShare.cpp
)

add_bml_test(ModInvocationGateTest
        SOURCES
        ModInvocationGateTest.cpp
)
