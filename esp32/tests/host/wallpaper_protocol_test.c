#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "wallpaper_protocol.h"

_Static_assert(WALLPAPER_OP_BEGIN == 0x01 && WALLPAPER_OP_QUERY == 0x02 &&
                   WALLPAPER_OP_COMMIT == 0x03 && WALLPAPER_OP_ABORT == 0x04 &&
                   WALLPAPER_OP_DATA == 0x05 &&
                   WALLPAPER_OP_READY == 0x80 &&
                   WALLPAPER_OP_ACCEPTED == 0x81 &&
                   WALLPAPER_OP_PROGRESS == 0x82 &&
                   WALLPAPER_OP_COMMITTED == 0x83 &&
                   WALLPAPER_OP_ABORTED == 0x84 &&
                   WALLPAPER_OP_ERROR == 0xff,
               "v1 opcode numbers are part of the wire ABI");
_Static_assert(WALLPAPER_ERROR_INTERNAL == 0x000e,
               "v1 error numbers are part of the wire ABI");

static const uint8_t k_sha256[WALLPAPER_SHA256_BYTES] = {
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
    0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
    0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
    0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f,
};

static const uint8_t k_begin_a[] = {
    0x45, 0x45, 0x50, 0x57, 0x01, 0x01, 0x2d, 0x00,
    0x04, 0x03, 0x02, 0x01, 0xd2, 0x01, 0xd2, 0x01,
    0xa4, 0x03, 0x01, 0x01, 0x88, 0xa0, 0x06, 0x00,
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
    0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
    0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
    0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f,
    0x41,
};

static const uint8_t k_data_4[] = {
    0x45, 0x45, 0x50, 0x57, 0x01, 0x05, 0x10, 0x00,
    0x04, 0x03, 0x02, 0x01, 0x00, 0x00, 0x00, 0x00,
    0x04, 0x00, 0x00, 0x00, 0xcd, 0xfb, 0x3c, 0xb6,
    0x01, 0x02, 0x03, 0x04,
};

static const uint8_t k_v2_begin_go[] = {
    0x45, 0x45, 0x50, 0x57, 0x02, 0x01, 0x3a, 0x00,
    0x04, 0x03, 0x02, 0x01, 0xd2, 0x01, 0xd2, 0x01,
    0x01, 0x02, 0x02, 0x00, 0x60, 0x87, 0x4f, 0x00,
    0x0c, 0x00, 0x02, 0x00, 0xb0, 0x04, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03,
    0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b,
    0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13,
    0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b,
    0x1c, 0x1d, 0x1e, 0x1f, 0x47, 0x6f,
};

static void put_u16(uint8_t *bytes, uint16_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
}

static void put_u32(uint8_t *bytes, uint32_t value)
{
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
    bytes[2] = (uint8_t)(value >> 16);
    bytes[3] = (uint8_t)(value >> 24);
}

static void test_begin_golden_and_caller_owned_spans(void)
{
    wallpaper_control_frame_t frame;
    assert(wallpaper_protocol_decode_control(
               k_begin_a, sizeof(k_begin_a), &frame) ==
           WALLPAPER_PROTOCOL_OK);
    assert(frame.opcode == WALLPAPER_OP_BEGIN);
    assert(frame.transfer_id == UINT32_C(0x01020304));
    assert(frame.body.begin.width == WALLPAPER_CANONICAL_WIDTH);
    assert(frame.body.begin.height == WALLPAPER_CANONICAL_HEIGHT);
    assert(frame.body.begin.stride == WALLPAPER_CANONICAL_STRIDE);
    assert(frame.body.begin.pixel_format == WALLPAPER_PIXEL_FORMAT_RGB565_LE);
    assert(frame.body.begin.total_length == WALLPAPER_CANONICAL_TOTAL_LENGTH);
    assert(memcmp(frame.body.begin.sha256, k_sha256, sizeof(k_sha256)) == 0);
    assert(frame.body.begin.name.length == 1U);
    assert(frame.body.begin.name.bytes == &k_begin_a[56]);
    assert(frame.body.begin.name.bytes[0] == 'A');
}

static void test_begin_name_boundaries_and_utf8(void)
{
    uint8_t frame[WALLPAPER_BEGIN_FRAME_MAX_BYTES] = {0};
    memcpy(frame, k_begin_a, 56U);
    frame[6] = WALLPAPER_BEGIN_FIXED_PAYLOAD_BYTES;
    frame[7] = 0;
    frame[19] = 0;

    wallpaper_control_frame_t decoded;
    assert(wallpaper_protocol_decode_control(frame, 56U, &decoded) ==
           WALLPAPER_PROTOCOL_OK);
    assert(decoded.body.begin.name.length == 0U);
    assert(decoded.body.begin.name.bytes == &frame[56]);

    frame[6] = 44U + WALLPAPER_NAME_MAX_BYTES;
    frame[19] = WALLPAPER_NAME_MAX_BYTES;
    memset(&frame[56], 'x', WALLPAPER_NAME_MAX_BYTES);
    assert(wallpaper_protocol_decode_control(frame, sizeof(frame), &decoded) ==
           WALLPAPER_PROTOCOL_OK);
    assert(decoded.body.begin.name.length == WALLPAPER_NAME_MAX_BYTES);

    frame[56] = 0xc3;
    frame[57] = 0x28;
    assert(wallpaper_protocol_decode_control(frame, sizeof(frame), &decoded) ==
           WALLPAPER_PROTOCOL_INVALID_UTF8);
}

typedef struct {
    uint8_t bytes[4];
    uint8_t length;
} utf8_case_t;

static size_t make_begin_with_name(
    uint8_t *frame, const uint8_t *name, size_t name_length)
{
    assert(name_length <= WALLPAPER_NAME_MAX_BYTES);
    memcpy(frame, k_begin_a, 56U);
    put_u16(&frame[6],
            WALLPAPER_BEGIN_FIXED_PAYLOAD_BYTES + (uint16_t)name_length);
    frame[19] = (uint8_t)name_length;
    if (name_length > 0U) {
        memcpy(&frame[56], name, name_length);
    }
    return 56U + name_length;
}

