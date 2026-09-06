#include "wallpaper_rebind_protocol.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static const uint8_t REQUEST_GOLDEN[28] = {
    'E','E','P','R', 1, 1, 16, 0,
    1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,
    0xde,0x82,0x72,0xb2
};

static const uint8_t STATUS_GOLDEN[32] = {
    'E','E','P','R', 1,1,20,0,
    1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,
    0,0,30,0, 0x53,0xbb,0xf8,0xb5
};

static const uint8_t CANCEL_GOLDEN[28] = {
    'E','E','P','R', 1, 2, 16, 0,
    1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,
    0x77,0x04,0x24,0x11
};

static wallpaper_rebind_status_t armed_status(uint16_t remaining_seconds)
{
    wallpaper_rebind_status_t status = {
        .state = WALLPAPER_REBIND_STATE_ARMED,
        .error = WALLPAPER_REBIND_ERROR_NONE,
        .remaining_seconds = remaining_seconds,
        .nonce = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16},
    };
    return status;
}

static void test_request_golden(void)
{
    wallpaper_rebind_request_t request;
    assert(wallpaper_rebind_decode_request(
               REQUEST_GOLDEN, sizeof(REQUEST_GOLDEN), &request) ==
           WALLPAPER_REBIND_ERROR_NONE);
    assert(request.opcode == WALLPAPER_REBIND_OPCODE_REQUEST);
    assert(memcmp(request.nonce, &REQUEST_GOLDEN[8], sizeof(request.nonce)) == 0);
    assert(wallpaper_rebind_decode_request(
               CANCEL_GOLDEN, sizeof(CANCEL_GOLDEN), &request) ==
           WALLPAPER_REBIND_ERROR_NONE);
    assert(request.opcode == WALLPAPER_REBIND_OPCODE_CANCEL);
}

static void test_request_rejects_without_state_output(void)
{
    wallpaper_rebind_request_t out;
    memset(&out, 0xa5, sizeof(out));
    uint8_t bad[28];
    memcpy(bad, REQUEST_GOLDEN, sizeof(bad));
    bad[8] ^= 1U;
    assert(wallpaper_rebind_decode_request(
        bad, sizeof(bad), &out) == WALLPAPER_REBIND_ERROR_BAD_CRC);
    for (size_t i = 0; i < sizeof(out); ++i) {
        assert(((const uint8_t *)&out)[i] == 0xa5U);
    }
}

static void test_request_validates_envelope(void)
{
    wallpaper_rebind_request_t request;
    uint8_t bad[28];
    assert(wallpaper_rebind_decode_request(REQUEST_GOLDEN, 27U, &request) ==
           WALLPAPER_REBIND_ERROR_BAD_FORMAT);
    assert(wallpaper_rebind_decode_request(REQUEST_GOLDEN, 29U, &request) ==
           WALLPAPER_REBIND_ERROR_BAD_FORMAT);
    memcpy(bad, REQUEST_GOLDEN, sizeof(bad));
    bad[0] = 'X';
    assert(wallpaper_rebind_decode_request(bad, sizeof(bad), &request) ==
           WALLPAPER_REBIND_ERROR_BAD_FORMAT);
    memcpy(bad, REQUEST_GOLDEN, sizeof(bad));
    bad[4] = 2U;
    assert(wallpaper_rebind_decode_request(bad, sizeof(bad), &request) ==
           WALLPAPER_REBIND_ERROR_UNSUPPORTED_VERSION);
    memcpy(bad, REQUEST_GOLDEN, sizeof(bad));
    bad[5] = 3U;
    assert(wallpaper_rebind_decode_request(bad, sizeof(bad), &request) ==
           WALLPAPER_REBIND_ERROR_BAD_FORMAT);
    memcpy(bad, REQUEST_GOLDEN, sizeof(bad));
    bad[6] = 15U;
    assert(wallpaper_rebind_decode_request(bad, sizeof(bad), &request) ==
           WALLPAPER_REBIND_ERROR_BAD_FORMAT);
    memcpy(bad, REQUEST_GOLDEN, sizeof(bad));
    memset(&bad[8], 0, WALLPAPER_REBIND_NONCE_BYTES);
    assert(wallpaper_rebind_decode_request(bad, sizeof(bad), &request) ==
           WALLPAPER_REBIND_ERROR_INVALID_NONCE);
    assert(wallpaper_rebind_decode_request(NULL, sizeof(REQUEST_GOLDEN), &request) ==
           WALLPAPER_REBIND_ERROR_BAD_FORMAT);
    assert(wallpaper_rebind_decode_request(REQUEST_GOLDEN, sizeof(REQUEST_GOLDEN), NULL) ==
           WALLPAPER_REBIND_ERROR_BAD_FORMAT);
}

static void test_status_golden_and_remaining_seconds_bounds(void)
{
    uint8_t output[WALLPAPER_REBIND_STATUS_BYTES];
    wallpaper_rebind_status_t status = armed_status(30U);
    assert(wallpaper_rebind_encode_status(&status, output));
    assert(memcmp(output, STATUS_GOLDEN, sizeof(output)) == 0);
    status.remaining_seconds = 0U;
    assert(wallpaper_rebind_encode_status(&status, output));
    assert(output[26] == 0U && output[27] == 0U);
    status.remaining_seconds = 31U;
    assert(!wallpaper_rebind_encode_status(&status, output));
}

static void test_status_rejects_invalid_inputs(void)
{
    uint8_t output[WALLPAPER_REBIND_STATUS_BYTES];
    wallpaper_rebind_status_t status = armed_status(30U);
    status.state = (wallpaper_rebind_state_t)7;
    assert(!wallpaper_rebind_encode_status(&status, output));
    status = armed_status(30U);
    status.error = (wallpaper_rebind_error_t)0x000b;
    assert(!wallpaper_rebind_encode_status(&status, output));
    assert(!wallpaper_rebind_encode_status(NULL, output));
}

int main(void)
{
    test_request_golden();
    test_request_rejects_without_state_output();
    test_request_validates_envelope();
    test_status_golden_and_remaining_seconds_bounds();
    test_status_rejects_invalid_inputs();
    puts("WALLPAPER_REBIND_PROTOCOL_TESTS_OK");
    return 0;
}
