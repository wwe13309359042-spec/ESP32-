/* U 盘模式：ESP32-S3 原生 USB(Type-C, GPIO19/20) 走 TinyUSB MSC,
 * 把 flash 的 storage 分区(FAT + wear leveling) 当 U 盘给手机/电脑。 */
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include "esp_log.h"
#include "esp_err.h"
#include "esp_partition.h"
#include "esp_vfs_fat.h"
#include "wear_levelling.h"
#include "driver/gpio.h"
#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "tinyusb_msc.h"
#include "usb_disk.h"

static const char *TAG = "USBDISK";
#define USB_EXIT_GPIO GPIO_NUM_0      /* BOOT 键，低有效 */
#define USB_MOUNT_PATH "/usb"

static wl_handle_t s_wl = WL_INVALID_HANDLE;
static tinyusb_msc_storage_handle_t s_storage = NULL;
static bool s_driver_ready = false;
static bool s_active = false;
static char s_err[64] = "";

static void set_err(const char *msg)
{
    strlcpy(s_err, msg, sizeof(s_err));
    ESP_LOGE(TAG, "%s", msg);
}

const char *usb_disk_last_error(void) { return s_err; }

bool usb_disk_active(void) { return s_active; }

static bool storage_mount_wl(void)
{
    if (s_wl != WL_INVALID_HANDLE) {
        return true;
    }
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                                           ESP_PARTITION_SUBTYPE_ANY, "storage");
    if (part == NULL) {
        set_err("找不到 storage 分区");
        return false;
    }
    esp_err_t err = wl_mount(part, &s_wl);
    if (err != ESP_OK) {
        snprintf(s_err, sizeof(s_err), "wl_mount 失败 %s", esp_err_to_name(err));
        ESP_LOGE(TAG, "%s", s_err);
        return false;
    }
    ESP_LOGI(TAG, "storage 分区已挂载, 扇区数=%u", (unsigned)wl_size(s_wl));
    return true;
}

bool usb_disk_enter(void)
{
    if (s_active) {
        return true;
    }
    s_err[0] = 0;
    if (!storage_mount_wl()) {
        return false;
    }

    if (!s_driver_ready) {
        tinyusb_msc_driver_config_t drv = { 0 };
        drv.user_flags.auto_mount_off = 0;
        drv.callback = NULL;
        drv.callback_arg = NULL;
        esp_err_t err = tinyusb_msc_install_driver(&drv);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            snprintf(s_err, sizeof(s_err), "MSC 驱动安装失败 %s", esp_err_to_name(err));
            ESP_LOGE(TAG, "%s", s_err);
            return false;
        }
        s_driver_ready = true;
    }

    if (s_storage == NULL) {
        tinyusb_msc_storage_config_t cfg = { 0 };
        cfg.medium.wl_handle = s_wl;
        cfg.fat_fs.base_path = (char *)USB_MOUNT_PATH;
        cfg.fat_fs.config.format_if_mount_failed = true;
        cfg.fat_fs.config.max_files = 4;
        cfg.fat_fs.config.allocation_unit_size = 4096;
        cfg.fat_fs.do_not_format = false;
        cfg.fat_fs.format_flags = 0;
        cfg.mount_point = TINYUSB_MSC_STORAGE_MOUNT_USB;
        esp_err_t err = tinyusb_msc_new_storage_spiflash(&cfg, &s_storage);
        if (err != ESP_OK) {
            snprintf(s_err, sizeof(s_err), "MSC 存储建立失败 %s", esp_err_to_name(err));
            ESP_LOGE(TAG, "%s", s_err);
            s_storage = NULL;
            return false;
        }
    }

    tinyusb_config_t tusb_cfg = TINYUSB_DEFAULT_CONFIG();
    esp_err_t err = tinyusb_driver_install(&tusb_cfg);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        snprintf(s_err, sizeof(s_err), "USB 启动失败 %s", esp_err_to_name(err));
        ESP_LOGE(TAG, "%s", s_err);
        return false;
    }

    /* 退出键：GPIO0 输入上拉 */
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << USB_EXIT_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);

    s_active = true;
    ESP_LOGI(TAG, "U 盘模式已开启");
    return true;
}

void usb_disk_exit(void)
{
    if (!s_active) {
        return;
    }
    tinyusb_driver_uninstall();
    s_active = false;
    ESP_LOGI(TAG, "U 盘模式已关闭");
}

void usb_disk_poll_exit(void)
{
    if (!s_active) {
        return;
    }
    static int low_cnt = 0;
    if (gpio_get_level(USB_EXIT_GPIO) == 0) {
        if (++low_cnt >= 3) {
            low_cnt = 0;
            usb_disk_exit();
        }
    } else {
        low_cnt = 0;
    }
}
