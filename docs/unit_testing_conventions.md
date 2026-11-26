# C/C++ Unit Testing Conventions (GoogleTest)

This document outlines the standard conventions for writing GoogleTest unit tests in this project. Adhering to these guidelines ensures our test suite remains reliable, readable, and safe for parallel execution.

## 1. Naming Conventions
GoogleTest has specific requirements for macro arguments to prevent compilation errors and ensure smooth integration with test runners.

* **PascalCase Only:** Both the Test Suite Name (first argument) and the Test Name (second argument) must be strictly in `PascalCase`.
* **No Underscores:** Do not use underscores (`_`) in either the test suite name or the test name. 

**Example:**
```cpp
// Good
TEST(HashSetTest, AddSingleElement) { ... }

// Bad
TEST(hash_set_test, add_single_element) { ... }
```

## 2. Test Isolation (Parallel Safety)
Tests are executed in parallel. It is critical that tests do not interfere with one another.

* **Localize State**: Initialize all required data structures and state variables completely within the test body.
* **No Shared State**: Avoid global variables, static variables, or shared singletons unless strictly managed by a thread-safe fixture.
* **I/O Safety**: If a test involves I/O (like file reading/writing), ensure it uses unique, isolated file paths (e.g., using temporary directories or unique file names based on the test name) so parallel tests don't overwrite each other's data.

## 3. Commenting Guidelines
Keep comments clean, purposeful, and non-redundant.

* **Test-Level Comments (The "What")**: Place a brief comment directly above the TEST() macro. This comment should summarize exactly what behavior or edge case the test is verifying.
* **Inline Comments (The "Why")**: Avoid commenting what the code is doing (the code should be self-documenting). Instead, use inline comments only to explain why a specific, non-obvious decision was made (e.g., why a specific magic number is used, or why a specific memory lane is populated).

**Example:**

```cpp
// Verifies that a fully zeroed vector is handled correctly without being treated as a sentinel value.
TEST(HashSetTest, ZeroVector) {
    // ...
    // Distribute the loop counter across both 64-bit lanes to guarantee uniqueness and stress test the hash distribution.
    __m128i key = _mm_set_epi64x(i, ~i); 
    // ...
}
```

## 4. Edge Case Coverage
Always aim to test the boundaries and limitations of the API's contract to ensure robustness across all scenarios.

* **Boundary Conditions**: Test upper and lower limits, such as maximum capacities, minimum allowed values, or numerical extremes. Verify how the system behaves when it reaches, slightly exceeds, or falls just short of these limits to catch off-by-one errors or infinite loops.
* **Zero, Null, and Empty States**: Ensure that zero-initialized data, empty strings, null pointers, or empty collections are handled gracefully without causing crashes, unhandled exceptions, or undefined behavior.
* **Invalid or Missing Data**: Query for non-existent elements, provide malformed inputs, or simulate missing dependencies. Confirm that the system fails safely and returns the correct error states, default values, or boolean flags.
* **Duplicates and Idempotency**: Verify the behavior when identical inputs or operations are submitted multiple times. Ensure this does not result in duplicated internal state, memory corruption, or unintended side effects.
* **Initialization and Lifecycle**: Confirm that newly initialized objects are structurally sound and in their correct default state before any operations occur, and that state behaves predictably throughout the object's entire lifecycle.

## 5. Process Isolation and Coverage
Run tests in the test process itself. Do not fork a child process unless there is no other way to test the behavior.

**Why:** gtest death tests (`EXPECT_EXIT`, `EXPECT_DEATH`) run the test body in a child process. If the child ends with `_Exit` or a crash, it skips the exit handlers that write coverage data (gcov and LLVM profiles alike), so none of the code it ran is counted. Forking a process that already has OpenMP or other threads running is also unsafe.

* **Restore global state instead of forking.** Most process-wide state can be saved in `SetUp()` and restored in `TearDown()`:
  * **`stdout`/`stderr`:** save the descriptor with `dup()` and put it back with `dup2()`. If the stream may have been closed (for example by a failed `freopen`), reopen it on `/dev/fd/<saved fd>` in append mode, so a log file the runner writes to is not truncated.
  * **Working directory:** save it with `std::filesystem::current_path()` and restore it in `TearDown()`. Any test that writes relative paths should first change into its own temporary directory.
  * **Global modules** (current game, solver, database manager): call the module's finalize function in `TearDown()`, and between iterations when a test loops over inputs.
  * **File permissions:** restore any permissions a test removed before deleting its temporary directory.
* **Don't assert while output is redirected.** gtest prints assertion failures to `stdout`. Restore the stream first, then assert on the captured results.
* **Pass whether tests run in one process or many.** Under ctest each discovered test runs in its own process, but `./<test_binary>` runs every test in one process. Tests must pass both ways, which is why global state is cleaned up after each test.
* **Use death tests only as a last resort:** when a crash, abort, or exit *is* the documented behavior, or when the state really cannot be restored. If you use one:
  * Name the suite `...DeathTest`.
  * Add a comment explaining why the test cannot run in the test process.
  * Expect no coverage from the child.
  * Use the default `"fast"` death-test style. The `"threadsafe"` style starts the test over in a new process, which reruns `SetUp()` with a different process ID, so the parent and child end up using different per-process temporary paths.
