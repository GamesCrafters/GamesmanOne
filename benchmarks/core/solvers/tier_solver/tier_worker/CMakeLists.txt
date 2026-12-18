add_executable(tier_worker_bench
    it_bench.cpp
)

target_link_libraries(tier_worker_bench PRIVATE
    benchmark::benchmark_main
    common_flags
    gamesman_core
    $<$<BOOL:${OpenMP_FOUND}>:OpenMP::OpenMP_CXX>
)
