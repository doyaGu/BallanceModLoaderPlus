add_bml_test(TimerTest
        SOURCES TimerTest.cpp
)

add_bml_test(StringUtilsTest
        SOURCES
        StringUtilsTest.cpp
        DEPENDENCIES
        BMLUtils
)

if(WIN32)
    add_bml_test(PathUtilsTest
            SOURCES
            PathUtilsTest.cpp
            DEPENDENCIES
            BMLUtils
    )
endif()

add_bml_test(IniFileTest
        SOURCES
        IniFileTest.cpp
        DEPENDENCIES
        BMLUtils
)

if (WIN32)
    add_bml_test(CryptoUtilsTest
            SOURCES
            CryptoUtilsTest.cpp
            DEPENDENCIES
            BML_CryptoUtils
            BML_PathUtils
            BML_StringUtils
    )
endif ()

add_bml_test(TypeConvertTest
        SOURCES TypeConvertTest.cpp
        DEPENDENCIES VxMath
)

add_bml_test(TimerRegistryTest SOURCES TimerRegistryTest.cpp)

add_bml_test(FileApiTest
        SOURCES
        FileApiTest.cpp
        "${BML_SOURCE_DIR}/Api/BmlApi.cpp"
        DEPENDENCIES
        BMLUtils
)
if(BML_RUNTIME_SDL)
    target_compile_definitions(FileApiTest PRIVATE BML_RUNTIME_SDL=1)
    target_link_libraries(FileApiTest PRIVATE SDL3::SDL3)
endif()
