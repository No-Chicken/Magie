#include "svc_ota_wire.h"
#include "svc_apps_receiver.h"
#include "svc_usb_input.h"
#include "acc_frame.h"
#include "acc_wipe.h"
#include "svc_transfer_internal.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#define HEADER_SIZE 14U
#define FRAME_MAX (HEADER_SIZE+OTA_WIRE_MAX+4U)
/* 只开输入模式时只收 ACC：最大一帧内帧加 EEOT 头尾。 */
#define INPUT_FRAME_MAX (HEADER_SIZE+ACC_FRAME_MAX+4U)
#define INPUT_STACK 4096
#define TRANSFER_STACK 12288
static const char *TAG="ota_usb";
static SemaphoreHandle_t lock;
/* enabled：固件 / 应用接收页打开；input：前台应用运行，只应答 ACC。 */
static atomic_bool enabled,input;
/* buffer 指向当前接收缓冲：接收页打开时为 32 KiB 的 transfer_buffer，只开输入时为静态小缓冲。 */
static uint8_t *buffer,*transfer_buffer;
static uint8_t input_buffer[INPUT_FRAME_MAX];
static size_t used,capacity;
static int64_t last_byte,frame_started,disconnected_since;
static svc_ota_wire_t wire={.channel=SVC_TRANSFER_USB};
static portMUX_TYPE init_lock=portMUX_INITIALIZER_UNLOCKED;
#if !CONFIG_MAGIE_EEDB
/* 接收任务按需创建，两种模式都关闭后自行退出并卸载驱动。只为输入创建的任务用小栈。 */
static TaskHandle_t worker;
static bool worker_small;
#endif

