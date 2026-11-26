# Script mode (cmake -P) helper for the coverage-generate target in
# gamesman_llvm_cov.cmake. Merges raw LLVM profiles and exports an LCOV report.
#
# Required -D variables: LLVM_PROFDATA, LLVM_COV, CTEST, BINARY_DIR,
# PROFRAW_DIR, PROFDATA, OUTPUT, PYTHON, EXCLUSIONS_SCRIPT.

file(GLOB _profraw_files "${PROFRAW_DIR}/*.profraw")
if(NOT _profraw_files)
  message(WARNING "No .profraw files found in ${PROFRAW_DIR}; did any tests run?")
  file(WRITE "${OUTPUT}" "")
  return()
endif()

execute_process(
  COMMAND "${LLVM_PROFDATA}" merge -sparse ${_profraw_files} -o "${PROFDATA}"
  COMMAND_ERROR_IS_FATAL ANY
)

# Collect the unique test executables registered with CTest, so new tests are
# picked up automatically.
execute_process(
  COMMAND "${CTEST}" --show-only=json-v1
  WORKING_DIRECTORY "${BINARY_DIR}"
  OUTPUT_VARIABLE _ctest_json
  COMMAND_ERROR_IS_FATAL ANY
)
string(JSON _num_tests LENGTH "${_ctest_json}" tests)
set(_objects "")
if(_num_tests GREATER 0)
  math(EXPR _last "${_num_tests} - 1")
  foreach(_i RANGE ${_last})
    string(JSON _exe ERROR_VARIABLE _err GET "${_ctest_json}" tests ${_i} command 0)
    if(NOT _err AND EXISTS "${_exe}")
      list(APPEND _objects "${_exe}")
    endif()
  endforeach()
endif()
list(REMOVE_DUPLICATES _objects)
if(NOT _objects)
  message(FATAL_ERROR "No test executables found via ctest.")
endif()

# llvm-cov takes the first binary positionally and the rest via -object.
list(POP_FRONT _objects _first_object)
set(_object_args "")
foreach(_obj IN LISTS _objects)
  list(APPEND _object_args "-object=${_obj}")
endforeach()

set(_raw_output "${OUTPUT}.raw")
execute_process(
  COMMAND "${LLVM_COV}" export -format=lcov
    "-instr-profile=${PROFDATA}"
    "${_first_object}" ${_object_args}
    "-ignore-filename-regex=^/usr/"
    "-ignore-filename-regex=^/opt/"
    "-ignore-filename-regex=^/Library/"
    "-ignore-filename-regex=^/Applications/"
    "-ignore-filename-regex=^${BINARY_DIR}/"
    "-ignore-filename-regex=/_deps/"
  OUTPUT_FILE "${_raw_output}"
  COMMAND_ERROR_IS_FATAL ANY
)

# llvm-cov ignores LCOV_EXCL_* markers, so apply them here.
execute_process(
  COMMAND "${PYTHON}" "${EXCLUSIONS_SCRIPT}" "${_raw_output}" "${OUTPUT}"
  COMMAND_ERROR_IS_FATAL ANY
)
file(REMOVE "${_raw_output}")
message(STATUS "Wrote ${OUTPUT}")
