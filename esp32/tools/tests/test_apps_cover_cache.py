"""Host regression of the production cover lifecycle, with platform/Flash shims.

Run with Python; set CC to a host C compiler (or ZIG to zig.exe).
"""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from contextlib import nullcontext

SOURCE = Path(__file__).resolve().parents[2] / "components/svc/svc_apps.c"

def function(source, signature):
    start = source.index(signature)
    body = source.index("{", start)
    depth = 1
    end = body + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]

class CoverCacheTests(unittest.TestCase):
    def test_production_cover_lifecycle(self):
        source = SOURCE.read_text(encoding="utf-8")
        cache = ""
        if "/* COVER_CACHE_BEGIN */" in source:
            cache = source.split("/* COVER_CACHE_BEGIN */")[1].split("/* COVER_CACHE_END */")[0]
        program = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
typedef struct {char app_id[32];uint32_t version;uint8_t sha256[32];} tinyrt_package_id_t;
typedef int tinyrt_status_t;
typedef struct svc_apps_cover svc_apps_cover_t;
enum {TINYRT_OK=0,TINYRT_CORRUPT=1,TINYRT_NO_MEMORY=2,TINYRT_COVER_CODEC_RGB565LE_TWO_SIZES=1};
enum {MALLOC_CAP_SPIRAM=1,MALLOC_CAP_8BIT=2,portMAX_DELAY=1,pdTRUE=1,CMD_COVER_LOAD=1};
static int lock=1,queue=1,manager,reads,loads,fail_read,live,held;
static void xSemaphoreTake(int l,int t){(void)l;(void)t;assert(!held);held=1;}
static void xSemaphoreGive(int l){(void)l;assert(held);held=0;}
static void *heap_caps_malloc(size_t n,int caps){(void)caps;assert(!held);live++;return malloc(n);}
static void heap_caps_free(void *p){assert(!held);live--;free(p);}
typedef struct {int codec;} tinyrt_package_cover_t;
static int tinyrt_manager_cover_query(int m,const tinyrt_package_id_t *id,tinyrt_package_cover_t *meta){(void)m;(void)id;assert(!held);loads++;meta->codec=1;return 0;}
static int tinyrt_manager_cover_read(int m,const tinyrt_package_id_t *id,uint32_t o,void *p,uint32_t n){(void)m;(void)id;(void)o;assert(!held);reads++;memset(p,0x5a,n);return fail_read;}
void svc_apps_cover_release(svc_apps_cover_t *);
'''
        program += function(source, "struct svc_apps_cover {") + ";\n"
        program += cache
        program += function(source, "static void cover_load_owner(")
        program += r'''
typedef struct {svc_apps_cover_t *cover;} request_t;
static request_t *pending;
static bool defer_load;
static request_t *request_new(int k,void *d,int n,bool wait){(void)k;(void)d;(void)n;(void)wait;return calloc(1,sizeof(request_t));}
static void release(request_t *r){free(r);}
static void drain(void){cover_load_owner(pending->cover);svc_apps_cover_release(pending->cover);release(pending);pending=NULL;}
static int xQueueSend(int q,request_t **r,int wait){(void)q;(void)wait;assert(!pending);pending=*r;if(!defer_load)drain();return pdTRUE;}
'''
        program += function(source, "svc_apps_cover_t *svc_apps_cover_request(")
        program += function(source, "void svc_apps_cover_release(svc_apps_cover_t *c)")
        program += r'''
int main(void){
 tinyrt_package_id_t id={.app_id="a",.version=1};
 svc_apps_cover_t *a=svc_apps_cover_request(&id,210);assert(a&&a->result==0);svc_apps_cover_release(a);
 int before=loads;
 a=svc_apps_cover_request(&id,210);assert(a&&loads==before); /* reentry must avoid Flash */
 svc_apps_cover_t *b=svc_apps_cover_request(&id,150);assert(b&&b!=a&&loads==before+1);svc_apps_cover_release(b);
 id.version++;b=svc_apps_cover_request(&id,210);assert(b&&b!=a);svc_apps_cover_release(b);
 id.sha256[0]=1;b=svc_apps_cover_request(&id,210);assert(b&&b!=a);svc_apps_cover_release(b);
 for(int i=0;i<12;i++){id.version++;b=svc_apps_cover_request(&id,210);assert(b);svc_apps_cover_release(b);}
 assert(a->pixels[0]==0x5a); /* eviction must preserve live UI handles */
 assert(live<=5); /* at most four 210px cache entries plus pinned a */
 svc_apps_cover_release(a);
 fail_read=1;id.version++;b=svc_apps_cover_request(&id,150);assert(b&&b->result!=0);svc_apps_cover_release(b);
 fail_read=0;before=loads;b=svc_apps_cover_request(&id,150);assert(b&&b->result==0&&loads==before+1);svc_apps_cover_release(b);
'''
        if cache:
            program += r'''
 cover_cache_invalidate(&id);before=loads;
 b=svc_apps_cover_request(&id,150);assert(b&&loads==before+1);svc_apps_cover_release(b);
 assert(cover_cache_bytes<=400u*1024u&&cover_cache_count<=6);
 /* A duplicate successful load must not consume another cache slot. */
 unsigned count=cover_cache_count;
 b=calloc(1,sizeof(*b));atomic_init(&b->refs,1);atomic_init(&b->ready,false);b->app=id;b->edge=150;
 cover_load_owner(b);assert(cover_cache_count==count);svc_apps_cover_release(b);
 while(cover_cache_count){tinyrt_package_id_t old=cover_cache[0]->app;cover_cache_invalidate(&old);}
 assert(live==0);
 /* Six small entries exercise the count limit independently of byte limit. */
 for(int i=1;i<=6;i++){id.version=i;b=svc_apps_cover_request(&id,150);svc_apps_cover_release(b);}
 assert(cover_cache_count==6);
 id.version=1;before=loads;b=svc_apps_cover_request(&id,150);svc_apps_cover_release(b);assert(loads==before);
 id.version=7;b=svc_apps_cover_request(&id,150);svc_apps_cover_release(b);
 id.version=1;before=loads;b=svc_apps_cover_request(&id,150);svc_apps_cover_release(b);assert(loads==before);
 id.version=2;b=svc_apps_cover_request(&id,150);svc_apps_cover_release(b);assert(loads==before+1);
 /* A page can close before Flash work finishes; worker ownership survives. */
 defer_load=true;id.version=100;b=svc_apps_cover_request(&id,210);
 assert(b&&!atomic_load(&b->ready));svc_apps_cover_release(b);drain();defer_load=false;
 before=loads;b=svc_apps_cover_request(&id,210);assert(b&&loads==before);svc_apps_cover_release(b);
 while(cover_cache_count){tinyrt_package_id_t old=cover_cache[0]->app;cover_cache_invalidate(&old);}
 assert(live==0);
'''
        program += "return 0;}\n"
        with (nullcontext(os.environ["COVER_TEST_DIR"]) if "COVER_TEST_DIR" in os.environ else tempfile.TemporaryDirectory()) as tmp:
            path = Path(tmp)
            (path / "test.c").write_text(program, encoding="utf-8")
            compiler = [os.environ["ZIG"], "cc"] if "ZIG" in os.environ else [os.environ.get("CC", "cc")]
            subprocess.run(compiler + ["-std=c11", "-Wall", "-Wextra", str(path / "test.c"), "-o", str(path / "test.exe")], check=True)
            result = subprocess.run([str(path / "test.exe")], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)

if __name__ == "__main__":
    unittest.main()