static bool active(void) {return atomic_load(&enabled) || atomic_load(&input);}
static bool ensure_lock(void) {
    if(lock) return true;
    SemaphoreHandle_t created=xSemaphoreCreateMutex();
    if(!created) return false;
    portENTER_CRITICAL(&init_lock);
    if(!lock) {lock=created;created=NULL;}
    portEXIT_CRITICAL(&init_lock);
    if(created) vSemaphoreDelete(created);
    return true;
}
/* 驱动一次入队整帧，日志不能插入帧内。不要持接收锁等待 stdio 全局锁。 */
static void reply(uint8_t type,uint32_t sequence,const uint8_t *payload,size_t length) {
    uint8_t frame[HEADER_SIZE+4+254+4];
    memcpy(frame,"EEOT",4);frame[4]=1;frame[5]=type|0x80;
    svc_ota_wire_put(frame+6,sequence);svc_ota_wire_put(frame+10,length);
    memcpy(frame+HEADER_SIZE,payload,length);
    svc_ota_wire_put(frame+HEADER_SIZE+length,esp_rom_crc32_le(0,frame+4,HEADER_SIZE-4+length));
    int64_t deadline=esp_timer_get_time()+1000000;
    while(esp_timer_get_time()<deadline) {
        int sent=usb_serial_jtag_write_bytes(frame,HEADER_SIZE+length+4,0);
        if(sent==(int)(HEADER_SIZE+length+4)) return;
        /* 驱动只接受整个缓冲区或零；异常短写放弃，由客户端重试。 */
        if(sent!=0) return;
        vTaskDelay(1);
    }
}
static void resync(void) {
    size_t shift=1;
    while(shift+4<=used && memcmp(buffer+shift,"EEOT",4)) shift++;
    if(shift+4>used) shift=used>3?used-3:1;
    used-=shift;memmove(buffer,buffer+shift,used);
}
static void parse(void) {
    while(used>=4) {
        if(memcmp(buffer,"EEOT",4)) {
            resync();continue;
        }
        if(used<HEADER_SIZE) return;
        uint32_t length=svc_ota_wire_u32(buffer+10);
        if(buffer[4]!=1 || length>OTA_WIRE_MAX || HEADER_SIZE+length+4>capacity) {
            resync();continue;
        }
        size_t total=HEADER_SIZE+length+4;
        if(used<total) return;
        uint32_t crc=esp_rom_crc32_le(0,buffer+4,HEADER_SIZE-4+length);
        if(crc!=svc_ota_wire_u32(buffer+HEADER_SIZE+length)) {
#if CONFIG_MAGIE_EEDB
            /* 调试桥已确定外层帧边界，坏帧整体丢弃。 */
            used=0;return;
#else
            resync();continue;
#endif
        }
        uint8_t ack[4+254];size_t ack_size=16;
        bool acc=buffer[5]==OTA_ACC;
        if(acc) ack_size=svc_usb_input_request(buffer+HEADER_SIZE,length,ack,sizeof(ack));
        /* 只开输入模式时不应答传输请求，与接收页没打开时一样，网页和 APP 的判断不变。 */
        else if(!enabled) ack_size=0;
        else if(buffer[5]==OTA_INFO) ack_size=svc_ota_wire_info(length,ack,sizeof(ack));
        else if(buffer[5]==OTA_RESULT_ACK) {
            esp_err_t result=ESP_ERR_INVALID_ARG;
            if(length==72) {
                const uint8_t *p=buffer+HEADER_SIZE;
                tinyrt_app_info_t app={0};
                memcpy(app.id.app_id,p,32);app.id.version=svc_ota_wire_u32(p+32);
                memcpy(app.id.sha256,p+36,32);app.package_size=svc_ota_wire_u32(p+68);
                result=svc_apps_receive_confirm(&app);
            }
            svc_ota_wire_put(ack,result);ack_size=4;
        }
        else if(buffer[5]==OTA_MANAGEMENT) {
            uint16_t size=254;
            uint8_t op=length?buffer[HEADER_SIZE]:0;
            uint16_t status=TINYRT_INVALID_ARGUMENT;
            if(length && length<=257 && svc_apps_owns_ble() && (op==0x10 || op==0x12 || op==0x13 || op==0x19 || op==0x1b || op==0x1f || op==0x20))
                status=svc_transfer_management(SVC_TRANSFER_USB,op,buffer+HEADER_SIZE+1,length-1,ack+4,&size);
            else size=0;
            svc_ota_wire_put(ack,status);ack_size=4+size;
        }
        else if(buffer[5]==OTA_START && svc_usb_input_active()) {
            /* 有线输入会话期间拒收固件、素材和应用包，与 BLE 输入窗口相同。网页和 APP 把 0x107
             * 当作「等徽章上的操作结束再重试」；0x103 会被误读成「没进接收页」。 */
            memset(ack,0,16);svc_ota_wire_put(ack,ESP_ERR_TIMEOUT);
        }
        else svc_ota_wire_request(&wire,buffer[5],buffer+HEADER_SIZE,length,ack);
        if(ack_size) reply(buffer[5],svc_ota_wire_u32(buffer+6),ack,ack_size);
        used-=total;memmove(buffer,buffer+total,used);
        /* 输入帧和应答可能带文字（含密码），用完清零。 */
        if(acc) {acc_wipe(buffer+used,total);acc_wipe(ack,sizeof(ack));}
    }
}
/* 持锁调用：喂入一批字节（可为 0），并推进半帧、断线与会话超时。 */
static void ingest_locked(const uint8_t *incoming,int n) {
    int64_t now=esp_timer_get_time();
    if(used && (now-last_byte>5000000 || now-frame_started>10000000)) {
        ESP_LOGW(TAG,"partial frame timeout: used=%u offset=%lu",(unsigned)used,(unsigned long)wire.offset);
        /* 丢弃半帧后允许发送端重试；会话仅由独立的 45 秒超时终止。 */
        used=0;
    }
    if(n>0) {
        last_byte=esp_timer_get_time();
        for(int i=0;i<n;i++) {
            if(used==capacity) used=0;
            if(!used) frame_started=last_byte;
            buffer[used++]=incoming[i];
            parse();
        }
    }
    /* SOF 检测可能短暂误报；持续断开且没有数据 1 秒才结束会话。 */
    now=esp_timer_get_time();
    if(n>0 || usb_serial_jtag_is_connected()) disconnected_since=0;
    else if(!disconnected_since) disconnected_since=now;
    else if(now-disconnected_since>=1000000 && enabled) {
        if(wire.state==1) {
            ESP_LOGW(TAG,"USB disconnected: offset=%lu buffered=%u",(unsigned long)wire.offset,(unsigned)used);
            svc_ota_wire_reset(&wire);used=0;
        }
        svc_transfer_disconnected(SVC_TRANSFER_USB);
    }
    if(enabled) {svc_transfer_expire();svc_ota_wire_expire(&wire);}
    /* 有线输入的超时与心跳；主机离开由 350 ms 超时判定。 */
    if(input) svc_usb_input_tick();
}
#if CONFIG_MAGIE_EEDB
void svc_ota_usb_ingest(const uint8_t *data,size_t length,bool first) {
    if(!lock || !active()) return;
    xSemaphoreTake(lock,portMAX_DELAY);
    if(active()) {
        ingest_locked(NULL,0);
        /* 窗口在帧中间打开或半帧过期时，等下一个完整头。 */
        if(length && (first || used)) {
            last_byte=esp_timer_get_time();disconnected_since=0;
            if(first) {used=0;frame_started=last_byte;}
            if(length<=capacity-used) {
                memcpy(buffer+used,data,length);used+=length;
                if(used>=HEADER_SIZE && used==HEADER_SIZE+svc_ota_wire_u32(buffer+10)+4) parse();
            } else used=0;
        }
    }
    xSemaphoreGive(lock);
}
#else
bool svc_ota_usb_ingest(const uint8_t *data,int length) {
    if(!lock || !active()) return false;
    xSemaphoreTake(lock,portMAX_DELAY);
    bool owned=active();
    if(owned) ingest_locked(data,length);
    xSemaphoreGive(lock);
    return owned;
}
#endif
/* 持锁调用：按模式选接收缓冲。transfer 需要 32 KiB，只开输入时用静态小缓冲，都关时不占。 */
static esp_err_t select_buffer_locked(bool transfer,bool in) {
    uint8_t *want=NULL;size_t cap=0;
    if(transfer) {
        if(!transfer_buffer) transfer_buffer=malloc(FRAME_MAX);
        if(!transfer_buffer) return ESP_ERR_NO_MEM;
        want=transfer_buffer;cap=FRAME_MAX;
    } else if(in) {
        want=input_buffer;cap=sizeof(input_buffer);
    }
    if(want!=buffer) {
        if(buffer) acc_wipe(buffer,used);
        used=0;
    }
    buffer=want;capacity=cap;
    if(!transfer) {free(transfer_buffer);transfer_buffer=NULL;}
    return ESP_OK;
}
#if !CONFIG_MAGIE_EEDB
/* 持锁调用：最后一个接收任务退出时卸载驱动，归还环形缓冲。
 * 卸载不关 USB 时钟和 PHY，枚举不变，电脑上的 COM 口不会消失。 */
