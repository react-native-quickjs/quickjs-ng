cmake_minimum_required(VERSION 3.10)

# The register VM needs Clang 19 or later. Where nobody has named a compiler, such a Clang is taken before the system's `cc`, which may be another one.
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR AND CMAKE_HOST_UNIX AND NOT CMAKE_HOST_APPLE AND NOT CMAKE_C_COMPILER AND NOT DEFINED ENV{CC} AND
   NOT CMAKE_TOOLCHAIN_FILE AND NOT DEFINED ENV{CMAKE_TOOLCHAIN_FILE} AND NOT CMAKE_SYSTEM_NAME AND NOT "${QJS_REGVM}" MATCHES "^(OFF|0|NO|FALSE)$")
    foreach(name clang-19 clang clang-23 clang-22 clang-21 clang-20)
        find_program(QJS_CLANG_${name} ${name})
        mark_as_advanced(QJS_CLANG_${name})
        if(QJS_CLANG_${name})
            execute_process(COMMAND ${QJS_CLANG_${name}} --version OUTPUT_VARIABLE text ERROR_QUIET)
            # not the one of an Android NDK, which has no headers for this system
            if(text MATCHES "clang version ([0-9]+)" AND NOT CMAKE_MATCH_1 LESS 19 AND NOT text MATCHES "Android")
                set(CMAKE_C_COMPILER "${QJS_CLANG_${name}}" CACHE FILEPATH "C compiler")
                break()
            endif()
        endif()
    endforeach()
endif()

project(quickjs LANGUAGES C)

include(CheckCCompilerFlag)
include(GNUInstallDirs)
include("${CMAKE_CURRENT_SOURCE_DIR}/ccache.cmake")

set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_C_STANDARD 11)

macro(xoption OPTION_NAME OPTION_TEXT OPTION_DEFAULT)
    option(${OPTION_NAME} ${OPTION_TEXT} ${OPTION_DEFAULT})
    if(DEFINED ENV{${OPTION_NAME}})
        # Allow setting the option through an environment variable.
        set(${OPTION_NAME} $ENV{${OPTION_NAME}})
    endif()
    if(${OPTION_NAME})
        add_definitions(-D${OPTION_NAME})
    endif()
    message(STATUS "  ${OPTION_NAME}: ${${OPTION_NAME}}")
endmacro()

# note: QJS_ENABLE_TSAN is currently incompatible with the other sanitizers but we
# don't explicitly check for that because who knows what the future will bring?
# QJS_ENABLE_MSAN only works with clang at the time of writing; also not checked
# for the same reason
xoption(BUILD_SHARED_LIBS "Build a shared library" OFF)
# if we ever require CMake 3.21, we can automatically detect this setting by looking at PROJECT_IS_TOP_LEVEL
# similar to how glslang does
xoption(QJS_ENABLE_INSTALL "Enable quickjs installation" ON)
xoption(QJS_BUILD_WERROR "Build with -Werror" OFF)
xoption(QJS_BUILD_EXAMPLES "Build examples" OFF)
xoption(QJS_BUILD_CLI_STATIC "Build a static qjs executable" OFF)
xoption(QJS_BUILD_CLI_WITH_MIMALLOC "Build the qjs executable with mimalloc" OFF)
xoption(QJS_BUILD_CLI_WITH_STATIC_MIMALLOC "Build the qjs executable with mimalloc (statically linked)" OFF)
xoption(QJS_DISABLE_PARSER "Disable JS source code parser" OFF)
xoption(QJS_ENABLE_ASAN "Enable AddressSanitizer (ASan)" OFF)
xoption(QJS_ENABLE_MSAN "Enable MemorySanitizer (MSan)" OFF)
xoption(QJS_ENABLE_TSAN "Enable ThreadSanitizer (TSan)" OFF)
xoption(QJS_ENABLE_UBSAN "Enable UndefinedBehaviorSanitizer (UBSan)" OFF)
xoption(QJS_ENABLE_GC_STRESS "Force a full GC before every allocation (GC stress test)" OFF)

# Used to properly define JS_LIBC_EXTERN.
add_compile_definitions(QUICKJS_NG_BUILD)

# MINGW doesn't exist in older cmake versions, newer versions don't know
# about CMAKE_COMPILER_IS_MINGW, and there is no unique CMAKE_C_COMPILER_ID
# for mingw-based compilers...
if(MINGW)
    # do nothing
elseif(CMAKE_C_COMPILER MATCHES "mingw")
    set(MINGW TRUE)
else()
    set(MINGW FALSE)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
    set(TVOS TRUE)
else()
    set(TVOS FALSE)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "watchOS")
    set(WATCHOS TRUE)
else()
    set(WATCHOS FALSE)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "SunOS")
    set(SUNOS TRUE)
else()
    set(SUNOS FALSE)
endif()

if(NOT CMAKE_BUILD_TYPE)
    message(STATUS "No build type selected, default to Release")
    set(CMAKE_BUILD_TYPE "Release")
endif()

message(STATUS "Building in ${CMAKE_BUILD_TYPE} mode")
message(STATUS "Building with ${CMAKE_C_COMPILER_ID} ${CMAKE_C_COMPILER_VERSION} on ${CMAKE_SYSTEM}")

