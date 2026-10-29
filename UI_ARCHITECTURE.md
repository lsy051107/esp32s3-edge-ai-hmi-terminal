# ESP32-S3 HMI 界面（LVGL 8.3）设计说明

> 本文说明这次新增的终端界面 / WiFi 交互界面的**整体思路、框架结构、关键函数细节**，以及"按键为什么一开始没反应"的根因分析和修复。
>
> 屏幕：320x240 横屏（ILI9341, SPI）；输入：XL9555 的 KEY0~KEY3 + BOOT，共 5 个按键。

---

## 1. 设计思路（为什么这么分层）

整个工程按"**驱动 → 输入 → 界面 → 任务**"四层切分，每层只依赖下一层，`main.c` 只做编排：

```
                        app_main()  (main.c)
                             │
        ┌────────────────────┼────────────────────┐
        │                    │                    │
   bsp_init()          ui_app_init()        task_app_init()
   （硬件/系统）        （界面框架+页面）      （FreeRTOS 任务）
        │                    │                    │
    spi / iic               │                 lvgl_task
    xl9555                  │               ┌──> lv_task_handler()
        │                   │               │      │
   bsp_lvgl_init()          │               │      ├─ 刷新显示(disp)
     ├── lv_init()          │               │      └─ 读输入(indev) ──┐
     ├── lv_port_disp_init()│               │                          │
     └── lv_port_indev_init()┴────────────┘                           │
                                                     porting/lv_port_indev.c
                                                (keypad 段已填 XL9555 KEY0~3 + BOOT)
```

几个刻意的取舍：

| 决策 | 原因 |
|---|---|
| 按键实现**填进** LVGL 原生 `porting/lv_port_indev.c` 的 keypad 段，其余原生段落（touchpad/mouse/encoder/button）原封不动 | 你的要求：不动其他原生输入代码，只在对应位置补实现 |
| 界面用"一个屏幕 + 自绘框架 + 可注册页面"，不用 `lv_tabview` | tabview 占内存且不便按键导航；自绘框架能完全控制工业风样式 |
| 页面**切换时销毁重建**，数据放模块静态变量 | 省 LVGL 内存（本工程 `LV_MEM_SIZE=32KB`）；业务数据不随页面销毁而丢 |
| 按键用 LVGL 的 **KEYPAD + group（焦点组）**机制 | 直接复用 LVGL 的焦点/点击/长按语义，控件天然支持 |
| 颜色/尺寸全部集中在 `ui_theme.h` | 换配色只改一处，页面里不写死颜色 |

---

## 2. 文件清单与职责

```
main/
 ├─ main.c                    编排：bsp_init → bsp_lvgl_init → ui_app_init → task_app_init
 ├─ bsp_init/                 板级+LVGL 系统初始化
 │   ├─ bsp_init.c            spi2_init / iic_init / xl9555_init，lv_init，disp/indev 注册，1ms tick
 │   └─ bsp_init.h
 ├─ (无独立按键模块：按键实现在 LVGL 移植层 keypad 段)
 │   keypad 段 = XL9555 KEY0~3 + BOOT → LVGL 键盘设备 + 非阻塞软件消抖
 │   (其余 touchpad/mouse/encoder/button 段保持原样)
 ├─ ui_app/                   ★新增：界面层
 │   ├─ lvgl_app_ui.c/.h      界面入口：状态栏/标签栏/页面区/提示栏 + 页面注册表 + 按键分发
 │   ├─ ui_page.h             ★扩展接口★ 页面接口 ui_page_t + 页面管理 + 焦点管理 ui_focus_add()
 │   ├─ ui_theme.c/.h         工业级配色 + 统一样式 + 控件封装(ui_panel/ui_label/ui_btn)
 │   ├─ ui_terminal.c/.h      终端页：环形行缓冲日志 + recolor 着色 + 命令行(预留)
 │   ├─ ui_wifi.c/.h          WiFi 交互页：状态卡 + AP 列表 + 操作按钮 + 预留接口
 │   └─ ui_ext.c/.h           扩展槽示例页（新页面模板）
 └─ task_app/                 lvgl_task / send1 / send2 / receive 等任务
```

---

## 3. 界面框架

