execute_process(COMMAND xcrun --sdk macosx --show-sdk-path
    OUTPUT_VARIABLE anyps5MacSdk OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE anyps5MacSdkResult)
execute_process(COMMAND xcrun --sdk iphoneos --show-sdk-path
    OUTPUT_VARIABLE anyps5IosSdk OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE anyps5IosSdkResult)
if(NOT anyps5MacSdkResult EQUAL 0 OR NOT IS_DIRECTORY "${anyps5MacSdk}/usr/include")
    message(FATAL_ERROR "The iOS build takes Darwin kernel headers that the iOS SDK leaves out from the macOS SDK, and xcrun found no macOS SDK")
endif()
if(NOT anyps5IosSdkResult EQUAL 0 OR NOT IS_DIRECTORY "${anyps5IosSdk}/usr/include")
    message(FATAL_ERROR "xcrun found no iOS SDK")
endif()

set(ANYPS5_IOS_DARWIN_INCLUDE "${CMAKE_BINARY_DIR}/ios-darwin-include")
file(REMOVE_RECURSE "${ANYPS5_IOS_DARWIN_INCLUDE}")

set(anyps5DarwinForced mach/mach_vm.h)
set(anyps5DarwinMissing
    libproc.h
    sys/proc_info.h
    sys/kern_control.h
    sys/random.h
    net/route.h
    net/if_media.h
    netinet/tcp_fsm.h)

set(anyps5DarwinCopied)
foreach(header IN LISTS anyps5DarwinForced anyps5DarwinMissing)
    list(FIND anyps5DarwinForced "${header}" forcedIndex)
    if(forcedIndex EQUAL -1 AND EXISTS "${anyps5IosSdk}/usr/include/${header}")
        continue()
    endif()
    if(NOT EXISTS "${anyps5MacSdk}/usr/include/${header}")
        message(FATAL_ERROR "${header} is in neither the iOS nor the macOS SDK")
    endif()
    configure_file("${anyps5MacSdk}/usr/include/${header}" "${ANYPS5_IOS_DARWIN_INCLUDE}/${header}" COPYONLY)
    list(APPEND anyps5DarwinCopied "${header}")
endforeach()
message(STATUS "Darwin headers taken from the macOS SDK: ${anyps5DarwinCopied}")
include_directories(BEFORE "${ANYPS5_IOS_DARWIN_INCLUDE}")
