cmake_minimum_required(VERSION 3.21)
project(UndercoverHangout CXX)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "ViceHook plugins are x64 only")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(VICEHOOK_INC "E:/Загрузки торрент/ViceHook-0.31.0-windows-x64/SDK/inc" CACHE PATH "ViceHook SDK include folder")
set(VICEHOOK_LIB "E:/Загрузки торрент/ViceHook-0.31.0-windows-x64/SDK/lib/ViceHook.lib" CACHE FILEPATH "ViceHook.lib import library")

add_library(UndercoverHangout SHARED
  src/undercover_hangout.cpp
  src/main.cpp
)
set_target_properties(UndercoverHangout PROPERTIES SUFFIX ".asi")
target_include_directories(UndercoverHangout PRIVATE "${VICEHOOK_INC}" "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(UndercoverHangout PRIVATE "${VICEHOOK_LIB}")
target_compile_definitions(UndercoverHangout PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(UndercoverHangout PRIVATE /W4 /WX /utf-8)
