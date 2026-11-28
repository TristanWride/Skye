# Runs PROGRAM and fails unless it exits with EXPECTED_EXIT_CODE, so a test can expect a specific failure (WILL_FAIL
# would also pass a crash).
execute_process (COMMAND "${PROGRAM}" RESULT_VARIABLE result)
if (NOT result STREQUAL EXPECTED_EXIT_CODE)
  message (FATAL_ERROR "${PROGRAM} exited with ${result}, expected ${EXPECTED_EXIT_CODE}")
endif ()
