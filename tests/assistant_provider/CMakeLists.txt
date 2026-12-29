# Assistant provider tests. They need neither libslic3r nor wxWidgets. The test program doubles as
# the fake claude.exe / codex.exe, so no account or network is involved.
get_filename_component(_TEST_NAME ${CMAKE_CURRENT_LIST_DIR} NAME)

add_executable(${_TEST_NAME}_tests ${_TEST_NAME}_tests.cpp)
target_include_directories(${_TEST_NAME}_tests PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(${_TEST_NAME}_tests Catch2::Catch2)
target_compile_definitions(${_TEST_NAME}_tests PRIVATE ASSISTANT_TEST_DATA="${CMAKE_CURRENT_LIST_DIR}")
set_property(TARGET ${_TEST_NAME}_tests PROPERTY FOLDER "tests")

add_test(${_TEST_NAME}_tests ${_TEST_NAME}_tests ${CATCH_EXTRA_ARGS})
