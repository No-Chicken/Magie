#include "ui_app_draw_rows.h"
#include <stdio.h>
#include <stdlib.h>
#define CHECK(c) do { if(!(c)){fprintf(stderr,"FAIL line %d\n",__LINE__);exit(1);} } while(0)
int main(void) {
 uint8_t canvas[40],strip[40],changed[4];
 memset(canvas,0xaa,sizeof(canvas));memcpy(strip,canvas,sizeof(canvas));
 CHECK(ui_app_draw_commit_rows(canvas,strip,10,4,4,changed)==0);
 /* A bounded span must ignore changed outside pixels and stride padding. */
 memset(canvas,0xaa,sizeof(canvas));memset(strip,0xbb,sizeof(strip));
 for(unsigned row=0;row<4;row++)memset(strip+row*10+2,0xaa,4);
 CHECK(ui_app_draw_commit_region_rows(canvas,strip,10,1,2,4,changed)==0);
 strip[12]=0x34;strip[13]=0x12;strip[35]=0x56;
 CHECK(ui_app_draw_commit_region_rows(canvas,strip,10,1,2,4,changed)==2);
 CHECK(!changed[0]&&changed[1]&&!changed[2]&&changed[3]);
 for(unsigned row=0;row<4;row++) {
   CHECK(canvas[row*10]==0xaa&&canvas[row*10+1]==0xaa);
   for(unsigned i=6;i<10;i++)CHECK(canvas[row*10+i]==0xaa);
 }
 CHECK(canvas[12]==0x34&&canvas[13]==0x12&&canvas[35]==0x56);
 memset(canvas,0xaa,sizeof(canvas));memcpy(strip,canvas,sizeof(canvas));
 /* Padding-only writes are invisible and must not force panel traffic. */
 strip[8]=0;strip[19]=0;
 CHECK(ui_app_draw_commit_rows(canvas,strip,10,4,4,changed)==0&&canvas[8]==0xaa);
 /* Separated dirty rows preserve static rows and byte order exactly. */
 strip[10]=0x34;strip[11]=0x12;strip[37]=0x56;
 CHECK(ui_app_draw_commit_rows(canvas,strip,10,4,4,changed)==2);
 CHECK(!changed[0]&&changed[1]&&!changed[2]&&changed[3]);
 CHECK(canvas[10]==0x34&&canvas[11]==0x12&&canvas[37]==0x56);
 CHECK(canvas[19]==0xaa&&canvas[20]==0xaa);
 CHECK(ui_app_draw_commit_rows(canvas,strip,10,4,4,changed)==0);
 puts("DRAW_ROWS PASS");return 0;
}
