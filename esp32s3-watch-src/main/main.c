/* NiceMCU-S3 Wi-Fi module - LVGL 9.2.2 migration
 * ESP-IDF 5.4.5 / ESP32-S3 N16R8 / ST7789P3 240x320 / CST816-T6336G
 * Driver parameters follow the supplied NiceMCU-S3 handoff specification.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_system.h"
#include "esp_partition.h"
#include "esp_heap_caps.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "driver/gpio.h"
#include "driver/spi_common.h"
#include "driver/i2c.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_panel_ops.h"
#include "esp_rom_sys.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "lvgl.h"
LV_FONT_DECLARE(lv_font_montserrat_40)
#include "dial_img.h"
#include "usb_disk.h"

LV_FONT_DECLARE(lv_font_cn12);
LV_FONT_DECLARE(lv_font_cn14);
LV_FONT_DECLARE(lv_font_cn16);

#define TAG "NICE_WIFI_LVGL"
#define LCD_W 240
#define LCD_H 320
#define PIN_SCK GPIO_NUM_12
#define PIN_MOSI GPIO_NUM_11
#define PIN_CS GPIO_NUM_10
#define PIN_DC GPIO_NUM_9
#define PIN_BL GPIO_NUM_45
#define TP_SDA GPIO_NUM_17
#define TP_SCL GPIO_NUM_18
#define TP_ADDR 0x15
#define DMA_LINES 40
#define MAX_APS 32
#define MAX_SAVED 8
#define KEY_MAX 63

typedef enum { PAGE_HOME=0, PAGE_APPS, PAGE_SETTINGS, PAGE_WIFI, PAGE_PASSWORD, PAGE_CONNECTING, PAGE_SAVED, PAGE_INFO, PAGE_CLOCK, PAGE_WEATHER, PAGE_WOODEN, PAGE_STORAGE, PAGE_ASSISTANT, PAGE_VIDEO, PAGE_GAME_STORE, PAGE_DIAL_STORE, PAGE_GAME_15P, PAGE_USB_DISK } page_t;
typedef struct { char ssid[33]; char pass[64]; } saved_network_t;
static esp_lcd_panel_handle_t panel;
static esp_lcd_panel_io_handle_t panel_io;
static SemaphoreHandle_t flush_sem;
static uint16_t *dma_buf[2];
static lv_display_t *display;
static lv_display_t *g_disp=NULL;
static lv_indev_t *touch_indev;
static lv_obj_t *root;
static volatile bool ui_dirty=true;
static bool usb_mode=false;          /* U 盘模式：LVGL 冻结，避免 flash 并发访问 */
static page_t page=PAGE_HOME, page_before_connect=PAGE_PASSWORD;
static void render(void);
/* 页面导航历史：记录真实进入路径，返回时回到来源页，而不是硬编码跳转。 */
#define NAV_STACK_MAX 12
static page_t nav_stack[NAV_STACK_MAX];
static uint8_t nav_depth=0;
static void nav_to(page_t target){
    if(target==page)return;
    if(nav_depth<NAV_STACK_MAX) nav_stack[nav_depth++]=page;
    else { memmove(nav_stack,nav_stack+1,(NAV_STACK_MAX-1)*sizeof(nav_stack[0])); nav_stack[NAV_STACK_MAX-1]=page; }
    page=target; render();
}
static page_t nav_pop_or(page_t fallback){
    if(nav_depth>0) return nav_stack[--nav_depth];
    return fallback;
}
static volatile bool wifi_enabled=false, wifi_connected=false, scanning=false;
static volatile bool wifi_driver_started=false;
static volatile bool scan_task_queued=false;
static volatile bool wifi_starting=false;
static bool show_password=false, connection_attempt_pending=false, auto_connecting=false;
static bool ignore_disconnect_once=false;
static char password[KEY_MAX+1]="", selected_ssid[33]="";
static wifi_ap_record_t aps[MAX_APS];
static uint16_t ap_count=0;
static int selected_ap=-1, wifi_scroll_px=0, saved_scroll_px=0, apps_scroll_px=0;
/* Keyboard: pages 0..2 lowercase/uppercase letters, 3 digits, 4..6 all ASCII punctuation. */
static int kb_mode=0, kb_shift=0;          /* 0=字母 1=数字 2=符号 */
static int kb_scroll_x=0;                 /* 键盘横向滚动位置记忆 */
static int swipe_start_x=-1, swipe_dx=0, swipe_last_paint=-1;   /* 左边缘侧滑返回 */
static int swipe_prev_dx=0, swipe_speed=0;                      /* 甩动速度 px/s */
static int64_t swipe_prev_t=0;
static bool swipe_moved=false;
static volatile bool wifi_stop_pending=false;
static lv_obj_t *page_layer=NULL;
static void slide_anim(int from,int to,int ms,bool exit_page);
static bool swipe_forward=false;
static lv_obj_t *ui_app_icon(lv_obj_t *parent,const char *txt,int action,int x,int y,uint32_t color);
static void g15_shuffle(void);
static bool g15_move(int idx);
static void ui_build_game15(void);
static void ui_build_usb_disk(void);
static void ui_password_sync(void);
static char kb_char(int idx);
static bool wifi_wait_stopped(TickType_t timeout_ticks);
static unsigned reconnect_tries=0;
static saved_network_t saved_networks[MAX_SAVED];
static uint8_t saved_count=0;
static char status_text[64]="无线网络已关闭", ip_text[24]="";

/* ---- 事件回调 -> 主循环 的中转变量(原包缺失,已补) ---- */
static volatile bool evt_sta_started=false;
static volatile bool evt_sta_stopped=false;
static volatile bool evt_sta_disconnected=false;
static volatile int  evt_disconnect_reason=0;
static volatile bool evt_got_ip=false;
static esp_netif_ip_info_t evt_ip_info;
static int64_t reconnect_due_us=0;
static int64_t mem_log_due_us=0;
static bool sntp_started=false;
static uint32_t wooden_fish_count=0;
static uint8_t clock_format_24h=1;
static int selected_timezone=0;
/* 时间显示设置持久化: 12/24 小时制与时区, 重启后保持 */
static void nvs_save_ui_settings(void){
    nvs_handle_t h;if(nvs_open("ui_cfg",NVS_READWRITE,&h)!=ESP_OK)return;
    nvs_set_u8(h,"h24",clock_format_24h?1:0);
    nvs_set_u8(h,"tz",(uint8_t)selected_timezone);
    nvs_commit(h);nvs_close(h);
}
static void nvs_load_ui_settings(void){
    nvs_handle_t h;if(nvs_open("ui_cfg",NVS_READONLY,&h)!=ESP_OK)return;
    uint8_t a=1,b=0;
    if(nvs_get_u8(h,"h24",&a)==ESP_OK)clock_format_24h=a?1:0;
    if(nvs_get_u8(h,"tz",&b)==ESP_OK)selected_timezone=(b<5)?b:0;
    nvs_close(h);
}

static void render(void);
static void wifi_process_events(void);
static void ui_refresh(void);
static void set_wifi(bool on);
static void start_scan_if_ready(void);
static void connect_selected(void);
static void connect_saved_network(int index);
static void delete_saved_network(int index);
static void go_back(void);
static void password_add(char ch);
static void password_backspace(void);
static bool touch_read(int *x,int *y,bool *down);

/* Required RGB565 byte-order conversion. Do not use channel swaps or 5-bit rotation. */
static inline uint16_t CV(uint16_t c){ return (uint16_t)((c>>8)|(c<<8)); }

static bool lcd_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *edata, void *ctx){
    (void)io;(void)edata;(void)ctx;
    BaseType_t hp=pdFALSE;
    if(flush_sem) xSemaphoreGiveFromISR(flush_sem,&hp);
    return hp==pdTRUE;
}
static void lvgl_flush_cb(lv_display_t *d,const lv_area_t *a,uint8_t *px_map){
    int w=a->x2-a->x1+1, h=a->y2-a->y1+1;
    (void)d;
    /* 两像素一组按32位交换高低半字, 迭代减半(与原逐像素CV等价) */
    uint16_t *pixels=(uint16_t *)px_map;
    for(int i=0;i<w*h;i++) pixels[i]=CV(pixels[i]);
    ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel,a->x1,a->y1,a->x2+1,a->y2+1,px_map));
    /* 必须等这一块真正传完再让LVGL复用缓冲, 否则DMA读的是被改写的内存 -> 整屏花屏 */
    if(xSemaphoreTake(flush_sem,pdMS_TO_TICKS(150))!=pdTRUE){
        ESP_LOGW(TAG,"flush wait timeout, force ready");
    }
    lv_display_flush_ready(d);
}
static void lvgl_tick_cb(void *arg){ (void)arg; lv_tick_inc(1); }

static void lcd_init_lvgl(void){
    gpio_config_t bl={.pin_bit_mask=1ULL<<PIN_BL,.mode=GPIO_MODE_OUTPUT};
    ESP_ERROR_CHECK(gpio_config(&bl)); gpio_set_level(PIN_BL,1);
    spi_bus_config_t bus={.mosi_io_num=PIN_MOSI,.miso_io_num=GPIO_NUM_NC,.sclk_io_num=PIN_SCK,
        .quadwp_io_num=GPIO_NUM_NC,.quadhd_io_num=GPIO_NUM_NC,.max_transfer_sz=LCD_W*DMA_LINES*2};
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST,&bus,SPI_DMA_CH_AUTO));
    esp_lcd_panel_io_spi_config_t io={.cs_gpio_num=PIN_CS,.dc_gpio_num=PIN_DC,.spi_mode=0,
        .pclk_hz=26*1000*1000,.trans_queue_depth=10,.lcd_cmd_bits=8,.lcd_param_bits=8};
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI2_HOST,&io,&panel_io));
    flush_sem=xSemaphoreCreateCounting(10,0);
    ESP_ERROR_CHECK(esp_lcd_panel_io_register_event_callbacks(panel_io,
        &(esp_lcd_panel_io_callbacks_t){.on_color_trans_done=lcd_done},NULL));
    esp_lcd_panel_dev_config_t pc={.reset_gpio_num=GPIO_NUM_NC,.rgb_ele_order=LCD_RGB_ELEMENT_ORDER_RGB,.bits_per_pixel=16};
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(panel_io,&pc,&panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel,true));
    ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(panel,false));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel,false,false));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel,true));

    lv_init();
    const esp_timer_create_args_t tick_args={.callback=lvgl_tick_cb,.name="lvgl_tick"};
    esp_timer_handle_t tick_timer=NULL;
    ESP_ERROR_CHECK(esp_timer_create(&tick_args,&tick_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(tick_timer,1000));
    display=lv_display_create(LCD_W,LCD_H);g_disp=display;
    /* 屏幕底色设为界面深色: 页面右移时露出的底层不再是白屏(必须在display创建之后) */
    lv_obj_set_style_bg_color(lv_screen_active(),lv_color_hex(0x071426),0);
    lv_obj_set_style_bg_opa(lv_screen_active(),LV_OPA_COVER,0);
    lv_obj_set_style_border_width(lv_screen_active(),0,0);
    lv_display_set_color_format(display,LV_COLOR_FORMAT_RGB565);
    lv_display_set_flush_cb(display,lvgl_flush_cb);
    dma_buf[0]=heap_caps_malloc(LCD_W*DMA_LINES*2,MALLOC_CAP_DMA|MALLOC_CAP_INTERNAL);
    dma_buf[1]=heap_caps_malloc(LCD_W*DMA_LINES*2,MALLOC_CAP_DMA|MALLOC_CAP_INTERNAL);
    if(!dma_buf[0]||!dma_buf[1]){ ESP_LOGE(TAG,"DMA buffer allocation failed"); abort(); }
    lv_display_set_buffers(display,dma_buf[0],dma_buf[1],LCD_W*DMA_LINES*2,LV_DISPLAY_RENDER_MODE_PARTIAL);
}

