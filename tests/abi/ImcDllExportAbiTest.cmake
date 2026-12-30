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

foreach(required_export
        BML_Imc_OpenClient
        BML_Imc_CloseClient
        BML_Imc_GetRpcId
        BML_Imc_GetTopicId
        BML_Imc_GetPayloadTypeId
        BML_Imc_IsRpcAvailable
        BML_Imc_RegisterRpc
        BML_Imc_UnregisterRpc
        BML_Imc_CallRpc
        BML_Imc_ResponseReserve
        BML_Imc_ResponseCommit
        BML_Imc_ResponseWrite
        BML_Imc_FutureGetState
        BML_Imc_FutureAwait
        BML_Imc_FutureCancel
        BML_Imc_FutureGetResult
        BML_Imc_FutureGetError
        BML_Imc_FutureOnComplete
        BML_Imc_FutureRelease
        BML_Imc_Subscribe
        BML_Imc_Unsubscribe
        BML_Imc_GetSubscriptionDroppedCount
        BML_Imc_Publish
        BML_Imc_GetTopicSubscriberCount
        BML_Imc_GetStats)
    string(FIND "${exports}" "${required_export}" required_export_index)
    if(required_export_index EQUAL -1)
        message(FATAL_ERROR "Missing required C IMC export: ${required_export}")
    endif()
endforeach()

string(REGEX MATCHALL "[^\r\n]*(_Imc_|Interop)[^\r\n]*" imc_export_lines "${exports}")
foreach(export_line IN LISTS imc_export_lines)
    if(export_line MATCHES "BML_Interop_")
        message(FATAL_ERROR "Removed Interop export is still present: ${export_line}")
    endif()
    if(export_line MATCHES "_Imc_" AND
       NOT export_line MATCHES "[ \t]BML_Imc_[A-Za-z0-9_]+([ \t=]|$)")
        message(FATAL_ERROR "IMC leaked a non-C or mangled DLL export: ${export_line}")
    endif()
endforeach()