macro(xcheck_add_c_compiler_flag FLAG)
    string(REPLACE "-" "" FLAG_NO_HYPHEN ${FLAG})
    check_c_compiler_flag(${FLAG} COMPILER_SUPPORTS_${FLAG_NO_HYPHEN})
    if(COMPILER_SUPPORTS_${FLAG_NO_HYPHEN})
        add_compile_options(${FLAG})
    endif()
endmacro()

xcheck_add_c_compiler_flag(-Wall)
if(NOT MSVC AND NOT IOS AND NOT TVOS AND NOT WATCHOS)
    if(QJS_BUILD_WERROR)
        xcheck_add_c_compiler_flag(-Werror)
    endif()
    xcheck_add_c_compiler_flag(-Wextra)
endif()
xcheck_add_c_compiler_flag(-Wformat=2)
xcheck_add_c_compiler_flag(-Wno-implicit-fallthrough)
xcheck_add_c_compiler_flag(-Wno-sign-compare)
xcheck_add_c_compiler_flag(-Wno-missing-field-initializers)
xcheck_add_c_compiler_flag(-Wno-unused-parameter)
xcheck_add_c_compiler_flag(-Wno-unused-but-set-variable)
xcheck_add_c_compiler_flag(-Wno-unused-result)
xcheck_add_c_compiler_flag(-Wno-stringop-truncation)
xcheck_add_c_compiler_flag(-Wno-array-bounds)
if(NOT SUNOS)
xcheck_add_c_compiler_flag(-funsigned-char)
endif()

# Clang on Windows without MSVC command line fails because the codebase uses
# functions like strcpy over strcpy_s
if(CMAKE_C_COMPILER_ID STREQUAL "Clang" AND WIN32 AND NOT MSVC)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
    add_compile_definitions(_CRT_NONSTDC_NO_DEPRECATE)
endif()

# ClangCL is command line compatible with MSVC, so 'MSVC' is set.
if(MSVC)
    xcheck_add_c_compiler_flag(-Wno-unsafe-buffer-usage)
    xcheck_add_c_compiler_flag(-Wno-sign-conversion)
    xcheck_add_c_compiler_flag(-Wno-nonportable-system-include-path)
    xcheck_add_c_compiler_flag(-Wno-implicit-int-conversion)
    xcheck_add_c_compiler_flag(-Wno-shorten-64-to-32)
    xcheck_add_c_compiler_flag(-Wno-reserved-macro-identifier)
    xcheck_add_c_compiler_flag(-Wno-reserved-identifier)
    xcheck_add_c_compiler_flag(-Wdeprecated-declarations)
    xcheck_add_c_compiler_flag(/experimental:c11atomics)
    xcheck_add_c_compiler_flag(/wd4018) # -Wno-sign-conversion
    xcheck_add_c_compiler_flag(/wd4061) # -Wno-implicit-fallthrough
    xcheck_add_c_compiler_flag(/wd4100) # -Wno-unused-parameter
    xcheck_add_c_compiler_flag(/wd4200) # -Wno-zero-length-array
    xcheck_add_c_compiler_flag(/wd4242) # -Wno-shorten-64-to-32
    xcheck_add_c_compiler_flag(/wd4244) # -Wno-shorten-64-to-32
    xcheck_add_c_compiler_flag(/wd4245) # -Wno-sign-compare
    xcheck_add_c_compiler_flag(/wd4267) # -Wno-shorten-64-to-32
    xcheck_add_c_compiler_flag(/wd4388) # -Wno-sign-compare
    xcheck_add_c_compiler_flag(/wd4389) # -Wno-sign-compare
    xcheck_add_c_compiler_flag(/wd4456) # Hides previous local declaration
    xcheck_add_c_compiler_flag(/wd4457) # Hides function parameter
    xcheck_add_c_compiler_flag(/wd4710) # Function not inlined
    xcheck_add_c_compiler_flag(/wd4711) # Function was inlined
    xcheck_add_c_compiler_flag(/wd4820) # Padding added after construct
    xcheck_add_c_compiler_flag(/wd4996) # -Wdeprecated-declarations
    xcheck_add_c_compiler_flag(/wd5045) # Compiler will insert Spectre mitigation for memory load if /Qspectre switch specified
endif()

# Set a 8MB default stack size on Windows.
# It defaults to 1MB on MSVC, which is the same as our current JS stack size,
# so it will overflow and crash otherwise.
# On MinGW it defaults to 2MB.
if(WIN32)
    if(MSVC)
        set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} /STACK:8388608")
    elseif(CMAKE_C_COMPILER_ID MATCHES "Clang" AND NOT MINGW)
        # Clang frontend (clang.exe) targeting the MSVC ABI (using lld-link)
        set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Xlinker /STACK:8388608")
    else()
        set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,--stack,8388608")
    endif()
endif()

# MacOS and GCC 11 or later need -Wno-maybe-uninitialized
# https://github.com/quickjs-ng/quickjs/issues/453
if(APPLE AND CMAKE_C_COMPILER_ID STREQUAL "GNU" AND CMAKE_C_COMPILER_VERSION VERSION_GREATER_EQUAL 11)
    xcheck_add_c_compiler_flag(-Wno-maybe-uninitialized)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "WASI")
    add_compile_definitions(
        _WASI_EMULATED_PROCESS_CLOCKS
        _WASI_EMULATED_SIGNAL
    )
    add_link_options(
        -Wl,-z,stack-size=2097152
        -lwasi-emulated-process-clocks
        -lwasi-emulated-signal
    )
