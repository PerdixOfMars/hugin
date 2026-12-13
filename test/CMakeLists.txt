
add_executable(hugin_test)
target_compile_definitions(hugin_test
    PRIVATE
        $<$<CXX_COMPILER_ID:MSVC>:NOMINMAX>
        $<$<CXX_COMPILER_ID:MSVC>:_WIN32_WINNT=0x0A00>
)

target_sources(hugin_test PRIVATE
    hugin_dsl_test.cpp
    remote_test.cpp
)

target_compile_features(hugin_test PRIVATE cxx_std_20)

target_compile_options(hugin_test
    PRIVATE
        $<$<CXX_COMPILER_ID:MSVC>:/WX>
        $<$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>>:-Wall -Wextra -Wshadow -Wpedantic -Werror -Wno-unused-parameter>
)

target_link_libraries(hugin_test
    PRIVATE
        GTest::gtest_main
        hugin
)

include(GoogleTest)
gtest_discover_tests(hugin_test)
