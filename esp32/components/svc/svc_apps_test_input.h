#ifndef SVC_APPS_TEST_INPUT_H
#define SVC_APPS_TEST_INPUT_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
static inline bool svc_apps_test_motion_parse(const char *p,int32_t values[3]) {
    if (!p || !values) return false;
    for (unsigned i=0;i<3;i++) {
        bool negative=*p=='-';if(negative)p++;
        unsigned digits=0;int32_t value=0;
        while(*p>='0'&&*p<='9') {
            if(++digits>5)return false;
            value=value*10+(*p++-'0');
        }
        if(!digits||value>16000)return false;
        values[i]=negative?-value:value;
        if(i<2){if(*p++!=' ')return false;}else if(*p)return false;
    }
    return true;
}
/* Bench-only grammar: exact decimal coordinates, no prefix/trailing garbage. */
static inline bool svc_apps_test_touch_parse(const char *line,int32_t *x,int32_t *y) {
    if (!line || !x || !y) return false;
    if (!strcmp(line,"APP_TEST_TOUCH")) { *x=233; *y=233; return true; }
    static const char prefix[]="APP_TEST_TOUCH ";
    if (strncmp(line,prefix,sizeof(prefix)-1)) return false;
    const char *p=line+sizeof(prefix)-1; uint32_t values[2]={0,0};
    for (unsigned i=0;i<2;i++) {
        unsigned digits=0;
        while (*p>='0' && *p<='9') {
            if (++digits>4) return false;
            values[i]=values[i]*10u+(uint32_t)(*p++-'0');
        }
        if (!digits || values[i]>4095) return false;
        if (i==0) { if (*p++!=' ') return false; }
        else if (*p) return false;
    }
    *x=(int32_t)values[0]; *y=(int32_t)values[1]; return true;
}
static inline bool svc_apps_test_pointer_parse(const char *line,int32_t *kind,int32_t *x,int32_t *y) {
    static const char prefix[]="APP_TEST_POINTER ",touch[]="APP_TEST_TOUCH ";
    if(!line||!kind||!x||!y||strncmp(line,prefix,sizeof(prefix)-1))return false;
    const char *p=line+sizeof(prefix)-1;
    if((p[0]!='1'&&p[0]!='3'&&p[0]!='4'&&p[0]!='5')||p[1]!=' ')return false;
    size_t n=strlen(p+2);char translated[80];int32_t tx,ty;
    if(n+sizeof(touch)>sizeof(translated))return false;
    memcpy(translated,touch,sizeof(touch)-1);memcpy(translated+sizeof(touch)-1,p+2,n+1);
    if(!svc_apps_test_touch_parse(translated,&tx,&ty))return false;
    *kind=p[0]-'0';*x=tx;*y=ty;return true;
}
#endif
