/* Host-only review reproducer: signed package -> real validator -> real WAMR. */
#include "tinyrt_runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
static unsigned char *input;static uint32_t input_size,completed_fills;
static tinyrt_status_t read_input(void *c,uint32_t o,void *p,uint32_t n){(void)c;if(o>input_size||n>input_size-o)return TINYRT_IO_ERROR;memcpy(p,input+o,n);return TINYRT_OK;}
static int32_t get(void*c,uint32_t k,int32_t f){(void)c;(void)k;return f;}
static tinyrt_status_t set(void*c,uint32_t k,int32_t v){(void)c;(void)k;(void)v;completed_fills++;return TINYRT_OK;}
static uint32_t now(void*c){(void)c;return 0;}
static int load(const char *path){FILE*f=fopen(path,"rb");if(!f)return 0;fseek(f,0,SEEK_END);input_size=(uint32_t)ftell(f);rewind(f);input=malloc(input_size);int ok=input&&fread(input,1,input_size,f)==input_size;fclose(f);return ok;}
int main(int argc,char**argv){
 if((argc!=3&&argc!=4)||!load(argv[1]))return 2;
 tinyrt_package_trusted_key_t key={0};key.key_id=1;FILE*f=fopen(argv[2],"rb");if(!f)return 2;
 if(fread(key.public_key,1,65,f)!=65)return 2;fclose(f);
 tinyrt_status_t s=tinyrt_runtime_system_init();if(s!=TINYRT_OK)return 3;
 tinyrt_store_io_t io={0};io.read=read_input;
 tinyrt_package_verifier_t v={&key,1,tinyrt_runtime_validate_wasm,NULL};
 tinyrt_package_metadata_t m; s=tinyrt_package_inspect(&v,&io,0,input_size,&m);
 printf("inspect=%d package_bytes=%lu budget=%lu pages=%lu\n",s,(unsigned long)input_size,(unsigned long)m.policy.instruction_budget,(unsigned long)m.policy.max_memory_pages);
 if(argc==4){tinyrt_runtime_system_shutdown();free(input);return s==TINYRT_VERIFY_FAILED?0:8;}
 if(s!=TINYRT_OK)return 4;
 if(m.policy.instruction_budget>100)return 9; /* Keep historical timing probes small. */
 tinyrt_runtime_host_t host={NULL,get,set,now};tinyrt_runtime_t*rt=NULL;
 s=tinyrt_runtime_create(input+m.wasm_offset,m.wasm_size,&m.policy,&host,&rt);if(s!=TINYRT_OK)return 5;
 if(tinyrt_runtime_init(rt,466,466)!=TINYRT_OK)return 6;
 LARGE_INTEGER start,finish,frequency;QueryPerformanceFrequency(&frequency);QueryPerformanceCounter(&start);
 s=tinyrt_runtime_event(rt,1,1,1,0);QueryPerformanceCounter(&finish);
 printf("event=%d completed_fills=%lu elapsed_ms=%.3f error=%s\n",s,(unsigned long)completed_fills,(double)(finish.QuadPart-start.QuadPart)*1000.0/(double)frequency.QuadPart,tinyrt_runtime_last_error(rt));
 tinyrt_runtime_destroy(rt);tinyrt_runtime_system_shutdown();free(input);
 printf("remaining_allocator_bytes=%llu\n",(unsigned long long)tinyrt_runtime_memory_used());
 return s==TINYRT_VERIFY_FAILED?0:7;
}
