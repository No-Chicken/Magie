/* Whole-canvas pixel equivalence and real LVGL submissions, without draw mocks. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "apps/ui_app_draw.h"

static const char *case_name;
#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL %s line %d: %s\n", case_name, __LINE__, #x); exit(1); \
} } while (0)

typedef struct { unsigned rect, image, arc, label; } draw_counts_t;
static draw_counts_t calls;
void counted_rect(lv_layer_t *layer, const lv_draw_rect_dsc_t *dsc, const lv_area_t *area)
{ calls.rect++; lv_draw_rect(layer, dsc, area); }
void counted_image(lv_layer_t *layer, const lv_draw_image_dsc_t *dsc, const lv_area_t *area)
{ calls.image++; lv_draw_image(layer, dsc, area); }
void counted_arc(lv_layer_t *layer, const lv_draw_arc_dsc_t *dsc)
{ calls.arc++; lv_draw_arc(layer, dsc); }
void counted_label(lv_layer_t *layer, const lv_draw_label_dsc_t *dsc, const lv_area_t *area)
{ calls.label++; lv_draw_label(layer, dsc, area); }

void reference_draw_frame_region(lv_obj_t *, const tinyrt_frame_t *, int32_t, int32_t, const lv_area_t *);
static unsigned comparisons;
static unsigned submission_checks;

static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels)
{ (void)area; (void)pixels; lv_display_flush_ready(display); }

static void make_frame(tinyrt_frame_t *frame)
{
    memset(frame, 0, sizeof(*frame));
    frame->count = 10;
    frame->commands[0] = (tinyrt_draw_command_t){.kind=TINYRT_DRAW_CLEAR, .rgb=0x112233};
    frame->commands[1] = (tinyrt_draw_command_t){.kind=TINYRT_DRAW_RECT,
        .x=90, .y=80, .w=280, .h=260, .rgb=0xffff00};
    frame->commands[2] = (tinyrt_draw_command_t){.kind=TINYRT_DRAW_ARC,
        .x=190, .y=170, .radius=40, .thickness=4, .start_angle=20, .end_angle=280, .rgb=0xff00ff};
    frame->commands[3] = (tinyrt_draw_command_t){.kind=TINYRT_DRAW_TEXT,
        .x=150, .y=150, .rgb=0xffffff};
    strcpy(frame->commands[3].text, "COVERED");
    frame->commands[4] = (tinyrt_draw_command_t){.kind=TINYRT_DRAW_RGB565,
        .x=105, .y=95, .w=256, .h=240};
    frame->commands[5] = (tinyrt_draw_command_t){.kind=TINYRT_DRAW_RECT,
        .x=130, .y=130, .w=20, .h=20, .rgb=0xff0000};
    frame->commands[6] = (tinyrt_draw_command_t){.kind=TINYRT_DRAW_ROUND_RECT,
        .x=140, .y=140, .w=40, .h=40, .radius=10, .rgb=0xffffff};
    frame->commands[7] = frame->commands[2];
    frame->commands[8] = (tinyrt_draw_command_t){.kind=TINYRT_DRAW_TEXT_BOX,
        .x=190, .y=190, .w=60, .h=30, .font_px=24, .rgb=0xffffff};
    strcpy(frame->commands[8].text, "25:00");
    frame->commands[9] = (tinyrt_draw_command_t){.kind=TINYRT_DRAW_TEXT,
        .x=240, .y=240, .rgb=0x123456};
    strcpy(frame->commands[9].text, "OVERLAY");
    frame->pixel_bytes = 256 * 240 * 2;
    for (unsigned i = 0; i < frame->pixel_bytes; i++) frame->pixels[i] = (uint8_t)(i * 13u + 7u);
}

/* A Level 4 frame owns a separate slice for each image. Render commands in
 * order through the frozen single-image renderer so LVGL consumes each
 * descriptor before the next changes its size, stride or data pointer. */
