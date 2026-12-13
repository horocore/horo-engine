# A broken fixture or argument parser must never count as a successful negative control.
foreach(stage IN ITEMS capture activation)
    execute_process(COMMAND "${BENCHMARK}" "--max-${stage}-ns=0"
        RESULT_VARIABLE status ERROR_VARIABLE diagnostic)
    if(NOT status STREQUAL "1" OR NOT diagnostic MATCHES "${stage} budget exceeded")
        message(FATAL_ERROR "Expected a ${stage} budget rejection, got ${status} ${diagnostic}")
    endif()
endforeach()