static void test_utf8_branch_matrix(void)
{
    static const utf8_case_t valid[] = {
        {{0xc2, 0x80}, 2U},             /* smallest two-byte scalar */
        {{0xdf, 0xbf}, 2U},             /* largest two-byte scalar */
        {{0xe0, 0xa0, 0x80}, 3U},       /* smallest three-byte scalar */
        {{0xed, 0x9f, 0xbf}, 3U},       /* immediately before surrogates */
        {{0xee, 0x80, 0x80}, 3U},       /* immediately after surrogates */
        {{0xef, 0xbf, 0xbf}, 3U},       /* largest three-byte scalar */
        {{0xf0, 0x90, 0x80, 0x80}, 4U}, /* smallest four-byte scalar */
        {{0xf4, 0x8f, 0xbf, 0xbf}, 4U}, /* U+10FFFF */
    };
    static const utf8_case_t invalid[] = {
        {{0x80}, 1U},                   /* isolated continuation */
        {{0xc0, 0x80}, 2U},             /* invalid lead / overlong NUL */
        {{0xc1, 0xbf}, 2U},             /* invalid lead / overlong */
        {{0xf5, 0x80, 0x80, 0x80}, 4U}, /* invalid lead above range */
        {{0xff}, 1U},                   /* invalid lead */
        {{0xe0, 0x80, 0x80}, 3U},       /* overlong three-byte form */
        {{0xf0, 0x80, 0x80, 0x80}, 4U}, /* overlong four-byte form */
        {{0xed, 0xa0, 0x80}, 3U},       /* UTF-16 surrogate */
        {{0xf4, 0x90, 0x80, 0x80}, 4U}, /* above U+10FFFF */
        {{0xc2}, 1U},                   /* truncated two-byte form */
        {{0xe0, 0xa0}, 2U},             /* truncated three-byte form */
        {{0xf0, 0x90, 0x80}, 3U},       /* truncated four-byte form */
        {{0xc2, 0x41}, 2U},             /* bad two-byte continuation */
        {{0xe1, 0x41, 0x80}, 3U},       /* bad first continuation */
        {{0xe1, 0x80, 0x41}, 3U},       /* bad second continuation */
        {{0xf1, 0x80, 0x41, 0x80}, 4U}, /* bad middle continuation */
        {{0xf1, 0x80, 0x80, 0x41}, 4U}, /* bad final continuation */
    };
    uint8_t frame[WALLPAPER_BEGIN_FRAME_MAX_BYTES];
    wallpaper_control_frame_t decoded;

    for (size_t index = 0;
         index < sizeof(valid) / sizeof(valid[0]); ++index) {
        const size_t length = make_begin_with_name(
            frame, valid[index].bytes, valid[index].length);
        assert(wallpaper_protocol_decode_control(frame, length, &decoded) ==
               WALLPAPER_PROTOCOL_OK);
        assert(decoded.body.begin.name.length == valid[index].length);
    }
    for (size_t index = 0;
         index < sizeof(invalid) / sizeof(invalid[0]); ++index) {
        const size_t length = make_begin_with_name(
            frame, invalid[index].bytes, invalid[index].length);
        assert(wallpaper_protocol_decode_control(frame, length, &decoded) ==
               WALLPAPER_PROTOCOL_INVALID_UTF8);
    }
}

static void test_header_only_control_vectors_and_every_opcode(void)
{
    static const uint8_t vectors[][WALLPAPER_FRAME_HEADER_BYTES] = {
        {0x45, 0x45, 0x50, 0x57, 0x01, 0x02, 0x00, 0x00,
         0x04, 0x03, 0x02, 0x01},
        {0x45, 0x45, 0x50, 0x57, 0x01, 0x03, 0x00, 0x00,
         0x04, 0x03, 0x02, 0x01},
        {0x45, 0x45, 0x50, 0x57, 0x01, 0x04, 0x00, 0x00,
         0x04, 0x03, 0x02, 0x01},
    };
    for (size_t index = 0;
         index < sizeof(vectors) / sizeof(vectors[0]); ++index) {
        wallpaper_control_frame_t frame;
        assert(wallpaper_protocol_decode_control(
                   vectors[index], sizeof(vectors[index]), &frame) ==
               WALLPAPER_PROTOCOL_OK);
        assert(frame.opcode == (wallpaper_opcode_t)vectors[index][5]);
        assert(frame.transfer_id == UINT32_C(0x01020304));
    }

    static const uint8_t rejected[] = {
        WALLPAPER_OP_DATA, WALLPAPER_OP_ACCEPTED, WALLPAPER_OP_PROGRESS,
        WALLPAPER_OP_COMMITTED, WALLPAPER_OP_ABORTED, WALLPAPER_OP_ERROR,
        0x7f,
    };
    for (size_t index = 0; index < sizeof(rejected); ++index) {
        uint8_t bytes[WALLPAPER_FRAME_HEADER_BYTES];
        memcpy(bytes, vectors[0], sizeof(bytes));
        bytes[5] = rejected[index];
        wallpaper_control_frame_t frame;
        assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &frame) ==
               WALLPAPER_PROTOCOL_INVALID_OPCODE);
    }
}

static void test_control_rejects_invalid_envelopes_and_format(void)
{
    wallpaper_control_frame_t frame;
    uint8_t bytes[sizeof(k_begin_a)];
    memcpy(bytes, k_begin_a, sizeof(bytes));

    assert(wallpaper_protocol_decode_control(NULL, sizeof(bytes), &frame) ==
           WALLPAPER_PROTOCOL_INVALID_ARGUMENT);
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), NULL) ==
           WALLPAPER_PROTOCOL_INVALID_ARGUMENT);
    assert(wallpaper_protocol_decode_control(bytes, 11U, &frame) ==
           WALLPAPER_PROTOCOL_TRUNCATED);
    assert(wallpaper_protocol_decode_control(bytes, SIZE_MAX, &frame) ==
           WALLPAPER_PROTOCOL_INVALID_LENGTH);

    bytes[0] = 0;
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &frame) ==
           WALLPAPER_PROTOCOL_INVALID_MAGIC);
    memcpy(bytes, k_begin_a, sizeof(bytes));
    bytes[4] = 3;
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &frame) ==
           WALLPAPER_PROTOCOL_UNSUPPORTED_VERSION);

    memcpy(bytes, k_begin_a, sizeof(bytes));
    bytes[6] = 0;
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &frame) ==
           WALLPAPER_PROTOCOL_INVALID_LENGTH);
    memcpy(bytes, k_begin_a, sizeof(bytes));
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes) - 1U, &frame) ==
           WALLPAPER_PROTOCOL_TRUNCATED);
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes) + 1U, &frame) ==
           WALLPAPER_PROTOCOL_INVALID_LENGTH);

    static const size_t format_offsets[] = {12U, 14U, 16U, 18U, 20U};
    for (size_t index = 0;
         index < sizeof(format_offsets) / sizeof(format_offsets[0]); ++index) {
        memcpy(bytes, k_begin_a, sizeof(bytes));
        bytes[format_offsets[index]] ^= 1U;
        assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &frame) ==
               WALLPAPER_PROTOCOL_INVALID_FORMAT);
    }
    memcpy(bytes, k_begin_a, sizeof(bytes));
    bytes[19] = 64U;
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &frame) ==
           WALLPAPER_PROTOCOL_INVALID_LENGTH);
}

