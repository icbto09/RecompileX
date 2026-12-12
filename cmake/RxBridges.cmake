option(ANYPS5_RX_BRIDGES "Generate rx bridges in every library so recompiled games can call them" ${ANYPS5_IOS})

if(NOT ANYPS5_RX_BRIDGES)
    function(anyps5_rx_bridges target libraryDir)
    endfunction()
    return()
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)

if(NOT TARGET rx_runtime)
    set(RX_RUNTIME_SHARED ON CACHE BOOL "" FORCE)
    add_subdirectory(${CMAKE_SOURCE_DIR}/core/recompiler ${CMAKE_BINARY_DIR}/core/recompiler)
endif()

if(APPLE)
    execute_process(COMMAND xcrun --sdk macosx --show-sdk-path OUTPUT_VARIABLE rxProbeSdk OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE rxProbeSdkResult)
    if(NOT rxProbeSdkResult EQUAL 0 OR rxProbeSdk STREQUAL "")
        message(FATAL_ERROR "The rx bridge probe needs the macOS SDK (xcrun --sdk macosx --show-sdk-path)")
    endif()
    set(RX_PROBE_FLAGS "-target\nx86_64-apple-macos13.0\n-isysroot\n\"${rxProbeSdk}\"")
else()
    set(RX_PROBE_FLAGS "--target=x86_64-unknown-linux-gnu")
endif()

function(anyps5_rx_bridges target libraryDir)
    set(output ${CMAKE_BINARY_DIR}/rx_bridges/${target})
    file(GLOB_RECURSE inputs CONFIGURE_DEPENDS ${libraryDir}/*.hpp ${libraryDir}/*.h ${libraryDir}/*.cpp)
    set(includes "$<TARGET_PROPERTY:${target},INCLUDE_DIRECTORIES>")
    set(definitions "$<TARGET_PROPERTY:${target},COMPILE_DEFINITIONS>")
    file(GENERATE OUTPUT ${output}/probe.rsp CONTENT
        "-std=c++20\n${RX_PROBE_FLAGS}\n$<$<BOOL:${includes}>:\"-I$<JOIN:${includes},\"\n\"-I>\"\n>$<$<BOOL:${definitions}>:\"-D$<JOIN:${definitions},\"\n\"-D>\"\n>\"-I${CMAKE_SOURCE_DIR}/core/recompiler/include\"\n")
    file(GENERATE OUTPUT ${output}/sources.txt CONTENT
        "$<TARGET_PROPERTY:${target},SOURCE_DIR>\n$<JOIN:$<TARGET_PROPERTY:${target},SOURCES>,\n>\n")
    add_custom_command(
        OUTPUT ${output}/Bridges.cpp ${output}/report.json
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/rx_bridges.py
            --library ${libraryDir}
            --include-root ${CMAKE_SOURCE_DIR}/core/libs
            --probe-command "\"${CMAKE_CXX_COMPILER}\" @${output}/probe.rsp"
            --work ${output}
            --sources ${output}/sources.txt
            --output ${output}/Bridges.cpp
            --report ${output}/report.json
        DEPENDS ${CMAKE_SOURCE_DIR}/tools/rx_bridges.py ${inputs} ${output}/probe.rsp ${output}/sources.txt
        COMMENT "Generating rx bridges for ${target}"
        VERBATIM)
    add_custom_target(${target}_rx_bridges DEPENDS ${output}/Bridges.cpp ${output}/report.json)
    add_dependencies(${target} ${target}_rx_bridges)
    target_sources(${target} PRIVATE ${output}/Bridges.cpp)
    target_link_libraries(${target} PRIVATE rx_runtime)
endfunction()
