# TextEncoder and TextDecoder. They need the engine and nothing else.
cmake_minimum_required(VERSION 3.10)
if(NOT QJS_ENGINE_TARGET)
  include("${CMAKE_CURRENT_LIST_DIR}/../engine-target.cmake")
endif()

add_library(qjs_text_encoding STATIC "${CMAKE_CURRENT_LIST_DIR}/quickjs-text-encoding.cpp")
target_include_directories(qjs_text_encoding
  PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}>"
  PRIVATE "${CMAKE_CURRENT_LIST_DIR}/..")
target_link_libraries(qjs_text_encoding PUBLIC ${QJS_ENGINE_TARGET})
target_compile_features(qjs_text_encoding PUBLIC cxx_std_17)
set_target_properties(qjs_text_encoding PROPERTIES POSITION_INDEPENDENT_CODE ON)