static void release_driver_locked(void) {
#if !CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG_ENABLED
    if(usb_serial_jtag_is_driver_installed()) (void)usb_serial_jtag_driver_uninstall();
#endif
}
static void receive_task(void *arg) {
    (void)arg;
    TaskHandle_t self=xTaskGetCurrentTaskHandle();
    for(;;) {
        xSemaphoreTake(lock,portMAX_DELAY);
        /* 退出与否在锁内决定：被大栈任务接替，或两种模式都关了。 */
        if(worker!=self) {xSemaphoreGive(lock);break;}
        if(!active()) {worker=NULL;release_driver_locked();xSemaphoreGive(lock);break;}
        uint8_t incoming[256];
        ingest_locked(incoming,usb_serial_jtag_read_bytes(incoming,sizeof(incoming),pdMS_TO_TICKS(10)));
        acc_wipe(incoming,sizeof(incoming));
        xSemaphoreGive(lock);
    }
    vTaskDelete(NULL);
}
#endif
/* 持锁调用：驱动和（发布版）接收任务。FINISH 同步执行 RSA 验签，接收页需要 12 KiB 栈；
 * 输入只处理 64 字节内帧，4 KiB 与 pogo 外设任务相同。 */
static esp_err_t prepare_locked(bool transfer) {
    (void)transfer;
    if(!usb_serial_jtag_is_driver_installed()) {
        usb_serial_jtag_driver_config_t config=USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
        config.rx_buffer_size=4096;config.tx_buffer_size=1024;
        esp_err_t err=usb_serial_jtag_driver_install(&config);
        if(err!=ESP_OK) return err;
#if CONFIG_VFS_SUPPORT_IO && CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG_ENABLED
        usb_serial_jtag_vfs_use_driver();
#endif
    }
#if !CONFIG_MAGIE_EEDB
    if(!worker || (transfer && worker_small)) {
        TaskHandle_t created=NULL;
        if(xTaskCreate(receive_task,"ota_usb",transfer?TRANSFER_STACK:INPUT_STACK,NULL,3,&created)!=pdPASS) {
            if(!worker) release_driver_locked();
            return ESP_ERR_NO_MEM;
        }
        /* 旧的小栈任务下一轮发现被接替后自行退出。 */
        worker=created;worker_small=!transfer;
    }
#endif
    return ESP_OK;
}
esp_err_t svc_ota_usb_start(void) {
    if(!ensure_lock()) return ESP_ERR_NO_MEM;
    xSemaphoreTake(lock,portMAX_DELAY);
    esp_err_t err=ESP_OK;
    if(enabled) goto done;
    err=select_buffer_locked(true,input);
    if(err==ESP_OK) err=prepare_locked(true);
    if(err!=ESP_OK) {(void)select_buffer_locked(false,input);goto done;}
    svc_ota_wire_reset(&wire);used=0;disconnected_since=0;
    enabled=true;
done:
    xSemaphoreGive(lock);return err;
}
esp_err_t svc_ota_usb_stop(void) {
    if(!lock) return ESP_OK;
    /* 先关轮询入口，避免接收任务在另一核反复抢回锁，饿死等待退出的 UI。 */
    atomic_store(&enabled,false);
    /* 与接收任务共用锁：返回时已经没有正在写入的请求。任务看到两种模式都关后退出。 */
    xSemaphoreTake(lock,portMAX_DELAY);
    enabled=false;svc_ota_wire_reset(&wire);disconnected_since=0;
    (void)select_buffer_locked(false,input);
    xSemaphoreGive(lock);return ESP_OK;
}
esp_err_t svc_ota_usb_input(bool on) {
    if(!ensure_lock()) return ESP_ERR_NO_MEM;
    if(!on) atomic_store(&input,false);
    xSemaphoreTake(lock,portMAX_DELAY);
    esp_err_t err=ESP_OK;
    if(on && !input) {
        err=prepare_locked(false);
        if(err==ESP_OK) {
            input=true;
            (void)select_buffer_locked(enabled,true);
        }
    } else if(!on) {
        input=false;
        (void)select_buffer_locked(enabled,false);
    }
    /* 会话随输入模式开关；svc_usb_input 只取它自己的锁。 */
    svc_usb_input_listen(input);
    xSemaphoreGive(lock);return err;
}
