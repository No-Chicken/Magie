/* 最小运行时实验：同一份测试在 PC 和设备运行，不提供产品 ABI。 */
#include <inttypes.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wasm_export.h"
#include "probe_wasm.h"

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_pthread.h"
#include <pthread.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#else
#include <windows.h>
#endif

#define INSTRUCTION_BUDGET 100000
#define CYCLE_COUNT 50

/* 单线程记录 allocator 回调及模块副本；不含系统线程和分配器头部开销。 */
typedef union {
#ifdef _MSC_VER
    /* UCRT 的 C 头文件没有 max_align_t，保持 x64 malloc 的 16 字节对齐。 */
    __declspec(align(16)) unsigned char align[16];
#else
    max_align_t align;
#endif
    struct { size_t size; } value;
} alloc_header_t;

static size_t s_alloc_bytes, s_alloc_count, s_peak_bytes;
static size_t s_linear_bytes;
static uint32_t s_host_calls;
static int s_failures;

static void *probe_malloc(unsigned int size)
{
    if ((size_t)size > SIZE_MAX - sizeof(alloc_header_t)) {
        return NULL;
    }
    /* WAMR 的 usage allocator 必须自行保证线性内存及扩容新增区为零。 */
    alloc_header_t *h = calloc(1, sizeof(*h) + size);
    if (!h) {
        return NULL;
    }
    h->value.size = size;
    s_alloc_bytes += size;
    s_alloc_count++;
    if (s_alloc_bytes > s_peak_bytes) {
        s_peak_bytes = s_alloc_bytes;
    }
    return h + 1;
}

static void probe_free(void *p)
{
    if (p) {
        alloc_header_t *h = (alloc_header_t *)p - 1;
        s_alloc_bytes -= h->value.size;
        s_alloc_count--;
        free(h);
    }
}

static void *probe_realloc(void *p, unsigned int size)
{
    if (!p) {
        return probe_malloc(size);
    }
    if (!size) {
        probe_free(p);
        return NULL;
    }
    alloc_header_t *old = (alloc_header_t *)p - 1;
    void *next = probe_malloc(size);
    if (next) {
        memcpy(next, p, old->value.size < size ? old->value.size : size);
        probe_free(p);
    }
    return next;
}

static void *wamr_malloc(mem_alloc_usage_t usage, unsigned int size)
{
    void *p = probe_malloc(size);
    if (p && usage == Alloc_For_LinearMemory) s_linear_bytes += size;
    return p;
}

static void *wamr_realloc(mem_alloc_usage_t usage, bool full_size_mmaped,
                          void *p, unsigned int size)
{
    /* 本实验关闭硬件边界检查，不接受预映射整块地址空间的契约。 */
    if (full_size_mmaped) return NULL;
    const size_t old_size = p ? ((alloc_header_t *)p - 1)->value.size : 0;
    void *next = probe_realloc(p, size);
    if (usage == Alloc_For_LinearMemory && (next || !size)) {
        s_linear_bytes = s_linear_bytes - old_size + size;
    }
    return next;
}

static void wamr_free(mem_alloc_usage_t usage, void *p)
{
    if (p && usage == Alloc_For_LinearMemory) {
        s_linear_bytes -= ((alloc_header_t *)p - 1)->value.size;
    }
    probe_free(p);
}

static uint32_t host_add(wasm_exec_env_t env, uint32_t a, uint32_t b)
{
    (void)env;
    s_host_calls++;
    return a + b;
}

static NativeSymbol s_natives[] = {
    { "host_add", (void *)host_add, "(ii)i", NULL },
};

typedef struct {
    uint8_t *bytes;
    wasm_module_t module;
    wasm_module_inst_t instance;
    wasm_exec_env_t env;
} guest_t;

static void guest_close(guest_t *g)
{
    if (g->env) wasm_runtime_destroy_exec_env(g->env);
    if (g->instance) wasm_runtime_deinstantiate(g->instance);
    if (g->module) wasm_runtime_unload(g->module);
    probe_free(g->bytes);
    memset(g, 0, sizeof(*g));
}

