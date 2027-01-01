if(BUILD_TESTING)
    agc_add_draw_pipeline_test(agc_driver_indirect_draw_pending_producer)
    add_test(NAME agc_driver_indirect_draw_pending_producer_gpu_indirect_disabled COMMAND agc_driver_indirect_draw_pending_producer_tests --gpu-indirect-disabled)
    set_tests_properties(agc_driver_indirect_draw_pending_producer_gpu_indirect_disabled PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_GPU_INDIRECT_DRAW=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_indirect_draw_left_to_gpu COMMAND agc_driver_indirect_draw_pending_producer_tests --left-to-gpu)
    set_tests_properties(agc_driver_indirect_draw_left_to_gpu PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_DRAW_PIPELINE=1;APS5_PIPELINED_DRAWS=32;APS5_PIPELINE_DISPATCH=1;APS5_PIPELINE_DISPATCH_MISSES=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_indirect_draw_raised_gpu_uses COMMAND agc_driver_indirect_draw_pending_producer_tests --left-to-gpu)
    set_tests_properties(agc_driver_indirect_draw_raised_gpu_uses PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_DRAW_PIPELINE=1;APS5_PIPELINED_DRAWS=32;APS5_PIPELINE_DISPATCH=1;APS5_PIPELINE_DISPATCH_MISSES=1;APS5_INDIRECT_GPU_USES=16" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_indirect_draw_raised_gpu_uses PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        set_tests_properties(agc_driver_indirect_draw_left_to_gpu PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        set_tests_properties(agc_driver_indirect_draw_pending_producer_gpu_indirect_disabled PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
