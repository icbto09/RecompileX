cmake_minimum_required(VERSION 3.20)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(RecompileX C CXX)
    set(rxRoot ${CMAKE_CURRENT_SOURCE_DIR}/../..)
    set(rxStandalone ON)
else()
    set(rxRoot ${CMAKE_SOURCE_DIR})
    set(rxStandalone OFF)
endif()

if(NOT CMAKE_CROSSCOMPILING AND NOT TARGET Zydis)
    set(ZYDIS_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
    set(ZYDIS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(ZYDIS_BUILD_MAN OFF CACHE BOOL "" FORCE)
    set(ZYDIS_BUILD_DOXYGEN OFF CACHE BOOL "" FORCE)
    set(ZYDIS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(ZYDIS_BUILD_SHARED_LIB OFF CACHE BOOL "" FORCE)
    set(ZYDIS_FEATURE_ENCODER OFF CACHE BOOL "" FORCE)
    add_subdirectory(${rxRoot}/3rdparty/zydis ${CMAKE_BINARY_DIR}/3rdparty/zydis EXCLUDE_FROM_ALL)
endif()

option(RX_RUNTIME_SHARED "Build rx_runtime as a shared library, so every library registers its bridges in one table" OFF)
if(RX_RUNTIME_SHARED)
    add_library(rx_runtime SHARED src/RuntimeSupport.cpp src/Bridge.cpp src/Cpu.cpp)
else()
    add_library(rx_runtime STATIC src/RuntimeSupport.cpp src/Bridge.cpp src/Cpu.cpp)
endif()
target_include_directories(rx_runtime PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(rx_runtime PUBLIC cxx_std_20)
target_compile_options(rx_runtime INTERFACE $<$<COMPILE_LANGUAGE:CXX>:-ffp-contract=off>)
set_target_properties(rx_runtime PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(NOT CMAKE_CROSSCOMPILING)
    add_executable(rx src/main.cpp src/ElfImage.cpp src/Translator.cpp)
    target_compile_features(rx PRIVATE cxx_std_20)
    target_link_libraries(rx PRIVATE Zydis)
endif()

if(rxStandalone)
    include(CTest)
endif()

function(rx_differential_test name source)
    cmake_parse_arguments(PARSE_ARGV 2 test "" "HOST" "OPTIONS;CASES")
    add_library(rx_${name}_functions SHARED tests/${source})
    target_compile_options(rx_${name}_functions PRIVATE -fno-inline -fno-semantic-interposition -fno-tree-loop-distribute-patterns -fno-builtin
        -fno-stack-protector -fcf-protection=none -fno-omit-frame-pointer ${test_OPTIONS})
    set(generated ${CMAKE_CURRENT_BINARY_DIR}/Recompiled_${name}.cpp)
    add_custom_command(
        OUTPUT ${generated}
        COMMAND rx $<TARGET_FILE:rx_${name}_functions> -o ${generated} --report
        DEPENDS rx rx_${name}_functions
        COMMENT "Recompiling the x86-64 ${name} test functions"
        VERBATIM)
    add_executable(rx_${name}_differential tests/Differential.cpp ${generated})
    if(test_HOST)
        target_sources(rx_${name}_differential PRIVATE tests/${test_HOST})
        set_target_properties(rx_${name}_differential PROPERTIES ENABLE_EXPORTS ON)
    endif()
    target_link_libraries(rx_${name}_differential PRIVATE rx_runtime Threads::Threads ${CMAKE_DL_LIBS})
    set_source_files_properties(${generated} PROPERTIES COMPILE_OPTIONS "-O2;-w;-mcx16")
    add_dependencies(rx_${name}_differential rx_${name}_functions)
    add_test(NAME rx_${name} COMMAND rx_${name}_differential $<TARGET_FILE:rx_${name}_functions> ${test_CASES})
    set_tests_properties(rx_${name} PROPERTIES SKIP_RETURN_CODE 77)
endfunction()

if(BUILD_TESTING AND NOT CMAKE_CROSSCOMPILING AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$" AND UNIX AND NOT APPLE)
    find_package(Threads REQUIRED)
    rx_differential_test(integer Functions.c
        OPTIONS -O2 -fno-tree-vectorize
        CASES rx_arithmetic rx_mixed_widths rx_loop_sum rx_gcd rx_signed_division rx_wide_multiply rx_shifts rx_switch rx_fibonacci rx_calls
            rx_compare rx_bits rx_array_sum:bytes rx_records:bytes rx_string_length:bytes rx_linked_list:pointers rx_struct_copy:bytes rx_carry_chain rx_double_shift rx_strings:bytes rx_struct_copies:bytes rx_cpu_state)
    rx_differential_test(float Floats.c
        OPTIONS -O2 -fno-tree-vectorize -fno-math-errno -msse4.1
        CASES rx_f_arithmetic rx_f_compare rx_f_convert rx_f_min_max rx_f_sqrt_abs rx_f_polynomial rx_f_round rx_f_mixed)
    rx_differential_test(vector Vectors.c
        OPTIONS -O3 -ftree-vectorize -ffast-math -mno-recip -msse4.2
        CASES rx_v_saxpy:floats rx_v_int32:bytes rx_v_bytes:bytes rx_v_int16:bytes rx_v_float_math:floats rx_v_convert:bytes rx_v_widen:bytes
            rx_v_reverse:bytes rx_v_double:floats)
    rx_differential_test(avx Avx.c
        OPTIONS -O3 -ftree-vectorize -ffast-math -mno-recip -mavx2 -mfma -mf16c -mbmi -mbmi2 -mlzcnt
        CASES --require=avx2,fma,f16c,bmi2 rx_avx_saxpy:floats rx_avx_int:bytes rx_avx_bytes:bytes rx_avx_double:floats rx_avx_convert:bytes
            rx_avx_shuffles:bytes rx_avx_integer_ops:bytes rx_avx_float_ops:floats rx_avx_masked:bytes rx_avx_halves:floats rx_avx_bmi rx_avx_bmi_flags)
    rx_differential_test(atomic Atomics.c
        OPTIONS -O2 -mcx16 -msse2
        CASES rx_atomic_fetch:bytes rx_atomic_exchange:bytes rx_atomic_bits:bytes rx_atomic_asm:bytes rx_atomic_threads:threads)
    rx_differential_test(bridge Bridges.c
        HOST BridgeHost.cpp
        OPTIONS -O2
        CASES rx_bridge_integers rx_bridge_floats rx_bridge_structs rx_bridge_sort:bytes rx_bridge_callbacks rx_bridge_pointers rx_bridge_variadic rx_bridge_forward)
endif()
