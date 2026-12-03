#include "svc_apps_text.h"
#include "acc_msg.h"
#include <assert.h>
#include <string.h>

static int64_t now;
int64_t esp_timer_get_time(void) { return now; }
uint32_t esp_random(void) { return UINT32_MAX; }

static void usb_focus_lifecycle(void)
{
    svc_apps_usb_focus_t snapshot = {0};
    uint16_t rev;
    int32_t caret, len, arg;
    char value[256];
    uint8_t data[256] = {0};
    svc_apps_text_session(true);
    assert(svc_apps_text_focus_state(0, 8, NULL, 0, -1, &rev) == 0);
    assert(!svc_apps_text_usb_bind(rev, NULL, 0));
    svc_apps_text_blur_state();
    assert(!svc_apps_text_usb_focus(&snapshot));
    assert(svc_apps_text_focus_state(0, 8, "old", 3, -1, &rev) == 0);
    assert(svc_apps_text_usb_bind(rev, "SSID", 4));
    assert(svc_apps_text_usb_focus(&snapshot) && snapshot.token && snapshot.max == 8);
    assert(snapshot.hint_len == 4 && !memcmp(snapshot.hint, "SSID", 4));
    assert(snapshot.len == 3 && !memcmp(snapshot.value, "old", 3));
    uint32_t first = snapshot.token;
    assert(svc_apps_text_focus_state(ACC_FOCUS_SECRET, 8, "hidden", 6, -1, &rev) == 0);
    assert(svc_apps_text_usb_bind(rev, "key", 3));
    memset(&snapshot, 0x5a, sizeof(snapshot));
    assert(svc_apps_text_usb_focus(&snapshot) && snapshot.token != first);
    assert(snapshot.len == 6 && snapshot.flags == ACC_FOCUS_SECRET);
    for (size_t i = 0; i < sizeof(snapshot.value); ++i) assert(snapshot.value[i] == 0);
    uint32_t secret = snapshot.token;
    now += 3000000; /* 人还在输入；BLE 断线不能让这个 USB 焦点消失。 */
    svc_apps_link_changed(3);
    svc_apps_link_changed(0);
    assert(!svc_apps_edit_next(&caret, &len, &arg));
    assert(svc_apps_text_usb_commit(first, data, 0) == ACC_TEXT_BUSY);
    assert(svc_apps_text_usb_commit(secret, data, 9) == ACC_TEXT_INVALID);
    data[0] = 0xc0;
    assert(svc_apps_text_usb_commit(secret, data, 1) == ACC_TEXT_INVALID);
    data[0] = '\n';
    assert(svc_apps_text_usb_commit(secret, data, 1) == ACC_TEXT_INVALID);
    memcpy(data, "new", 3);
    data[10] = 1;
    assert(svc_apps_text_usb_commit(secret, data, 3) == ACC_TEXT_INVALID);
    data[10] = 0;
    assert(svc_apps_text_usb_commit(secret, data, 3) == ACC_TEXT_OK);
    svc_apps_link_changed(3);
    svc_apps_link_changed(0);
    assert(svc_apps_text_edit(1, rev, data, 3, -1, ACC_EDIT_COMMIT, &rev) == ACC_TEXT_BUSY);
    assert(svc_apps_edit_next(&caret, &len, &arg) && len == 3 && arg == 0x102);
    uint16_t focus_id = rev;
    assert(svc_apps_text_edit(0, focus_id, data, 3, -1, 0, &rev) == ACC_TEXT_BUSY);
    assert(svc_apps_text_value(value, sizeof(value)) == 3 && !memcmp(value, data, 3));
    assert(!svc_apps_edit_next(&caret, &len, &arg));
    assert(svc_apps_text_usb_commit(secret, data, 3) == ACC_TEXT_BUSY);
    assert(!svc_apps_text_usb_focus(&snapshot));
    /* 同一输入框可以在回调中清空并保留焦点。回调结束前提交的值仍受保护。 */
    assert(svc_apps_text_set_state(NULL, 0, -1, &rev) == 0);
    svc_apps_text_edit_finish();
    assert(svc_apps_text_usb_focus(&snapshot) && snapshot.token != secret && snapshot.len == 0);
    assert(svc_apps_text_usb_commit(secret, data, 3) == ACC_TEXT_BUSY);
    assert(svc_apps_text_edit(0, focus_id, data, 3, -1, ACC_EDIT_COMMIT, &rev) == ACC_TEXT_OK);
    assert(svc_apps_edit_next(&caret, &len, &arg) && arg == 0x100);
    svc_apps_text_edit_finish();
    assert(svc_apps_text_usb_focus(&snapshot));
    assert(svc_apps_text_usb_commit(snapshot.token, data, 3) == ACC_TEXT_OK);
    assert(svc_apps_edit_next(&caret, &len, &arg) && arg == 0x102);
    assert(svc_apps_text_blur_state() >= 0);
    svc_apps_text_session(false);
    svc_apps_text_session(true);
    now += 3000000;
    assert(svc_apps_text_focus_state(ACC_FOCUS_MULTILINE, 256, NULL, 0, -1, &rev) == 0);
    assert(!svc_apps_text_usb_bind(rev, NULL, 0));
    assert(svc_apps_text_usb_focus(&snapshot) && snapshot.token != secret);
    assert(svc_apps_text_usb_commit(secret, data, 3) == ACC_TEXT_BUSY);
    memset(data, 'a', sizeof(data));
    data[128] = '\n';
    assert(svc_apps_text_usb_commit(snapshot.token, data, sizeof(data)) == ACC_TEXT_OK);
    /* 上一个回调期间打开了新焦点，又收到新提交。旧回调返回不能解锁新提交。 */
    svc_apps_text_edit_finish();
    assert(!svc_apps_text_usb_focus(&snapshot));
    assert(svc_apps_edit_next(&caret, &len, &arg) && len == 256 && arg == 0x102);
    svc_apps_text_session(false);
}

