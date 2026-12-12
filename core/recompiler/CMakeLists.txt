cmake_minimum_required(VERSION 3.20)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(RecompileX C CXX)
    set(rxRoot ${CMAKE_CURRENT_SOURCE_DIR}/../..)
    set(rxStandalone ON)
else()
    set(rxRoot ${CMAKE_SOURCE_DIR})
    set(rxStandalone OFF)
endif()

if(NOT TARGET Zydis)
    set(ZYDIS_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
    set(ZYDIS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(ZYDIS_BUILD_MAN OFF CACHE BOOL "" FORCE)
    set(ZYDIS_BUILD_DOXYGEN OFF CACHE BOOL "" FORCE)
    set(ZYDIS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(ZYDIS_BUILD_SHARED_LIB OFF CACHE BOOL "" FORCE)
    set(ZYDIS_FEATURE_ENCODER OFF CACHE BOOL "" FORCE)
    add_subdirectory(${rxRoot}/3rdparty/zydis ${CMAKE_BINARY_DIR}/3rdparty/zydis EXCLUDE_FROM_ALL)
endif()

add_library(rx_runtime STATIC src/RuntimeSupport.cpp)
target_include_directories(rx_runtime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(rx_runtime PUBLIC cxx_std_20)
set_target_properties(rx_runtime PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(NOT CMAKE_CROSSCOMPILING)
    add_executable(rx src/main.cpp src/ElfImage.cpp src/Translator.cpp)
    target_compile_features(rx PRIVATE cxx_std_20)
    target_link_libraries(rx PRIVATE Zydis)
endif()

if(rxStandalone)
    include(CTest)
endif()

if(BUILD_TESTING AND NOT CMAKE_CROSSCOMPILING AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$" AND UNIX AND NOT APPLE)
    add_library(rx_test_functions SHARED tests/Functions.c)
    target_compile_options(rx_test_functions PRIVATE -O2 -fno-inline -fno-semantic-interposition -fno-tree-vectorize -fno-tree-loop-distribute-patterns -fno-builtin -fno-stack-protector -fcf-protection=none -fno-omit-frame-pointer)

    set(rxGenerated ${CMAKE_CURRENT_BINARY_DIR}/RecompiledFunctions.cpp)
    add_custom_command(
        OUTPUT ${rxGenerated}
        COMMAND rx $<TARGET_FILE:rx_test_functions> -o ${rxGenerated} --report
        DEPENDS rx rx_test_functions
        COMMENT "Recompiling the x86-64 test functions"
        VERBATIM)

    add_executable(rx_differential tests/Differential.cpp ${rxGenerated})
    target_link_libraries(rx_differential PRIVATE rx_runtime ${CMAKE_DL_LIBS})
    set_source_files_properties(${rxGenerated} PROPERTIES COMPILE_OPTIONS "-O2;-w")
    add_dependencies(rx_differential rx_test_functions)
    add_test(NAME rx_differential COMMAND rx_differential $<TARGET_FILE:rx_test_functions>)
endif()
