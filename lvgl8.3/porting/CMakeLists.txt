# porting 组件：LVGL 与具体硬件的对接层
# INCLUDE_DIRS 用 "."，让组件目录(porting)本身成为头文件搜索路径，
# 这样工程里可以 #include "lv_port_disp.h"。
# REQUIRES lvgl  -> 才能 #include "lvgl.h" / "lvgl/lvgl.h"（lvgl 组件导出了这些路径）
# REQUIRES BSP   -> 才能 #include "lcd.h" 等（BSP 组件导出了 LCD 等目录）
idf_component_register(
    SRCS "lv_port_fs_template.c" "lv_port_disp.c" "lv_port_indev.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl BSP)
