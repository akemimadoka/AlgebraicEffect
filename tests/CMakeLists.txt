file(GLOB TESTS "*.cpp")

foreach(TEST ${TESTS})
    get_filename_component(TEST_NAME ${TEST} NAME_WE)
    add_executable(${TEST_NAME} ${TEST})
    target_link_libraries(${TEST_NAME} PRIVATE AlgebraicEffect)
    target_compile_features(${TEST_NAME} PRIVATE cxx_std_23)
    add_test(NAME ${TEST_NAME} COMMAND ${TEST_NAME} WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR}/..)
endforeach()
