if(NOT DEFINED SOURCE_ROOT)
    message(FATAL_ERROR "SOURCE_ROOT is required")
endif()

file(GLOB_RECURSE styleFiles
    "${SOURCE_ROOT}/Source/*.h"
    "${SOURCE_ROOT}/Source/*.cpp"
    "${SOURCE_ROOT}/Tests/*.h"
    "${SOURCE_ROOT}/Tests/*.cpp"
)

if(NOT styleFiles)
    message(FATAL_ERROR "No source files found")
endif()

set(violationCount 0)

foreach(styleFile IN LISTS styleFiles)
    get_filename_component(fileName "${styleFile}" NAME_WE)
    if(NOT fileName MATCHES "^[A-Z][A-Za-z0-9]*$")
        message(SEND_ERROR "File name is not PascalCase: ${styleFile}")
        math(EXPR violationCount "${violationCount} + 1")
    endif()

    file(READ "${styleFile}" fileText)

    if(fileText MATCHES "std::")
        message(SEND_ERROR "Forbidden std:: in ${styleFile}")
        math(EXPR violationCount "${violationCount} + 1")
    endif()

    if(fileText MATCHES "namespace[ \t]+std")
        message(SEND_ERROR "Forbidden namespace std in ${styleFile}")
        math(EXPR violationCount "${violationCount} + 1")
    endif()

    if(fileText MATCHES "#[ \t]*include[ \t]*<[A-Za-z0-9_/]+>")
        message(SEND_ERROR "Forbidden C++ standard header in ${styleFile}")
        math(EXPR violationCount "${violationCount} + 1")
    endif()

    # Words inside of one-line text literals are data, not language features.
    string(REGEX REPLACE "\"([^\"\\\\\n]|\\\\.)*\"" "\"\"" codeText "${fileText}")
    if(codeText MATCHES "(^|[^A-Za-z0-9_])(dynamic_cast|typeid|throw)([^A-Za-z0-9_]|$)")
        message(SEND_ERROR "Forbidden language feature in ${styleFile}")
        math(EXPR violationCount "${violationCount} + 1")
    endif()
endforeach()

if(violationCount GREATER 0)
    message(FATAL_ERROR "Style check failed: ${violationCount} violation(s)")
else()
    message(STATUS "Style check passed")
endif()
