add_bml_test(UpdaterPathTest
        SOURCES
        UpdaterPathTest.cpp
        DEPENDENCIES
        BMLUpdaterCore
)

add_bml_test(UpdaterManifestTest
        SOURCES
        UpdaterManifestTest.cpp
        DEPENDENCIES
        BMLUpdaterCore
)

add_bml_test(UpdaterRemoteTest
        SOURCES
        UpdaterRemoteTest.cpp
        DEPENDENCIES
        BMLUpdaterCore
)

add_bml_test(UpdaterServiceTest
        SOURCES
        UpdaterServiceTest.cpp
        DEPENDENCIES
        BMLUpdaterCore
)

# Compile the short deadline and loopback transport only into the test driver.
add_executable(UpdaterNetworkProbe
        UpdaterNetworkProbe.cpp
        ${PROJECT_SOURCE_DIR}/tools/updater/UpdaterNetwork.cpp
        ${PROJECT_SOURCE_DIR}/tools/updater/UpdaterPaths.cpp
)
target_include_directories(UpdaterNetworkProbe PRIVATE ${PROJECT_SOURCE_DIR}/tools/updater)
target_compile_definitions(UpdaterNetworkProbe PRIVATE BML_UPDATER_NETWORK_TEST UNICODE _UNICODE)
target_link_libraries(UpdaterNetworkProbe PRIVATE BML_StringUtils winhttp)
set_target_properties(UpdaterNetworkProbe PROPERTIES FOLDER "Tests")

add_test(NAME UpdaterNetworkTest
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/UpdaterNetworkTest.py"
                "$<TARGET_FILE:UpdaterNetworkProbe>")
set_tests_properties(UpdaterNetworkTest PROPERTIES TIMEOUT 30)
