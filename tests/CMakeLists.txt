# Unit and interaction tests; no display needed.
add_library(rw_example_views STATIC ${PROJECT_SOURCE_DIR}/examples/board.c
                                    ${PROJECT_SOURCE_DIR}/examples/drawing.c
                                    ${PROJECT_SOURCE_DIR}/examples/embed.c
                                    ${PROJECT_SOURCE_DIR}/examples/gallery.c
                                    ${PROJECT_SOURCE_DIR}/examples/inspector.c
                                    ${PROJECT_SOURCE_DIR}/examples/workbench.c)
target_compile_definitions(rw_example_views PRIVATE RW_NO_MAIN)
target_link_libraries(rw_example_views PUBLIC RazorWings::UI)

add_executable(rw_tests test_main.c test_canvas.c test_display.c test_drag.c test_edit.c
                        test_effect.c test_fields.c test_font.c test_ime.c test_keyboard.c
                        test_layout.c test_motion.c test_paint.c test_path.c test_primitives.c
                        test_scroll.c test_shape.c test_surface.c test_text.c test_ui.c
                        test_widgets.c test_window.c)
target_include_directories(rw_tests PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(rw_tests PRIVATE rw_example_views)
rw_embed_font(rw_tests NAME unit_font)
foreach(suite canvas display drag edit effect effect_gpu fields font ime keyboard layout motion
              paint path primitives scroll shape surface surface_gl text ui widgets window
              gallery_0 gallery_1 gallery_2 gallery_3 inspector board_0 board_1 board_2 board_3
              board_4 board_5 drawing_0 drawing_1 drawing_2 drawing_3
              drawing_4 drawing_5 drawing_6 drawing_7 drawing_8 drawing_9 drawing_10 drawing_11
              drawing_12 drawing_13 drawing_14 drawing_15 workbench_0 workbench_1 workbench_2
              workbench_3)
  add_test(NAME rw_tests_${suite} COMMAND rw_tests ${suite})
endforeach()
set_tests_properties(rw_tests_effect_gpu PROPERTIES ENVIRONMENT "RW_UI_GPU=1"
                                                    SKIP_REGULAR_EXPRESSION "no GPU")
set_tests_properties(rw_tests_display PROPERTIES ENVIRONMENT "RW_UI_GPU=1"
                                                 SKIP_REGULAR_EXPRESSION "no OpenGL")
set_tests_properties(rw_tests_surface_gl PROPERTIES SKIP_REGULAR_EXPRESSION "no OpenGL")

# A character without a glyph has to stop the build.
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/missing.c "const char *s = \"\\U0010FFFF\";\n")
add_test(NAME rw_font_missing_glyph
         COMMAND Python3::Interpreter ${RW_FONT_TOOL} --font ${RW_UNIFONT}
                 --out ${CMAKE_CURRENT_BINARY_DIR}/missing_font.c
                 ${CMAKE_CURRENT_BINARY_DIR}/missing.c)
set_tests_properties(rw_font_missing_glyph PROPERTIES PASS_REGULAR_EXPRESSION "error: no glyph")

# CHARSET all takes every glyph of the font, whether it is used or not.
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/two.hex "4E2D:8000800080008000800080008000800080008000800080008000800080008000\n5B57:8000800080008000800080008000800080008000800080008000800080008000\n")
add_test(NAME rw_font_charset_all
         COMMAND Python3::Interpreter ${RW_FONT_TOOL} --font ${CMAKE_CURRENT_BINARY_DIR}/two.hex
                 --charset all --out ${CMAKE_CURRENT_BINARY_DIR}/two_font.c)
set_tests_properties(rw_font_charset_all PROPERTIES PASS_REGULAR_EXPRESSION ": 2 characters")

# Renders the examples to image files: rw_snapshot <directory>
add_executable(rw_snapshot snapshot.c)
target_link_libraries(rw_snapshot PRIVATE rw_example_views)
add_test(NAME rw_snapshot COMMAND rw_snapshot ${CMAKE_CURRENT_BINARY_DIR})

# Timings; not run by ctest.
add_executable(rw_bench bench.c)
target_link_libraries(rw_bench PRIVATE rw_example_views)

