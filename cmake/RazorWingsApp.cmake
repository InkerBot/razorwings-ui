# rw_add_app(<target> [TITLE <title>] [ID <reverse.domain.id>] SOURCES <file>...)
#
# Adds an application in the form each platform expects: an executable without console window on
# Windows, a bundle on macOS and iOS, a shared library plus AndroidManifest.xml on Android, and a
# plain executable elsewhere. The sources define the app with RW_MAIN (see app.h), or in C++ with
# RW_APP (see app.hpp). C++ sources are compiled as C++20 unless CMAKE_CXX_STANDARD says otherwise.

if(POLICY CMP0116)
  cmake_policy(SET CMP0116 NEW) # Ninja: paths in DEPFILE
endif()

# In the cache, because the functions are also called from projects around this one.
set(RW_TEMPLATE_DIR "${CMAKE_CURRENT_LIST_DIR}/templates" CACHE INTERNAL "")
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/rw_font.py") # installed
  set(RW_FONT_DIR "${CMAKE_CURRENT_LIST_DIR}")
else()
  get_filename_component(RW_FONT_DIR "${CMAKE_CURRENT_LIST_DIR}/../tools" ABSOLUTE)
endif()
set(RW_FONT_TOOL "${RW_FONT_DIR}/rw_font.py" CACHE INTERNAL "")
set(RW_UNIFONT "${RW_FONT_DIR}/fonts/unifont_all-18.0.02.hex.gz" CACHE INTERNAL "")

