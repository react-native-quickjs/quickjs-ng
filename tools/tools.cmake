# The programs of bench/, tools/ and tests/ that need the engine's library and nothing else, with -DQJS_BUILD_TOOLS=ON:
#
#   qjs-pack            writes a script as bytecode in a file, for programs that load it (tools/bytecode/qjsc.c); qjsc writes C source
#   qjs-bench           runs one benchmark (bench/bench.mjs starts it)
#   native-call-bench   times calls from JavaScript to C
#   qjs-run             runs one file of tests/differential
#   regvm-test          runs one function of the register VM (tools/regvm)
#
# With QJS_BUILD_MODULE_TESTS the tests that use them are part of ctest.

option(QJS_BUILD_TOOLS "Build the programs of bench/ and tools/" OFF)
if(NOT QJS_BUILD_TOOLS)
    return()
endif()

function(qjs_tool name source)
    add_executable(${name} "${source}")
    target_compile_definitions(${name} PRIVATE ${qjs_defines})
    target_link_libraries(${name} PRIVATE qjs)
endfunction()

qjs_tool(qjs-pack tools/bytecode/qjsc.c)
if(WIN32)
    return()
endif()
find_package(Threads REQUIRED)
qjs_tool(qjs-bench bench/qjs-bench.c)
if(NOT QJS_INTL STREQUAL "none")
    # --shell --intl: the realms of a benchmark have Intl
    target_link_libraries(qjs-bench PRIVATE qjs_intl)
    target_compile_definitions(qjs-bench PRIVATE QJS_BENCH_INTL=1)
endif()
qjs_tool(native-call-bench bench/calls.c)
qjs_tool(qjs-run tests/differential/qjs-run.c)
target_link_libraries(qjs-run PRIVATE Threads::Threads)
if("${CMAKE_C_FLAGS}" MATCHES "QJS_REGVM=1")
    qjs_tool(regvm-test tools/regvm/regvm-test.c)
endif()

if(NOT QJS_BUILD_MODULE_TESTS)
    return()
endif()

# NAME SCRIPT EXPECTED: what the script prints is compared with a file
function(qjs_output_test name script expected)
    add_test(NAME ${name}
        COMMAND sh -c "\"$<TARGET_FILE:qjs-bench>\" ${script} | diff - ${expected}"
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
endfunction()
qjs_output_test(with-binding-deleted tests/with-binding/deleted.js tests/with-binding/deleted.expected)
qjs_output_test(instanceof-fast tests/instanceof/fast.js tests/instanceof/fast.expected)
foreach(name catch finally forof)
    qjs_output_test(string-too-long-${name} tests/string-too-long/${name}.js tests/string-too-long/${name}.expected)
endforeach()

# Every file of tests/differential is run by the engine and by node, which have to print the same.
find_program(QJS_NODE NAMES node)
if(QJS_NODE)
    # NAME ARGUMENT...
    function(qjs_differential name)
        add_test(NAME ${name} COMMAND "${QJS_NODE}" "${PROJECT_SOURCE_DIR}/tests/differential/run.mjs"
            --qjs "$<TARGET_FILE:qjs-run>" --qjsc "$<TARGET_FILE:qjs-pack>" ${ARGN})
    endfunction()
    # Source is compiled by the compiler that writes bytecode, and by the fast one that a program has while it runs. An object that is left at the
    # end was counted once too often.
    qjs_differential(differential --qjs-arg --optimize-compile --leak-check)
    qjs_differential(differential-fast --leak-check)
    # what the compiler takes from the source and the writer leaves out is missing only here
    qjs_differential(differential-bytecode --via-bytecode)
    # one part as bytecode, and scripts that the fast compiler makes at run time, which call each other
    qjs_differential(differential-mixed --corpus mixed --via-bytecode --leak-check)
    if("${CMAKE_C_FLAGS}" MATCHES "QJS_GC_STRESS=1")
        # collections at every call and jump back, besides those at allocations
        qjs_differential(differential-gc-stress-poll --qjs-arg --optimize-compile)
        qjs_differential(differential-mixed-gc-stress-poll --corpus mixed --via-bytecode)
        set_tests_properties(differential-gc-stress-poll differential-mixed-gc-stress-poll PROPERTIES ENVIRONMENT "QJS_GC_STRESS_POLL=1")
    endif()
endif()
