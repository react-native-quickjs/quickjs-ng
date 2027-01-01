# The JIT of the register VM. Off unless asked for: without QJS_JIT nothing of it is compiled.
#
# To be included by CMakeLists.txt after add_library(qjs ...). Turns on QJS_REGVM, QJS_NAN_BOXING64 and QJS_AOT, which it needs, and
# needs Clang with `musttail` and `preserve_none`. On Windows: x86-64, and Clang for its own command line, not clang-cl.
xoption(QJS_JIT "Compile hot functions at run time (register VM, x86-64 and arm64)" OFF)
xoption(QJS_JIT_DEBUG "Verifiers, dumps and forced exits for the JIT" OFF)
xoption(QJS_JIT_BASELINE "Baseline code made from the interpreter's handlers" ON)
xoption(QJS_JIT_AHEAD "Run only code that was compiled beforehand, without the compiler" OFF)
# WebAssembly. Modules can be compiled beforehand: QJS_WASM_UNIT names the assembler file the tool wrote (jit/wasmc.c), or QJS_WASM_MODULES the
# .wasm files, which are then compiled as part of the build. With QJS_JIT_AHEAD all other modules are interpreted.
xoption(QJS_WASM "WebAssembly (needs QJS_JIT or QJS_JIT_AHEAD)" OFF)
xoption(QJS_WASM_SIMD "128-bit vectors in WebAssembly modules" ON)
xoption(QJS_WASM_GC "Structs, arrays and casts in WebAssembly modules" OFF)
# On iOS addresses are few.
if(CMAKE_SYSTEM_NAME MATCHES "Linux|Android|Darwin|Windows")
    set(wasm_guard ON)
else()
    set(wasm_guard OFF)
endif()
xoption(QJS_WASM_GUARD "Let the processor find accesses outside a WebAssembly memory (6 GB of addresses each, a handler for SIGSEGV)" ${wasm_guard})
set(QJS_WASM_UNIT "" CACHE FILEPATH "WebAssembly modules compiled ahead of time (an assembler file)")
set(QJS_WASM_MODULES "" CACHE STRING "WebAssembly modules to compile while building (a list of files)")

if(QJS_WASM AND NOT QJS_JIT)
    if(NOT QJS_JIT_AHEAD)
        message(FATAL_ERROR "QJS_WASM needs QJS_JIT, or QJS_JIT_AHEAD to interpret all modules")
    endif()
    if(QJS_WASM_UNIT OR QJS_WASM_MODULES)
        message(FATAL_ERROR "Modules that are compiled beforehand need QJS_JIT")
    endif()
    if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "QJS_WASM needs Clang")
    endif()
    # all modules are interpreted, and the engine is otherwise the one without the JIT
    target_sources(qjs PRIVATE quickjs-jit-mem.c quickjs-wasm-parse.c quickjs-wasm-build.c quickjs-wasm-code.c)
    set_property(SOURCE quickjs-wasm-parse.c quickjs-wasm-build.c APPEND PROPERTY COMPILE_OPTIONS "$<$<CONFIG:Release>:-Os>")
    target_compile_definitions(qjs PUBLIC QJS_WASM=1 QJS_JIT_AHEAD=1 QJS_REGVM=1 QJS_NAN_BOXING64=1 QJS_WASM_SIMD=$<BOOL:${QJS_WASM_SIMD}>
        QJS_WASM_GC=$<BOOL:${QJS_WASM_GC}> QJS_WASM_GUARD=$<BOOL:${QJS_WASM_GUARD}>)
endif()

