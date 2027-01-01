# Opt-in local microbenchmark: CRISP event dispatch vs Qt event delivery.
#
# Built ONLY when CRISP_BUILD_BENCHMARKS=ON and Qt6 was found. Never added to
# CTest and never asserts on elapsed time (docs/quality/03, docs/quality/04).
if(Qt6_FOUND)
    add_executable(bench_event_vs_qt bench_event_vs_qt.cpp)
    target_link_libraries(bench_event_vs_qt PRIVATE crisp::event Qt6::Core)
else()
    message(WARNING
        "CRISP_BUILD_BENCHMARKS=ON but Qt6 was not found; "
        "bench_event_vs_qt is skipped")
endif()