### 3.1 布局（`ui_theme.h` 里的尺寸宏）

```
 0   ┌──────────────────────────────────────────┐
     │ ESP32-S3 HMI      [wifi]LINK  00:01:12 32K│ UI_STATUS_H = 24
 24  ├──────────────────────────────────────────┤
     │ [ TERMINAL ][  WIFI  ][   EXT   ]         │ UI_TAB_H  = 26
 50  ├──────────────────────────────────────────┤
     │                                          │
     │        页面内容区 UI_PAGE_W x UI_PAGE_H   │ UI_PAGE_H = 168
     │              (320 x 168)                 │
218  ├──────────────────────────────────────────┤
     │   ^/v SEL    </> PAGE    OK BOOT         │ UI_HINT_H = 22
240  └──────────────────────────────────────────┘
```

### 3.2 构建顺序（`ui_app_init()`，`lvgl_app_ui.c`）

顺序很重要：

```c
void ui_app_init(void)
{
    ui_theme_init();                 // ① 先建样式对象(后面所有控件都要用)
    lv_obj_add_event_cb(lv_scr_act(), ui_on_key, LV_EVENT_KEY, NULL);
    s_group = lv_group_create();     // ② 建"按键焦点组"
    lv_group_set_wrap(s_group, true);
lv_indev_set_group(lv_port_indev_get_keypad(), s_group);   // ③ 绑定按键设备

    ui_terminal_page_init();         // ④ 注册页面(必须在建标签栏之前!)
    ui_wifi_page_init();
    ui_ext_page_init();

    ui_build_statusbar();            // ⑤ 状态栏
    ui_build_tabbar();               // ⑥ 标签栏(按页面数均分宽度)
    ui_build_page_area();            // ⑦ 页面内容容器
    ui_build_hintbar();              // ⑧ 底部按键提示

    ui_page_switch_to(0);            // ⑨ 显示首页
    lv_timer_create(ui_status_timer_cb, 1000, NULL);   // ⑩ 1s 刷新时间/内存
}
```

### 3.3 关键函数

| 函数 | 作用 | 细节 |
|---|---|---|
| `ui_build_statusbar()` | 顶部状态栏 | 标题左对齐；右侧两个 label：WiFi 状态(`s_sb_wifi`)、时间+剩余内存(`s_sb_info`)。用 `lv_obj_align(..., LV_ALIGN_RIGHT_MID, -118, 0)` 与 `-6` 错开避免重叠 |
| `ui_build_tabbar()` | 标签栏 | 宽度 `UI_SCR_W / 页面数` 均分；每个标签是一个 `ui_btn()`，选中态用 `LV_STATE_USER_1` + `ui_style_tab_active()`，并显式改 label 文字色为琥珀/灰 |
| `ui_build_hintbar()` | 底部提示 | 用 `LV_SYMBOL_UP/DOWN/LEFT/RIGHT/OK` 拼字符串（内建字体含这些图标字形） |
| `ui_status_timer_cb()` | 1s 定时器 | `lv_label_set_text_fmt(s_sb_info, "%02u:%02u:%02u %uK", ...)` + `esp_get_free_heap_size()`；回调先判 `s_sb_info == NULL` |
| `ui_statusbar_set_wifi()` | 状态栏 WiFi 指示 | 供 WiFi 页调用：`lv_label_set_text()` + `lv_obj_set_style_text_color()` |

---

## 4. 按键输入链路（从硬件到 UI）

### 4.1 完整链路

```
XL9555 P14~P17 (KEY3~KEY0) + GPIO0 (BOOT)
        │  ① I2C 读 2 字节（一次读回两个端口，不是每键一次）
        ▼
lv_port_indev.c : keypad_get_key_raw()   → 原始键值 1..5(KEY0~3,BOOT)
        │  ② 软件消抖
        ▼
keypad_get_key_stable()  连续 2 次采样一致才认定(≈30ms)，全程非阻塞
        │  ③ 映射
        ▼
keypad_read() 的 switch  1→RIGHT 2→DOWN 3→LEFT 4→UP 5→ENTER
        │  ④ LVGL 读回调(每 LV_INDEV_DEF_READ_PERIOD=30ms 由 lv_timer_handler 调用)
        ▼
keypad_read()    data->state = PR/REL, data->key = last_key
        │  ⑤ LVGL 内部
        ▼
lv_indev_keypad_proc() → lv_group_send_data(group, key) → 给"当前焦点控件"发 LV_EVENT_KEY
        │  ⑥ 我们挂在每个可聚焦控件上的回调
        ▼
ui_on_key()  ← ←/→ 切页；↑/↓ 交给页面 on_key(或默认移动焦点)；ENTER 交给 LVGL 默认处理(点击)
```

