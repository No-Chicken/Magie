#include "svc_apps_input_queue.h"
#include <stdio.h>
#include <stdlib.h>
#define CHECK(x) do{if(!(x)){printf("FAIL %d %s\n",__LINE__,#x);exit(1);}}while(0)
int main(void){
 svc_apps_input_queue_t q={0};svc_apps_input_t e;
 CHECK(!svc_apps_input_pop(&q,&e));
 CHECK(svc_apps_input_push(&q,1,3,10,11));CHECK(svc_apps_input_push(&q,1,4,20,21));
 CHECK(svc_apps_input_push(&q,1,4,30,31));CHECK(svc_apps_input_push(&q,1,1,30,31));
 CHECK(svc_apps_input_pop(&q,&e)&&e.kind==3&&e.x==10);
 CHECK(svc_apps_input_pop(&q,&e)&&e.kind==4&&e.x==30);
 CHECK(svc_apps_input_pop(&q,&e)&&e.kind==1);
 CHECK(!svc_apps_input_pop(&q,&e));
 /* Lost/overflowed releases must never leave an application holding a button. */
 for(unsigned i=0;i<4;i++){CHECK(svc_apps_input_push(&q,1,3,1,1));CHECK(svc_apps_input_push(&q,1,1,1,1));}
 CHECK(!svc_apps_input_push(&q,1,3,2,2));
 CHECK(svc_apps_input_pop(&q,&e)&&e.kind==5&&e.session==1);
 CHECK(!svc_apps_input_pop(&q,&e));
 CHECK(svc_apps_input_push(&q,1,4,3,3));CHECK(!svc_apps_input_pop(&q,&e));
 CHECK(svc_apps_input_push(&q,1,3,4,4));
 CHECK(svc_apps_input_push(&q,2,3,9,9));
 CHECK(svc_apps_input_pop(&q,&e)&&e.session==2&&e.kind==3);
 CHECK(!svc_apps_input_pop(&q,&e));
 CHECK(svc_apps_input_push(&q,2,5,0,0));CHECK(svc_apps_input_pop(&q,&e)&&e.kind==5);
 CHECK(!svc_apps_input_push(&q,0,3,1,1));CHECK(!svc_apps_input_push(&q,2,99,1,1));
 puts("INPUT_QUEUE PASS coalescing, edge order, overflow cancellation and session isolation");
}