endif()

if(CMAKE_BUILD_TYPE MATCHES "Debug")
    xcheck_add_c_compiler_flag(/Od)
    xcheck_add_c_compiler_flag(-O0)
    xcheck_add_c_compiler_flag(-ggdb)
    xcheck_add_c_compiler_flag(-fno-omit-frame-pointer)
endif()

if(BUILD_SHARED_LIBS)
    message(STATUS "Building a shared library")
endif()

if(QJS_ENABLE_ASAN)
message(STATUS "Building with ASan")
add_compile_options(
    -fsanitize=address
    -fno-sanitize-recover=all
    -fno-omit-frame-pointer
)
add_link_options(
    -fsanitize=address
    -fno-sanitize-recover=all
    -fno-omit-frame-pointer
)
endif()

if(QJS_ENABLE_MSAN)
message(STATUS "Building with MSan")
add_compile_options(
    -fsanitize=memory
    -fno-sanitize-recover=all
    -fno-omit-frame-pointer
)
add_link_options(
    -fsanitize=memory
    -fno-sanitize-recover=all
    -fno-omit-frame-pointer
)
endif()

if(QJS_ENABLE_TSAN)
message(STATUS "Building with TSan")
add_compile_options(
    -fsanitize=thread
    -fno-sanitize-recover=all
    -fno-omit-frame-pointer
)
add_link_options(
    -fsanitize=thread
    -fno-sanitize-recover=all
    -fno-omit-frame-pointer
)
endif()

if(QJS_ENABLE_UBSAN)
message(STATUS "Building with UBSan")
add_compile_options(
    -fsanitize=undefined
    -fno-sanitize-recover=all
    -fno-omit-frame-pointer
)
add_link_options(
    -fsanitize=undefined
    -fno-sanitize-recover=all
    -fno-omit-frame-pointer
)
if(QJS_JIT AND CMAKE_C_COMPILER_ID MATCHES "Clang")
    # before a call through a pointer, this check reads 8 bytes in front of the function: code that the JIT made has nothing there, not even memory
    add_compile_options(-fno-sanitize=function)
endif()
endif()

if(QJS_ENABLE_GC_STRESS)
message(STATUS "Building with GC stress (FORCE_GC_AT_MALLOC)")
add_compile_definitions(FORCE_GC_AT_MALLOC)
endif()


# QuickJS library
#

xoption(QJS_PROFILE_RECORD "Build an engine that records a profile of itself for QJS_PROFILE (Clang)" OFF)
xoption(QJS_PROFILE_REQUIRED "Stop when QJS_PROFILE cannot be used" OFF)
set(QJS_PROFILE "" CACHE FILEPATH "Recorded profile that guides the build of the engine (Clang)")
xoption(QJS_GC_TRACE "Record every stop that memory causes in the file named by the variable QJS_GC_TRACE (tests/gc)" OFF)
xoption(QJS_ENV_VARS "Let variables of the environment (QJS_...) change the engine, for tests and measurements. One runs machine code from a file" OFF)
xoption(QJS_FAIL_ALLOC "Let any request for memory fail on demand, for tests/alloc-fail" OFF)
if(QJS_FAIL_ALLOC)
    add_compile_definitions(QJS_FAIL_ALLOC=1)
endif()
if(QJS_ENV_VARS)
    add_compile_definitions(QJS_ENV_VARS=1)
endif()
xoption(QJS_BUILD_LIBC "Build standard library modules as part of the library" OFF)
xoption(QJS_SMALL "Build an engine a third smaller, about 5% slower unless QJS_PROFILE is given too" OFF)
xoption(QJS_UNWIND_TABLES "Keep the tables for walking the C stack in a release build by Clang: crash reports then name the engine's own callers" OFF)
xoption(QJS_PACKED_RELOCS "Pack the addresses that are adjusted at the start of the program (needs glibc 2.36 or later)" OFF)
macro(add_qjs_libc_if_needed target)
    if(NOT QJS_BUILD_LIBC)
        target_link_libraries(${target} PRIVATE qjs-libc)
    endif()
endmacro()
macro(add_static_if_needed target)
    if(QJS_BUILD_CLI_STATIC OR MINGW)
        target_link_options(${target} PRIVATE -static)
        if(MINGW)
            target_link_options(${target} PRIVATE -static-libgcc)
        endif()
    endif()
endmacro()

set(qjs_sources
    dtoa.c
    libregexp.c
    libunicode.c
    quickjs.c
)

if(QJS_BUILD_LIBC)
    list(APPEND qjs_sources quickjs-libc.c)
    # The definition must be added to the entire project.
    add_compile_definitions(QJS_BUILD_LIBC)
endif()
list(APPEND qjs_defines _GNU_SOURCE)
if(WIN32)
    # NB: Windows 7 is EOL and we are only supporting in so far as it doesn't interfere with progress.
    list(APPEND qjs_defines WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0601)
else()
    # UNIX-y platforms.
    list(APPEND qjs_libs m)