### 4.2 消抖实现（`porting/lv_port_indev.c` 里的 `keypad_get_key_stable()`）

```c
static uint32_t keypad_get_key_stable(void)
{
    static uint32_t last_raw = KEY_VAL_NONE;
    static uint32_t stable   = KEY_VAL_NONE;
    static uint8_t  same_cnt = 0;

    uint32_t raw = keypad_get_key_raw();
    if (raw == last_raw) { if (same_cnt < KEYPAD_STABLE_TIMES) same_cnt++; }
    else                 { last_raw = raw; same_cnt = 0; }

    if (same_cnt >= (KEYPAD_STABLE_TIMES - 1)) stable = last_raw;
    return stable;
}
```

要点：
- **绝不能**在 `keypad_read()` 里 `vTaskDelay()`：它跑在 LVGL 任务里，会把整个 UI 卡住。你原来的 `xl9555_key_scan()` 内部有 `vTaskDelay(10)`，所以这里另写了一份非阻塞版本。
- 代价是按下/松开各延迟约 1 个读取周期（30ms），手感无感。
- `KEYPAD_DEBUG_LOG 1` 打开后，每识别到一个新按键会在串口打印 `key -> UP/DOWN/...`；上电时还会打印一次 XL9555 原始端口值 `XL9555 P1P0 = 0x????`（按键全松开时 bit14~bit17 应为 1），用来先确认 I2C 通路。

### 4.3 为什么"按键一开始完全没反应"（已修复）

**根因：按键事件确实被 LVGL 处理了，但分发回调挂在屏幕上，而事件没能冒泡到屏幕。**

原先实现是：在 `lv_scr_act()` 上挂一个 `LV_EVENT_KEY` 回调，然后给可聚焦控件加 `LV_OBJ_FLAG_EVENT_BUBBLE`，指望事件从控件一路冒泡到屏幕统一处理。

但 LVGL 的冒泡是**逐级检查标志**的（`lvgl/src/core/lv_event.c`）：

```c
static bool event_is_bubbled(lv_event_t * e)
{
    ...
    if(lv_obj_has_flag(e->current_target, LV_OBJ_FLAG_EVENT_BUBBLE) == false) return false;
    ...
}
/* event_send_core() 里： */
if(res == LV_RES_OK && e->current_target->parent && event_is_bubbled(e)) {
    e->current_target = e->current_target->parent;   // current_target 被换成父对象
    res = event_send_core(e);
}
```

注意 `e->current_target` 每上跳一级都会更新，所以**链路上每一层容器都必须带这个标志**。
而当时的对象树是：

```
页面根(BUBBLE ✓) → s_page_cont(✗ 没标志) → scr(回调在这)
```

→ 事件在 `s_page_cont` 就断了，**屏幕上那个回调永远不会执行**，表现就是 5 个键全都没反应。

**修复方式（`ui_focus_add()`，`lvgl_app_ui.c`）：不再依赖冒泡，直接把回调挂到每个可聚焦控件上。**

```c
void ui_focus_add(lv_obj_t *obj)
{
    if (obj == NULL) return;

    /* 把统一的按键回调直接挂到每个可聚焦控件上：
     * 不依赖事件冒泡(LVGL 冒泡逐级检查 LV_OBJ_FLAG_EVENT_BUBBLE，
     * 中间任意一层没打开标志，事件就到不了屏幕 → 表现为"按键完全没反应") */
    lv_obj_remove_event_cb(obj, ui_on_key);          // 防重复注册
    lv_obj_add_event_cb(obj, ui_on_key, LV_EVENT_KEY, NULL);

    if (s_group) lv_group_add_obj(s_group, obj);     // 加入焦点组，可被上/下键选中
}
```

