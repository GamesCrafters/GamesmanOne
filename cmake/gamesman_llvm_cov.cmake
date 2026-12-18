# LLVM source-based code coverage for Clang toolchains.
#
# Provides the same targets as gamesman_lcov.cmake (coverage-delete,
# coverage-clean, coverage-generate) so that the VS Code CMake Tools settings
# (cmake.preRunCoverageTarget / cmake.postRunCoverageTarget /
# cmake.coverageInfoFiles) work unchanged. The final report is written in LCOV
# format to ${CMAKE_BINARY_DIR}/lcov.info.
#
# Unlike gcov-based coverage, no 0% baseline capture is needed: llvm-cov reports
# every instrumented function in the test binaries, executed or not.

include(CheckCCompilerFlag)

# Needed to apply LCOV_EXCL_* markers to llvm-cov output.
find_package(Python3 COMPONENTS Interpreter REQUIRED)

# Locate llvm-profdata and llvm-cov matching the compiler in use. Prefer the
# tools next to the compiler (e.g., Homebrew LLVM), then xcrun for AppleClang.
get_filename_component(_gamesman_compiler_dir "${CMAKE_C_COMPILER}" DIRECTORY)
set(_gamesman_llvm_hints "${_gamesman_compiler_dir}")
if(APPLE)
  foreach(_tool llvm-profdata llvm-cov)
    execute_process(
      COMMAND xcrun -f ${_tool}
      OUTPUT_VARIABLE _xcrun_path
      OUTPUT_STRIP_TRAILING_WHITESPACE
      ERROR_QUIET
    )
    if(_xcrun_path)
      get_filename_component(_xcrun_dir "${_xcrun_path}" DIRECTORY)
      list(APPEND _gamesman_llvm_hints "${_xcrun_dir}")
    endif()
  endforeach()
endif()

find_program(LLVM_PROFDATA_PATH llvm-profdata HINTS ${_gamesman_llvm_hints} NO_DEFAULT_PATH)
find_program(LLVM_PROFDATA_PATH llvm-profdata)
find_program(LLVM_COV_PATH llvm-cov HINTS ${_gamesman_llvm_hints} NO_DEFAULT_PATH)
find_program(LLVM_COV_PATH llvm-cov)

if(NOT LLVM_PROFDATA_PATH OR NOT LLVM_COV_PATH)
  message(STATUS "llvm-profdata/llvm-cov not found. Code coverage targets will not be available.")
  return()
endif()
message(STATUS "Found llvm-profdata: ${LLVM_PROFDATA_PATH}")
message(STATUS "Found llvm-cov: ${LLVM_COV_PATH}")

set(LLVM_COV_PROFRAW_DIR "${CMAKE_BINARY_DIR}/profraw")
set(LLVM_COV_PROFDATA "${CMAKE_BINARY_DIR}/coverage.profdata")
set(LLVM_COV_OUTPUT_INFO "${CMAKE_BINARY_DIR}/lcov.info")

# %4m: merge profiles online into a pool of 4 files per binary instead of one
# file per process (gtest_discover_tests spawns one process per test case).
set(_gamesman_profile_flag
    "-fprofile-instr-generate=${LLVM_COV_PROFRAW_DIR}/%4m.profraw")
target_compile_options(common_flags INTERFACE ${_gamesman_profile_flag} -fcoverage-mapping)
target_link_options(common_flags INTERFACE ${_gamesman_profile_flag})

# Atomic counter updates keep counts accurate in OpenMP-parallel code.
check_c_compiler_flag("-fprofile-update=atomic" GAMESMAN_HAS_PROFILE_UPDATE_ATOMIC)
if(GAMESMAN_HAS_PROFILE_UPDATE_ATOMIC)
  target_compile_options(common_flags INTERFACE -fprofile-update=atomic)
endif()

# Built before every test executable so profiles from stale binaries are never
# merged with fresh ones.
add_custom_target(coverage-delete
  COMMAND ${CMAKE_COMMAND} -E rm -rf ${LLVM_COV_PROFRAW_DIR}
)

# For vscode CMake Tools cmake.preRunCoverageTarget.
add_custom_target(coverage-clean
  COMMAND ${CMAKE_COMMAND} -E rm -rf ${LLVM_COV_PROFRAW_DIR} ${LLVM_COV_PROFDATA} ${LLVM_COV_OUTPUT_INFO}
  COMMENT "Resetting LLVM coverage counters..."
)

# For vscode CMake Tools cmake.postRunCoverageTarget.
add_custom_target(coverage-generate
  COMMAND ${CMAKE_COMMAND}
    -DLLVM_PROFDATA=${LLVM_PROFDATA_PATH}
    -DLLVM_COV=${LLVM_COV_PATH}
    -DCTEST=${CMAKE_CTEST_COMMAND}
    -DBINARY_DIR=${CMAKE_BINARY_DIR}
    -DPROFRAW_DIR=${LLVM_COV_PROFRAW_DIR}
    -DPROFDATA=${LLVM_COV_PROFDATA}
    -DOUTPUT=${LLVM_COV_OUTPUT_INFO}
    -DPYTHON=${Python3_EXECUTABLE}
    -DEXCLUSIONS_SCRIPT=${CMAKE_CURRENT_LIST_DIR}/gamesman_lcov_exclusions.py
    -P ${CMAKE_CURRENT_LIST_DIR}/gamesman_llvm_cov_report.cmake
  WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
  COMMENT "Merging LLVM profiles and exporting LCOV report..."
  VERBATIM
)
