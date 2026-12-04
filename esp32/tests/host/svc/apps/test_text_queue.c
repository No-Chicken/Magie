#include "svc_apps_text.h"
#include "acc_msg.h"
#include <assert.h>
#include <string.h>

int64_t esp_timer_get_time(void) { return 0; }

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
    return 0;
}
