#pragma once
#include <stdbool.h>

/* U 盘（USB MSC）模式：把 storage 分区以 FAT 形式暴露给手机/电脑。
 * 进入后由调用方冻结 LVGL 刷新，退出键使用 GPIO0（BOOT 键）。 */

bool usb_disk_enter(void);      /* 成功返回 true */
void usb_disk_exit(void);
bool usb_disk_active(void);
void usb_disk_poll_exit(void);  /* 主循环里轮询 BOOT 键，按下则退出 */
const char *usb_disk_last_error(void);