static void full_replay(lv_obj_t *canvas,const tinyrt_frame_t *frame,const lv_area_t *region)
{
    unsigned images=0;
    for (uint32_t i=0;i<frame->count;++i)
        if (frame->commands[i].kind==TINYRT_DRAW_RGB565) images++;
    if (images<2) {
        reference_draw_frame_region(canvas,frame,466,466,region);
        return;
    }
    static tinyrt_frame_t single;
    single.count=1;
    for (uint32_t i=0;i<frame->count;++i) {
        single.commands[0]=frame->commands[i];
        const tinyrt_draw_command_t *c=&frame->commands[i];
        if (c->kind==TINYRT_DRAW_RGB565) {
            single.pixel_bytes=(uint32_t)c->w*(uint32_t)c->h*2;
            CHECK(c->pixel_offset<=frame->pixel_bytes && single.pixel_bytes<=frame->pixel_bytes-c->pixel_offset);
            memcpy(single.pixels,frame->pixels+c->pixel_offset,single.pixel_bytes);
        }
        reference_draw_frame_region(canvas,&single,466,466,region);
    }
}

static void compare(const char *name, lv_obj_t *actual, lv_obj_t *reference,
                    lv_draw_buf_t *a, lv_draw_buf_t *b,
                    const tinyrt_frame_t *frame, const lv_area_t *region)
{
    case_name = name;
    /* A nonblack sentinel detects changes outside the submitted damage region. */
    memset(a->data, 0xa5, 466u * a->header.stride);
    memset(b->data, 0xa5, 466u * b->header.stride);
    full_replay(reference,frame,region);
    calls = (draw_counts_t){0};
    ui_app_draw_frame_region(actual, frame, 466, 466, region, NULL);
    CHECK(memcmp(a->data, b->data, 466u * a->header.stride) == 0);
    comparisons++;
}

static void expect_submissions(unsigned rect, unsigned image, unsigned arc, unsigned label)
{
    if (calls.rect != rect || calls.image != image || calls.arc != arc || calls.label != label) {
        fprintf(stderr, "FAIL %s submissions rect/image/arc/label: got %u/%u/%u/%u, want %u/%u/%u/%u\n",
                case_name, calls.rect, calls.image, calls.arc, calls.label, rect, image, arc, label);
        exit(1);
    }
    submission_checks++;
}

