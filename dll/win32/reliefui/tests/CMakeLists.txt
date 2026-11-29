add_executable(reliefui_test EXCLUDE_FROM_ALL runtime.c demo.rc)
set_module_type(reliefui_test win32cui UNICODE)
add_importlibs(reliefui_test reliefui user32 gdi32 comctl32 msvcrt kernel32)

add_executable(reliefui_demo EXCLUDE_FROM_ALL demo.c demo.rc)
set_module_type(reliefui_demo win32gui UNICODE)
add_importlibs(reliefui_demo reliefui user32 gdi32 comctl32 msvcrt kernel32)

add_executable(reliefui_load_test EXCLUDE_FROM_ALL loading.c)
set_module_type(reliefui_load_test win32cui UNICODE)
add_importlibs(reliefui_load_test user32 msvcrt kernel32)

add_executable(reliefui_interaction_test EXCLUDE_FROM_ALL interactions.c demo.rc)
set_module_type(reliefui_interaction_test win32cui UNICODE)
add_importlibs(reliefui_interaction_test reliefui user32 gdi32 comctl32 msvcrt kernel32)