static bool guest_open(guest_t *g)
{
    char error[256] = { 0 };
    memset(g, 0, sizeof(*g));
    g->bytes = probe_malloc((unsigned int)probe_wasm_len);
    if (!g->bytes) goto failed;
    /* 加载器可能修改字节码，必须为每次加载提供独立可写副本。 */
    memcpy(g->bytes, probe_wasm, probe_wasm_len);
    g->module = wasm_runtime_load(g->bytes, (uint32_t)probe_wasm_len, error, sizeof(error));
    if (!g->module) goto failed;
    g->instance = wasm_runtime_instantiate(g->module, 8192, 0, error, sizeof(error));
    if (!g->instance) goto failed;
    g->env = wasm_runtime_create_exec_env(g->instance, 8192);
    if (!g->env) goto failed;
    return true;
failed:
    printf("PROBE,error,phase=open,detail=%s\n", error[0] ? error : "allocation failed");
    guest_close(g);
    return false;
}

static bool guest_call(guest_t *g, const char *name, uint32_t argc, uint32_t *argv)
{
    wasm_function_inst_t fn = wasm_runtime_lookup_function(g->instance, name);
    if (!fn) return false;
    wasm_runtime_set_instruction_count_limit(g->env, INSTRUCTION_BUDGET);
    return wasm_runtime_call_wasm(g->env, fn, argc, argv);
}

static int64_t now_us(void)
{
#ifdef ESP_PLATFORM
    return esp_timer_get_time();
#else
    LARGE_INTEGER ticks, frequency;
    QueryPerformanceCounter(&ticks);
    QueryPerformanceFrequency(&frequency);
    return (int64_t)(ticks.QuadPart / frequency.QuadPart) * 1000000
        + ticks.QuadPart % frequency.QuadPart * 1000000 / frequency.QuadPart;
#endif
}

static bool linear_memory_contract(guest_t *g)
{
    wasm_memory_inst_t mem = wasm_runtime_get_default_memory(g->instance);
    if (!mem || wasm_memory_get_cur_page_count(mem) != 1 || s_linear_bytes != 65536) {
        return false;
    }
    uint8_t *data = wasm_memory_get_base_address(mem);
    for (size_t i = 0; i < 65536; i++) if (data[i]) return false;
    data[0] = 0xa5;
    data[65535] = 0x5a;
    if (!wasm_runtime_enlarge_memory(g->instance, 1) || s_linear_bytes != 131072
        || wasm_memory_get_cur_page_count(mem) != 2) return false;
    data = wasm_memory_get_base_address(mem);
    if (data[0] != 0xa5 || data[65535] != 0x5a) return false;
    for (size_t i = 65536; i < 131072; i++) if (data[i]) return false;
    return true;
}

static void run_case(const char *name, const char *fn, uint32_t argc,
                     uint32_t input, int32_t expected, const char *trap)
{
    guest_t g;
    const uint32_t calls_before = s_host_calls;
    uint32_t argv[1] = { input };
    bool pass = false;
    const int64_t started = now_us();
    if (guest_open(&g)) {
        const bool ok = guest_call(&g, fn, argc, argv);
        const char *exception = wasm_runtime_get_exception(g.instance);
        pass = trap ? (!ok && exception && strstr(exception, trap))
                    : (ok && (int32_t)argv[0] == expected);
        if (!strcmp(name, "hello")) {
            pass = pass && s_host_calls - calls_before == 1 && linear_memory_contract(&g);
        }
        if (!strcmp(name, "spin_calls")) pass = pass && s_host_calls > calls_before;
        if (exception) printf("PROBE,trap,name=%s,detail=%s\n", name, exception);
        guest_close(&g);
    }
    printf("PROBE,case,name=%s,pass=%d,ret=%" PRId32 ",host_calls=%" PRIu32
           ",elapsed_us=%" PRId64 "\n", name, pass, (int32_t)argv[0],
           s_host_calls - calls_before, now_us() - started);
    if (!pass) s_failures++;
}

static void invalid_module_case(void)
{
    uint8_t invalid[] = { 0, 'b', 'a', 'd', 1, 0, 0, 0 };
    char error[256] = { 0 };
    wasm_module_t module = wasm_runtime_load(invalid, sizeof(invalid), error, sizeof(error));
    const bool pass = !module && error[0];
    if (module) wasm_runtime_unload(module);
    printf("PROBE,case,name=invalid_module,pass=%d\n", pass);
    if (!pass) s_failures++;
}

