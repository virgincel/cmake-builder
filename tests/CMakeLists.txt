add_executable(test_core test_core.cpp)
target_link_libraries(test_core PRIVATE cmb_core Qt6::Test)
add_test(NAME core COMMAND test_core)

add_executable(test_gui test_gui.cpp)
target_link_libraries(test_gui PRIVATE cmb_gui Qt6::Test)
add_test(NAME gui COMMAND test_gui)
set_tests_properties(gui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