if(QJS_JIT)
    if(CMAKE_SYSTEM_NAME MATCHES "iOS|tvOS|watchOS|visionOS" AND NOT CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator" AND NOT QJS_JIT_AHEAD)
        message(FATAL_ERROR "QJS_JIT: apps on this system cannot map executable memory")
    endif()
    if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "QJS_JIT needs Clang")
    endif()
    if(QJS_ENABLE_UBSAN)
        # this check reads a mark in front of what is called, and code made at run time has none
        target_compile_options(qjs PRIVATE -fno-sanitize=function)
    endif()
    if(MSVC OR (WIN32 AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "AMD64|x86_64"))
        message(FATAL_ERROR "QJS_JIT: on Windows only for x86-64, and with clang, not clang-cl")
    endif()

    # what running compiled code takes
    target_sources(qjs PRIVATE
        quickjs-jit-mem.c
        quickjs-jit-ins.c
        quickjs-jit-regexp.c
    )
    if(NOT QJS_JIT_AHEAD)
    target_sources(qjs PRIVATE
        quickjs-jit-build.c
        quickjs-jit-inline.c
        quickjs-jit-frame.c
        quickjs-jit-passes.c
        quickjs-jit-vec.c
        quickjs-jit-ra.c
        quickjs-jit-lower.c
        quickjs-jit-x64.c
        quickjs-jit-arm64.c
        quickjs-jit-core.c
    )
    endif()
    # The compilers are half a megabyte of code, most of which runs on a thread of its own and little of it often: they are compiled for size. What
    # runs with the program (-mem, -ins and -regexp) is not.
    set(jit_small quickjs-jit-build.c quickjs-jit-inline.c quickjs-jit-frame.c quickjs-jit-passes.c quickjs-jit-vec.c quickjs-jit-ra.c quickjs-jit-lower.c
        quickjs-jit-x64.c quickjs-jit-arm64.c quickjs-jit-core.c quickjs-wasm-parse.c quickjs-wasm-build.c quickjs-wasm-opt.c)
    set_property(SOURCE ${jit_small} APPEND PROPERTY COMPILE_OPTIONS "$<$<CONFIG:Release>:-Os>")
    if(WIN32)
        # the system may write below the stack pointer, and Clang keeps values there in functions with a calling convention of other systems
        target_compile_options(qjs PRIVATE -mno-red-zone)
    endif()
    # public: quickjs.h declares the JIT's functions only then
    target_compile_definitions(qjs PUBLIC QJS_JIT=1 QJS_REGVM=1 QJS_NAN_BOXING64=1 QJS_AOT=1)
    if(QJS_JIT_AHEAD)
        target_compile_definitions(qjs PUBLIC QJS_JIT_AHEAD=1)
    endif()
    if(QJS_JIT_DEBUG)
        target_compile_definitions(qjs PRIVATE QJS_JIT_DEBUG=1)
    endif()

    # Saved machine code is good for one engine only: a checksum of all that has a say in how the engine comes out, so that the same sources, options
    # and compiler give the same one.
    set(QJS_JIT_BUILD_ID "" CACHE STRING "What saved machine code is compared with (empty: a checksum of sources, options and compiler)")
    set(jit_id "${QJS_JIT_BUILD_ID}")
    if(NOT jit_id AND NOT "${CMAKE_C_FLAGS}" MATCHES "QJS_JIT_BUILD_ID")
        file(GLOB jit_files CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.c ${CMAKE_CURRENT_SOURCE_DIR}/*.h ${CMAKE_CURRENT_SOURCE_DIR}/*.inc
            ${CMAKE_CURRENT_SOURCE_DIR}/jit/tplgen.c)
        set(jit_sums "${CMAKE_C_COMPILER_ID} ${CMAKE_C_COMPILER_VERSION} ${CMAKE_SYSTEM_PROCESSOR} ${CMAKE_C_FLAGS} ${CMAKE_BUILD_TYPE}")
        string(TOUPPER "${CMAKE_BUILD_TYPE}" jit_type)
        string(APPEND jit_sums " ${CMAKE_C_FLAGS_${jit_type}}")
        get_target_property(jit_defs qjs COMPILE_DEFINITIONS)
        get_directory_property(jit_dirdefs COMPILE_DEFINITIONS)
        string(APPEND jit_sums " ${jit_defs} ${jit_dirdefs} ${QJS_JIT_BASELINE} ${QJS_WASM} ${QJS_WASM_SIMD} ${QJS_WASM_GC} ${QJS_WASM_GUARD}")
        if(QJS_PROFILE)
            get_filename_component(jit_profile "${QJS_PROFILE}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
            list(APPEND jit_files "${jit_profile}")
        endif()
        foreach(f ${jit_files})
            file(SHA256 "${f}" jit_sum)
            string(APPEND jit_sums " ${jit_sum}")
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${f}")
        endforeach()
        string(SHA256 jit_id "${jit_sums}")
    endif()
    if(jit_id)
        set_property(SOURCE quickjs.c APPEND PROPERTY COMPILE_DEFINITIONS "QJS_JIT_BUILD_ID=\"${jit_id}\"")
    endif()

    if(QJS_WASM)
        # without the compiler, -build.c and -code.c are the validator
        target_sources(qjs PRIVATE quickjs-wasm-parse.c quickjs-wasm-build.c quickjs-wasm-code.c)
        # Nothing unwinds through these: only a debugger or a crash reporter reads their tables, so a build without debug information has none.
        set_property(SOURCE quickjs-wasm-parse.c quickjs-wasm-build.c quickjs-wasm-opt.c APPEND PROPERTY COMPILE_OPTIONS
            "$<$<OR:$<CONFIG:Release>,$<CONFIG:MinSizeRel>>:-fno-asynchronous-unwind-tables>;$<$<OR:$<CONFIG:Release>,$<CONFIG:MinSizeRel>>:-fno-unwind-tables>")
        if(NOT QJS_JIT_AHEAD)
            target_sources(qjs PRIVATE quickjs-wasm-opt.c)
            # Code that is kept between runs is good for one compiler only: a checksum of all that has a say in it.
            set(wasm_id "")
            foreach(f quickjs-wasm.h quickjs-wasm-int.h quickjs-wasm-parse.c quickjs-wasm-build.c quickjs-wasm-opt.c quickjs-wasm-code.c
                    quickjs-wasm-vec.inc quickjs-wasm-loop.inc quickjs-wasm-ra.inc quickjs-wasm-lower.inc quickjs-wasm-x64.inc quickjs-wasm-arm64.inc quickjs-jit.h quickjs-jit-ir.h quickjs-jit-asm.h
                    quickjs-jit-ra.c quickjs-jit-lower.c quickjs-jit-x64.c quickjs-jit-arm64.c quickjs-wasm-rt.inc
                    quickjs-wasm-interp.inc quickjs-wasm-iops.inc quickjs-wasm-itrans.inc quickjs-wasm-ivec.inc quickjs-wasm-prof.inc quickjs-wasm-stack.inc)
                file(SHA256 ${CMAKE_CURRENT_SOURCE_DIR}/${f} wasm_sum)
                string(APPEND wasm_id ${wasm_sum})
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/${f})
            endforeach()
            string(SHA256 wasm_id "${wasm_id}")
            set_source_files_properties(quickjs-wasm-code.c PROPERTIES COMPILE_DEFINITIONS "QJS_WASM_BUILD_ID=\"${wasm_id}\"")
        endif()
        target_compile_definitions(qjs PUBLIC QJS_WASM=1 QJS_WASM_SIMD=$<BOOL:${QJS_WASM_SIMD}> QJS_WASM_GC=$<BOOL:${QJS_WASM_GC}> QJS_WASM_GUARD=$<BOOL:${QJS_WASM_GUARD}>)

        # The tool that compiles modules, one for each processor. A cross build takes it from a build for this machine.
        if(NOT CMAKE_CROSSCOMPILING)
            foreach(cpu x64 arm64)
                string(TOUPPER ${cpu} cpu_upper)
                add_executable(qjswasmc-${cpu}
                    jit/wasmc.c
                    quickjs-wasm-parse.c
                    quickjs-wasm-build.c
                    quickjs-wasm-opt.c
                    quickjs-wasm-code.c
                    quickjs-jit-mem.c
                    quickjs-jit-ra.c
                    quickjs-jit-lower.c
                    quickjs-jit-x64.c
                    quickjs-jit-arm64.c
                )
                target_compile_definitions(qjswasmc-${cpu} PRIVATE ${qjs_defines} QJS_JIT=1 QJS_WASM=1 QJS_REGVM=1 QJS_NAN_BOXING64=1
                    QJS_AOT=1 QJS_WASM_SIMD=$<BOOL:${QJS_WASM_SIMD}> QJS_WASM_GC=$<BOOL:${QJS_WASM_GC}> QJS_WASM_GUARD=$<BOOL:${QJS_WASM_GUARD}> QJS_JIT_TARGET_${cpu_upper}=1)
                target_include_directories(qjswasmc-${cpu} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
                target_link_libraries(qjswasmc-${cpu} PRIVATE ${qjs_libs})
                # The options of the build are definitions for every target, but the tool has the compiler whatever the engine has.
                target_compile_options(qjswasmc-${cpu} PRIVATE -UQJS_JIT_AHEAD)
            endforeach()
        endif()

        set(wasm_unit "${QJS_WASM_UNIT}")
        if(QJS_WASM_MODULES AND NOT wasm_unit)
            if(CMAKE_CROSSCOMPILING)
                message(FATAL_ERROR "QJS_WASM_MODULES: compile them with qjswasmc on this machine, and give the result as QJS_WASM_UNIT")
            endif()
            if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64|ARM64")
                set(wasm_cpu arm64)
            else()
                set(wasm_cpu x64)
            endif()
            set(wasm_unit ${CMAKE_CURRENT_BINARY_DIR}/wasm_unit.S)
            set(wasm_format elf)
            if(APPLE)
                set(wasm_format macho)
            elseif(WIN32)
                set(wasm_format coff)
            endif()
            add_custom_command(OUTPUT ${wasm_unit}
                COMMAND qjswasmc-${wasm_cpu} --format ${wasm_format} $<$<BOOL:${QJS_WASM_GUARD}>:--guard> -o ${wasm_unit} ${QJS_WASM_MODULES}
                DEPENDS qjswasmc-${wasm_cpu} ${QJS_WASM_MODULES}
                COMMAND_EXPAND_LISTS VERBATIM)
        endif()
        if(wasm_unit)
            enable_language(ASM)
            target_sources(qjs PRIVATE ${wasm_unit})
            # the engine names the unit's symbol weakly, which does not take a member out of an archive
            if(APPLE)
                target_link_options(qjs INTERFACE "LINKER:-u,_qjs_wasm_unit")
            elseif(WIN32 AND CMAKE_C_SIMULATE_ID STREQUAL "MSVC")
                target_link_options(qjs INTERFACE "LINKER:/include:qjs_wasm_unit")
            else()
                target_link_options(qjs INTERFACE "LINKER:-u,qjs_wasm_unit")
            endif()
        endif()
    endif()

    # The templates: the engine compiled a second time with holes for operands, and its handlers written out as a table. The tool runs on
    # the build machine, which has to be the target's kind of machine here; a cross build makes the header beforehand.
    if(QJS_JIT_BASELINE AND NOT QJS_JIT_AHEAD AND NOT CMAKE_CROSSCOMPILING AND NOT APPLE)
        set(tpl_dir ${CMAKE_CURRENT_BINARY_DIR}/jit-tpl)
        file(MAKE_DIRECTORY ${tpl_dir})
        add_executable(qjs_tplgen jit/tplgen.c)
        get_target_property(tpl_defs qjs COMPILE_DEFINITIONS)
        add_library(qjs_tpl OBJECT quickjs.c)
        target_compile_definitions(qjs_tpl PRIVATE ${tpl_defs} QJS_JIT_TPL=1)
        # the handlers are compiled without the sanitizers, for the objects that the engine has with them
        if(QJS_ENABLE_ASAN AND NOT QJS_HEAD8)
            target_compile_definitions(qjs_tpl PRIVATE QJS_SHAPE32=0)
        endif()
        target_include_directories(qjs_tpl PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        # the tool reads ELF, which Clang can write for Windows as well
        set(tpl_target -fpie)
        if(WIN32 AND CMAKE_C_SIMULATE_ID STREQUAL "MSVC")
            # the driver refuses -fpie for this system, the compiler does not
            set(tpl_target --target=x86_64-pc-windows-msvc-elf
                -mno-red-zone
                "SHELL:-Xclang -mrelocation-model -Xclang pic -Xclang -pic-level -Xclang 2 -Xclang -pic-is-pie")
        elseif(WIN32)
            set(tpl_target -fpie -mno-red-zone --target=x86_64-w64-windows-gnu-elf)
        endif()
        # the last -O wins; no option that adds checks or marks to a function's start or end may be on
        target_compile_options(qjs_tpl PRIVATE -O2 -mcmodel=small -fomit-frame-pointer -ffunction-sections -fdata-sections
            ${tpl_target} -fno-jump-tables -fno-stack-protector -fcf-protection=none -fno-lto -fno-sanitize=all -g0)
        add_custom_command(OUTPUT ${tpl_dir}/quickjs-jit-tpl.h
            COMMAND qjs_tplgen $<TARGET_OBJECTS:qjs_tpl> > ${tpl_dir}/quickjs-jit-tpl.h
            DEPENDS qjs_tplgen qjs_tpl $<TARGET_OBJECTS:qjs_tpl>
            VERBATIM)
        add_custom_target(qjs_tpl_header DEPENDS ${tpl_dir}/quickjs-jit-tpl.h)
        add_dependencies(qjs qjs_tpl_header)
        target_include_directories(qjs PRIVATE ${tpl_dir})
    endif()
endif()
