add_library_test(headless_test gamesman_core
    SOURCES
    hanalyze_test.cpp
    hjson_test.cpp
    hparser_test.cpp
    hquery_test.cpp
    hsolve_test.cpp
    htest_test.cpp
    hutils_test.cpp
    EXTRA_LIBS
    gamesman_mock_games
    json-c
)
