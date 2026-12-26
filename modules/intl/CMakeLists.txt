# Copyright (c) Ammar Ahmed.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.
#
# Intl: js/intl.js has the rules of ECMA-402, and a platform in C++ has the languages. The target is qjs_intl. QJS_INTL chooses where they come from:
#
#   system      the ICU of the system, looked for when Intl is first used (Linux, Windows, macOS), android.icu, or Foundation on Apple's systems
#   mini        the languages of QJS_INTL_LOCALES, in the program
#   compressed  all languages, in the program, compressed
#   stub        none: US English only, for tests
#
# `mini` and `compressed` build ICU4C from its source, which is not in this repository:
#
#   QJS_INTL_ICU_DIR       ICU4C's `source` folder (icu/get-icu.sh fetches it)
#   QJS_INTL_ICU_DATA      its data, icudt*l.dat or icudt*l.dat.bz2; found by itself in data/in
#   QJS_INTL_LOCALES       en,de,… the languages; empty: all
#   QJS_INTL_DICTIONARIES  the word lists for text without spaces, such as Chinese and Thai: on for compressed, off for mini
#   QJS_INTL_ENCODINGS     the old text encodings for TextDecoder: on for compressed, off for mini
#   QJS_INTL_LEVEL         how hard to compress, 0 to 22; 0 leaves the data as it is
#   QJS_INTL_ZSTD          the target of a zstd that the program has already
#
# Intl's JavaScript is in the program as bytecode, which only the same engine can read. QJS_INTL_QJSC is a compiler built from it for the machine that
# builds (tools/bytecode/qjsc.c); in this repository the target qjsc is used. Without one the source is compiled when Intl is first used.

cmake_minimum_required(VERSION 3.13)
if(NOT QJS_ENGINE_TARGET)
  include("${CMAKE_CURRENT_LIST_DIR}/../engine-target.cmake")
endif()
enable_language(CXX)

set(root "${CMAKE_CURRENT_LIST_DIR}")
set(generated "${CMAKE_CURRENT_BINARY_DIR}/intl-generated")
if(NOT QJS_INTL OR QJS_INTL STREQUAL "none")
  set(QJS_INTL system)
endif()

# --- the JavaScript layer --------------------------------------------------

find_program(QJS_NODE NAMES node REQUIRED)
if(NOT DEFINED QJS_INTL_QJSC)
  set(QJS_INTL_QJSC "" CACHE FILEPATH "A bytecode compiler of this engine that runs on this machine")
endif()
set(embed --out "${generated}")
set(compiler)
if(QJS_INTL_QJSC)
  list(APPEND embed --qjsc "${QJS_INTL_QJSC}")
  set(compiler ${QJS_INTL_QJSC_TARGET})
elseif(QJS_ENGINE_TARGET STREQUAL "qjs" AND TARGET qjsc AND NOT CMAKE_CROSSCOMPILING)
  list(APPEND embed --engine-qjsc "$<TARGET_FILE:qjsc>")
  set(compiler qjsc)
else()
  message(STATUS "intl: no bytecode compiler (QJS_INTL_QJSC); js/intl.js is compiled when Intl is first used")
endif()
add_custom_command(
  OUTPUT "${generated}/IntlSource.h" "${generated}/IntlBlob.h" "${generated}/IntlBuildConfig.h"
  COMMAND "${QJS_NODE}" "${root}/scripts/embed-js.js" ${embed}
  DEPENDS "${root}/js/intl.js" "${root}/js/plural-data.js" "${root}/scripts/embed-js.js" ${compiler}
  COMMENT "Intl's JavaScript"
  VERBATIM)
add_custom_target(qjs_intl_generate DEPENDS "${generated}/IntlSource.h" "${generated}/IntlBlob.h" "${generated}/IntlBuildConfig.h")

# --- the library -----------------------------------------------------------

add_library(qjs_intl STATIC
  "${root}/cpp/IntlModule.cpp"
  "${root}/cpp/IntlPlatform.cpp"
  "${root}/cpp/IntlNumberParts.cpp")
add_dependencies(qjs_intl qjs_intl_generate)
target_include_directories(qjs_intl
  PUBLIC "$<BUILD_INTERFACE:${root}/cpp>"
  PRIVATE "${generated}" "${root}/.." "${root}" "${root}/desktop" "${root}/icu" "${root}/../text-encoding")
