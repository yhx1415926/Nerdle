cmake_minimum_required(VERSION 3.10)
project(nerdle C)

# Nerdle 终端版：任意平台（含 Windows 的 Visual Studio / MSVC、MinGW、Clang）
#   cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
#   cmake --build build --config Release

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

file(GLOB CORE_SRC ${CMAKE_CURRENT_SOURCE_DIR}/../core/src/*.c)
add_executable(nerdle main.c app.c batch.c common.c term.c ${CORE_SRC})
target_include_directories(nerdle PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../core/include)

if(MSVC)
  target_compile_options(nerdle PRIVATE /utf-8 /W3)
  target_compile_definitions(nerdle PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
  target_compile_definitions(nerdle PRIVATE _GNU_SOURCE)
  # 不融合乘加：保证各平台的浮点结果一致（全量开局库逐字节可复现）
  target_compile_options(nerdle PRIVATE -Wall -Wextra -ffp-contract=off)
  target_link_libraries(nerdle PRIVATE m)
  if(NOT WIN32)
    find_package(Threads REQUIRED)
    target_link_libraries(nerdle PRIVATE Threads::Threads)
  endif()
endif()