这样每个可聚焦控件（页面根、标签按钮、AP 行、操作按钮）都直接拿到按键回调，**每次按键恰好回调一次**，行为确定、不受对象树层级影响。

> 结论：**自定义控件想被按键操作，必须调用 `ui_focus_add()`**（加入焦点组 + 挂按键回调，两件事一起做）。

---

### 4.4 原生代码 / 新增代码的界定（重要）

`lvgl8.3/porting/lv_port_indev.c` 是 LVGL 官方移植模板，**只把 keypad 那一段填上了实现**，其余原生段落一行没删：

| 位置 | 状态 |
|---|---|
| 文件头 `#if 0` → `#if 1` | 改动（启用文件） |
| `INCLUDES`：新增 `driver/gpio.h`、`esp_log.h`、`key.h`、`xl9555.h` | 新增 |
| `STATIC PROTOTYPES`：新增 `keypad_get_key_raw()` / `keypad_get_key_stable()` 声明 | 新增 |
| `MACROS`：新增 `KEYPAD_TAG` / `KEYPAD_DEBUG_LOG` / `KEYPAD_STABLE_TIMES` / `KEYPAD_VAL_*` | 新增 |
| `lv_port_indev_init()` | **原样保留**（仍然注册 touchpad / mouse / keypad / encoder / button 5 个设备） |
| `keypad_init()` | 填入：`key_init()` + 上电读一次 XL9555 打印自检日志 |
| `keypad_read()` | 只改了 switch 里的 5 个映射值（KEY0→RIGHT / KEY1→DOWN / KEY2→LEFT / KEY3→UP / BOOT→ENTER），结构不变 |
| `keypad_get_key()` | 填入：调用消抖后的键值 + 调试打印 |
| `keypad_get_key_raw()` / `keypad_get_key_stable()` | 新增的两个静态辅助函数 |
| `lv_port_indev_get_keypad()` | 新增（2 行，给界面层取设备句柄） |
| touchpad / mouse / encoder / button 全部段落 | **原样保留** |

**两处要注意的副作用（都不影响功能，可按需处理）**：

1. **mouse 光标**：模板里 `lv_indev_set_cursor(indev_mouse, mouse_cursor)` 会把一个 `LV_SYMBOL_HOME` 图标挂到 sys 层（永远画在最上层），本板没有鼠标/触摸 → 会在角落留一个常驻图标。
   处理：在 `lv_indev_set_cursor()` 后面**新增了一行** `lv_obj_add_flag(mouse_cursor, LV_OBJ_FLAG_HIDDEN);` 把它隐藏（没有删除任何原有代码；以后真接了鼠标就把这行删掉）。
2. **编译告警**：模板里 `static void encoder_handler(void)` 从未被调用 → 启用后会有一条 `defined but not used [-Wunused-function]` 警告（**只是警告，不影响编译**）。要消掉可以选：加 `__attribute__((unused))`、或把它的函数指针赋值给 `indev_drv.read_cb` 之外的地方、或干脆注释掉该函数。

---
### 4.5 第二个坑（"按键完全没反应"的真凶）：indev 驱动结构被共用覆盖

**现象**：按键怎么按都没反应；但把 XL9555 拿出来独立测（不经过 LVGL）是好的；同时 UI 还能正常刷新（状态栏时钟每秒在跳）。

**根因**：LVGL **8.3** 的 `lv_indev_drv_register()`（`src/hal/lv_hal_indev.c`）：

```c
lv_indev_t * lv_indev_drv_register(lv_indev_drv_t * driver)
{
    ...
    indev->driver = driver;          /* 只保存【指针】，不拷贝！ */
    indev->driver->read_timer = lv_timer_create(lv_indev_read_timer_cb, LV_INDEV_DEF_READ_PERIOD, indev);
    return indev;
}
/* 头文件注释原文：Only pointer is saved, so the driver should be static or dynamically allocated. */
```

而 LVGL 官方移植模板 `lv_port_indev.c` 是**同一个 `static lv_indev_drv_t indev_drv` 连续注册 5 路设备**
（touchpad → mouse → keypad → encoder → button），于是：

