# Concurrency tests: tests that create threads on purpose (OpenMP parallel
# regions, std::thread, ...). They live in their own executables, separate from
# unit tests, so unit-test settings such as OMP_NUM_THREADS=1 never apply to
# them. Every test here is labeled "concurrency"; run them with
# `ctest -L concurrency`. See docs/unit_testing_conventions.md, Section 7.

add_subdirectory(core)
