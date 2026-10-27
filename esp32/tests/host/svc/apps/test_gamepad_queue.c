#include "svc_apps_gamepad_queue.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){printf("FAIL %d %s\n",__LINE__,#x);exit(1);}}while(0)
static svc_apps_pad_t pad(uint32_t buttons,int32_t sticks,bool connected){
 svc_apps_pad_t e={buttons,sticks,connected?SVC_APPS_PAD_CONNECTED:0,0};return e;
}
int main(void){
 svc_apps_pad_queue_t q;memset(&q,0,sizeof(q));svc_apps_pad_t e,s;
 CHECK(!svc_apps_pad_pop(&q,&e));
 /* 未订阅：只记住最新状态，不入队。 */
 s=pad(1,0,true);svc_apps_pad_store(&q,&s,false);
 CHECK(q.count==0&&q.current.buttons==1);
 CHECK(svc_apps_pad_begin(&q,true,&e)&&e.buttons==0&&(e.arg&SVC_APPS_PAD_CONNECTED));
 /* 摇杆合并、按键保序。 */
 s=pad(1,5,true);svc_apps_pad_store(&q,&s,true);
 s=pad(1,9,true);svc_apps_pad_store(&q,&s,true);
 s=pad(0,9,true);svc_apps_pad_store(&q,&s,true);
 s=pad(2,9,true);svc_apps_pad_store(&q,&s,true);
 CHECK(q.count==3);
 /* 切换前按住的 bit0：松开之前一律屏蔽。 */
 CHECK(svc_apps_pad_pop(&q,&e)&&e.buttons==0&&e.sticks==9);
 CHECK(svc_apps_pad_pop(&q,&e)&&e.buttons==0);
 CHECK(q.held==0);
 CHECK(svc_apps_pad_pop(&q,&e)&&e.buttons==2);
 CHECK(!svc_apps_pad_pop(&q,&e));
 /* 溢出覆盖队尾：中间的短按会丢，但最后一个状态总是真实的。 */
 for(uint32_t i=0;i<12;i++){s=pad(i&1?4:0,(int32_t)i,true);svc_apps_pad_store(&q,&s,true);}
 CHECK(q.count==8);
 for(unsigned i=0;i<7;i++)CHECK(svc_apps_pad_pop(&q,&e));
 CHECK(svc_apps_pad_pop(&q,&e)&&e.buttons==4&&e.sticks==11);
 /* 断开事件携带 flags 变化，不会被合并进连接状态。 */
 s=pad(0,0,true);svc_apps_pad_store(&q,&s,true);
 s=pad(0,0,false);svc_apps_pad_store(&q,&s,true);
 CHECK(q.count==2);
 /* 新会话清掉旧会话的事件；未连接不补发。 */
 CHECK(!svc_apps_pad_begin(&q,true,&e)&&q.count==0);
 s=pad(8,0,true);svc_apps_pad_store(&q,&s,false);
 CHECK(!svc_apps_pad_begin(&q,false,&e)&&q.held==8);
 puts("GAMEPAD_QUEUE PASS coalescing, order, overflow, held mask and replay");
}
