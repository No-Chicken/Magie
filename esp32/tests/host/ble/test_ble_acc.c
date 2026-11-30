#include "ble_acc.h"
#include "fake_ble_management.h"

static unsigned frame_count, ups, downs;
static uint8_t frame[65];

static void on_frame(void *ctx, const uint8_t *data, size_t n)
{
    CHECK(ctx == frame && n == 16 && memcmp(data, frame, n) == 0);
    ++frame_count;
}

static void on_link(void *ctx, bool up)
{
    CHECK(ctx == frame);
    if (up) ++ups;
    else ++downs;
}

static int write_rx(unsigned n)
{
    struct os_mbuf m = {0};
    memcpy(m.data, frame, n);
    m.size = (uint16_t)n;
    struct ble_gatt_access_ctxt ctx = {BLE_GATT_ACCESS_OP_WRITE_CHR, &m};
    return fake_ble_services[1].characteristics[0].access_cb(3, 0, &ctx, NULL);
}

int main(void)
{
    const ble_acc_ops_t ops = {.on_frame = on_frame, .on_link = on_link, .ctx = frame};
    CHECK(ble_acc_configure(&ops) == ESP_OK);
    fake_ble_stored_bond = false;
    CHECK(!ble_acc_has_bond());
    fake_ble_stored_bond = true;
    CHECK(ble_acc_has_bond());
    fake_ble_store_error = ESP_FAIL;
    CHECK(!ble_acc_has_bond());
    fake_ble_store_error = ESP_OK;
    const ble_ota_sink_t *sinks[BLE_OTA_TARGET_COUNT] = {0};
    CHECK(ble_ota_start(sinks) == ESP_OK);
    ble_hs_cfg.sync_cb();
    CHECK(fake_ble_gap_callback != NULL);
    for (unsigned i = 0; i < 2; ++i) {
        const struct ble_gatt_svc_def *s = &fake_ble_services[i];
        CHECK(s->type == BLE_GATT_SVC_TYPE_PRIMARY);
        CHECK(((const ble_uuid128_t *)s->uuid)->value[12] == (i ? 0x15 : 0x11));
        unsigned count = i ? 2 : 3;
        for (unsigned j = 0; j < count; ++j) {
            CHECK(((const ble_uuid128_t *)s->characteristics[j].uuid)->value[12] == (i ? 0x16 : 0x12) + j);
            unsigned flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN;
            if (i == 1 && j == 1) flags = BLE_GATT_CHR_F_NOTIFY;
            else flags |= (i == 1 || j == 1) ? BLE_GATT_CHR_F_WRITE_NO_RSP : BLE_GATT_CHR_F_NOTIFY;
            CHECK(s->characteristics[j].flags == flags);
        }
        CHECK(!s->characteristics[count].uuid);
    }
    CHECK(!fake_ble_services[2].type);
    struct ble_gap_event connect = {.type = BLE_GAP_EVENT_CONNECT, .connect = {.conn_handle = 3}};
    CHECK(fake_ble_gap_callback(&connect, fake_ble_gap_arg) == 0);
    memset(frame, 0xa5, sizeof(frame));
    CHECK(write_rx(16) == BLE_ATT_ERR_WRITE_NOT_PERMITTED);
    ble_acc_arm(true);
    authorized = false;
    CHECK(write_rx(16) == BLE_ATT_ERR_INSUFFICIENT_AUTHEN && !frame_count);
    authorized = true;
    struct ble_gap_event auth = {.type = BLE_GAP_EVENT_ENC_CHANGE, .enc_change = {.conn_handle = 3}};
    CHECK(fake_ble_gap_callback(&auth, fake_ble_gap_arg) == 0);
    CHECK(fake_ble_gap_callback(&auth, fake_ble_gap_arg) == 0);
    CHECK(ups == 1 && !downs);
    fake_att_mtu = 66;
    CHECK(write_rx(16) == BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN);
    fake_att_mtu = 67;
    CHECK(write_rx(5) == BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN);
    CHECK(write_rx(65) == BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN && !frame_count);
    CHECK(write_rx(16) == 0 && frame_count == 1);
    CHECK(ble_acc_send(frame, 16) == -2);
    *fake_ble_services[1].characteristics[1].val_handle = 30;
    struct ble_gap_event event = {.type = BLE_GAP_EVENT_SUBSCRIBE};
    event.subscribe.conn_handle = 3;
    event.subscribe.attr_handle = 30;
    event.subscribe.cur_notify = 1;
    CHECK(fake_ble_gap_callback(&event, fake_ble_gap_arg) == 0);
    CHECK(ble_acc_send(frame, 16) == 0 && notifications == 1);
    authorized = false;
    CHECK(ble_acc_send(frame, 16) == -2);
    authorized = true;
    event.type = BLE_GAP_EVENT_DISCONNECT;
    CHECK(fake_ble_gap_callback(&event, fake_ble_gap_arg) == 0);
    CHECK(fake_ble_gap_callback(&event, fake_ble_gap_arg) == 0);
    CHECK(downs == 1 && ble_acc_send(frame, 16) == -2);
    ble_acc_arm(false);
    CHECK(fake_ble_gap_callback(&connect, fake_ble_gap_arg) == 0);
    CHECK(fake_ble_gap_callback(&auth, fake_ble_gap_arg) == 0);
    CHECK(ups == 1 && write_rx(16) == BLE_ATT_ERR_WRITE_NOT_PERMITTED);
    CHECK(ble_acc_arm(true)); /* 认证在获得窗口前完成。 */
    ble_acc_arm(false);
    event.type = BLE_GAP_EVENT_SUBSCRIBE;
    CHECK(fake_ble_gap_callback(&event, fake_ble_gap_arg) == 0);
    /* 配对恢复丢弃旧 DISCONNECT，新控制器尚无连接。 */
    ble_ota_conn_handle = BLE_HS_CONN_HANDLE_NONE;
    CHECK(!ble_acc_arm(true));
    CHECK(fake_ble_gap_callback(&connect, fake_ble_gap_arg) == 0);
    CHECK(fake_ble_gap_callback(&auth, fake_ble_gap_arg) == 0);
    CHECK(ups == 2 && ble_acc_send(frame, 16) == -2);
    ble_acc_arm(false);
    CHECK(ble_acc_configure(NULL) == ESP_OK);
    printf("BLE_ACC %u checks PASS\n", checks);
    return 0;
}
