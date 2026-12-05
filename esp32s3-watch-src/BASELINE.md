# ESP32-S3 手表固件 · 工程基线说明（接手维护用）

本文件只给硬件参数、软件版本、已有稳定模块、编译打包方法、已踩过的坑和代码规范。
**界面样式、页面布局、手势、滑动方式、交互流程不在本文规定范围，由使用方另行说明；接手方不要自行预设交互方案。**

---

## 1. 硬件实测参数（锁定，勿改）

- 板子：NICEMCU-S3_2.8IPS_V1.0，主控 ESP32-S3 N16R8（8MB Octal PSRAM，80MHz）
- 屏幕：ST7789P3，240×320，SPI2，SPI mode0，**26MHz**（40MHz 实测花屏，禁止提频）
  - SCK=GPIO12，MOSI=GPIO11，CS=GPIO10，DC=GPIO9，BL=GPIO45；RST 未接
  - `swap_xy(false)`、`mirror(false,false)`、`invert_color(true)`
  - RGB565 颜色转换唯一正确写法：`(c >> 8) | (c << 8)`，逐像素转换；**不要**改成 32 位批量交换（已随花屏版本一起回退）
- 触摸：CST816 / T6336G，I2C 地址 0x15，SDA=GPIO17，SCL=GPIO18，400kHz
  - 寄存器 0x02 连读 5 字节：`down=(d[0]&0x0f)>0`；`x=((d[1]&0x0f)<<8)|d[2]`；`y=((d[3]&0x0f)<<8)|d[4]`
- 电池：ADC1_CH0 = GPIO1，12dB 衰减，12bit，曲线拟合（curve fitting）校准
- 其他：WS2812=GPIO42，按键=GPIO0，TF 卡不通
- 分区表见 `partitions.csv`：nvs 0x9000 / otadata 0xF000 / phy 0x11000 / factory 0x20000(3MB) / ota_0 0x320000 / ota_1 0x620000 / storage 0x920000

## 2. 软件版本与组件

- ESP-IDF **v5.4.5**；LVGL 锁 **==9.2.2**（`main/idf_component.yml`）。LVGL 9.3+ 已删除 `lv_font_simsun_16_cjk`，不要升级 LVGL 版本。
- **单任务架构**：不创建独立 UI 任务，LVGL 在主循环里 `lv_timer_handler()`；主任务栈 32KB；LVGL 堆 64KB；颜色深度 16bit；刷新周期 10ms。
- `main/CMakeLists.txt` 的 REQUIRES：`esp_lcd driver esp_timer esp_wifi esp_netif esp_event nvs_flash spi_flash esp_psram lwip lvgl esp_adc`。
  **新增用到的 IDF 组件必须加进这个列表**，否则编译报 “component xxx is not in the requirements list”。

## 3. 工程文件清单

| 文件 | 职责 |
| --- | --- |
| `main/main.c` | 全部业务逻辑、UI、显示/触摸/ADC/WiFi 初始化 |
| `main/lv_font_cn12.c` | 12px 自建界面字库（非压缩，4bpp） |
| `main/lv_font_cn14.c` | 14px 自建字库，含完整 GB2312（中文 SSID、已保存列表用它） |
| `main/lv_font_cn16.c` | 16px 自建界面字库（非压缩，4bpp） |
| `main/dial_img.h` | 表盘装饰图 72×72 RGB565（`lv_image_dsc_t dial_img`） |
| `main/font7x12.h`、`main/font_cn16.h` | 旧遗留头文件，当前 `main.c` 未引用，可留可删 |
| `main/idf_component.yml` | LVGL 依赖版本 |
| `CMakeLists.txt` | 工程入口 |
| `main/CMakeLists.txt` | 组件注册、源码列表、编译告警选项 |
| `sdkconfig.defaults` | 关键 sdkconfig 项 |
| `partitions.csv` | 自定义分区表 |
| `build.sh` | 本地编译 + merge_bin 合并脚本 |
| `FONT_LICENSE_NOTO_CJK.txt` | Noto CJK 字体授权备忘 |

## 4. 已稳定模块（只调用，不要重写内部实现）