static void cycle_case(void)
{
    const size_t before = s_alloc_bytes, count_before = s_alloc_count;
    int completed = 0;
    for (int i = 0; i < CYCLE_COUNT; i++) {
        guest_t g;
        if (!guest_open(&g)) break;
        uint32_t argv[1] = { (uint32_t)i };
        const bool ok = guest_call(&g, "run", 1, argv);
        guest_close(&g);
        if (!ok || argv[0] != (uint32_t)i + 1) break;
        completed++;
#ifdef ESP_PLATFORM
        vTaskDelay(1);
#endif
    }
    const bool pass = completed == CYCLE_COUNT && s_alloc_bytes == before
        && s_alloc_count == count_before;
    printf("PROBE,cycles,count=%d,pass=%d,alloc_before=%zu,alloc_after=%zu,peak_bytes=%zu\n",
           completed, pass, before, s_alloc_bytes, s_peak_bytes);
    if (!pass) s_failures++;
}

#ifdef ESP_PLATFORM
static void heap_snapshot(const char *tag)
{
    printf("PROBE,heap,tag=%s,int_free=%zu,int_largest=%zu,psram_free=%zu,psram_largest=%zu,stack_min=%u\n",
        tag, heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
        heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
        heap_caps_get_free_size(MALLOC_CAP_SPIRAM), heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
        (unsigned)uxTaskGetStackHighWaterMark(NULL));
}
#endif

static int run_probe(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
#ifdef ESP_PLATFORM
    printf("PROBE,config,platform=esp32s3,mode=classic,wamr=2.4.5,metering=1,memprot=%d\n",
           CONFIG_ESP_SYSTEM_MEMPROT);
    heap_snapshot("before");
#else
    printf("PROBE,config,platform=host,mode=classic,wamr=2.4.5,metering=1,memprot=na\n");
#endif
    RuntimeInitArgs init = { 0 };
    init.mem_alloc_type = Alloc_With_Allocator;
    init.mem_alloc_option.allocator.malloc_func = (void *)wamr_malloc;
    init.mem_alloc_option.allocator.realloc_func = (void *)wamr_realloc;
    init.mem_alloc_option.allocator.free_func = (void *)wamr_free;
    init.native_module_name = "env";
    init.native_symbols = s_natives;
    init.n_native_symbols = sizeof(s_natives) / sizeof(s_natives[0]);
    if (!wasm_runtime_full_init(&init)) {
        printf("PROBE,error,phase=init\n");
        s_failures++;
    } else {
        run_case("hello", "run", 1, 42, 43, NULL);
        invalid_module_case();
        run_case("oob", "oob", 0, 0, 0, "out of bounds");
        run_case("grow_huge", "grow_huge", 0, 0, -1, NULL);
        run_case("spin_pure", "spin_pure", 0, 0, 0, "instruction limit exceeded");
        run_case("spin_calls", "spin_calls", 0, 0, 0, "instruction limit exceeded");
        cycle_case();
        wasm_runtime_destroy();
    }
    if (s_alloc_bytes || s_alloc_count || s_linear_bytes) s_failures++;
#ifdef ESP_PLATFORM
    if (!heap_caps_check_integrity_all(true)) s_failures++;
    heap_snapshot("after");
#endif
    printf("PROBE,summary,pass=%d,failures=%d,alloc_bytes=%zu,alloc_count=%zu\n",
           s_failures == 0, s_failures, s_alloc_bytes, s_alloc_count);
    return s_failures ? 1 : 0;
}

#ifdef ESP_PLATFORM
static void *probe_worker(void *arg)
{
    (void)arg;
    run_probe();
    return NULL;
}

void app_main(void)
{
    /* 给串口读取程序留出连接时间；结束后保留日志，不自动重启或更改 OTA 状态。 */
    vTaskDelay(pdMS_TO_TICKS(3000));
    /* 上游 ESP-IDF port 调用 pthread_self，普通 FreeRTOS 任务不满足这个契约。 */
    esp_pthread_cfg_t cfg = esp_pthread_get_default_config();
    cfg.stack_size = 16384;
    cfg.thread_name = "wasm_probe";
    if (esp_pthread_set_cfg(&cfg) != ESP_OK) {
        printf("PROBE,error,phase=pthread_config\n");
        return;
    }
    pthread_t worker;
    if (pthread_create(&worker, NULL, probe_worker, NULL) != 0) {
        printf("PROBE,error,phase=pthread_create\n");
        return;
    }
    pthread_join(worker, NULL);
}
#else
int main(void)
{
    return run_probe();
}
#endif
