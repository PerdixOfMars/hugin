include(GoogleTest)

function(hugin_add_test target source library)
    add_executable(${target} ${source})
    target_link_libraries(${target} PRIVATE GTest::gtest_main ${library})
    target_compile_definitions(${target} PRIVATE
        $<$<CXX_COMPILER_ID:MSVC>:NOMINMAX>
        $<$<CXX_COMPILER_ID:MSVC>:_WIN32_WINNT=0x0A00>)
    target_compile_options(${target} PRIVATE
        $<$<CXX_COMPILER_ID:MSVC>:/WX>
        $<$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>>:-Wall -Wextra -Wshadow -Wpedantic -Werror -Wno-unused-parameter>)
    gtest_discover_tests(${target})
endfunction()

hugin_add_test(hugin_test hugin_dsl_test.cpp hugin)
if(HUGIN_WITH_TELNET)
    hugin_add_test(hugin_telnet_test remote_test.cpp hugin-telnet)
endif()