static void test_common_header_inspection_preserves_raw_identity(void)
{
    static const uint8_t unsupported[WALLPAPER_FRAME_HEADER_BYTES] = {
        0x45, 0x45, 0x50, 0x57, 0x03, 0x01, 0x00, 0x00,
        0x40, 0x30, 0x20, 0x10,
    };
    wallpaper_frame_header_t header;
    memset(&header, 0xa5, sizeof(header));
    assert(wallpaper_protocol_inspect_header(
        unsupported, sizeof(unsupported), &header));
    assert(header.version == 3U);
    assert(header.opcode == WALLPAPER_OP_BEGIN);
    assert(header.payload_length == 0U);
    assert(header.transfer_id == UINT32_C(0x10203040));

    wallpaper_control_frame_t control;
    assert(wallpaper_protocol_decode_control(
               unsupported, sizeof(unsupported), &control) ==
           WALLPAPER_PROTOCOL_UNSUPPORTED_VERSION);

    memset(&header, 0xa5, sizeof(header));
    const wallpaper_frame_header_t unchanged = header;
    assert(!wallpaper_protocol_inspect_header(
        unsupported, sizeof(unsupported) - 1U, &header));
    assert(memcmp(&header, &unchanged, sizeof(header)) == 0);

    uint8_t bad_magic[sizeof(unsupported)];
    memcpy(bad_magic, unsupported, sizeof(bad_magic));
    bad_magic[0] = 0U;
    assert(!wallpaper_protocol_inspect_header(
        bad_magic, sizeof(bad_magic), &header));
    assert(memcmp(&header, &unchanged, sizeof(header)) == 0);
}

static void test_data_golden_crc_and_boundaries(void)
{
    wallpaper_data_frame_t frame;
    assert(wallpaper_protocol_decode_data(k_data_4, sizeof(k_data_4), &frame) ==
           WALLPAPER_PROTOCOL_OK);
    assert(frame.transfer_id == UINT32_C(0x01020304));
    assert(frame.offset == 0U);
    assert(frame.crc32 == UINT32_C(0xb63cfbcd));
    assert(frame.data.length == 4U);
    assert(frame.data.bytes == &k_data_4[24]);
    assert(memcmp(frame.data.bytes, "\x01\x02\x03\x04", 4U) == 0);

    uint8_t one_byte[25];
    memcpy(one_byte, k_data_4, 24U);
    put_u16(&one_byte[6], 13U);
    put_u32(&one_byte[12], WALLPAPER_CANONICAL_TOTAL_LENGTH - 1U);
    put_u16(&one_byte[16], 1U);
    one_byte[20] = 0x67;
    one_byte[21] = 0x57;
    one_byte[22] = 0xbc;
    one_byte[23] = 0x59;
    one_byte[24] = 0x5a;
    assert(wallpaper_protocol_decode_data(one_byte, sizeof(one_byte), &frame) ==
           WALLPAPER_PROTOCOL_OK);

    put_u32(&one_byte[12], WALLPAPER_CANONICAL_TOTAL_LENGTH);
    assert(wallpaper_protocol_decode_data(one_byte, sizeof(one_byte), &frame) ==
           WALLPAPER_PROTOCOL_INVALID_OFFSET);
    put_u32(&one_byte[12], UINT32_MAX);
    assert(wallpaper_protocol_decode_data(one_byte, sizeof(one_byte), &frame) ==
           WALLPAPER_PROTOCOL_INTEGER_OVERFLOW);

    static uint8_t max_frame[
        WALLPAPER_FRAME_HEADER_BYTES + UINT16_MAX];
    memcpy(max_frame, "EEPW", 4U);
    max_frame[4] = WALLPAPER_PROTOCOL_VERSION;
    max_frame[5] = WALLPAPER_OP_DATA;
    put_u16(&max_frame[6], UINT16_MAX);
    put_u32(&max_frame[8], UINT32_C(0x01020304));
    put_u32(&max_frame[12],
            WALLPAPER_CANONICAL_TOTAL_LENGTH -
                (UINT16_MAX - WALLPAPER_DATA_FIXED_PAYLOAD_BYTES));
    put_u16(&max_frame[16],
            UINT16_MAX - WALLPAPER_DATA_FIXED_PAYLOAD_BYTES);
    put_u16(&max_frame[18], 0U);
    put_u32(&max_frame[20], UINT32_C(0x0b8236e8));
    assert(wallpaper_protocol_decode_data(
               max_frame, sizeof(max_frame), &frame) ==
           WALLPAPER_PROTOCOL_OK);
    assert(frame.offset + frame.data.length ==
           WALLPAPER_CANONICAL_TOTAL_LENGTH);
}

