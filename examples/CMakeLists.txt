rw_add_app(rw_hello TITLE "Hello" SOURCES hello.c)
rw_add_app(rw_gallery TITLE "RazorWings Gallery" SOURCES gallery.c)
rw_add_app(rw_inspector TITLE "Inspector" SOURCES inspector.c)
rw_add_app(rw_drawing TITLE "Drawing" SOURCES drawing.c)
rw_add_app(rw_embed TITLE "Embed" SOURCES embed.c)
rw_add_app(rw_board TITLE "Board" SOURCES board.c)
rw_add_app(rw_workbench TITLE "Workbench" SOURCES workbench.c)

# Chinese text. Users can type, so there is more than the characters that chinese.c contains.
rw_add_app(rw_chinese TITLE "Chinese" SOURCES chinese.c)
rw_embed_font(rw_chinese NAME ui_font CHARSET gb2312)

# The headers work from C++ as well.
include(CheckLanguage)
check_language(CXX)
if(CMAKE_CXX_COMPILER)
  enable_language(CXX)
  rw_add_app(rw_todo TITLE "To-do" SOURCES todo.cpp)
  rw_embed_font(rw_todo NAME ui_font CHARSET all)

  set_target_properties(rw_todo PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
endif()