1. 5 个 indev 的 `driver` 指向**同一个结构体**；
2. 最后注册的 encoder / button 把这个结构体里的 `type` / `read_cb` 覆盖成 `LV_INDEV_TYPE_BUTTON` / `button_read`；
3. ⇒ keypad 的 `keypad_read()` **永远不会被调用**。

**最快的判别特征**：日志里连"每秒必打"的 `KEYPAD: poll: P1P0=...` 都没有（因为读回调根本没跑）。

**为什么另一个项目能用**：那个工程是 LVGL **9.x**，接口是
`lv_indev_create()` + `lv_indev_set_type()` + `lv_indev_set_read_cb()`，配置存在 indev 自己身上，没这个陷阱。

**修复**（只改 keypad 段，原生 touchpad/mouse/encoder/button 一行没删）：

```c
    /* ★ keypad 必须用自己独立的一份驱动结构 ★ */
    static lv_indev_drv_t keypad_drv;
    lv_indev_drv_init(&keypad_drv);
    keypad_drv.type    = LV_INDEV_TYPE_KEYPAD;
    keypad_drv.read_cb = keypad_read;
    indev_keypad = lv_indev_drv_register(&keypad_drv);
```

> 同样的坑对 touchpad / mouse / encoder / button 一样成立：以后要用触摸或编码器，
> 也要各给一份独立的 `static lv_indev_drv_t`（或把模板改成每路一个）。

---
## 5. 主题系统（`ui_theme.c/.h`）

### 5.1 配色（工业级深色 HMI）

| 宏 | 值 | 用途 |
|---|---|---|
| `UI_COL_BG` | `#0F1216` | 页面底色 |
| `UI_COL_PANEL` | `#191E24` | 面板/状态栏/提示栏 |
| `UI_COL_PANEL_HI` | `#232A32` | 按钮/高亮面板 |
| `UI_COL_TERM_BG` | `#0A0D10` | 终端日志底（更深） |
| `UI_COL_LINE` | `#2E3841` | 分割线/边框 |
| `UI_COL_TEXT` / `UI_COL_DIM` | `#D7E0E8` / `#7B8794` | 主/次文字 |
| `UI_COL_ACCENT` | `#FFB020` 琥珀 | 主强调：焦点描边、标签选中、光标 |
| `UI_COL_ACCENT2` | `#27B6C9` 青 | 副强调：INFO 日志标签 |
| `UI_COL_OK/WARN/ERR` | `#36C46E` / `#FFB020` / `#E0525F` | 正常 / 进行中 / 错误 |

### 5.2 样式与控件封装

样式在 `ui_theme_init()` 里一次性初始化，通过 getter 暴露：

| 样式 | 生效状态 | 说明 |
|---|---|---|
| `ui_style_panel()` | 默认 | 面板：灰底 + 1px 边框 + 3px 圆角 + 4px 内边距 |
| `ui_style_btn()` | 默认 | 按钮底色/边框/文字色 |
| `ui_style_btn_pressed()` | `LV_STATE_PRESSED` | 琥珀底 + 深色文字 |
| `ui_style_btn_focused()` | `LV_STATE_FOCUSED` | **琥珀 2px 描边 + 琥珀文字**（按键导航的选中反馈） |
| `ui_style_tab_active()` | `LV_STATE_USER_1` | 标签按钮"选中" |
| `ui_style_bar()` | - | 进度/信号强度条 |

控件封装：

```c
lv_obj_t *ui_panel(lv_obj_t *parent);                              // 面板容器
lv_obj_t *ui_label(lv_obj_t *parent, const char *text, lv_color_t color);
lv_obj_t *ui_btn(lv_obj_t *parent, const char *text);              // 带居中文字的按钮
lv_obj_t *ui_btn_raw(lv_obj_t *parent);                            // 空按钮(自己塞内容, 如 AP 行)
lv_obj_t *ui_btn_label(lv_obj_t *btn);                             // 取按钮里的文字控件
```

**文字颜色随状态变化的小技巧**：`ui_btn()` 里的 label 调用了 `lv_obj_remove_style_all(lb)`，让 label "没有任何自己的样式"，于是文字颜色从按钮样式**继承**——按钮进入 PRESSED/FOCUSED 时，label 颜色自动跟着变，不用写事件回调。

