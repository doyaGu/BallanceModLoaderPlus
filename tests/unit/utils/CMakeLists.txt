add_bml_test(TimerTest
        SOURCES TimerTest.cpp
)

add_bml_test(StringUtilsTest
        SOURCES
        StringUtilsTest.cpp
        DEPENDENCIES
        BMLUtils
)

add_bml_test(PathUtilsTest
        SOURCES
        PathUtilsTest.cpp
        DEPENDENCIES
        BMLUtils
)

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
        DEPENDENCIES VirtoolsSDK::VxMath
)

# Test as an importing Mod would, without add_bml_test's BML_EXPORTS.
if (WIN32)
    get_filename_component(listing_sdk_root "${VIRTOOLS_SDK_INCLUDE_DIR}" DIRECTORY)
    if (EXISTS "${listing_sdk_root}/Bin/CK2.dll")
        add_executable(DirectoryListingApiTest DirectoryListingApiTest.cpp)
        target_include_directories(DirectoryListingApiTest PRIVATE "${BML_INCLUDE_DIR}")
        target_link_libraries(DirectoryListingApiTest PRIVATE BML gtest_main)
        set_target_properties(DirectoryListingApiTest PROPERTIES FOLDER "Tests")
        add_test(NAME DirectoryListingApiTest COMMAND DirectoryListingApiTest)
        set_tests_properties(DirectoryListingApiTest PROPERTIES
                WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/.."
                ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:${listing_sdk_root}/Bin;PATH=path_list_prepend:$<TARGET_FILE_DIR:BML>")
    endif ()
endif ()