1. **WiFi**：开/关、扫描（2 秒预算、互斥防并发）、连接、NVS 持久化已保存网络（最多 8 组）、RSSI 读取、连接状态回调。事件回调里只置标志/复制数据，重连退避、NVS 保存、SNTP 启动、UI 状态更新都在主循环处理。
2. **密码键盘**：QWERTY，三模式（字母 / 数字 / 符号），圆形按键，横向滚动视口 + 边界回弹；保留大小写切换、数字、符号、空格、退格、清空、显示/隐藏、取消、连接。
3. **触摸滤波**：连采 3 次取平均；至少 2 个有效采样才算按下；过滤 240×320 外坐标；按钮用 `ext_click_area` 扩大热区补偿坐标偏差。
4. **电池采集**：ADC oneshot + 曲线拟合；分压系数 2.0 与 3.3V=0% / 4.2V=100% 是**假设值**，需万用表实测后校准；读不到合理电压返回 -1，界面显示 `--`，不允许乱跳。
5. **时间**：SNTP 联网校时；未同步时间显示占位符 `--:--`。
6. **显示链路**：同步 flush；双内部 DMA 缓冲（240×40×2 字节，**不放 PSRAM**）；PARTIAL 刷新模式；flush 完成后由信号量等待，再调 `lv_display_flush_ready()`。

## 5. 编译、打包、烧录

本地：

```bash
. $IDF_PATH/export.sh        # IDF v5.4.5
idf.py set-target esp32s3
idf.py build
```

合并固件（地址固定）：

```bash
python -m esptool --chip esp32s3 merge_bin -o merged_full.bin \
  --flash_mode dio --flash_freq 80m --flash_size 16MB \
  0x0  bootloader.bin \
  0x8000 partition-table.bin \
  0xf000 ota_data_initial.bin \
  0x20000 app.bin
```

烧录地址 **0x0**。

### GitHub Actions 打包注意事项

- 容器用 `espressif/idf:v5.4.5`。
- 编译选项保留 `-Wno-error=format`；报错先看 `main.c` 的 `error:` 行。
- 合并产物必须包含 bootloader、partition-table、ota_data_initial、app 四部分，偏移同上表，缺一不可。
- 源码包上传前确认：`main/CMakeLists.txt` 源码列表与实际 `.c` 文件一致；新增头文件被正确 include；不要把 `build/`、`.tgz` 临时包打进源码包。

## 6. 已证伪 / 禁止重试的坑

- **异步 flush**（flush 回调不阻塞 + ISR 里调 `lv_display_flush_ready` + `flush_wait_cb`）：实机整屏花屏（绿底紫块、文字叠影），已完整回退。保持“传完这一块再画下一块”的同步等待形态。
- **压缩位图字库**（`bitmap_format=1`）而 `LV_USE_FONT_COMPRESSED` 未开：取位图返回 NULL，画占位方框（豆腐块）。自建字库必须 `--no-compress`。
- **LVGL 独立 UI 任务**（48KB 栈）：实机卡死；必须单循环。
- 40MHz SPI、R/B 通道对调、色序 `(c>>5)|(c<<11)`、单缓冲整屏刷新：均已证伪，会花屏或异常。
- 解析 LVGL `unicode_list` 必须按 `range_start + delta` 处理。

## 7. 已知未决 / 待校准项

- 12px、16px 自建字库缺「忙」等少数字，目前靠 simsun 兜底，表现为字号略大、基线偏；补字需用 lv_font_conv 1.5.3 重建（`--size 12/14/16 --bpp 4 --no-compress --format lvgl`）。
- 电池分压比、满/空电压为假设值，需实测后改 `battery_percent()` 里的系数。
- 信号档位阈值：RSSI > -55 满格，> -65 三格，> -75 两格，> -85 一格。
- 固件体积大头：14px 全 GB2312 字库、simsun 备用字库、LVGL、WiFi/lwIP 协议栈；删 simsun 前必须先补齐所有用到的汉字。

## 8. 代码规范

- 每个独立页面封装独立创建函数，配套清理函数，避免 LVGL 内存泄漏。
- `lv_timer_t` 使用完毕必须删除，不允许定时器堆积残留。
- 优先局部刷新，避免无必要的整页重绘。
- 屏幕驱动、颜色转换、触摸读取底层代码不允许改动。
- 界面、手势、滑动、布局、交互由使用方另行说明；不要在代码里自行预设交互方案。
