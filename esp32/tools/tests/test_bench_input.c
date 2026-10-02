#include "svc_apps_test_input.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    int32_t kind=0,px=0,py=0;
    assert(svc_apps_test_pointer_parse("APP_TEST_POINTER 3 283 405",&kind,&px,&py)&&kind==3&&px==283&&py==405);
    assert(svc_apps_test_pointer_parse("APP_TEST_POINTER 5 0 0",&kind,&px,&py)&&kind==5);
    assert(!svc_apps_test_pointer_parse("APP_TEST_POINTER 2 283 405",&kind,&px,&py));
    assert(!svc_apps_test_pointer_parse("APP_TEST_POINTER 3 283 405x",&kind,&px,&py));
    int32_t x=0,y=0;
    assert(svc_apps_test_touch_parse("APP_TEST_TOUCH",&x,&y) && x==233 && y==233);
    assert(svc_apps_test_touch_parse("APP_TEST_TOUCH 100 400",&x,&y) && x==100 && y==400);
    const char *bad[]={"APP_TEST_TOUCHING","APP_TEST_TOUCH -1 400","APP_TEST_TOUCH 1 4096","APP_TEST_TOUCH 1 2 extra","APP_TEST_TOUCH 9999999999999999999 2","APP_TEST_TOUCH 1","APP_TEST_TOUCH +1 2","APP_TEST_TOUCH 1 2 ","APP_TEST_TOUCH 1 2x"};
    for (unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);i++) {
        x=7;y=8; assert(!svc_apps_test_touch_parse(bad[i],&x,&y));assert(x==7&&y==8);
    }
    puts("bench input: 24 assertions passed (TOUCH and POINTER)");return 0;
}
