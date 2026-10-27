/* Explicit bench-test option. Excluded from production builds by default. */
#include "sdkconfig.h"
#if CONFIG_TINYRT_TEST_CONSOLE
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_rom_crc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "svc_apps.h"
#include "svc_accessory.h"
#include "svc_ota.h"
#include "svc_ota_transport.h"
#include "svc_settings.h"
#include "svc_power.h"
#include "app_frame.h"
#include "app_bridge.h"
#include "bsp_display.h"
#include "svc_apps_test_input.h"
#include "svc_apps_test_internal.h"
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
static portMUX_TYPE alloc_lock = portMUX_INITIALIZER_UNLOCKED;
size_t svc_apps_test_failed_size;
uint32_t svc_apps_test_failed_caps, svc_apps_test_failed_count;
const char *svc_apps_test_failed_function;
/* Only the console task owns these counters and the bounded output buffer. */
uint32_t svc_apps_test_tx_failures, svc_apps_test_tx_retries, svc_apps_test_tx_format_failures;
bool svc_apps_test_diagnostic_reply(const char *format, ...) {
    char output[512];
    /* A partial ordinary log line must not hide this record's prefix. */
    output[0] = '\n';
    va_list args;
    va_start(args, format);
    int n = vsnprintf(output + 1, sizeof(output) - 1, format, args);
    va_end(args);
    if (n < 0 || (size_t)n >= sizeof(output) - 1) {
        svc_apps_test_tx_format_failures++;
        svc_apps_test_tx_failures++;
        return false;
    }
    size_t length = (size_t)n + 1, sent = 0;
    int64_t deadline = esp_timer_get_time() + 250000;
    while (sent < length) {
        if (esp_timer_get_time() >= deadline) break;
        /* IDF queues the complete buffer or returns zero. One submission keeps
         * each record contiguous even while ESP_LOG writes individual bytes.
         * Handle positive short writes defensively without repeating the prefix. */
        int written = usb_serial_jtag_write_bytes(output + sent, length - sent, 0);
        if (written < 0 || (size_t)written > length - sent) break;
        sent += (size_t)written;
        if (sent == length) return true;
        svc_apps_test_tx_retries++;
        vTaskDelay(1);
    }
    svc_apps_test_tx_failures++;
    return false;
}
esp_err_t svc_apps_test_motion(bool enabled,int32_t x,int32_t y,int32_t z);
static void failed_alloc(size_t size, uint32_t caps, const char *function) {
    portENTER_CRITICAL(&alloc_lock);
    svc_apps_test_failed_size = size; svc_apps_test_failed_caps = caps; svc_apps_test_failed_function = function; svc_apps_test_failed_count++;
    portEXIT_CRITICAL(&alloc_lock);
}
void svc_apps_test_command(const char *line, tinyrt_frame_t *frame, svc_apps_snapshot_t *s) {
    int32_t touch_x=0,touch_y=0,pointer_kind=0;
    svc_apps_snapshot_get(s);
    if (!strncmp(line, "APP_TEST_LAUNCH ", 16) || !strncmp(line,"APP_TEST_REMOVE ",16)) {
        const char *id = line + 16;
        bool remove=line[9]=='R';
        esp_err_t err = ESP_ERR_NOT_FOUND;
        uint32_t session = 0;
        if (!*id || strchr(id, ' ') || strlen(id) >= sizeof(s->apps[0].app.id.app_id))
            err = ESP_ERR_INVALID_ARG;
        else for (unsigned i = 0; i < s->count; i++) {
            if (!strcmp(id, s->apps[i].app.id.app_id)) {
                err = remove ? svc_apps_uninstall(&s->apps[i].app.id,&session)
                             : svc_apps_launch(&s->apps[i].app.id, &session);
                break;
            }
        }
        svc_apps_test_diagnostic_reply("APP_TEST %s err=%d session=%lu\n",remove?"REMOVE":"LAUNCH", err, (unsigned long)session);
    }
    else if (!strncmp(line,"APP_TEST_MOTION ",16)) {
        int32_t values[3];
        esp_err_t err=ESP_ERR_INVALID_ARG;
        if (!strcmp(line+16,"off")) err=svc_apps_test_motion(false,0,0,0);
        else if (svc_apps_test_motion_parse(line+16,values))
            err=svc_apps_test_motion(true,values[0],values[1],values[2]);
        svc_apps_test_diagnostic_reply("APP_TEST MOTION err=%d\n",err);
    }
    else if (!strncmp(line,"APP_TEST_PAD ",13)) {
        uint32_t buttons=0;int32_t sticks=0,arg=0;
        esp_err_t err=ESP_ERR_INVALID_ARG;
        if (!strcmp(line+13,"off")) err=svc_apps_gamepad(0,0,0);
        else if (svc_apps_test_pad_parse(line+13,&buttons,&sticks,&arg)) err=svc_apps_gamepad(buttons,sticks,arg);
        svc_apps_test_diagnostic_reply("APP_TEST PAD err=%d\n",err);
    }
    else if (!strcmp(line,"APP_TEST_ACC_STATS")) {
        svc_accessory_stats_t st={0};
        uint32_t avg=0,max=0;
        esp_err_t err=svc_accessory_stats_get(&st);
        (void)svc_apps_gamepad_latency_get(&avg,&max);
        svc_apps_test_diagnostic_reply("APP_TEST ACC err=%d phase=%lu crc_err=%lu len_err=%lu ver_err=%lu unknown_type=%lu "
            "seq_gap=%lu rate_drop=%lu overflow=%lu cobs_err=%lu deliver_avg_us=%lu deliver_max_us=%lu\n",err,
            (unsigned long)st.phase,(unsigned long)st.crc_err,(unsigned long)st.len_err,(unsigned long)st.ver_err,
            (unsigned long)st.unknown_type,(unsigned long)st.seq_gap,(unsigned long)st.rate_drop,
            (unsigned long)st.overflow,(unsigned long)st.cobs_err,(unsigned long)avg,(unsigned long)max);
    }
    else if (!strcmp(line, "APP_TEST_POWER_LOCK") || !strcmp(line, "APP_TEST_POWER_UNLOCK") ||
             !strcmp(line, "APP_TEST_POWER_INFO")) {
        int action = !strcmp(line, "APP_TEST_POWER_LOCK") ? 15 :
                     !strcmp(line, "APP_TEST_POWER_UNLOCK") ? 16 : 17;
        svc_apps_test_diagnostic_reply("APP_TEST POWER queued=%d err=%d\n", action,
                         app_event_post(APP_EVT_TEST_APPS, &action, sizeof(action)));
    }
    else if (!strncmp(line, "APP_TEST_LOCK_TIME ", 19)) {
        int seconds = atoi(line + 19);
        svc_apps_test_diagnostic_reply("APP_TEST LOCK_TIME err=%d seconds=%d\n",
                         svc_settings_lock_timeout_set(seconds), svc_settings_lock_timeout_get());
    }
    else if (!strcmp(line, "APP_TEST_OTA_START"))
        svc_apps_test_diagnostic_reply("APP_TEST OTA_START err=%d\n", svc_ota_enable(true));
    else if (!strcmp(line, "APP_TEST_OTA_STOP"))
        svc_apps_test_diagnostic_reply("APP_TEST OTA_STOP err=%d\n", svc_ota_disable());
    else if (!strcmp(line,"APP_TEST_OTA_INFO")) {
        svc_ota_status_t status;
        esp_err_t err=svc_ota_status_get(&status);
        if(err==ESP_OK)
            svc_apps_test_diagnostic_reply("APP_TEST OTA_INFO transport=%d state=%d connected=%d\n",
                             status.transport,status.state,status.connected);
        else svc_apps_test_diagnostic_reply("APP_TEST OTA_INFO err=%d\n",err);
    }
    else if (!strcmp(line, "APP_TEST_HALL") || !strcmp(line, "APP_TEST_ADD") ||
             !strcmp(line, "APP_TEST_OPEN") || !strcmp(line, "APP_TEST_UI") ||
             !strcmp(line, "APP_TEST_REPAIR") || !strcmp(line, "APP_TEST_HOME") ||
             !strcmp(line, "APP_TEST_PANEL") || !strcmp(line, "APP_TEST_TRANSFER") ||
             !strcmp(line, "APP_TEST_CANCEL_TRANSFER")) {
        int action = !strcmp(line, "APP_TEST_HALL") ? 0 : !strcmp(line, "APP_TEST_ADD") ? 1 :
                     !strcmp(line, "APP_TEST_OPEN") ? 2 : !strcmp(line, "APP_TEST_UI") ? 3 :
                     !strcmp(line, "APP_TEST_REPAIR") ? 4 : !strcmp(line, "APP_TEST_HOME") ? 7 :
                     !strcmp(line, "APP_TEST_PANEL") ? 8 : !strcmp(line, "APP_TEST_TRANSFER") ? 9 : 10;
        svc_apps_test_diagnostic_reply("APP_TEST UI queued=%d err=%d\n", action, app_event_post(APP_EVT_TEST_APPS, &action, sizeof(action)));
    }
    else if (!strcmp(line,"APP_TEST_DIRECT 0") || !strcmp(line,"APP_TEST_DIRECT 1")) {
        bsp_display_direct_enabled_set(line[16]=='1');
        svc_apps_test_diagnostic_reply("APP_TEST DIRECT enabled=%d active=%d\n",bsp_display_direct_enabled_get(),bsp_display_direct_active_get());
    }
    else if (!strncmp(line,"APP_TEST_SCRATCH ",17)) {
        uint32_t rows=!strcmp(line,"APP_TEST_SCRATCH 8")?8:!strcmp(line,"APP_TEST_SCRATCH 16")?16:!strcmp(line,"APP_TEST_SCRATCH 32")?32:0;
        svc_apps_test_diagnostic_reply("APP_TEST SCRATCH_SET rows=%lu err=%d\n",(unsigned long)rows,app_frame_scratch_max_rows_set(rows));
    }
    else if (!strcmp(line, "APP_TEST_STATUS")) {
        svc_apps_test_diagnostic_reply("APP_TEST DIRECT enabled=%d active=%d\n",bsp_display_direct_enabled_get(),bsp_display_direct_active_get());
        app_frame_scratch_status_t scratch;
        app_frame_scratch_status_get(&scratch);
        svc_apps_test_diagnostic_reply("APP_TEST SCRATCH active=%lu bytes=%lu peak=%lu allocs=%lu frees=%lu max_rows=%lu before_free=%lu before_largest=%lu allocated_free=%lu allocated_largest=%lu released_free=%lu released_largest=%lu\n",
            (unsigned long)scratch.active_allocations,(unsigned long)scratch.active_bytes,(unsigned long)scratch.peak_bytes,
            (unsigned long)scratch.allocations,(unsigned long)scratch.frees,(unsigned long)scratch.max_rows,
            (unsigned long)scratch.before_free,(unsigned long)scratch.before_largest,(unsigned long)scratch.allocated_free,
            (unsigned long)scratch.allocated_largest,(unsigned long)scratch.released_free,(unsigned long)scratch.released_largest);
        svc_apps_connection_t c;
        svc_apps_connection_get(&c);
        svc_apps_receive_status_t receive;
        svc_apps_receive_status_get(&receive);
        svc_apps_test_diagnostic_reply("APP_TEST RECEIVE listening=%d state=%d received=%lu total=%lu error=%d queried=%d\n",
               receive.listening, receive.state, (unsigned long)receive.received,
               (unsigned long)receive.total, receive.error, receive.queried);
        svc_apps_test_diagnostic_reply("APP_TEST STATUS ready=%d state=%d session=%lu count=%lu error=%d heap=%lu internal=%lu "
               "connected=%d authenticated=%d bonded=%d window=%d pin_visible=%d pin=%06lu\n",
               s->ready, s->state, (unsigned long)s->session, (unsigned long)s->count, s->error,
               (unsigned long)esp_get_free_heap_size(),
               (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), c.connected, c.authenticated,
               c.bonded, c.pairing_open, c.passkey_visible, (unsigned long)c.passkey);
        size_t size; uint32_t caps, count; const char *function;
        portENTER_CRITICAL(&alloc_lock);
        size=svc_apps_test_failed_size;caps=svc_apps_test_failed_caps;count=svc_apps_test_failed_count;function=svc_apps_test_failed_function;
        portEXIT_CRITICAL(&alloc_lock);
        svc_apps_test_diagnostic_reply("APP_TEST HEAP internal8=%lu largest8=%lu dma=%lu largest_dma=%lu failures=%lu last_size=%lu caps=%lx function=%s tx_failures=%lu tx_retries=%lu tx_format_failures=%lu error_text=%s\n",
               (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
               (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
               (unsigned long)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA),
               (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA),
               (unsigned long)count,(unsigned long)size,(unsigned long)caps,function?function:"none",
               (unsigned long)svc_apps_test_tx_failures,(unsigned long)svc_apps_test_tx_retries,(unsigned long)svc_apps_test_tx_format_failures,s->error_text);
        for (unsigned i = 0; i < s->count; i++)
            svc_apps_test_diagnostic_reply("APP_TEST APP id=%s version=%lu size=%lu selected_backend=%d fallback_reason=%d\n", s->apps[i].app.id.app_id,
                   (unsigned long)s->apps[i].app.id.version, (unsigned long)s->apps[i].app.package_size,
                   s->apps[i].execution_kind,s->apps[i].fallback_reason);
    } else if (svc_apps_test_pointer_parse(line,&pointer_kind,&touch_x,&touch_y))
        svc_apps_test_diagnostic_reply("APP_TEST POINTER err=%d kind=%ld x=%ld y=%ld\n",
               svc_apps_input(s->session,pointer_kind,touch_x,touch_y),(long)pointer_kind,(long)touch_x,(long)touch_y);
    else if (svc_apps_test_touch_parse(line, &touch_x, &touch_y))
        svc_apps_test_diagnostic_reply("APP_TEST TOUCH err=%d x=%ld y=%ld\n", svc_apps_touch(s->session, touch_x, touch_y), (long)touch_x, (long)touch_y);
    else if (!strcmp(line,"APP_TEST_KEY 0") || !strcmp(line,"APP_TEST_KEY 1")) {
        svc_apps_test_diagnostic_reply("APP_TEST KEY err=%d\n",svc_apps_input(s->session,6,1,line[13]-'0'));
    }
    else if (!strcmp(line, "APP_TEST_BACK")) {
        svc_apps_test_diagnostic_reply("APP_TEST BACK err=%d\n", app_event_post(svc_apps_user_key_owned()?APP_EVT_BUTTON_LONG:APP_EVT_BUTTON_SHORT, NULL, 0));
    } else if (!strcmp(line, "APP_TEST_STOP")) {
        svc_apps_stop(0);
        svc_apps_test_diagnostic_reply("APP_TEST STOP queued=1\n");
    } else if (!strcmp(line, "APP_TEST_FRAME")) {
        uint32_t seq = 0;
        esp_err_t e = svc_apps_frame_get(s->session, 0, frame, &seq);
        svc_apps_test_diagnostic_reply("APP_TEST FRAME err=%d session=%lu sequence=%lu count=%lu\n", e, (unsigned long)s->session,
               (unsigned long)seq, e == ESP_OK ? (unsigned long)frame->count : 0ul);
        if (e == ESP_OK)
            svc_apps_test_diagnostic_reply("APP_TEST PIXELS bytes=%lu crc=%08lx time_ms=%llu\n",(unsigned long)frame->pixel_bytes,
                   (unsigned long)esp_rom_crc32_le(0,frame->pixels,frame->pixel_bytes),
                   (unsigned long long)(esp_timer_get_time()/1000));
        if (e == ESP_OK && frame->gfx_bytes) {
            svc_apps_test_diagnostic_reply("APP_TEST GFX bytes=%lu crc=%08lx resource_bytes=%lu\n",
                (unsigned long)frame->gfx_bytes,
                (unsigned long)esp_rom_crc32_le(0,frame->gfx_records,frame->gfx_bytes),
                (unsigned long)tinyrt_gfx_memory_used());
            for (uint32_t offset=0;offset+sizeof(tinyrt_gfx_record_t)<=frame->gfx_bytes;) {
                tinyrt_gfx_record_t record;
                memcpy(&record,frame->gfx_records+offset,sizeof(record));
                if (record.size<sizeof(record)||record.size>frame->gfx_bytes-offset) break;
                if (record.op==TINYRT_GFX_GRID && record.size>=sizeof(tinyrt_gfx_grid_t)) {
                    tinyrt_gfx_grid_t grid;
                    memcpy(&grid,frame->gfx_records+offset,sizeof(grid));
                    uint64_t cells=(uint64_t)grid.cols*grid.rows;
                    if(grid.cols && cells<=record.size-sizeof(grid)) {
                        uint32_t count=0,sx=0,sy=0;
                        const uint8_t *indices=frame->gfx_records+offset+sizeof(grid);
                        for(uint32_t i=0;i<(uint32_t)cells;i++) if(indices[i]>1) {
                            count++;sx+=i%grid.cols;sy+=i/grid.cols;
                        }
                        svc_apps_test_diagnostic_reply("APP_TEST GRID active_gt1=%lu center_x100=%lu center_y100=%lu\n",
                            (unsigned long)count,(unsigned long)(count?sx*100/count:0),
                            (unsigned long)(count?sy*100/count:0));
                    }
                }
                offset+=record.size;
            }
        }
        if (e == ESP_OK && frame->pixel_bytes == 256u*240u*2u) {
            /* Left-only background ROI excludes the fixed-x jumping hero. */
            uint32_t crc=0;
            for(unsigned row=128;row<176;row++)
                crc=esp_rom_crc32_le(crc,frame->pixels+256u*row*2u,80u*2u);
            svc_apps_test_diagnostic_reply("APP_TEST BACKGROUND crc=%08lx\n",(unsigned long)crc);
        }
        if (e == ESP_OK)
            for (unsigned i = 0; i < frame->count; i++) {
                const tinyrt_draw_command_t *c = &frame->commands[i];
                if (c->kind == TINYRT_DRAW_TEXT || c->kind == TINYRT_DRAW_TEXT_BOX)
                    svc_apps_test_diagnostic_reply("APP_TEST TEXT x=%ld y=%ld rgb=%06lx text=%s\n", (long)c->x, (long)c->y,
                           (unsigned long)c->rgb, c->text);
                if (c->kind == TINYRT_DRAW_ROUND_RECT)
                    svc_apps_test_diagnostic_reply("APP_TEST BUTTON x=%ld y=%ld rgb=%06lx\n",(long)c->x,(long)c->y,(unsigned long)c->rgb);
            }
        tinyrt_frame_release(frame);
    } else
        svc_apps_test_diagnostic_reply("APP_TEST UNKNOWN\n");
}
static void console(void *arg) {
    (void)arg;
    tinyrt_frame_t *frame = app_frame_alloc();
    svc_apps_snapshot_t *snapshot = svc_apps_snapshot_alloc();
    if (!frame || !snapshot) {
        if(frame) tinyrt_frame_release(frame);
        free(frame); svc_apps_snapshot_free(snapshot);
        vTaskDelete(NULL);
        return;
    }
    char line[80];
    unsigned used = 0;
    bool discard = false;
    svc_apps_test_diagnostic_reply("APP_TEST READY development_only=1\n");
    for (;;) {
        if (svc_ota_usb_poll()) {
            used = 0;
            discard = false;
            continue;
        }
        char c;
        // The product console uses UART as primary; USB secondary has no stdin route.
        int n = svc_ota_usb_console_read(&c, 1, pdMS_TO_TICKS(10));
        if (n == 1) {
            if (c == '\n') {
                if (!discard && used) {
                    line[used] = 0;
                    svc_apps_test_command(line, frame, snapshot);
                }
                used = 0;
                discard = false;
            } else if (c != '\r') {
                if (used + 1 < sizeof(line))
                    line[used++] = c;
                else
                    discard = true;
            }
        } else {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
}
void svc_apps_test_start(void) {
    heap_caps_register_failed_alloc_callback(failed_alloc);
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    /* At least two maximum diagnostic records, without growing the RX buffer. */
    cfg.tx_buffer_size = 1024;
    cfg.rx_buffer_size = 4096;
    if (!usb_serial_jtag_is_driver_installed() && usb_serial_jtag_driver_install(&cfg) != ESP_OK)
        return;
    usb_serial_jtag_vfs_use_driver();
    usb_serial_jtag_vfs_set_rx_line_endings(ESP_LINE_ENDINGS_LF);
    /* USB OTA 由此任务 poll，FINISH 的 RSA 验签需要与 BLE host 相同的栈预算。 */
    xTaskCreate(console, "app_test", 12288, NULL, 3, NULL);
}
#endif
