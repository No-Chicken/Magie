#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gif_bank.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static esp_partition_t partition;
static unsigned char *storage;
static unsigned maps, unmaps;
const esp_partition_t *esp_partition_find_first(int type, int subtype, const char *label)
{ CHECK(type == 1 && subtype == ESP_PARTITION_SUBTYPE_ANY && !strcmp(label, "storage")); return &partition; }
esp_err_t esp_partition_mmap(const esp_partition_t *part, size_t offset, size_t size, int mode, const void **map, esp_partition_mmap_handle_t *handle)
{ CHECK(part == &partition && !offset && size == partition.size && mode == 0); *map = storage; *handle = 7; maps++; return ESP_OK; }
void esp_partition_munmap(esp_partition_mmap_handle_t handle) { CHECK(handle == 7); unmaps++; }
static uint16_t u16(const unsigned char *p) { uint16_t v; memcpy(&v,p,2); return v; }
static uint32_t u32(const unsigned char *p) { uint32_t v; memcpy(&v,p,4); return v; }
int main(int argc, char **argv)
{
    CHECK(argc == 2);
    FILE *file = fopen(argv[1], "rb"); CHECK(file);
    CHECK(!fseek(file, 0, SEEK_END)); long size = ftell(file); CHECK(size > 0);
    CHECK(!fseek(file, 0, SEEK_SET)); partition.size = (uint32_t)size;
    storage = malloc(partition.size); CHECK(storage);
    CHECK(fread(storage, 1, partition.size, file) == partition.size); CHECK(!fclose(file));
    gif_bank_t bank; CHECK(gif_bank_open(0, &bank) == ESP_OK);
    CHECK(bank.fmt == u16(storage+6) && bank.frames == u16(storage+8));
    CHECK(bank.width == u16(storage+10) && bank.height == u16(storage+12));
    CHECK(bank.stride == u16(storage+14) && bank.max_enc == u32(storage+16));
    size_t payload = (20 + 10 * (size_t)bank.frames + 63) / 64 * 64;
    uint32_t loop = 0;
    for (uint16_t i = 0; i < bank.frames; ++i) {
        uint32_t length = 0, offset = u32(storage+20+2*bank.frames+4*i);
        const uint8_t *frame = gif_bank_frame(&bank, i, &length);
        CHECK(length == u32(storage+20+6*bank.frames+4*i));
        CHECK(frame == storage+payload+offset && length <= bank.max_enc);
        CHECK(gif_bank_delay_ms(&bank,i) == u16(storage+20+2*i));
        loop += u16(storage+20+2*i);
    }
    CHECK(gif_bank_loop_ms(&bank) == loop);
    CHECK(!gif_bank_frame(&bank, bank.frames, NULL));
    gif_bank_close(&bank); gif_bank_close(&bank); CHECK(maps == 1 && unmaps == 1);
    free(storage); puts("EEGF_NATIVE_FIXTURE_OK"); return 0;
}