static void test_data_rejects_malformed_frames(void)
{
    wallpaper_data_frame_t frame;
    uint8_t bytes[sizeof(k_data_4)];
    memcpy(bytes, k_data_4, sizeof(bytes));
    assert(wallpaper_protocol_decode_data(NULL, sizeof(bytes), &frame) ==
           WALLPAPER_PROTOCOL_INVALID_ARGUMENT);
    assert(wallpaper_protocol_decode_data(bytes, sizeof(bytes), NULL) ==
           WALLPAPER_PROTOCOL_INVALID_ARGUMENT);
    assert(wallpaper_protocol_decode_data(bytes, 23U, &frame) ==
           WALLPAPER_PROTOCOL_TRUNCATED);
    assert(wallpaper_protocol_decode_data(bytes, SIZE_MAX, &frame) ==
           WALLPAPER_PROTOCOL_INVALID_LENGTH);

    bytes[0] = 0U;
    assert(wallpaper_protocol_decode_data(bytes, sizeof(bytes), &frame) ==
           WALLPAPER_PROTOCOL_INVALID_MAGIC);
    memcpy(bytes, k_data_4, sizeof(bytes));
    bytes[4] = 3U;
    assert(wallpaper_protocol_decode_data(bytes, sizeof(bytes), &frame) ==
           WALLPAPER_PROTOCOL_UNSUPPORTED_VERSION);

    static const uint8_t wrong_opcodes[] = {
        WALLPAPER_OP_BEGIN, WALLPAPER_OP_QUERY, WALLPAPER_OP_COMMIT,
        WALLPAPER_OP_ABORT, WALLPAPER_OP_ACCEPTED, WALLPAPER_OP_PROGRESS,
        WALLPAPER_OP_COMMITTED, WALLPAPER_OP_ABORTED, WALLPAPER_OP_ERROR,
    };
    for (size_t index = 0; index < sizeof(wrong_opcodes); ++index) {
        memcpy(bytes, k_data_4, sizeof(bytes));
        bytes[5] = wrong_opcodes[index];
        assert(wallpaper_protocol_decode_data(bytes, sizeof(bytes), &frame) ==
               WALLPAPER_PROTOCOL_INVALID_OPCODE);
    }
    memcpy(bytes, k_data_4, sizeof(bytes));
    bytes[18] = 1U;
    assert(wallpaper_protocol_decode_data(bytes, sizeof(bytes), &frame) ==
           WALLPAPER_PROTOCOL_RESERVED_NONZERO);
    memcpy(bytes, k_data_4, sizeof(bytes));
    bytes[20] ^= 1U;
    assert(wallpaper_protocol_decode_data(bytes, sizeof(bytes), &frame) ==
           WALLPAPER_PROTOCOL_CRC_MISMATCH);
    memcpy(bytes, k_data_4, sizeof(bytes));
    put_u16(&bytes[16], 0U);
    put_u16(&bytes[6], 12U);
    assert(wallpaper_protocol_decode_data(bytes, 24U, &frame) ==
           WALLPAPER_PROTOCOL_INVALID_LENGTH);
    memcpy(bytes, k_data_4, sizeof(bytes));
    put_u16(&bytes[16], 3U);
    assert(wallpaper_protocol_decode_data(bytes, sizeof(bytes), &frame) ==
           WALLPAPER_PROTOCOL_INVALID_LENGTH);
    memcpy(bytes, k_data_4, sizeof(bytes));
    put_u16(&bytes[16], 5U);
    assert(wallpaper_protocol_decode_data(bytes, sizeof(bytes), &frame) ==
           WALLPAPER_PROTOCOL_TRUNCATED);

    memset(&frame, 0xa5, sizeof(frame));
    wallpaper_data_frame_t unchanged = frame;
    assert(wallpaper_protocol_decode_data(bytes, sizeof(bytes), &frame) ==
           WALLPAPER_PROTOCOL_TRUNCATED);
    assert(memcmp(&frame, &unchanged, sizeof(frame)) == 0);
}

static wallpaper_status_frame_t status_for(wallpaper_opcode_t opcode)
{
    wallpaper_status_frame_t status = {
        .version = WALLPAPER_PROTOCOL_VERSION_V1,
        .opcode = opcode,
        .transfer_id = UINT32_C(0x01020304),
        .state = WALLPAPER_STATE_RECEIVING,
        .error_code = WALLPAPER_ERROR_NONE,
        .next_offset = 0U,
        .logical_window = 4U,
        .repository_count = 1U,
        .repository_capacity = 4U,
        .item_id = 0U,
    };
    return status;
}

