add_executable(devicecenter main.cpp backend.cpp devicecenter.rc)
set_property(TARGET devicecenter PROPERTY CXX_STANDARD 17)
set_module_type(devicecenter win32gui UNICODE)
target_link_libraries(devicecenter cppstl cpprt uuid)
add_importlibs(devicecenter setupapi cfgmgr32 newdev advapi32 comctl32 comdlg32 shell32 shlwapi
               uxtheme ole32 user32 gdi32 msvcrt kernel32)
file(GLOB devicecenter_languages lang/*.rc)
add_rc_deps(devicecenter.rc ${devicecenter_languages}
    ${CMAKE_CURRENT_SOURCE_DIR}/devicecenter.manifest ${CMAKE_CURRENT_SOURCE_DIR}/resource.h)
add_cd_file(TARGET devicecenter DESTINATION reactos/system32 FOR all)

add_executable(devicecenter_test tests.cpp backend.cpp)
set_property(TARGET devicecenter_test PROPERTY CXX_STANDARD 17)
set_module_type(devicecenter_test win32cui UNICODE)
target_link_libraries(devicecenter_test cppstl cpprt uuid)
add_importlibs(devicecenter_test setupapi cfgmgr32 newdev advapi32 shell32 ole32 wintrust msvcrt kernel32)
