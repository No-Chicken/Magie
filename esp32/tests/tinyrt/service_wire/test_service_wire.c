#include "tinyrt_manager.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef HAVE_WIRE_HELPERS
#include "svc_apps_runtime_profile.h"
#include "svc_apps_wire.h"
#endif
static unsigned checks,failures;
#define CHECK(x) do {checks++;if(!(x)){failures++;fprintf(stderr,"FAIL %u %s\n",__LINE__,#x);}} while(0)
typedef struct {uint32_t length;uint8_t opcode;uint16_t reply_length;uint8_t reply[254],data[72];} request_t;
typedef struct {bool bonded;} ble_ota_security_status_t;
enum {SVC_APPS_FAILED,SVC_APPS_INSTALLING,SVC_APPS_READY};
static tinyrt_manager_t *manager;
static tinyrt_package_metadata_t fixture;
static tinyrt_status_t query_status,list_status;
static bool installing,have_prepared;
static tinyrt_app_info_t prepared;
static unsigned list_calls;
static void ble_ota_security_status_get(ble_ota_security_status_t *s){s->bonded=true;}
tinyrt_status_t tinyrt_manager_query(tinyrt_manager_t *m,const tinyrt_package_id_t *id,tinyrt_app_info_t *out){(void)m;(void)id;*out=fixture.app;return query_status;}
tinyrt_status_t tinyrt_manager_list(tinyrt_manager_t *m,tinyrt_package_metadata_t *out,uint32_t *count){(void)m;list_calls++;*out=fixture;*count=1;return list_status;}
static tinyrt_status_t list_owner(request_t*r,bool a,bool b){(void)r;(void)a;(void)b;return TINYRT_OK;}
static tinyrt_status_t storage_owner(request_t*r){(void)r;return TINYRT_OK;}
static void svc_apps_receive_queried(const tinyrt_package_id_t*i){(void)i;}
static tinyrt_status_t uninstall_owner(const tinyrt_package_id_t*i){(void)i;return TINYRT_OK;}
static tinyrt_status_t launch_current(const tinyrt_package_id_t*i,uint32_t s){(void)i;(void)s;return TINYRT_OK;}
static uint32_t next_session(void){return 1;}
static void invalidate_session(void){}
static tinyrt_status_t stop_owner(void){return TINYRT_OK;}
static void state(unsigned s,tinyrt_status_t e){(void)s;(void)e;}
#include "wire_under_test.h"
static request_t request(uint8_t opcode,bool with_schema){
 request_t r={0};r.opcode=opcode;
 if(opcode==0x1a){r.length=with_schema?70:68;uint8_t*p=r.data+(with_schema?2:0);if(with_schema)r.data[0]=1;
 memcpy(p,fixture.app.id.app_id,32);put32(p+32,fixture.app.id.version);memcpy(p+36,fixture.app.id.sha256,32);}
 return r;
}
#ifdef HAVE_WIRE_HELPERS
static void profile_tests(void){
 svc_apps_runtime_profile_t p={0};p.package.enabled=true;p.package.format_version=5;p.runtime_abi_revision=1;
 memcpy(p.package.target_arch,"xtensa",7);memcpy(p.package.target_cpu,"esp32s3",8);
 memset(p.package.compat_id,1,32);memset(p.options_sha256,2,32);memset(p.wamr_commit,3,20);
 CHECK(svc_apps_runtime_profile_configure(&p,false,true)==TINYRT_INVALID_ARGUMENT);
 CHECK(!svc_apps_runtime_profile_get()->package.enabled);
 CHECK(svc_apps_runtime_profile_configure(&p,true,false)==TINYRT_INVALID_ARGUMENT);
 CHECK(svc_apps_runtime_profile_configure(&p,true,true)==TINYRT_OK);
 request_t r=request(0x1b,false);CHECK(management_owner(&r)==TINYRT_OK);
 CHECK(get32(r.reply+4)==3&&get32(r.reply+8)==5&&get32(r.reply+12)==1&&get32(r.reply+132)==7);
 CHECK(!memcmp(r.reply+16,"xtensa",7)&&!memcmp(r.reply+32,"esp32s3",8));
 CHECK(r.reply[48]==1&&r.reply[80]==2&&r.reply[112]==3);
 p.options_sha256[0]=9;CHECK(svc_apps_runtime_profile_get()->options_sha256[0]==2);
 p.package.allow_development=true;CHECK(svc_apps_runtime_profile_configure(&p,true,true)==TINYRT_OK);
 r=request(0x1b,false);CHECK(management_owner(&r)==TINYRT_OK&&get32(r.reply+4)==7);
 for(unsigned n=0;n<7;n++){
  svc_apps_runtime_profile_t bad=p;
  switch(n){case 0:bad.package.format_version=0;break;case 1:bad.runtime_abi_revision=0;break;
   case 2:bad.package.target_arch[8]='x';break;case 3:memset(bad.package.target_cpu,'x',16);break;
   case 4:memset(bad.package.compat_id,0,32);break;case 5:memset(bad.options_sha256,0,32);break;
   default:memset(bad.wamr_commit,0,20);break;}
  CHECK(svc_apps_runtime_profile_configure(&bad,true,true)==TINYRT_INVALID_ARGUMENT);
  CHECK(!svc_apps_runtime_profile_get()->package.enabled);
 }
 p.package.enabled=false;CHECK(svc_apps_runtime_profile_configure(&p,true,true)==TINYRT_OK);
 svc_apps_runtime_profile_t zero={0};CHECK(!memcmp(svc_apps_runtime_profile_get(),&zero,sizeof(zero)));
 CHECK(svc_apps_runtime_profile_configure(NULL,false,false)==TINYRT_OK);
 uint8_t small[135];uint16_t length=99;memset(small,0xa5,sizeof(small));
 CHECK(svc_apps_wire_runtime_info(small,sizeof(small),&length)==TINYRT_INVALID_ARGUMENT&&length==0);
 for(unsigned n=0;n<sizeof(small);n++)CHECK(small[n]==0);
 CHECK(svc_apps_wire_app_info(&fixture,small,sizeof(small),&length)==TINYRT_INVALID_ARGUMENT&&length==0);
 uint8_t bounded[250];memset(bounded,0xa5,sizeof(bounded));length=99;
 CHECK(svc_apps_wire_app_info(&fixture,bounded+1,247,&length)==TINYRT_INVALID_ARGUMENT&&length==0);
 CHECK(bounded[0]==0xa5&&bounded[248]==0xa5&&bounded[249]==0xa5);
 for(unsigned n=1;n<248;n++)CHECK(bounded[n]==0);
 tinyrt_package_metadata_t invalid=fixture;invalid.format_version=2;length=99;
 CHECK(svc_apps_wire_app_info(&invalid,bounded+1,248,&length)==TINYRT_INVALID_ARGUMENT&&length==0);
 CHECK(bounded[0]==0xa5&&bounded[249]==0xa5);
 for(unsigned n=1;n<249;n++)CHECK(bounded[n]==0);
}
#endif
int main(void){
 memcpy(fixture.app.id.app_id,"demo.wire",10);fixture.app.id.version=3;memset(fixture.app.id.sha256,3,32);
 fixture.app.package_size=287;fixture.format_version=1;fixture.execution_kind=TINYRT_PACKAGE_EXEC_WASM;
 fixture.wasm_size=15;fixture.signing_key_id=42;memcpy(fixture.title,"Wire",5);
 fixture.policy=(tinyrt_package_policy_t){1,15,2,12345};
 request_t r=request(0x10,false);CHECK(management_owner(&r)==TINYRT_OK);CHECK(r.reply_length==8&&(r.reply[7]&64));
 r=request(0x1a,false);CHECK(management_owner(&r)==TINYRT_INVALID_ARGUMENT);CHECK(r.reply_length==0);
 r=request(0x1a,true);CHECK(management_owner(&r)==TINYRT_OK);CHECK(r.reply_length==248);
 CHECK(r.reply[0]==1&&r.reply[2]==1&&r.reply[4]==1&&r.reply[6]==1);CHECK(get32(r.reply+144)==42&&get32(r.reply+164)==15);
 CHECK(get32(r.reply+76)==287);CHECK(!memcmp(r.reply+8,fixture.app.id.app_id,32));
 for(unsigned i=172;i<248;i++)CHECK(r.reply[i]==0);
 fixture.format_version=1;fixture.execution_kind=TINYRT_PACKAGE_EXEC_AOT;fixture.aot_size=29;fixture.assets_size=3;
 fixture.app.package_size=611;fixture.aot.format_version=5;fixture.aot.safety_flags=7;
 memcpy(fixture.aot.target_arch,"xtensa",7);memcpy(fixture.aot.target_cpu,"esp32s3",8);memset(fixture.aot.compat_id,9,32);
 r=request(0x1a,false);CHECK(management_owner(&r)==TINYRT_INVALID_ARGUMENT);CHECK(r.reply_length==0);
 r=request(0x1a,true);CHECK(management_owner(&r)==TINYRT_OK);CHECK(r.reply_length==248&&r.reply[4]==2&&r.reply[6]==7);
 CHECK(get32(r.reply+172)==29&&get32(r.reply+176)==5&&get32(r.reply+180)==7);
 CHECK(!memcmp(r.reply+184,"xtensa",7)&&!memcmp(r.reply+200,"esp32s3",8)&&r.reply[216]==9);
 CHECK(get32(r.reply+76)==611);
 fixture.execution_kind=TINYRT_PACKAGE_EXEC_WASM;fixture.fallback_reason=TINYRT_PACKAGE_FALLBACK_DISABLED;
 r=request(0x1a,true);CHECK(management_owner(&r)==TINYRT_OK);CHECK(r.reply[4]==1&&r.reply[5]==1);
 r=request(0x1a,true);r.data[0]=3;CHECK(management_owner(&r)==TINYRT_INVALID_ARGUMENT);
 r=request(0x1a,true);r.data[0]=2;CHECK(management_owner(&r)==TINYRT_INVALID_ARGUMENT);
 r=request(0x1a,true);r.data[1]=1;CHECK(management_owner(&r)==TINYRT_INVALID_ARGUMENT);
 r=request(0x1a,true);r.length=69;CHECK(management_owner(&r)==TINYRT_INVALID_ARGUMENT);
 r=request(0x1a,true);r.data[38]^=1;CHECK(management_owner(&r)==TINYRT_NOT_FOUND&&r.reply_length==0);
 installing=true;unsigned before=list_calls;r=request(0x1a,true);CHECK(management_owner(&r)==TINYRT_BUSY);CHECK(list_calls==before);installing=false;
 query_status=TINYRT_VERIFY_FAILED;r=request(0x1a,true);CHECK(management_owner(&r)==query_status);CHECK(list_calls==before);query_status=TINYRT_OK;
 list_status=TINYRT_IO_ERROR;r=request(0x1a,true);CHECK(management_owner(&r)==list_status);list_status=TINYRT_OK;
 r=request(0x1b,false);CHECK(management_owner(&r)==TINYRT_OK);CHECK(r.reply_length==136&&r.reply[0]==1&&r.reply[2]==1&&get32(r.reply+4)==1);
 for(unsigned i=8;i<136;i++)CHECK(r.reply[i]==0);
 r=request(0x1b,false);r.length=1;CHECK(management_owner(&r)==TINYRT_INVALID_ARGUMENT);
#ifdef HAVE_WIRE_HELPERS
 profile_tests();
#endif
 printf("SERVICE_WIRE checks=%u failures=%u\n",checks,failures);return failures?1:0;
}
