if(BUILD_TESTING)
    set_property(TEST agc_driver_table_index_validation APPEND PROPERTY ENVIRONMENT "APS5_TABLE_INDEX=1")
    add_test(NAME agc_driver_texture_replacement COMMAND agc_driver_table_index_validation_tests replace)
    set_tests_properties(agc_driver_texture_replacement PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77)
    if(WIN32)
        set_tests_properties(agc_driver_texture_replacement PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
