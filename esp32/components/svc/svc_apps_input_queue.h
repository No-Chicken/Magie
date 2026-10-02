#pragma once
#include <stdbool.h>
#include <stdint.h>
/* Protected by the service lock. Adjacent motion coalesces; edges keep order.
 * Overflow discards the uncertain gesture and delivers a mandatory cancel. */
typedef struct {uint32_t session;int32_t kind,x,y;} svc_apps_input_t;
typedef struct {
    svc_apps_input_t events[8];
    uint32_t session,read,count;
    bool pressed;
} svc_apps_input_queue_t;
static inline bool svc_apps_input_push(svc_apps_input_queue_t *q,uint32_t session,
                                       int32_t kind,int32_t x,int32_t y) {
    if(!session||(kind!=1&&kind!=3&&kind!=4&&kind!=5&&kind!=6))return false;
    if(q->session!=session){q->session=session;q->count=q->read=0;q->pressed=false;}
    if((kind==1||kind==4)&&!q->pressed)return true;
    if(kind==4&&q->count){
        svc_apps_input_t *last=&q->events[(q->read+q->count-1)%8];
        if(last->kind==4){last->x=x;last->y=y;return true;}
    }
    if(q->count==8||(kind==3&&q->pressed)){
        q->events[0]=(svc_apps_input_t){session,5,0,0};
        q->read=0;q->count=1;q->pressed=false;return false;
    }
    q->events[(q->read+q->count++)%8]=(svc_apps_input_t){session,kind,x,y};
    if(kind==3)q->pressed=true;
    if(kind==1||kind==5)q->pressed=false;
    return true;
}
static inline bool svc_apps_input_pop(svc_apps_input_queue_t *q,svc_apps_input_t *event) {
    if(!q->count)return false;
    *event=q->events[q->read++%8];q->count--;return true;
}
