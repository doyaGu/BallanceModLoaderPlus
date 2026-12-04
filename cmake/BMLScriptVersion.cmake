include_guard(GLOBAL)

set(BML_ANGELSCRIPT_VERSION "2.39.0")

function(bml_verify_angelscript_header header)
    file(STRINGS "${header}" version_line
         REGEX "^#[ \t]*define[ \t]+ANGELSCRIPT_VERSION_STRING[ \t]+" LIMIT_COUNT 1)
    if(NOT version_line MATCHES [=["([^"]+)"]=] OR NOT CMAKE_MATCH_1 STREQUAL BML_ANGELSCRIPT_VERSION)
        message(FATAL_ERROR "BML requires AngelScript ${BML_ANGELSCRIPT_VERSION} headers: ${header}")
    endif()
endfunction()
