#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
/* 比较限定横向范围的最终 RGB565 像素，保留其余像素与 stride padding。 */
static inline uint32_t ui_app_draw_commit_region_rows(uint8_t *dst,const uint8_t *src,
                                               uint32_t stride,uint32_t x,uint32_t width,
                                               uint32_t rows,uint8_t *changed)
{
    uint32_t count=0;
    for(uint32_t row=0;row<rows;row++) {
        uint8_t *d=dst+(size_t)row*stride+(size_t)x*2;
        const uint8_t *s=src+(size_t)row*stride+(size_t)x*2;
        changed[row]=(uint8_t)(memcmp(d,s,(size_t)width*2)!=0);
        if(changed[row]) { memcpy(d,s,(size_t)width*2);count++; }
    }
    return count;
}
static inline uint32_t ui_app_draw_commit_rows(uint8_t *dst,const uint8_t *src,
                                               uint32_t stride,uint32_t width,
                                               uint32_t rows,uint8_t *changed)
{
    return ui_app_draw_commit_region_rows(dst,src,stride,0,width,rows,changed);
}