int main(void)
{
    const uint8_t text[] = {0xe5, 0x8c, 0x97};
    uint8_t copy[sizeof(text)] = {0};
    int32_t field, len, source, status;
    assert(svc_apps_text_push(1, 0, text, sizeof(text)) == ACC_TEXT_BUSY);
    svc_apps_text_session(true);
    for (uint8_t i = 0; i < 4; ++i)
        assert(svc_apps_text_push(i % 2, i, text, sizeof(text)) == ACC_TEXT_OK);
    assert(svc_apps_text_push(0, 0, text, sizeof(text)) == ACC_TEXT_BUSY);
    for (int i = 0; i < 4; ++i) {
        assert(svc_apps_text_next(&field, &len, &source));
        assert(field == i && len == sizeof(text) && source == i % 2);
        assert(svc_apps_text_read(copy, 2) == -1);
        assert(svc_apps_text_read(copy, sizeof(copy)) == sizeof(copy));
        assert(memcmp(copy, text, sizeof(text)) == 0);
        assert(svc_apps_text_read(copy, sizeof(copy)) == -2);
        svc_apps_text_finish();
    }
    assert(svc_apps_text_push(1, 1, NULL, 0) == ACC_TEXT_OK);
    assert(svc_apps_text_next(&field, &len, &source) && !len);
    assert(svc_apps_text_read(NULL, 0) == 0);
    assert(svc_apps_text_push(1, 1, text, 3) == ACC_TEXT_OK);
    svc_apps_link_changed(1);
    svc_apps_link_changed(3);
    assert(svc_apps_link_next(&status) && status == 3);
    assert(!svc_apps_link_next(&status));
    svc_apps_link_changed(0);
    svc_apps_text_session(false);
    svc_apps_text_session(true);
    assert(!svc_apps_text_next(&field, &len, &source));
    assert(!svc_apps_link_next(&status));
    usb_focus_lifecycle();
    return 0;
}
