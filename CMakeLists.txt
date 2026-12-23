cmake_minimum_required(VERSION 3.16)
project(RazorWings-UI VERSION 0.1.0 LANGUAGES C
        DESCRIPTION "Lightweight pixel-style UI framework without dependencies")

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
  set(RW_TOP_LEVEL ON)
  if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
  endif()
else()
  set(RW_TOP_LEVEL OFF)
endif()

option(RW_BUILD_EXAMPLES "Build the example applications" ${RW_TOP_LEVEL})
option(RW_BUILD_TESTS "Build the tests" ${RW_TOP_LEVEL})

# ---- Library ----

add_library(razorwings_ui STATIC
  src/core/canvas.c
  src/core/context.c
  src/core/drag.c
  src/core/draw.c
  src/core/effect.c
  src/core/fill.c
  src/core/font.c
  src/core/font_block.c
  src/core/ime.c
  src/core/input.c
  src/core/interact.c
  src/core/layout.c
  src/core/motion.c
  src/core/overlay.c
  src/core/paint.c
  src/core/path.c
  src/core/scroll.c
  src/core/state.c
  src/core/surface.c
  src/core/text.c
  src/core/text_layout.c
  src/core/theme.c
  src/gpu/display.c
  src/gpu/gl.c
  src/gpu/scene.c
  src/widgets/button.c
  src/widgets/card.c
  src/widgets/edit.c
  src/widgets/icons.c
  src/widgets/input.c
  src/widgets/select.c
  src/widgets/sort.c
  src/widgets/text.c
  src/widgets/value.c
  src/platform/shell.c)
add_library(RazorWings::UI ALIAS razorwings_ui)

target_include_directories(razorwings_ui PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
set_target_properties(razorwings_ui PROPERTIES
  C_STANDARD 11
  C_STANDARD_REQUIRED ON
  POSITION_INDEPENDENT_CODE ON
  EXPORT_NAME UI)
if(MSVC)
  target_compile_options(razorwings_ui PRIVATE /W4)
  target_compile_definitions(razorwings_ui PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
  # Speed matters where pixels are touched, size everywhere else. Functions an app does not use are
  # left out by the linker, see rw_add_app.
  target_compile_options(razorwings_ui PRIVATE -Wall -Wextra -Wshadow -ffunction-sections
                                               -fdata-sections $<$<CONFIG:Release>:-O2>)
  set_source_files_properties(src/core/canvas.c src/core/fill.c src/core/paint.c PROPERTIES
                              COMPILE_OPTIONS $<$<CONFIG:Release>:-O3>)
endif()

if(WIN32)
  target_sources(razorwings_ui PRIVATE src/platform/app_win32.c src/gpu/none.c)
  target_link_libraries(razorwings_ui PUBLIC user32 gdi32 imm32 ole32 shell32 uuid)
elseif(ANDROID)
  target_sources(razorwings_ui PRIVATE src/platform/android/app.c src/platform/android/java.c
                                       src/platform/android/text.c src/gpu/egl.c)
  target_link_libraries(razorwings_ui PUBLIC android ${CMAKE_DL_LIBS})
elseif(APPLE)
  enable_language(OBJC)
  if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(RW_APPLE_SHELL src/platform/app_ios.m)
    target_link_libraries(razorwings_ui PUBLIC "-framework UIKit" "-framework OpenGLES")
  else()
    set(RW_APPLE_SHELL src/platform/app_macos.m)
    target_link_libraries(razorwings_ui PUBLIC "-framework Cocoa" "-framework OpenGL")
  endif()
  target_sources(razorwings_ui PRIVATE ${RW_APPLE_SHELL} src/gpu/apple.m)
  set_source_files_properties(${RW_APPLE_SHELL} src/gpu/apple.m PROPERTIES
                              COMPILE_OPTIONS "-fobjc-arc")
  target_link_libraries(razorwings_ui PUBLIC "-framework Foundation" "-framework CoreGraphics"
                                             "-framework QuartzCore" "-framework IOSurface")
else()
  target_sources(razorwings_ui PRIVATE
    src/platform/app_linux.c
    src/platform/app_x11.c
    src/platform/wayland/app.c
    src/platform/wayland/buffer.c
    src/platform/wayland/frame.c
    src/platform/wayland/gpu.c
    src/platform/wayland/input.c
    src/platform/wayland/text.c
    src/platform/wayland/wire.c
    src/gpu/egl.c)
  target_link_libraries(razorwings_ui PUBLIC ${CMAKE_DL_LIBS})
endif()

include(cmake/RazorWingsApp.cmake)

# ---- Examples and tests ----

if(RW_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()
if(RW_BUILD_TESTS AND NOT ANDROID AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
  enable_testing()
  add_subdirectory(tests)
endif()

# ---- Installation: find_package(RazorWings-UI) ----

include(GNUInstallDirs)
set(RW_CMAKE_DIR ${CMAKE_INSTALL_LIBDIR}/cmake/RazorWings-UI)
install(TARGETS razorwings_ui EXPORT razorwings_ui ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY include/razorwings DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT razorwings_ui NAMESPACE RazorWings:: FILE RazorWings-UITargets.cmake
        DESTINATION ${RW_CMAKE_DIR})
install(FILES cmake/RazorWings-UIConfig.cmake cmake/RazorWingsApp.cmake
        DESTINATION ${RW_CMAKE_DIR})
install(DIRECTORY cmake/templates tools/fonts
        DESTINATION ${RW_CMAKE_DIR})
install(PROGRAMS tools/rw_font.py DESTINATION ${RW_CMAKE_DIR})