if(UNIX AND NOT APPLE AND NOT ANDROID)
  add_executable(rw_bench_gpu bench_gpu.c)
  target_link_libraries(rw_bench_gpu PRIVATE rw_example_views)
  target_include_directories(rw_bench_gpu PRIVATE ${PROJECT_SOURCE_DIR}/src)
  set_target_properties(rw_bench_gpu PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
endif()

set_target_properties(rw_example_views rw_tests rw_snapshot rw_bench PROPERTIES
  C_STANDARD 11 C_STANDARD_REQUIRED ON)

# The C++ interface.
if(RW_CXX)
  add_executable(rw_cpp_tests test_cpp.cpp)
  target_link_libraries(rw_cpp_tests PRIVATE RazorWings::UI)
  if(NOT MSVC)
    target_compile_options(rw_cpp_tests PRIVATE -Wall -Wextra -Wshadow -Wconversion)
  endif()
  foreach(part types widgets numbers input input_label containers form components loops sortable
               table drag windows files exceptions app)
    add_test(NAME rw_cpp_${part} COMMAND rw_cpp_tests ${part})
  endforeach()
endif()

# The Wayland shell, if the reference implementation of the protocol is there to test it with.
if(UNIX AND NOT APPLE)
  find_package(PkgConfig)
endif()
if(PKG_CONFIG_FOUND)
  pkg_check_modules(WAYLAND wayland-server wayland-protocols IMPORTED_TARGET)
  find_program(WAYLAND_SCANNER wayland-scanner)
  find_package(Threads)
endif()
if(WAYLAND_FOUND)
  pkg_get_variable(protocols wayland-protocols pkgdatadir)
endif()
# The icon is the newest one, since 1.37.
if(WAYLAND_FOUND AND WAYLAND_SCANNER AND Threads_FOUND AND
   EXISTS "${protocols}/staging/xdg-toplevel-icon/xdg-toplevel-icon-v1.xml")
  set(generated)
  foreach(xml stable/xdg-shell/xdg-shell stable/viewporter/viewporter
              unstable/linux-dmabuf/linux-dmabuf-unstable-v1
              staging/fractional-scale/fractional-scale-v1 staging/cursor-shape/cursor-shape-v1
              unstable/xdg-decoration/xdg-decoration-unstable-v1
              staging/xdg-toplevel-icon/xdg-toplevel-icon-v1
              unstable/text-input/text-input-unstable-v3 unstable/tablet/tablet-unstable-v2)
    if(NOT EXISTS "${protocols}/${xml}.xml") # tablet is stable since 1.35
      string(REPLACE "unstable/tablet/tablet-unstable-v2" "stable/tablet/tablet-v2" xml "${xml}")
    endif()
    get_filename_component(name ${xml} NAME)
    set(out "${CMAKE_CURRENT_BINARY_DIR}/${name}")
    add_custom_command(OUTPUT ${out}-server.h ${out}.c
      COMMAND ${WAYLAND_SCANNER} server-header "${protocols}/${xml}.xml" ${out}-server.h
      COMMAND ${WAYLAND_SCANNER} private-code "${protocols}/${xml}.xml" ${out}.c
      DEPENDS "${protocols}/${xml}.xml" VERBATIM)
    list(APPEND generated ${out}-server.h ${out}.c)
  endforeach()
  set(platform ${PROJECT_SOURCE_DIR}/src/platform)
  # With a clock of its own, hence not with the objects of the library.
  add_executable(rw_wayland_tests test_wayland.c ${generated} ${platform}/app_linux.c
                                  ${platform}/app_x11.c ${platform}/wayland/app.c
                                  ${platform}/wayland/buffer.c ${platform}/wayland/frame.c
                                  ${platform}/wayland/gpu.c ${platform}/wayland/input.c
                                  ${platform}/wayland/text.c ${platform}/wayland/wire.c)
  target_compile_definitions(rw_wayland_tests PRIVATE clock_gettime=test_clock_gettime)
  target_include_directories(rw_wayland_tests PRIVATE ${PROJECT_SOURCE_DIR}/src
                                                      ${CMAKE_CURRENT_BINARY_DIR})
  target_link_libraries(rw_wayland_tests PRIVATE rw_example_views PkgConfig::WAYLAND
                                                 Threads::Threads)
  set_target_properties(rw_wayland_tests PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
  foreach(part features gpu 0 1 2 3)
    add_test(NAME rw_wayland_${part} COMMAND rw_wayland_tests ${part} ${CMAKE_CURRENT_BINARY_DIR})
  endforeach()
  set_tests_properties(rw_wayland_gpu PROPERTIES SKIP_REGULAR_EXPRESSION "no GPU")
endif()

# File dialogs on Linux: with scripts in place of the programs, and with a portal on its own bus.
if(UNIX AND NOT APPLE AND NOT ANDROID)
  add_executable(rw_dialog_tests test_dialogs.c)
  target_include_directories(rw_dialog_tests PRIVATE ${PROJECT_SOURCE_DIR}/src)
  target_link_libraries(rw_dialog_tests PRIVATE RazorWings::UI)
  set_target_properties(rw_dialog_tests PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
  add_test(NAME rw_dialogs COMMAND rw_dialog_tests ${CMAKE_CURRENT_BINARY_DIR}/dialogs)
  set_tests_properties(rw_dialogs PROPERTIES TIMEOUT 30)
  if(PKG_CONFIG_FOUND)
    pkg_check_modules(DBUS dbus-1 IMPORTED_TARGET)
  endif()
  find_program(DBUS_RUN_SESSION dbus-run-session)
  if(DBUS_FOUND AND DBUS_RUN_SESSION)
    target_compile_definitions(rw_dialog_tests PRIVATE HAVE_DBUS)
    target_link_libraries(rw_dialog_tests PRIVATE PkgConfig::DBUS)
    add_test(NAME rw_dialogs_portal
             COMMAND ${DBUS_RUN_SESSION} --config-file=${CMAKE_CURRENT_SOURCE_DIR}/bus.conf --
                     sh -c "RW_TEST_BUS=$DBUS_SESSION_BUS_ADDRESS exec \"$0\" \"$1\""
                     $<TARGET_FILE:rw_dialog_tests> ${CMAKE_CURRENT_BINARY_DIR}/dialogs_portal)
    set_tests_properties(rw_dialogs_portal PROPERTIES TIMEOUT 30)
  endif()
endif()
