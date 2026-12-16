# STARK-1403: generate one file of each card format with the firmware's writers, then run
# tools/starkcard check on them. Invoked by CTest with -DGEN=<binary> -DTOOLS=<tools dir>
# -DOUT=<out dir> -DPY=<python>.
file(MAKE_DIRECTORY "${OUT}")
execute_process(COMMAND "${GEN}" "${OUT}" RESULT_VARIABLE gen_rc)
if(NOT gen_rc EQUAL 0)
    message(FATAL_ERROR "the fixture generator failed (${gen_rc})")
endif()
set(files
    "${OUT}/lf_0001.txt" "${OUT}/hid_0001.txt" "${OUT}/wifi_0001.txt"
    "${OUT}/ir_0001.ir" "${OUT}/rf_0001.rf" "${OUT}/nfc_0001.nfc")
execute_process(COMMAND "${PY}" -m starkcard check ${files}
                WORKING_DIRECTORY "${TOOLS}" RESULT_VARIABLE chk_rc)
if(NOT chk_rc EQUAL 0)
    message(FATAL_ERROR "starkcard rejected a firmware-written fixture (${chk_rc})")
endif()
