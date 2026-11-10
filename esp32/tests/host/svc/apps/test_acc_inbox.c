#include "svc_acc_inbox.h"
#include <assert.h>

int main(void) {
    svc_acc_inbox_t box = {0};
    svc_acc_packet_t packet;
    uint8_t data[2] = {42, 9}, dst[2];
    svc_acc_inbox_push(&box,0x70,data,2);
    assert(!svc_acc_inbox_pop(&box,&packet));
    box.enabled = true;
    for (unsigned i=0; i<10; i++) {
        data[1] = (uint8_t)i;
        svc_acc_inbox_push(&box,0x70,data,2);
    }
    for (unsigned i=0; i<SVC_ACC_QUEUE_SIZE; i++) {
        bool readable = svc_acc_inbox_pop(&box,&packet);
        assert(readable && packet.type == 0x70 && packet.len == 2);
        assert(svc_acc_packet_read(&packet,&readable,dst,1) == -1 && readable);
        assert(svc_acc_packet_read(&packet,&readable,dst,2) == 2);
        assert(dst[0] == 42 && dst[1] == i);
        assert(svc_acc_packet_read(&packet,&readable,dst,2) == -2);
    }
    assert(!svc_acc_inbox_pop(&box,&packet));
    svc_acc_inbox_push(&box,0x7f,NULL,0);
    bool readable = svc_acc_inbox_pop(&box,&packet);
    assert(readable && svc_acc_packet_read(&packet,&readable,NULL,0) == 0 && !readable);
    return 0;
}