function(rw_add_app target)
  cmake_parse_arguments(APP "" "TITLE;ID" "SOURCES" ${ARGN})
  if(NOT APP_SOURCES)
    message(FATAL_ERROR "rw_add_app(${target}): SOURCES is required")
  endif()
  if(NOT APP_TITLE)
    set(APP_TITLE ${target})
  endif()
  if(NOT APP_ID)
    string(MAKE_C_IDENTIFIER ${target} APP_NAME)
    set(APP_ID "com.example.${APP_NAME}")
  endif()

  if(ANDROID)
    add_library(${target} SHARED ${APP_SOURCES})
    # The system looks this function up by name, nothing in the app refers to it.
    target_link_options(${target} PRIVATE "-Wl,-u,ANativeActivity_onCreate")
    configure_file("${RW_TEMPLATE_DIR}/AndroidManifest.xml.in"
                   "${CMAKE_CURRENT_BINARY_DIR}/${target}/AndroidManifest.xml" @ONLY)
  else()
    add_executable(${target} WIN32 MACOSX_BUNDLE ${APP_SOURCES})
    if(MSVC)
      target_link_options(${target} PRIVATE /ENTRY:mainCRTStartup) # main() instead of WinMain()
    endif()
    if(APPLE)
      set(plist Info-macOS.plist.in)
      if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
        set(plist Info-iOS.plist.in)
      endif()
      set_target_properties(${target} PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST "${RW_TEMPLATE_DIR}/${plist}"
        MACOSX_BUNDLE_BUNDLE_NAME "${APP_TITLE}"
        MACOSX_BUNDLE_GUI_IDENTIFIER "${APP_ID}"
        MACOSX_BUNDLE_BUNDLE_VERSION "1"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "1.0")
    endif()
  endif()
  if(APPLE)
    target_link_options(${target} PRIVATE -Wl,-dead_strip)
  elseif(NOT MSVC)
    target_link_options(${target} PRIVATE -Wl,--gc-sections)
  endif()
  if(NOT CMAKE_CXX_STANDARD)
    set_target_properties(${target} PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
  endif()
  target_link_libraries(${target} PRIVATE RazorWings::UI)
endfunction()

# rw_embed_font(<target> NAME <font> [FONT <file>...] [CHARSET <set>...]
#               [TEXT <file>...] [ALLOW_MISSING])
#
# Defines the C object `const rw_font_data <font>` for the target; declare it with
# RW_FONT(<font>, ""); and use it with .font = {.data = &<font>}. It has every character that appears
# in a string literal of the target's sources, or of a header they include with quotes.
#
#   FONT     earlier ones take precedence; default: the bundled GNU Unifont
#            Vector fonts: .ttf, .otf and .ttc, where "file.ttc#2" is the third font of a collection.
#            Bold and italic versions of the same family can follow the regular one.
#            Bitmap fonts: .hex and .bdf, optionally gzipped. They extend the built-in font.
#   CHARSET  additionally all of a character set, for text that users type or that is loaded:
#            latin1; gb2312-1 (the 3755 most common Chinese characters), gb2312 (6763) or gbk (20902,
#            also traditional ones); big5 (13061 traditional ones); or `all`, which means every
#            glyph of the fonts and is 4.7 MB with Unifont
#   TEXT     files whose whole content counts, such as translations
#
# A character that none of the fonts has is a build error, unless ALLOW_MISSING is given. Needs
# Python 3 at build time, and its package fonttools to leave out what is not needed of vector fonts;
# without it they are embedded as a whole. Call it after all sources have been added to the target.
function(rw_embed_font target)
  cmake_parse_arguments(F "ALLOW_MISSING" "NAME" "FONT;CHARSET;TEXT" ${ARGN})
  if(NOT F_NAME)
    message(FATAL_ERROR "rw_embed_font(${target}): NAME is required")
  endif()
  if(F_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "rw_embed_font(${target}): unknown arguments: ${F_UNPARSED_ARGUMENTS}")
  endif()
  if(NOT F_FONT)
    set(F_FONT "${RW_UNIFONT}")
  endif()
  find_package(Python3 REQUIRED COMPONENTS Interpreter)

  set(args --name ${F_NAME})
  set(inputs "${RW_FONT_TOOL}")
  foreach(file IN LISTS F_FONT)
    get_filename_component(file "${file}" ABSOLUTE)
    list(APPEND args --font "${file}")
    string(REGEX REPLACE "#[0-9]+$" "" file "${file}") # the number of a font in a collection
    list(APPEND inputs "${file}")
  endforeach()
  foreach(file IN LISTS F_TEXT)
    get_filename_component(file "${file}" ABSOLUTE)
    list(APPEND args --text "${file}")
    list(APPEND inputs "${file}")
  endforeach()
  foreach(name IN LISTS F_CHARSET)
    list(APPEND args --charset ${name})
  endforeach()
  if(F_ALLOW_MISSING)
    list(APPEND args --allow-missing)
  endif()

  get_target_property(sources ${target} SOURCES)
  get_target_property(source_dir ${target} SOURCE_DIR)
  set(files)
  foreach(file IN LISTS sources)
    if(NOT file MATCHES "\\$<")
      get_filename_component(file "${file}" ABSOLUTE BASE_DIR "${source_dir}")
      list(APPEND files "${file}")
    endif()
  endforeach()

  set(out "${CMAKE_CURRENT_BINARY_DIR}/${target}_${F_NAME}.c")
  set(depfile)
  if(CMAKE_GENERATOR MATCHES "Ninja" OR NOT CMAKE_VERSION VERSION_LESS 3.21)
    set(depfile DEPFILE "${out}.d") # rebuild when an included header changes
    list(APPEND args --depfile "${out}.d")
  endif()
  set(dirs "$<TARGET_PROPERTY:${target},INCLUDE_DIRECTORIES>")
  add_custom_command(
    OUTPUT "${out}"
    COMMAND Python3::Interpreter "${RW_FONT_TOOL}" ${args} --out "${out}"
            "$<$<BOOL:${dirs}>:--include-dir;$<JOIN:${dirs},;--include-dir;>>" ${files}
    DEPENDS ${inputs} ${files}
    ${depfile}
    COMMENT "Selecting glyphs for ${F_NAME}"
    COMMAND_EXPAND_LISTS
    VERBATIM)
  target_sources(${target} PRIVATE "${out}")
endfunction()