int main(void)
{
    case_name = "setup";
    lv_init();
    lv_display_t *display = lv_display_create(466, 466); CHECK(display);
    static uint8_t display_buffer[466 * 16 * 4];
    lv_display_set_buffers(display, display_buffer, NULL, sizeof(display_buffer), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, flush);
    for (unsigned format = 0; format < 2; format++) {
        lv_color_format_t cf = format ? LV_COLOR_FORMAT_RGB888 : LV_COLOR_FORMAT_RGB565;
        lv_draw_buf_t *a = lv_draw_buf_create(466, 466, cf, LV_STRIDE_AUTO);
        lv_draw_buf_t *b = lv_draw_buf_create(466, 466, cf, LV_STRIDE_AUTO); CHECK(a && b);
        lv_obj_t *actual = lv_canvas_create(NULL), *reference = lv_canvas_create(NULL);
        CHECK(actual && reference);
        lv_canvas_set_draw_buf(actual, a); lv_canvas_set_draw_buf(reference, b);
        static tinyrt_frame_t frame;
        make_frame(&frame);
        const tinyrt_draw_command_t image = frame.commands[4];
        lv_area_t exact = {105, 95, 360, 334}, inside = {120, 110, 280, 290};
#define COMPARE(name, region) compare(name, actual, reference, a, b, &frame, region)
        COMPARE("covered prefix skips rect/arc/text and preserves overlays", &exact);
        expect_submissions(2, 1, 1, 2);
        COMPARE("interior damage", &inside); expect_submissions(2, 1, 1, 2);
        const lv_area_t uncovered[] = {
            {104, 95, 360, 334}, {105, 94, 360, 334},
            {105, 95, 361, 334}, {105, 95, 360, 335}
        };
        for (unsigned i = 0; i < sizeof(uncovered) / sizeof(uncovered[0]); i++) {
            COMPARE("one uncovered edge retains prefix", &uncovered[i]);
            expect_submissions(4, 1, 2, 3);
        }
        COMPARE("full redraw retains prefix", NULL); expect_submissions(4, 1, 2, 3);
        frame.commands[6] = image;
        COMPARE("last covering image also erases intervening overlay", &exact);
        expect_submissions(0, 1, 1, 2);
        frame.commands[6].x = 110;
        COMPARE("shifted last image covers interior", &inside); expect_submissions(0, 1, 1, 2);
        COMPARE("later partial image must remain after earlier covering image", &exact);
        expect_submissions(1, 2, 1, 2);
        make_frame(&frame);
        frame.pixel_bytes--;
        COMPARE("short pixel payload retains prefix", &exact); expect_submissions(4, 0, 2, 3);
        frame.pixel_bytes += 2;
        COMPARE("long pixel payload retains prefix", &exact); expect_submissions(4, 0, 2, 3);
        frame.pixel_bytes--;
        const tinyrt_draw_command_t invalid_images[] = {
            {.kind=TINYRT_DRAW_RGB565, .x=-1, .y=95, .w=256, .h=240},
            {.kind=TINYRT_DRAW_RGB565, .x=105, .y=-1, .w=256, .h=240},
            {.kind=TINYRT_DRAW_RGB565, .x=300, .y=95, .w=256, .h=240},
            {.kind=TINYRT_DRAW_RGB565, .x=105, .y=300, .w=256, .h=240},
            {.kind=TINYRT_DRAW_RGB565, .x=105, .y=95, .w=257, .h=240},
            {.kind=TINYRT_DRAW_RGB565, .x=105, .y=95, .w=256, .h=241},
            {.kind=TINYRT_DRAW_RGB565, .x=105, .y=95, .w=0, .h=240},
            {.kind=TINYRT_DRAW_RGB565, .x=105, .y=95, .w=256, .h=0}
        };
        for (unsigned i = 0; i < sizeof(invalid_images) / sizeof(invalid_images[0]); i++) {
            frame.commands[4] = invalid_images[i];
            COMPARE("invalid image retains prefix", &exact); expect_submissions(4, 0, 2, 3);
        }
        frame.commands[4] = image;
        const lv_area_t invalid_regions[] = {
            {-1, 95, 360, 334}, {105, -1, 360, 334},
            {105, 95, 466, 334}, {105, 95, 360, 466},
            {140, 140, 139, 150}, {140, 140, 150, 139}
        };
        for (unsigned i = 0; i < sizeof(invalid_regions) / sizeof(invalid_regions[0]); i++) {
            COMPARE("invalid damage retains prefix", &invalid_regions[i]);
            expect_submissions(4, 1, 2, i < 4 ? 3 : 2);
        }
        frame.pixel_bytes = 2 * 16 * 16 * 2;
        frame.commands[4] = (tinyrt_draw_command_t){.kind=TINYRT_DRAW_RGB565, .x=105, .y=95, .w=16, .h=16};
        frame.commands[6] = (tinyrt_draw_command_t){.kind=TINYRT_DRAW_RGB565, .x=108, .y=96, .w=32, .h=8, .pixel_offset=512};
        frame.pixels[512]^=0xff;
        lv_area_t mixed = {108, 98, 116, 102};
        COMPARE("different image dimensions and offsets retain full replay", &mixed);
        expect_submissions(3, 2, 2, 2);
        frame.commands[6].y = 200;
        COMPARE("later noncovering different dimensions still require fallback", &mixed);
        expect_submissions(3, 2, 2, 2);
        make_frame(&frame);
        for (unsigned n = 0; n < 48; n++) {
            frame.commands[4] = image;
            frame.commands[4].x += (int32_t)(n % 8);
            frame.commands[4].y += (int32_t)(n % 6);
            lv_area_t region = {(int32_t)(100 + n % 24), (int32_t)(90 + n % 20), 350, 320};
            COMPARE("varied image position and damage bounds", &region);
        }
        /* Completion must consume borrowed frame pixels before the caller reuses them. */
        make_frame(&frame); COMPARE("draw completes before borrowed frame reuse", &exact);
        memset(frame.pixels, 0, frame.pixel_bytes);
        CHECK(memcmp(a->data, b->data, 466u * a->header.stride) == 0);
        lv_obj_delete(actual); lv_obj_delete(reference);
        lv_draw_buf_destroy(a); lv_draw_buf_destroy(b);
#undef COMPARE
    }
    lv_display_delete(display); lv_deinit();
    printf("PASS %u original/production whole-canvas pixel comparisons (RGB565/RGB888), %u native submission checks\n",
           comparisons, submission_checks);
    return 0;
}
