find_package(Python3 REQUIRED COMPONENTS Interpreter)

function(add_route_tests project_dir)
    if(BUILD_TESTING)
        add_test(
            NAME route-itinerary
            COMMAND "${Python3_EXECUTABLE}" "${project_dir}/tests/test_routes.py"
        )
        set_tests_properties(route-itinerary PROPERTIES
            ENVIRONMENT "PYTHONPATH=${project_dir}/src"
        )
    endif()
endfunction()