* **Make temporary paths unique across the whole machine.** Build them from the suite name, test name, and process ID, and replace characters that are unsafe in file names (parameterized test names contain `/`). For example, `gamesman_<module>_test_<Suite>_<Test>_<pid>` under `std::filesystem::temp_directory_path()`.

## 6. Threads in Unit Tests
Unit tests must be fast, single-threaded, and deterministic.

* **Don't create threads in a unit test.** Don't use `#pragma omp parallel`, a `num_threads` clause, `omp_set_num_threads(n > 1)`, `std::thread`, `std::async`, or `pthread_create` in unit test code. Tests that need more than one thread belong in the concurrency category (Section 7).
* **Code under test may use OpenMP internally**, but it runs on one thread. Every unit test executable runs with `OMP_NUM_THREADS=1`, set through the ctest `ENVIRONMENT` property. Otherwise each test process starts one OpenMP thread per core, and under `ctest -j` the CPU is oversubscribed so badly that cheap tests time out.
* **Don't override the thread limit.** Unit tests must not raise the OpenMP thread count, call `omp_set_dynamic`, or depend on `omp_get_num_procs()`.
* **Don't assert on results that depend on thread count.** Whether a result is the same for every thread count is a concurrency-test question.
* **Keep workloads small.** The default ctest timeout is 60 seconds per test. Choose the smallest inputs that still exercise the code, such as the smallest game variants, and avoid loops that re-run expensive operations such as solver tests many times.

## 7. Test Categories
Tests are split by category into separate executables, so each category can have its own ctest properties.

| Category | Location | ctest label | Threads | Run with |
|---|---|---|---|---|
| Unit | `tests/unit/` | `unit` | 1 (`OMP_NUM_THREADS=1`) | `ctest -L unit -j<N>` |
| Concurrency | `tests/concurrency/` | `concurrency` | Declared explicitly in each test | `ctest -L concurrency` |

Concurrency tests mirror the unit tree (for example, `tests/concurrency/core/` for code in `src/core/`). Declare each executable with `add_concurrency_test` (defined in `tests/concurrency/CMakeLists.txt`), which mirrors `add_library_test`. It links OpenMP, applies the `concurrency` label, and reserves `PROCESSORS` cores (default: all of them) for every test in the executable. It skips the executable entirely when OpenMP is not found, because GamesmanOne currently uses the `_OPENMP` flag as the global multithreading switch. Because properties apply to the whole executable, every test in it must create the same number of threads; put tests with different thread counts in separate executables. See `tests/concurrency/core/CMakeLists.txt` for an example.

**Rules for concurrency tests:**
* **Separate executables.** Concurrency tests never share an executable with unit tests, so unit-test settings (`OMP_NUM_THREADS=1`) cannot affect them and their threads cannot slow down unit runs.
* **Declare thread counts explicitly.** Use a `num_threads(n)` clause with `omp_set_dynamic(0)`, or create exactly `n` `std::thread`s. Don't rely on the OpenMP default or on environment variables.
* **Tell ctest how many cores each test uses.** Set the `PROCESSORS` property to the test's thread count so `ctest -j` does not oversubscribe. Use `RUN_SERIAL` for tests that should have the whole machine.
* **Skip when there aren't enough cores.** Call `GTEST_SKIP()` when the machine has fewer cores than the test needs. Don't silently run with fewer threads.
* **Make every wait time out.** Any spin or wait must give up after a deadline, so a bug fails the test instead of hanging it until the ctest timeout. Never use `sleep` to make threads happen in a particular order.
* **Assert invariants that hold for every interleaving.** Examples: final counts, no lost updates, uniqueness of IDs. To expose rare races, repeat the operation several times with a fixed seed rather than once.
* **Write them to run under ThreadSanitizer.** They should be clean under the `ci-tsan` CMake preset.

**Remaining migration:** these unit test files still contain test cases that create threads with `std::thread`. Their threaded cases should move into concurrency executables, leaving the single-threaded cases in the unit tree:
* `tests/unit/core/db/database_test.cpp`: 20 `Component...` cases that call `RunConcurrentRecordWorkers` or `RunConcurrentRecordHistory`.
* `tests/unit/core/data_structures/concurrent_bitset_test.cpp`: 5 `Concurrent...` cases.
* `tests/unit/core/db/arraydb/atomic_record_array_test.cpp`: 5 `Concurrent...` cases.
* `tests/unit/core/db/arraydb/atomic_record_test.cpp`: 6 `Concurrent...` cases.

Any other unit test later found to create threads should move to the concurrency category rather than get an exception.
