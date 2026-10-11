#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gif_bank.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static esp_partition_t partition;
static uint8_t *storage;
static unsigned maps, unmaps;
const esp_partition_t *esp_partition_find_first(int type, int subtype, const char *label)
{ CHECK(type == ESP_PARTITION_TYPE_DATA && subtype == ESP_PARTITION_SUBTYPE_ANY && !strcmp(label, "storage")); return &partition; }
esp_err_t esp_partition_mmap(const esp_partition_t *part, size_t offset, size_t size, int mode, const void **map, esp_partition_mmap_handle_t *handle)
{ CHECK(part == &partition && !offset && size == partition.size && mode == ESP_PARTITION_MMAP_DATA); *map = storage; *handle = 42; maps++; return ESP_OK; }
void esp_partition_munmap(esp_partition_mmap_handle_t handle) { CHECK(handle == 42); unmaps++; }
static void u16(uint8_t *p, uint16_t v) { memcpy(p, &v, 2); }
static void u32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    /* Put the partition's exact end against PAGE_NOACCESS, so an out-of-bounds
       parser read faults instead of silently reading an oversized fake array. */
    SYSTEM_INFO si; GetSystemInfo(&si);
    uint8_t *region = VirtualAlloc(NULL, 2 * si.dwPageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    CHECK(region != NULL);
    DWORD previous;
    CHECK(VirtualProtect(region + si.dwPageSize, si.dwPageSize, PAGE_NOACCESS, &previous));
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    partition.size = 256;
    if (!strcmp(argv[1], "truncated-table")) partition.size = 64;
    if (!strcmp(argv[1], "truncated-padding")) partition.size = 70;
    if (!strcmp(argv[1], "short-partition")) partition.size = 63;
    storage = region + si.dwPageSize - partition.size;
    uint32_t offset = !strcmp(argv[1], "unaligned") ? 1 : 0;
    uint8_t *p = storage + offset;
    u32(p, GIF_BANK_MAGIC); u16(p+4, 2); u16(p+6, !strcmp(argv[1], "valid-zlib") ? 2 : 1);
    u16(p+8, 3); u16(p+10, 2); u16(p+12, 2); u16(p+14, 4); u32(p+16, 8);
    for (unsigned i = 0; i < 3; i++) { u16(p+20+2*i, (uint16_t)(10+i)); u32(p+26+4*i, 64*i); u32(p+38+4*i, 4); }
    int valid = !strcmp(argv[1], "valid-mjpeg") || !strcmp(argv[1], "valid-zlib") || !strcmp(argv[1], "unaligned");
    if (valid) { for (unsigned i=0; i<3; i++) memcpy(p+64+64*i, "EEGF", 4); }
    if (!strcmp(argv[1], "truncated-table")) u16(p+8, 65535);
    if (!strcmp(argv[1], "truncated-padding")) u16(p+8, 5); /* table ends at 70, payload starts at 128 */
    if (!strcmp(argv[1], "first-offset")) u32(p+26, 256);
    if (!strcmp(argv[1], "first-length")) u32(p+38, 256);
    if (!strcmp(argv[1], "overflow")) { u32(p+34, UINT32_MAX-63); u32(p+46, 4); }
    if (!strcmp(argv[1], "max-enc")) u32(p+38, 9);
    if (!strcmp(argv[1], "offset-overflow")) offset = UINT32_MAX-31;
    gif_bank_t bank;
    esp_err_t result = gif_bank_open(offset, &bank);
    if (valid) {
        CHECK(result == ESP_OK); CHECK(bank.frames == 3 && bank.width == 2 && bank.height == 2 && bank.frame_bytes == 8);
        CHECK(bank.fmt == (!strcmp(argv[1], "valid-zlib") ? 2 : 1));
        CHECK(gif_bank_loop_ms(&bank) == 33);
        for (uint16_t i=0; i<3; i++) { uint32_t length = 0; const uint8_t *frame = gif_bank_frame(&bank, i, &length); CHECK(length == 4 && !memcmp(frame, "EEGF", 4)); CHECK(gif_bank_delay_ms(&bank, i) == 10+i); }
        CHECK(!gif_bank_frame(&bank, 3, NULL) && !gif_bank_delay_ms(&bank, 3));
        gif_bank_close(&bank); gif_bank_close(&bank);
        CHECK(!bank.mmap_base);
    } else {
        CHECK(result != ESP_OK); CHECK(!bank.mmap_base && !bank.payload);
    }
    CHECK(maps == unmaps);
    CHECK(VirtualFree(region, 0, MEM_RELEASE));
    puts(argv[1]); return 0;
}