---

## 6. 页面扩展接口（`ui_page.h`）★重点★

### 6.1 接口定义

```c
typedef struct {
    const char *name;                        /* 标签栏显示名(ASCII) */
    lv_obj_t   *(*create)(lv_obj_t *parent); /* 创建页面内容，返回页面根对象 */
    void        (*on_show)(void);            /* 切到本页时回调，可 NULL */
    void        (*on_hide)(void);            /* 本页被销毁前回调，可 NULL */
    void        (*on_key)(uint32_t key);     /* 上/下键处理，可 NULL(=默认移动焦点) */
} ui_page_t;
```

### 6.2 页面管理 API

| 函数 | 说明 |
|---|---|
| `ui_page_register(page)` | 注册页面（最多 `UI_MAX_PAGES=8`），`ui_app_init()` 里调用 |
| `ui_page_switch(dir)` / `ui_page_switch_to(idx)` | ←/→ 键与标签点击最终都走这里 |
| `ui_page_refresh_tabbar()` | 刷新标签栏高亮（改 `LV_STATE_USER_1` + label 颜色） |
| `ui_page_content()` | 页面内容区容器（即 `create(parent)` 的 parent） |
| `ui_focus_add(obj)` | **把控件接入按键系统**（挂按键回调 + 加入焦点组） |
| `ui_input_group()` | 取焦点组（页面里想手动移动焦点时用） |

### 6.3 加一个新页面的 3 步

1. 复制 `ui_ext.c` → `ui_xxx.c/.h`，实现 `create/on_show/on_hide/on_key`，并定义
   `const ui_page_t ui_xxx_page = {...};` 和 `void ui_xxx_page_init(void) { ui_page_register(&ui_xxx_page); }`
2. 页面里所有需要按键选中的控件，创建后调一次 `ui_focus_add(obj)`
3. 在 `lvgl_app_ui.c` 的 `ui_app_init()` 里加一行 `ui_xxx_page_init();`

标签栏会自动多一个标签，按键导航/切换/焦点全部复用现有框架。

---

## 7. 页面切换与生命周期（`ui_page_switch_to()` 细节）

```c
void ui_page_switch_to(uint32_t idx)
{
    const ui_page_t *old = ui_page_get(s_page_idx);
    if (old && old->on_hide && idx != s_page_idx) old->on_hide();  // ① 旧页置空自己的静态控件指针

    lv_group_remove_all_objs(s_group);   // ② 先清空焦点组(内部会把 obj_focus 置 NULL)
    lv_obj_clean(s_page_cont);           // ③ 删除旧页面全部对象
    s_page_idx = idx;

    for (i = 0; i < s_page_cnt; i++) lv_group_add_obj(s_group, s_tab[i]);  // ④ 标签栏常驻焦点组

    lv_obj_t *root = new->create(s_page_cont);   // ⑤ 重建新页面
    ui_focus_add(root);                          //    页面根也可聚焦(保证按键一定有对象接收)
    lv_group_focus_obj(root);                    //    焦点落在页面根上

    ui_page_refresh_tabbar();
    if (new->on_show) new->on_show();
}
```

**顺序为什么重要**：
- ② 必须在 ③ 之前：`lv_group_remove_all_objs()` 内部会把 `obj_focus` 置 NULL；若先删对象，焦点指针可能悬空。
- `on_hide()` 的意义：页面对象被删掉后，页面模块里那些指向控件的**静态指针会变成野指针**，必须先置 NULL（如终端页的 `s_text/s_caret`、WiFi 页的 `s_list/s_row[]`）。同理，定时器回调里也都要判空。

**数据不丢**：日志环形缓冲（`s_lines[]`）、AP 列表（`s_ap[]`）都是模块静态数组，不随页面销毁而清空。

---

## 8. 终端页（`ui_terminal.c`）

### 8.1 结构

```
┌──────────────────────────────────────┐
│ [12.345] SYS  terminal initialised   │  ← 环形行缓冲 24 行 x 80 字符
│ [13.001] WIFI page ready (demo, 4 AP)│     等级着色: INFO青/WARN琥珀/ERR红
├──────────────────────────────────────┤
│ >_                          READY    │  ← 命令行(预留)，光标 500ms 闪烁
└──────────────────────────────────────┘
```

