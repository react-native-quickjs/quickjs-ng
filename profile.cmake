# Builds of the engine that are guided by a recorded profile (Clang only): the compiler learns which code is hot, places it together and inlines there.
#
#   qjs_record_profile(target)          the program writes a .profraw file when it ends, to where LLVM_PROFILE_FILE says
#   qjs_use_profile(target file)        uses what llvm-profdata made of such files: .profdata, or .proftext, the form that every version of Clang can
#                                       read after its own llvm-profdata converted it, which is done here
#
# A function whose code is no longer what the profile saw is compiled as without one. A profile that cannot be used is a warning, not an error.

# Functions are looked up by name, and the name of a static one has its file in it: without the directory, so that a profile holds in any other.
set(QJS_PROFILE_FLAGS "SHELL:-mllvm -static-func-full-module-prefix=false")
# Without the first two the hot code takes in what it calls so freely that the library grows by 40%. The others compile for size what is behind the
# first 99.99% of all that was counted: at Clang's own 95%, code that counts when the JIT runs was lost behind the large counts of the interpreter.
# Not every Clang has all of them: each is tried.
set(QJS_PROFILE_TUNING inline-savings-multiplier=1 inline-savings-profitable-multiplier=1 pgo-cold-func-opt=optsize pgso-lwss-only=false
    pgso-cutoff-instr-prof=999900)
if(QJS_SMALL)
    # a function marked `inline` gets no more room than any other: those that write one byte were copied to hundreds of places
    list(APPEND QJS_PROFILE_TUNING inlinehint-threshold=75)
endif()

function(qjs_record_profile target)
    if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "recording a profile of the engine needs Clang")
    endif()
    # The handlers of the interpreters are left out. They are quick because what is slow in them is a call at their end: a compiler that knows how hot
    # they are inlines it, and then each saves registers that it does not need.
    set(list "${CMAKE_CURRENT_BINARY_DIR}/${target}-profile.list")
    file(WRITE "${list}" "[llvm]\nfunction:regvm_t_*=skip\nfunction:jw_i_*=skip\ndefault:allow\n")
    # the JIT compiles on a thread of its own, and both count
    target_compile_options(${target} PRIVATE -fprofile-generate -fprofile-update=atomic "-fprofile-list=${list}" ${QJS_PROFILE_FLAGS})
    target_link_options(${target} PUBLIC -fprofile-generate)
endfunction()

# A profile that cannot be used costs speed or size, and nothing else: whether that stops the build is for QJS_PROFILE_REQUIRED to say.
function(qjs_no_profile why)
    if(QJS_PROFILE_REQUIRED)
        message(FATAL_ERROR "the engine cannot be built with its profile: ${why}")
    endif()
    message(WARNING "the engine is built without its profile: ${why}")
endfunction()

function(qjs_use_profile target file)
    if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang" OR MSVC)
        qjs_no_profile("${CMAKE_C_COMPILER_ID} cannot read it")
        return()
    endif()
    get_filename_component(file "${file}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    if(NOT EXISTS "${file}")
        message(FATAL_ERROR "no profile ${file}")
    endif()
    if(file MATCHES "\\.proftext$")
        get_filename_component(dir "${CMAKE_C_COMPILER}" REALPATH)
        get_filename_component(dir "${dir}" DIRECTORY)
        string(REGEX MATCH "^[0-9]+" major "${CMAKE_C_COMPILER_VERSION}")
        find_program(QJS_PROFDATA NAMES llvm-profdata llvm-profdata-${major} HINTS "${dir}" NO_DEFAULT_PATH)
        if(APPLE AND NOT QJS_PROFDATA)
            execute_process(COMMAND xcrun --find llvm-profdata OUTPUT_VARIABLE found OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
            set(QJS_PROFDATA "${found}" CACHE FILEPATH "" FORCE)
        endif()
        # the one of another version may do as well, which is tried below
        file(GLOB others /usr/lib/llvm-*/bin)
        find_program(QJS_PROFDATA NAMES llvm-profdata-${major} llvm-profdata PATHS ${others})
        set(tool "${QJS_PROFDATA}")
        if(NOT tool)
            qjs_no_profile("there is no llvm-profdata")
            return()
        endif()
        set(out "${CMAKE_CURRENT_BINARY_DIR}/${target}.profdata")
        execute_process(COMMAND ${tool} merge -o "${out}" "${file}" RESULT_VARIABLE rc ERROR_VARIABLE err)
        if(NOT rc EQUAL 0)
            qjs_no_profile("${err}")
            return()
        endif()
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${file}")
        set(file "${out}")
    endif()
    # Clang reads the files of older versions, and stops at one that is newer.
    set(probe "${CMAKE_CURRENT_BINARY_DIR}/${target}-profile.c")
    file(WRITE "${probe}" "int qjs_profile_probe;\n")
    execute_process(COMMAND "${CMAKE_C_COMPILER}" "-fprofile-use=${file}" -c "${probe}" -o "${probe}.o" RESULT_VARIABLE rc ERROR_VARIABLE err)
    if(NOT rc EQUAL 0)
        qjs_no_profile("${err}")
        return()
    endif()
    set(tuning)
    foreach(option ${QJS_PROFILE_TUNING})
        execute_process(COMMAND "${CMAKE_C_COMPILER}" -mllvm -${option} -c "${probe}" -o "${probe}.o" RESULT_VARIABLE rc OUTPUT_QUIET ERROR_QUIET)
        if(rc EQUAL 0)
            list(APPEND tuning "SHELL:-mllvm -${option}")
        endif()
    endforeach()
    target_compile_options(${target} PRIVATE "-fprofile-use=${file}" ${QJS_PROFILE_FLAGS} ${tuning}
        # out-of-date: one line for each file says how many of its functions changed since the profile was recorded, and are built without counts
        -Wno-profile-instr-unprofiled -Wprofile-instr-out-of-date -Wno-error=profile-instr-out-of-date -Wno-backend-plugin)
endfunction()