endif()
if(TVOS)
    list(APPEND qjs_defines _TVOS)
endif()
if(WATCHOS)
    list(APPEND qjs_defines _WATCHOS)
endif()
list(APPEND qjs_libs ${CMAKE_DL_LIBS})
find_package(Threads)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "WASI")
    list(APPEND qjs_libs ${CMAKE_THREAD_LIBS_INIT})
endif()

add_library(qjs ${qjs_sources})
xoption(QJS_EMBED "The interface of quickjs-embed.h, for programs that build on the engine as they would on V8 (Clang)" OFF)
if(QJS_EMBED)
    if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "QJS_EMBED needs Clang")
    endif()
    target_compile_definitions(qjs PUBLIC QJS_EMBED=1)
    # the register VM and values of one word, except where the stack VM is asked for or is all there is
    if(CMAKE_SIZEOF_VOID_P EQUAL 8 AND (NOT DEFINED QJS_REGVM OR QJS_REGVM) AND NOT "${CMAKE_C_FLAGS}" MATCHES "QJS_REGVM=0")
        target_compile_definitions(qjs PUBLIC QJS_REGVM=1 QJS_NAN_BOXING64=1)
        set(qjs_embed_regvm ON)
    endif()
endif()
xoption(QJS_HEAD8 "Objects with a header of 8 bytes: less memory, a little slower (64-bit Linux and Android)" OFF)
if(QJS_HEAD8)
    target_compile_definitions(qjs PUBLIC QJS_HEAD8=1)
elseif(QJS_EMBED)
    # the layout of objects, which quickjs-embed.h has to know as well: 32 bytes where the engine can have them
    if(CMAKE_SYSTEM_NAME MATCHES "^(Linux|Android)$" AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND NOT QJS_ENABLE_ASAN)
        target_compile_definitions(qjs PUBLIC QJS_SHAPE32=1)
    else()
        target_compile_definitions(qjs PUBLIC QJS_SHAPE32=0)
    endif()
endif()
xoption(QJS_FIELD4 "Ordinary objects with fields of 4 bytes where all their values fit (64-bit Linux and Android)" OFF)
if(QJS_FIELD4)
    target_compile_definitions(qjs PUBLIC QJS_FIELD4=1)
endif()
xoption(QJS_PACKED_ARRAYS "Arrays of numbers keep them as int32 or double (64-bit)" OFF)
if(QJS_PACKED_ARRAYS)
    target_compile_definitions(qjs PUBLIC QJS_PACKED_ARRAYS=1)
endif()
target_compile_definitions(qjs PRIVATE ${qjs_defines})
# The interpreter: the register VM with values of one word, which is the fastest, wherever the compiler and the processor can have it, and the stack VM
# elsewhere. What CMAKE_C_FLAGS says of QJS_REGVM is kept as it is, and then nothing is chosen here.
set(qjs_regvm OFF)
if("${CMAKE_C_FLAGS}" MATCHES "QJS_REGVM=1")
    set(qjs_regvm ON)