static void touch_init(void){
    i2c_config_t cfg={.mode=I2C_MODE_MASTER,.sda_io_num=TP_SDA,.sda_pullup_en=GPIO_PULLUP_ENABLE,
        .scl_io_num=TP_SCL,.scl_pullup_en=GPIO_PULLUP_ENABLE,.master.clk_speed=400000};
    ESP_ERROR_CHECK(i2c_param_config(I2C_NUM_0,&cfg));
    ESP_ERROR_CHECK(i2c_driver_install(I2C_NUM_0,I2C_MODE_MASTER,0,0,0));
}
static bool touch_raw(uint8_t *d){
    i2c_cmd_handle_t c=i2c_cmd_link_create();
    i2c_master_start(c); i2c_master_write_byte(c,(TP_ADDR<<1)|I2C_MASTER_WRITE,true);
    i2c_master_write_byte(c,0x02,true); i2c_master_start(c);
    i2c_master_write_byte(c,(TP_ADDR<<1)|I2C_MASTER_READ,true);
    i2c_master_read(c,d,4,I2C_MASTER_ACK); i2c_master_read_byte(c,d+4,I2C_MASTER_NACK); i2c_master_stop(c);
    esp_err_t e=i2c_master_cmd_begin(I2C_NUM_0,c,pdMS_TO_TICKS(20)); i2c_cmd_link_delete(c);
    return e==ESP_OK;
}
/* 连采3次取平均: 过滤触摸芯片刚接触时的抖动/0值, 解决"点得到/点不到" */
static bool touch_read(int *x,int *y,bool *down){
    uint8_t d[5]; int sx=0,sy=0,cnt=0;
    for(int i=0;i<3;i++){
        if(!touch_raw(d)){ if(i==0)return false; break; }
        bool dn=(d[0]&0x0f)>0;
        int xx=((d[1]&0x0f)<<8)|d[2], yy=((d[3]&0x0f)<<8)|d[4];
        if(dn&&xx>=0&&xx<LCD_W&&yy>=0&&yy<LCD_H){ sx+=xx; sy+=yy; cnt++; }
        esp_rom_delay_us(250);
    }
    if(cnt<2){ *down=false; return true; }   /* 至少2个有效采样才认为按下, 滤掉单帧毛刺 */
    *x=sx/cnt; *y=sy/cnt; *down=true; return true;
}
static void anim_x_cb(void *var,int32_t v){ lv_obj_set_x((lv_obj_t*)var,v); }
static void anim_exit_done_cb(lv_anim_t *a){
    (void)a;
    if(page_layer) lv_obj_set_x(page_layer,0);
    if(swipe_forward){swipe_forward=false;nav_to(PAGE_APPS);return;}
    go_back();
}
static void slide_anim(int from,int to,int ms,bool exit_page){
    if(!page_layer)return;
    lv_anim_t a; lv_anim_init(&a);
    lv_anim_set_var(&a,page_layer);
    lv_anim_set_exec_cb(&a,anim_x_cb);
    lv_anim_set_values(&a,from,to);
    lv_anim_set_duration(&a,ms);
    lv_anim_set_path_cb(&a,lv_anim_path_ease_out);
    if(exit_page) lv_anim_set_completed_cb(&a,anim_exit_done_cb);
    lv_anim_start(&a);
}
static void touch_read_cb(lv_indev_t *indev,lv_indev_data_t *data){
    int x=0,y=0; bool down=false;
    if(!touch_read(&x,&y,&down)){ data->state=LV_INDEV_STATE_RELEASED; return; }
    if(!down){
        data->state=LV_INDEV_STATE_RELEASED;
        if(swipe_start_x>=0){
            int dx=swipe_dx;
            bool flick_r=(dx>=20 && swipe_speed>=250);
            bool flick_l=(dx<=-20 && swipe_speed<=-250);
            if(page==PAGE_HOME){
                /* 表盘: 手指从右往左推(dx<0) 进应用, 过 1/4 屏宽或快速甩就翻 */
                if(swipe_moved && (dx<=-(LCD_W/4) || flick_l)){
                    swipe_forward=true;slide_anim(dx,-LCD_W,110,true);
                } else if(swipe_moved) slide_anim(dx,0,100,false);
            } else {
                if(swipe_moved && (dx>=LCD_W/4 || flick_r)) slide_anim(dx,LCD_W,110,true);
                else if(swipe_moved) slide_anim(dx,0,100,false);
            }
            swipe_start_x=-1; swipe_dx=0; swipe_moved=false; swipe_last_paint=-1;
            swipe_prev_t=0; swipe_speed=0;
        }
        return;
    }
    data->point.x=x; data->point.y=y; data->state=LV_INDEV_STATE_PRESSED;
    /* 只在页面最左 16px 起手才认为是侧滑, 不影响页面内按钮点击 */
    /* 密码页中下部是键盘, 从那里起手应交给键盘横向拖动, 不算侧滑 */
    bool in_kb_area=(page==PAGE_PASSWORD && y>=108);
    if((page==PAGE_HOME || (page!=PAGE_HOME && x<=16 && !in_kb_area)) && swipe_start_x<0){
        swipe_start_x=x; swipe_prev_dx=0; swipe_prev_t=0; swipe_speed=0;
    }
    if(swipe_start_x>=0){
        int dx=x-swipe_start_x;
        if(abs(dx)>12) swipe_moved=true;
        if(swipe_moved){
            if(page==PAGE_HOME){ if(dx<-LCD_W)dx=-LCD_W; if(dx>LCD_W)dx=LCD_W; }
            else { if(dx<0)dx=0; if(dx>LCD_W)dx=LCD_W; }
            swipe_dx=dx;
            int64_t now_us=esp_timer_get_time();
            if(swipe_prev_t>0 && now_us>swipe_prev_t){
                int sp=(int)(((int64_t)(dx-swipe_prev_dx)*1000000LL)/(now_us-swipe_prev_t));
                swipe_speed=sp;   /* 带方向: 负数=向左推 */
            }
            swipe_prev_dx=dx; swipe_prev_t=now_us;
            /* 6px量化: 每次位移都会整屏重绘, 太碎反而更卡 */
            if(swipe_last_paint<0 || abs(dx-swipe_last_paint)>=6 || dx==0 || abs(dx)>=LCD_W){
                swipe_last_paint=dx;
                if(page_layer) lv_obj_set_x(page_layer,dx);
            }
            lv_indev_wait_release(indev);
        }

    }
}
static void touch_register_lvgl(void){
    touch_indev=lv_indev_create(); lv_indev_set_type(touch_indev,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(touch_indev,touch_read_cb);
}

/* ----------------------------- LVGL UI -------------------------------- */
#define UI_BG 0x071426
#define UI_PANEL 0x10263D
#define UI_PANEL2 0x183651
#define UI_TEXT 0xF4F8FF
#define UI_MUTED 0x9BB0C5
#define UI_CYAN 0x39D8F2
#define UI_GREEN 0x39D98A
#define UI_RED 0xFF806F
static lv_obj_t *ui_status_label,*ui_password_ta,*ui_show_lbl,*ui_clock_lbl;
static lv_obj_t *ui_sig_bars[4]={0};
static lv_obj_t *ui_date_lbl=NULL;
static lv_font_t ui_font_12,ui_font_14,ui_font_16;
static void ui_fonts_init(void){
    /* 中文字库直接做主字体(含ASCII), 不再依赖fmt级fallback; 仍挂 simsun 兜底 */
    /* 12/16 只带界面用到的字, 缺字按 14 号全字库兜底, 不会再出方框 */
    ui_font_12=lv_font_cn12;ui_font_12.fallback=&lv_font_cn14;
    ui_font_14=lv_font_cn14;ui_font_14.fallback=&lv_font_simsun_16_cjk;
    ui_font_16=lv_font_cn16;ui_font_16.fallback=&lv_font_cn14;
}
static lv_obj_t *ui_make_label(lv_obj_t *parent,const char *txt,int size,uint32_t color){
    lv_obj_t *l=lv_label_create(parent); lv_label_set_text(l,txt);
    const lv_font_t *font=size>=16?&ui_font_16:(size<=12?&ui_font_12:&ui_font_14);
    lv_obj_set_style_text_font(l,font,0);
    lv_obj_set_style_text_color(l,lv_color_hex(color),0); lv_label_set_long_mode(l,LV_LABEL_LONG_DOT); return l;
}
static void ui_style_button(lv_obj_t *b,uint32_t color){
    lv_obj_set_style_bg_color(b,lv_color_hex(color),0);
    lv_obj_set_style_bg_grad_color(b,lv_color_hex(UI_PANEL2),0);
    lv_obj_set_style_bg_grad_dir(b,LV_GRAD_DIR_VER,0);
    lv_obj_set_style_bg_opa(b,LV_OPA_COVER,0);
    lv_obj_set_style_radius(b,11,0);
    lv_obj_set_style_border_width(b,1,0);
    lv_obj_set_style_border_color(b,lv_color_hex(0x2D5977),0);
    lv_obj_set_style_border_opa(b,LV_OPA_70,0);
    lv_obj_set_style_shadow_width(b,3,0);
    lv_obj_set_style_shadow_color(b,lv_color_hex(0x000000),0);
    lv_obj_set_style_shadow_opa(b,LV_OPA_30,0);
    lv_obj_set_style_text_color(b,lv_color_hex(UI_TEXT),0);
    lv_obj_set_style_pad_all(b,5,0);
    lv_obj_set_style_bg_color(b,lv_color_hex(0x24516E),LV_STATE_PRESSED);
    lv_obj_set_style_border_color(b,lv_color_hex(UI_CYAN),LV_STATE_PRESSED);
}
typedef enum { ACT_BACK,ACT_WIFI_TOGGLE,ACT_SAVED,ACT_SCAN,ACT_APP_BASE=90,ACT_AP_BASE=100,ACT_SAVED_CONNECT_BASE=200,
    ACT_SAVED_DELETE_BASE=300,ACT_KEY_BASE=400,ACT_SHIFT=500,ACT_SYMBOLS,ACT_NUMBERS,ACT_SPACE,ACT_BACKSPACE,
    ACT_CLEAR,ACT_SHOW,ACT_CANCEL,ACT_CONNECT,ACT_KEYPAGE_LEFT,ACT_KEYPAGE_RIGHT,ACT_CONNECT_CANCEL,ACT_SET_BASE=600,
    ACT_GAME_OPEN=700,ACT_GAME_CELL=710,ACT_GAME_SHUFFLE=720,ACT_GAME_BACK=730,ACT_USB_START=740 } ui_action_t;
static void ui_event_cb(lv_event_t *e){
    int action=(int)(intptr_t)lv_event_get_user_data(e);
    if(action==ACT_BACK){go_back();return;}
    if(action==ACT_USB_START){
        if(usb_disk_enter()){
            page=PAGE_USB_DISK;
            ui_build_usb_disk();     /* 先把"已开启"页面画出来 */
            lv_refr_now(NULL);       /* 立即刷一帧，之后冻结 LVGL 才不是旧画面 */
            usb_mode=true;
        }else{
            render();                /* 失败时重绘，页面显示错误原因 */
        }
        return;
    }
    if(action==ACT_GAME_OPEN){g15_shuffle();nav_to(PAGE_GAME_15P);return;}
    if(action==ACT_GAME_BACK){go_back();return;}
    if(action==ACT_GAME_SHUFFLE){g15_shuffle();render();return;}
    if(action>=ACT_GAME_CELL&&action<ACT_GAME_CELL+9){if(g15_move(action-ACT_GAME_CELL))render();return;}
    if(action==ACT_WIFI_TOGGLE){set_wifi(!wifi_enabled);return;}
    if(action==ACT_SAVED){saved_scroll_px=0;nav_to(PAGE_SAVED);return;}
    if(action==ACT_SCAN){start_scan_if_ready();return;}
    if(action==ACT_SET_BASE+10){wooden_fish_count++;render();return;}
    if(action==ACT_SET_BASE+11){clock_format_24h=!clock_format_24h;nvs_save_ui_settings();render();return;}
    if(action==ACT_SET_BASE+12){selected_timezone=(selected_timezone+1)%5;nvs_save_ui_settings();render();return;}
    if(action>=ACT_APP_BASE&&action<ACT_APP_BASE+8){
        int i=action-ACT_APP_BASE;
        if(i==0){nav_to(PAGE_SETTINGS);}
        else if(i==1){saved_scroll_px=0;nav_to(PAGE_SAVED);}
        else if(i==2){nav_to(PAGE_INFO);}
        else if(i==3){nav_to(PAGE_WIFI);}
        else if(i==4){nav_to(PAGE_CLOCK);}
        else if(i==5){nav_to(PAGE_WEATHER);}
        else if(i==6){nav_to(PAGE_WOODEN);}
        else if(i==7){nav_to(PAGE_STORAGE);}
        return;
    }
    if(action==ACT_APP_BASE+8){nav_to(PAGE_ASSISTANT);return;}
    if(action==ACT_APP_BASE+9){nav_to(PAGE_VIDEO);return;}
    if(action==ACT_SET_BASE+20){nav_to(PAGE_GAME_STORE);return;}
    if(action==ACT_SET_BASE+21){nav_to(PAGE_DIAL_STORE);return;}
    if(action==ACT_SET_BASE+22){nav_to(PAGE_USB_DISK);return;}
    if(action==ACT_SET_BASE+3){nav_to(PAGE_CLOCK);return;}
    if(action==ACT_SET_BASE+4){nav_to(PAGE_STORAGE);return;}
    if(action==ACT_SET_BASE+5){nav_to(PAGE_WEATHER);return;}
    if(action>=ACT_SET_BASE&&action<ACT_SET_BASE+8){
        int i=action-ACT_SET_BASE;
        if(i==0){nav_to(PAGE_WIFI);}
        else if(i==1){saved_scroll_px=0;nav_to(PAGE_SAVED);}
        else if(i==2){nav_to(PAGE_INFO);}
        return;
    }
    if(action>=ACT_AP_BASE&&action<ACT_SAVED_CONNECT_BASE){int i=action-ACT_AP_BASE;if(i>=0&&i<ap_count){selected_ap=i;strlcpy(selected_ssid,(char*)aps[i].ssid,sizeof(selected_ssid));password[0]=0;kb_mode=0;kb_shift=0;show_password=false;nav_to(PAGE_PASSWORD);}return;}
    if(action>=ACT_SAVED_CONNECT_BASE&&action<ACT_SAVED_DELETE_BASE){connect_saved_network(action-ACT_SAVED_CONNECT_BASE);return;}
    if(action>=ACT_SAVED_DELETE_BASE&&action<ACT_KEY_BASE){delete_saved_network(action-ACT_SAVED_DELETE_BASE);return;}
    if(action>=ACT_KEY_BASE&&action<ACT_SHIFT){
        char ch=kb_char(action-ACT_KEY_BASE);
        if(ch) password_add(ch);
        if(page==PAGE_PASSWORD){ui_password_sync();return;}
        render();return;
    }
    /* 编辑类动作: 密码页只刷输入框, 别的页面才重建 */
    if(page==PAGE_PASSWORD && (action==ACT_SPACE||action==ACT_BACKSPACE||action==ACT_CLEAR||action==ACT_SHOW)){
        if(action==ACT_SPACE)password_add(' ');
        else if(action==ACT_BACKSPACE)password_backspace();
        else if(action==ACT_CLEAR)password[0]=0;
        else show_password=!show_password;
        ui_password_sync();return;
    }
    switch(action){
        case ACT_SHIFT:if(kb_mode!=0){kb_mode=0;kb_shift=0;}else kb_shift=!kb_shift;break;
        case ACT_SYMBOLS:kb_mode=2;break;
        case ACT_NUMBERS:kb_mode=1;break;
        case ACT_SPACE:password_add(' ');break;
        case ACT_BACKSPACE:password_backspace();break;
        case ACT_CLEAR:password[0]=0;break;
        case ACT_SHOW:show_password=!show_password;break;
        case ACT_CANCEL:page=nav_pop_or(PAGE_WIFI);break;
        case ACT_CONNECT:connect_selected();break;
        case ACT_KEYPAGE_LEFT:break;
        case ACT_KEYPAGE_RIGHT:break;
        case ACT_CONNECT_CANCEL:auto_connecting=false;connection_attempt_pending=false;reconnect_due_us=0;ignore_disconnect_once=true;esp_wifi_disconnect();page=page_before_connect;break;
        default:break;
    }
    render();
}
static lv_obj_t *ui_button(lv_obj_t *parent,const char *txt,int action,int width,int height,uint32_t color){
    lv_obj_t *b=lv_btn_create(parent); lv_obj_set_size(b,width,height); ui_style_button(b,color);
    lv_obj_set_ext_click_area(b,2);   /* 热区微扩, 不侵占相邻按钮 */
    lv_obj_add_event_cb(b,ui_event_cb,LV_EVENT_CLICKED,(void*)(intptr_t)action);
    lv_obj_t *l=lv_label_create(b);lv_label_set_text(l,txt);lv_obj_center(l);lv_obj_set_style_text_font(l,&ui_font_14,0);return b;
}
/* 页面底板: 建一次page_layer, 之后每次清空重建内容 */
static void ui_page_begin(void){
    if(!page_layer){
        page_layer=lv_obj_create(lv_screen_active());
        lv_obj_set_size(page_layer,LCD_W,LCD_H);
        lv_obj_set_pos(page_layer,0,0);
        lv_obj_set_style_pad_all(page_layer,0,0);
        lv_obj_set_style_border_width(page_layer,0,0);
        lv_obj_set_style_radius(page_layer,0,0);
        lv_obj_clear_flag(page_layer,LV_OBJ_FLAG_SCROLLABLE);
    }
    lv_obj_set_x(page_layer,0);
    /* 页面重建前清空旧对象句柄，避免定时刷新访问已销毁的 LVGL 对象。 */
    ui_clock_lbl=NULL;ui_date_lbl=NULL;ui_status_label=NULL;
    root=page_layer;lv_obj_clean(root);
    lv_obj_set_style_bg_color(root,lv_color_hex(UI_BG),0);
    lv_obj_set_style_bg_opa(root,LV_OPA_COVER,0);
    lv_obj_set_style_bg_grad_dir(root,LV_GRAD_DIR_NONE,0);
}
static void ui_base(const char *title){
    ui_page_begin();
    lv_obj_t *bar=lv_obj_create(root);lv_obj_set_size(bar,240,42);lv_obj_align(bar,LV_ALIGN_TOP_MID,0,0);
    lv_obj_set_style_bg_opa(bar,LV_OPA_TRANSP,0);lv_obj_set_style_border_width(bar,0,0);
    lv_obj_set_style_pad_all(bar,7,0);
    lv_obj_t *t=ui_make_label(bar,title,16,UI_TEXT);lv_obj_align(t,LV_ALIGN_LEFT_MID,5,0);
    if(page!=PAGE_HOME){lv_obj_t *back=ui_button(bar,"‹",ACT_BACK,34,28,UI_PANEL2);lv_obj_align(back,LV_ALIGN_RIGHT_MID,0,0);
        lv_obj_set_ext_click_area(back,10);}   /* 小箭头热区放大到44x48 */
    lv_obj_t *accent=lv_obj_create(root);lv_obj_set_size(accent,216,2);lv_obj_align(accent,LV_ALIGN_TOP_MID,0,42);
    lv_obj_set_style_bg_color(accent,lv_color_hex(UI_CYAN),0);lv_obj_set_style_bg_opa(accent,LV_OPA_COVER,0);
    lv_obj_set_style_border_width(accent,0,0);lv_obj_set_style_radius(accent,LV_RADIUS_CIRCLE,0);
}
static void ui_setting_row(lv_obj_t *parent,const char *text,int action,int y){
    lv_obj_t *b=lv_btn_create(parent);lv_obj_set_size(b,216,50);ui_style_button(b,UI_PANEL);
    lv_obj_align(b,LV_ALIGN_TOP_MID,0,y);
    lv_obj_add_event_cb(b,ui_event_cb,LV_EVENT_CLICKED,(void*)(intptr_t)action);
    lv_obj_t *l=ui_make_label(b,text,16,UI_TEXT);lv_obj_align(l,LV_ALIGN_LEFT_MID,14,0);
    lv_obj_t *a=ui_make_label(b,"›",16,UI_CYAN);lv_obj_align(a,LV_ALIGN_RIGHT_MID,-12,0);
}
static void ui_apps_scroll_cb(lv_event_t *e){
    lv_obj_t *o=lv_event_get_target(e);
    if(o) apps_scroll_px=(int)lv_obj_get_scroll_y(o);
}
static void ui_build_apps(void){
    ui_base("应用");
    lv_obj_t *list=lv_obj_create(root);lv_obj_set_size(list,240,270);lv_obj_align(list,LV_ALIGN_TOP_MID,0,48);
    lv_obj_set_style_bg_opa(list,LV_OPA_TRANSP,0);lv_obj_set_style_border_width(list,0,0);lv_obj_set_style_pad_all(list,0,0);
    lv_obj_set_scroll_dir(list,LV_DIR_VER);lv_obj_set_scrollbar_mode(list,LV_SCROLLBAR_MODE_AUTO);
    lv_obj_add_event_cb(list,ui_apps_scroll_cb,LV_EVENT_SCROLL,NULL);
    ui_app_icon(list,"设置",ACT_APP_BASE+0,16,4,0x1B5E7A);
    ui_app_icon(list,"Wi-Fi",ACT_APP_BASE+3,128,4,0x1F4E6B);
    ui_app_icon(list,"时钟",ACT_APP_BASE+4,16,112,0x345A9A);
    ui_app_icon(list,"天气",ACT_APP_BASE+5,128,112,0x287A9C);
    ui_app_icon(list,"木鱼",ACT_APP_BASE+6,16,220,0x8A6335);
    ui_app_icon(list,"空间管理",ACT_APP_BASE+7,128,220,0x286B59);
    ui_app_icon(list,"AI 助手",ACT_APP_BASE+8,16,328,0x514B91);
    ui_app_icon(list,"视频",ACT_APP_BASE+9,128,328,0x8B4257);
    ui_app_icon(list,"游戏商店",ACT_SET_BASE+20,16,436,0x6A5A32);
    ui_app_icon(list,"表盘商店",ACT_SET_BASE+21,128,436,0x356D80);
    ui_app_icon(list,"文件仓库",ACT_SET_BASE+22,16,544,0x2F6E4E);
    /* 从子页返回时保持原来的滚动位置, 不要跳回顶部 */
    lv_obj_update_layout(list);
    if(apps_scroll_px>0)lv_obj_scroll_to_y(list,apps_scroll_px,LV_ANIM_OFF);
}
static void ui_build_settings(void){
    ui_base("设置");
    ui_setting_row(root,"Wi-Fi 设置",ACT_SET_BASE+0,54);
    ui_setting_row(root,"已保存的网络",ACT_SET_BASE+1,110);
    ui_setting_row(root,"关于本机",ACT_SET_BASE+2,166);
    ui_setting_row(root,"时间设置",ACT_SET_BASE+3,222);
}
static void ui_list_scroll_cb_wifi(lv_event_t *e){
    lv_obj_t *o=lv_event_get_target(e);
    if(o) wifi_scroll_px=(int)lv_obj_get_scroll_y(o);
}
static void ui_list_scroll_cb_saved(lv_event_t *e){
    lv_obj_t *o=lv_event_get_target(e);
    if(o) saved_scroll_px=(int)lv_obj_get_scroll_y(o);
}
static void ui_build_wifi(void){
    ui_base("Wi-Fi 网络");
    lv_obj_t *toggle=ui_button(root,wifi_enabled?"Wi-Fi 已开启":"Wi-Fi 已关闭",ACT_WIFI_TOGGLE,216,42,wifi_enabled?0x14523F:UI_PANEL);
    lv_obj_align(toggle,LV_ALIGN_TOP_MID,0,48);
    lv_obj_t *status_card=lv_obj_create(root);lv_obj_set_size(status_card,220,46);lv_obj_align(status_card,LV_ALIGN_TOP_MID,0,96);
    lv_obj_set_style_bg_color(status_card,lv_color_hex(UI_PANEL),0);lv_obj_set_style_bg_opa(status_card,LV_OPA_COVER,0);
    lv_obj_set_style_border_color(status_card,lv_color_hex(0x244762),0);lv_obj_set_style_border_width(status_card,1,0);
    lv_obj_set_style_radius(status_card,12,0);lv_obj_set_style_pad_all(status_card,5,0);
    ui_status_label=ui_make_label(status_card,status_text,14,wifi_connected?UI_GREEN:UI_MUTED);
    lv_obj_set_width(ui_status_label,202);lv_obj_align(ui_status_label,LV_ALIGN_TOP_LEFT,4,2);
    if(wifi_connected){lv_obj_t *ip=ui_make_label(status_card,ip_text,12,UI_CYAN);lv_obj_align(ip,LV_ALIGN_BOTTOM_LEFT,4,0);}
    lv_obj_t *scan=ui_button(root,scanning?"正在扫描…":"扫描附近网络",ACT_SCAN,216,30,UI_PANEL2);
    lv_obj_align(scan,LV_ALIGN_TOP_MID,0,148);
    lv_obj_t *list=lv_obj_create(root);lv_obj_set_size(list,220,126);lv_obj_align(list,LV_ALIGN_TOP_MID,0,184);
    lv_obj_set_style_bg_color(list,lv_color_hex(UI_PANEL),0);lv_obj_set_style_bg_opa(list,LV_OPA_COVER,0);
    lv_obj_set_style_border_color(list,lv_color_hex(0x244762),0);lv_obj_set_style_border_width(list,1,0);
    lv_obj_set_style_radius(list,12,0);lv_obj_set_style_pad_all(list,5,0);
    lv_obj_set_flex_flow(list,LV_FLEX_FLOW_COLUMN);lv_obj_set_style_pad_row(list,5,0);
    lv_obj_set_scrollbar_mode(list,LV_SCROLLBAR_MODE_AUTO);
    lv_obj_add_event_cb(list,ui_list_scroll_cb_wifi,LV_EVENT_SCROLL,NULL);
    if(!wifi_enabled){ui_make_label(list,"开启 Wi-Fi 后扫描附近网络",14,UI_MUTED);return;}
    for(int i=0;i<ap_count;i++){
        char label[64];snprintf(label,sizeof(label),"%s   %d dBm",(char*)aps[i].ssid,aps[i].rssi);
        ui_button(list,label,ACT_AP_BASE+i,204,32,UI_PANEL2);
    }
    if(ap_count==0&&!scanning)ui_make_label(list,"未发现网络",14,UI_MUTED);
    lv_obj_update_layout(list);
    if(wifi_scroll_px>0)lv_obj_scroll_to_y(list,wifi_scroll_px,LV_ANIM_OFF);
}
static void ui_build_saved(void){
    ui_base("已保存的网络");char count[32];snprintf(count,sizeof(count),"已保存 %u 个网络",(unsigned)saved_count);lv_obj_t *c=ui_make_label(root,count,14,UI_MUTED);lv_obj_align(c,LV_ALIGN_TOP_LEFT,12,48);
    lv_obj_t *list=lv_obj_create(root);lv_obj_set_size(list,220,246);lv_obj_align(list,LV_ALIGN_TOP_MID,0,70);lv_obj_set_style_bg_color(list,lv_color_hex(UI_PANEL),0);lv_obj_set_style_bg_opa(list,LV_OPA_COVER,0);lv_obj_set_style_border_color(list,lv_color_hex(0x244762),0);lv_obj_set_style_border_width(list,1,0);lv_obj_set_style_radius(list,12,0);lv_obj_set_style_pad_all(list,5,0);lv_obj_set_style_pad_row(list,6,0);lv_obj_set_flex_flow(list,LV_FLEX_FLOW_COLUMN);lv_obj_set_scrollbar_mode(list,LV_SCROLLBAR_MODE_AUTO);
    lv_obj_add_event_cb(list,ui_list_scroll_cb_saved,LV_EVENT_SCROLL,NULL);
    for(int i=0;i<saved_count;i++){lv_obj_t *row=lv_obj_create(list);lv_obj_set_size(row,204,52);lv_obj_set_style_bg_color(row,lv_color_hex(UI_PANEL),0);lv_obj_set_style_radius(row,8,0);lv_obj_set_style_pad_all(row,3,0);lv_obj_set_flex_flow(row,LV_FLEX_FLOW_ROW);lv_obj_set_flex_align(row,LV_FLEX_ALIGN_SPACE_BETWEEN,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);ui_button(row,saved_networks[i].ssid,ACT_SAVED_CONNECT_BASE+i,118,34,UI_PANEL2);ui_button(row,"删除",ACT_SAVED_DELETE_BASE+i,62,34,0x57343B);}
    if(saved_count==0)ui_make_label(list,"暂时没有已保存的网络",14,UI_MUTED);
    lv_obj_update_layout(list);
    if(saved_scroll_px>0)lv_obj_scroll_to_y(list,saved_scroll_px,LV_ANIM_OFF);
}
/* 只更新输入框和显示/隐藏文字, 不重建整页(整页重建一次约50ms, 打字才不卡) */
static void ui_password_sync(void){
    if(page!=PAGE_PASSWORD || !ui_password_ta) return;
    lv_textarea_set_password_mode(ui_password_ta,!show_password);
    lv_textarea_set_text(ui_password_ta,password);
    if(ui_show_lbl) lv_label_set_text(ui_show_lbl,show_password?"隐藏":"显示");
}
static void ui_kb_scroll_cb(lv_event_t *e){
    lv_obj_t *o=lv_event_get_target(e);
    if(o) kb_scroll_x=(int)lv_obj_get_scroll_x(o);
}
/* ---- 键盘布局表: 0=字母(26键QWERTY) 1=数字 2=符号 ---- */
static const char *kb_rows[3][3]={
    {"qwertyuiop","asdfghjkl","zxcvbnm"},
    {"1234567890","!@#$%^&*()",".,?-+:/;<>"},
    {"!\"#$%&'()*","+,-./:;<=>?","@[\\]^_`{|}~"}
};
static char kb_char(int idx){
    int row=idx/10, col=idx%10;
    if(row<0||row>2)return 0;
    const char *r=kb_rows[kb_mode][row];
    if(!r||col>=(int)strlen(r))return 0;
    char ch=r[col];
    if(kb_mode==0&&kb_shift&&ch>='a'&&ch<='z')ch=(char)(ch-32);
    return ch;
}
static void ui_build_password(void){
    ui_base("输入 Wi-Fi 密码");
    lv_obj_t *ssid=ui_make_label(root,selected_ssid,14,UI_CYAN);
    lv_obj_set_width(ssid,130);lv_obj_align(ssid,LV_ALIGN_TOP_LEFT,10,44);

    ui_password_ta=lv_textarea_create(root);
    lv_obj_set_size(ui_password_ta,168,38);lv_obj_align(ui_password_ta,LV_ALIGN_TOP_LEFT,8,66);
    lv_textarea_set_one_line(ui_password_ta,true);
    lv_textarea_set_password_mode(ui_password_ta,!show_password);
    lv_textarea_set_text(ui_password_ta,password);
    lv_obj_set_style_bg_color(ui_password_ta,lv_color_hex(UI_PANEL),0);
    lv_obj_set_style_text_color(ui_password_ta,lv_color_hex(UI_TEXT),0);
    lv_obj_set_style_text_font(ui_password_ta,&ui_font_14,0);
    lv_obj_set_style_border_color(ui_password_ta,lv_color_hex(UI_CYAN),0);
    lv_obj_set_style_border_width(ui_password_ta,1,0);
    lv_obj_set_style_radius(ui_password_ta,10,0);
    lv_obj_set_style_pad_hor(ui_password_ta,8,0);
    /* 连接结果放在 SSID 行右端, 不再挤占键盘竖向空间(键盘回到 108 起, 不压功能键) */
    lv_obj_t *pw_status=ui_make_label(root,status_text,10,wifi_connected?UI_GREEN:UI_MUTED);
    lv_obj_set_width(pw_status,88);lv_label_set_long_mode(pw_status,LV_LABEL_LONG_DOT);
    lv_obj_align(pw_status,LV_ALIGN_TOP_RIGHT,-10,45);

    lv_obj_t *show_btn=ui_button(root,show_password?"隐藏":"显示",ACT_SHOW,56,38,UI_PANEL2);
    ui_show_lbl=lv_obj_get_child(show_btn,0);
    lv_obj_align(show_btn,LV_ALIGN_TOP_RIGHT,-8,66);

    /* 键盘视口: 只能左右拖, 越界回弹, 无滚动条 */
    lv_obj_t *kb=lv_obj_create(root);
    lv_obj_set_size(kb,LCD_W,138);lv_obj_align(kb,LV_ALIGN_TOP_MID,0,108);
    lv_obj_set_style_bg_color(kb,lv_color_hex(UI_PANEL),0);
    lv_obj_set_style_bg_opa(kb,LV_OPA_COVER,0);
    lv_obj_set_style_border_width(kb,0,0);
    lv_obj_set_style_radius(kb,0,0);
    lv_obj_set_style_pad_all(kb,0,0);
    lv_obj_set_scroll_dir(kb,LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(kb,LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(kb,LV_OBJ_FLAG_SCROLL_ELASTIC);

    lv_obj_add_event_cb(kb,ui_kb_scroll_cb,LV_EVENT_SCROLL,NULL);

    const int D=44, PITCH=50, ROWH=45, Y0=4;
    for(int r=0;r<3;r++){
        const char *row=kb_rows[kb_mode][r];
        int off=(r==1?20:(r==2?45:0)), n=(int)strlen(row);
        for(int c=0;c<n;c++){
            char txt[2]={row[c],0};
            if(kb_mode==0&&kb_shift&&txt[0]>='a'&&txt[0]<='z')txt[0]=(char)(txt[0]-32);
            lv_obj_t *b=lv_btn_create(kb);
            lv_obj_set_size(b,D,D);
            lv_obj_set_pos(b,off+c*PITCH,Y0+r*ROWH);
            lv_obj_set_style_radius(b,LV_RADIUS_CIRCLE,0);
            lv_obj_set_style_bg_color(b,lv_color_hex(UI_PANEL2),0);
            lv_obj_set_style_bg_opa(b,LV_OPA_COVER,0);
            lv_obj_set_style_border_width(b,1,0);
            lv_obj_set_style_border_color(b,lv_color_hex(0x2D5977),0);
            lv_obj_set_style_bg_color(b,lv_color_hex(0x39A8C8),LV_STATE_PRESSED);
            lv_obj_set_ext_click_area(b,1);
            lv_obj_add_event_cb(b,ui_event_cb,LV_EVENT_CLICKED,(void*)(intptr_t)(ACT_KEY_BASE+r*10+c));
            lv_obj_t *l=lv_label_create(b);lv_label_set_text(l,txt);lv_obj_center(l);
            lv_obj_set_style_text_font(l,&ui_font_14,0);
            lv_obj_set_style_text_color(l,lv_color_hex(UI_TEXT),0);
        }
    }

    lv_obj_update_layout(kb);
    lv_obj_scroll_to_x(kb,kb_scroll_x,LV_ANIM_OFF);

    /* 功能键第一排(32高) */
    ui_button(root,kb_mode!=0?"ABC":(kb_shift?"小写":"大写"),ACT_SHIFT,50,32,UI_PANEL2);
    lv_obj_align(lv_obj_get_child(root,lv_obj_get_child_cnt(root)-1),LV_ALIGN_BOTTOM_LEFT,4,-42);
    ui_button(root,"123",ACT_NUMBERS,44,32,UI_PANEL2);
    lv_obj_align(lv_obj_get_child(root,lv_obj_get_child_cnt(root)-1),LV_ALIGN_BOTTOM_LEFT,60,-42);
    ui_button(root,"符号",ACT_SYMBOLS,44,32,UI_PANEL2);
    lv_obj_align(lv_obj_get_child(root,lv_obj_get_child_cnt(root)-1),LV_ALIGN_BOTTOM_LEFT,110,-42);
    ui_button(root,"空格",ACT_SPACE,76,32,UI_PANEL2);
    lv_obj_align(lv_obj_get_child(root,lv_obj_get_child_cnt(root)-1),LV_ALIGN_BOTTOM_LEFT,160,-42);
    /* 功能键第二排(30高, 连接加宽到66) */
    ui_button(root,"退格",ACT_BACKSPACE,52,32,UI_PANEL2);
    lv_obj_align(lv_obj_get_child(root,lv_obj_get_child_cnt(root)-1),LV_ALIGN_BOTTOM_LEFT,4,-6);
    ui_button(root,"清空",ACT_CLEAR,48,32,UI_PANEL2);
    lv_obj_align(lv_obj_get_child(root,lv_obj_get_child_cnt(root)-1),LV_ALIGN_BOTTOM_LEFT,60,-6);
    ui_button(root,"取消",ACT_CANCEL,48,32,UI_PANEL2);
    lv_obj_align(lv_obj_get_child(root,lv_obj_get_child_cnt(root)-1),LV_ALIGN_BOTTOM_LEFT,112,-6);
    ui_button(root,"连接",ACT_CONNECT,66,32,0x754047);
    lv_obj_align(lv_obj_get_child(root,lv_obj_get_child_cnt(root)-1),LV_ALIGN_BOTTOM_LEFT,164,-6);
    lv_obj_set_ext_click_area(lv_obj_get_child(root,lv_obj_get_child_cnt(root)-1),5);
}
static void ui_build_connecting(void){
    ui_base("正在连接");
    lv_obj_t *card=lv_obj_create(root);lv_obj_set_size(card,216,142);lv_obj_align(card,LV_ALIGN_CENTER,0,-4);
    lv_obj_set_style_bg_color(card,lv_color_hex(UI_PANEL),0);lv_obj_set_style_bg_opa(card,LV_OPA_COVER,0);
    lv_obj_set_style_border_color(card,lv_color_hex(0x2D5977),0);lv_obj_set_style_border_width(card,1,0);
    lv_obj_set_style_radius(card,16,0);lv_obj_set_style_pad_all(card,10,0);
    lv_obj_t *symbol=ui_make_label(card,"Wi-Fi",18,UI_CYAN);lv_obj_align(symbol,LV_ALIGN_TOP_MID,0,4);
    lv_obj_t *s=ui_make_label(card,selected_ssid,14,UI_TEXT);lv_obj_set_width(s,190);lv_obj_align(s,LV_ALIGN_CENTER,0,-4);
    lv_obj_t *st=ui_make_label(card,status_text,12,UI_MUTED);lv_obj_set_width(st,190);lv_obj_align(st,LV_ALIGN_CENTER,0,24);
    ui_button(root,"取消连接",ACT_CONNECT_CANCEL,216,34,UI_PANEL2);lv_obj_align(lv_obj_get_child(root,lv_obj_get_child_cnt(root)-1),LV_ALIGN_BOTTOM_MID,0,-18);
}
/* ---- Wi-Fi 信号格: 只在格数变化时重设颜色, 避免每秒无效重绘 ---- */
static int wifi_bars(void){
    if(!wifi_enabled||!wifi_connected)return 0;
    wifi_ap_record_t ap; int rssi=-100;
    if(esp_wifi_sta_get_ap_info(&ap)==ESP_OK)rssi=ap.rssi;
    if(rssi>-55)return 4;
    if(rssi>-65)return 3;
    if(rssi>-75)return 2;
    return 1;  /* 已连接但信号很弱时仍显示一格红色 */
}
static int ui_bars_painted=-1;
static void ui_status_refresh(void){
    if(page!=PAGE_HOME)return;
    int lv=wifi_bars();
    if(lv==ui_bars_painted&&ui_sig_bars[0])return;
    ui_bars_painted=lv;
    uint32_t active_color = (lv<=1)?0xF05A62:((lv==2)?0xF2A64A:0x45D69A);
    for(int i=0;i<4;i++){
        if(ui_sig_bars[i])
            lv_obj_set_style_bg_color(ui_sig_bars[i],lv_color_hex(i<lv?active_color:0x26364F),0);
    }
}
static lv_obj_t *ui_app_icon(lv_obj_t *parent,const char *txt,int action,int x,int y,uint32_t color){
    lv_obj_t *b=lv_btn_create(parent);
    lv_obj_set_size(b,96,96);lv_obj_set_pos(b,x,y);
    lv_obj_set_style_radius(b,22,0);
    lv_obj_set_style_bg_color(b,lv_color_hex(color),0);
    lv_obj_set_style_bg_grad_color(b,lv_color_hex(UI_PANEL2),0);
    lv_obj_set_style_bg_grad_dir(b,LV_GRAD_DIR_VER,0);
    lv_obj_set_style_bg_opa(b,LV_OPA_COVER,0);
    lv_obj_set_style_border_width(b,1,0);
    lv_obj_set_style_border_color(b,lv_color_hex(0x2D5977),0);
    lv_obj_set_style_shadow_width(b,3,0);
    lv_obj_set_style_shadow_opa(b,LV_OPA_20,0);
    lv_obj_set_style_bg_color(b,lv_color_hex(0x39A8C8),LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(b,2);
    lv_obj_add_event_cb(b,ui_event_cb,LV_EVENT_CLICKED,(void*)(intptr_t)action);
    lv_obj_t *l=lv_label_create(b);lv_label_set_text(l,txt);lv_obj_center(l);
    lv_obj_set_style_text_font(l,&ui_font_14,0);lv_obj_set_style_text_color(l,lv_color_hex(UI_TEXT),0);
    return b;
}
static void ui_build_home(void){
    ui_page_begin();
    /* 静态星空壁纸：全部由 LVGL 原生对象绘制，不占用外部图片资源。 */
    lv_obj_set_style_bg_color(root,lv_color_hex(0x050B1A),0);
    lv_obj_set_style_bg_grad_color(root,lv_color_hex(0x10264A),0);
    lv_obj_set_style_bg_grad_dir(root,LV_GRAD_DIR_VER,0);
    static const int16_t stars[][3]={
        {18,48,2},{48,31,1},{82,58,2},{132,27,1},{185,46,2},{218,78,1},
        {31,112,1},{67,139,2},{202,132,2},{161,161,1},{17,190,2},{92,211,1},
        {221,224,2},{46,258,1},{126,276,2},{184,294,1},{73,86,1},{151,91,1},
        {112,119,1},{195,184,1},{27,294,1},{214,25,1},{109,38,1},{151,240,1}
    };
    for(size_t i=0;i<sizeof(stars)/sizeof(stars[0]);i++){
        lv_obj_t *st=lv_obj_create(root);
        lv_obj_set_size(st,stars[i][2],stars[i][2]);
        lv_obj_set_pos(st,stars[i][0],stars[i][1]);
        lv_obj_set_style_radius(st,LV_RADIUS_CIRCLE,0);
        lv_obj_set_style_bg_color(st,lv_color_hex((i%5)==0?0x9BCBFF:0xD7E9FF),0);
        lv_obj_set_style_bg_opa(st,(i%4)==0?LV_OPA_80:LV_OPA_50,0);
        lv_obj_set_style_border_width(st,0,0);
        lv_obj_clear_flag(st,LV_OBJ_FLAG_CLICKABLE);
    }
    /* 顶部仅保留真实 Wi-Fi 信号格，不显示电池或传感器卡片。 */
    lv_obj_t *bar=lv_obj_create(root);
    lv_obj_set_size(bar,240,28);lv_obj_align(bar,LV_ALIGN_TOP_MID,0,0);
    lv_obj_set_style_bg_opa(bar,LV_OPA_TRANSP,0);
    lv_obj_set_style_border_width(bar,0,0);lv_obj_set_style_pad_all(bar,0,0);
    lv_obj_clear_flag(bar,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
    for(int i=0;i<4;i++){
        ui_sig_bars[i]=lv_obj_create(bar);
        lv_obj_set_size(ui_sig_bars[i],4,5+i*3);
        lv_obj_set_pos(ui_sig_bars[i],15+i*6,20-(5+i*3));
        lv_obj_set_style_radius(ui_sig_bars[i],1,0);
        lv_obj_set_style_border_width(ui_sig_bars[i],0,0);
        lv_obj_set_style_bg_color(ui_sig_bars[i],lv_color_hex(0x26364F),0);
        lv_obj_set_style_bg_opa(ui_sig_bars[i],LV_OPA_COVER,0);
        lv_obj_clear_flag(ui_sig_bars[i],LV_OBJ_FLAG_CLICKABLE);
    }
    ui_clock_lbl=ui_make_label(root,"--:--",40,0xF5F8FF);
    lv_obj_set_style_text_font(ui_clock_lbl,&lv_font_montserrat_40,0);
    lv_obj_set_style_text_letter_space(ui_clock_lbl,1,0);
    lv_obj_align(ui_clock_lbl,LV_ALIGN_CENTER,0,-7);
    ui_date_lbl=ui_make_label(root,"----年--月--日  星期-",14,0xB8CBE8);
    lv_obj_align(ui_date_lbl,LV_ALIGN_CENTER,0,39);
    ui_bars_painted=-1;
    ui_status_refresh();
}
static void ui_build_local_app(const char *title,const char *headline,const char *detail,int action,const char *button){
    ui_base(title);
    lv_obj_t *card=lv_obj_create(root);lv_obj_set_size(card,216,166);lv_obj_align(card,LV_ALIGN_TOP_MID,0,58);
    lv_obj_set_style_bg_color(card,lv_color_hex(UI_PANEL),0);lv_obj_set_style_bg_opa(card,LV_OPA_COVER,0);
    lv_obj_set_style_border_color(card,lv_color_hex(0x244762),0);lv_obj_set_style_border_width(card,1,0);
    lv_obj_set_style_radius(card,16,0);lv_obj_set_style_pad_all(card,12,0);
    lv_obj_t *h=ui_make_label(card,headline,18,UI_TEXT);lv_obj_align(h,LV_ALIGN_TOP_MID,0,10);lv_obj_set_width(h,190);lv_label_set_long_mode(h,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_align(h,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_t *d=ui_make_label(card,detail,13,UI_MUTED);lv_obj_set_width(d,190);lv_obj_align(d,LV_ALIGN_TOP_MID,0,58);lv_label_set_long_mode(d,LV_LABEL_LONG_WRAP);lv_obj_set_style_text_align(d,LV_TEXT_ALIGN_CENTER,0);
    if(button){lv_obj_t *b=ui_button(root,button,action,210,42,UI_PANEL2);lv_obj_align(b,LV_ALIGN_BOTTOM_MID,0,-20);}
}
static void ui_build_clock(void){
    time_t now=time(NULL);struct tm ti={0};char timebuf[32]="--:--:--",datebuf[48]="等待网络校时";
    static const char *zones[]={"本地时区","UTC","纽约","伦敦","东京"};
    static const int offsets[]={0,0,-5,0,9};
    if(now>1600000000){
        if(selected_timezone==0)localtime_r(&now,&ti);
        else {time_t shifted=now+(time_t)offsets[selected_timezone]*3600;gmtime_r(&shifted,&ti);}
        strftime(timebuf,sizeof(timebuf),clock_format_24h?"%H:%M:%S":"%I:%M",&ti);
        static const char *weekday[7]={"星期日","星期一","星期二","星期三","星期四","星期五","星期六"};
        snprintf(datebuf,sizeof(datebuf),"%04d年%02d月%02d日  %s",ti.tm_year+1900,ti.tm_mon+1,ti.tm_mday,weekday[ti.tm_wday>=0&&ti.tm_wday<7?ti.tm_wday:0]);
    }
    ui_base("时间管理器");
    lv_obj_t *t=ui_make_label(root,timebuf,32,UI_TEXT);ui_clock_lbl=t;lv_obj_set_style_text_font(t,&lv_font_montserrat_40,0);lv_obj_align(t,LV_ALIGN_TOP_MID,0,82);
    lv_obj_t *d=ui_make_label(root,datebuf,13,UI_MUTED);ui_date_lbl=d;lv_obj_align(d,LV_ALIGN_TOP_MID,0,142);
    char z[40];snprintf(z,sizeof(z),"时区：%s",zones[selected_timezone]);
    lv_obj_t *zl=ui_make_label(root,z,14,UI_CYAN);lv_obj_align(zl,LV_ALIGN_TOP_MID,0,178);
    lv_obj_t *fmt=ui_button(root,clock_format_24h?"切换为 12 小时制":"切换为 24 小时制",ACT_SET_BASE+11,210,38,UI_PANEL2);lv_obj_align(fmt,LV_ALIGN_BOTTOM_MID,0,-62);
    lv_obj_t *tz=ui_button(root,"切换时区",ACT_SET_BASE+12,210,38,UI_PANEL2);lv_obj_align(tz,LV_ALIGN_BOTTOM_MID,0,-16);
}
static void ui_build_weather(void){ui_build_local_app("天气","天气服务尚未配置","当前固件没有天气 API 地址与密钥。联网后配置服务，才能显示实时天气与空气质量。",-1,NULL);}
static void ui_build_wooden(void){char n[48];snprintf(n,sizeof(n),"累计敲击  %lu 次",(unsigned long)wooden_fish_count);ui_build_local_app("电子木鱼","功德 +1",n,ACT_SET_BASE+10,"敲一下");}
static void ui_build_storage(void){
    char d[160];size_t internal=heap_caps_get_free_size(MALLOC_CAP_INTERNAL);size_t psram=heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    const esp_partition_t *part=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,ESP_PARTITION_SUBTYPE_ANY,"storage");
    unsigned storage_kb=part?(unsigned)(part->size/1024):0;
    snprintf(d,sizeof(d),"存储分区总量：%u KB\n内部可用 RAM：%u KB\nPSRAM 可用：%u KB\n文件系统未挂载，暂不能统计已用空间",storage_kb,(unsigned)(internal/1024),(unsigned)(psram/1024));
    ui_build_local_app("空间管理器","设备资源状态",d,-1,NULL);
}
static void ui_build_assistant(void){ui_build_local_app("AI 助手","云端 AI 接口待配置","需要配置服务地址、访问凭据及网络协议后，才能进行真实对话。当前不会伪造 AI 回复。",-1,NULL);}
static void ui_build_video(void){ui_build_local_app("视频播放器","播放器待接入","ESP32-S3 当前固件尚无视频解码与流媒体播放模块，不能显示为已支持播放。",-1,NULL);}
/* ================= 游戏商店：九宫格式小方格列表 ================= */
static void ui_store_cell(lv_obj_t *parent,const char *txt,int action,int x,int y,uint32_t color,bool ready){
    lv_obj_t *b=lv_btn_create(parent);lv_obj_set_size(b,96,96);lv_obj_set_pos(b,x,y);
    lv_obj_set_style_radius(b,22,0);
    lv_obj_set_style_bg_opa(b,LV_OPA_COVER,0);
    lv_obj_set_style_border_width(b,1,0);
    if(ready){
        lv_obj_set_style_bg_color(b,lv_color_hex(color),0);
        lv_obj_set_style_bg_grad_color(b,lv_color_hex(UI_PANEL2),0);
        lv_obj_set_style_bg_grad_dir(b,LV_GRAD_DIR_VER,0);
        lv_obj_set_style_border_color(b,lv_color_hex(0x2D5977),0);
        lv_obj_set_style_shadow_width(b,3,0);lv_obj_set_style_shadow_opa(b,LV_OPA_20,0);
        lv_obj_set_style_bg_color(b,lv_color_hex(0x39A8C8),LV_STATE_PRESSED);
        lv_obj_set_ext_click_area(b,2);
        lv_obj_add_event_cb(b,ui_event_cb,LV_EVENT_CLICKED,(void*)(intptr_t)action);
    }else{
        lv_obj_set_style_bg_color(b,lv_color_hex(0x122234),0);
        lv_obj_set_style_bg_grad_dir(b,LV_GRAD_DIR_NONE,0);
        lv_obj_set_style_border_color(b,lv_color_hex(0x1C3348),0);
        lv_obj_clear_flag(b,LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_t *l=lv_label_create(b);lv_label_set_text(l,txt);lv_obj_center(l);
    lv_obj_set_style_text_font(l,&ui_font_14,0);
    lv_obj_set_style_text_color(l,lv_color_hex(ready?UI_TEXT:0x5C7186),0);
}
static void ui_build_game_store(void){
    ui_base("游戏商店");
    lv_obj_t *list=lv_obj_create(root);lv_obj_set_size(list,240,268);lv_obj_align(list,LV_ALIGN_TOP_MID,0,48);
    lv_obj_set_style_bg_opa(list,LV_OPA_TRANSP,0);lv_obj_set_style_border_width(list,0,0);lv_obj_set_style_pad_all(list,0,0);
    lv_obj_set_scroll_dir(list,LV_DIR_VER);lv_obj_set_scrollbar_mode(list,LV_SCROLLBAR_MODE_AUTO);
    /* 每行两个 96x96 小方格；已可玩的高亮，未上线的置灰不可点 */
    ui_store_cell(list,"数字华容道",ACT_GAME_OPEN,16,8,0x3E6C9E,true);
    ui_store_cell(list,"五子棋",-1,128,8,0,false);
    ui_store_cell(list,"贪吃蛇",-1,16,120,0,false);
    ui_store_cell(list,"2048",-1,128,120,0,false);
    ui_store_cell(list,"扫雷",-1,16,232,0,false);
    ui_store_cell(list,"待上线格",-1,128,232,0,false);
}
/* ================= 数字华容道（3x3，点空格相邻块交换） ================= */
static int8_t g15[9]={1,2,3,4,5,6,7,8,0};
static int g15_moves=0;
static bool g15_win=false;
static uint32_t g15_rng=0x2545F491u;
static uint32_t g15_rand(void){g15_rng^=g15_rng<<13;g15_rng^=g15_rng>>17;g15_rng^=g15_rng<<5;return g15_rng;}
static void g15_shuffle(void){
    g15_rng^=(uint32_t)esp_timer_get_time();
    bool solved;
    do{
        for(int i=0;i<8;i++)g15[i]=(int8_t)(i+1);
        g15[8]=0;
        int empty=8;
        /* 只走合法步来打乱，保证一定可解；160 步足够乱 */
        for(int step=0;step<160;step++){
            int ex=empty%3,ey=empty/3,nb[4],n=0;
            if(ex>0)nb[n++]=empty-1;
            if(ex<2)nb[n++]=empty+1;
            if(ey>0)nb[n++]=empty-3;
            if(ey<2)nb[n++]=empty+3;
            int pick=nb[g15_rand()%n];
            g15[empty]=g15[pick];g15[pick]=0;empty=pick;
        }
        solved=true;
        for(int i=0;i<8;i++)if(g15[i]!=(int8_t)(i+1))solved=false;
    }while(solved);
    g15_moves=0;g15_win=false;
}
static bool g15_move(int idx){
    if(idx<0||idx>8||g15[idx]==0)return false;
    int e=-1;for(int i=0;i<9;i++)if(g15[i]==0){e=i;break;}
    if(e<0)return false;
    int dx=(idx%3)-(e%3),dy=(idx/3)-(e/3);
    if(dx<0)dx=-dx;if(dy<0)dy=-dy;
    if(dx+dy!=1)return false;
    g15[e]=g15[idx];g15[idx]=0;g15_moves++;
    g15_win=true;
    for(int i=0;i<8;i++)if(g15[i]!=(int8_t)(i+1)){g15_win=false;break;}
    return true;
}
static void ui_build_game15(void){
    ui_base("数字华容道");
    char info[48];
    if(g15_win)snprintf(info,sizeof(info),"完成，共 %d 步",g15_moves);
    else snprintf(info,sizeof(info),"步数 %d",g15_moves);
    lv_obj_t *s=ui_make_label(root,info,14,g15_win?UI_GREEN:UI_MUTED);
    lv_obj_align(s,LV_ALIGN_TOP_MID,0,48);
    lv_obj_t *bd=lv_obj_create(root);lv_obj_set_size(bd,208,208);lv_obj_align(bd,LV_ALIGN_TOP_MID,0,72);
    lv_obj_set_style_bg_color(bd,lv_color_hex(0x0A1B2E),0);lv_obj_set_style_bg_opa(bd,LV_OPA_COVER,0);
    lv_obj_set_style_border_color(bd,lv_color_hex(0x1E3A55),0);lv_obj_set_style_border_width(bd,1,0);
    lv_obj_set_style_radius(bd,16,0);lv_obj_set_style_pad_all(bd,8,0);
    for(int i=0;i<9;i++){
        int cx=(i%3)*66,cy=(i/3)*66;
        if(g15[i]==0){
            lv_obj_t *slot=lv_obj_create(bd);lv_obj_set_size(slot,60,60);lv_obj_set_pos(slot,cx,cy);
            lv_obj_set_style_bg_color(slot,lv_color_hex(0x07182B),0);lv_obj_set_style_bg_opa(slot,LV_OPA_COVER,0);
            lv_obj_set_style_border_width(slot,1,0);lv_obj_set_style_border_color(slot,lv_color_hex(0x14283C),0);
            lv_obj_set_style_radius(slot,12,0);lv_obj_clear_flag(slot,LV_OBJ_FLAG_CLICKABLE);
            continue;
        }
        lv_obj_t *b=lv_btn_create(bd);lv_obj_set_size(b,60,60);lv_obj_set_pos(b,cx,cy);
        lv_obj_set_style_radius(b,12,0);
        lv_obj_set_style_bg_color(b,lv_color_hex(UI_PANEL2),0);
        lv_obj_set_style_bg_grad_color(b,lv_color_hex(0x0F2438),0);
        lv_obj_set_style_bg_grad_dir(b,LV_GRAD_DIR_VER,0);
        lv_obj_set_style_bg_opa(b,LV_OPA_COVER,0);
        lv_obj_set_style_border_width(b,1,0);lv_obj_set_style_border_color(b,lv_color_hex(0x2D5977),0);
        lv_obj_set_style_shadow_width(b,3,0);lv_obj_set_style_shadow_opa(b,LV_OPA_30,0);
        lv_obj_set_style_bg_color(b,lv_color_hex(0x2E7FA0),LV_STATE_PRESSED);
        lv_obj_add_event_cb(b,ui_event_cb,LV_EVENT_CLICKED,(void*)(intptr_t)(ACT_GAME_CELL+i));
        char t[4];snprintf(t,sizeof(t),"%d",(int)g15[i]);
        lv_obj_t *l=lv_label_create(b);lv_label_set_text(l,t);
        lv_obj_set_style_text_font(l,&lv_font_montserrat_40,0);
        lv_obj_set_style_text_color(l,lv_color_hex(UI_TEXT),0);
        lv_obj_center(l);
    }
    lv_obj_t *rb=ui_button(root,g15_win?"再来一局":"重新打乱",ACT_GAME_SHUFFLE,140,32,UI_PANEL2);
    lv_obj_align(rb,LV_ALIGN_BOTTOM_MID,0,-8);
}
/* ================= 文件仓库 / U 盘模式 ================= */
static void ui_build_usb_disk(void){
    bool on=usb_disk_active();
    ui_base(on?"U 盘模式":"文件仓库");
    lv_obj_t *card=lv_obj_create(root);lv_obj_set_size(card,216,132);lv_obj_align(card,LV_ALIGN_TOP_MID,0,58);
    lv_obj_set_style_bg_color(card,lv_color_hex(on?0x123524:UI_PANEL),0);
    lv_obj_set_style_bg_opa(card,LV_OPA_COVER,0);
    lv_obj_set_style_border_color(card,lv_color_hex(on?0x2E7D5B:0x244762),0);
    lv_obj_set_style_border_width(card,1,0);
    lv_obj_set_style_radius(card,14,0);lv_obj_set_style_pad_all(card,10,0);
    lv_obj_t *h=ui_make_label(card,on?"U 盘已就绪":"插线即变 U 盘",16,on?UI_GREEN:UI_TEXT);
    lv_obj_align(h,LV_ALIGN_TOP_MID,0,4);
    lv_obj_t *d=lv_label_create(card);
    lv_label_set_text(d,on?"手机文件管理里已出现这个 U 盘，直接粘贴文件即可。"
                          :"用 Type-C 连手机或电脑，本机会被识别成一个 U 盘，往里拷文件，掉电不丢。");
    lv_obj_set_width(d,190);lv_label_set_long_mode(d,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(d,&ui_font_12,0);
    lv_obj_set_style_text_color(d,lv_color_hex(UI_MUTED),0);
    lv_obj_align(d,LV_ALIGN_TOP_MID,0,34);
    if(on){
        lv_obj_t *e=ui_make_label(root,"退出：按一下 BOOT 键",14,UI_CYAN);
        lv_obj_align(e,LV_ALIGN_BOTTOM_MID,0,-52);
        lv_obj_t *w=ui_make_label(root,"写入时屏幕停住属正常",12,UI_MUTED);
        lv_obj_align(w,LV_ALIGN_BOTTOM_MID,0,-24);
    }else{
        lv_obj_t *b=ui_button(root,"开启 U 盘模式",ACT_USB_START,200,44,0x2F6E4E);
        lv_obj_align(b,LV_ALIGN_BOTTOM_MID,0,-24);
        const char *err=usb_disk_last_error();
        if(err&&err[0]){
            lv_obj_t *le=lv_label_create(root);lv_label_set_text(le,err);
            lv_obj_set_width(le,216);lv_label_set_long_mode(le,LV_LABEL_LONG_WRAP);
            lv_obj_set_style_text_font(le,&ui_font_12,0);
            lv_obj_set_style_text_color(le,lv_color_hex(UI_RED),0);
            lv_obj_align(le,LV_ALIGN_TOP_MID,0,198);
        }
    }
}
static void ui_build_dial_store(void){ui_build_local_app("表盘商店","本地表盘管理","当前保留基础表盘资源；云端下载源尚未配置。",-1,NULL);}
static void ui_build_info(void){
    ui_base("连接信息");
    lv_obj_t *card=lv_obj_create(root);lv_obj_set_size(card,216,210);lv_obj_align(card,LV_ALIGN_TOP_MID,0,52);
    lv_obj_set_style_bg_color(card,lv_color_hex(UI_PANEL),0);lv_obj_set_style_bg_opa(card,LV_OPA_COVER,0);
    lv_obj_set_style_border_color(card,lv_color_hex(0x244762),0);lv_obj_set_style_border_width(card,1,0);
    lv_obj_set_style_radius(card,12,0);lv_obj_set_style_pad_all(card,10,0);
    lv_obj_set_style_pad_row(card,8,0);
    lv_obj_set_flex_flow(card,LV_FLEX_FLOW_COLUMN);
    char buf[64];
    snprintf(buf,sizeof(buf),"网络: %s",selected_ssid[0]?selected_ssid:"未选择");
    ui_make_label(card,buf,14,UI_TEXT);
    snprintf(buf,sizeof(buf),"状态: %s",wifi_connected?"已连接":(wifi_enabled?"未连接":"已关闭"));
    ui_make_label(card,buf,14,wifi_connected?UI_GREEN:UI_MUTED);
    snprintf(buf,sizeof(buf),"IP: %s",ip_text[0]?ip_text:"--");
    ui_make_label(card,buf,14,UI_CYAN);
    snprintf(buf,sizeof(buf),"内存: %u KB",(unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)/1024));
    ui_make_label(card,buf,14,UI_MUTED);
    snprintf(buf,sizeof(buf),"扫描: %u 个网络",(unsigned)ap_count);
    ui_make_label(card,buf,14,UI_MUTED);
    snprintf(buf,sizeof(buf),"已保存: %u 个",(unsigned)saved_count);
    ui_make_label(card,buf,14,UI_MUTED);
    lv_obj_t *tip=ui_make_label(root,"密码与已保存网络请到 Wi-Fi 页查看",12,UI_MUTED);
    lv_obj_set_width(tip,220);lv_obj_align(tip,LV_ALIGN_BOTTOM_MID,0,-8);
}
static void ui_clock_tick(void){
    if(page==PAGE_HOME)ui_status_refresh();
    if((page!=PAGE_HOME&&page!=PAGE_CLOCK)||!ui_clock_lbl)return;
    time_t now=time(NULL);
    if(now<1600000000)return;      /* 未同步时间就不动 */
    struct tm ti={0};
    static const int offsets[]={0,0,-5,0,9};
    if(selected_timezone==0)localtime_r(&now,&ti);
    else {time_t shifted=now+(time_t)offsets[selected_timezone]*3600;gmtime_r(&shifted,&ti);}
    /* 表盘只要时分(40px 放秒会挤), 时钟页才带秒 */
    char t[16];
    if(page==PAGE_HOME)strftime(t,sizeof(t),clock_format_24h?"%H:%M":"%I:%M",&ti);
    else strftime(t,sizeof(t),clock_format_24h?"%H:%M:%S":"%I:%M",&ti);
    const char *cur=lv_label_get_text(ui_clock_lbl);
    if(!cur||strcmp(cur,t))lv_label_set_text(ui_clock_lbl,t);
    if(ui_date_lbl){
        static const char *WD[7]={"星期日","星期一","星期二","星期三","星期四","星期五","星期六"};
        const char *w=WD[ti.tm_wday>=0&&ti.tm_wday<7?ti.tm_wday:0];
        char d[40];
        /* 表盘日期短一点(月日+星期), 时钟页给完整年月日 */
        if(page==PAGE_HOME)snprintf(d,sizeof(d),"%02d月%02d日 %s",ti.tm_mon+1,ti.tm_mday,w);
        else snprintf(d,sizeof(d),"%04d年%02d月%02d日  %s",ti.tm_year+1900,ti.tm_mon+1,ti.tm_mday,w);
        const char *cd=lv_label_get_text(ui_date_lbl);
        if(!cd||strcmp(cd,d))lv_label_set_text(ui_date_lbl,d);
    }
}

static void ui_refresh(void){
    if(!display)return;
    switch(page){
        case PAGE_HOME:ui_build_home();break;
        case PAGE_APPS:ui_build_apps();break;
        case PAGE_SETTINGS:ui_build_settings();break;
        case PAGE_WIFI:ui_build_wifi();break;
        case PAGE_PASSWORD:ui_build_password();break;
        case PAGE_CONNECTING:ui_build_connecting();break;
        case PAGE_SAVED:ui_build_saved();break;
        case PAGE_INFO:ui_build_info();break;
        case PAGE_CLOCK:ui_build_clock();break;
        case PAGE_WEATHER:ui_build_weather();break;
        case PAGE_WOODEN:ui_build_wooden();break;
        case PAGE_STORAGE:ui_build_storage();break;
        case PAGE_ASSISTANT:ui_build_assistant();break;
        case PAGE_VIDEO:ui_build_video();break;
        case PAGE_GAME_STORE:ui_build_game_store();break;
        case PAGE_GAME_15P:ui_build_game15();break;
        case PAGE_DIAL_STORE:ui_build_dial_store();break;
        case PAGE_USB_DISK:ui_build_usb_disk();break;
    }
    ui_dirty=false;
}
static void render(void){ui_dirty=true;}

static void nvs_save_enabled(bool enabled){
    nvs_handle_t h;if(nvs_open("wifi_cfg",NVS_READWRITE,&h)!=ESP_OK)return;
    nvs_set_u8(h,"enabled",enabled?1:0);nvs_commit(h);nvs_close(h);
}
static void nvs_save_network_list(void){
    nvs_handle_t h;if(nvs_open("wifi_cfg",NVS_READWRITE,&h)!=ESP_OK)return;
    for(int i=0;i<MAX_SAVED;i++){char sk[8],pk[8];snprintf(sk,sizeof(sk),"s%d",i);snprintf(pk,sizeof(pk),"p%d",i);nvs_erase_key(h,sk);nvs_erase_key(h,pk);}
    nvs_set_u8(h,"net_count",saved_count);
    for(int i=0;i<saved_count;i++){char sk[8],pk[8];snprintf(sk,sizeof(sk),"s%d",i);snprintf(pk,sizeof(pk),"p%d",i);nvs_set_str(h,sk,saved_networks[i].ssid);nvs_set_str(h,pk,saved_networks[i].pass);}
    nvs_commit(h);nvs_close(h);
}
static void nvs_remember_last(const char*ssid,const char*pass){
    nvs_handle_t h;if(nvs_open("wifi_cfg",NVS_READWRITE,&h)!=ESP_OK)return;
    nvs_set_str(h,"last_ssid",ssid);nvs_set_str(h,"last_pass",pass);nvs_commit(h);nvs_close(h);
}
static void remember_network(const char*ssid,const char*pass){
    if(!ssid||!ssid[0])return;
    int at=-1;
    for(int i=0;i<saved_count;i++)if(strcmp(saved_networks[i].ssid,ssid)==0){at=i;break;}
    if(at<0){if(saved_count<MAX_SAVED)at=saved_count++;else{memmove(&saved_networks[0],&saved_networks[1],sizeof(saved_network_t)*(MAX_SAVED-1));at=MAX_SAVED-1;}}
    strlcpy(saved_networks[at].ssid,ssid,sizeof(saved_networks[at].ssid));strlcpy(saved_networks[at].pass,pass?pass:"",sizeof(saved_networks[at].pass));
    nvs_save_network_list();nvs_remember_last(ssid,pass?pass:"");
}
static void load_wifi_settings(void){
    nvs_handle_t h;if(nvs_open("wifi_cfg",NVS_READONLY,&h)!=ESP_OK)return;
    uint8_t en=0,cnt=0;if(nvs_get_u8(h,"enabled",&en)==ESP_OK)wifi_enabled=en!=0;
    if(nvs_get_u8(h,"net_count",&cnt)==ESP_OK){if(cnt>MAX_SAVED)cnt=MAX_SAVED;saved_count=cnt;}
    for(int i=0;i<saved_count;i++){char sk[8],pk[8];size_t a=sizeof(saved_networks[i].ssid),b=sizeof(saved_networks[i].pass);snprintf(sk,sizeof(sk),"s%d",i);snprintf(pk,sizeof(pk),"p%d",i);if(nvs_get_str(h,sk,saved_networks[i].ssid,&a)!=ESP_OK)saved_networks[i].ssid[0]=0;if(nvs_get_str(h,pk,saved_networks[i].pass,&b)!=ESP_OK)saved_networks[i].pass[0]=0;}
    size_t a=sizeof(selected_ssid),b=sizeof(password);if(nvs_get_str(h,"last_ssid",selected_ssid,&a)!=ESP_OK)selected_ssid[0]=0;if(nvs_get_str(h,"last_pass",password,&b)!=ESP_OK)password[0]=0;
    nvs_close(h);
}
static void delete_saved_network(int index){
    if(index<0||index>=saved_count)return;
    char removed[33];strlcpy(removed,saved_networks[index].ssid,sizeof(removed));
    if(strcmp(removed,selected_ssid)==0){
        if(wifi_connected){wifi_connected=false;auto_connecting=false;connection_attempt_pending=false;ignore_disconnect_once=false;esp_wifi_disconnect();ip_text[0]=0;}
        selected_ssid[0]=0;password[0]=0;
    }
    for(int i=index;i<saved_count-1;i++)saved_networks[i]=saved_networks[i+1];
    memset(&saved_networks[saved_count-1],0,sizeof(saved_network_t));saved_count--;nvs_save_network_list();
    nvs_handle_t h;if(nvs_open("wifi_cfg",NVS_READWRITE,&h)==ESP_OK){char last[33]="";size_t z=sizeof(last);if(nvs_get_str(h,"last_ssid",last,&z)==ESP_OK&&strcmp(last,removed)==0){nvs_erase_key(h,"last_ssid");nvs_erase_key(h,"last_pass");}nvs_commit(h);nvs_close(h);}
    if(saved_scroll_px>saved_count*58-246)saved_scroll_px=saved_count*58>246?saved_count*58-246:0;
    if(saved_scroll_px<0)saved_scroll_px=0;
    render();
}
static bool load_last_credentials(void){
    /* load_wifi_settings() restores last_ssid/last_pass from NVS. If those
       keys are absent, fall back to the newest saved network. */
    if(selected_ssid[0])return true;
    if(saved_count>0){
        int i=(int)saved_count-1;
        strlcpy(selected_ssid,saved_networks[i].ssid,sizeof(selected_ssid));
        strlcpy(password,saved_networks[i].pass,sizeof(password));
        return selected_ssid[0]!=0;
    }
    return false;
}
static void begin_connect_credentials(bool from_boot){
    if(!wifi_enabled||!selected_ssid[0])return;
    wifi_config_t cfg={0};strlcpy((char*)cfg.sta.ssid,selected_ssid,sizeof(cfg.sta.ssid));strlcpy((char*)cfg.sta.password,password,sizeof(cfg.sta.password));cfg.sta.threshold.authmode=WIFI_AUTH_OPEN;
    esp_err_t e=esp_wifi_set_config(WIFI_IF_STA,&cfg);
    if(e!=ESP_OK){snprintf(status_text,sizeof(status_text),"配置失败: %s",esp_err_to_name(e));if(!from_boot)page=PAGE_PASSWORD;render();return;}
    reconnect_tries=0;reconnect_due_us=0;auto_connecting=true;connection_attempt_pending=true;
    strlcpy(status_text,from_boot?"正在自动连接":"正在连接路由器",sizeof(status_text));
    if(!from_boot){if(page!=PAGE_SAVED)page_before_connect=PAGE_PASSWORD;page=PAGE_CONNECTING;}
    render();
    e=esp_wifi_connect();if(e!=ESP_OK){auto_connecting=false;connection_attempt_pending=false;snprintf(status_text,sizeof(status_text),"连接启动失败");if(!from_boot)page=(page_before_connect==PAGE_SAVED)?PAGE_SAVED:PAGE_PASSWORD;render();}
}
static void scan_task(void*arg);
static bool wifi_wait_started(TickType_t timeout_ticks){
    TickType_t start=xTaskGetTickCount();
    while(!wifi_driver_started && (xTaskGetTickCount()-start)<timeout_ticks){
        wifi_process_events();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return wifi_driver_started;
}
static bool wifi_start_driver(void){
    if(wifi_driver_started)return true;
    wifi_starting=true;
    esp_err_t e=esp_wifi_start();
    if(e!=ESP_OK && e!=ESP_ERR_WIFI_NOT_STOPPED){
        wifi_starting=false;
        snprintf(status_text,sizeof(status_text),"无线启动失败: %s",esp_err_to_name(e));
        ESP_LOGE(TAG,"esp_wifi_start: %s",esp_err_to_name(e));
        return false;
    }
    if(e==ESP_ERR_WIFI_NOT_STOPPED)wifi_driver_started=true;
    bool ok=wifi_wait_started(pdMS_TO_TICKS(5000));
    wifi_starting=false;
    if(!ok){
        strlcpy(status_text,"无线模块启动超时",sizeof(status_text));
        ESP_LOGE(TAG,"STA_START event timeout");
        return false;
    }
    esp_wifi_set_ps(WIFI_PS_NONE);
    ESP_LOGI(TAG,"STA driver ready, ps=off");
    return true;
}
static void start_scan_if_ready(void){
    if(!wifi_enabled){strlcpy(status_text,"请先开启 Wi-Fi",sizeof(status_text));render();return;}
    if(wifi_stop_pending){
        strlcpy(status_text,"正在关闭无线模块，稍候…",sizeof(status_text));render();
        wifi_wait_stopped(pdMS_TO_TICKS(1500));
        strlcpy(status_text,"无线已启动，正在扫描",sizeof(status_text));render();
    }
    if(!wifi_driver_started){
        strlcpy(status_text,"无线模块未启动，正在拉起…",sizeof(status_text));render();
        if(!wifi_start_driver())return;
    }
    if(connection_attempt_pending){
        auto_connecting=false;connection_attempt_pending=false;reconnect_due_us=0;
        ignore_disconnect_once=true;
        esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(60));
        ESP_LOGI(TAG,"cancel connect attempt, start scan");
    }
    if(scanning || scan_task_queued){strlcpy(status_text,"正在扫描，请稍候…",sizeof(status_text));render();return;}
    scan_task_queued=true;
    if(xTaskCreate(scan_task,"wifi_scan",4096,NULL,4,NULL)!=pdPASS){
        scan_task_queued=false;
        strlcpy(status_text,"无法创建扫描任务",sizeof(status_text));render();
    }
}
static void wifi_event(void*arg,esp_event_base_t base,int32_t id,void*data){
    (void)arg;
    /* ESP-IDF event task: copy the minimum event payload and return immediately.
       No LVGL calls, NVS writes, reconnects, or UI/state-machine work here. */
    if(base==WIFI_EVENT&&id==WIFI_EVENT_STA_START){
        evt_sta_started=true;
    }else if(base==WIFI_EVENT&&id==WIFI_EVENT_STA_STOP){
        evt_sta_stopped=true;
    }else if(base==WIFI_EVENT&&id==WIFI_EVENT_STA_DISCONNECTED){
        wifi_event_sta_disconnected_t *disc=(wifi_event_sta_disconnected_t*)data;
        evt_disconnect_reason=disc?(uint8_t)disc->reason:0;
        evt_sta_disconnected=true;
    }else if(base==IP_EVENT&&id==IP_EVENT_STA_GOT_IP){
        ip_event_got_ip_t *got=(ip_event_got_ip_t*)data;
        if(got)evt_ip_info=got->ip_info;
        evt_got_ip=true;
    }
}

static void wifi_process_events(void){
    if(evt_sta_started){evt_sta_started=false;wifi_driver_started=true;wifi_starting=false;ESP_LOGI(TAG,"STA driver started");}
    if(evt_sta_stopped){evt_sta_stopped=false;wifi_driver_started=false;wifi_connected=false;
        scanning=false;scan_task_queued=false;wifi_stop_pending=false;
        ap_count=0;wifi_scroll_px=0;
        ESP_LOGI(TAG,"STA driver stopped");}

    if(evt_sta_disconnected){
        evt_sta_disconnected=false;
        wifi_connected=false;ip_text[0]=0;
        if(ignore_disconnect_once){ignore_disconnect_once=false;}
        else if(wifi_enabled&&auto_connecting){
            if(reconnect_tries<3){
                reconnect_tries++;
                uint32_t delay_ms=(uint32_t)1000U << (reconnect_tries-1U);
                reconnect_due_us=esp_timer_get_time()+(int64_t)delay_ms*1000;
                snprintf(status_text,sizeof(status_text),"自动重连等待 %u/3",reconnect_tries);
            }else{
                connection_attempt_pending=false;auto_connecting=false;reconnect_due_us=0;
                snprintf(status_text,sizeof(status_text),"连接失败(%u)，检查密码",(unsigned)evt_disconnect_reason);
                if(page==PAGE_CONNECTING)page=(page_before_connect==PAGE_SAVED)?PAGE_SAVED:PAGE_PASSWORD;
            }
        }else if(connection_attempt_pending){
            connection_attempt_pending=false;auto_connecting=false;reconnect_due_us=0;
            snprintf(status_text,sizeof(status_text),"连接失败(%u)，检查密码",(unsigned)evt_disconnect_reason);
            if(page==PAGE_CONNECTING)page=(page_before_connect==PAGE_SAVED)?PAGE_SAVED:PAGE_PASSWORD;
        }else if(auto_connecting){
            auto_connecting=false;reconnect_due_us=0;snprintf(status_text,sizeof(status_text),"自动重连失败");
        }
        render();
    }

    if(evt_got_ip){
        evt_got_ip=false;wifi_connected=true;reconnect_tries=0;reconnect_due_us=0;
        connection_attempt_pending=false;auto_connecting=false;
        snprintf(ip_text,sizeof(ip_text),IPSTR,IP2STR(&evt_ip_info.ip));
        snprintf(status_text,sizeof(status_text),"连接成功");
        remember_network(selected_ssid,password);
        if(!sntp_started){
            esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
            esp_sntp_setservername(0,"pool.ntp.org");
            esp_sntp_init();
            sntp_started=true;
            ESP_LOGI(TAG,"SNTP started after Wi-Fi got IP");
        }
        auto_connecting=true;if(page==PAGE_CONNECTING){
            page=PAGE_WIFI;
            /* 密码/已保存网络页属于 Wi-Fi 子页；成功回到 Wi-Fi 列表时，
               同时丢弃历史栈中该列表及其子页记录，避免下一次返回重复停留。 */
            while(nav_depth>0&&nav_stack[nav_depth-1]!=PAGE_WIFI)nav_depth--;
            if(nav_depth>0)nav_depth--;
            render();
        }
    }

    if(reconnect_due_us>0 && esp_timer_get_time()>=reconnect_due_us){
        reconnect_due_us=0;
        esp_err_t e=esp_wifi_connect();
        if(e!=ESP_OK){
            if(reconnect_tries<3){
                uint32_t delay_ms=(uint32_t)1000U << reconnect_tries;
                reconnect_due_us=esp_timer_get_time()+(int64_t)delay_ms*1000;
                snprintf(status_text,sizeof(status_text),"重连启动失败，稍后重试");
            }else{
                connection_attempt_pending=false;auto_connecting=false;
                snprintf(status_text,sizeof(status_text),"自动重连失败");
            }
        }else{
            snprintf(status_text,sizeof(status_text),"正在重新连接 %u/3",reconnect_tries);
        }
        render();
    }
}
static void wifi_init_once(void){
    esp_err_t e=nvs_flash_init();if(e==ESP_ERR_NVS_NO_FREE_PAGES||e==ESP_ERR_NVS_NEW_VERSION_FOUND){ESP_ERROR_CHECK(nvs_flash_erase());ESP_ERROR_CHECK(nvs_flash_init());}
    load_wifi_settings();ESP_ERROR_CHECK(esp_netif_init());ESP_ERROR_CHECK(esp_event_loop_create_default());esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg=WIFI_INIT_CONFIG_DEFAULT();ESP_ERROR_CHECK(esp_wifi_init(&cfg));ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT,ESP_EVENT_ANY_ID,wifi_event,NULL));ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT,IP_EVENT_STA_GOT_IP,wifi_event,NULL));ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
}
static void scan_task(void*arg){
    scan_task_queued=false;
    if(!wifi_enabled || !wifi_driver_started || scanning){
        if(!wifi_driver_started)strlcpy(status_text,"无线模块尚未启动",sizeof(status_text));
        render();vTaskDelete(NULL);return;
    }
    scanning=true;ap_count=0;strlcpy(status_text,"正在扫描附近网络",sizeof(status_text));render();
    wifi_scan_config_t cfg={0};
    cfg.show_hidden=false;
    cfg.scan_type=WIFI_SCAN_TYPE_ACTIVE;
    cfg.scan_time.active.min=40;
    cfg.scan_time.active.max=70;    /* 13信道x70ms≈0.9s, 含重试也压在2秒内 */
    esp_wifi_set_ps(WIFI_PS_NONE);  /* 扫描期间射频不休眠 */
    esp_err_t e=ESP_FAIL;
    for(int attempt=0;attempt<2;attempt++){
        e=esp_wifi_scan_start(&cfg,true);
        if(e==ESP_OK){
            uint16_t apnum=0;
            esp_wifi_scan_get_ap_num(&apnum);
            uint16_t count=MAX_APS;
            e=esp_wifi_scan_get_ap_records(&count,aps);
            if(e==ESP_OK){
                ap_count=count>MAX_APS?MAX_APS:count;
                ESP_LOGI(TAG,"scan done: ap_num=%u records=%u",(unsigned)apnum,(unsigned)ap_count);
                for(int i=0;i<ap_count;i++){
                    ESP_LOGI(TAG,"AP[%d] \"%s\" rssi=%d ch=%u auth=%d",i,(char*)aps[i].ssid,(int)aps[i].rssi,(unsigned)aps[i].primary,(int)aps[i].authmode);
                }
                if(ap_count>0)break;
                e=ESP_ERR_NOT_FOUND;
            }else{
                ESP_LOGE(TAG,"get_ap_records: %s",esp_err_to_name(e));
            }
        }else{
            ESP_LOGE(TAG,"scan_start[%d]: %s",attempt,esp_err_to_name(e));
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    if(e==ESP_OK && ap_count>0){
        snprintf(status_text,sizeof(status_text),"扫描完成，共 %u 个",(unsigned)ap_count);
    }else if(e==ESP_OK || e==ESP_ERR_NOT_FOUND){
        ap_count=0;
        strlcpy(status_text,"未发现网络(仅2.4G可扫)",sizeof(status_text));
    }else{
        ap_count=0;
        if(e==ESP_ERR_WIFI_STATE||e==ESP_ERR_WIFI_NOT_STARTED)
            strlcpy(status_text,"WiFi 忙，请稍后重试",sizeof(status_text));
        else
            snprintf(status_text,sizeof(status_text),"扫描失败: %s",esp_err_to_name(e));
        ESP_LOGW(TAG,"scan failed: %s",esp_err_to_name(e));
    }
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    wifi_scroll_px=0;scanning=false;
    if(!wifi_enabled){ESP_LOGI(TAG,"scan cancelled: wifi off");vTaskDelete(NULL);return;}
    render();vTaskDelete(NULL);
}
static bool wifi_wait_stopped(TickType_t timeout_ticks){
    TickType_t start=xTaskGetTickCount();
    while(wifi_stop_pending && (xTaskGetTickCount()-start)<timeout_ticks){
        wifi_process_events();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if(wifi_stop_pending){wifi_stop_pending=false;ESP_LOGW(TAG,"STA_STOP timeout, force continue");}
    return !wifi_stop_pending;
}
static void set_wifi(bool on){
    if(on){
        if(wifi_stop_pending){
            strlcpy(status_text,"正在关闭无线模块…",sizeof(status_text));render();
            wifi_wait_stopped(pdMS_TO_TICKS(1500));
        }
        if(wifi_enabled && wifi_driver_started)return;
        strlcpy(status_text,"正在启动无线模块…",sizeof(status_text));render();
        if(!wifi_start_driver()){
            wifi_enabled=false;nvs_save_enabled(false);wifi_connected=false;render();return;
        }
        wifi_enabled=true;nvs_save_enabled(true);
        if(load_last_credentials()){
            begin_connect_credentials(true);
        }else{
            strlcpy(status_text,"无线已启动，正在扫描",sizeof(status_text));render();
            start_scan_if_ready();
        }
    }else{
        if(!wifi_enabled && !wifi_driver_started)return;
        auto_connecting=false;connection_attempt_pending=false;reconnect_due_us=0;ignore_disconnect_once=true;
        if(wifi_driver_started){
            esp_err_t de=esp_wifi_disconnect();
            if(de!=ESP_OK && de!=ESP_ERR_WIFI_NOT_CONNECT)ESP_LOGW(TAG,"disconnect: %s",esp_err_to_name(de));
            esp_err_t e=esp_wifi_stop();
            if(e!=ESP_OK){
                ignore_disconnect_once=false;
                snprintf(status_text,sizeof(status_text),"关闭失败: %s",esp_err_to_name(e));render();return;
            }
            wifi_stop_pending=true;  /* 等 STA_STOP 事件真正回来再允许重新启动/扫描 */
        }
        wifi_enabled=false;nvs_save_enabled(false);wifi_connected=false;scanning=false;
        ap_count=0;wifi_scroll_px=0;ip_text[0]=0;
        strlcpy(status_text,"无线网络已关闭",sizeof(status_text));render();
    }
}
static void connect_selected(void){
    if(!wifi_enabled||!selected_ssid[0])return;
    if(connection_attempt_pending||(auto_connecting&&!wifi_connected)){
        strlcpy(status_text,"正在连接，请稍候…",sizeof(status_text));render();return;
    }
    if(strlen(password)>0&&strlen(password)<8){strlcpy(status_text,"密码至少需要 8 位",sizeof(status_text));render();return;}
    if(wifi_connected){auto_connecting=false;connection_attempt_pending=false;ignore_disconnect_once=true;esp_wifi_disconnect();vTaskDelay(pdMS_TO_TICKS(120));}
    begin_connect_credentials(false);
}
static void connect_saved_network(int index){
    if(index<0||index>=saved_count)return;
    strlcpy(selected_ssid,saved_networks[index].ssid,sizeof(selected_ssid));
    strlcpy(password,saved_networks[index].pass,sizeof(password));
    if(!wifi_enabled || !wifi_driver_started){
        if(!wifi_start_driver()){
            wifi_enabled=false;nvs_save_enabled(false);render();return;
        }
        wifi_enabled=true;nvs_save_enabled(true);
    }
    if(wifi_connected){
        auto_connecting=false;connection_attempt_pending=false;reconnect_due_us=0;ignore_disconnect_once=true;
        esp_err_t de=esp_wifi_disconnect();
        if(de!=ESP_OK && de!=ESP_ERR_WIFI_NOT_CONNECT)ESP_LOGW(TAG,"disconnect before switch: %s",esp_err_to_name(de));
        vTaskDelay(pdMS_TO_TICKS(180));
    }
    page_before_connect=PAGE_SAVED;begin_connect_credentials(false);
}


static void go_back(void){
    /* 连接中页面先回到发起连接的页面；密码页、Wi-Fi页均按实际进入路径返回。 */
    if(page==PAGE_CONNECTING){
        page=(page_before_connect==PAGE_SAVED)?PAGE_SAVED:PAGE_PASSWORD;
        render();return;
    }
    if(page==PAGE_HOME){return;}
    page=nav_pop_or(PAGE_HOME);
    render();
}
static void password_add(char ch){size_t n=strlen(password);if(n<KEY_MAX){password[n]=ch;password[n+1]=0;}}
static void password_backspace(void){size_t n=strlen(password);if(n)password[n-1]=0;}

void app_main(void){
    /* ESP-IDF SNTP 提供 UTC；POSIX localtime_r 通过 TZ 转换为北京时间。 */
    setenv("TZ","CST-8",1);
    tzset();
    lcd_init_lvgl();ui_fonts_init();touch_init();touch_register_lvgl();wifi_init_once();nvs_load_ui_settings();
    ui_refresh();
    if(wifi_enabled){
        if(wifi_start_driver()){
            if(load_last_credentials())begin_connect_credentials(true);
            else{strlcpy(status_text,"无线已启动，正在扫描",sizeof(status_text));render();start_scan_if_ready();}
        }else{wifi_enabled=false;nvs_save_enabled(false);wifi_connected=false;render();}
    }
    while(1){
        /* U 盘模式：LVGL 完全停手，避免与 flash 写入抢 cache 导致死机 */
        if(usb_mode){
            usb_disk_poll_exit();
            if(!usb_disk_active()){
                usb_mode=false;
                page=PAGE_USB_DISK;
                render();
            }
            vTaskDelay(pdMS_TO_TICKS(60));
            continue;
        }
        wifi_process_events();
        if(ui_dirty)ui_refresh();
        int64_t now_us=esp_timer_get_time();
        if(now_us>=mem_log_due_us){
            UBaseType_t stack_left=uxTaskGetStackHighWaterMark(NULL);
            size_t psram_free=heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
            size_t internal_free=heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
            ESP_LOGI(TAG,"stack watermark=%u | PSRAM free=%zu | internal free=%zu",
                     (unsigned)stack_left,psram_free,internal_free);
            mem_log_due_us=now_us+10000000LL;
        }
        static int64_t clock_due_us=0;
        if(now_us>=clock_due_us){ ui_clock_tick(); clock_due_us=now_us+1000000LL; }
        uint32_t wait_ms=lv_timer_handler();
        if(wait_ms>6){wait_ms=6;}
        if(wait_ms<1){wait_ms=1;}
        vTaskDelay(pdMS_TO_TICKS(wait_ms));
    }
}