### 8.2 关键实现

| 函数 | 细节 |
|---|---|
| `ui_terminal_log(level, tag, fmt, ...)` | `vsnprintf` 拼消息 → 按等级选色 → 拼成 **LVGL recolor 语法** `#RRGGBB[内容]#`（灰度时间戳 + 彩色 tag + 正文）→ 压环形缓冲 → 渲染 |
| `ui_terminal_printf(tag, fmt, ...)` | 等价于 `ui_terminal_log(UI_LOG_INFO, ...)`，最常用 |
| `term_push()` / `term_render()` | 环形缓冲 `s_lines[s_head]`；渲染时按顺序拼进 `s_render[]`，`lv_label_set_text()` 后 `lv_obj_scroll_to_y(view, LV_COORD_MAX, ...)` 自动滚到最新 |
| `term_render()` 开头判空 | 页面还没创建时 `s_text == NULL` → 只缓存不渲染。所以页面创建前的日志也不丢，切到终端页就能看到 |
| `term_on_key()` | ↑ 用 `lv_obj_scroll_by_bounded(view, 0, -18, ...)` 看更早日志，↓ 看回最新 |
| `term_caret_cb()` | 500ms 定时器切换 `"_"` / `" "` 模拟光标；页面未显示时 `s_caret == NULL` 直接 return |

### 8.3 预留的扩展点

- 命令行区目前是静态的 `">" + 光标 + READY`，接命令解析时把命令回显/结果用 `ui_terminal_printf()` 打出来即可。
- 日志缓冲 24 行是**内存与信息量**的折中：`LV_MEM_SIZE=32KB` 有限，行数越大 LVGL 给 label 分配的文字缓冲越大（调 `TERM_MAX_LINES`）。

---

## 9. WiFi 交互页（`ui_wifi.c`）

### 9.1 结构

```
┌──────────────────────────────────────┐
│ NET  DISCONNECTED       [wifi]-45dBm │  状态卡 312x62
│ SSID ALIENTEK_AP                     │  NET/SSID/IP + 右侧信号/MAC
│ IP   192.168.1.123  MAC  14:2B:2F:.. │
├──────────────────────────────────────┤
│ ALIENTEK_AP            [save]-45dBm  │  AP 列表(可滚动, 每行是可聚焦按钮)
│ FACTORY_2G             [save]-63dBm  │  选中行: 琥珀文字 + USER_1 高亮
├──────────────────────────────────────┤
│ [SCAN]     [CONN]     [DISC]         │  3 个操作按钮
└──────────────────────────────────────┘
```

### 9.2 预留接口（业务侧只需要这两个方向）

```c
/* ① 业务回调注册：UI 只负责"触发"，真正的动作由你的代码实现 */
void ui_wifi_set_event_cb(ui_wifi_scan_cb_t on_scan,
                          ui_wifi_connect_cb_t on_connect,     /* 参数是选中的 SSID */
                          ui_wifi_disconnect_cb_t on_disconnect);

/* ② 数据刷新：扫描/连接有结果后调用这些，界面自动更新 */
void ui_wifi_set_state(ui_wifi_state_t st);   /* DISCONNECTED/CONNECTING/CONNECTED/FAILED */
void ui_wifi_set_ssid(const char *ssid);
void ui_wifi_set_ip(const char *ip);
void ui_wifi_set_mac(const char *mac);
void ui_wifi_set_rssi(int dbm);
void ui_wifi_ap_clear(void);
void ui_wifi_ap_add(const char *ssid, int dbm, bool secure);
```

### 9.3 关键实现

