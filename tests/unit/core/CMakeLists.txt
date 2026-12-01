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
            CK2
            VxMath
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
        DEPENDENCIES CK2 VxMath
)

add_bml_test(DataShareTest
        SOURCES
        DataShareTest.cpp
        ${BML_SOURCE_DIR}/DataShare/DataShare.cpp
        ${BML_SOURCE_DIR}/Loader/ModInvocationGate.cpp
)

add_bml_test(ModInvocationGateTest
        SOURCES
        ModInvocationGateTest.cpp
        ${BML_SOURCE_DIR}/Loader/ModInvocationGate.cpp
)

add_bml_test(ModProtocolTest
        SOURCES ModProtocolTest.cpp
)

add_bml_test(ModDefinitionTest
        SOURCES ModDefinitionTest.cpp
)

add_bml_test(ModRuntimeTest
        SOURCES
        ModRuntimeTest.cpp
        ModRuntimeTestPeerTu.cpp
        ModRuntimeTestPeerTu.h
)

add_bml_test(ModRuntimeNoFormatTest
        SOURCES
        ModRuntimeTest.cpp
        ModRuntimeTestPeerTu.cpp
        ModRuntimeTestPeerTu.h
)
target_compile_definitions(ModRuntimeNoFormatTest PRIVATE BML_NO_STD_FORMAT=1)

add_bml_test(NativeModTest
    SOURCES NativeModTest.cpp
        ${BML_SOURCE_DIR}/Loader/NativeMod.cpp
        ${BML_SOURCE_DIR}/Loader/ModDefinitionValidation.cpp
    DEPENDENCIES CK2 VxMath)

add_bml_test(ModRecordTest
    SOURCES ModRecordTest.cpp
    DEPENDENCIES CK2 VxMath)

add_bml_test(ModDefinitionValidationTest
    SOURCES ModDefinitionValidationTest.cpp ${BML_SOURCE_DIR}/Loader/ModDefinitionValidation.cpp)
