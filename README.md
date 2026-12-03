# ESP32-S3 边缘 AI 视觉安防与工业 HMI 终端

基于 **ESP32-S3（双核 + PSRAM）** 与 **ESP-IDF（FreeRTOS SMP）** 开发的智能视觉安防与人机交互终端，集成本地工业 HMI 界面、多端 WebSocket 实时视频监控、ESP-DL 端侧人形/人脸检测及 EMQX 云端 MQTTS 加密告警推送功能。

---

## 系统架构

```text
                       ┌─────────────────────────────────────────────┐
                       │             ESP32-S3 (双核 + PSRAM)          │
                       │                                             │
  ILI9341 (SPI DMA) ◀──┤  Core 1: LVGL 8.3 (P5) ◀── ui_event 队列    │
  XL9555 (I2C 按键) ──▶│          Camera 采集 (P4) ──▶ PSRAM 画布    │
  DVP 摄像头        ──▶│          HTTP/WebSocket (P4)                │
                       │          ESP-DL AI 推理 (P2, 350ms 抽帧)    │
                       │                                             │
                       │  Core 0: WiFi / lwIP 协议栈                 │
                       │          HTTP 天气任务 / MQTTS (TLS 8883)   │
                       └──────────┬──────────────────────┬───────────┘
                                  │ WebSocket (LAN)      │ MQTTS (TLS)
                                  ▼                      ▼
                     手机 / PC 浏览器（≤4 路并发）     EMQX 云平台
                     实时视频 + Canvas 叠框 + 控制     入侵告警推送
```

---

## 核心功能

* **工业级本地 HMI 交互（LVGL 8.3）**
  * 320×240 横屏显示（ILI9341，SPI DMA 双缓冲异步刷新 + 独立 DMA 回收任务）。
  * 基于 XL9555 I2C 扩展芯片的 5 按键非阻塞消抖输入与焦点组导航。
  * 模块化页面注册框架（切页销毁重建，整机 UI 内存池控制在 `32KB` 内），支持主页天气时钟、WiFi 扫描配网（带虚拟键盘）、摄像头实时预览及本地检测框叠加。
* **多端 WebSocket 实时视频推流**
  * 内置轻量级 HTTP + WebSocket 服务端，局域网打开 `http://<ESP32-IP>/` 即可观看，支持最多 **4 路客户端并发**、远程启停推流、AI 开关及一键抓拍。
  * **双模自适应采集**：本地预览时使用 RGB565 直拷 PSRAM 画布；仅网页观看时自动切换传感器为**硬件 JPEG 模式**（零 CPU 软编码）；无人观看时自动休眠。
  * 支持单客户端 `busy` 背压丢帧、PSRAM 帧缓冲分配与单客户端零拷贝移交，实测稳定 **20+ FPS**。
* **端侧 AI 检测与 MQTTS 云端告警**
  * 部署 ESP-DL `PedestrianDetect` + `HumanFaceDetect` 双轻量化模型，采用 16 字节对齐 PSRAM 缓冲与 350ms 抽帧异步推理，不阻塞推流与界面。
  * 检测框同步渲染至本地 LCD 画布及前端网页 `<canvas>`，并经 **MQTTS（Port 8883 + Root CA 校验）** 向 EMQX 云端推送带 5 秒冷却防刷屏的入侵告警。
* **双核 FreeRTOS SMP 调度与线程安全**
  * Core 0 负责 WiFi/lwIP 与网络拉取任务（通过 `xTaskNotifyGive` 事件驱动唤醒），Core 1 按优先级分层调度界面、摄像头、网络服务与 AI 任务。
  * 封装 `ui_event` 异步消息队列，统一在 LVGL 任务上下文中消费并刷新界面，保证跨任务调用安全。

---

## FreeRTOS 任务规划

| 任务名 | 运行核心 | 优先级 | 职责 |
|---|---|---|---|
| `disp_dma_done` | Core 1 | 6 | 回收 SPI DMA 事务并触发 `lv_disp_flush_ready` |
| `lvgl_task` | Core 1 | 5 | 消费 `ui_event` 队列、执行 `lv_task_handler` 刷新界面 |
| `camera_refresh_task` | Core 1 | 4 | 摄像头双模采集、本地画框与 WebSocket 推流投喂 |
| `httpd` | Core 1 | 4 | HTTP 网页下发、WebSocket 异步推流与指令接收 |
| `wifi_scan_task` | Core 0 | 3 | 获取 IP 后通过任务通知唤醒，周期拉取 HTTP 天气 |
| `ai_detect_task` | Core 1 | 2 | 低优先级异步执行 ESP-DL 人形+人脸双模型推理 |

---

## 目录结构

```text
ESP_Freertos/
├── BSP/                      # 板级外设驱动（SPI/I2C/LCD/CAMERA/XL9555/ADC/RMT 等）
├── lvgl8.3/                  # LVGL 8.3 源码与显示/按键移植层（porting/）
├── main/
│   ├── main.c                # 应用入口编排
│   ├── bsp_init/             # 板级与 LVGL 系统初始化（1ms esp_timer tick）
│   ├── task_app/             # FreeRTOS 多核任务创建与同步原语
│   ├── ui_app/               # 工业 HMI 框架、主题、主页、WiFi/键盘页、摄像头页、异步事件队列
│   ├── WIFI/                 # WiFi 扫描配网、WebSocket 视频推流、MQTTS 告警、HTTP 天气
│   └── ai_detect/            # ESP-DL 人形/人脸双模型异步推理与结果发布
├── partitions.csv            # Flash 分区表
├── sdkconfig.defaults        # 默认配置
└── UI_ARCHITECTURE.md        # LVGL HMI 框架与按键移植设计文档
```

---

## 编译与烧录

1. 开发环境：**ESP-IDF v5.x** + **VS Code (ESP-IDF 插件)**，目标芯片选择 `esp32s3`（需开启外部 PSRAM 及 `CONFIG_LV_COLOR_16_SWAP=y`）。
2. 在 `main/WIFI/wifi_mqtt.c` 中填入自己的 MQTT Broker 地址、用户名与密码。
3. 编译并烧录：
   ```bash
   idf.py set-target esp32s3
   idf.py build
   idf.py -p COMx flash monitor
   ```
4. 上电后在本地 LCD 通过按键进入 WiFi 页面完成配网，串口将打印局域网 IP，浏览器访问 `http://<ESP32-IP>/` 即可体验实时视频流与 AI 检测。

---

## 效果展示

> *(建议后续补充 2~3 张实物与界面截图放入 `docs/` 目录，例如：本地 LCD HMI 界面、网页端实时视频+AI 叠框界面)*
