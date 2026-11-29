
file(GLOB reliefui_icons ${CMAKE_CURRENT_SOURCE_DIR}/res/icons/*.svg)
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/reliefui_icons.cpp
    COMMAND ${CMAKE_COMMAND} -DICON_DIR=${CMAKE_CURRENT_SOURCE_DIR}/res/icons
            -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/reliefui_icons.cpp
            -P ${CMAKE_CURRENT_SOURCE_DIR}/embed_icons.cmake
    DEPENDS ${reliefui_icons} ${CMAKE_CURRENT_SOURCE_DIR}/embed_icons.cmake)

spec2def(reliefui.dll reliefui.spec ADD_IMPORTLIB)

list(APPEND SOURCE
    api.cpp
    controls.cpp
    dialog.cpp
    interactions.cpp
    notification.cpp
    canvas.cpp
    icons.cpp
    navigation.cpp
    tabband.cpp
    theme.cpp
    window.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/reliefui_icons.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/reliefui.def)

add_library(reliefui MODULE ${SOURCE} reliefui.rc)
set_property(TARGET reliefui PROPERTY CXX_STANDARD 17)
target_compile_definitions(reliefui PRIVATE RELIEFUI_BUILD)
set_module_type(reliefui win32dll UNICODE)
target_link_libraries(reliefui cppstl cpprt uuid)
add_importlibs(reliefui user32 gdi32 gdiplus advapi32 comctl32 shell32 shlwapi uxtheme dwmapi msvcrt kernel32 ntdll)
add_cd_file(TARGET reliefui DESTINATION reactos/system32 FOR all)
add_subdirectory(tests)

set(reliefui_sdk_dir "${CMAKE_CURRENT_BINARY_DIR}/sdk/ReliefUI")
add_custom_target(reliefui_sdk
    COMMAND ${CMAKE_COMMAND} -E make_directory "${reliefui_sdk_dir}/include" "${reliefui_sdk_dir}/lib"
        "${reliefui_sdk_dir}/bin" "${reliefui_sdk_dir}/examples"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${REACTOS_SOURCE_DIR}/sdk/include/reliefwin/reliefui.h"
        "${REACTOS_SOURCE_DIR}/sdk/include/reliefwin/reliefui.hpp" "${reliefui_sdk_dir}/include"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:libreliefui>" "${reliefui_sdk_dir}/lib/libreliefui.a"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:libreliefui>" "${reliefui_sdk_dir}/lib/reliefui.lib"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:reliefui>" "$<TARGET_FILE:reliefui_demo>" "${reliefui_sdk_dir}/bin"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/tests/demo.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/demo.rc" "${CMAKE_CURRENT_SOURCE_DIR}/tests/demo.manifest" "${reliefui_sdk_dir}/examples"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/README.md" "${reliefui_sdk_dir}/README.md"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${REACTOS_SOURCE_DIR}/COPYING.LIB" "${reliefui_sdk_dir}/LICENSE.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/res/icons/LICENSE" "${reliefui_sdk_dir}/ICONS-LICENSE.txt"
    COMMAND ${CMAKE_COMMAND} -E tar cf "${CMAKE_CURRENT_BINARY_DIR}/ReliefUI-SDK-${ARCH}.zip" --format=zip -- ReliefUI
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/sdk"
    DEPENDS reliefui reliefui_demo libreliefui
    VERBATIM)
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/sdk")
