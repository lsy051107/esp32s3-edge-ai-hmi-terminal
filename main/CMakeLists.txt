# main 组件：应用入口 + 应用层源码
# 目录划分：
#   .          应用入口 (main.c)
#   bsp_init/  板级与 LVGL 系统初始化
#   ui_app/    LVGL 界面
#   task_app/  FreeRTOS 任务
# 注：按键输入设备填在 LVGL 移植层 lvgl8.3/porting/lv_port_indev.c 的 keypad 段里
set(main_src_dirs
        "."
        "bsp_init"
        "ui_app"
        "task_app"
        "WIFI")

set(main_include_dirs
        "."
        "bsp_init"
        "ui_app"
        "task_app"
        "WIFI")

idf_component_register(
    SRC_DIRS     ${main_src_dirs}      # 需要编译的源文件目录
    INCLUDE_DIRS ${main_include_dirs}  # 头文件搜索路径
    REQUIRES     BSP lvgl porting esp_timer esp_wifi
                esp_netif
                nvs_flash
                lwip
                mqtt
)