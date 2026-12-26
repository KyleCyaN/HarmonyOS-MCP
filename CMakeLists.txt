cmake_minimum_required(VERSION 3.25)
project(HarmonyOsMcp VERSION 0.2.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT MSVC)
    message(FATAL_ERROR "HarmonyOS-MCP requires the MSVC compiler.")
endif()

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

string(REPLACE "/EHsc" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
string(REPLACE "/GR" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")

add_library(HarmonyMcpOptions INTERFACE)

target_compile_options(HarmonyMcpOptions INTERFACE
    /W4
    /WX
    /permissive-
    /utf-8
    /EHs-c-
    /GR-
    /Zc:__cplusplus
    /MP
)

target_compile_definitions(HarmonyMcpOptions INTERFACE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
    HARMONY_MCP_VERSION="${PROJECT_VERSION}"
)

file(GLOB_RECURSE coreSources CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/Source/*.cpp"
    "${CMAKE_SOURCE_DIR}/Source/*.h"
)
list(REMOVE_ITEM coreSources "${CMAKE_SOURCE_DIR}/Source/Main.cpp")

add_library(HarmonyMcpCore STATIC ${coreSources})
target_include_directories(HarmonyMcpCore PUBLIC "${CMAKE_SOURCE_DIR}/Source")
target_link_libraries(HarmonyMcpCore PUBLIC HarmonyMcpOptions winhttp shell32 advapi32 ole32 windowscodecs user32 gdi32)

add_executable(HarmonyOsMcp Source/Main.cpp)
set_target_properties(HarmonyOsMcp PROPERTIES OUTPUT_NAME "harmonyos-mcp")
target_link_libraries(HarmonyOsMcp PRIVATE HarmonyMcpCore)

include(CTest)

if(BUILD_TESTING)
    add_executable(ProcessHelper Tests/Helpers/ProcessHelper.cpp)
    target_link_libraries(ProcessHelper PRIVATE HarmonyMcpOptions)

    add_executable(FakeTool Tests/Helpers/FakeTool.cpp)
    target_link_libraries(FakeTool PRIVATE HarmonyMcpCore)

    file(GLOB testSources CONFIGURE_DEPENDS
        "${CMAKE_SOURCE_DIR}/Tests/*.cpp"
        "${CMAKE_SOURCE_DIR}/Tests/*.h"
    )
    add_executable(HarmonyMcpTests ${testSources})
    target_include_directories(HarmonyMcpTests PRIVATE "${CMAKE_SOURCE_DIR}/Tests")
    target_link_libraries(HarmonyMcpTests PRIVATE HarmonyMcpCore)
    target_compile_definitions(HarmonyMcpTests PRIVATE
        PROCESS_HELPER_PATH="$<TARGET_FILE:ProcessHelper>"
        FAKE_TOOL_PATH="$<TARGET_FILE:FakeTool>"
    )
    add_dependencies(HarmonyMcpTests ProcessHelper FakeTool HarmonyOsMcp)

    add_test(NAME UnitTests COMMAND HarmonyMcpTests)
    # Allow one other suite to release the shared fixtures before the existing 300 s test budget.
    set_tests_properties(UnitTests PROPERTIES TIMEOUT 600
        PASS_REGULAR_EXPRESSION "[1-9][0-9]* test[(]s[)], 0 failed")

    add_test(NAME StyleCheck
        COMMAND "${CMAKE_COMMAND}"
            "-DSOURCE_ROOT=${CMAKE_SOURCE_DIR}"
            -P "${CMAKE_SOURCE_DIR}/Cmake/CheckStyle.cmake"
    )
endif()

install(TARGETS HarmonyOsMcp RUNTIME DESTINATION .)
install(FILES
    LICENSE README.md README.zh-CN.md
    RELEASE_NOTES.md RELEASE_NOTES.zh-CN.md
    CHANGELOG.md CHANGELOG.zh-CN.md
    DESTINATION .
)
install(DIRECTORY Docs/Demo DESTINATION Docs)
install(DIRECTORY Examples DESTINATION .
    PATTERN "build" EXCLUDE
    PATTERN "oh_modules" EXCLUDE
    PATTERN ".hvigor" EXCLUDE
    PATTERN ".test" EXCLUDE
    PATTERN ".idea" EXCLUDE
    PATTERN "local.properties" EXCLUDE
    PATTERN "oh-package-lock.json5" EXCLUDE
)

set(CPACK_GENERATOR ZIP)
set(CPACK_PACKAGE_NAME "harmonyos-mcp")
set(CPACK_PACKAGE_VENDOR "HarmonyOS-MCP")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "MCP server for HarmonyOS development")
set(CPACK_PACKAGE_FILE_NAME "harmonyos-mcp-${PROJECT_VERSION}-windows-x64")
set(CPACK_PACKAGE_DIRECTORY "${CMAKE_BINARY_DIR}/Package")
set(CPACK_VERBATIM_VARIABLES ON)
include(CPack)