elseif(NOT "${CMAKE_C_FLAGS}" MATCHES "QJS_REGVM=0")
    include(CheckCSourceCompiles)
    set(CMAKE_REQUIRED_FLAGS "-Werror")
    check_c_source_compiles("
        #ifndef __clang__
        #error
        #endif
        typedef char words_of_64_bits[sizeof(void *) == 8 ? 1 : -1];
        __attribute__((preserve_none, noinline)) static int g(int a, int b) { return a + b; }
        __attribute__((preserve_none, noinline)) static int f(int a, int b) { __attribute__((musttail)) return g(b, a); }
        int main(int argc, char **argv) { (void)argv; return f(argc, 1); }" QJS_CAN_REGVM)
    unset(CMAKE_REQUIRED_FLAGS)
    set(default ${QJS_CAN_REGVM})
    if(MSVC OR EMSCRIPTEN OR CMAKE_SYSTEM_NAME STREQUAL "WASI")
        set(default OFF)
    endif()
    if(default)
        set(default ON)
    else()
        set(default OFF)
    endif()
    option(QJS_REGVM "The register VM (Clang 19 or later, x86-64 and arm64); OFF: the stack VM" ${default})
    if(DEFINED ENV{QJS_REGVM})
        set(QJS_REGVM $ENV{QJS_REGVM})
    endif()
    if(QJS_REGVM AND NOT QJS_CAN_REGVM)
        message(FATAL_ERROR "QJS_REGVM needs Clang 19 or later (preserve_none, musttail) and a 64-bit x86-64 or arm64")
    endif()
    if(QJS_REGVM)
        set(qjs_regvm ON)
        option(QJS_NAN_BOXING64 "A JavaScript value is one word of 64 bits (OFF: two)" ON)
        target_compile_definitions(qjs PUBLIC QJS_REGVM=1)
        if(QJS_NAN_BOXING64)
            target_compile_definitions(qjs PUBLIC QJS_NAN_BOXING64=1)
        endif()
    elseif(NOT default AND NOT QJS_EMBED AND NOT QJS_JIT)
        message(WARNING "This build has the stack VM, which is slower: the register VM needs Clang 19 or later and a 64-bit x86-64 or arm64 (for example -DCMAKE_C_COMPILER=clang-19). -DQJS_REGVM=OFF says that the stack VM is meant.")
    endif()
endif()
if(qjs_embed_regvm OR QJS_JIT)
    set(qjs_regvm ON)
endif()
message(STATUS "  Register VM: ${qjs_regvm}")
# The stack interpreter jumps from each instruction straight to the next one. Clang 19, and what Apple made of it, let all instructions share one jump unless they
# are told that so many copies are meant: that is about 5 % slower. Later versions know such a jump. The register VM has a function for each instruction.
if(NOT qjs_regvm AND NOT QJS_SMALL AND
   (CMAKE_C_COMPILER_ID STREQUAL "AppleClang" OR (CMAKE_C_COMPILER_ID STREQUAL "Clang" AND CMAKE_C_COMPILER_VERSION MATCHES "^19[.]")))
    check_c_compiler_flag("-mllvm -tail-dup-pred-size=5000" QJS_HAVE_TAIL_DUP_SIZE)
    if(QJS_HAVE_TAIL_DUP_SIZE)
        target_compile_options(qjs PRIVATE "SHELL:-mllvm -tail-dup-pred-size=5000" "SHELL:-mllvm -tail-dup-succ-size=5000")
    endif()
endif()
if(QJS_SMALL)
    if(MSVC)
        target_compile_options(qjs PRIVATE $<$<NOT:$<CONFIG:Debug>>:/O1>)
    else()
        # each function on its own, so that the linker leaves out what the program does not use
        target_compile_options(qjs PRIVATE $<$<NOT:$<CONFIG:Debug>>:-Os> -ffunction-sections -fdata-sections)
    endif()
    if(APPLE)
        target_link_options(qjs PUBLIC "LINKER:-dead_strip")
    elseif(NOT WIN32 AND NOT EMSCRIPTEN AND NOT CMAKE_SYSTEM_NAME STREQUAL "WASI")
        # The tables for walking the stack are for debuggers, crash reports and C++ exceptions, none of which pass through the engine.
        target_compile_options(qjs PRIVATE -fno-asynchronous-unwind-tables -fno-unwind-tables)
        target_link_options(qjs PUBLIC "LINKER:--gc-sections")
    endif()
endif()
if(CMAKE_C_COMPILER_ID MATCHES "Clang" AND NOT QJS_UNWIND_TABLES AND NOT QJS_SMALL AND CMAKE_SYSTEM_NAME MATCHES "^(Linux|Android)$")
    # 7% of the engine, which only debuggers, profilers, crash reports and C++ exceptions read; an exception must not pass through the engine
    target_compile_options(qjs PRIVATE "$<$<CONFIG:Release>:-fno-asynchronous-unwind-tables;-fno-unwind-tables>")
endif()
if(QJS_PACKED_RELOCS)
    # addresses to be adjusted when the program is loaded, 64 to 2 words where the C library knows the form
    include(CheckCSourceCompiles)
    set(CMAKE_REQUIRED_LINK_OPTIONS "LINKER:-z,pack-relative-relocs;LINKER:--fatal-warnings")
    check_c_source_compiles("int main(void) { return 0; }" QJS_HAVE_RELR)
    unset(CMAKE_REQUIRED_LINK_OPTIONS)
    if(NOT QJS_HAVE_RELR)
        message(FATAL_ERROR "QJS_PACKED_RELOCS: this linker cannot pack them")
    endif()
    target_link_options(qjs PUBLIC "LINKER:-z,pack-relative-relocs")
endif()
# A release build by Clang leaves out what nothing calls. The options for linking are for the engine's own programs, and for the engine as a shared
# library: a program that links the static one chooses for itself (QJS_SMALL chooses for it).
set(QJS_LINK_UNUSED "")
if(CMAKE_C_COMPILER_ID MATCHES "Clang" AND NOT MSVC AND NOT QJS_SMALL AND CMAKE_SYSTEM_NAME MATCHES "^(Linux|Android|Darwin|iOS)$")
    target_compile_options(qjs PRIVATE "$<$<CONFIG:Release>:-ffunction-sections;-fdata-sections>")
    if(APPLE)
        set(QJS_LINK_UNUSED "$<$<CONFIG:Release>:LINKER:-dead_strip>")
    else()
        set(QJS_LINK_UNUSED "$<$<CONFIG:Release>:LINKER:--gc-sections>")
    endif()
    target_link_options(qjs PRIVATE "${QJS_LINK_UNUSED}")
endif()
if(CMAKE_C_COMPILER_ID MATCHES "Clang" AND NOT MSVC AND NOT QJS_SMALL AND NOT QJS_PROFILE)
    # Clang's own limit, 225, makes the engine 4% larger and no faster.
    include(CheckCCompilerFlag)
    check_c_compiler_flag("-mllvm -inline-threshold=150" QJS_HAVE_INLINE_THRESHOLD)
    if(QJS_HAVE_INLINE_THRESHOLD)
        target_compile_options(qjs PRIVATE "$<$<CONFIG:Release>:SHELL:-mllvm -inline-threshold=150>")
    endif()
endif()
if(CMAKE_C_COMPILER_ID MATCHES "Clang" AND NOT MSVC)
    # the functions of `std` and `os` wait for the system, not for the processor
    set_property(SOURCE quickjs-libc.c APPEND PROPERTY COMPILE_OPTIONS "$<$<CONFIG:Release>:-Os>")
endif()
include("${CMAKE_CURRENT_SOURCE_DIR}/profile.cmake")
if(QJS_PROFILE_RECORD)
    qjs_record_profile(qjs)
elseif(QJS_PROFILE)
    qjs_use_profile(qjs "${QJS_PROFILE}")
endif()
target_include_directories(qjs PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_link_libraries(qjs PUBLIC ${qjs_libs})
# What a unit of code compiled ahead of time defines. The register VM names it weakly, with or without the JIT, and it is not there without a unit:
# on Apple's systems the linker has to be told of each such name. A name that nothing refers to changes nothing.
if(APPLE)
    foreach(symbol aot_abi aot_bundle_tag aot_count aot_layout aot_layout_ctor aot_layout_fn_created aot_layouts_build aot_layouts_build_for
            aot_release aot_table aot_unit_head aot_unit_script jit_unit wasm_unit)
        target_link_options(qjs PUBLIC "LINKER:-U,_qjs_${symbol}")
    endforeach()
endif()
# Clang for Windows does not link its own support library, which divides numbers of 128 bits and knows what the processor can do.
if(WIN32 AND CMAKE_C_COMPILER_ID STREQUAL "Clang" AND CMAKE_C_SIMULATE_ID STREQUAL "MSVC")
    execute_process(COMMAND ${CMAKE_C_COMPILER} --print-libgcc-file-name --rtlib=compiler-rt
        OUTPUT_VARIABLE qjs_clang_rt OUTPUT_STRIP_TRAILING_WHITESPACE)
    file(TO_CMAKE_PATH "${qjs_clang_rt}" qjs_clang_rt)
    message(STATUS "Support library of Clang: ${qjs_clang_rt}")
    if(EXISTS "${qjs_clang_rt}")
        target_link_libraries(qjs PUBLIC "${qjs_clang_rt}")
    endif()
endif()
include(jit/jit.cmake)

# Pass a compiler definition so that Windows gets its declspec's right.
get_target_property(QJS_LIB_TYPE qjs TYPE)
if(QJS_LIB_TYPE STREQUAL "SHARED_LIBRARY")
    target_compile_definitions(qjs
        PRIVATE BUILDING_QJS_SHARED
        PUBLIC  USING_QJS_SHARED
    )
endif()

# An interface library for modules.
add_library(qjs_module_lib INTERFACE)
target_include_directories(qjs_module_lib INTERFACE
    $<TARGET_PROPERTY:qjs,INTERFACE_INCLUDE_DIRECTORIES>
)
target_compile_definitions(qjs_module_lib INTERFACE
    QUICKJS_NG_MODULE_BUILD
    $<TARGET_PROPERTY:qjs,INTERFACE_COMPILE_DEFINITIONS>
)
if(WIN32)
    # Since Windows cannot resolve symbols at load time, we need to
    # explicitly link it to qjs.
    target_link_libraries(qjs_module_lib INTERFACE
        qjs
    )
endif()

if(NOT QJS_BUILD_LIBC)
    add_library(qjs-libc STATIC quickjs-libc.c)
    target_compile_definitions(qjs-libc PRIVATE ${qjs_defines})
    target_link_libraries(qjs-libc PRIVATE ${qjs_libs} qjs)
endif()

if(EMSCRIPTEN)
    add_executable(qjs_wasm ${qjs_sources})
    target_link_options(qjs_wasm PRIVATE
        # in emscripten 3.x, this will be set to 16k which is too small for quickjs. #write sth. to force github rebuild
        -sSTACK_SIZE=2097152 # let it be 2m = 2 * 1024 * 1024 = 2097152, otherwise, stack overflow may be occured at bootstrap
        -sNO_INVOKE_RUN
        -sNO_EXIT_RUNTIME
        -sMODULARIZE # do not mess the global
        -sEXPORT_ES6 # export js file to morden es module
        -sEXPORT_NAME=getQuickJs # give a name
        -sTEXTDECODER=1 # it will be 2 if we use -Oz, and that will cause js -> c string convertion fail
        -sNO_DEFAULT_TO_CXX # this project is pure c project, no need for c plus plus handle
        -sEXPORTED_RUNTIME_METHODS=ccall,cwrap
    )
    target_compile_definitions(qjs_wasm PRIVATE ${qjs_defines})
    target_link_libraries(qjs_wasm PRIVATE m)
endif()


# QuickJS bytecode compiler
#

add_executable(qjsc
    qjsc.c
)
add_qjs_libc_if_needed(qjsc)
add_static_if_needed(qjsc)
target_compile_definitions(qjsc PRIVATE ${qjs_defines})
target_link_libraries(qjsc PRIVATE qjs)


# QuickJS CLI
#

add_executable(qjs_exe
    gen/repl.c
    gen/standalone.c
    qjs.c
)
add_qjs_libc_if_needed(qjs_exe)
add_static_if_needed(qjs_exe)
set_target_properties(qjs_exe PROPERTIES
    OUTPUT_NAME "qjs"
    PDB_NAME "qjs_cli"
    COMPILE_PDB_NAME "qjs_cli"
)
target_compile_definitions(qjs_exe PRIVATE ${qjs_defines})
target_link_libraries(qjs_exe PRIVATE qjs)
if (NOT WIN32)
    set_target_properties(qjs_exe PROPERTIES ENABLE_EXPORTS TRUE)
endif()

# WASI Reactor
#

if(CMAKE_SYSTEM_NAME STREQUAL "WASI")
    option(QJS_WASI_REACTOR "Build WASI reactor (exports library functions, no _start)" OFF)
    if(QJS_WASI_REACTOR)
        add_executable(qjs_wasi
            quickjs-libc.c
            qjs-wasi-reactor.c
        )
        set_target_properties(qjs_wasi PROPERTIES
            OUTPUT_NAME "qjs"
            SUFFIX ".wasm"
        )
        target_compile_definitions(qjs PRIVATE BUILDING_QJS_SHARED)
        target_compile_definitions(qjs_wasi PRIVATE ${qjs_defines} BUILDING_QJS_SHARED)
        target_link_libraries(qjs_wasi qjs)
        target_link_options(qjs_wasi PRIVATE
            -mexec-model=reactor
            # Export all symbols with default visibility (JS_EXTERN functions)
            -Wl,--export-dynamic
            # Memory management (libc symbols need explicit export)
            -Wl,--export=malloc
            -Wl,--export=free
            -Wl,--export=realloc
            -Wl,--export=calloc
            # Enable hosts to pass callbacks to JS_SetInterruptHandler,
            # JS_SetModuleLoaderFunc2, etc.
            -Wl,--export-table
            -Wl,--growable-table
        )
    endif()
endif()

if(QJS_BUILD_CLI_WITH_MIMALLOC OR QJS_BUILD_CLI_WITH_STATIC_MIMALLOC)
    find_package(mimalloc REQUIRED)
    target_compile_definitions(qjs_exe PRIVATE QJS_USE_MIMALLOC)
    # Upstream mimalloc doesn't provide a way to know if both libraries are supported.
    if(QJS_BUILD_CLI_WITH_STATIC_MIMALLOC)
        target_link_libraries(qjs_exe PRIVATE mimalloc-static)
    else()
        target_link_libraries(qjs_exe PRIVATE mimalloc)
    endif()
endif()

# Test262 runner
#

if(NOT EMSCRIPTEN)
    add_executable(run-test262
        run-test262.c
    )
    add_qjs_libc_if_needed(run-test262)
    target_compile_definitions(run-test262 PRIVATE ${qjs_defines})
    target_link_libraries(run-test262 PRIVATE qjs)
endif()

# C API tests
#

add_executable(api-test
    api-test.c
)
target_compile_definitions(api-test PRIVATE ${qjs_defines})
target_link_libraries(api-test PRIVATE qjs)
add_qjs_libc_if_needed(api-test)

add_executable(embed-test
    tests/embed.c
)
target_compile_definitions(embed-test PRIVATE ${qjs_defines})
target_link_libraries(embed-test PRIVATE qjs)

if(NOT WIN32 AND NOT EMSCRIPTEN AND NOT QJS_BUILD_LIBC)
    add_executable(gc-run EXCLUDE_FROM_ALL tests/gc/run.c)
    target_compile_definitions(gc-run PRIVATE ${qjs_defines})
    target_link_libraries(gc-run PRIVATE qjs-libc qjs)
endif()

add_executable(memory-target-test tests/memory-target.c)
target_compile_definitions(memory-target-test PRIVATE ${qjs_defines})
target_link_libraries(memory-target-test PRIVATE qjs)
add_executable(fixed-memory-test tests/fixed-memory.c)
target_compile_definitions(fixed-memory-test PRIVATE ${qjs_defines})
target_link_libraries(fixed-memory-test PRIVATE qjs)

if(QJS_FAIL_ALLOC)
    add_executable(alloc-fail tests/alloc-fail/run.c)
    target_compile_definitions(alloc-fail PRIVATE ${qjs_defines})
    target_link_libraries(alloc-fail PRIVATE qjs)
    # what the compilers for machine code ask the system for can fail too: the program is linked in one, and its calls go through run.c
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT BUILD_SHARED_LIBS)
        target_compile_definitions(alloc-fail PRIVATE WRAPPED=1)
        target_link_options(alloc-fail PRIVATE -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=mmap)
    endif()
endif()

if(QJS_EMBED)
    foreach(name embed-host embed-mem embed-texts embed-gc)
        add_executable(${name}-test tests/${name}.c)
        target_compile_definitions(${name}-test PRIVATE ${qjs_defines})
        target_link_libraries(${name}-test PRIVATE qjs Threads::Threads)
    endforeach()
endif()

add_executable(lre-test
    lre-test.c
    libregexp.c
    libunicode.c
)
target_compile_definitions(lre-test PRIVATE ${qjs_defines})

foreach(program qjsc qjs_exe api-test embed-test)
    target_link_options(${program} PRIVATE "${QJS_LINK_UNUSED}")
endforeach()

include(modules/modules.cmake)

# Unicode generator
#

# Note: do not link libunicode.c here, it needs the generated libunicode-table.h,
# which would make it impossible to regenerate the table from scratch.
add_executable(unicode_gen EXCLUDE_FROM_ALL
    unicode_gen.c
)
target_compile_definitions(unicode_gen PRIVATE ${qjs_defines})

# These programs contain bytecode, and each VM has its own.
if(qjs_regvm)
    set(qjs_gen .regvm.c)
else()
    set(qjs_gen .c)
endif()
add_executable(function_source
    gen/function_source${qjs_gen}
)
add_qjs_libc_if_needed(function_source)
target_include_directories(function_source PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(function_source PRIVATE ${qjs_defines})
target_link_libraries(function_source PRIVATE qjs)

# Examples
#

if(QJS_BUILD_EXAMPLES)
    if(WIN32 AND NOT (QJS_LIB_TYPE STREQUAL "SHARED_LIBRARY"))
        message(AUTHOR_WARNING
            "Binary modules used with static qjs on Windows. There might be\n"
            "runtime errors when the module is used due to two copies of qjs\n"
            "in memory.\n"
            "Please use \"-DBUILD_SHARED_LIBS=true\" if possible."
        )
    endif()

    add_executable(hello
        gen/hello${qjs_gen}
    )
    add_qjs_libc_if_needed(hello)
    target_include_directories(hello PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(hello PRIVATE ${qjs_defines})
    target_link_libraries(hello PRIVATE qjs)

    add_executable(hello_module
        gen/hello_module${qjs_gen}
    )
    add_qjs_libc_if_needed(hello_module)
    target_include_directories(hello_module PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(hello_module PRIVATE ${qjs_defines})
    target_link_libraries(hello_module PRIVATE qjs)

    add_library(fib MODULE examples/fib.c)
    set_target_properties(fib PROPERTIES
        PREFIX ""
    )
    target_link_libraries(fib PRIVATE qjs_module_lib)
    if(APPLE)
        target_link_options(fib PRIVATE -undefined dynamic_lookup)
    endif()

    add_library(point MODULE examples/point.c)
    set_target_properties(point PROPERTIES
        PREFIX ""
    )
    target_link_libraries(point PRIVATE qjs_module_lib)
    if(APPLE)
        target_link_options(point PRIVATE -undefined dynamic_lookup)
    endif()

    add_executable(test_fib
        gen/test_fib${qjs_gen}
    )
    add_qjs_libc_if_needed(test_fib)
    target_include_directories(test_fib PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(test_fib PRIVATE ${qjs_defines})
    target_link_libraries(test_fib PRIVATE qjs)
    # Loads fib.so which depends on symbols from libqjs.
    set_target_properties(test_fib PROPERTIES ENABLE_EXPORTS TRUE)
endif()

# Install target
#

if (QJS_ENABLE_INSTALL)
    file(STRINGS quickjs.h quickjs_h REGEX QJS_VERSION)
    string(REGEX MATCH "QJS_VERSION_MAJOR ([0-9]*)" _ "${quickjs_h}")
    set(QJS_VERSION_MAJOR ${CMAKE_MATCH_1})
    string(REGEX MATCH "QJS_VERSION_MINOR ([0-9]*)" _ "${quickjs_h}")
    set(QJS_VERSION_MINOR ${CMAKE_MATCH_1})
    string(REGEX MATCH "QJS_VERSION_PATCH ([0-9]*)" _ "${quickjs_h}")
    set(QJS_VERSION_PATCH ${CMAKE_MATCH_1})
    set_target_properties(qjs PROPERTIES
        VERSION ${QJS_VERSION_MAJOR}.${QJS_VERSION_MINOR}.${QJS_VERSION_PATCH}
        SOVERSION ${QJS_VERSION_MAJOR}
    )
    # a program that includes the installed header has values of the size that the library was built with
    get_target_property(defines qjs INTERFACE_COMPILE_DEFINITIONS)
    if("${defines} ${CMAKE_C_FLAGS}" MATCHES "QJS_NAN_BOXING64=1")
        file(READ quickjs.h quickjs_h)
        string(REPLACE "#define QJS_NAN_BOXING64 0" "#define QJS_NAN_BOXING64 1" installed_h "${quickjs_h}")
        if(installed_h STREQUAL quickjs_h)
            message(FATAL_ERROR "quickjs.h has no default for QJS_NAN_BOXING64")
        endif()
        file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/installed/quickjs.h" "${installed_h}")
        install(FILES "${CMAKE_CURRENT_BINARY_DIR}/installed/quickjs.h" DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    else()
        install(FILES quickjs.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    endif()
    if(QJS_EMBED)
        install(FILES quickjs-embed.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    endif()
    if(QJS_BUILD_LIBC)
        install(FILES quickjs-libc.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    endif()
    if(NOT IOS AND NOT TVOS AND NOT WATCHOS)
        install(TARGETS qjs_exe RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
        install(TARGETS qjsc RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
        install(FILES qjs.man DESTINATION ${CMAKE_INSTALL_DATADIR}/man/man1 RENAME qjs.1)
        install(FILES qjsc.man DESTINATION ${CMAKE_INSTALL_DATADIR}/man/man1 RENAME qjsc.1)
    endif()
    install(TARGETS qjs EXPORT qjsConfig
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
            LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
    install(EXPORT qjsConfig DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/qjs)
    install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DOCDIR})
    install(DIRECTORY examples DESTINATION ${CMAKE_INSTALL_DOCDIR})
endif()
