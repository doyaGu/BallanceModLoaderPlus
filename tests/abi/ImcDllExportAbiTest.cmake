if(NOT DEFINED DUMPBIN OR NOT EXISTS "${DUMPBIN}")
    message(FATAL_ERROR "IMC DLL export ABI test needs a valid dumpbin.exe path.")
endif()
if(NOT DEFINED BINARY OR NOT EXISTS "${BINARY}")
    message(FATAL_ERROR "IMC DLL export ABI test needs the built BML DLL.")
endif()

execute_process(
    COMMAND "${DUMPBIN}" /exports "${BINARY}"
    RESULT_VARIABLE dumpbin_status
    OUTPUT_VARIABLE exports
    ERROR_VARIABLE dumpbin_error
)
if(NOT dumpbin_status EQUAL 0)
    message(FATAL_ERROR "dumpbin /exports failed: ${dumpbin_error}")
endif()

if(NOT exports MATCHES "[ \t]BML_GetInterface([ \t=\r\n]|$)")
    message(FATAL_ERROR "Missing BML_GetInterface for bml.imc")
endif()
if(exports MATCHES "BML_(Imc|Interop)_")
    message(FATAL_ERROR "IMC operations must only be exposed through bml.imc")
endif()
