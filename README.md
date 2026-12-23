# RazorWings-UI

轻量的像素风 UI 框架。C11 编写，头文件可直接用于 C++20，没有第三方依赖。界面由软件光栅器画进一块 32 位帧缓冲，在 Windows、Linux（原生 Wayland 与 X11）、macOS、iOS、Android 上外观一致。

- **小**：去符号后的 hello 程序约 130 KB（Linux x86-64，含 Wayland 和 X11 两套窗口代码）
- **快**：只重画变化的区域，悬停一个按钮从运行界面函数到画完约 10～20 微秒，见[性能](#性能)
- **省电**：没有事件时不运行、不重绘
- **易用**：界面就是一个普通函数，没有控件对象，也没有回调注册
- **中文**：输入法在输入框内显示拼写过程，候选窗跟着光标；字形按需嵌入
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
./build/examples/rw_chinese        # 中文显示与输入
./build/examples/rw_drawing        # 自己绘制：图表、曲线、饼图、逐像素
ctest --test-dir build             # 测试，不需要显示器
```

一条规则要记住：`view` 每次事件都会运行，而且布局稳定之前可能连续运行几遍，所以只在控件返回 `true` 时修改状态，不要在函数体里无条件修改。

## 组件

| 类别 | 函数 |
|---|---|
| 文字 | `rw_title` `rw_text` `rw_textf` `rw_text_muted` `rw_text_tone` `rw_text_line` `rw_rich_text`（颜色、粗体、链接，见[文字排版](#文字排版)） `rw_section` `rw_badge` `rw_dot` |
| 按钮与选择 | `rw_button` `rw_button_tone` `rw_icon_button` `rw_checkbox` `rw_switch` `rw_radio` `rw_tabs` `rw_select` |
| 数值与输入 | `rw_slider` `rw_slider_int` `rw_stepper` `rw_input` `rw_input_ex`（多行、密码、只读、占位文字） |
| 数据 | `rw_card_begin` `rw_item` `rw_collapsible` `rw_tree_begin` `rw_table_begin` |
| 长内容 | `rw_list_begin`（等高的行，数量不限） `rw_lazy_begin`（高度不等的内容，只构建看得见的） |
| 拖放与排序 | `rw_drag_source` `rw_drop_target` `rw_sort_begin`，见[拖放](#拖放) |
| 窗格 | `rw_splitter`（可拖动，也可用方向键调整） |
| 浮层 | `rw_modal_begin` `rw_menu_begin` `rw_submenu_begin`（多级菜单） `rw_context_menu_begin`（右键或长按） `rw_tooltip` `rw_toast` |
| 其他 | `rw_progress` `rw_spinner` `rw_separator` `rw_icon_view` `rw_image_view` |

控件以标签作为身份。`"Save##2"` 只显示 `Save`；列表项可能增删或重排时，用 `rw_push_id_int` 包起来。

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

## 字体与中文

内置并默认使用方块字体 `rw_font_block`，含 ASCII 和西欧字母，不用设置。中文等其他字符在**编译期**按需嵌入：

```cmake
rw_embed_font(my_app NAME ui_font)
```

```c
RW_FONT(ui_font, "额外需要的字");   // 声明字体；第二个参数补充源码字符串里没有的字，不需要就写 ""
static const rw_app app = {.title = "设置", .view = view, .font = &ui_font};
```

两步都要写。`rw_embed_font` 只负责把字形编进程序，不设 `.font` 就仍用内置字体，中文会显示成方框。

构建时会扫描目标的源文件，以及它们用引号包含的头文件，收集字符串里内置字体没有的字符，只把这些字的点阵写进程序。注释不算。字体里缺某个字时构建会失败，并指出文件和行号。

| `CHARSET` | 内容 | 字形数 | 数据大小 |
|---|---|---|---|
| 不写 | 只有源码字符串里出现的字 | 通常几十到几百 | 每百字约 4 KB |
| `gb2312-1` | 符号和 3755 个一级汉字 | 4418 | 178 KB |
| `gb2312` | 6763 个简体汉字 | 7426 | 305 KB |
| `gbk` | 20902 个汉字，简繁都有 | 21771 | 913 KB |
| `big5` | 13061 个繁体汉字 | 13697 | 574 KB |
| `all` | Unifont 全部字形 | 133699 | 4.7 MB |

- 用户会输入中文，或文字在运行时才加载：一般用 `CHARSET gb2312`，人名地名多就用 `gbk`；文字在文件里就用 `TEXT 翻译文件.json`
- 换字体：`FONT 路径`，支持 `.hex`、`.bdf` 及其 `.gz`，靠前的优先
- 运行时加载：`rw_font_load(path, NULL)`
- 裁剪需要构建机上有 Python 3，不影响运行

中文字形默认来自 GNU Unifont（`tools/fonts/`）。

粗体不需要另外的字体：复制一份 `rw_font`，把 `bold` 设为 `true`，每一笔就加宽一个字体像素。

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

`rw_font_block` 参照 Minecraft 的文字渲染规则：

- 字母高 7 像素、下伸 1 像素，变宽，字宽 = 有像素的宽度 + 1，空格宽 4
- 只按整数倍放大，不做平滑
- 阴影是同一字形向右下偏移 1 个字体像素，颜色为原色的 1/4；深色文字不画阴影
- 拉丁字的一个像素画成 2×2，中文的一个像素画成 1×1，所以 16×16 的汉字与 7 像素高的字母等高
- 字体可以串联，前一个没有的字到下一个里找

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

链接可以用 Tab 选中、回车打开，跨行时仍是一个。所有行一样高，所以不能混用不同大小的字。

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
- Windows 目前一律用 CPU，其他平台有 GPU 时用 GPU（OpenGL ES 3.0；macOS 是 OpenGL 4.1）。软件实现的 OpenGL 不算 GPU
- 使用 `host.h` 时默认不用 GPU，用 `rw_ui_set_gpu` 打开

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
- OpenGL 画面和普通组件一样能被裁剪、遮挡和淡出
- 有 OpenGL 画面的窗口由 GPU 直接显示，动画跟随屏幕刷新率（macOS 14 以前约 60 帧）。在 Linux 的核显上测得 1080p 每帧约 1.1 毫秒，4K 约 4.9 毫秒（4 倍抗锯齿）
- 以下情况改为把画面读回内存，4K 每帧约 11 毫秒：没有可用的 GPU、使用 `host.h`、画面半透明，或者上面有效果要用到它。Wayland 还要求合成器支持 linux-dmabuf 第 4 版，否则不知道该用哪块 GPU
- Android 上每次回到前台，上下文都是新的，`frame->fresh` 会再次为真
- macOS 只有 OpenGL 4.1。`#version 300 es` 的着色器可以照常使用，但 `glShaderSource` 和 `glBindVertexArray` 必须用 `frame->function` 取得
- OpenGL 目前不支持 Windows，会显示一条提示；`rw_surface` 所有平台都能用
- 不再显示时（例如在 `on_stop` 里）用 `rw_gl_free` 和 `rw_surface_free` 释放

完整例子见 `examples/embed.c`：

![](docs/embed.png)

### 主题

主题是一个结构体，复制后修改再传给 `rw_set_theme`。内置 `rw_theme_dark` 和 `rw_theme_light`。

## 目录

```
include/razorwings/   公开接口：app 窗口 | ui 布局 | widgets 组件 | component 自定义 | text 文字排版
                      surface 外部画面 | gl OpenGL | motion 动画 | drag 拖放 | theme 主题 | font 字体 | canvas 光栅器 | path 形状 | host 嵌入
src/core/             canvas path fill font text text_layout   光栅器、形状、字体、文字
                      layout scroll overlay   布局、滚动与虚拟化、浮层
                      input ime interact state   事件、输入法、交互、控件状态
                      motion drag   动画、拖放
                      draw paint effect surface context   记录绘制命令、局部重画、效果、外部画面、运行界面函数
src/gpu/              效果的 GPU 实现（结果读回内存）、OpenGL 组件，以及由 GPU 显示的窗口（display.c）
src/widgets/          内置组件，只使用 component.h
src/platform/         各平台窗口：只翻译事件、显示像素、提供定时器、剪贴板、输入法和外部拖入
                      wayland/   协议、窗口、标题栏、键盘与触摸、输入法
                      android/   窗口与输入法；改了 TextView.java 要运行 build_dex.sh
                      apple.h apple_gpu.h   macOS 和 iOS 共用的部分
tools/                字体裁剪工具和内置字体
examples/  tests/     示例和测试
```

要放进自己的窗口、游戏引擎或测试里，使用 `host.h`：送入事件，调用 `rw_ui_update`；它返回 `true` 时调用 `rw_ui_repaint`，得到变化的矩形，只需要显示这些。每次都要整幅画面的话用 `rw_ui_paint`。

## 性能

`rw_ui_update` 运行界面函数并记录绘制命令。画面被分成 64×16 的格子，每格保存一个涉及它的全部命令的哈希，哈希变了的格子才重画，再合并成少量矩形交给系统显示。界面函数不用关心这些，也不用标记哪里变了。

1280×800，单线程，中位数，微秒（`rw_bench`，GCC 14 Release，x86-64）：

| 场景 | 运行界面函数 | 重画变化部分 | 整幅重画 |
|---|---|---|---|
| 没有变化的事件 | < 0.1 | 0 | |
| 悬停一个按钮（gallery） | 5～6 | 3～14 | 75～100 |
| 悬停一个按钮（gallery，3840×2160，2 倍缩放） | 8 | 66 | 1000～2000 |
| 工作台示例：1 万行表格 + 4000 条日志 | 139 | 4 | 230 |
| 一次构建 2000 行、6000 个控件，滚动 | 575 | 143 | 150 |
| 20 KB 的多行输入框里打一个字 | 5 | | |
| 200 KB 的多行输入框里打一个字 | 28 | | |

这是一帧的开销。有过渡时，悬停一次会连续画几帧，不到 0.2 秒后停下。

内容很多时用 `rw_list_begin` 或 `RW_LAZY`，看不见的部分不构建。

形状在每次重画涉及它时填充（1 倍缩放，单位毫秒）：半径 400 的圆，纯色 0.3，线性渐变 0.7，径向渐变 1.3；1000 个点、上下剧烈跳动的折线 4；半径 5 的圆 0.002。

## 平台状态

| 平台 | 状态 |
|---|---|
| Linux，Wayland | 在 KWin 6.3 的虚拟显示器里实际运行：鼠标三键、滚轮、键盘按住与松开、剪贴板、分数缩放、自绘标题栏、fcitx5 中文输入、窗口内拖放、其他线程唤醒；从其他程序拖入只有协议级的自动测试 |
| Linux，X11 | 在虚拟显示器里实际运行：鼠标三键、滚轮、键盘按住与松开、剪贴板、fcitx5 中文输入、局部重画、其他线程唤醒、从其他程序拖入（用自写的 XDND 客户端） |
| Android | 在 Android 15 模拟器里实际运行，包括软键盘、中文输入、长按拖动和惯性滚动，外接的鼠标和键盘，以及由 GPU 显示的 OpenGL 画面；没有在真机上运行。Android 7 只能用按键输入，且只编译过 |
| Windows | 只在 Wine 10 里运行过，包括中文输入、鼠标三键、键盘按住与松开、动画、接收文件和文字；没有在真正的 Windows 上运行 |
| macOS、iOS | 没有运行过。用 Apple SDK（macOS 14.5、iOS 16.5）编译和链接通过；OpenGL 部分另在 Linux 上用模拟的系统接口测试过 |

Linux 上先尝试 Wayland，不行再用 X11，两者都在运行时加载。环境变量：

- `RW_UI_BACKEND=wayland` 或 `x11`：只用其中一个
- `RW_UI_SCALE=2`：指定缩放
- `RW_UI_GPU=0`：效果和窗口显示不使用 GPU；`1`：软件实现的 OpenGL 也使用

已知限制：

- 不处理从右到左的文字、连写和组合字符：阿拉伯文、希伯来文、泰文、印地文即使有字形，排版也不正确
- 中文只有 16×16 点阵，按整数倍放大；没有竖排
- 没有屏幕阅读器支持
- 标签、按钮等控件都用窗口的字体，只有 `rw_rich_text` 和自己的组件能混用字体
- 输入框没有撤销和重做；只能输入纯文本
- iOS 上不知道按键是否按着，也不区分鼠标按键
- 排序要构建列表的每一项，不能和 `rw_list_begin` 一起用；也还没有键盘操作的方式