target_link_libraries(qjs_intl PUBLIC ${QJS_ENGINE_TARGET})
target_compile_features(qjs_intl PUBLIC cxx_std_20)
set_target_properties(qjs_intl PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(QJS_INTL STREQUAL "stub")
  # IntlPlatform.cpp has it
elseif(QJS_INTL STREQUAL "system")
  if(ANDROID)
    # IntlPlatform.kt has to be compiled into the app and attached by it; see README.md.
    target_sources(qjs_intl PRIVATE "${root}/android/IntlPlatform.cpp" "${root}/android/QjsJni.cpp")
    target_link_libraries(qjs_intl PUBLIC log)
  elseif(APPLE)
    # The platform registers itself when the program is loaded; the Swift file has the little that only Swift's Foundation can say.
    enable_language(OBJCXX)
    target_sources(qjs_intl PRIVATE "${root}/ios/IntlPlatform.mm")
    set_source_files_properties("${root}/ios/IntlPlatform.mm" PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(qjs_intl PUBLIC "-framework Foundation")
    find_program(QJS_SWIFTC NAMES swiftc)
    if(QJS_SWIFTC AND NOT CMAKE_CROSSCOMPILING)
      add_custom_command(
        OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/IntlLikelySubtags.o"
        COMMAND "${QJS_SWIFTC}" -O -parse-as-library -emit-object -o "${CMAKE_CURRENT_BINARY_DIR}/IntlLikelySubtags.o"
                "${root}/ios/IntlLikelySubtags.swift"
        DEPENDS "${root}/ios/IntlLikelySubtags.swift"
        VERBATIM)
      target_sources(qjs_intl PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/IntlLikelySubtags.o")
      set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/IntlLikelySubtags.o" PROPERTIES EXTERNAL_OBJECT ON GENERATED ON)
    endif()
  else()
    target_sources(qjs_intl PRIVATE "${root}/desktop/ICULoader.cpp" "${root}/desktop/IntlPlatformICU.cpp")
    target_compile_definitions(qjs_intl PUBLIC QJS_INTL_DESKTOP_PLATFORM=1)
    target_link_libraries(qjs_intl PUBLIC ${CMAKE_DL_LIBS})
  endif()
else()
  if(QJS_INTL STREQUAL "mini")
    set(locales "ar,bn,cs,de,el,en,es,fa,fr,he,hi,hu,id,it,ja,ko,nl,pl,pt,ro,ru,sv,th,tr,uk,ur,vi,zh")
    set(rich OFF)
  else()
    set(locales "")
    set(rich ON)
  endif()
  set(QJS_INTL_LOCALES "${locales}" CACHE STRING "The languages in the program, by their codes with commas between them; empty: all")
  set(QJS_INTL_DICTIONARIES ${rich} CACHE BOOL "Word lists for breaking Chinese, Japanese, Thai, Lao, Khmer and Burmese into words")
  set(QJS_INTL_ENCODINGS ${rich} CACHE BOOL "The old text encodings for TextDecoder")
  set(QJS_INTL_LEVEL 19 CACHE STRING "How hard the language data is compressed, 0 to 22")
  include("${root}/icu/icu.cmake")
  target_sources(qjs_intl PRIVATE "${root}/desktop/ICUBundled.cpp" "${root}/desktop/IntlPlatformICU.cpp")
  target_compile_definitions(qjs_intl PUBLIC QJS_INTL_DESKTOP_PLATFORM=1 QJS_INTL_BUNDLED=1)
  if(QJS_INTL_ENCODINGS)
    target_sources(qjs_intl PRIVATE "${root}/desktop/ICUTextDecoders.cpp")
    target_compile_definitions(qjs_intl PUBLIC QJS_INTL_TEXT_DECODERS=1)
  endif()
  target_link_libraries(qjs_intl PRIVATE qjs_icu)
endif()

# --- a small shell for benchmarks ------------------------------------------

option(QJS_INTL_BUILD_TOOLS "Build intl-cli and intl-bench" OFF)
if(QJS_INTL_BUILD_TOOLS)
  foreach(tool intl-cli intl-bench)
    add_executable(${tool} "${root}/tools/${tool}.c")
    target_link_libraries(${tool} PRIVATE qjs_intl)
  endforeach()
endif()
