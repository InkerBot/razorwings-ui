# RazorWings-UI

轻量的像素风 UI 框架。C11 编写，另有一套 [C++20 接口](#c20-接口)，没有第三方依赖。有 GPU 时整个界面由 GPU 绘制，没有时由自带的软件光栅器绘制，两者画面相同，在 Windows、Linux（原生 Wayland 与 X11）、macOS、iOS、Android 上外观一致。

- **小**：去符号后的 hello 程序约 410 KB（Linux x86-64，含 Wayland 和 X11 两套窗口代码、GPU 和软件两套绘制），其中约 150 KB 是文字引擎
- **快**：只重画变化的区域；用 CPU 时，悬停一个按钮从运行界面函数到画完约 10～20 微秒，见[性能](#性能)
- **省电**：没有事件时不运行、不重绘
- **易用**：界面就是一个普通函数，没有控件对象，也没有回调注册
- **中文**：输入法在输入框内显示拼写过程，候选窗跟着光标；字形按需嵌入
- **各种文字**：点阵字体和矢量字体都行，连写、组合字符、从右到左的文字都能正确排版，不依赖 FreeType 或 HarfBuzz
- **键盘可用**：每个内置组件都能只用键盘操作
- **组件化**：内置组件和你自己写的组件用同一套公开接口
- **动画和拖放**：不需要创建动画对象；控件、列表、其他程序的文件都能拖
- **可以画任何东西**：路径、渐变、精灵图，直到逐个像素，都参与局部重画

![](docs/gallery.png)

## 快速开始

```c
#include <razorwings/razorwings.h>

static int clicks;

static void view(rw_ui *ui, void *user) {
  (void)user;
  rw_textf(ui, "Clicked %d times", clicks);
  if (rw_button(ui, "Click me"))
    ++clicks;
}

static const rw_app app = {.title = "Hello", .width = 360, .height = 160, .view = view};
RW_MAIN(app)
```

```cmake
add_subdirectory(rw-ui)            # 或安装后 find_package(RazorWings-UI)
rw_add_app(hello TITLE "Hello" SOURCES hello.c)
```

构建并运行示例：

```sh
cmake -B build && cmake --build build
./build/examples/rw_gallery        # 基本组件
./build/examples/rw_workbench      # 复杂布局：可拖动的窗格、树、表单、大表格、日志
./build/examples/rw_board          # 动画、拖放、列表排序
./build/examples/rw_notes          # 记事本：文件对话框、第二个窗口、关闭前询问、全屏
./build/examples/rw_windows        # 多窗口：数量不定的便签、窗口里再开窗口、模态窗口
./build/examples/rw_chinese        # 中文显示与输入
./build/examples/rw_drawing        # 自己绘制：图表、曲线、饼图、逐像素
./build/examples/rw_shelf          # C++：结构体表格、编辑对话框、排序列表、自己的组件
ctest --test-dir build             # 测试，不需要显示器
```

一条规则要记住：`view` 每次事件都会运行，而且布局稳定之前可能连续运行几遍，所以只在控件返回 `true` 时修改状态，不要在函数体里无条件修改。

## 组件

| 类别 | 函数 |
|---|---|
| 文字 | `rw_title` `rw_text` `rw_textf` `rw_text_muted` `rw_text_tone` `rw_text_line` `rw_rich_text`（颜色、粗体、链接，见[文字排版](#文字排版)） `rw_section` `rw_badge` `rw_dot` |
| 按钮与选择 | `rw_button` `rw_button_tone` `rw_icon_button` `rw_checkbox` `rw_switch` `rw_radio` `rw_tabs` `rw_select` `rw_combo`（可搜索） |
| 数值 | `rw_slider` `rw_slider_int` `rw_stepper` `rw_number` `rw_number_int`（直接输入，有上下限、小数位和单位） |
| 输入 | `rw_input` `rw_input_ex`（多行、密码、只读、占位文字） `rw_input_suggest`（边输入边提示） |
| 日期与颜色 | `rw_date_input` `rw_calendar` `rw_color_input` `rw_color_picker` |
| 表单 | `RW_FORM` `rw_check` `rw_form_valid`，见[表单](#表单) |
| 数据 | `rw_card_begin` `rw_item` `rw_collapsible` `rw_tree_begin` `rw_table_begin` `rw_table_open`（排序、列宽、多选，见[表格](#表格)） `rw_pagination` |
| 长内容 | `rw_list_begin`（等高的行，数量不限） `rw_lazy_begin`（高度不等的内容，只构建看得见的） |
| 拖放与排序 | `rw_drag_source` `rw_drop_target` `rw_sort_begin`，见[拖放](#拖放) |
| 窗格 | `rw_splitter`（可拖动，也可用方向键调整） |
| 浮层 | `rw_modal_begin` `rw_menu_bar_begin`（菜单栏） `rw_menu_begin` `rw_submenu_begin`（多级菜单） `rw_context_menu_begin`（右键或长按） `rw_tooltip` `rw_toast` |
| 其他 | `rw_progress` `rw_spinner` `rw_separator` `rw_icon_view` `rw_image_view` |

控件以标签作为身份。`"Save##2"` 只显示 `Save`；列表项可能增删或重排时，用 `rw_push_id_int` 包起来。`"3 files###count"` 只以 `###` 及其后的部分作为身份，前面的文字可以随时改变。

### 键盘

| 组件 | 按键 |
|---|---|
| 所有 | Tab、Shift+Tab 移动焦点；空格或 Enter 点击；Esc 关闭浮层 |
| 菜单 | 上下选择，左右切换菜单或进出子菜单，Home、End；F10 打开菜单栏 |
| 下拉框 | 上下、Home、End、输入文字跳转；`rw_combo` 输入文字筛选 |
| 标签页 | 左右、Home、End |
| 滑块 | 左右一步，Page Up 和 Page Down 十分之一，Home、End |
| 数字 | 上下一步，Page Up 和 Page Down 十步 |
| 表格 | 上下、Page Up、Page Down、Home、End；多选用 Shift、Ctrl 和 Ctrl+A；Enter 打开 |
| 日历 | 方向键按天和周，Page Up 和 Page Down 按月 |
| 输入框 | Ctrl+Z 撤销，Ctrl+Shift+Z 或 Ctrl+Y 重做；Ctrl+左右按词移动 |

macOS 上 Ctrl 换成 Command。

### 表格

`rw_table_begin` 是最简单的表格，每行自己写。`rw_table_open` 自带滚动，行数不限，还能排序、拖动列宽和选择：

```c
static rw_table_sort by = {.column = -1};       // 一开始不排序
static int order[COUNT], widths[3];              // order：每一行显示第几项，由你初始化和排序
static bool selected[COUNT];

rw_table t = rw_table_open(ui, "files", columns, 3,
                           &(rw_table_opts){.rows = COUNT, .order = order, .sort = &by,
                                            .widths = widths, .selected = selected});
if (t.sorted)
  sort_files(order, by);                         // 用户点了表头，在画第一行之前排好
while (rw_table_next(ui, &t)) {
  rw_table_cell(ui, &t, files[t.index].name);
  rw_table_cellf(ui, &t, "%d KB", files[t.index].size);
  rw_table_cell(ui, &t, files[t.index].kind);
}
if (t.opened >= 0)                               // 双击或 Enter
  open_file(t.opened);
```

不需要的功能不填对应的字段。只能选一行时用 `.current` 代替 `.selected`。

### 表单

在输入框前面说出它要满足的条件。用户离开这个输入框后才显示红框和原因，不会一打开就满屏错误：

```c
RW_FORM(ui, "account") {
  rw_check(ui, name[0] != '\0', "请填写名字");
  rw_input(ui, "名字", name, sizeof(name));
  rw_check(ui, strchr(mail, '@') != NULL, "这不是邮箱地址");
  rw_input(ui, "邮箱", mail, sizeof(mail));
  if (rw_button_tone(ui, RW_TONE_ACCENT, "创建") && rw_form_valid(ui))
    create();                                    // 有错时 rw_form_valid 显示全部原因，并跳到第一处
}
```

`rw_check` 对输入框、下拉框、数字、日期等都有效。

## 布局

| 容器 | 用途 |
|---|---|
| `RW_ROW` `RW_COL` | 横排、竖排 |
| `RW_WRAP` | 横排，放不下就换行：工具栏、标签 |
| `RW_GRID(ui, 最小宽度)` | 等宽的列，列数随宽度变化 |
| `RW_COLUMNS(ui, 列宽数组)` | 各行对齐的列：表单、属性面板 |
| `RW_SCROLL` `rw_scroll_begin_ex` | 滚动区；后者可以横向滚动，或停在末尾跟随新内容 |

另有 `RW_CARD`、`RW_TREE`、`RW_LAZY`、`RW_MODAL`、`RW_MENU`、`RW_CONTEXT_MENU`、`RW_DISABLED`。这些宏包住一个代码块，块内不要用 `return`、`break` 或 `goto` 跳出。

下面的函数只影响紧接着的一个元素或容器：

| 函数 | 作用 |
|---|---|
| `rw_width` `rw_height` | 固定大小；`rw_width(ui, RW_FIT)` 让容器和内容一样宽 |
| `rw_flex(ui, 份数)` | 按份数分剩余空间 |
| `rw_min_width` `rw_max_width` `rw_min_height` `rw_max_height` | 上下限；一个元素用不完或不够的空间由其他元素分担 |
| `rw_align_self` | 横排里的上下位置，竖排里的左右位置，或拉伸 |
| `rw_span(ui, 列数)` | 在网格里跨列 |
| `rw_anchor` | 叠放在容器的角、边或中央，不占位置：角标、悬浮按钮 |

`rw_set_gap` 和 `rw_set_align` 设置当前容器的间距和默认对齐。

```c
static const int form[] = {RW_FIT, RW_FILL};   // 第一列和最宽的标签一样宽，第二列占满

RW_ROW(ui) {
  rw_width(ui, side);
  RW_COL(ui) { /* 左窗格 */ }
  rw_splitter(ui, "side", &side, 120, 400);
  rw_flex(ui, 1);
  RW_COL(ui) {
    RW_COLUMNS(ui, form) {
      rw_text(ui, "Name");
      rw_input(ui, "##name", name, sizeof(name));
      rw_text(ui, "Volume");
      rw_slider(ui, "##volume", &volume, 0.0f, 1.0f);
    }
  }
}
if (rw_avail_width(ui) >= 760) { /* 宽窗口用双栏 */ }
```

![](docs/workbench.png)

## 动画

不用启动，也不用停止。每次运行界面函数时说出目标值，库返回当前值；目标变了就逐步过去，到达之后不再运行。

```c
float x = rw_animate(ui, rw_make_id(ui, "panel"), open ? 0 : -200, 200);  // 200 毫秒
rw_offset(ui, (int)x, 0);                                                 // 移动下一个控件或容器
RW_CARD(ui) { /* ... */ }
```

| 函数 | 作用 |
|---|---|
| `rw_animate` `rw_animate_color` | 跟随目标值、目标颜色；第一次使用时直接是目标值 |
| `rw_animate_ex` | 指定起始值、延迟和曲线：出现、消失、依次入场 |
| `rw_spring` | 弹簧：目标中途改变时保持速度，适合跟随指针的东西 |
| `rw_hover_fade` | 上一个控件悬停时从 0 到 1 |
| `rw_next_frame` `rw_ease` `rw_mix` | 自己按 `rw_time_ms` 计算动画 |
| `rw_frame_ms` | 距离上一帧的毫秒数，直接累加即可，用于持续移动 |
| `rw_offset` | 移动下一个控件或容器，周围不受影响 |
| `RW_OPACITY` | 块内的内容半透明 |
| `RW_FOLD` | 展开和收起，下面的内容跟着移动 |

内置组件的悬停、开关、折叠、弹出层和提示都有过渡。Windows、macOS、iOS 上，用户在系统里关闭了动态效果时会自动停用；其他情况用 `rw_set_motion(ui, false)`，所有值立即到位。

## 拖放

在控件或容器后面说明它能被拖走，或者能接收什么：

```c
rw_item(ui, files[i].name, NULL, 0, false);
rw_drag_source(ui, "file", &i, sizeof(i));     // 类型名自定，数据会被复制

RW_CARD(ui) {
  rw_drop drop = rw_drop_target(ui, "file");
  rw_text(ui, drop.over ? "Let go!" : "Trash");
  if (drop.dropped)
    delete_file(*(const int *)drop.data);
}
```

鼠标移动几个像素就开始拖；手指要先按住片刻，否则是滚动。Esc 取消。靠近滚动区边缘时自动滚动。跟着指针的画面用 `rw_dragged_begin` 自己画，不写就显示一个框。

让用户给列表排序：

```c
rw_sort sort = rw_sort_begin(ui, "tasks", count);
while (rw_sort_next(ui, &sort))
  rw_item(ui, tasks[sort.index].name, NULL, 0, false);
if (rw_sort_end(ui, &sort))
  rw_sort_apply(&sort, tasks, sizeof(tasks[0]));
```

从其他程序拖进来的文件和文字用同样的函数接收，类型是 `RW_DRAG_FILES` 和 `RW_DRAG_TEXT`：

```c
rw_drop drop = rw_drop_target(ui, RW_DRAG_FILES);
for (const char *f = NULL; (f = rw_drop_file(&drop, f)) != NULL;)
  open_file(f);                                // UTF-8 路径
```

支持 Wayland、X11（XDND）、Windows（OLE）和 macOS。iOS、Android 还不能接收；所有平台都还不能把东西拖到其他程序。

完整例子见 `examples/board.c`：

![](docs/board.png)

## 窗口与文件

`window.h` 里的函数在界面函数里随时可以调用，和上次一样就什么也不做：

```c
rw_set_title(ui, doc->changed ? "* 笔记" : "笔记");
rw_set_icon(ui, &icon);                          // 一张 rw_image，至少 64×64 较好
if (rw_shortcut(ui, 0, RW_KEY_F1 + 10))
  rw_set_fullscreen(ui, !rw_is_fullscreen(ui));

if (doc->changed && rw_close_requested(ui))      // 不调用它，窗口就直接关闭
  doc->ask = true;
RW_MODAL(ui, "放弃修改？", &doc->ask) {
  if (rw_button(ui, "放弃"))
    rw_quit(ui);
}
```

再打开一个窗口：

```c
rw_window(ui, "inspector", &g->inspecting,
          (rw_window_opts){.title = "Inspector", .view = inspector, .user = g});
```

变量为真时窗口存在，用户关闭窗口时它变为假。所有窗口在同一个线程里运行，可以直接共用数据：一个窗口有了事件，其他窗口也会刷新。`.modal = true` 时，打开它的窗口要等它关闭。

窗口数量不定时，每个窗口的编号要跟着它的内容，不能用列表里的位置；内容只能在调用 `rw_window` 的界面函数里释放，窗口和它名下的窗口之后都不会再运行：

```c
for (int i = 0; i < d->count; ++i) {
  note *n = d->notes[i];                         // 单独分配，地址不变
  if (n->deleted) {
    remove_note(d, i--);
    continue;
  }
  rw_push_id_int(ui, n->number);
  rw_window(ui, "note", &n->open, (rw_window_opts){.title = n->name, .view = note_view, .user = n});
  rw_pop_id(ui);
}
```

系统的文件对话框不会停住界面，选好之后结果才到：

```c
if (rw_button(ui, "打开..."))
  rw_file_dialog(ui, "open", (rw_file_opts){.types = "图片|png jpg|所有文件|*"});
for (const char *f = NULL; (f = rw_chosen_file(ui, "open", f)) != NULL;)
  load(f);                                       // UTF-8 路径
```

还有 `RW_FILE_OPEN_SEVERAL`、`RW_FILE_SAVE` 和 `RW_FILE_FOLDER`。Linux 上优先使用桌面的 portal，没有就用 zenity 或 kdialog，都没有时 `rw_file_dialog` 返回 `false`。

iOS、Android 和 `host.h` 只有一个窗口：`rw_window` 显示为窗口内的对话框，没有文件对话框。用 `host.h` 时可以自己提供文件对话框，见 `rw_ui_set_file_dialogs`。

完整例子见 `examples/windows.c`（多窗口）和 `examples/notes.c`（文件对话框）。

## 字体与中文

默认使用内置的方块字体，含 ASCII 和西欧字母，不用设置。其他字符到系统安装的字体里找，所以中文不用设置也能显示，但在每台电脑上样子不同。

用别的字体，填写 `rw_app.font`：

```c
.font = {.family = "Inter, sans-serif", .size = 15}         // 系统里装的，取第一个有的
.font = {.path = "fonts/MyFont.ttf"}                        // 文件
.font = {.data = &ui_font}                                  // 编进程序里的，见下
```

- 矢量字体：`.ttf`、`.otf`、`.ttc`，包括可变字体；点阵字体：`.hex`、`.bdf`
- `.weight` 和 `.italic` 选择字重和斜体，家族里没有时自动加粗、倾斜
- `.fallback` 是补字用的字体；`.language` 决定汉字用哪国的写法，默认跟随系统
- `.no_system_fonts = true` 不到系统里找字，每台电脑上完全一样，缺的字显示成方框
- 运行时更换：`rw_font_create` 得到字体，`rw_set_font` 使用，不用后 `rw_font_free`

控件的高度跟着字号变化；要自己决定，就设主题的 `control_h`。

### 把字体编进程序

想让每台电脑看起来一样，就在**编译期**把用到的字嵌入程序：

```cmake
rw_embed_font(my_app NAME ui_font)                                            # 自带的 Unifont 点阵
rw_embed_font(my_app NAME ui_font FONT Inter.ttf Inter-Bold.ttf NotoSansSC.otf)   # 或自己的字体
```

```c
RW_FONT(ui_font, "额外需要的字");   // 声明字体；第二个参数补充源码字符串里没有的字，不需要就写 ""
static const rw_app app = {.title = "设置", .view = view, .font = {.data = &ui_font}};
```

两步都要写。`rw_embed_font` 只负责把字形编进程序，不设 `.font` 就不会用它。

构建时会扫描目标的源文件，以及它们用引号包含的头文件，收集字符串里的字符，只把这些字写进程序。注释不算。字体里缺某个字时构建会失败，并指出文件和行号。

| `CHARSET` | 内容 | 字形数 | Unifont 数据大小 |
|---|---|---|---|
| 不写 | 只有源码字符串里出现的字 | 通常几十到几百 | 每百字约 4 KB |
| `gb2312-1` | 符号和 3755 个一级汉字 | 4418 | 178 KB |
| `gb2312` | 6763 个简体汉字 | 7426 | 305 KB |
| `gbk` | 20902 个汉字，简繁都有 | 21771 | 913 KB |
| `big5` | 13061 个繁体汉字 | 13697 | 574 KB |
| `all` | Unifont 全部字形 | 133699 | 4.7 MB |

- 用户会输入中文，或文字在运行时才加载：一般用 `CHARSET gb2312`，人名地名多就用 `gbk`；文字在文件里就用 `TEXT 翻译文件.json`
- 矢量字体大得多：思源黑体加 `gb2312` 约 2.7 MB
- `FONT` 靠前的优先。`文件.ttc#2` 是集合里的第三个字体。`.hex` 和 `.bdf` 可以是 `.gz`
- 需要构建机上有 Python 3；裁剪矢量字体还需要 `fonttools`，没有就整个嵌入

点阵的中文字形默认来自 GNU Unifont（`tools/fonts/`）。

### 文字怎样排版

- 连字、字距、组合字符、阿拉伯文的连写，以及印地文、泰文、高棉文等文字的重排，由字体里的 OpenType 规则决定
- 从右到左的文字和从左到右的混排按 Unicode 双向算法处理；段落方向由第一个字母决定；光标和选区也跟着文字方向走
- 换行优先在词之间，中文标点不会落在行首
- 光标按读者眼中的一个字移动：带音标的字母、一家三口的表情都是一步

![](docs/chinese.png)

### 输入法

`rw_input` 不用设置就支持输入法：拼写过程带下划线显示在光标处，候选窗跟着光标，密码框不经过输入法。

| 平台 | 使用的接口 |
|---|---|
| Wayland | `text-input-v3` |
| X11 | XIM，优先在输入框内显示拼写过程 |
| Windows | IMM |
| macOS、iOS | `NSTextInputClient`、`UITextInput` |
| Android 8 及以上 | `InputConnection`；Java 部分已编好并嵌在库里，不需要 Java 构建步骤 |

自己写文本组件时，用 `rw_set_caret` 告诉系统光标位置，用 `rw_get_composition` 取得拼写中的文字，见 `component.h`。

### 方块字体的做法

内置字体参照 Minecraft 的文字渲染规则：

- 字母高 7 像素、下伸 1 像素，变宽，字宽 = 有像素的宽度 + 1，空格宽 4
- 只按整数倍放大，不做平滑
- 阴影是同一字形向右下偏移 1 个字体像素，颜色为原色的 1/4；深色文字不画阴影
- 拉丁字的一个像素画成 2×2，中文的一个像素画成 1×1，所以 16×16 的汉字与 7 像素高的字母等高

想改字形就编辑 `tools/fonts/block.txt`（用 `#` 和 `.` 画的文本），再按 `tools/rw_font.py` 开头的命令重新生成。

## 自定义组件

组件是一个函数：取得身份、占位、询问交互、绘制。

```c
#include <razorwings/component.h>

bool star(rw_ui *ui, const char *label, bool *on) {
  rw_id id = rw_make_id(ui, label);
  rw_rect r = rw_layout(ui, 24, 24);
  rw_interaction it = rw_interact(ui, id, r, RW_FOCUSABLE);
  if (it.clicked)
    *on = !*on;
  rw_draw_panel(ui, r, 4, *on ? RW_RGB(250, 200, 60) : RW_RGB(60, 60, 70),
                it.hovered ? RW_RGB(255, 255, 255) : 0);
  return it.clicked;
}
```

把几个现有组件组合成新组件，写成普通函数即可，见 `examples/inspector.c` 的 `copy_card`。

### 输入、焦点与状态

| 接口 | 作用 |
|---|---|
| `rw_interact` 加 `RW_WHEEL` | 滚轮归这个组件，不再滚动页面；距离在 `wheel_x` `wheel_y`，滚轮一格是 `RW_WHEEL_NOTCH` |
| `rw_interact` 加 `RW_ANY_BUTTON` | 右键和中键也能按住、拖动、点击，看 `button`；`moved` 区分拖动和单击 |
| `rw_key_held` `rw_key_released` `rw_mods` | 按键是否按着、是否刚松开，当前的 Ctrl、Shift、Alt。正在输入文字时让给输入框 |
| `rw_focus` `rw_last_id` | 把焦点放到指定的控件上，`rw_focus(ui, 0)` 取消焦点 |
| `rw_state` `rw_state_data` | 按 id 保存状态：8 个整数，或任意大小的结构体 |
| `rw_popup_open` `rw_popup_begin_ex` | 自己的弹出层；弹出层里还能再打开弹出层，最多 8 层 |
| `rw_wake` | 其他线程唤醒界面 |

```c
if (add_clicked) {                                  // 新建一项后直接开始输入名称
  add_item();
  rw_focus(ui, name_id);                            // name_id 是在输入框后面用 rw_last_id 取得的
}
if (rw_key_held(ui, 'D')) {                         // 按住时持续移动
  x += speed * rw_frame_ms(ui);
  rw_next_frame(ui);
}
```

`rw_wake` 是唯一可以在其他线程调用的函数。先写好自己的数据（用锁或原子变量），再调用它，界面函数就会运行一次；连续调用很多次会合并。`rw_app.on_stop` 返回之前，那个线程要停止调用。

```c
static void *download(void *arg) {                  // 后台线程
  while (read_some(arg)) {
    atomic_store(&progress, percent(arg));
    rw_wake(ui);
  }
  return NULL;
}
```

`rw_state_data` 和 `rw_state` 一样，控件长时间不出现就会被释放，不要把唯一一份重要数据或需要另外释放的指针放在里面。

### 文字排版

`rw_draw_text` 适合标签。需要知道“鼠标下是第几个字”“这一段在什么位置”时用 `text.h`，输入框也是用它做的：

```c
const rw_text_layout *t = rw_layout_text(ui, id, text, len, (rw_text_opts){.w = width});
rw_rect r = rw_layout(ui, RW_FILL, t->h);
rw_draw_text_range(ui, r.x, r.y, blue, t, from, to, false);   // 选中的背景，true 是下划线
rw_draw_text_layout(ui, r.x, r.y, white, t);                  // 只画看得见的行
int at = rw_text_at(t, mouse_x - r.x, mouse_y - r.y);         // 离鼠标最近的光标位置
rw_rect caret = rw_text_caret(t, at);
```

结果按 id 保存。文字没变时不重新排版；改动一处，只重排附近几行。

一段文字里可以有不同的颜色、字体、粗体、下划线和链接：

```c
static const rw_text_span looks[] = {{.len = 6}, {.len = 6, .bold = true}, {.len = 6},
                                     {.len = 12, .link = true}};      // len 是字节数，依次相接
if (rw_rich_text(ui, "请先阅读，再打开设置", looks, 4) == 3)      // 返回被点击的链接
  open_settings();
```

链接可以用 Tab 选中、回车打开，跨行时仍是一个。所有行一样高，所以不能混用不同大小的字；字体用 `.font` 指定。

### 底层绘制

`rw_draw_*` 分四层，可以混用，都会被裁剪、记录并参与局部重画：

| 层次 | 接口 |
|---|---|
| 现成的图形 | `rw_draw_rect` `rw_draw_panel` `rw_draw_line` `rw_draw_text` `rw_draw_icon` `rw_draw_image` `rw_draw_image_part`（精灵图、染色、半透明） |
| 任意形状 | `rw_path` 加 `rw_draw_fill` `rw_draw_stroke`：直线、贝塞尔曲线、圆弧、镂空；纯色、线性和径向渐变；线宽、虚线、圆头 |
| 自己画 | `rw_draw_custom`：绘制函数直接拿到画布，可以调用全部 `rw_canvas_*`，也可以逐个像素写 |
| 改变下方的画面 | `rw_draw_effect`：读取已经画好的内容，算出新的像素；见[效果](#效果) |

```c
rw_path p = {0};                       // .crisp = true 关闭平滑，保持像素风
rw_path_move(&p, 10, 60);
rw_path_cubic(&p, 40, 0, 80, 120, 110, 60);
rw_draw_stroke(ui, &p, (rw_pen){.width = 2}, rw_solid(RW_RGB(255, 200, 0)));
rw_path_free(&p);
```

`rw_path_contains` 判断鼠标是否在形状内。需要逐个像素时：

```c
static void paint_noise(rw_canvas *cv, rw_rect r, const void *data) {
  const settings *s = data;
  int x0, x1;
  for (int y = r.y * cv->scale; y < (r.y + r.h) * cv->scale; ++y) {
    uint32_t *row = rw_canvas_row(cv, y, &x0, &x1);      // 只给出这次要重画的部分
    for (int x = x0; row && x < x1; ++x)
      row[x] = rw_canvas_native(cv, noise(s, x, y));
  }
}

rw_draw_custom(ui, r, paint_noise, &s, sizeof(s));
```

`data` 会被复制，它的字节变了才重画。所以同样的数据必须画出同样的结果；数据里有指针时，另加一个计数，内容变了就加一。

`canvas.h` 和 `path.h` 也可以脱离界面单独使用，画进任何 32 位缓冲。完整例子见 `examples/drawing.c`：

![](docs/drawing.png)

### 效果

`rw_draw_effect` 能读取自己下方已经画好的内容，用来变灰、模糊、扭曲等。CPU 实现必须有；另外写了着色器并且有 GPU 时，改用 GPU：

```c
static void gray(rw_canvas *out, const rw_canvas *below, rw_rect r, const void *data) {
  int x0, x1;                                             // out 一开始和 below 相同
  for (int y = r.y * out->scale; y < (r.y + r.h) * out->scale; ++y) {
    uint32_t *row = rw_canvas_row(out, y, &x0, &x1);
    for (int x = x0; row && x < x1; ++x) {
      uint32_t c = row[x], l = ((c >> 16 & 255) * 3 + (c >> 8 & 255) * 6 + (c & 255)) / 10;
      row[x] = RW_RGB(l, l, l);
    }
  }
}

static const rw_effect gray_effect = {
    .cpu = gray,
    .reach = 0,                                           // 要读取 r 以外多远
    .shaders = {{"vec4 effect(vec2 at) {"                 // 可以不写；多个依次执行
                 "  return vec4(vec3(dot(below(at).rgb, vec3(0.3, 0.6, 0.1))), 1.0);"
                 "}"}}};

rw_draw_effect(ui, r, &gray_effect, NULL, 0);
```

- 下方、`reach` 以内或 `data` 有变化时才重新计算；只有上方的内容变化时，直接用保存的结果
- 着色器里可以用的函数和变量见 `component.h`；`data` 在着色器里是 `vec4 data[16]`，所以只能由 `float` 组成
- 两种实现应当画出同样的结果，这由效果的作者保证
- 窗口由 GPU 绘制时，结果一直留在显卡里；没写着色器的效果由 CPU 算好再传上去，而且 CPU 要把下方的内容再画一遍，面积大时会慢
- 使用 `host.h` 时默认不用 GPU，用 `rw_ui_set_gpu` 打开后，只有效果使用它，结果读回内存

### GPU 和 CPU

用 `app.h` 开窗口时，有 GPU 就全部由 GPU 绘制：图形、文字、图片、效果和 OpenGL 画面。界面代码不用改，也不用关心用的是哪一种。以下情况由 CPU 绘制：

- 没有 OpenGL ES 3.0（macOS 是 OpenGL 4.1），或者它是软件实现的
- 打开时画一幅小图和 CPU 的结果比较，对不上，说明驱动有问题
- 运行中显卡重置或出错：立刻换成 CPU，窗口内容不丢；约一秒后再试一次 GPU，再出错就不用了
- Wayland 合成器不支持 linux-dmabuf 第 4 版，不知道该用哪块 GPU
- 你不想用：在 `rw_app.on_start` 里调用 `rw_ui_set_gpu(ui, false)`（`host.h`），之后也可以随时改；或者设环境变量 `RW_UI_GPU=0`

`rw_ui_uses_gpu` 告诉你现在用的是哪一种。使用 GPU 时：

- 打开窗口多花约 40 毫秒，内存多约 55 MB，主要是显卡驱动自己用的（Linux，Mesa 25，AMD）。很小的工具可以关掉它
- 平滑边缘和半透明处的颜色和 CPU 的结果有几级（共 255 级）的舍入差别，其余相同
- `rw_draw_custom` 的函数仍在 CPU 上运行，画好的部分传给 GPU。画布里一开始是空的，所以不要读取之前画的内容（那是效果的用途）；自己写的像素，不透明度必须是 255，`RW_RGB` 就是这样
- 图片在显卡里有一份副本，按地址、尺寸和 `version` 识别。同一地址换了内容，要把 `version` 加一

### OpenGL 和外部画面

`rw_gl_show`（`gl.h`）在界面里显示 OpenGL ES 3.0 画面。你只写绘制函数，上下文、尺寸、抗锯齿和显示由框架负责：

```c
static void draw(const rw_gl_frame *frame, void *user) {
  if (frame->fresh) { /* 创建着色器、缓冲和纹理；函数用 frame->function("glClear") 取得 */ }
  /* 直接绘制，帧缓冲和视口已经设好 */
}
static rw_gl scene = {.draw = draw, .samples = 4};

rw_interaction it = rw_gl_show(ui, "scene", &scene, RW_FILL, 300, RW_DRAGGABLE);
if (it.held) { turn(it.mouse_x); rw_gl_changed(&scene); }     // 有变化才重新绘制
```

`rw_surface_show`（`surface.h`）显示其他程序画好的像素，例如无窗口的浏览器、视频解码器、模拟器：

```c
static rw_surface page;

rw_surface_copy(&page, w, h, pixels, stride, changed);        // 只重画 changed 附近
rw_interaction it = rw_surface_show(ui, "page", &page, RW_FILL, 400,
                                    RW_FOCUSABLE | RW_DRAGGABLE | RW_WHEEL | RW_ANY_BUTTON | RW_ALL_KEYS);
```

- 鼠标和滚轮看返回值；有焦点时用 `rw_take_any_key`、`rw_take_released_key`、`rw_take_text` 取得键盘输入
- 有 `RW_ALL_KEYS` 时，Tab、Enter 和快捷键也交给外部程序，Ctrl+Tab 离开
- 尺寸是 `rw_last_rect` 的 `rw_get_scale` 倍时最清晰，否则会被拉伸
- 这些函数只能在界面线程调用。外部程序有自己的线程时，让它画进自己的内存并加锁，再调用 `rw_wake`，由界面函数复制
- OpenGL 画面和普通组件一样能被裁剪、遮挡和淡出，也能被效果处理。窗口由 GPU 绘制时，画面不离开显卡，动画跟随屏幕刷新率（macOS 14 以前约 60 帧）
- 窗口不由 GPU 绘制，或者使用 `host.h` 时，画面读回内存，4K 每帧约 10 毫秒
- Android 上每次回到前台，上下文都是新的，`frame->fresh` 会再次为真
- macOS 只有 OpenGL 4.1。`#version 300 es` 的着色器可以照常使用，但 `glShaderSource` 和 `glBindVertexArray` 必须用 `frame->function` 取得
- 完全没有 OpenGL ES 3.0 时显示一条提示；`rw_surface` 总是能用
- Windows 上 OpenGL 函数的调用约定是 `APIENTRY`，只有 32 位程序需要注意
- 不再显示时（例如在 `on_stop` 里）用 `rw_gl_free` 和 `rw_surface_free` 释放

完整例子见 `examples/embed.c`：

![](docs/embed.png)

### 主题

主题是一个结构体，复制后修改再传给 `rw_set_theme`。内置 `rw_theme_dark` 和 `rw_theme_light`。

除了颜色、圆角和间距，还可以改尺寸：`control_h` 是按钮、输入框和菜单行的高度，不设就是文字高度加 8；`title_scale` 和 `title_weight` 是标题的大小和粗细。文字大小属于字体，用 `rw_app.font` 的 `.size`。

## C++20 接口

`razorwings.hpp` 是公开 C 接口之上的一层头文件，不需要另外编译或链接。界面函数得到一个 `rw::Ui`，状态放在普通的 C++ 对象里：

```cpp
#include <razorwings/razorwings.hpp>

struct Todo {
  struct Task { int id; std::string text; bool done = false; };
  std::vector<Task> tasks;
  std::string draft;
  int next_id = 1;

  void operator()(rw::Ui ui) {
    ui.title("To-do");
    ui.row([&] {
      const bool enter = ui.flex().input("##draft", draft).submitted();
      if ((ui.button("Add", rw::Tone::accent) || enter) && !draft.empty())
        tasks.push_back({next_id++, std::exchange(draft, {})});
    });
    for (Task &t : ui.each(tasks, &Task::id))
      ui.checkbox(t.text, t.done);
    ui.text("{} open", std::ranges::count(tasks, false, &Task::done));
  }
};

RW_APP({.title = "To-do", .width = 420, .height = 480}, Todo{})
```

函数名就是去掉 `rw_` 的 C 函数名（只有 `rw_switch` 因为是关键字而叫 `toggle`），详细说明仍在 C 头文件里。`rw::Ui` 和 `rw_ui *` 可以互相转换，用 C 写的组件能直接混用。

| | |
|---|---|
| 容器 | `ui.card([&] { ... })`，或者 `if (auto m = ui.menu("File")) ...`：离开作用域时自动关闭，`break`、`return` 和异常都不会漏掉 |
| 下一个控件 | `ui.flex(1).min_width(100).check(!name.empty(), "请填写").input("Name", name)` |
| 控件的返回值 | 可以当 `bool` 用，也可以接着问：`.tooltip("…")` `.submitted()` `.focused()` `.context_menu(…)` `.drag(…)` |
| 你的类型 | 输入框直接编辑 `std::string`；`tabs`、`select` 接受枚举和 `std::optional`；`slider`、`number` 接受任何数值类型，`number` 的结果不会超出类型的范围；日期是 `std::chrono::year_month_day` |
| 文字 | `ui.text("{} / {}", done, total)`，格式由编译器检查 |
| 循环 | `ui.each`（每项一个身份） `ui.list`（只构建看得见的） `ui.sortable`（拖动排序，结果直接写回容器）；中途 `break` 没有问题 |
| 对话框 | `std::optional<Contact> edited; ui.modal("编辑", edited, [&](Contact &c) { ... })`：有值就打开，关闭时清空 |
| 快捷键、颜色 | `rw::ctrl + rw::shift + 'Z'`，`0xffc800_rgb` |
| 图标 | `rw::icon(".#.\n###\n.#.")` 在编译时变成图标，画错了不能通过编译 |
| 拖放 | 数据的类型就是标签：`.drag(TaskDrag{id})` 只能放到 `ui.drop_target<TaskDrag>()` |
| 自定义组件 | `ui.state<T>(id)` 保存状态，`ui.draw().panel(…).text(…)` 绘制；延后运行的绘制函数如果捕获了变量，不能通过编译 |
| 异常 | 从界面函数、子窗口或绘制函数抛出时，关闭所有窗口，再由 `App::run()` 抛出 |

`rw::Table<T>` 知道怎样显示、排序和选择你的结构体。数据本身不会被移动，数据改变后顺序自动更新：

```cpp
rw::Table<File> table{
    {"Name", &File::name},
    {"Size", &File::size, [](int n) { return std::format("{} KB", n); }, {.width = 90}},
    {"State", &File::ok, [](rw::Ui ui, const File &f) {
       ui.dot(f.ok ? rw::Tone::success : rw::Tone::danger);
     }}};

if (auto i = ui.table("files", table, files).opened)   // 双击或回车
  open(files[*i]);
```

桌面系统上也可以自己写 `main`，用 `rw::App(选项, 界面).run()`；要嵌入自己的窗口或测试，使用 `host.hpp` 里的 `rw::Host`。

需要 C++20，已用 GCC 14 和 Clang 23 测试。带格式的重载需要标准库有 `std::format`（苹果系统从 macOS 13.3、iOS 16.3 起），没有时可以定义 `RW_USE_FMT` 改用 {fmt}。`-fno-exceptions` 和 `-fno-rtti` 也可以用。

## 目录

```
include/razorwings/   公开接口：app 窗口 | ui 布局 | widgets 组件 | component 自定义 | text 文字排版
                      window 窗口与文件对话框
                      surface 外部画面 | gl OpenGL | motion 动画 | drag 拖放 | theme 主题 | font 字体 | canvas 光栅器 | path 形状 | host 嵌入
                      *.hpp   C++20 接口：ui | table 结构体表格 | ranges 循环 | draw paint 绘制 | app host
src/core/             canvas path fill text_layout   光栅器、形状、文字排版
                      layout scroll overlay   布局、滚动与虚拟化、浮层
                      input ime interact state   事件、输入法、交互、控件状态
                      motion drag   动画、拖放
                      options form window   列表的键盘操作、表单、窗口与文件对话框
                      draw paint effect surface context   记录绘制命令、局部重画、效果、外部画面、运行界面函数
src/text/             文字引擎：Unicode 数据、双向算法、字体文件、OpenType 排版、字形光栅化、补字
src/gpu/              display 由 GPU 显示的窗口   painter quads 把绘制命令变成矩形，用一个着色器画完
                      check 打开时和 CPU 的结果比较   chain gl 效果的着色器   scene OpenGL 组件
                      egl wgl apple   各系统创建 OpenGL 上下文的方法
src/widgets/          内置组件，只使用 component.h
src/platform/         各平台窗口：只翻译事件、显示像素、提供定时器、剪贴板、输入法和外部拖入
                      wayland/   协议、窗口、标题栏、键盘与触摸、输入法
                      android/   窗口与输入法；改了 TextView.java 要运行 build_dex.sh
                      apple.h apple_gpu.h   macOS 和 iOS 共用的部分
                      shell   各平台共用：几个窗口的打开、关闭和同步
                      fonts_*   查找系统字体；dialogs_linux   文件对话框
tools/                字体裁剪工具、内置字体和 Unicode 数据的生成工具
examples/  tests/     示例和测试
```

要放进自己的窗口、游戏引擎或测试里，使用 `host.h`：送入事件，调用 `rw_ui_update`；它返回 `true` 时调用 `rw_ui_repaint`，得到变化的矩形，只需要显示这些。每次都要整幅画面的话用 `rw_ui_paint`。

## 性能

`rw_ui_update` 运行界面函数并记录绘制命令。画面被分成 64×16 的格子，每格保存一个涉及它的全部命令的哈希，哈希变了的格子才重画，再合并成少量矩形交给系统显示。界面函数不用关心这些，也不用标记哪里变了。

1280×800，单线程，中位数，微秒（`rw_bench`，GCC 14 Release，x86-64）：

| 场景 | 运行界面函数 | 重画变化部分 | 整幅重画 |
|---|---|---|---|
| 没有变化的事件 | < 0.1 | 0 | |
| 悬停一个按钮（gallery） | 6～8 | 3～14 | 75～100 |
| 悬停一个按钮（gallery，3840×2160，2 倍缩放） | 9 | 64 | 900～2000 |
| 工作台示例：1 万行表格 + 4000 条日志 | 145 | 4 | 220 |
| 一次构建 2000 行、6000 个控件，滚动 | 600 | 120 | 140 |
| 20 KB 的多行输入框里打一个字 | 5 | | |
| 200 KB 的多行输入框里打一个字 | 28 | | |

以上由 CPU 绘制。下面比较两种绘制方法（`rw_bench_gpu`，只在 Linux 上有；gallery 的表格页，中位数，微秒）。GPU 自己在后台工作，所以有两个数字：程序忙多久，以及多久以后画完。

| 场景 | CPU | RX 6650 XT：忙 / 画完 | 核显（Ryzen 9 9950X）：忙 / 画完 |
|---|---|---|---|
| 悬停，1920×1080 | 19 | 23 / 91 | 27 / 120 |
| 整幅重画，1920×1080 | 140 | 39 / 270 | 39 / 730 |
| 整幅重画，3840×2160，2 倍缩放 | 750 | 40 / 240 | 54 / 2500 |
| 全窗口模糊，1920×1080 | 14000 | 57 / 260 | 100 / 3400 |
| 全窗口模糊，3840×2160 | 62000 | 61 / 780 | 150 / 13000 |
| 全窗口 OpenGL 画面，4 倍抗锯齿，1920×1080 | 1800 | 54 / 170 | 57 / 1400 |
| 全窗口 OpenGL 画面，3840×2160 | 10000 | 52 / 420 | 110 / 5500 |

普通界面用哪种都很快，GPU 的好处在大窗口、效果和 OpenGL 画面。

这是一帧的开销。有过渡时，悬停一次会连续画几帧，不到 0.2 秒后停下。

内容很多时用 `rw_list_begin` 或 `RW_LAZY`，看不见的部分不构建。

形状在每次重画涉及它时填充（1 倍缩放，单位毫秒）：半径 400 的圆，纯色 0.3，线性渐变 0.7，径向渐变 1.3；1000 个点、上下剧烈跳动的折线 4；半径 5 的圆 0.002。

## 平台状态

| 平台 | 状态 |
|---|---|
| Linux，Wayland | 在 KWin 6.3 的虚拟显示器里实际运行：鼠标三键、滚轮、键盘按住与松开、剪贴板、分数缩放、自绘标题栏、fcitx5 中文输入、窗口内拖放、其他线程唤醒；从其他程序拖入只有协议级的自动测试。多窗口、模态窗口、全屏和图标也在 KWin 里运行过。GPU 和 CPU 两种绘制都运行过（AMD 核显和 RX 6650 XT）；文件对话框用模拟的 portal、zenity 和 kdialog 测试 |
| Linux，X11 | 在虚拟显示器里实际运行：鼠标三键、滚轮、键盘按住与松开、剪贴板、fcitx5 中文输入、局部重画、其他线程唤醒、从其他程序拖入（用自写的 XDND 客户端），以及在 Openbox 下的多窗口、标题、图标、全屏和关闭前询问。GPU 绘制经 Xwayland 用真实显卡运行过 |
| Android | 在 Android 15 模拟器里实际运行，包括软键盘、中文输入、长按拖动和惯性滚动，外接的鼠标和键盘，以及由 GPU 绘制（包括切到后台再回来、旋转）和 OpenGL 画面；没有在真机上运行。Android 7 只能用按键输入，且只编译过。之后加入的系统字体查找和全屏只编译过 |
| Windows | 只在 Wine 10 里运行过：中文输入、鼠标三键、键盘按住与松开、动画、接收文件和文字、多窗口、改变窗口大小，以及由 GPU 绘制（用软件实现的 OpenGL）、OpenGL 画面和运行中换成 CPU；单元测试也在 Wine 里全部通过。没有在真正的 Windows 和它的显卡驱动上运行。文件对话框、全屏、图标和系统字体查找只编译过 |
| macOS、iOS | 没有运行过。用 Apple SDK（macOS 14.5、iOS 16.5）编译和链接通过。GPU 绘制的部分在 Linux 上用和 macOS 一样的 OpenGL 4.1 核心模式测试过，显示到窗口的部分没有 |

Linux 上先尝试 Wayland，不行再用 X11，两者都在运行时加载。环境变量：

- `RW_UI_BACKEND=wayland` 或 `x11`：只用其中一个
- `RW_UI_SCALE=2`：指定缩放
- `RW_UI_GPU=0`：不使用 GPU；`1`：软件实现的 OpenGL 也使用

已知限制：

- 没有竖排；没有彩色表情，只有单色的
- 没有屏幕阅读器支持
- 标签、按钮等控件都用窗口的字体，只有 `rw_rich_text` 和自己的组件能混用字体
- 输入框只能输入纯文本
- iOS 上不知道按键是否按着，也不区分鼠标按键
- 排序要构建列表的每一项，不能和 `rw_list_begin` 一起用；也还没有键盘操作的方式
