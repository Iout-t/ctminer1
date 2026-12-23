cmake_minimum_required(VERSION 3.10)
project(ctminer1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Threads REQUIRED)

set(SOURCES src/main.cpp)

if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
    message(STATUS "Detected x86_64/AMD64 architecture: building ctminer (AVX-512)")
    list(APPEND SOURCES src/miner_x86.cpp)
    add_executable(ctminer1 ${SOURCES})
    target_compile_options(ctminer1 PRIVATE -O3 -march=native -pthread)
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64)$")
    message(STATUS "Detected ARM64 architecture: building core512 (ARMv8-A NEON crypto)")
    list(APPEND SOURCES src/miner_arm.cpp)
    add_executable(ctminer1 ${SOURCES})
    target_compile_options(ctminer1 PRIVATE -O3 -march=armv8-a+crypto -funroll-loops -flto -pthread)
    target_link_options(ctminer1 PRIVATE -flto -pthread)
else()
    message(FATAL_ERROR "Unsupported processor architecture: ${CMAKE_SYSTEM_PROCESSOR}")
endif()

target_include_directories(ctminer1 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(ctminer1 PRIVATE Threads::Threads pthread)
