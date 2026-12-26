# Copyright (c) Ammar Ahmed.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.
#
# Node-API (N-API) over the engine: a C interface on a C interface, without JSI, React Native or libuv. The event loop, asynchronous work and
# thread-safe functions come from the host (qjs_napi_host in include/qjs_napi.h).
#
# Needs the engine's target: `qjs` of this repository, or `quickjs` of a project that builds the engine itself (or QJS_ENGINE_TARGET).

cmake_minimum_required(VERSION 3.10)
if(NOT QJS_ENGINE_TARGET)
  include("${CMAKE_CURRENT_LIST_DIR}/../engine-target.cmake")
endif()

add_library(qjs_napi STATIC "${CMAKE_CURRENT_LIST_DIR}/cpp/vendor/quickjs-api.c")
# the name the target had in react-native-quickjs
add_library(rnqjs_napi ALIAS qjs_napi)

# include/ has Node's own js_native_api.h, js_native_api_types.h, node_api.h and node_api_types.h, copied exactly: what is written for Node compiles
# unchanged. The other directories are the implementation's.
target_include_directories(qjs_napi
  PUBLIC  "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/include>"
          "$<INSTALL_INTERFACE:include>"
  PRIVATE "${CMAKE_CURRENT_LIST_DIR}/cpp/vendor"
          "${CMAKE_CURRENT_LIST_DIR}/cpp/compat"
          "${CMAKE_CURRENT_LIST_DIR}/cpp")
if(WIN32)
  target_include_directories(qjs_napi PRIVATE "${CMAKE_CURRENT_LIST_DIR}/cpp/compat/win32") # <sys/queue.h>
endif()

# NAPI_EXPERIMENTAL: the library has every function that an addon of any version may use; an addon sees those of its own NAPI_VERSION. With it alone
# node_api_basic_env is a pointer to a const env, which the implementation does not know: NODE_API_EXPERIMENTAL_NOGC_ENV_OPT_OUT is Node's own way
# to keep both the same. USE_HOST_OBJECT has napi_create_host_object and its relatives, also Node's.
target_compile_definitions(qjs_napi PRIVATE NAPI_EXPERIMENTAL NODE_API_EXPERIMENTAL_NOGC_ENV_OPT_OUT USE_HOST_OBJECT _GNU_SOURCE)

# qjs_napi.h comes first, for the visibility in its declarations has to precede the definitions. SHELL: keeps CMake from merging the two -include.
if(NOT MSVC)
  target_compile_options(qjs_napi PRIVATE
    "SHELL:-include \"${CMAKE_CURRENT_LIST_DIR}/cpp/compat/qjs_custom_compat.h\""
    "SHELL:-include \"${CMAKE_CURRENT_LIST_DIR}/include/qjs_napi.h\"")
endif()
target_link_libraries(qjs_napi PUBLIC ${QJS_ENGINE_TARGET})
set_target_properties(qjs_napi PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)

# An addon and a host that include only the public headers and link only this target.
if(NOT DEFINED QJS_NAPI_TEST)
  set(QJS_NAPI_TEST OFF)
endif()
if(QJS_NAPI_TEST AND NOT CMAKE_CROSSCOMPILING)
  add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/consumer-test" qjs_napi_consumer_test)
endif()