static void test_legacy_positional_status_initializer_keeps_v1_layout(void)
{
    static const uint8_t expected[] = {
        0x45, 0x45, 0x50, 0x57, 0x01, 0x81, 0x14, 0x00,
        0x04, 0x03, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x01, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
    const wallpaper_status_frame_t legacy = {
        WALLPAPER_OP_ACCEPTED,
        UINT32_C(0x01020304),
        WALLPAPER_STATE_RECEIVING,
        WALLPAPER_ERROR_NONE,
        0U,
        4U,
        1U,
        4U,
        0U,
    };
#pragma GCC diagnostic pop
    uint8_t output[WALLPAPER_STATUS_FRAME_BYTES];
    assert(wallpaper_protocol_encode_status(&legacy, output, sizeof(output)) ==
           sizeof(output));
    assert(memcmp(output, expected, sizeof(expected)) == 0);
}

static void test_legacy_positional_value_layouts_keep_their_prefixes(void)
{
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
    const wallpaper_begin_frame_t legacy_begin = {
        WALLPAPER_CANONICAL_WIDTH,
        WALLPAPER_CANONICAL_HEIGHT,
        WALLPAPER_CANONICAL_STRIDE,
        WALLPAPER_PIXEL_FORMAT_RGB565_LE,
        WALLPAPER_CANONICAL_TOTAL_LENGTH,
        k_sha256,
        {k_begin_a + 56U, 1U},
    };
    const wallpaper_control_frame_t legacy_control = {
        WALLPAPER_OP_BEGIN,
        UINT32_C(0x01020304),
        {.begin = legacy_begin},
    };
    const wallpaper_data_frame_t legacy_data = {
        UINT32_C(0x01020304),
        0U,
        UINT32_C(0xb63cfbcd),
        {k_data_4 + 24U, 4U},
    };
#pragma GCC diagnostic pop
    assert(legacy_begin.total_length == WALLPAPER_CANONICAL_TOTAL_LENGTH);
    assert(legacy_begin.sha256 == k_sha256);
    assert(legacy_control.opcode == WALLPAPER_OP_BEGIN);
    assert(legacy_control.transfer_id == UINT32_C(0x01020304));
    assert(legacy_data.transfer_id == UINT32_C(0x01020304));
    assert(legacy_data.data.bytes == k_data_4 + 24U);
}

static void test_v2_capabilities_golden_and_atomic_failures(void)
{
    static const uint8_t expected[WALLPAPER_CAPABILITIES_BYTES] = {
        0x45, 0x45, 0x50, 0x43, 0x01, 0x03, 0x03, 0x01,
        0xd2, 0x01, 0xd2, 0x01, 0x00, 0x00, 0x50, 0x00,
        0x0c, 0x00, 0x0c, 0x00, 0xe0, 0x2e, 0x00, 0x00,
        0x00, 0x00, 0x02, 0x00, 0xa6, 0x35, 0xa4, 0xfb,
    };
    uint8_t output[WALLPAPER_CAPABILITIES_BYTES];
    assert(wallpaper_protocol_encode_capabilities(output, sizeof(output)) ==
           sizeof(expected));
    assert(memcmp(output, expected, sizeof(expected)) == 0);

    memset(output, 0xa5, sizeof(output));
    assert(wallpaper_protocol_encode_capabilities(output, sizeof(output) - 1U) ==
           0U);
    for (size_t index = 0U; index < sizeof(output); ++index) {
        assert(output[index] == 0xa5U);
    }
}

static void test_v2_control_golden_and_validation(void)
{
    static const uint8_t query[] = {
        0x45, 0x45, 0x50, 0x57, 0x02, 0x02, 0x00, 0x00,
        0x04, 0x03, 0x02, 0x01,
    };
    _Static_assert(sizeof(k_v2_begin_go) == 70U,
                   "v2 BEGIN is the 12-byte header plus 56-byte payload and name");

    wallpaper_control_frame_t control;
    assert(wallpaper_protocol_decode_control(query, sizeof(query), &control) ==
           WALLPAPER_PROTOCOL_OK);
    assert(control.version == WALLPAPER_PROTOCOL_VERSION_V2);
    assert(control.opcode == WALLPAPER_OP_QUERY);

    assert(wallpaper_protocol_decode_control(
               k_v2_begin_go, sizeof(k_v2_begin_go), &control) ==
           WALLPAPER_PROTOCOL_OK);
    assert(control.version == WALLPAPER_PROTOCOL_VERSION_V2);
    assert(control.body.begin.media_kind == WALLPAPER_PROTOCOL_MEDIA_ANIMATION);
    assert(control.body.begin.frame_count == 12U);
    assert(control.body.begin.package_version == 2U);
    assert(control.body.begin.total_duration_ticks == 1200U);
    assert(control.body.begin.name.length == 2U);
    assert(memcmp(control.body.begin.name.bytes, "Go", 2U) == 0);

    uint8_t bytes[sizeof(k_v2_begin_go)];
    memcpy(bytes, k_v2_begin_go, sizeof(bytes));
    bytes[5] = WALLPAPER_OP_DATA;
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &control) ==
           WALLPAPER_PROTOCOL_INVALID_OPCODE);
    memcpy(bytes, k_v2_begin_go, sizeof(bytes));
    bytes[17] = WALLPAPER_PROTOCOL_MEDIA_STATIC;
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &control) ==
           WALLPAPER_PROTOCOL_INVALID_FORMAT);
    memcpy(bytes, k_v2_begin_go, sizeof(bytes));
    bytes[17] = 3U;
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &control) ==
           WALLPAPER_PROTOCOL_INVALID_FORMAT);
    memcpy(bytes, k_v2_begin_go, sizeof(bytes));
    bytes[16] = 2U;
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &control) ==
           WALLPAPER_PROTOCOL_INVALID_FORMAT);
    memcpy(bytes, k_v2_begin_go, sizeof(bytes));
    bytes[12] ^= 1U;
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &control) ==
           WALLPAPER_PROTOCOL_INVALID_FORMAT);
    memcpy(bytes, k_v2_begin_go, sizeof(bytes));
    bytes[14] ^= 1U;
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &control) ==
           WALLPAPER_PROTOCOL_INVALID_FORMAT);
    memcpy(bytes, k_v2_begin_go, sizeof(bytes));
    bytes[19] = 1U;
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &control) ==
           WALLPAPER_PROTOCOL_RESERVED_NONZERO);
    memcpy(bytes, k_v2_begin_go, sizeof(bytes));
    bytes[27] = 1U;
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &control) ==
           WALLPAPER_PROTOCOL_RESERVED_NONZERO);
    memcpy(bytes, k_v2_begin_go, sizeof(bytes));
    bytes[34] = 1U;
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &control) ==
           WALLPAPER_PROTOCOL_RESERVED_NONZERO);
    memcpy(bytes, k_v2_begin_go, sizeof(bytes));
    bytes[26] = 1U;
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &control) ==
           WALLPAPER_PROTOCOL_INVALID_FORMAT);
    memcpy(bytes, k_v2_begin_go, sizeof(bytes));
    bytes[32] = 1U;
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &control) ==
           WALLPAPER_PROTOCOL_RESERVED_NONZERO);
    memcpy(bytes, k_v2_begin_go, sizeof(bytes));
    bytes[33] = 1U;
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &control) ==
           WALLPAPER_PROTOCOL_RESERVED_NONZERO);
    memcpy(bytes, k_v2_begin_go, sizeof(bytes));
    bytes[68] = 0xc3U;
    bytes[69] = 0x28U;
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &control) ==
           WALLPAPER_PROTOCOL_INVALID_UTF8);
    memcpy(bytes, k_v2_begin_go, sizeof(bytes));
    put_u32(&bytes[20], UINT32_C(5242881));
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &control) ==
           WALLPAPER_PROTOCOL_INVALID_LENGTH);
    memcpy(bytes, k_v2_begin_go, sizeof(bytes));
    put_u32(&bytes[20], UINT32_C(868719));
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &control) ==
           WALLPAPER_PROTOCOL_INVALID_LENGTH);
    memcpy(bytes, k_v2_begin_go, sizeof(bytes));
    put_u16(&bytes[24], 1U);
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &control) ==
           WALLPAPER_PROTOCOL_INVALID_LENGTH);
    memcpy(bytes, k_v2_begin_go, sizeof(bytes));
    put_u16(&bytes[24], 13U);
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &control) ==
           WALLPAPER_PROTOCOL_INVALID_LENGTH);
    memcpy(bytes, k_v2_begin_go, sizeof(bytes));
    put_u16(&bytes[24], 3U);
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &control) ==
           WALLPAPER_PROTOCOL_INVALID_LENGTH);
    memcpy(bytes, k_v2_begin_go, sizeof(bytes));
    put_u32(&bytes[28], 0U);
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &control) ==
           WALLPAPER_PROTOCOL_OK);
    memcpy(bytes, k_v2_begin_go, sizeof(bytes));
    put_u32(&bytes[28], UINT32_C(12001));
    assert(wallpaper_protocol_decode_control(bytes, sizeof(bytes), &control) ==
           WALLPAPER_PROTOCOL_INVALID_LENGTH);

    uint8_t v2_data[sizeof(k_data_4)];
    memcpy(v2_data, k_data_4, sizeof(v2_data));
    v2_data[4] = WALLPAPER_PROTOCOL_VERSION_V2;
    wallpaper_data_frame_t data;
    assert(wallpaper_protocol_decode_data(v2_data, sizeof(v2_data), &data) ==
           WALLPAPER_PROTOCOL_OK);
    assert(data.version == WALLPAPER_PROTOCOL_VERSION_V2);
    v2_data[20] ^= 1U;
    assert(wallpaper_protocol_decode_data(v2_data, sizeof(v2_data), &data) ==
           WALLPAPER_PROTOCOL_CRC_MISMATCH);
    memcpy(v2_data, k_data_4, sizeof(v2_data));
    v2_data[4] = WALLPAPER_PROTOCOL_VERSION_V2;
    put_u32(&v2_data[12], WALLPAPER_ANIMATION_MAX_BYTES - 1U);
    assert(wallpaper_protocol_decode_data(v2_data, sizeof(v2_data), &data) ==
           WALLPAPER_PROTOCOL_INVALID_OFFSET);
    memcpy(v2_data, k_data_4, sizeof(v2_data));
    v2_data[4] = WALLPAPER_PROTOCOL_VERSION_V2;
    v2_data[5] = WALLPAPER_OP_QUERY;
    assert(wallpaper_protocol_decode_data(v2_data, sizeof(v2_data), &data) ==
           WALLPAPER_PROTOCOL_INVALID_OPCODE);
    memcpy(v2_data, k_data_4, sizeof(v2_data));
    v2_data[4] = WALLPAPER_PROTOCOL_VERSION_V2;
    put_u16(&v2_data[16], 3U);
    assert(wallpaper_protocol_decode_data(v2_data, sizeof(v2_data), &data) ==
           WALLPAPER_PROTOCOL_INVALID_LENGTH);
    memcpy(v2_data, k_data_4, sizeof(v2_data));
    v2_data[4] = 3U;
    assert(wallpaper_protocol_decode_data(v2_data, sizeof(v2_data), &data) ==
           WALLPAPER_PROTOCOL_UNSUPPORTED_VERSION);
}

