# Copyright (c) Ammar Ahmed.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.
#
# The Chrome DevTools Protocol. It needs the engine and nothing else, with the debugger interface compiled in.

cmake_minimum_required(VERSION 3.10)
if(NOT QJS_ENGINE_TARGET)
  include("${CMAKE_CURRENT_LIST_DIR}/../engine-target.cmake")
endif()

add_library(qjs_cdp STATIC "${CMAKE_CURRENT_LIST_DIR}/quickjs-cdp.c")
# the name the target had in react-native-quickjs
add_library(quickjs_cdp ALIAS qjs_cdp)
target_include_directories(qjs_cdp PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}>")
option(QJS_CDP_WASM_TEXT "DevTools can show WebAssembly modules as text (40 to 70 KB)" ON)
target_compile_definitions(qjs_cdp PRIVATE _GNU_SOURCE PUBLIC QJS_CDP_WASM_TEXT=$<BOOL:${QJS_CDP_WASM_TEXT}>)
target_link_libraries(qjs_cdp PUBLIC ${QJS_ENGINE_TARGET})
set_target_properties(qjs_cdp PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON POSITION_INDEPENDENT_CODE ON)