| 函数 | 细节 |
|---|---|
| `wifi_info_refresh()` | 统一刷新状态卡 5 个 label；**开头判 `s_lb_state == NULL`**，页面没显示时直接 return（"页面销毁重建"模型必须遵守的约定） |
| `state_text()/state_color()` | 状态→文案/颜色映射（CONNECTED 绿、CONNECTING 琥珀、FAILED 红、其余灰） |
| `wifi_statusbar_update()` | 把状态同步到顶部状态栏 `ui_statusbar_set_wifi(LV_SYMBOL_WIFI " LINK", 绿)` |
| `wifi_ap_rows_build()` | 清空列表容器 → 按 `s_ap[]` 重建每行（行 = `ui_btn_raw` + 左 SSID label + 右信号 label），每行 `ui_focus_add(row)` 并挂 `LV_EVENT_CLICKED` |
| `wifi_ap_click_cb()` | BOOT 点中某行 → 记录 `s_sel_ssid` + 高亮选中行 + 往终端打日志（**只选中，不立即连接**） |
| `wifi_btn_*_cb()` | SCAN/CONN/DISC 三个按钮：打日志 → 调业务回调 → 刷新 UI 状态（CONN 先切 CONNECTING） |
| `wifi_on_key()` | ↑/↓ 手动 `lv_group_focus_next/prev()` 移动焦点，再用 `lv_obj_scroll_to_view()` 把焦点行滚进可视区（**LVGL 不会自动滚**：8.3 的 `lv_obj` 事件里只对 CHECKABLE 对象处理方向键） |
| `wifi_on_hide()` | 把页面内所有静态控件指针置 NULL |

### 9.4 演示数据

`ui_wifi_page_init()` 里塞了 4 条假 AP（`ALIENTEK_AP / FACTORY_2G / TESTBENCH_5G / GUEST_OPEN`），MAC 是用 `esp_read_mac(mac, ESP_MAC_WIFI_STA)` 读的真实值。接真实 WiFi 时把那段演示 `ui_wifi_ap_add()` 删掉即可。

---

## 10. 扩展槽页（`ui_ext.c`）

就是"新页面模板 + 扩展点演示"：两个 `SLOT A/B` 按钮，按 BOOT 触发后往终端打日志，用来验证 **UI ⇄ 业务** 接口是通的。这个页面 `on_key = NULL`，演示"不写 on_key 时 ↑/↓ 自动在焦点控件间移动"的默认行为。

---

## 11. 约束与调优

| 项目 | 现状 | 说明 / 调优 |
|---|---|---|
| LVGL 内存 | `CONFIG_LV_MEM_SIZE_KILOBYTES=32` | 三个页面约十几 KB。页面多了把 `menuconfig → LVGL → Memory` 调到 48KB；或继续调小 `TERM_MAX_LINES` |
| 字体 | 只编译了内建 `montserrat_14` | **不能显示中文**，界面文字全用 ASCII/`LV_SYMBOL_*`。要中文：`menuconfig → LVGL → Font usage` 里启用 CJK 字体（`CONFIG_LV_FONT_DEFAULT_SIMSUN_16_CJK`） |
| 颜色字节序 | `CONFIG_LV_COLOR_16_SWAP=y` | SPI 屏必须开，否则颜色错乱（`lv_port_disp.c` 里有 `#warning` 兜底） |
| 线程安全 | LVGL 非线程安全 | `ui_wifi_set_*` / `ui_terminal_printf()` 必须在 LVGL 任务里调；别的任务里要用 `lv_async_call()` 包一层 |
| 按键读取周期 | `LV_INDEV_DEF_READ_PERIOD=30ms` | 想更灵敏可调小，但 XL9555 是 I2C 读，别太频繁 |
| 焦点反馈 | 琥珀描边 | 由 `ui_style_btn_focused()` 提供；想更明显可加背景色/阴影 |

---

## 12. 后续接真实功能

1. **WiFi 落地**：写一个 `wifi_service.c`（`esp_wifi` + `esp_event`），初始化时 `ui_wifi_set_event_cb(scan_cb, connect_cb, disconnect_cb)`；事件回调里用 `lv_async_call()` 调 `ui_wifi_ap_add()/ui_wifi_set_state()` 刷新界面，并用 `ui_terminal_printf("WIFI", ...)` 打日志。
2. **终端命令行**：给终端页加"按键→字符"的输入映射（或用 `lv_keyboard`/`textarea`），BOOT 提交后解析命令。
3. **新功能页**：按第 6.3 节 3 步加页面（例如 ADC 曲线、LED 控制、RMT 遥控解码显示）。