static void test_v2_status_golden_and_invalid_version_is_atomic(void)
{
    static const uint8_t expected[] = {
        0x45, 0x45, 0x50, 0x57, 0x02, 0x81, 0x14, 0x00,
        0x04, 0x03, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x01, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    uint8_t output[WALLPAPER_STATUS_FRAME_BYTES];
    wallpaper_status_frame_t status = status_for(WALLPAPER_OP_ACCEPTED);
    status.version = WALLPAPER_PROTOCOL_VERSION_V2;
    assert(wallpaper_protocol_encode_status(&status, output, sizeof(output)) ==
           sizeof(expected));
    assert(memcmp(output, expected, sizeof(expected)) == 0);

    static const wallpaper_error_code_t v2_errors[] = {
        WALLPAPER_ERROR_UNSUPPORTED_MEDIA,
        WALLPAPER_ERROR_INVALID_ANIMATION,
        WALLPAPER_ERROR_RESOURCE_LIMIT,
    };
    for (size_t index = 0U; index < sizeof(v2_errors) / sizeof(v2_errors[0]);
         ++index) {
        uint8_t error_expected[WALLPAPER_STATUS_FRAME_BYTES] = {
            0x45, 0x45, 0x50, 0x57, 0x02, 0xff, 0x14, 0x00,
            0x04, 0x03, 0x02, 0x01, 0x05, 0x00, 0x00, 0x00,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
            0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        };
        error_expected[14] = (uint8_t)v2_errors[index];
        status.opcode = WALLPAPER_OP_ERROR;
        status.state = WALLPAPER_STATE_ERROR;
        status.error_code = v2_errors[index];
        status.logical_window = 0U;
        assert(wallpaper_protocol_encode_status(&status, output, sizeof(output)) ==
               sizeof(output));
        assert(memcmp(output, error_expected, sizeof(error_expected)) == 0);

        status.version = WALLPAPER_PROTOCOL_VERSION_V1;
        memset(output, 0xa5, sizeof(output));
        assert(wallpaper_protocol_encode_status(&status, output, sizeof(output)) ==
               0U);
        for (size_t byte = 0U; byte < sizeof(output); ++byte) {
            assert(output[byte] == 0xa5U);
        }
        status.version = WALLPAPER_PROTOCOL_VERSION_V2;
    }

    status.version = 3U;
    memset(output, 0xa5, sizeof(output));
    assert(wallpaper_protocol_encode_status(&status, output, sizeof(output)) ==
           0U);
    for (size_t index = 0U; index < sizeof(output); ++index) {
        assert(output[index] == 0xa5U);
    }
}

static void test_status_golden_vectors_and_all_response_opcodes(void)
{
    static const uint8_t ready[] = {
        0x45, 0x45, 0x50, 0x57, 0x01, 0x80, 0x14, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    static const uint8_t accepted[] = {
        0x45, 0x45, 0x50, 0x57, 0x01, 0x81, 0x14, 0x00,
        0x04, 0x03, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x01, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    static const uint8_t progress[] = {
        0x45, 0x45, 0x50, 0x57, 0x01, 0x82, 0x14, 0x00,
        0x04, 0x03, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x04, 0x00, 0x01, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    static const uint8_t committed[] = {
        0x45, 0x45, 0x50, 0x57, 0x01, 0x83, 0x14, 0x00,
        0x04, 0x03, 0x02, 0x01, 0x03, 0x00, 0x00, 0x00,
        0x88, 0xa0, 0x06, 0x00, 0x00, 0x00, 0x02, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x44, 0x33, 0x22, 0x11,
    };
    static const uint8_t aborted[] = {
        0x45, 0x45, 0x50, 0x57, 0x01, 0x84, 0x14, 0x00,
        0x04, 0x03, 0x02, 0x01, 0x04, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    uint8_t output[WALLPAPER_STATUS_FRAME_BYTES];
    wallpaper_status_frame_t status = status_for(WALLPAPER_OP_READY);
    status.transfer_id = 0U;
    status.state = WALLPAPER_STATE_IDLE;
    status.logical_window = 0U;
    assert(wallpaper_protocol_encode_status(&status, output, sizeof(output)) ==
           sizeof(ready));
    assert(memcmp(output, ready, sizeof(ready)) == 0);

    status = status_for(WALLPAPER_OP_ACCEPTED);
    assert(wallpaper_protocol_encode_status(&status, output, sizeof(output)) ==
           sizeof(accepted));
    assert(memcmp(output, accepted, sizeof(accepted)) == 0);

    status.opcode = WALLPAPER_OP_PROGRESS;
    status.next_offset = 4U;
    assert(wallpaper_protocol_encode_status(&status, output, sizeof(output)) ==
           sizeof(output));
    assert(memcmp(output, progress, sizeof(progress)) == 0);

    status.opcode = WALLPAPER_OP_COMMITTED;
    status.state = WALLPAPER_STATE_COMMITTED;
    status.next_offset = WALLPAPER_CANONICAL_TOTAL_LENGTH;
    status.logical_window = 0U;
    status.repository_count = 2U;
    status.item_id = UINT32_C(0x11223344);
    assert(wallpaper_protocol_encode_status(&status, output, sizeof(output)) ==
           sizeof(output));
    assert(memcmp(output, committed, sizeof(committed)) == 0);

    status = status_for(WALLPAPER_OP_ABORTED);
    status.state = WALLPAPER_STATE_ABORTED;
    status.logical_window = 0U;
    assert(wallpaper_protocol_encode_status(&status, output, sizeof(output)) ==
           sizeof(output));
    assert(memcmp(output, aborted, sizeof(aborted)) == 0);

    static const uint8_t response_opcodes[] = {
        WALLPAPER_OP_READY, WALLPAPER_OP_ACCEPTED,
        WALLPAPER_OP_PROGRESS, WALLPAPER_OP_COMMITTED,
        WALLPAPER_OP_ABORTED, WALLPAPER_OP_ERROR,
    };
    for (size_t index = 0; index < sizeof(response_opcodes); ++index) {
        status = status_for((wallpaper_opcode_t)response_opcodes[index]);
        if (status.opcode == WALLPAPER_OP_READY) {
            status.transfer_id = 0U;
            status.state = WALLPAPER_STATE_IDLE;
            status.logical_window = 0U;
        } else if (status.opcode == WALLPAPER_OP_COMMITTED) {
            status.state = WALLPAPER_STATE_COMMITTED;
            status.item_id = 1U;
        } else if (status.opcode == WALLPAPER_OP_ABORTED) {
            status.state = WALLPAPER_STATE_ABORTED;
        } else if (status.opcode == WALLPAPER_OP_ERROR) {
            status.state = WALLPAPER_STATE_ERROR;
            status.error_code = WALLPAPER_ERROR_INTERNAL;
        }
        assert(wallpaper_protocol_encode_status(
                   &status, output, sizeof(output)) == sizeof(output));
        assert(output[5] == response_opcodes[index]);
    }
}

static void test_stable_error_codes_and_encode_failure_is_atomic(void)
{
    static const wallpaper_error_code_t errors[] = {
        WALLPAPER_ERROR_UNSUPPORTED_VERSION,
        WALLPAPER_ERROR_NOT_OWNER,
        WALLPAPER_ERROR_AUTH_REQUIRED,
        WALLPAPER_ERROR_BUSY,
        WALLPAPER_ERROR_INVALID_FORMAT,
        WALLPAPER_ERROR_INVALID_LENGTH,
        WALLPAPER_ERROR_INVALID_OFFSET,
        WALLPAPER_ERROR_CHUNK_CRC_MISMATCH,
        WALLPAPER_ERROR_IMAGE_SHA_MISMATCH,
        WALLPAPER_ERROR_FLASH_FULL,
        WALLPAPER_ERROR_FLASH_IO,
        WALLPAPER_ERROR_TIMEOUT,
        WALLPAPER_ERROR_TRANSFER_NOT_FOUND,
        WALLPAPER_ERROR_INTERNAL,
    };
    static const uint8_t error_template[WALLPAPER_STATUS_FRAME_BYTES] = {
        0x45, 0x45, 0x50, 0x57, 0x01, 0xff, 0x14, 0x00,
        0x04, 0x03, 0x02, 0x01, 0x05, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00,
        0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    uint8_t output[WALLPAPER_STATUS_FRAME_BYTES];
    for (size_t index = 0; index < sizeof(errors) / sizeof(errors[0]); ++index) {
        uint8_t expected[sizeof(error_template)];
        memcpy(expected, error_template, sizeof(expected));
        expected[14] = (uint8_t)(index + 1U);
        wallpaper_status_frame_t status = status_for(WALLPAPER_OP_ERROR);
        status.state = WALLPAPER_STATE_ERROR;
        status.error_code = errors[index];
        status.logical_window = 0U;
        memset(output, 0, sizeof(output));
        assert(wallpaper_protocol_encode_status(
                   &status, output, sizeof(output)) == sizeof(output));
        assert(memcmp(output, expected, sizeof(expected)) == 0);
    }

    wallpaper_status_frame_t status = status_for(WALLPAPER_OP_ACCEPTED);
    memset(output, 0xa5, sizeof(output));
    assert(wallpaper_protocol_encode_status(
               &status, output, sizeof(output) - 1U) == 0U);
    for (size_t index = 0; index < sizeof(output); ++index) {
        assert(output[index] == 0xa5);
    }
    assert(wallpaper_protocol_encode_status(NULL, output, sizeof(output)) == 0U);
    assert(wallpaper_protocol_encode_status(&status, NULL, sizeof(output)) == 0U);

    status = status_for(WALLPAPER_OP_ERROR);
    status.state = WALLPAPER_STATE_ERROR;
    status.error_code = (wallpaper_error_code_t)-1;
    status.logical_window = 0U;
    memset(output, 0xa5, sizeof(output));
    assert(wallpaper_protocol_encode_status(
               &status, output, sizeof(output)) == 0U);
    for (size_t index = 0; index < sizeof(output); ++index) {
        assert(output[index] == 0xa5);
    }

    status.opcode = WALLPAPER_OP_BEGIN;
    assert(wallpaper_protocol_encode_status(
               &status, output, sizeof(output)) == 0U);
    status = status_for(WALLPAPER_OP_ACCEPTED);
    status.state = (wallpaper_protocol_state_t)UINT8_MAX;
    assert(wallpaper_protocol_encode_status(
               &status, output, sizeof(output)) == 0U);
    status = status_for(WALLPAPER_OP_ACCEPTED);
    status.next_offset = WALLPAPER_CANONICAL_TOTAL_LENGTH + 1U;
    assert(wallpaper_protocol_encode_status(
               &status, output, sizeof(output)) == 0U);
}

static void test_status_opcode_state_contract(void)
{
    uint8_t output[WALLPAPER_STATUS_FRAME_BYTES];
    wallpaper_status_frame_t status = status_for(WALLPAPER_OP_ACCEPTED);
    memset(output, 0xa5, sizeof(output));
    status.opcode = WALLPAPER_OP_READY;
    status.transfer_id = 0U;
    status.state = WALLPAPER_STATE_IDLE;
    status.logical_window = 0U;
    assert(wallpaper_protocol_encode_status(
               &status, output, sizeof(output)) == sizeof(output));

    status = status_for(WALLPAPER_OP_ACCEPTED);
    status.item_id = 1U;
    assert(wallpaper_protocol_encode_status(
               &status, output, sizeof(output)) == 0U);

    status = status_for(WALLPAPER_OP_COMMITTED);
    status.state = WALLPAPER_STATE_COMMITTED;
    assert(wallpaper_protocol_encode_status(
               &status, output, sizeof(output)) == 0U);
    status.item_id = 1U;
    assert(wallpaper_protocol_encode_status(
               &status, output, sizeof(output)) == sizeof(output));

    status = status_for(WALLPAPER_OP_ABORTED);
    status.state = WALLPAPER_STATE_ABORTED;
    assert(wallpaper_protocol_encode_status(
               &status, output, sizeof(output)) == sizeof(output));
}

static void test_zero_repository_count_status_contract(void)
{
    static const wallpaper_opcode_t opcodes[] = {
        WALLPAPER_OP_READY,
        WALLPAPER_OP_ACCEPTED,
        WALLPAPER_OP_PROGRESS,
        WALLPAPER_OP_ERROR,
        WALLPAPER_OP_ABORTED,
    };
    uint8_t output[WALLPAPER_STATUS_FRAME_BYTES];
    for (size_t index = 0U; index < sizeof(opcodes) / sizeof(opcodes[0]);
         ++index) {
        wallpaper_status_frame_t status = status_for(opcodes[index]);
        status.repository_count = 0U;
        if (status.opcode == WALLPAPER_OP_READY) {
            status.transfer_id = 0U;
            status.state = WALLPAPER_STATE_IDLE;
            status.logical_window = 0U;
        } else if (status.opcode == WALLPAPER_OP_ERROR) {
            status.state = WALLPAPER_STATE_ERROR;
            status.error_code = WALLPAPER_ERROR_INTERNAL;
            status.logical_window = 0U;
        } else if (status.opcode == WALLPAPER_OP_ABORTED) {
            status.state = WALLPAPER_STATE_ABORTED;
            status.logical_window = 0U;
        }
        assert(wallpaper_protocol_encode_status(
                   &status, output, sizeof(output)) == sizeof(output));
    }

    wallpaper_status_frame_t committed = status_for(WALLPAPER_OP_COMMITTED);
    committed.state = WALLPAPER_STATE_COMMITTED;
    committed.logical_window = 0U;
    committed.repository_count = 0U;
    committed.item_id = 1U;
    assert(wallpaper_protocol_encode_status(
               &committed, output, sizeof(output)) == 0U);
}

static void test_storage_info_golden_crc_and_atomic_failures(void)
{
    static const uint8_t expected[WALLPAPER_STORAGE_INFO_BYTES] = {
        0x45, 0x45, 0x50, 0x53, 0x01, 0x07, 0x38, 0x00,
        0x00, 0x00, 0x70, 0x00, 0x56, 0x34, 0x12, 0x00,
        0xaa, 0xcb, 0x5d, 0x00, 0x00, 0x00, 0x02, 0x00,
        0x00, 0x00, 0x50, 0x00, 0x00, 0x00, 0x01, 0x00,
        0x78, 0x56, 0x34, 0x12, 0x67, 0x45, 0x03, 0x00,
        0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01,
        0x03, 0x00, 0x08, 0x00, 0x84, 0xbf, 0xb2, 0x32,
    };
    const wallpaper_storage_info_t info = {
        .geometry_valid = true,
        .reservation_active = true,
        .cleanup_pending = true,
        .total_bytes = UINT64_C(0x700000),
        .used_bytes = UINT64_C(0x123456),
        .free_bytes = UINT64_C(0x5dcbaa),
        .reclaimable_bytes = UINT64_C(0x20000),
        .max_acceptable_bytes = UINT64_C(0x500000),
        .reserve_bytes = UINT64_C(0x10000),
        .staging_expected_bytes = UINT64_C(0x12345678),
        .committed_blob_bytes = UINT64_C(0x34567),
        .generation = UINT64_C(0x0102030405060708),
        .custom_count = 3U,
        .custom_limit = 8U,
    };
    uint8_t output[WALLPAPER_STORAGE_INFO_BYTES];
    memset(output, 0xa5, sizeof(output));
    assert(wallpaper_protocol_encode_storage_info(
               &info, output, sizeof(output)) == sizeof(output));
    assert(memcmp(output, expected, sizeof(expected)) == 0);

    memset(output, 0xa5, sizeof(output));
    assert(wallpaper_protocol_encode_storage_info(
               &info, output, sizeof(output) - 1U) == 0U);
    for (size_t index = 0U; index < sizeof(output); ++index) {
        assert(output[index] == 0xa5);
    }
    wallpaper_storage_info_t overflow = info;
    uint64_t *const counters[] = {
        &overflow.total_bytes,
        &overflow.used_bytes,
        &overflow.free_bytes,
        &overflow.reclaimable_bytes,
        &overflow.max_acceptable_bytes,
        &overflow.reserve_bytes,
        &overflow.staging_expected_bytes,
        &overflow.committed_blob_bytes,
    };
    for (size_t field = 0U;
         field < sizeof(counters) / sizeof(counters[0]); ++field) {
        overflow = info;
        *counters[field] = (uint64_t)UINT32_MAX + 1U;
        memset(output, 0xa5, sizeof(output));
        assert(wallpaper_protocol_encode_storage_info(
                   &overflow, output, sizeof(output)) == 0U);
        for (size_t index = 0U; index < sizeof(output); ++index) {
            assert(output[index] == 0xa5);
        }
    }
    wallpaper_storage_info_t invalid_contract = info;
    invalid_contract.reserve_bytes--;
    assert(wallpaper_protocol_encode_storage_info(
               &invalid_contract, output, sizeof(output)) == 0U);
    invalid_contract = info;
    invalid_contract.custom_limit--;
    assert(wallpaper_protocol_encode_storage_info(
               &invalid_contract, output, sizeof(output)) == 0U);
}

int main(void)
{
    test_storage_info_golden_crc_and_atomic_failures();
    test_begin_golden_and_caller_owned_spans();
    test_begin_name_boundaries_and_utf8();
    test_utf8_branch_matrix();
    test_header_only_control_vectors_and_every_opcode();
    test_control_rejects_invalid_envelopes_and_format();
    test_common_header_inspection_preserves_raw_identity();
    test_data_golden_crc_and_boundaries();
    test_data_rejects_malformed_frames();
    test_status_golden_vectors_and_all_response_opcodes();
    test_stable_error_codes_and_encode_failure_is_atomic();
    test_status_opcode_state_contract();
    test_zero_repository_count_status_contract();
    test_legacy_positional_status_initializer_keeps_v1_layout();
    test_legacy_positional_value_layouts_keep_their_prefixes();
    test_v2_capabilities_golden_and_atomic_failures();
    test_v2_control_golden_and_validation();
    test_v2_status_golden_and_invalid_version_is_atomic();
    puts("EEBADGE_WALLPAPER_PROTOCOL_HOST_OK vectors=2 overflow=8 errors=17");
    return 0;
}
