# TinyRT（应用运行时子系统）可行性验证（Spike）实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

> **命名：** 中间层正式命名为 **TinyRT**（接口前缀 `tinyrt_`，见 `docs/design/2026-09-30-app-platform-architecture.md` 5.3）。本计划是一次性验证代码，沿用文中的临时前缀（`eeb_`、`wh_`、`fg_`、`bench_` 等），不要改名，也不要引入其他名称。

**Goal:** 在真实 EEBadge 硬件上用数据回答三个问题——(A) 466×466 圆屏在"游戏模式"（绕过 LVGL 直接推屏）下能跑多少帧；(B) WAMR AOT 能否在本工程配置下安全运行（性能、内存、看门狗、越界）；(C) 一个最小 ABI（guest 调宿主画图/输入）端到端能否跑到 30 fps。结论写成报告，作为后续正式 SDK/ABI 设计的输入。调研结论见文末「附录 A：调研总结」。

**Architecture:** Part A 在生产固件里加一个默认关闭的基准组件（Kconfig 门控），经新增的 BSP"独占显示"接口（基于 esp_lvgl_adapter 的 dummy draw）推条带；渲染内核是纯 C、可主机测试、可编进 WASM 的 `fastgfx`。Part B/C 是独立 spike 工程 `tests/spikes/wasm_host/`，复用生产组件与 sdkconfig，引入上游官方 WAMR（Bytecode Alliance 正式版本），并用本仓库自己编写的平台适配文件让 AOT 代码在 ESP32-S3 的 PSRAM 中执行；guest 用 WASI SDK + 自行从同一版本 WAMR 构建的 Xtensa wamrc 编译。

**Tech Stack:** ESP-IDF 6.1.0、ESP32-S3R8、LVGL 9.5、espressif/esp_lvgl_adapter 0.6.x、WAMR（上游正式版 2.x，AOT）、WASI SDK 33、C11、PowerShell、WSL2（Ubuntu，用于 guest 工具链）、Python 3（仅标准库）、CMake + MinGW（主机测试）。

---

## 背景（执行者必读）

**为什么做：** 产品（电子吧唧，466×466 圆形 AMOLED + 触摸 + 喇叭/麦克风 + 按键）要开放 SDK，让用户开发并安装独立应用（小应用如番茄钟；稍重的游戏如横版过关类、吹气竞速类——后者用麦克风检测吹气）。架构方向已定：固件里新增一层 app runtime，访问 svc/app_bridge/BSP 资源，对外提供稳定 ABI；应用编译为 WASM（WAMR AOT）。本计划**只做可行性验证**，不做正式 ABI/安装包/商店。

**已确认的事实（调研结论，勿重复调研）：**
1. 内部 SRAM 很紧：最大连续空闲块实测约 68–82 KB（README「多板/多芯片移植」）。刷屏走 PARTIAL 模式：两块 466×32 的内部 SRAM 条带（共 59,648 B），PSRAM 直接 DMA 会欠载错行。这是 S3 驱动 QSPI 屏的普遍约束，游戏渲染必须围绕"内部 SRAM 条带"设计。
2. 固件开了 `CONFIG_SPIRAM_XIP_FROM_PSRAM`：取指与 PSRAM 数据共用八线总线。
3. `esp_lvgl_adapter`（`managed_components/espressif__esp_lvgl_adapter`）已提供：
   - `esp_lv_adapter_set_dummy_draw(disp, true/false)`：LVGL 不再向面板输出（`lvgl_bridge_v9.c:1014` flush 直接返回），关闭时自动全屏重绘。**注意：LVGL 仍会渲染被标脏的区域，只是丢弃结果**；本工程的 SRAM 条带不是 panel framebuffer，dummy 模式不会释放它们（`display_manager_redirect_dummy_draw_buffer` 直接返回）。
   - `esp_lv_adapter_dummy_draw_blit(disp, x0, y0, x1, y1, buf, wait)`：直接调 `esp_lcd_panel_draw_bitmap`，**不经过 rounder、不做字节交换**。
   - `esp_lv_adapter_pause()/resume()`：停/启 LVGL 工作线程（含 tick、输入设备读取）。
4. **并发陷阱：** `dummy_draw_blit(wait=true)` 只等一个"传输完成"事件位（`lvgl_bridge_v9.c:1207-1253`）。若同时有两次传输在途，前一条的完成中断会提前唤醒后一条的等待者 → 缓冲在 DMA 仍读取时被重写。因此本计划用"专用推屏任务、任何时刻最多一次在途传输"的流水线（Task 3），渲染与传输并行靠两个任务，而不是多次在途传输。
5. CO5300 刷新区域必须 2 像素对齐（`bsp_display.c` 的 `rounder_event_cb`）；面板字节序是大端 RGB565（LVGL 设为 `LV_COLOR_FORMAT_RGB565_SWAPPED`）。
6. WAMR：使用上游官方仓库 `https://github.com/bytecodealliance/wasm-micro-runtime` 的正式版本（`WAMR-2.*` tag，Task 9 选定并记录）。**上游的 ESP-IDF 平台层在 S3 + IDF 6.x 上不能把 AOT 代码放 PSRAM**（`core/shared/platform/esp-idf/espidf_memmap.c` 与 `shared_platform.cmake`，已核对上游 main）：
   - 启用条件是 `CONFIG_ESP32S3_SPIRAM_SUPPORT`，这是 IDF 4.x 的旧 Kconfig 名，IDF 6.x 中不存在，因此 PSRAM 路径永不启用，可执行内存退回 `MALLOC_CAP_EXEC`（IRAM，容量很小）；
   - 数据总线→指令总线偏移写成 `SOC_IROM_LOW - SOC_IROM_HIGH`（即 IROM 区长度的负值），不是两条总线的地址差；
   - 可执行内存清零时经指令总线地址写入，而指令总线不可写数据。
   因此 Task 9 用本仓库**自己编写**的 `wamr_esp32s3_memmap.c` 替换该文件（不修改第三方源码）。依据是 ESP-IDF 的 S3 地址映射：外部存储同一物理页经同一 MMU 表映射到 DBUS（`SOC_DROM_LOW = 0x3C000000`）与 IBUS（`SOC_IROM_LOW = 0x42000000`），二者相差固定偏移 `0x06000000`；代码经 DBUS 写入、经 IBUS 执行，写完用 `esp_cache_msync()` 写回 D-cache 并失效 I-cache。wamrc 必须由**同一 WAMR 版本**构建，`wamrc --version` 不能证明兼容；Xtensa 版 wamrc 需要带 Xtensa 后端的 LLVM（WAMR 自带 `build-scripts/build_llvm.py --platform xtensa`）。
7. WAMR 与 IDF 6.1 可能有少量头文件/声明兼容问题（例如某些标准库函数的隐式声明）。遇到时按编译器报错在 spike 工程侧注入对应的标准头或声明，不修改 submodule。
8. 生产 sdkconfig 里 `CONFIG_ESP_SYSTEM_MEMPROT=y`。S3 的内存保护（PMS）会阻止执行从数据总线分配的内存，AOT 放 PSRAM 需要关闭它。**这是安全取舍，需要产品决策**（Task 11 做实验取证）。
9. WAMR 的 `wasm_runtime_terminate()` 能否打断**纯计算**死循环，取决于 AOT 代码里是否插入了挂起检查（与线程管理器、wamrc 的 `--enable-multi-thread` 有关）；只调用宿主函数的循环在宿主调用返回处可以被终止。Task 11 实测两种情况。
10. 原创性：本项目参考过若干现有开源方案（结论见附录 A），但**不复制其代码、文档、命名或独有设计标识**，仓库内也不出现这些项目的名称。只依赖官方上游组件（ESP-IDF、LVGL、esp_lvgl_adapter、WAMR、WASI SDK），并遵守其许可证。

**验收门槛（Gates）——报告必须逐条给出"通过/不通过/有条件通过"：**

| Gate | 判据 |
|---|---|
| G1a 游戏帧率 | `tiles_int` 或 `tiles_psram`，`sched=pipe region=full`：fps ≥ 30 通过；20–30 有条件通过；< 20 不通过 |
| G1b 独占模式可用 | KEEP 与 PAUSE 两种模式 `session` 均成功；记录 KEEP 是否 `ESP_ERR_NO_MEM` |
| G1c 往返无副作用 | 20 次进出后 UI 每次都恢复（人工），`roundtrip_after` 相对 `roundtrip_before`：int_free 差 ≤ 1024 B、psram_free 差 ≤ 4096 B |
| G1d 独占期间触摸 | 两种模式下精灵都跟手（人工），日志坐标随手指变化 |
| G1e 画面正确 | 全程无花屏/错行/panic（人工） |
| G2a WAMR 基本可用 | `hello ok=1 ret=43`；50 次加载循环后内存差 ≤ 2048 B |
| G2b AOT 性能 | 三个核 native 与 `aot_bc` 的 `sum` 完全一致；`aot_bc / native_psram` 的 `us_per_iter` 比值 ≤ 2.0（tiles、sprites） |
| G2c 故障隔离 | `oob_write` 返回失败且日志含 `out of bounds`；`grow_huge` 返回 `ret=-1`；`spin_with_calls` 在 3.0–3.5 s 内返回失败 |
| G2d 纯计算死循环 | `spin_pure` 能被打断 → 通过；出现 `stuck=1` → 不通过（记录，需后备方案） |
| G2e MEMPROT | 记录 `CONFIG_ESP_SYSTEM_MEMPROT=y` 时 AOT 的实际现象 |
| G3a ABI 端到端 | `scroller`（模型 B：宿主瓦片引擎）fps ≥ 30；`bounce`（模型 A：guest 帧缓冲）fps ≥ 20 |
| G3b 交互 | 触摸移动精灵、按 KEY 退出 demo（人工） |
| G3c 无泄漏 | demo 前后内存差 ≤ 2048 B |

## Global Constraints

- 路径均相对 git 根 `D:/projects/GitProjects/EEBadge`；命令除非注明，均在 `esp32/` 目录、已激活 ESP-IDF 6.1 的 PowerShell 中执行（`. $env:IDF_PATH\export.ps1`，或用户平时 `build_utf8.bat` 使用的同一环境）。
- ESP-IDF 固定 6.1.0（见 `esp32/dependencies.lock`），target `esp32s3`，LVGL `9.5.*`，esp_lvgl_adapter `~0.6`。
- **生产行为不变：** `CONFIG_EEBADGE_BENCH_DISPLAY=n`（默认）时固件行为必须与改动前一致；新增 BSP 接口不被调用时无任何副作用。
- 不修改 `esp32/partitions/*.csv`、`esp32/sdkconfig.defaults*` 中的签名/OTA/分区配置。
- **绝不生成或提交签名私钥** `secure_boot_signing_key.pem`。生产构建缺它会失败——向用户索取，不要自己 `espsecure.py generate_signing_key`（新钥匙会让已烧公钥的设备拒绝 OTA）。
- 遵守 `esp32/README.md` R1–R4：新增的独占显示接口只允许 app runtime 及其基准测试调用；`ui` 层仍只能用 `bsp_display_lock/unlock`；任何层不得绕过 BSP 碰 I2C/GPIO/I2S。
- 源码注释用中文，风格与现有代码一致：写契约、约束、原因，不写改动史/调试叙述。
- WAMR 使用上游 `bytecodealliance/wasm-micro-runtime` 的同一个正式 tag（Task 8 构建 wamrc、Task 9 固定 submodule，二者必须一致）；wamrc 参数固定：`--target=xtensa --cpu=esp32s3 --opt-level=3 --size-level=0 --disable-simd --disable-ref-types` 加 `--bounds-checks=1`（`_nobc` 变体用 `=0`）。`--size-level=0` 的原因：Xtensa 的 `l32r` 只能寻址前方 256 KiB 内的字面量池，大模块需要 LLVM 生成字面量岛。
- **原创性约束：** 代码、注释、文档、提交信息中不得出现参考过的第三方项目名称；不复制第三方项目的代码或文字；ABI 与文件命名用本项目自己的一套。官方上游依赖（ESP-IDF、LVGL、esp_lvgl_adapter、WAMR、WASI SDK）按其许可证正常使用与署名。
- guest 工具链（WASI SDK、wamrc）运行在 WSL2 Ubuntu 中；构建脚本 `guest/build.sh` 在 PowerShell 里通过 `wsl bash guest/build.sh ...` 调用，产物直接写回 Windows 目录。
- 所有测量输出行以 `BENCH,` 开头，其后为 `name` 与 `key=value` 字段（`mem` 行第三字段为位置 tag），供 `tools/bench_parse.py` 汇总。
- 串口号由用户提供，下文记为 `<PORT>`（例如 `COM11`）。标注 **【需人工】** 的步骤需要人在设备旁观察或操作。
- 在分支 `spike/app-runtime` 上工作：`git -C D:/projects/GitProjects/EEBadge checkout -b spike/app-runtime`。

---

## 文件结构

| 路径 | 职责 | 所属 |
|---|---|---|
| `esp32/components/fastgfx/` | 纯 C 条带渲染内核：4bpp 瓦片 + 精灵 → 2x 放大条带；逻辑帧 2x 放大并转面板字节序；圆屏条带横向裁剪。固件、主机测试、WASM guest 共用 | Task 1 |
| `esp32/tests/integration/fastgfx/`、`fastgfx.test.ps1` | fastgfx + kernels 主机测试（CMake + MinGW，照 eegf 测试的模式） | Task 1、4 |
| `esp32/components/bsp_eebadge/include/bsp_display.h`、`bsp_display.c` | 新增独占显示接口 `bsp_display_exclusive_begin/end`、`bsp_display_blit`、`bsp_touch_read` | Task 2 |
| `esp32/components/strip_pipe/` | 独占模式条带流水线：调用方任务渲染、core 0 推屏任务逐条 blit（单次在途） | Task 3 |
| `esp32/components/bench/kernels/` | 基准工作负载（场景生成、像素/精灵/瓦片三个核），native 与 guest 同源 | Task 4 |
| `esp32/components/bench/`（其余） | Kconfig 门控的独占显示基准 + 内存快照日志 | Task 5 |
| `esp32/main/main.c`、`esp32/main/CMakeLists.txt` | 开机后调用 `bench_display_start()`（关闭时为空函数） | Task 5 |
| `esp32/tools/bench_parse.py`、`esp32/tools/tests/test_bench_parse.py` | BENCH 日志 → markdown 表 | Task 6 |
| `esp32/docs/reports/2026-10-app-runtime-spikes.md` | 验证报告（逐 Gate 结论） | Task 7、10、11、13、14 |
| `esp32/third_party/wasm-micro-runtime`（git submodule） | 上游官方 WAMR 正式 tag，不修改 | Task 9 |
| `esp32/tests/spikes/wasm_host/wamr_port/` | 自行编写的 WAMR ESP32-S3 可执行内存适配（替换上游 `espidf_memmap.c`） | Task 9 |
| `esp32/tests/spikes/wasm_host/` | WAMR spike 工程：宿主（main/）+ guest 源码与构建脚本（guest/） | Task 8–13 |

依赖与并行：Task 1→2→3→4→5→6→7 串行；**Task 8（工具链）可与 Task 1–7 并行**；Task 9 依赖 1–5 与 8；10、11 依赖 9；12 依赖 9；13 依赖 12；14 最后。

---

## Part A：显示通路（生产固件内，Kconfig 门控）

### Task 1: fastgfx 渲染内核（主机 TDD）

**Files:**
- Create: `esp32/components/fastgfx/CMakeLists.txt`
- Create: `esp32/components/fastgfx/include/fastgfx.h`
- Create: `esp32/components/fastgfx/fastgfx.c`
- Create: `esp32/tests/integration/fastgfx/CMakeLists.txt`
- Create: `esp32/tests/integration/fastgfx/fastgfx_test.c`
- Create: `esp32/tests/integration/fastgfx.test.ps1`

**Interfaces:**
- Consumes: 无
- Produces（后续任务依赖的精确签名）:
  - `#define FG_TILE_SIZE 16`、`#define FG_TILE_BYTES 128`
  - `static inline uint16_t fg_be565(uint16_t c)`
  - `typedef struct { const uint8_t *tiles; const uint16_t *palette; const uint8_t *map; int map_w, map_h; int scroll_x, scroll_y; } fg_tilemap_t;`
  - `typedef struct { int16_t x, y; uint8_t tile; uint8_t reserved; } fg_sprite_t;`（6 字节，ABI 的一部分）
  - `void fg_render_strip_2x(const fg_tilemap_t *map, const fg_sprite_t *spr, int n_spr, int lw, int ly0, int lrows, uint16_t *line, uint16_t *strip);`
  - `void fg_upscale2x_swap(const uint16_t *src, int src_w, int sy0, int rows, uint16_t *strip);`
  - `void fg_circle_span(int diameter, int y0, int y1, int *x0, int *x1);`

- [ ] **Step 1: 写主机测试工程与失败的测试**

`esp32/tests/integration/fastgfx/CMakeLists.txt`：

```cmake
cmake_minimum_required(VERSION 3.16)
project(fastgfx_host C)
enable_testing()
set(ROOT ${CMAKE_CURRENT_LIST_DIR}/../../..)
add_executable(fastgfx-test fastgfx_test.c ${ROOT}/components/fastgfx/fastgfx.c)
target_include_directories(fastgfx-test PRIVATE ${ROOT}/components/fastgfx/include)
target_compile_options(fastgfx-test PRIVATE -Wall -Wextra -Werror -std=c11)
target_link_libraries(fastgfx-test PRIVATE m)
foreach(case be565 tile-2x scroll-wrap sprite-transparent sprite-clip strip-rows upscale-swap circle-span)
  add_test(NAME ${case} COMMAND fastgfx-test ${case})
endforeach()
```

`esp32/tests/integration/fastgfx/fastgfx_test.c`：

```c
/* fastgfx 主机测试：每个用例由 argv[1] 选择，失败返回非零。 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fastgfx.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d CHECK failed: %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

static uint8_t  g_tiles[4 * FG_TILE_BYTES];
static uint16_t g_pal[16];

static void set_px(int t, int x, int y, uint8_t idx)
{
    uint8_t *b = &g_tiles[t * FG_TILE_BYTES + y * (FG_TILE_SIZE / 2) + (x >> 1)];
    *b = (x & 1) ? (uint8_t)((*b & 0xF0) | idx) : (uint8_t)((*b & 0x0F) | (idx << 4));
}

static void fill_tile(int t, uint8_t idx)
{
    for (int y = 0; y < FG_TILE_SIZE; y++)
        for (int x = 0; x < FG_TILE_SIZE; x++) set_px(t, x, y, idx);
}

static void setup(void)
{
    memset(g_tiles, 0, sizeof(g_tiles));
    for (int i = 0; i < 16; i++) g_pal[i] = (uint16_t)(0x1111 * i);   /* 调色板 i = 0xiiii，便于断言 */
}

static int t_be565(void)
{
    CHECK(fg_be565(0xF800) == 0x00F8);
    CHECK(fg_be565(0x001F) == 0x1F00);
    return 0;
}

static int t_tile_2x(void)
{
    setup();
    fill_tile(0, 1);
    set_px(0, 0, 0, 2);
    set_px(0, 1, 0, 3);
    uint8_t map[1] = { 0 };
    fg_tilemap_t m = { g_tiles, g_pal, map, 1, 1, 0, 0 };
    uint16_t line[16];
    static _Alignas(4) uint16_t strip[32 * 2];
    fg_render_strip_2x(&m, NULL, 0, 16, 0, 1, line, strip);
    CHECK(strip[0] == 0x2222 && strip[1] == 0x2222);
    CHECK(strip[2] == 0x3333 && strip[3] == 0x3333);
    CHECK(strip[4] == 0x1111);
    CHECK(memcmp(strip, strip + 32, 32 * sizeof(uint16_t)) == 0);   /* 第二行是第一行的复制 */
    return 0;
}

static int t_scroll_wrap(void)
{
    setup();
    fill_tile(0, 1);
    fill_tile(1, 2);
    uint8_t map[2] = { 0, 1 };
    fg_tilemap_t m = { g_tiles, g_pal, map, 2, 1, 8, 0 };
    uint16_t line[16];
    static _Alignas(4) uint16_t strip[32 * 2];
    fg_render_strip_2x(&m, NULL, 0, 16, 0, 1, line, strip);
    CHECK(strip[2 * 7] == 0x1111);   /* 逻辑 x=7 → 世界 x=15，tile 0 */
    CHECK(strip[2 * 8] == 0x2222);   /* 逻辑 x=8 → 世界 x=16，tile 1 */
    m.scroll_x = -8;                  /* 世界宽 32，-8 环绕到 24 */
    fg_render_strip_2x(&m, NULL, 0, 16, 0, 1, line, strip);
    CHECK(strip[0] == 0x2222);
    CHECK(strip[2 * 8] == 0x1111);
    return 0;
}

static int t_sprite_transparent(void)
{
    setup();
    fill_tile(0, 1);
    set_px(1, 5, 0, 3);               /* tile 1 除 (5,0) 外全透明 */
    uint8_t map[1] = { 0 };
    fg_tilemap_t m = { g_tiles, g_pal, map, 1, 1, 0, 0 };
    fg_sprite_t s = { 0, 0, 1, 0 };
    uint16_t line[16];
    static _Alignas(4) uint16_t strip[32 * 2];
    fg_render_strip_2x(&m, &s, 1, 16, 0, 1, line, strip);
    CHECK(strip[2 * 5] == 0x3333);
    CHECK(strip[2 * 4] == 0x1111);   /* 透明处露出背景 */
    return 0;
}

static int t_sprite_clip(void)
{
    enum { LW = 20, GUARD = 8 };
    setup();
    fill_tile(0, 1);
    fill_tile(1, 3);
    uint8_t map[2] = { 0, 0 };
    fg_tilemap_t m = { g_tiles, g_pal, map, 2, 1, 0, 0 };
    static _Alignas(4) uint16_t strip[2 * LW * 2 + GUARD];
    uint16_t line[LW + GUARD];
    for (int i = 0; i < GUARD; i++) { strip[2 * LW * 2 + i] = 0xDEAD; line[LW + i] = 0xBEEF; }
    fg_sprite_t s[2] = { { -10, 0, 1, 0 }, { LW - 4, 0, 1, 0 } };
    fg_render_strip_2x(&m, s, 2, LW, 0, 1, line, strip);
    CHECK(strip[2 * 5] == 0x3333);          /* 左精灵只剩 6 列：逻辑 x 0..5 */
    CHECK(strip[2 * 6] == 0x1111);
    CHECK(strip[2 * (LW - 4)] == 0x3333);   /* 右精灵只剩 4 列 */
    CHECK(strip[2 * (LW - 1)] == 0x3333);
    for (int i = 0; i < GUARD; i++) { CHECK(strip[2 * LW * 2 + i] == 0xDEAD); CHECK(line[LW + i] == 0xBEEF); }
    fill_tile(2, 0);
    set_px(2, 0, 15, 4);
    fg_sprite_t v = { 0, -15, 2, 0 };       /* 纵向裁剪：逻辑第 0 行显示精灵第 15 行 */
    fg_render_strip_2x(&m, &v, 1, LW, 0, 1, line, strip);
    CHECK(strip[0] == 0x4444);
    CHECK(strip[2] == 0x1111);
    return 0;
}

static int t_strip_rows(void)
{
    enum { LW = 16, ROWS = 3, GUARD = 16 };
    setup();
    fill_tile(0, 1);
    uint8_t map[1] = { 0 };
    fg_tilemap_t m = { g_tiles, g_pal, map, 1, 1, 0, 0 };
    static _Alignas(4) uint16_t strip[2 * LW * 2 * ROWS + GUARD];
    uint16_t line[LW];
    for (int i = 0; i < GUARD; i++) strip[2 * LW * 2 * ROWS + i] = 0xDEAD;
    fg_render_strip_2x(&m, NULL, 0, LW, 0, ROWS, line, strip);
    CHECK(strip[2 * LW * 2 * ROWS - 1] == 0x1111);   /* 恰好写满 2*ROWS 行 */
    for (int i = 0; i < GUARD; i++) CHECK(strip[2 * LW * 2 * ROWS + i] == 0xDEAD);
    return 0;
}

static int t_upscale_swap(void)
{
    const uint16_t src[4] = { 0xF800, 0x07E0, 0x001F, 0xFFFF };
    static _Alignas(4) uint16_t strip[16];
    fg_upscale2x_swap(src, 2, 0, 2, strip);
    const uint16_t want[16] = {
        0x00F8, 0x00F8, 0xE007, 0xE007,
        0x00F8, 0x00F8, 0xE007, 0xE007,
        0x1F00, 0x1F00, 0xFFFF, 0xFFFF,
        0x1F00, 0x1F00, 0xFFFF, 0xFFFF,
    };
    CHECK(memcmp(strip, want, sizeof(want)) == 0);
    return 0;
}

static int t_circle_span(void)
{
    int x0, x1;
    fg_circle_span(466, 0, 32, &x0, &x1);
    CHECK(x0 == 116 && x1 == 350);
    fg_circle_span(466, 224, 256, &x0, &x1);
    CHECK(x0 == 0 && x1 == 466);
    fg_circle_span(466, 448, 466, &x0, &x1);
    CHECK(x0 == 144 && x1 == 322);
    return 0;
}

int main(int argc, char **argv)
{
    static const struct { const char *name; int (*fn)(void); } cases[] = {
        { "be565", t_be565 },
        { "tile-2x", t_tile_2x },
        { "scroll-wrap", t_scroll_wrap },
        { "sprite-transparent", t_sprite_transparent },
        { "sprite-clip", t_sprite_clip },
        { "strip-rows", t_strip_rows },
        { "upscale-swap", t_upscale_swap },
        { "circle-span", t_circle_span },
    };
    if (argc < 2) return 2;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        if (strcmp(argv[1], cases[i].name) == 0) return cases[i].fn();
    }
    fprintf(stderr, "unknown case %s\n", argv[1]);
    return 2;
}
```

`esp32/tests/integration/fastgfx.test.ps1`（照 `eegf-bank.test.ps1` 的写法）：

```powershell
$ErrorActionPreference = 'Stop'
$repoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../..'))
$build = Join-Path $repoRoot 'esp32/.cache/fastgfx-tests'
$cmake = 'C:/Program Files/CMake/bin/cmake.exe'
$ctest = 'C:/Program Files/CMake/bin/ctest.exe'
$env:PATH = 'C:/MinGW/mingw64/bin;' + $env:PATH
& $cmake -S (Join-Path $PSScriptRoot 'fastgfx') -B $build -G 'MinGW Makefiles' '-DCMAKE_C_COMPILER=C:/MinGW/mingw64/bin/gcc.exe'
if ($LASTEXITCODE -ne 0) { throw 'fastgfx host configure failed' }
& $cmake --build $build
if ($LASTEXITCODE -ne 0) { throw 'fastgfx host build failed' }
& $ctest --test-dir $build --output-on-failure
if ($LASTEXITCODE -ne 0) { throw 'fastgfx host tests failed' }
```

- [ ] **Step 2: 运行测试确认失败**

Run（在 `esp32/`）: `powershell -NoProfile -ExecutionPolicy Bypass -File tests/integration/fastgfx.test.ps1`
Expected: FAIL，CMake 配置或编译报错，原因是 `components/fastgfx/fastgfx.c` / `fastgfx.h` 不存在。

- [ ] **Step 3: 实现 fastgfx**

`esp32/components/fastgfx/CMakeLists.txt`：

```cmake
# 纯 C99/C11，无 ESP-IDF 依赖：同一份源码编进固件、主机测试和 WASM guest。
idf_component_register(SRCS "fastgfx.c" INCLUDE_DIRS "include")
```

`esp32/components/fastgfx/include/fastgfx.h`：

```c
/*
 * fastgfx：条带渲染内核。纯 C，不依赖 ESP-IDF，同一份源码编进固件、主机测试和
 * WASM guest。
 *
 * 像素约定：调色板与输出一律是面板字节序（大端 RGB565，高字节在前），与 LVGL 的
 * RGB565_SWAPPED 一致，推屏前不再做整缓冲字节交换。例外是 fg_upscale2x_swap() 的
 * 输入：它接收小端 RGB565（guest 帧缓冲的自然格式），在放大时顺便转换。
 *
 * 输出 strip 必须 4 字节对齐：2x 放大用 32 位写一次写两个相同像素。
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FG_TILE_SIZE   16
#define FG_TILE_BYTES  (FG_TILE_SIZE * FG_TILE_SIZE / 2)   /* 4bpp：128 字节 */

/* 小端 RGB565 与面板字节序互转（对称操作）。 */
static inline uint16_t fg_be565(uint16_t c)
{
    return (uint16_t)((c >> 8) | (c << 8));
}

typedef struct {
    const uint8_t  *tiles;     /* 4bpp，行优先，每字节高 4 位是左边的像素 */
    const uint16_t *palette;   /* 16 色，面板字节序；背景里索引 0 也是不透明色 */
    const uint8_t  *map;       /* map_w * map_h 个 tile 索引，行优先 */
    int map_w, map_h;          /* 以 tile 计；世界在两个方向上环绕 */
    int scroll_x, scroll_y;    /* 逻辑像素，可为任意整数（含负数） */
} fg_tilemap_t;

/* 精灵：16x16，取自同一 tiles 表，索引 0 的像素透明。布局是 ABI 的一部分（guest
   直接在线性内存里摆这个数组），在 wasm32 与 Xtensa 上都是 6 字节、2 字节对齐。 */
typedef struct {
    int16_t x, y;              /* 逻辑坐标，精灵左上角，可以为负 */
    uint8_t tile;
    uint8_t reserved;
} fg_sprite_t;

_Static_assert(sizeof(fg_sprite_t) == 6, "fg_sprite_t layout is part of the app ABI");

/*
 * 渲染逻辑画布第 [ly0, ly0 + lrows) 行（逻辑宽 lw），每个逻辑像素放大为 2x2，写入
 * strip（宽 2*lw、高 2*lrows、紧密排列）。line 是调用方提供的 lw 个像素暂存行
 * （放内部 SRAM 最快）。精灵按数组顺序绘制，后画的在上。
 */
void fg_render_strip_2x(const fg_tilemap_t *map, const fg_sprite_t *spr, int n_spr,
                        int lw, int ly0, int lrows, uint16_t *line, uint16_t *strip);

/*
 * 把小端 RGB565 的逻辑帧（宽 src_w，行距 src_w）第 [sy0, sy0 + rows) 行放大 2x 并
 * 转成面板字节序，写入 strip（宽 2*src_w、高 2*rows）。
 */
void fg_upscale2x_swap(const uint16_t *src, int src_w, int sy0, int rows, uint16_t *strip);

/*
 * 圆屏条带裁剪：面板行 [y0, y1) 与直径 diameter 的内切圆相交部分的横向范围
 * [*x0, *x1)，按 2 像素向外对齐（CO5300 要求），并夹到 [0, diameter]。
 */
void fg_circle_span(int diameter, int y0, int y1, int *x0, int *x1);

#ifdef __cplusplus
}
#endif
```

`esp32/components/fastgfx/fastgfx.c`：

```c
#include "fastgfx.h"

#include <string.h>

static inline int wrap(int v, int m)
{
    int r = v % m;
    return r < 0 ? r + m : r;
}

/* 渲染一条逻辑行：先铺背景瓦片（按瓦片分段，避免逐像素取模），再叠精灵。 */
static void render_line(const fg_tilemap_t *m, const fg_sprite_t *spr, int n_spr,
                        int lw, int ly, uint16_t *line)
{
    const int world_w = m->map_w * FG_TILE_SIZE;
    const int world_h = m->map_h * FG_TILE_SIZE;
    const int wy = wrap(ly + m->scroll_y, world_h);
    const int ty = wy % FG_TILE_SIZE;
    const uint8_t *map_row = m->map + (wy / FG_TILE_SIZE) * m->map_w;

    int wx = wrap(m->scroll_x, world_w);
    int x = 0;
    while (x < lw) {
        int tx = wx % FG_TILE_SIZE;
        const uint8_t *src = m->tiles + map_row[wx / FG_TILE_SIZE] * FG_TILE_BYTES + ty * (FG_TILE_SIZE / 2);
        int n = FG_TILE_SIZE - tx;
        if (n > lw - x) {
            n = lw - x;
        }
        for (int i = 0; i < n; i++, tx++) {
            const uint8_t b = src[tx >> 1];
            line[x + i] = m->palette[(tx & 1) ? (b & 0x0F) : (b >> 4)];
        }
        x += n;
        wx += n;
        if (wx >= world_w) {
            wx -= world_w;
        }
    }

    for (int s = 0; s < n_spr; s++) {
        const int sy = ly - spr[s].y;
        if (sy < 0 || sy >= FG_TILE_SIZE) {
            continue;
        }
        const int x0 = spr[s].x < 0 ? -spr[s].x : 0;
        const int x1 = spr[s].x + FG_TILE_SIZE > lw ? lw - spr[s].x : FG_TILE_SIZE;
        const uint8_t *src = m->tiles + spr[s].tile * FG_TILE_BYTES + sy * (FG_TILE_SIZE / 2);
        for (int sx = x0; sx < x1; sx++) {
            const uint8_t b = src[sx >> 1];
            const uint8_t idx = (sx & 1) ? (b & 0x0F) : (b >> 4);
            if (idx) {
                line[spr[s].x + sx] = m->palette[idx];
            }
        }
    }
}

void fg_render_strip_2x(const fg_tilemap_t *map, const fg_sprite_t *spr, int n_spr,
                        int lw, int ly0, int lrows, uint16_t *line, uint16_t *strip)
{
    const int pw = lw * 2;
    for (int r = 0; r < lrows; r++) {
        render_line(map, spr, n_spr, lw, ly0 + r, line);
        uint16_t *row = strip + (size_t)(2 * r) * pw;
        uint32_t *d32 = (uint32_t *)row;
        for (int x = 0; x < lw; x++) {
            d32[x] = (uint32_t)line[x] * 0x00010001u;   /* 两半相同，与字节序无关 */
        }
        memcpy(row + pw, row, (size_t)pw * sizeof(uint16_t));
    }
}

void fg_upscale2x_swap(const uint16_t *src, int src_w, int sy0, int rows, uint16_t *strip)
{
    const int pw = src_w * 2;
    for (int r = 0; r < rows; r++) {
        const uint16_t *s = src + (size_t)(sy0 + r) * src_w;
        uint16_t *row = strip + (size_t)(2 * r) * pw;
        uint32_t *d32 = (uint32_t *)row;
        for (int x = 0; x < src_w; x++) {
            d32[x] = (uint32_t)fg_be565(s[x]) * 0x00010001u;
        }
        memcpy(row + pw, row, (size_t)pw * sizeof(uint16_t));
    }
}

void fg_circle_span(int diameter, int y0, int y1, int *x0, int *x1)
{
    const double c = diameter / 2.0;
    /* 条带内离圆心最近的像素行中心：把圆心夹到 [y0 + 0.5, y1 - 0.5]。 */
    double yc = c;
    if (yc < y0 + 0.5) {
        yc = y0 + 0.5;
    }
    if (yc > y1 - 0.5) {
        yc = y1 - 0.5;
    }
    const double dy = yc - c;
    const double h2 = c * c - dy * dy;
    if (h2 <= 0.0) {
        /* 条带完全在圆外：给一个最小的合法 2 像素区域，调用方不必特判。 */
        *x0 = (diameter / 2) & ~1;
        *x1 = *x0 + 2;
        return;
    }
    const double h = __builtin_sqrt(h2);
    int a = (int)(c - h);
    int b = (int)(c + h);
    if ((double)b < c + h) {
        b++;
    }
    a &= ~1;
    b = (b + 1) & ~1;
    *x0 = a < 0 ? 0 : a;
    *x1 = b > diameter ? diameter : b;
}
```

- [ ] **Step 4: 运行测试确认通过**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File tests/integration/fastgfx.test.ps1`
Expected: `100% tests passed, 0 tests failed out of 8`

- [ ] **Step 5: 固件编译检查**

Run: `idf.py build`
Expected: 构建成功（fastgfx 作为未被引用的组件参与编译，不影响产物行为）。若报缺 `secure_boot_signing_key.pem`，停下向用户索取，**不要生成新钥匙**。

- [ ] **Step 6: Commit**

```bash
git add esp32/components/fastgfx esp32/tests/integration/fastgfx esp32/tests/integration/fastgfx.test.ps1
git commit -m "feat(fastgfx): strip renderer kernels for exclusive display mode, with host tests"
```

---

### Task 2: BSP 独占显示接口

**Files:**
- Modify: `esp32/components/bsp_eebadge/include/bsp_display.h`（在 `bsp_display_rotation_set` 声明之后、`#ifdef __cplusplus }` 之前追加；顶部 include 增加 `<stdbool.h>`）
- Modify: `esp32/components/bsp_eebadge/bsp_display.c`（include 区、静态变量区、`bsp_display_start()`、文件末尾）
- Modify: `esp32/README.md`（R1 表格加一行）

**Interfaces:**
- Consumes: 无
- Produces:
  - `typedef enum { BSP_DISPLAY_EXCL_KEEP_LVGL = 0, BSP_DISPLAY_EXCL_PAUSE_LVGL = 1 } bsp_display_excl_mode_t;`
  - `typedef struct { void *strip_buf[2]; uint16_t strip_rows; uint16_t width, height; } bsp_display_exclusive_t;`
  - `typedef struct { uint16_t x, y; bool pressed; } bsp_touch_point_t;`
  - `esp_err_t bsp_display_exclusive_begin(bsp_display_excl_mode_t mode, bsp_display_exclusive_t *out);`
  - `esp_err_t bsp_display_blit(int x0, int y0, int x1, int y1, const void *px, bool wait);`
  - `esp_err_t bsp_display_exclusive_end(void);`
  - `esp_err_t bsp_touch_read(bsp_touch_point_t *out);`

> 这是硬件相关代码，无法主机测试；正确性在 Task 7 上板验证（G1b–G1e）。本任务的验收是：编译通过、`CONFIG_EEBADGE_BENCH_DISPLAY=n` 时无调用方、无行为变化。

- [ ] **Step 1: 修改头文件**

`bsp_display.h` 顶部 include 区改为：

```c
#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "lvgl.h"
```

在 `esp_err_t bsp_display_rotation_set(bsp_display_rotation_t rotation);` 之后追加：

```c
/* ---------------- 独占显示（仅 app runtime 及其基准测试调用） ----------------
 *
 * LVGL 是保留模式 GUI，适合大部分静止、只重画脏区的界面；游戏每帧几乎全屏变化，经 LVGL
 * 会多一遍整帧拷贝并与 XIP 取指争用 PSRAM 总线。独占期间 LVGL 不向面板输出
 * （esp_lvgl_adapter 的 dummy draw），调用方用 bsp_display_blit() 直接推条带；结束时
 * 适配器自动全屏重绘，UI 原样恢复。ui 层仍只能用 lock/unlock（README R1）。
 */
typedef enum {
    /* LVGL 工作线程照常运行（定时器、输入设备），只是不出图。LVGL 若仍在重绘被标脏的
       区域（动画），会占用 CPU 且结果被丢弃。条带由 BSP 另外从内部 SRAM 分配
       （2 x 466 x 32 x 2 B，失败则退到 16 行），独占结束时释放。 */
    BSP_DISPLAY_EXCL_KEEP_LVGL = 0,
    /* 暂停 LVGL 工作线程（含 tick 与输入设备），借用它的两块 PARTIAL draw buffer，不额外
       占内部 SRAM。期间触摸只能经 bsp_touch_read() 直接读控制器。 */
    BSP_DISPLAY_EXCL_PAUSE_LVGL = 1,
} bsp_display_excl_mode_t;

typedef struct {
    void    *strip_buf[2];   /*!< 两块 DMA 可用的内部 SRAM 条带，每块 width * strip_rows 像素，4 字节对齐 */
    uint16_t strip_rows;     /*!< 每块条带的行数，偶数 */
    uint16_t width, height;  /*!< 面板像素尺寸 */
} bsp_display_exclusive_t;

typedef struct {
    uint16_t x, y;           /*!< 面板坐标 */
    bool     pressed;
} bsp_touch_point_t;

/**
 * @brief 进入独占显示。
 * @return ESP_ERR_NO_MEM：KEEP 模式分不到内部 SRAM 条带；ESP_ERR_INVALID_STATE：已在独占中或显示未启动。
 */
esp_err_t bsp_display_exclusive_begin(bsp_display_excl_mode_t mode, bsp_display_exclusive_t *out);

/**
 * @brief 独占期间把一块像素推到面板区域 [x0, x1) x [y0, y1)。
 *
 * 像素为面板字节序（大端 RGB565），紧密排列。四个坐标必须都是偶数：CO5300 要求 2 像素
 * 对齐，而独占模式不经过 rounder。同一时刻只能有一个任务调用；wait=true 阻塞到本次
 * 传输完成。适配器只用一个事件位表示"传输完成"，所以任何时刻最多只能有一次在途传输：
 * 需要渲染与传输并行时用 strip_pipe，而不是连续发多个 wait=false。
 */
esp_err_t bsp_display_blit(int x0, int y0, int x1, int y1, const void *px, bool wait);

/**
 * @brief 退出独占显示，LVGL 全屏重绘。调用前最后一次 blit 必须已完成（wait=true）。
 */
esp_err_t bsp_display_exclusive_end(void);

/**
 * @brief 读当前触摸点。
 *
 * PAUSE 独占期间直接经 I2C 读控制器（此时没有别人在读）；其余时间读 LVGL 输入设备的
 * 最新状态，避免两处并发访问共享 I2C 总线。
 */
esp_err_t bsp_touch_read(bsp_touch_point_t *out);
```

- [ ] **Step 2: 修改实现**

`bsp_display.c` include 区：在 `#include "esp_check.h"` 之后加：

```c
#include "esp_heap_caps.h"
#include <string.h>
```

把原来的：

```c
#if CONFIG_LV_USE_PERF_MONITOR
/* 为了 disp->perf_label；见 bsp_display_place_perf_monitor()。 */
#include "display/lv_display_private.h"
#endif
```

替换为：

```c
/* disp->buf_1/buf_2（PAUSE 独占借用 draw buffer）与 disp->perf_label（性能监视卡摆放）
   都不在公共头里。 */
#include "display/lv_display_private.h"
```

在静态变量区（`static lv_indev_t *s_indev = NULL;` 所在的 `#endif` 之后）追加：

```c
static lv_display_t *s_disp = NULL;

/* 独占显示状态。owned 只在 KEEP 模式非空：那两块条带是 BSP 分配的，end 时释放；
   PAUSE 模式借的是 LVGL 自己的 draw buffer，不归这里释放。 */
static struct {
    bool                    active;
    bsp_display_excl_mode_t mode;
    void                   *owned[2];
} s_excl;
```

在 `bsp_display_start()` 中，`if (!disp) { ... return NULL; }` 之后紧接着加一行：

```c
    s_disp = disp;
```

在文件末尾追加：

```c
/* ---- 独占显示 ---- */
static bool alloc_owned_strips(bsp_display_exclusive_t *out)
{
    static const uint16_t rows_try[] = { BSP_LCD_DRAW_BUF_ROWS, 16 };
    for (size_t i = 0; i < sizeof(rows_try) / sizeof(rows_try[0]); i++) {
        const size_t bytes = (size_t)BOARD_LCD_H_RES * rows_try[i] * 2;
        void *a = heap_caps_malloc(bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        void *b = heap_caps_malloc(bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        if (a && b) {
            out->strip_buf[0] = s_excl.owned[0] = a;
            out->strip_buf[1] = s_excl.owned[1] = b;
            out->strip_rows = rows_try[i];
            return true;
        }
        heap_caps_free(a);
        heap_caps_free(b);
    }
    return false;
}

static void free_owned_strips(void)
{
    heap_caps_free(s_excl.owned[0]);
    heap_caps_free(s_excl.owned[1]);
    s_excl.owned[0] = s_excl.owned[1] = NULL;
}

esp_err_t bsp_display_exclusive_begin(bsp_display_excl_mode_t mode, bsp_display_exclusive_t *out)
{
    ESP_RETURN_ON_FALSE(s_disp && out, ESP_ERR_INVALID_STATE, TAG, "display not started");
    ESP_RETURN_ON_FALSE(!s_excl.active, ESP_ERR_INVALID_STATE, TAG, "already exclusive");
    memset(out, 0, sizeof(*out));
    out->width = BOARD_LCD_H_RES;
    out->height = BOARD_LCD_V_RES;

    esp_err_t err;
    if (mode == BSP_DISPLAY_EXCL_KEEP_LVGL) {
        ESP_RETURN_ON_FALSE(alloc_owned_strips(out), ESP_ERR_NO_MEM, TAG, "no internal SRAM for strips");
        err = esp_lv_adapter_set_dummy_draw(s_disp, true);
        if (err != ESP_OK) {
            free_owned_strips();
            return err;
        }
    } else {
        /* 先在 LVGL 仍运行时切 dummy draw，再暂停；恢复时顺序相反。 */
        ESP_RETURN_ON_ERROR(esp_lv_adapter_set_dummy_draw(s_disp, true), TAG, "dummy draw on failed");
        err = esp_lv_adapter_pause(1000);
        if (err != ESP_OK) {
            esp_lv_adapter_set_dummy_draw(s_disp, false);
            return err;
        }
        /* LVGL 已停：它的两块 PARTIAL draw buffer 空闲，直接借给调用方。 */
        lv_draw_buf_t *b1 = s_disp->buf_1;
        lv_draw_buf_t *b2 = s_disp->buf_2;
        if (!b1 || !b2 || !b1->data || !b2->data) {
            esp_lv_adapter_resume();
            esp_lv_adapter_set_dummy_draw(s_disp, false);
            return ESP_ERR_NOT_SUPPORTED;
        }
        uint32_t rows = b1->data_size / (BOARD_LCD_H_RES * 2);
        if (rows > BSP_LCD_DRAW_BUF_ROWS) {
            rows = BSP_LCD_DRAW_BUF_ROWS;
        }
        out->strip_buf[0] = b1->data;
        out->strip_buf[1] = b2->data;
        out->strip_rows = (uint16_t)(rows & ~1u);
    }
    s_excl.active = true;
    s_excl.mode = mode;
    ESP_LOGI(TAG, "exclusive begin: mode=%d strip_rows=%u", (int)mode, out->strip_rows);
    return ESP_OK;
}

esp_err_t bsp_display_blit(int x0, int y0, int x1, int y1, const void *px, bool wait)
{
    ESP_RETURN_ON_FALSE(s_excl.active, ESP_ERR_INVALID_STATE, TAG, "not exclusive");
    ESP_RETURN_ON_FALSE(((x0 | y0 | x1 | y1) & 1) == 0, ESP_ERR_INVALID_ARG, TAG, "area must be 2px aligned");
    return esp_lv_adapter_dummy_draw_blit(s_disp, x0, y0, x1, y1, px, wait);
}

esp_err_t bsp_display_exclusive_end(void)
{
    ESP_RETURN_ON_FALSE(s_excl.active, ESP_ERR_INVALID_STATE, TAG, "not exclusive");
    esp_err_t err = ESP_OK;
    if (s_excl.mode == BSP_DISPLAY_EXCL_PAUSE_LVGL) {
        err = esp_lv_adapter_resume();
    }
    /* 关闭 dummy draw 时适配器自动触发全屏重绘。 */
    const esp_err_t err2 = esp_lv_adapter_set_dummy_draw(s_disp, false);
    if (err == ESP_OK) {
        err = err2;
    }
    free_owned_strips();
    s_excl.active = false;
    ESP_LOGI(TAG, "exclusive end: %s", esp_err_to_name(err));
    return err;
}

esp_err_t bsp_touch_read(bsp_touch_point_t *out)
{
#if CONFIG_EEBADGE_HAS_TOUCH
    ESP_RETURN_ON_FALSE(out && s_tp_handle && s_indev, ESP_ERR_INVALID_STATE, TAG, "touch not ready");
    if (s_excl.active && s_excl.mode == BSP_DISPLAY_EXCL_PAUSE_LVGL) {
        ESP_RETURN_ON_ERROR(esp_lcd_touch_read_data(s_tp_handle), TAG, "touch read failed");
        esp_lcd_touch_point_data_t p[1];
        uint8_t cnt = 0;
        esp_lcd_touch_get_data(s_tp_handle, p, &cnt, 1);
        out->pressed = cnt > 0;
        out->x = cnt ? p[0].x : 0;
        out->y = cnt ? p[0].y : 0;
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(esp_lv_adapter_lock(100), TAG, "lvgl lock timeout");
    lv_point_t pt;
    lv_indev_get_point(s_indev, &pt);
    out->pressed = lv_indev_get_state(s_indev) == LV_INDEV_STATE_PRESSED;
    esp_lv_adapter_unlock();
    out->x = (uint16_t)pt.x;
    out->y = (uint16_t)pt.y;
    return ESP_OK;
#else
    (void)out;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}
```

- [ ] **Step 3: README R1 加一行**

在 `esp32/README.md` 的「R1 — 谁能调 BSP」表格中，`| ui | **只有** ...` 那一行之后加：

```markdown
| app runtime（含 `bench` 基准） | 独占显示：`bsp_display_exclusive_begin/end()`、`bsp_display_blit()`、`bsp_touch_read()` | 游戏帧不经 LVGL 直接推屏，见 [bsp_display.h](components/bsp_eebadge/include/bsp_display.h) 独占显示一节 |
```

- [ ] **Step 4: 编译**

Run: `idf.py build`
Expected: 构建成功，无新增 warning 升级为 error。若报 `esp_lcd_touch_point_data_t` 无 `x` 成员，打开 `managed_components/espressif__esp_lcd_touch/include/esp_lcd_touch.h` 第 70–76 行核对字段名后修正。

- [ ] **Step 5: 确认无调用方**

Run: `git grep -n "bsp_display_exclusive_begin\|bsp_display_blit\|bsp_touch_read" -- esp32/components esp32/main`
Expected: 只出现在 `bsp_display.h`、`bsp_display.c`（此时尚无调用方）。

- [ ] **Step 6: Commit**

```bash
git add esp32/components/bsp_eebadge/include/bsp_display.h esp32/components/bsp_eebadge/bsp_display.c esp32/README.md
git commit -m "feat(bsp): exclusive display mode (dummy draw) with direct strip blit and touch read"
```

---

### Task 3: strip_pipe 条带流水线

**Files:**
- Create: `esp32/components/strip_pipe/CMakeLists.txt`
- Create: `esp32/components/strip_pipe/include/strip_pipe.h`
- Create: `esp32/components/strip_pipe/strip_pipe.c`

**Interfaces:**
- Consumes: Task 2 的 `bsp_display_exclusive_t`、`bsp_display_blit()`；Task 1 的 `fg_circle_span()`
- Produces:
  - `typedef void (*sp_fill_fn)(int x0, int y0, int w, int h, uint16_t *buf, void *ctx);`
  - `esp_err_t strip_pipe_start(const bsp_display_exclusive_t *ex);`
  - `void strip_pipe_stop(void);`
  - `esp_err_t strip_pipe_frame(int y_begin, int y_end, int x0, int x1, bool circle, bool pipelined, sp_fill_fn fill, void *ctx, int64_t *render_us);`

> 硬件相关，验证在 Task 7（`sched=serial` 与 `sched=pipe` 两组数据；无花屏即说明单次在途约束成立）。

- [ ] **Step 1: 写组件**

`esp32/components/strip_pipe/CMakeLists.txt`：

```cmake
idf_component_register(
    SRCS "strip_pipe.c"
    INCLUDE_DIRS "include"
    REQUIRES bsp_eebadge
    PRIV_REQUIRES fastgfx esp_timer)
```

`esp32/components/strip_pipe/include/strip_pipe.h`：

```c
/*
 * 独占显示模式下的条带流水线：调用方任务渲染条带，专用推屏任务（core 0）逐条 blit。
 *
 * 为什么要单独一个推屏任务：esp_lvgl_adapter 的 dummy_draw_blit(wait=true) 只等待一个
 * "传输完成"事件位。若同时有两次传输在途，前一条的完成中断会提前唤醒后一条的等待者，
 * 缓冲在仍被 DMA 读取时就被重写。推屏任务保证任何时刻最多一次传输在途、每次等待都对应
 * 自己那次传输；渲染与传输的重叠来自两个任务并行。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "bsp_display.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 把面板区域 [x0, x0 + w) x [y0, y0 + h) 的像素（面板字节序）紧密写进 buf。 */
typedef void (*sp_fill_fn)(int x0, int y0, int w, int h, uint16_t *buf, void *ctx);

/** 在 bsp_display_exclusive_begin() 之后调用，创建推屏任务。 */
esp_err_t strip_pipe_start(const bsp_display_exclusive_t *ex);

/** 在 bsp_display_exclusive_end() 之前调用，等推屏任务退出并释放队列。 */
void strip_pipe_stop(void);

/**
 * 推一帧：把面板行 [y_begin, y_end) 按 strip_rows 切条，每条先 fill 再 blit。
 *
 * @param x0,x1     每条的横向范围；circle=true 时忽略，改用 fg_circle_span() 按条裁剪
 * @param pipelined true：fill 在调用方任务、blit 在推屏任务并行；false：同任务串行、每条都等
 * @param render_us 非 NULL 时累加 fill 花费的时间
 * @return 返回时整帧已传完；任一 blit 失败则返回其错误码
 */
esp_err_t strip_pipe_frame(int y_begin, int y_end, int x0, int x1, bool circle, bool pipelined,
                           sp_fill_fn fill, void *ctx, int64_t *render_us);

#ifdef __cplusplus
}
#endif
```

`esp32/components/strip_pipe/strip_pipe.c`：

```c
#include "strip_pipe.h"

#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "fastgfx.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "strip_pipe";

enum { SP_BLIT = 0, SP_FRAME_END = 1, SP_EXIT = 2 };

typedef struct {
    int16_t x0, y0, x1, y1;
    uint8_t buf;
    uint8_t cmd;
} sp_job_t;

static bsp_display_exclusive_t s_ex;
static QueueHandle_t     s_free;   /* 空闲缓冲下标 */
static QueueHandle_t     s_jobs;   /* 待推条带（FIFO，帧结束标记排在该帧最后一条之后） */
static SemaphoreHandle_t s_done;   /* 帧结束 / 任务退出 */
static TaskHandle_t      s_task;
static volatile esp_err_t s_err;

static void pusher(void *arg)
{
    (void)arg;
    sp_job_t j;
    for (;;) {
        xQueueReceive(s_jobs, &j, portMAX_DELAY);
        if (j.cmd == SP_EXIT) {
            break;
        }
        if (j.cmd == SP_FRAME_END) {
            xSemaphoreGive(s_done);
            continue;
        }
        const esp_err_t err = bsp_display_blit(j.x0, j.y0, j.x1, j.y1, s_ex.strip_buf[j.buf], true);
        if (err != ESP_OK && s_err == ESP_OK) {
            s_err = err;
        }
        xQueueSend(s_free, &j.buf, portMAX_DELAY);
    }
    xSemaphoreGive(s_done);
    vTaskDelete(NULL);
}

static void destroy_sync(void)
{
    if (s_free) { vQueueDelete(s_free); s_free = NULL; }
    if (s_jobs) { vQueueDelete(s_jobs); s_jobs = NULL; }
    if (s_done) { vSemaphoreDelete(s_done); s_done = NULL; }
}

esp_err_t strip_pipe_start(const bsp_display_exclusive_t *ex)
{
    ESP_RETURN_ON_FALSE(ex && ex->strip_buf[0] && ex->strip_buf[1] && ex->strip_rows && !s_task,
                        ESP_ERR_INVALID_STATE, TAG, "bad state");
    s_ex = *ex;
    s_err = ESP_OK;
    s_free = xQueueCreate(2, sizeof(uint8_t));
    s_jobs = xQueueCreate(4, sizeof(sp_job_t));
    s_done = xSemaphoreCreateBinary();
    if (!s_free || !s_jobs || !s_done) {
        destroy_sync();
        return ESP_ERR_NO_MEM;
    }
    for (uint8_t i = 0; i < 2; i++) {
        xQueueSend(s_free, &i, 0);
    }
    if (xTaskCreatePinnedToCore(pusher, "strip_push", 3072, NULL, 5, &s_task, 0) != pdPASS) {
        s_task = NULL;
        destroy_sync();
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void strip_pipe_stop(void)
{
    if (!s_task) {
        return;
    }
    const sp_job_t j = { .cmd = SP_EXIT };
    xQueueSend(s_jobs, &j, portMAX_DELAY);
    xSemaphoreTake(s_done, portMAX_DELAY);
    s_task = NULL;
    destroy_sync();
}

esp_err_t strip_pipe_frame(int y_begin, int y_end, int x0, int x1, bool circle, bool pipelined,
                           sp_fill_fn fill, void *ctx, int64_t *render_us)
{
    ESP_RETURN_ON_FALSE(s_task && fill, ESP_ERR_INVALID_STATE, TAG, "pipe not started");
    const int rows = s_ex.strip_rows;
    int k = 0;
    for (int y = y_begin; y < y_end; y += rows, k++) {
        const int h = (y + rows <= y_end) ? rows : y_end - y;
        int sx0 = x0, sx1 = x1;
        if (circle) {
            fg_circle_span(s_ex.width, y, y + h, &sx0, &sx1);
        }
        uint8_t b;
        if (pipelined) {
            xQueueReceive(s_free, &b, portMAX_DELAY);
        } else {
            b = (uint8_t)(k & 1);
        }
        const int64_t t0 = esp_timer_get_time();
        fill(sx0, y, sx1 - sx0, h, s_ex.strip_buf[b], ctx);
        if (render_us) {
            *render_us += esp_timer_get_time() - t0;
        }
        if (pipelined) {
            const sp_job_t j = { (int16_t)sx0, (int16_t)y, (int16_t)sx1, (int16_t)(y + h), b, SP_BLIT };
            xQueueSend(s_jobs, &j, portMAX_DELAY);
        } else {
            ESP_RETURN_ON_ERROR(bsp_display_blit(sx0, y, sx1, y + h, s_ex.strip_buf[b], true), TAG, "blit");
        }
    }
    if (pipelined) {
        const sp_job_t j = { .cmd = SP_FRAME_END };
        xQueueSend(s_jobs, &j, portMAX_DELAY);
        xSemaphoreTake(s_done, portMAX_DELAY);
    }
    const esp_err_t err = s_err;
    s_err = ESP_OK;
    return err;
}
```

- [ ] **Step 2: 编译**

Run: `idf.py build`
Expected: 构建成功。

- [ ] **Step 3: Commit**

```bash
git add esp32/components/strip_pipe
git commit -m "feat(strip_pipe): single-in-flight strip push task for exclusive display mode"
```

---

### Task 4: 基准工作负载 kernels（主机 TDD）

**Files:**
- Create: `esp32/components/bench/kernels/kernels.h`
- Create: `esp32/components/bench/kernels/kernels.c`
- Modify: `esp32/tests/integration/fastgfx/CMakeLists.txt`（整体替换）
- Modify: `esp32/tests/integration/fastgfx/fastgfx_test.c`（追加用例）

**Interfaces:**
- Consumes: Task 1 的 fastgfx
- Produces:
  - `K_LW=233, K_TILES=256, K_MAP_W=128, K_MAP_H=15, K_NSPR=24`
  - `typedef struct { uint8_t tiles[K_TILES*FG_TILE_BYTES]; uint16_t pal[16]; uint8_t map[K_MAP_W*K_MAP_H]; fg_sprite_t spr[K_NSPR]; } k_scene_t;`
  - `void k_scene_init(k_scene_t *s);`
  - `void k_scene_step(k_scene_t *s, int frame, fg_tilemap_t *m);`
  - `uint32_t k_pattern(uint16_t *fb, int frame);`
  - `uint32_t k_sprites(uint16_t *fb, const k_scene_t *s);`
  - `uint32_t k_tiles(const k_scene_t *s, const fg_tilemap_t *m, uint16_t *line, uint16_t *strip);`
  - `uint32_t k_run_pattern(uint16_t *fb, int n);`
  - `uint32_t k_run_sprites(k_scene_t *s, uint16_t *fb, int n);`
  - `uint32_t k_run_tiles(k_scene_t *s, uint16_t *line, uint16_t *strip, int n);`

- [ ] **Step 1: 扩展主机测试（先写测试）**

`esp32/tests/integration/fastgfx/CMakeLists.txt` 整体替换为：

```cmake
cmake_minimum_required(VERSION 3.16)
project(fastgfx_host C)
enable_testing()
set(ROOT ${CMAKE_CURRENT_LIST_DIR}/../../..)
add_executable(fastgfx-test fastgfx_test.c
    ${ROOT}/components/fastgfx/fastgfx.c
    ${ROOT}/components/bench/kernels/kernels.c)
target_include_directories(fastgfx-test PRIVATE
    ${ROOT}/components/fastgfx/include
    ${ROOT}/components/bench/kernels)
target_compile_options(fastgfx-test PRIVATE -Wall -Wextra -Werror -std=c11)
target_link_libraries(fastgfx-test PRIVATE m)
foreach(case be565 tile-2x scroll-wrap sprite-transparent sprite-clip strip-rows upscale-swap circle-span
             kernels-deterministic sprites-in-bounds run-matches-manual)
  add_test(NAME ${case} COMMAND fastgfx-test ${case})
endforeach()
```

在 `fastgfx_test.c` 顶部 `#include "fastgfx.h"` 之后加 `#include "kernels.h"`；在 `int main(` 之前追加：

```c
static int t_kernels_deterministic(void)
{
    k_scene_t *a = malloc(sizeof(*a));
    k_scene_t *b = malloc(sizeof(*b));
    static _Alignas(4) uint16_t strip[2 * K_LW * 32];
    uint16_t line[K_LW];
    fg_tilemap_t ma, mb;
    CHECK(a && b);
    k_scene_init(a);
    k_scene_init(b);
    for (int i = 0; i < 5; i++) {
        k_scene_step(a, i, &ma);
        k_scene_step(b, i, &mb);
    }
    const uint32_t sa = k_tiles(a, &ma, line, strip);
    const uint32_t sb = k_tiles(b, &mb, line, strip);
    CHECK(sa == sb);
    CHECK(sa != 0);
    free(a);
    free(b);
    return 0;
}

static int t_sprites_in_bounds(void)
{
    k_scene_t *s = malloc(sizeof(*s));
    fg_tilemap_t m;
    CHECK(s);
    k_scene_init(s);
    for (int i = 0; i < 500; i++) k_scene_step(s, i, &m);
    for (int i = 0; i < K_NSPR; i++) {
        CHECK(s->spr[i].x >= 0 && s->spr[i].x <= K_LW - FG_TILE_SIZE);
        CHECK(s->spr[i].y >= 0 && s->spr[i].y <= K_LW - FG_TILE_SIZE);
    }
    free(s);
    return 0;
}

static int t_run_matches_manual(void)
{
    k_scene_t *a = malloc(sizeof(*a));
    k_scene_t *b = malloc(sizeof(*b));
    static _Alignas(4) uint16_t strip[2 * K_LW * 32];
    uint16_t line[K_LW];
    fg_tilemap_t m;
    CHECK(a && b);
    k_scene_init(a);
    k_scene_init(b);
    uint32_t manual = 0;
    for (int i = 0; i < 3; i++) {
        k_scene_step(b, i, &m);
        manual ^= k_tiles(b, &m, line, strip);
    }
    CHECK(k_run_tiles(a, line, strip, 3) == manual);
    free(a);
    free(b);
    return 0;
}
```

并在 `main()` 的 `cases[]` 末尾加三项：

```c
        { "kernels-deterministic", t_kernels_deterministic },
        { "sprites-in-bounds", t_sprites_in_bounds },
        { "run-matches-manual", t_run_matches_manual },
```

- [ ] **Step 2: 运行确认失败**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File tests/integration/fastgfx.test.ps1`
Expected: FAIL，`kernels.c` / `kernels.h` 不存在。

- [ ] **Step 3: 实现 kernels**

`esp32/components/bench/kernels/kernels.h`：

```c
/*
 * 基准工作负载：同一份纯 C 源码编进固件（native）、主机测试和 WASM guest，用校验和
 * 保证三边算的是同一件事。只依赖 fastgfx 与 <string.h>。
 */
#pragma once

#include <stdint.h>

#include "fastgfx.h"

#ifdef __cplusplus
extern "C" {
#endif

#define K_LW     233   /* 逻辑画布边长，2x 后等于面板 466 */
#define K_TILES  256
#define K_MAP_W  128
#define K_MAP_H  15    /* 15 * 16 = 240 >= 233 */
#define K_NSPR   24

typedef struct {
    uint8_t     tiles[K_TILES * FG_TILE_BYTES];   /* 32 KB */
    uint16_t    pal[16];                          /* 面板字节序 */
    uint8_t     map[K_MAP_W * K_MAP_H];
    fg_sprite_t spr[K_NSPR];
} k_scene_t;

/* 确定性生成场景：天空、地面、随机砖块、24 个圆形精灵（tile 200..223）。 */
void k_scene_init(k_scene_t *s);
/* 推进一帧：精灵移动（保持在 [0, K_LW-16]），填好 m（滚动速度 2 px/帧）。 */
void k_scene_step(k_scene_t *s, int frame, fg_tilemap_t *m);

/* 逐像素写 233x233 渐变（模拟 guest 自己画整帧）。 */
uint32_t k_pattern(uint16_t *fb, int frame);
/* 24 个 16x16 精灵带透明色 blit 到 233x233 fb。 */
uint32_t k_sprites(uint16_t *fb, const k_scene_t *s);
/* 用 fastgfx 渲染整帧 2x 条带（16 逻辑行一条，strip 至少 466 x 32 像素），不推屏。 */
uint32_t k_tiles(const k_scene_t *s, const fg_tilemap_t *m, uint16_t *line, uint16_t *strip);

/* 连续跑 n 帧，返回各帧校验和的异或。native 与 guest 调同一组函数。 */
uint32_t k_run_pattern(uint16_t *fb, int n);
uint32_t k_run_sprites(k_scene_t *s, uint16_t *fb, int n);
uint32_t k_run_tiles(k_scene_t *s, uint16_t *line, uint16_t *strip, int n);

#ifdef __cplusplus
}
#endif
```

`esp32/components/bench/kernels/kernels.c`：

```c
#include "kernels.h"

#include <string.h>

static uint32_t lcg(uint32_t *s)
{
    *s = *s * 1664525u + 1013904223u;
    return *s >> 8;
}

static void set_px(uint8_t *tiles, int t, int x, int y, uint8_t idx)
{
    uint8_t *b = &tiles[t * FG_TILE_BYTES + y * (FG_TILE_SIZE / 2) + (x >> 1)];
    *b = (x & 1) ? (uint8_t)((*b & 0xF0) | idx) : (uint8_t)((*b & 0x0F) | (idx << 4));
}

/* 抽样校验和：每 16 个像素取一个，避免校验本身成为主要开销。 */
static uint32_t sample_sum(const uint16_t *p, int n)
{
    uint32_t s = 0;
    for (int i = 0; i < n; i += 16) {
        s = s * 31u + p[i];
    }
    return s;
}

void k_scene_init(k_scene_t *s)
{
    uint32_t seed = 1;
    memset(s, 0, sizeof(*s));
    for (int i = 0; i < 16; i++) {
        const uint16_t r = (uint16_t)((i * 2) & 31);
        const uint16_t g = (uint16_t)((i * 4 + 8) & 63);
        const uint16_t b = (uint16_t)((31 - i * 2) & 31);
        s->pal[i] = fg_be565((uint16_t)((r << 11) | (g << 5) | b));
    }
    for (int t = 0; t < K_TILES; t++) {
        for (int y = 0; y < FG_TILE_SIZE; y++) {
            for (int x = 0; x < FG_TILE_SIZE; x++) {
                uint8_t idx;
                if (t == 0) {
                    idx = 1;                                             /* 天空 */
                } else if (t >= 200) {                                   /* 精灵：实心圆，圆外透明 */
                    const int dx = x - 8, dy = y - 8;
                    idx = (dx * dx + dy * dy < 49) ? (uint8_t)(2 + t % 14) : 0;
                } else {
                    idx = (uint8_t)(((x ^ y) + t) & 15);
                }
                set_px(s->tiles, t, x, y, idx);
            }
        }
    }
    for (int y = 0; y < K_MAP_H; y++) {
        for (int x = 0; x < K_MAP_W; x++) {
            uint8_t t = 0;
            if (y >= 12) {
                t = (uint8_t)(1 + x % 8);                                /* 地面 */
            } else if (lcg(&seed) % 10 == 0) {
                t = (uint8_t)(20 + lcg(&seed) % 100);                    /* 砖块 */
            }
            s->map[y * K_MAP_W + x] = t;
        }
    }
    for (int i = 0; i < K_NSPR; i++) {
        s->spr[i].x = (int16_t)(lcg(&seed) % (K_LW - FG_TILE_SIZE));
        s->spr[i].y = (int16_t)(lcg(&seed) % (K_LW - FG_TILE_SIZE));
        s->spr[i].tile = (uint8_t)(200 + i);
    }
}

void k_scene_step(k_scene_t *s, int frame, fg_tilemap_t *m)
{
    const int span = K_LW - FG_TILE_SIZE;
    for (int i = 0; i < K_NSPR; i++) {
        const int x = s->spr[i].x + ((i & 1) ? 2 : -2);
        const int y = s->spr[i].y + ((i & 2) ? 1 : -1);
        s->spr[i].x = (int16_t)(((x % span) + span) % span);
        s->spr[i].y = (int16_t)(((y % span) + span) % span);
    }
    m->tiles = s->tiles;
    m->palette = s->pal;
    m->map = s->map;
    m->map_w = K_MAP_W;
    m->map_h = K_MAP_H;
    m->scroll_x = frame * 2;
    m->scroll_y = 0;
}

uint32_t k_pattern(uint16_t *fb, int frame)
{
    uint32_t sum = 0;
    for (int y = 0; y < K_LW; y++) {
        uint16_t *row = fb + y * K_LW;
        for (int x = 0; x < K_LW; x++) {
            row[x] = (uint16_t)((((x + frame) & 31) << 11) | (((y + frame) & 63) << 5) | ((x ^ y) & 31));
        }
        sum = sum * 31u + row[(y * 7) % K_LW];
    }
    return sum;
}

uint32_t k_sprites(uint16_t *fb, const k_scene_t *s)
{
    uint32_t sum = 0;
    for (int i = 0; i < K_NSPR; i++) {
        const fg_sprite_t *sp = &s->spr[i];
        for (int y = 0; y < FG_TILE_SIZE; y++) {
            const int py = sp->y + y;
            if (py < 0 || py >= K_LW) {
                continue;
            }
            const uint8_t *src = s->tiles + sp->tile * FG_TILE_BYTES + y * (FG_TILE_SIZE / 2);
            for (int x = 0; x < FG_TILE_SIZE; x++) {
                const int px = sp->x + x;
                if (px < 0 || px >= K_LW) {
                    continue;
                }
                const uint8_t b = src[x >> 1];
                const uint8_t idx = (x & 1) ? (b & 0x0F) : (b >> 4);
                if (idx) {
                    const uint16_t c = s->pal[idx];
                    fb[py * K_LW + px] = c;
                    sum = sum * 31u + c;
                }
            }
        }
    }
    return sum;
}

uint32_t k_tiles(const k_scene_t *s, const fg_tilemap_t *m, uint16_t *line, uint16_t *strip)
{
    uint32_t sum = 0;
    for (int ly = 0; ly < K_LW; ly += 16) {
        const int rows = (ly + 16 <= K_LW) ? 16 : K_LW - ly;
        fg_render_strip_2x(m, s->spr, K_NSPR, K_LW, ly, rows, line, strip);
        sum = sum * 31u + sample_sum(strip, 2 * K_LW * 2 * rows);
    }
    return sum;
}

uint32_t k_run_pattern(uint16_t *fb, int n)
{
    uint32_t sum = 0;
    for (int i = 0; i < n; i++) {
        sum ^= k_pattern(fb, i);
    }
    return sum;
}

uint32_t k_run_sprites(k_scene_t *s, uint16_t *fb, int n)
{
    fg_tilemap_t m;
    uint32_t sum = 0;
    for (int i = 0; i < n; i++) {
        k_scene_step(s, i, &m);
        sum ^= k_sprites(fb, s);
    }
    return sum;
}

uint32_t k_run_tiles(k_scene_t *s, uint16_t *line, uint16_t *strip, int n)
{
    fg_tilemap_t m;
    uint32_t sum = 0;
    for (int i = 0; i < n; i++) {
        k_scene_step(s, i, &m);
        sum ^= k_tiles(s, &m, line, strip);
    }
    return sum;
}
```

- [ ] **Step 4: 运行确认通过**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File tests/integration/fastgfx.test.ps1`
Expected: `100% tests passed, 0 tests failed out of 11`

- [ ] **Step 5: Commit**

```bash
git add esp32/components/bench/kernels esp32/tests/integration/fastgfx
git commit -m "feat(bench): deterministic render workloads shared by native, host tests and guests"
```

---

### Task 5: 独占显示基准组件 + main 接入

**Files:**
- Create: `esp32/components/bench/CMakeLists.txt`
- Create: `esp32/components/bench/Kconfig`
- Create: `esp32/components/bench/include/bench.h`
- Create: `esp32/components/bench/bench_mem.c`
- Create: `esp32/components/bench/bench_display.c`
- Modify: `esp32/main/main.c`
- Modify: `esp32/main/CMakeLists.txt`

**Interfaces:**
- Consumes: Task 2（BSP 独占接口）、Task 3（strip_pipe）、Task 4（kernels）
- Produces:
  - `void bench_display_start(void);`（`CONFIG_EEBADGE_BENCH_DISPLAY=n` 时为空函数）
  - `void bench_mem_log(const char *tag);`，输出 `BENCH,mem,<tag>,int_free=..,int_largest=..,dma_free=..,dma_largest=..,psram_free=..,psram_largest=..`
  - Kconfig `CONFIG_EEBADGE_BENCH_DISPLAY`
  - 日志行（Task 7 解析）：`BENCH,start`、`BENCH,session,mode=..,strip_rows=..`、`BENCH,<raw|tiles_int|tiles_psram|surface>,mode=..,sched=..,region=..,frames=..,frame_us=..,render_us=..,step_us=..,fps_x100=..`、`BENCH,roundtrip,i=..,mode=..,begin_us=..,end_us=..`、`BENCH,touch_start,mode=..`、`BENCH,touch,mode=..,pressed=..,x=..,y=..`、`BENCH,skip,..`、`BENCH,done`

- [ ] **Step 1: 写组件**

`esp32/components/bench/CMakeLists.txt`：

```cmake
# 基准测试（仅验证用）。bench_display.c 的内容整体受 CONFIG_EEBADGE_BENCH_DISPLAY 门控；
# kernels/ 是纯 C，同时被 spike 工程与 WASM guest 使用。
idf_component_register(
    SRCS "bench_display.c" "bench_mem.c" "kernels/kernels.c"
    INCLUDE_DIRS "include" "kernels"
    REQUIRES fastgfx
    PRIV_REQUIRES bsp_eebadge strip_pipe esp_timer)
```

`esp32/components/bench/Kconfig`：

```
menu "EEBadge bench (validation only)"

    config EEBADGE_BENCH_DISPLAY
        bool "Run exclusive-display benchmarks 5 s after boot"
        default n
        help
            仅用于 app runtime 可行性验证。开启后开机 5 秒在 core 1 起基准任务，依次进出
            两种独占显示模式测推屏吞吐、瓦片渲染、往返与触摸；结果以 "BENCH," 开头逐行
            打印，跑完恢复正常 UI。量产固件必须关闭。

endmenu
```

`esp32/components/bench/include/bench.h`：

```c
/* 基准测试（仅验证用）。 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/** 启动独占显示基准任务；CONFIG_EEBADGE_BENCH_DISPLAY 关闭时是空函数。 */
void bench_display_start(void);

/** 打印一行 BENCH,mem,<tag>,...：内部 SRAM / DMA / PSRAM 的空闲量与最大连续块。 */
void bench_mem_log(const char *tag);

#ifdef __cplusplus
}
#endif
```

`esp32/components/bench/bench_mem.c`：

```c
#include "bench.h"

#include "esp_heap_caps.h"
#include "esp_log.h"

void bench_mem_log(const char *tag)
{
    ESP_LOGI("bench", "BENCH,mem,%s,int_free=%u,int_largest=%u,dma_free=%u,dma_largest=%u,psram_free=%u,psram_largest=%u",
             tag,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
}
```

`esp32/components/bench/bench_display.c`：

```c
/*
 * 独占显示模式基准（仅验证用，CONFIG_EEBADGE_BENCH_DISPLAY）。
 *
 * 开机 5 s 后在 core 1 起任务，依次测：纯推屏吞吐（全屏 / 内接正方形 / 圆形裁剪）、
 * 瓦片引擎 2x 渲染（模型 B 的宿主侧）、逻辑帧放大（模型 A 的宿主侧）、两种独占模式的
 * 往返、独占期间的触摸。结果以 "BENCH," 开头逐行打印，用 tools/bench_parse.py 汇总。
 * 测试期间设备停在 Home、不要触摸（触摸阶段除外）。
 */
#include "sdkconfig.h"
#include "bench.h"

#if CONFIG_EEBADGE_BENCH_DISPLAY

#include <stdbool.h>
#include <stdint.h>

#include "bsp_display.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "fastgfx.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "kernels.h"
#include "strip_pipe.h"

static const char *TAG = "bench";

#define WARMUP_FRAMES   10
#define MEASURE_FRAMES  120
#define INSCRIBED_SIDE  330   /* 466 圆的内接正方形约 329.5，取偶数 */

typedef enum { REGION_FULL = 0, REGION_INSCRIBED, REGION_CIRCLE } region_t;
static const char *const k_region[] = { "full", "inscribed", "circle" };

static bsp_display_exclusive_t s_ex;
static const char  *s_mode = "none";
static k_scene_t   *s_scene;
static fg_tilemap_t s_map;
static uint16_t     s_line[K_LW];
static uint16_t    *s_surface;       /* K_LW*K_LW 小端 RGB565，PSRAM：模拟 guest 帧缓冲 */
static uint16_t     s_raw_color;
static int          s_frame;

static const char *mode_name(bsp_display_excl_mode_t m)
{
    return m == BSP_DISPLAY_EXCL_PAUSE_LVGL ? "pause" : "keep";
}

static bool scene_alloc(uint32_t caps, const char *tag)
{
    heap_caps_free(s_scene);
    s_scene = heap_caps_malloc(sizeof(k_scene_t), caps);
    if (!s_scene) {
        ESP_LOGW(TAG, "BENCH,skip,scene_%s,no_mem", tag);
        return false;
    }
    k_scene_init(s_scene);
    k_scene_step(s_scene, s_frame, &s_map);
    return true;
}

/* ---- 条带填充回调（在调用 strip_pipe_frame 的任务里执行，计入 render_us） ---- */
static void fill_raw(int x0, int y0, int w, int h, uint16_t *buf, void *ctx)
{
    (void)x0; (void)y0; (void)ctx;
    const int n = w * h;
    for (int i = 0; i < n; i++) {
        buf[i] = s_raw_color;
    }
}

static void fill_tiles(int x0, int y0, int w, int h, uint16_t *buf, void *ctx)
{
    (void)x0; (void)w; (void)ctx;   /* 只用于 REGION_FULL：x0 = 0，w = 466 */
    fg_render_strip_2x(&s_map, s_scene->spr, K_NSPR, K_LW, y0 / 2, h / 2, s_line, buf);
}

static void fill_surface(int x0, int y0, int w, int h, uint16_t *buf, void *ctx)
{
    (void)x0; (void)w; (void)ctx;
    fg_upscale2x_swap(s_surface, K_LW, y0 / 2, h / 2, buf);
}

/* ---- 每帧的场景推进（计入 step_us，不计入 render_us） ---- */
static void step_raw(void)     { s_raw_color = (s_frame & 1) ? fg_be565(0xF800) : fg_be565(0x001F); }
static void step_tiles(void)   { k_scene_step(s_scene, s_frame, &s_map); }
static void step_surface(void) { (void)k_pattern(s_surface, s_frame); }

static void run(const char *name, bool pipelined, region_t region, void (*step)(void), sp_fill_fn fill)
{
    int x0 = 0, y0 = 0, x1 = s_ex.width, y1 = s_ex.height;
    if (region == REGION_INSCRIBED) {
        x0 = y0 = (s_ex.width - INSCRIBED_SIDE) / 2;
        x1 = y1 = x0 + INSCRIBED_SIDE;
    }
    const bool circle = (region == REGION_CIRCLE);
    for (int i = 0; i < WARMUP_FRAMES; i++, s_frame++) {
        step();
        ESP_ERROR_CHECK(strip_pipe_frame(y0, y1, x0, x1, circle, pipelined, fill, NULL, NULL));
    }
    int64_t render_us = 0, step_us = 0;
    const int64_t t0 = esp_timer_get_time();
    for (int i = 0; i < MEASURE_FRAMES; i++, s_frame++) {
        const int64_t s0 = esp_timer_get_time();
        step();
        step_us += esp_timer_get_time() - s0;
        ESP_ERROR_CHECK(strip_pipe_frame(y0, y1, x0, x1, circle, pipelined, fill, NULL, &render_us));
    }
    const int64_t total = esp_timer_get_time() - t0;
    ESP_LOGI(TAG, "BENCH,%s,mode=%s,sched=%s,region=%s,frames=%d,frame_us=%lld,render_us=%lld,step_us=%lld,fps_x100=%lld",
             name, s_mode, pipelined ? "pipe" : "serial", k_region[region], MEASURE_FRAMES,
             (long long)(total / MEASURE_FRAMES), (long long)(render_us / MEASURE_FRAMES),
             (long long)(step_us / MEASURE_FRAMES), (long long)(MEASURE_FRAMES * 100000000LL / total));
}

static bool session_begin(bsp_display_excl_mode_t mode)
{
    const esp_err_t err = bsp_display_exclusive_begin(mode, &s_ex);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "BENCH,skip,begin_%s,%s", mode_name(mode), esp_err_to_name(err));
        return false;
    }
    ESP_ERROR_CHECK(strip_pipe_start(&s_ex));
    s_mode = mode_name(mode);
    ESP_LOGI(TAG, "BENCH,session,mode=%s,strip_rows=%u", s_mode, s_ex.strip_rows);
    bench_mem_log(mode == BSP_DISPLAY_EXCL_KEEP_LVGL ? "excl_keep" : "excl_pause");
    return true;
}

static void session_end(void)
{
    strip_pipe_stop();
    ESP_ERROR_CHECK(bsp_display_exclusive_end());
    s_mode = "none";
}

static void bench_roundtrip(void)
{
    bench_mem_log("roundtrip_before");
    for (int i = 0; i < 20; i++) {
        const bsp_display_excl_mode_t mode = (i & 1) ? BSP_DISPLAY_EXCL_PAUSE_LVGL : BSP_DISPLAY_EXCL_KEEP_LVGL;
        int64_t t0 = esp_timer_get_time();
        if (!session_begin(mode)) {
            return;
        }
        const int64_t begin_us = esp_timer_get_time() - t0;
        for (int f = 0; f < 10; f++, s_frame++) {
            step_tiles();
            ESP_ERROR_CHECK(strip_pipe_frame(0, s_ex.height, 0, s_ex.width, false, true, fill_tiles, NULL, NULL));
        }
        t0 = esp_timer_get_time();
        session_end();
        const int64_t end_us = esp_timer_get_time() - t0;
        ESP_LOGI(TAG, "BENCH,roundtrip,i=%d,mode=%s,begin_us=%lld,end_us=%lld",
                 i, mode_name(mode), (long long)begin_us, (long long)end_us);
        vTaskDelay(pdMS_TO_TICKS(300));   /* 让 LVGL 完成全屏重绘，人工确认 UI 恢复 */
    }
    bench_mem_log("roundtrip_after");
}

static void bench_touch(bsp_display_excl_mode_t mode, int seconds)
{
    if (!session_begin(mode)) {
        return;
    }
    ESP_LOGI(TAG, "BENCH,touch_start,mode=%s,seconds=%d", s_mode, seconds);
    const int64_t end = esp_timer_get_time() + (int64_t)seconds * 1000000;
    int64_t next_log = 0;
    while (esp_timer_get_time() < end) {
        bsp_touch_point_t tp = { 0 };
        if (bsp_touch_read(&tp) == ESP_OK && tp.pressed) {
            s_scene->spr[0].x = (int16_t)(tp.x / 2 - FG_TILE_SIZE / 2);
            s_scene->spr[0].y = (int16_t)(tp.y / 2 - FG_TILE_SIZE / 2);
        }
        s_map.scroll_x = s_frame++;
        ESP_ERROR_CHECK(strip_pipe_frame(0, s_ex.height, 0, s_ex.width, false, true, fill_tiles, NULL, NULL));
        const int64_t now = esp_timer_get_time();
        if (now >= next_log) {
            ESP_LOGI(TAG, "BENCH,touch,mode=%s,pressed=%d,x=%u,y=%u", s_mode, tp.pressed, tp.x, tp.y);
            next_log = now + 500000;
        }
    }
    session_end();
}

static void bench_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(5000));
    ESP_LOGI(TAG, "BENCH,start");
    bench_mem_log("boot_idle");
    s_surface = heap_caps_malloc(K_LW * K_LW * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    if (!s_surface) {
        ESP_LOGE(TAG, "BENCH,abort,surface_no_mem");
        vTaskDelete(NULL);
    }

    /* 第 1 段：KEEP（LVGL 照常跑、只是不出图；条带由 BSP 另外分配） */
    if (session_begin(BSP_DISPLAY_EXCL_KEEP_LVGL)) {
        run("raw", false, REGION_FULL, step_raw, fill_raw);
        run("raw", true, REGION_FULL, step_raw, fill_raw);
        run("raw", true, REGION_INSCRIBED, step_raw, fill_raw);
        run("raw", true, REGION_CIRCLE, step_raw, fill_raw);
        if (scene_alloc(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, "int")) {
            run("tiles_int", false, REGION_FULL, step_tiles, fill_tiles);
            run("tiles_int", true, REGION_FULL, step_tiles, fill_tiles);
        }
        run("surface", true, REGION_FULL, step_surface, fill_surface);
        session_end();
    }
    vTaskDelay(pdMS_TO_TICKS(1000));

    /* 第 2 段：PAUSE（LVGL 停、借用它的 draw buffer） */
    if (session_begin(BSP_DISPLAY_EXCL_PAUSE_LVGL)) {
        run("raw", true, REGION_FULL, step_raw, fill_raw);
        if (scene_alloc(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, "int")) {
            run("tiles_int", true, REGION_FULL, step_tiles, fill_tiles);
        }
        if (scene_alloc(MALLOC_CAP_SPIRAM, "psram")) {
            run("tiles_psram", true, REGION_FULL, step_tiles, fill_tiles);
        }
        run("surface", true, REGION_FULL, step_surface, fill_surface);
        session_end();
    }
    vTaskDelay(pdMS_TO_TICKS(1000));

    /* 第 3 段：往返与触摸（场景放 PSRAM，保证两种模式都分得到） */
    if (scene_alloc(MALLOC_CAP_SPIRAM, "psram")) {
        bench_roundtrip();
        bench_touch(BSP_DISPLAY_EXCL_PAUSE_LVGL, 10);
        bench_touch(BSP_DISPLAY_EXCL_KEEP_LVGL, 10);
    }
    heap_caps_free(s_scene);
    s_scene = NULL;
    heap_caps_free(s_surface);
    s_surface = NULL;
    bench_mem_log("done");
    ESP_LOGI(TAG, "BENCH,done");
    vTaskDelete(NULL);
}

void bench_display_start(void)
{
    /* core 1：与推屏任务（core 0）分开，接近未来 guest 任务的位置。 */
    xTaskCreatePinnedToCore(bench_task, "bench", 6144, NULL, 4, NULL, 1);
}

#else

void bench_display_start(void) {}

#endif /* CONFIG_EEBADGE_BENCH_DISPLAY */
```

- [ ] **Step 2: 接入 main**

`esp32/main/CMakeLists.txt` 的 `REQUIRES` 行改为：

```cmake
    REQUIRES bsp_eebadge ui app app_bridge svc asset_store bench)
```

`esp32/main/main.c`：在 `#include "asset_store.h"` 之后加 `#include "bench.h"`；在函数末尾 `app_start();` 之后加：

```c

    /* 7. 仅验证用：CONFIG_EEBADGE_BENCH_DISPLAY 打开时 5 s 后跑独占显示基准；关闭时是空函数。 */
    bench_display_start();
```

- [ ] **Step 3: 默认配置编译（基准关闭）**

Run: `idf.py build`
Expected: 构建成功；`sdkconfig` 中出现 `# CONFIG_EEBADGE_BENCH_DISPLAY is not set`（Run: `Select-String -Path sdkconfig -Pattern 'EEBADGE_BENCH_DISPLAY'`）。

- [ ] **Step 4: 开启基准编译**

Run:
```powershell
(Get-Content sdkconfig) -replace '^# CONFIG_EEBADGE_BENCH_DISPLAY is not set$','CONFIG_EEBADGE_BENCH_DISPLAY=y' | Set-Content sdkconfig
idf.py build
```
Expected: 构建成功。然后还原（本任务不烧录，Task 7 再开）：
```powershell
(Get-Content sdkconfig) -replace '^CONFIG_EEBADGE_BENCH_DISPLAY=y$','# CONFIG_EEBADGE_BENCH_DISPLAY is not set' | Set-Content sdkconfig
```
（`sdkconfig` 在 .gitignore 中，不会被提交。）

- [ ] **Step 5: 主机回归不受影响**

Run: `cmd /c tools\ui_tests\run.cmd`
Expected: 与改动前相同，全部通过（UI 未改动；此步确认公共头变更未破坏主机测试构建）。

- [ ] **Step 6: Commit**

```bash
git add esp32/components/bench esp32/main/main.c esp32/main/CMakeLists.txt
git commit -m "feat(bench): Kconfig-gated exclusive display benchmark (off by default)"
```

---

### Task 6: BENCH 日志汇总工具（TDD）

**Files:**
- Create: `esp32/tools/tests/test_bench_parse.py`
- Create: `esp32/tools/bench_parse.py`

**Interfaces:**
- Produces: `bench_parse.parse_line(line: str) -> OrderedDict | None`、`bench_parse.to_markdown(records: list) -> str`；CLI `python tools/bench_parse.py <log> [...]` 输出按 name 分组的 markdown 表

- [ ] **Step 1: 写失败的测试**

`esp32/tools/tests/test_bench_parse.py`：

```python
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))
import bench_parse  # noqa: E402


class ParseLineTest(unittest.TestCase):
    def test_parses_prefixed_colored_line(self):
        r = bench_parse.parse_line("\x1b[0;32mI (5123) bench: BENCH,raw,mode=keep,fps_x100=3120\x1b[0m\n")
        self.assertEqual(r["name"], "raw")
        self.assertEqual(r["mode"], "keep")
        self.assertEqual(r["fps_x100"], "3120")

    def test_positional_tag(self):
        r = bench_parse.parse_line("I (1) bench: BENCH,mem,boot_idle,int_free=1000")
        self.assertEqual(r["tag"], "boot_idle")
        self.assertEqual(r["int_free"], "1000")

    def test_ignores_other_lines(self):
        self.assertIsNone(bench_parse.parse_line("I (1) main: reset reason: 1"))


class MarkdownTest(unittest.TestCase):
    def test_groups_by_name_and_unions_columns(self):
        md = bench_parse.to_markdown([
            bench_parse.parse_line("BENCH,raw,a=1"),
            bench_parse.parse_line("BENCH,raw,a=2,b=3"),
        ])
        self.assertIn("### raw", md)
        self.assertIn("| a | b |", md)
        self.assertIn("| 1 |  |", md)
        self.assertIn("| 2 | 3 |", md)


if __name__ == "__main__":
    unittest.main()
```

- [ ] **Step 2: 运行确认失败**

Run: `python -m unittest discover -s tools/tests -v`
Expected: FAIL，`ModuleNotFoundError: No module named 'bench_parse'`

- [ ] **Step 3: 实现**

`esp32/tools/bench_parse.py`：

```python
#!/usr/bin/env python3
"""把串口日志里的 BENCH 行汇总成 markdown 表。

用法：python tools/bench_parse.py <log.txt> [...]
行格式：...BENCH,<name>,k=v,k=v...（前面的 ESP 日志前缀与 ANSI 颜色码会被忽略）。
不含 '=' 的字段按位置记为 tag（例如 BENCH,mem,<tag>,...）。
"""
import re
import sys
from collections import OrderedDict

_ANSI = re.compile(r"\x1b\[[0-9;]*m")


def parse_line(line):
    line = _ANSI.sub("", line)
    i = line.find("BENCH,")
    if i < 0:
        return None
    parts = line[i:].strip().split(",")
    rec = OrderedDict(name=parts[1] if len(parts) > 1 else "")
    for p in parts[2:]:
        if "=" in p:
            k, v = p.split("=", 1)
            rec[k] = v
        elif p:
            rec["tag"] = p
    return rec


def to_markdown(records):
    groups = OrderedDict()
    for r in records:
        groups.setdefault(r["name"], []).append(r)
    out = []
    for name, rows in groups.items():
        keys = []
        for r in rows:
            for k in r:
                if k != "name" and k not in keys:
                    keys.append(k)
        out.append(f"### {name}\n")
        if keys:
            out.append("| " + " | ".join(keys) + " |")
            out.append("|" + "---|" * len(keys))
            for r in rows:
                out.append("| " + " | ".join(r.get(k, "") for k in keys) + " |")
        out.append("")
    return "\n".join(out)


def main(argv):
    records = []
    for path in argv[1:]:
        with open(path, encoding="utf-8", errors="replace") as f:
            for line in f:
                r = parse_line(line)
                if r:
                    records.append(r)
    print(to_markdown(records))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
```

- [ ] **Step 4: 运行确认通过**

Run: `python -m unittest discover -s tools/tests -v`
Expected: `Ran 4 tests ... OK`

- [ ] **Step 5: Commit**

```bash
git add esp32/tools/bench_parse.py esp32/tools/tests/test_bench_parse.py
git commit -m "feat(tools): summarize BENCH log lines into markdown tables"
```

---

### Task 7: 上板跑显示基准并记录（G1）

**Files:**
- Create: `esp32/docs/reports/2026-10-app-runtime-spikes.md`（报告骨架 + Part A 结果）

**Interfaces:**
- Consumes: Task 5 固件、Task 6 工具
- Produces: 报告第 1 节与 G1a–G1e 结论

- [ ] **Step 1: 准备配置**

确认 LVGL 系统监视关闭（否则 KEEP 模式下 LVGL 会持续重绘统计标签，污染数据）：
Run: `Select-String -Path sdkconfig -Pattern 'CONFIG_LV_USE_SYSMON'`
Expected: `# CONFIG_LV_USE_SYSMON is not set`。若为 `=y`，按 README「关闭底部 LVGL 性能栏」临时关闭，并在报告环境表注明。

开启基准并构建：
```powershell
(Get-Content sdkconfig) -replace '^# CONFIG_EEBADGE_BENCH_DISPLAY is not set$','CONFIG_EEBADGE_BENCH_DISPLAY=y' | Set-Content sdkconfig
idf.py build
```

- [ ] **Step 2: 烧录 【需人工】**

Run: `idf.py -p <PORT> flash`
Expected: 烧录成功。设备开机后停在 Home，不要触摸。

- [ ] **Step 3: 采集日志 【需人工】**

Run: `powershell -NoProfile -File tools/serial_capture.ps1 -Port <PORT> -Seconds 180 > build/bench_display.log`

采集期间人工观察并记录：
1. 各 `raw` 测试：屏幕在红蓝间闪烁；`inscribed` 只有中间方块在闪；`circle` 为圆形区域闪烁。
2. `tiles_*`：出现横向滚动的瓦片与圆形精灵，**无错行、无撕裂成条状错位、无花屏**。
3. `surface`：彩色渐变斜纹滚动。
4. `roundtrip`：每次结束后 UI（Home）完整恢复，共 20 次。
5. 日志出现 `BENCH,touch_start,mode=pause` 后 10 秒内，手指在屏上拖动，0 号圆形精灵跟随手指；`mode=keep` 再做一次。
6. 最后出现 `BENCH,done`，UI 正常可操作。

- [ ] **Step 4: 汇总**

Run: `python tools/bench_parse.py build/bench_display.log > build/bench_display.md`
Expected: `build/bench_display.md` 含 `### mem`、`### raw`、`### tiles_int`、`### surface`、`### roundtrip`、`### touch` 等分组。

故障对照（出现即停下记录到报告，不要自行改设计）：

| 现象 | 可能原因 | 处理 |
|---|---|---|
| 日志停在 `BENCH,session` 之后不再输出 | 传输完成中断未唤醒等待者 | 记录，G1b 不通过，上报 |
| `BENCH,skip,begin_keep,ESP_ERR_NO_MEM` | 内部 SRAM 不够两块条带 | 这是有效结论：记为 G1b「KEEP 不可用」，PAUSE 继续 |
| `BENCH,skip,scene_int,no_mem` | 内部 SRAM 放不下 34 KB 场景 | 有效结论，记录；以 `tiles_psram` 判 G1a |
| 画面条带错位/颜色错 | 对齐或字节序 | 记录现象与测试名，上报 |
| panic（LoadStoreAlignment 等） | 缓冲对齐 | 记录 backtrace，上报 |

- [ ] **Step 5: 创建报告并填写 Part A**

`esp32/docs/reports/2026-10-app-runtime-spikes.md`：

```markdown
# EEBadge App Runtime 可行性验证报告

> 计划：docs/superpowers/plans/2026-09-29-app-runtime-verification-spikes.md
> 固件提交：（填 `git rev-parse --short HEAD` 的输出）
> 测试日期：（YYYY-MM-DD） 测试人：（姓名）

## 0. 环境

| 项 | 值 |
|---|---|
| ESP-IDF | 6.1.0 |
| 板型 | eebadge_v1（ESP32-S3R8，CO5300 466x466 QSPI 80 MHz，CST820） |
| CONFIG_LV_USE_SYSMON | （关/开） |
| 测试时停留页面 | Home |

## 1. 显示通路（Part A）

### 1.1 内存（`### mem` 表原样粘贴）

### 1.2 吞吐

| 测试 | mode | sched | region | fps（fps_x100/100） | frame_us | render_us | step_us |
|---|---|---|---|---|---|---|---|

（逐行填写 `raw`、`tiles_int`、`tiles_psram`、`surface` 的全部结果）

推导：
- 纯传输上限 = `raw serial full` 的 fps；
- pipe 相对 serial 的提升 = …；
- 圆形裁剪相对全屏的传输节省 = 1 − fps(full)/fps(circle) = …；
- 瓦片引擎每帧渲染 = `tiles_* render_us`，占帧时间比例 = …。

### 1.3 往返与触摸

- 20 次往返：UI 恢复（是/否，失败的 i）；begin_us / end_us 范围：…
- `roundtrip_before` → `roundtrip_after`：int_free 差 … B，psram_free 差 … B
- 触摸：pause（跟手/不跟手）、keep（跟手/不跟手）

### 1.4 Gate 结论

| Gate | 结论 | 依据 |
|---|---|---|
| G1a | | |
| G1b | | |
| G1c | | |
| G1d | | |
| G1e | | |

## 2. WAMR（Part B）

（Task 10、11 填写）

## 3. ABI 端到端（Part C）

（Task 13 填写）

## 4. 决策与后续

（Task 14 填写）
```

把 `build/bench_display.md` 的数据与人工观察填进第 0、1 节。

- [ ] **Step 6: 恢复生产固件 【需人工】**

```powershell
(Get-Content sdkconfig) -replace '^CONFIG_EEBADGE_BENCH_DISPLAY=y$','# CONFIG_EEBADGE_BENCH_DISPLAY is not set' | Set-Content sdkconfig
idf.py build
idf.py -p <PORT> flash
```
Expected: 设备回到正常固件，开机 5 秒后不再出现 `BENCH,start`。

- [ ] **Step 7: Commit**

```bash
git add esp32/docs/reports/2026-10-app-runtime-spikes.md
git commit -m "docs(report): exclusive display benchmark results (Part A)"
```

---

## Part B：WAMR spike 工程

### Task 8: guest 工具链（WSL2，可与 Part A 并行）

**Files:**
- Create: `esp32/tests/spikes/wasm_host/TOOLCHAIN.md`

**Interfaces:**
- Produces:
  - WSL 内的环境文件 `~/.guest-toolchain.env`，定义 `WAMR_TAG`（选定的上游 WAMR 正式 tag）、`XTENSA_WAMRC`（从该 tag 构建的 wamrc 完整路径）、`WASI_SDK_PATH`（WASI SDK 33 Linux 版根目录）。`guest/build.sh`（Task 9）会 source 这个文件。
  - `TOOLCHAIN.md` 记录 tag 与 SHA-256。**Task 9 的 submodule 必须 checkout 同一个 `WAMR_TAG`。**

- [ ] **Step 1: 准备 WSL2 【需人工，首次可能要重启】**

PowerShell：
```powershell
wsl --status
wsl -l -v
```
若没有 Ubuntu 发行版：`wsl --install -d Ubuntu-24.04`，按提示重启并设置用户名。然后在 WSL 中：
```bash
sudo apt update
sudo apt install -y build-essential cmake ninja-build python3 git curl ccache
```
Expected: `cmake --version` ≥ 3.20，`python3 --version` ≥ 3.10。

- [ ] **Step 2: 选定上游 WAMR 正式版本**

```bash
git clone https://github.com/bytecodealliance/wasm-micro-runtime.git ~/wamr
cd ~/wamr
git tag -l 'WAMR-2.*' --sort=-v:refname | head -3
WAMR_TAG=$(git tag -l 'WAMR-2.*' --sort=-v:refname | head -1)
git checkout "$WAMR_TAG"
echo "export WAMR_TAG=$WAMR_TAG" > ~/.guest-toolchain.env
cat ~/.guest-toolchain.env
```
Expected: 打印最新的 `WAMR-2.x.y`，`git checkout` 成功。

- [ ] **Step 3: 构建 Xtensa LLVM 与 wamrc（约 1–3 小时，需约 20 GB 磁盘）**

```bash
cd ~/wamr
python3 build-scripts/build_llvm.py --help | head -30   # 确认 --platform 的可选值里有 xtensa
python3 build-scripts/build_llvm.py --platform xtensa
cmake -S wamr-compiler -B wamr-compiler/build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DWAMR_BUILD_WITH_CUSTOM_LLVM=1 -DLLVM_DIR=$HOME/wamr/core/deps/llvm/build/lib/cmake/llvm
cmake --build wamr-compiler/build
./wamr-compiler/build/wamrc --version
echo "export XTENSA_WAMRC=$HOME/wamr/wamr-compiler/build/wamrc" >> ~/.guest-toolchain.env
```
Expected: `wamrc --version` 输出版本号。若 `build_llvm.py` 的帮助显示 xtensa 平台还需要 `--arch`，按帮助补上（例如 `--arch Xtensa`）后重跑。

- [ ] **Step 4: 安装 WASI SDK 33（Linux 版）**

```bash
cd ~
curl -LO https://github.com/WebAssembly/wasi-sdk/releases/download/wasi-sdk-33/wasi-sdk-33.0-x86_64-linux.tar.gz
tar -xzf wasi-sdk-33.0-x86_64-linux.tar.gz
echo "export WASI_SDK_PATH=$HOME/wasi-sdk-33.0-x86_64-linux" >> ~/.guest-toolchain.env
. ~/.guest-toolchain.env
"$WASI_SDK_PATH/bin/clang" --version
```
Expected: 输出含 `clang version`。若下载文件名不同，到 `https://github.com/WebAssembly/wasi-sdk/releases/tag/wasi-sdk-33` 取 `x86_64-linux` 的 tar.gz，并相应修改 `WASI_SDK_PATH`。

- [ ] **Step 5: 冒烟验证**

```bash
. ~/.guest-toolchain.env
mkdir -p /tmp/wamrc-smoke && cd /tmp/wamrc-smoke
echo '__attribute__((export_name("f"))) int f(int x) { return x * 2; }' > a.c
"$WASI_SDK_PATH/bin/clang" --target=wasm32-wasip1 -O2 -nostdlib -Wl,--no-entry -o a.wasm a.c
"$XTENSA_WAMRC" --target=xtensa --cpu=esp32s3 --opt-level=3 --size-level=0 --bounds-checks=1 \
    --disable-simd --disable-ref-types -o a.aot a.wasm
ls -l a.aot
```
Expected: 生成 `a.aot`，长度大于 0；wamrc 无 `unknown target` / `unknown option` 报错。

- [ ] **Step 6: 记录**

`esp32/tests/spikes/wasm_host/TOOLCHAIN.md`：

```markdown
# wasm_host spike 工具链

guest 工具链全部在 WSL2 中，环境变量写在 `~/.guest-toolchain.env`，由 `guest/build.sh` 读取。

| 项 | 值 |
|---|---|
| WAMR 上游 tag | （`echo $WAMR_TAG`） |
| WAMR tag 对应 commit | （`git -C ~/wamr rev-parse HEAD`） |
| wamrc SHA-256 | （`sha256sum $XTENSA_WAMRC`） |
| wamrc --version | … |
| WASI SDK | 33（`$WASI_SDK_PATH/bin/clang --version` 首行） |

固件侧 `third_party/wasm-micro-runtime` 必须 checkout 同一个 tag：wamrc 产出的 AOT 格式版本与运行时一一对应。
```

- [ ] **Step 7: Commit**

```bash
git add esp32/tests/spikes/wasm_host/TOOLCHAIN.md
git commit -m "docs(spike): record guest toolchain versions"
```

---

### Task 9: spike 工程骨架 + hello（G2a）

**Files:**
- Create（submodule）: `esp32/third_party/wasm-micro-runtime`（上游官方仓库，checkout Task 8 选定的 tag，不修改）
- Create: `esp32/tests/spikes/wasm_host/CMakeLists.txt`
- Create: `esp32/tests/spikes/wasm_host/sdkconfig.defaults.spike`
- Create: `esp32/tests/spikes/wasm_host/wamr_port/wamr_esp32s3_memmap.c`
- Create（仅当编译报错时）: `esp32/tests/spikes/wasm_host/wamr_port/wamr_build_compat.h`
- Create: `esp32/tests/spikes/wasm_host/partitions/partitions_16mb.csv`（从生产复制，字节一致）
- Create: `esp32/tests/spikes/wasm_host/.gitignore`
- Create: `esp32/tests/spikes/wasm_host/main/CMakeLists.txt`
- Create: `esp32/tests/spikes/wasm_host/main/idf_component.yml`
- Create: `esp32/tests/spikes/wasm_host/main/spike_main.c`
- Create: `esp32/tests/spikes/wasm_host/main/stages.h`
- Create: `esp32/tests/spikes/wasm_host/main/wamr_host.h`、`wamr_host.c`
- Create: `esp32/tests/spikes/wasm_host/main/abi_host.h`、`abi_host.c`（最小版，Task 12 替换）
- Create: `esp32/tests/spikes/wasm_host/main/stage_hello.c`
- Create: `esp32/tests/spikes/wasm_host/guest/include/eeb_abi_types.h`
- Create: `esp32/tests/spikes/wasm_host/guest/include/eeb_abi.h`
- Create: `esp32/tests/spikes/wasm_host/guest/include/guest_util.h`
- Create: `esp32/tests/spikes/wasm_host/guest/mini_libc.c`
- Create: `esp32/tests/spikes/wasm_host/guest/imports.txt`
- Create: `esp32/tests/spikes/wasm_host/guest/hello.c`
- Create: `esp32/tests/spikes/wasm_host/guest/build.sh`

**Interfaces:**
- Consumes: Task 8 的 `~/.guest-toolchain.env`（`WAMR_TAG`、`WASI_SDK_PATH`、`XTENSA_WAMRC`）；Part A 的组件 `bsp_eebadge`、`fastgfx`、`strip_pipe`、`bench`（`bench_mem_log`）
- Produces:
  - `bool wh_runtime_init(void);`
  - `bool wh_guest_load(wh_guest_t *g, const char *name, const uint8_t *aot, size_t len);`
  - `bool wh_guest_call(wh_guest_t *g, const char *fn, uint32_t argc, uint32_t *argv);`
  - `void wh_guest_unload(wh_guest_t *g);`
  - 宏 `WH_EMBED(name)`、`WH_EMBED_PTR(name)`、`WH_EMBED_LEN(name)`
  - `bool abi_host_register(void);`
  - `void stage_hello(void); void stage_kernels(void); void stage_faults(void); void stage_demos(void); void stage_spin(void);`
  - guest 头：`eeb_abi_types.h`（`EEB_ABI_VERSION`、`EEB_CANVAS_W/H`、`eeb_event_t`、`eeb_tile_frame_t`）、`eeb_abi.h`（7 个 import）
  - 日志：`BENCH,wasm_load,name=..,bytes=..,load_us=..`、`BENCH,hello,ok=..,ret=..`

- [ ] **Step 1: 引入上游 WAMR submodule 并核对平台层现状**

在 git 根执行（`WAMR-2.x.y` 换成 `TOOLCHAIN.md` 里记录的 tag）：
```bash
cd D:/projects/GitProjects/EEBadge
git submodule add https://github.com/bytecodealliance/wasm-micro-runtime.git esp32/third_party/wasm-micro-runtime
git -C esp32/third_party/wasm-micro-runtime checkout WAMR-2.x.y
git -C esp32/third_party/wasm-micro-runtime describe --tags
```
Expected: 输出与 Task 8 相同的 tag。

核对上游平台层（结果写进 `TOOLCHAIN.md` 新增的「上游平台层现状」一行）：
```powershell
Select-String -Path esp32/third_party/wasm-micro-runtime/core/shared/platform/esp-idf/shared_platform.cmake -Pattern 'SPIRAM'
Select-String -Path esp32/third_party/wasm-micro-runtime/core/shared/platform/esp-idf/espidf_memmap.c -Pattern 'MEM_DUAL_BUS_OFFSET'
Select-String -Path esp32/third_party/wasm-micro-runtime/core/shared/platform/include/*.h -Pattern 'os_get_dbus_mirror|os_icache_flush|os_dcache_flush'
Select-String -Path esp32/third_party/wasm-micro-runtime/core/iwasm/aot/aot_loader.c -Pattern 'os_get_dbus_mirror|os_icache_flush'
```
Expected（截至 2026-09 的上游 main）：`shared_platform.cmake` 以 `CONFIG_ESP32S3_SPIRAM_SUPPORT` 为条件；`MEM_DUAL_BUS_OFFSET` 定义为 `(SOC_IROM_LOW - SOC_IROM_HIGH)`；平台头声明了这三个函数；加载器调用 `os_get_dbus_mirror` 与 `os_icache_flush`。若所选 tag 已改为以 `CONFIG_SPIRAM` 为条件、偏移为 `SOC_IROM_LOW - SOC_DROM_LOW`，spike 仍使用下面自己的实现以保持确定性，并在报告中注明上游已修复。

- [ ] **Step 2: 自己编写的 ESP32-S3 可执行内存适配**

`esp32/tests/spikes/wasm_host/wamr_port/wamr_esp32s3_memmap.c`：

```c
/*
 * WAMR 平台层：ESP32-S3 的 mmap / 可执行内存实现。由 spike 工程的 CMake 在编译 WAMR 库时
 * 换掉上游 core/shared/platform/esp-idf/espidf_memmap.c，不修改 submodule。
 *
 * 为什么需要：AOT 代码动辄几百 KB，内部 SRAM 放不下，必须放 PSRAM。S3 的外部存储经同一套
 * MMU 页表同时映射到数据总线（DBUS，起于 SOC_DROM_LOW）与指令总线（IBUS，起于
 * SOC_IROM_LOW），同一物理页在两条总线上的虚拟地址相差固定偏移。数据只能经 DBUS 写，
 * 指令只能经 IBUS 取，所以：
 *   - 可执行分配从 PSRAM 取、经 DBUS 地址清零，返回给 WAMR 的是 IBUS 地址；
 *   - 加载器经 os_get_dbus_mirror() 拿到 DBUS 地址写入代码与重定位；
 *   - 写完后 os_icache_flush() 把该范围的 D-cache 写回 PSRAM，并失效 I-cache 的旧内容。
 * 非可执行分配（线性内存、模块表）走普通堆，大块由 IDF 的 malloc 策略放 PSRAM。
 *
 * 依赖 WASM_MEM_DUAL_BUS_MIRROR=1（CMake 对 WAMR 库定义），否则加载器不会走镜像写入路径。
 */
#include <string.h>

#include "platform_api_vmcore.h"
#include "platform_api_extension.h"

#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "sdkconfig.h"
#include "soc/soc.h"

#if !CONFIG_IDF_TARGET_ESP32S3 || !CONFIG_SPIRAM
#error "wamr_esp32s3_memmap.c targets ESP32-S3 with PSRAM enabled"
#endif

#define DBUS_TO_IBUS  ((uintptr_t)SOC_IROM_LOW - (uintptr_t)SOC_DROM_LOW)
#define CACHE_ALIGN   64   /* 不小于本工程配置的 D-cache 行（64 B）与 I-cache 行 */

static const char *TAG = "wamr_port";

static bool in_ibus(const void *p)
{
    const uintptr_t a = (uintptr_t)p;
    return a >= SOC_IROM_LOW && a < SOC_IROM_HIGH;
}

/* 8 字节对齐并清零；原始指针保存在返回地址前一个字。 */
static void *alloc_zeroed_aligned8(size_t size, uint32_t caps)
{
    uint8_t *origin = heap_caps_malloc(size + sizeof(void *) + 7, caps);
    if (origin == NULL) {
        return NULL;
    }
    const uintptr_t p = ((uintptr_t)origin + sizeof(void *) + 7) & ~(uintptr_t)7;
    ((void **)p)[-1] = origin;
    memset((void *)p, 0, size);
    return (void *)p;
}

void *os_mmap(void *hint, size_t size, int prot, int flags, os_file_handle file)
{
    (void)hint;
    (void)flags;
    (void)file;
    if (prot & MMAP_PROT_EXEC) {
        void *dbus = alloc_zeroed_aligned8(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        return dbus ? (void *)((uintptr_t)dbus + DBUS_TO_IBUS) : NULL;
    }
    return alloc_zeroed_aligned8(size, MALLOC_CAP_8BIT);
}

void *os_mremap(void *old_addr, size_t old_size, size_t new_size)
{
    return os_mremap_slow(old_addr, old_size, new_size);
}

void os_munmap(void *addr, size_t size)
{
    (void)size;
    if (addr == NULL) {
        return;
    }
    if (in_ibus(addr)) {
        addr = (void *)((uintptr_t)addr - DBUS_TO_IBUS);
    }
    heap_caps_free(((void **)addr)[-1]);
}

int os_mprotect(void *addr, size_t size, int prot)
{
    (void)addr;
    (void)size;
    (void)prot;
    return 0;   /* 没有可改的页权限位：可执行与否由地址落在 IBUS 映射决定 */
}

void *os_get_dbus_mirror(void *ibus)
{
    return in_ibus(ibus) ? (void *)((uintptr_t)ibus - DBUS_TO_IBUS) : ibus;
}

void os_dcache_flush(void)
{
    /* 加载器写完代码后会以代码段范围调用 os_icache_flush()，按范围的同步在那里完成。 */
}

void os_icache_flush(void *start, size_t len)
{
    if (start == NULL || len == 0 || !in_ibus(start)) {
        return;
    }
    const uintptr_t a = (uintptr_t)start & ~(uintptr_t)(CACHE_ALIGN - 1);
    const uintptr_t b = ((uintptr_t)start + len + CACHE_ALIGN - 1) & ~(uintptr_t)(CACHE_ALIGN - 1);
    /* 先把经 DBUS 写入的数据写回 PSRAM，再失效该范围的 I-cache，下次取指读到新代码。 */
    esp_err_t err = esp_cache_msync(os_get_dbus_mirror((void *)a), b - a,
                                    ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
    if (err == ESP_OK) {
        err = esp_cache_msync((void *)a, b - a, ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_TYPE_INST);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "cache sync failed for %p+%u: %s", start, (unsigned)len, esp_err_to_name(err));
    }
}
```

> 执行者注意：S3 的两个核共用同一组 L1 cache，这里不做跨核操作。若 Step 8 出现偶发的 `IllegalInstruction` / `InstructionFetchError`，把 backtrace 与 `cache sync failed` 日志记入报告再上报，不要自行改成整片 cache 写回。

- [ ] **Step 3: 工程文件**

`esp32/tests/spikes/wasm_host/CMakeLists.txt`：

```cmake
# WAMR on EEBadge 可行性验证工程。复用生产组件与生产 sdkconfig.defaults（IDF 会自动
# 叠加同目录的 sdkconfig.defaults.esp32s3），再叠 spike 自己的覆盖项。
cmake_minimum_required(VERSION 3.16)

set(EEBADGE_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../..")
set(EXTRA_COMPONENT_DIRS
    "${EEBADGE_ROOT}/components/bsp_eebadge"
    "${EEBADGE_ROOT}/components/pcf8563"
    "${EEBADGE_ROOT}/components/fastgfx"
    "${EEBADGE_ROOT}/components/strip_pipe"
    "${EEBADGE_ROOT}/components/bench"
    "${EEBADGE_ROOT}/third_party/wasm-micro-runtime")
set(SDKCONFIG_DEFAULTS
    "${EEBADGE_ROOT}/sdkconfig.defaults"
    "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults.spike")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
add_compile_options(-Wno-format -Wno-error=attributes)
project(wasm_host_spike)

# 用本工程自己的 ESP32-S3 可执行内存实现替换上游平台层的 espidf_memmap.c（原因见
# wamr_port/wamr_esp32s3_memmap.c 头注释），并打开加载器的"经数据总线镜像写代码"路径。
# submodule 保持原样。
idf_component_get_property(wamr_lib wasm-micro-runtime COMPONENT_LIB)
get_target_property(wamr_srcs ${wamr_lib} SOURCES)
list(FILTER wamr_srcs EXCLUDE REGEX "platform/esp-idf/espidf_memmap\\.c$")
list(APPEND wamr_srcs "${CMAKE_CURRENT_LIST_DIR}/wamr_port/wamr_esp32s3_memmap.c")
set_property(TARGET ${wamr_lib} PROPERTY SOURCES "${wamr_srcs}")
target_compile_definitions(${wamr_lib} PRIVATE WASM_MEM_DUAL_BUS_MIRROR=1)
target_link_libraries(${wamr_lib} PRIVATE idf::esp_mm)
```

`esp32/tests/spikes/wasm_host/sdkconfig.defaults.spike`：

```
# wasm_host spike：叠加在生产 sdkconfig.defaults(.esp32s3) 之上。
# 签名 OTA 只对生产固件有意义；spike 不需要私钥也能构建。
CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT=n
# spike 不测蓝牙。
CONFIG_BT_ENABLED=n
# S3 的内存保护（PMS）禁止执行从数据总线分配的内存，AOT 代码放 PSRAM 必须关闭。
# 这是需要产品决策的安全取舍，见 Task 11 的 MEMPROT 实验。
CONFIG_ESP_SYSTEM_MEMPROT=n
# WAMR（上游 Kconfig 选项）：仅 AOT。可执行内存放 PSRAM 由 wamr_port/ 负责，不依赖 Kconfig。
CONFIG_WAMR_BUILD_RELEASE=y
CONFIG_WAMR_ENABLE_AOT=y
CONFIG_WAMR_ENABLE_INTERP=n
CONFIG_WAMR_ENABLE_LIBC_BUILTIN=y
CONFIG_WAMR_ENABLE_LIBC_WASI=n
# 与 wamrc 参数保持一致：不开剖析类特性，避免 AOT 与运行时特性开关不匹配。
CONFIG_WAMR_ENABLE_MEMORY_PROFILING=n
CONFIG_WAMR_ENABLE_PERF_PROFILING=n
# 线程管理器（随 lib pthread 启用）让 wasm_runtime_terminate 能设置挂起标志；效果由 Task 11 验证。
CONFIG_WAMR_ENABLE_LIB_PTHREAD=y
CONFIG_WAMR_ENABLE_SHARED_MEMORY=y
# 独占显示基准不在这个工程里跑。
CONFIG_EEBADGE_BENCH_DISPLAY=n
```

仅当 Step 7 编译 WAMR 报缺少标准声明（例如 `implicit declaration of function 'renameat'`、`FILE` 或 `struct stat` 未声明）时，创建 `wamr_port/wamr_build_compat.h`：

```c
/* 在 IDF 6.1 下编译 WAMR 平台层时补齐缺失的标准声明。只按编译器报错添加，不改变任何行为。 */
#pragma once

#include <stdio.h>
#include <sys/stat.h>

int renameat(int olddirfd, const char *oldpath, int newdirfd, const char *newpath);
```

并在上面 CMakeLists 末尾追加（报错里若还有 `dangling-pointer` 被当作错误，保留第三项，否则删去）：

```cmake
target_compile_options(${wamr_lib} PRIVATE
    $<$<COMPILE_LANGUAGE:C,CXX>:-include>
    $<$<COMPILE_LANGUAGE:C,CXX>:${CMAKE_CURRENT_LIST_DIR}/wamr_port/wamr_build_compat.h>
    $<$<COMPILE_LANGUAGE:C,CXX>:-Wno-error=dangling-pointer>)
```

把实际报错原文记入 `TOOLCHAIN.md`。

分区表（与生产字节一致，保证烧 spike 不破坏 storage 素材）：
```powershell
New-Item -ItemType Directory -Force tests/spikes/wasm_host/partitions | Out-Null
Copy-Item partitions/partitions_16mb.csv tests/spikes/wasm_host/partitions/partitions_16mb.csv
git diff --no-index --stat partitions/partitions_16mb.csv tests/spikes/wasm_host/partitions/partitions_16mb.csv
```
Expected: `git diff --no-index` 无输出（两文件一致）。

`esp32/tests/spikes/wasm_host/.gitignore`：

```
# guest 构建产物（由 guest/build.sh 生成）
guest/build/
main/embed/
```

`esp32/tests/spikes/wasm_host/main/idf_component.yml`：

```yaml
dependencies:
  lvgl/lvgl:
    version: "9.5.*"
    public: true
```

`esp32/tests/spikes/wasm_host/main/CMakeLists.txt`：

```cmake
idf_component_register(
    SRCS "spike_main.c" "wamr_host.c" "abi_host.c" "stage_hello.c"
    INCLUDE_DIRS "." "../guest/include"
    REQUIRES wasm-micro-runtime bsp_eebadge bench fastgfx strip_pipe esp_timer
    EMBED_FILES "embed/hello.aot")
```

- [ ] **Step 4: 宿主代码**

`main/wamr_host.h`：

```c
/* WAMR 宿主封装（仅验证用）：初始化、加载 AOT、调用导出函数、卸载。 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "wasm_export.h"

typedef struct {
    uint8_t           *aot;      /* 可写副本：加载器要求缓冲在模块生命周期内有效 */
    wasm_module_t      module;
    wasm_module_inst_t inst;
    wasm_exec_env_t    env;
} wh_guest_t;

bool wh_runtime_init(void);
bool wh_guest_load(wh_guest_t *g, const char *name, const uint8_t *aot, size_t len);
/* 调用失败（trap / 被终止）返回 false 并打印异常文本；argv[0] 回填返回值。 */
bool wh_guest_call(wh_guest_t *g, const char *fn, uint32_t argc, uint32_t *argv);
void wh_guest_unload(wh_guest_t *g);

/* EMBED_FILES "embed/<name>.aot" 生成的符号。 */
#define WH_EMBED(name) \
    extern const uint8_t _binary_##name##_aot_start[]; \
    extern const uint8_t _binary_##name##_aot_end[]
#define WH_EMBED_PTR(name) (_binary_##name##_aot_start)
#define WH_EMBED_LEN(name) ((size_t)(_binary_##name##_aot_end - _binary_##name##_aot_start))
```

`main/wamr_host.c`：

```c
#include "wamr_host.h"

#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "wamr_host";

#define WH_PSRAM_THRESHOLD  (4 * 1024)   /* ≥4 KiB 的（模块表、线性内存）进 PSRAM，小块元数据留内部 */
#define WH_ALIGN            8
#define WH_EXEC_STACK       (8 * 1024)

typedef struct {
    void    *origin;
    unsigned size;
} wh_hdr_t;

/* WAMR 要求 8 字节对齐；heap_caps 不保证，按头部记录原始指针自行对齐。 */
static void *wh_malloc(unsigned size)
{
    const uint32_t caps = size >= WH_PSRAM_THRESHOLD ? (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
                                                     : (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    uint8_t *origin = heap_caps_malloc((size_t)size + sizeof(wh_hdr_t) + WH_ALIGN - 1, caps);
    if (!origin) {
        ESP_LOGW(TAG, "alloc %u failed", size);
        return NULL;
    }
    const uintptr_t p = ((uintptr_t)origin + sizeof(wh_hdr_t) + WH_ALIGN - 1) & ~(uintptr_t)(WH_ALIGN - 1);
    wh_hdr_t *h = (wh_hdr_t *)p - 1;
    h->origin = origin;
    h->size = size;
    return (void *)p;
}

static void wh_free(void *p)
{
    if (p) {
        heap_caps_free(((wh_hdr_t *)p - 1)->origin);
    }
}

static void *wh_realloc(void *p, unsigned size)
{
    if (!p) {
        return wh_malloc(size);
    }
    if (size == 0) {
        wh_free(p);
        return NULL;
    }
    void *n = wh_malloc(size);
    if (!n) {
        return NULL;
    }
    const unsigned old = ((wh_hdr_t *)p - 1)->size;
    memcpy(n, p, old < size ? old : size);
    wh_free(p);
    return n;
}

bool wh_runtime_init(void)
{
    RuntimeInitArgs args;
    memset(&args, 0, sizeof(args));
    args.mem_alloc_type = Alloc_With_Allocator;
    args.mem_alloc_option.allocator.malloc_func = (void *)wh_malloc;
    args.mem_alloc_option.allocator.realloc_func = (void *)wh_realloc;
    args.mem_alloc_option.allocator.free_func = (void *)wh_free;
    return wasm_runtime_full_init(&args);
}

bool wh_guest_load(wh_guest_t *g, const char *name, const uint8_t *aot, size_t len)
{
    char err[128] = { 0 };
    memset(g, 0, sizeof(*g));
    const int64_t t0 = esp_timer_get_time();
    g->aot = heap_caps_malloc(len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!g->aot) {
        ESP_LOGE(TAG, "BENCH,wasm_load,name=%s,error=no_mem", name);
        return false;
    }
    memcpy(g->aot, aot, len);
    g->module = wasm_runtime_load(g->aot, (uint32_t)len, err, sizeof(err));
    if (!g->module) {
        ESP_LOGE(TAG, "BENCH,wasm_load,name=%s,error=load:%s", name, err);
        wh_guest_unload(g);
        return false;
    }
    g->inst = wasm_runtime_instantiate(g->module, WH_EXEC_STACK, 0, err, sizeof(err));
    if (!g->inst) {
        ESP_LOGE(TAG, "BENCH,wasm_load,name=%s,error=instantiate:%s", name, err);
        wh_guest_unload(g);
        return false;
    }
    g->env = wasm_runtime_create_exec_env(g->inst, WH_EXEC_STACK);
    if (!g->env) {
        ESP_LOGE(TAG, "BENCH,wasm_load,name=%s,error=exec_env", name);
        wh_guest_unload(g);
        return false;
    }
    ESP_LOGI(TAG, "BENCH,wasm_load,name=%s,bytes=%u,load_us=%lld", name, (unsigned)len,
             (long long)(esp_timer_get_time() - t0));
    return true;
}

bool wh_guest_call(wh_guest_t *g, const char *fn, uint32_t argc, uint32_t *argv)
{
    wasm_function_inst_t f = wasm_runtime_lookup_function(g->inst, fn);
    if (!f) {
        ESP_LOGE(TAG, "no export %s", fn);
        return false;
    }
    if (!wasm_runtime_call_wasm(g->env, f, argc, argv)) {
        ESP_LOGW(TAG, "BENCH,trap,fn=%s,exception=%s", fn, wasm_runtime_get_exception(g->inst));
        wasm_runtime_clear_exception(g->inst);
        return false;
    }
    return true;
}

void wh_guest_unload(wh_guest_t *g)
{
    if (g->env) {
        wasm_runtime_destroy_exec_env(g->env);
    }
    if (g->inst) {
        wasm_runtime_deinstantiate(g->inst);
    }
    if (g->module) {
        wasm_runtime_unload(g->module);
    }
    heap_caps_free(g->aot);
    memset(g, 0, sizeof(*g));
}
```

`main/abi_host.h`（最小版）：

```c
#pragma once

#include <stdbool.h>

/* 在 WAMR 模块名 "eeb" 下注册宿主函数。 */
bool abi_host_register(void);
```

`main/abi_host.c`（最小版，Task 12 整体替换）：

```c
/* ABI v0.1 宿主实现（最小版：只含 hello 需要的三个函数）。 */
#include "abi_host.h"

#include "eeb_abi_types.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "wasm_export.h"

static uint32_t n_rt_version(wasm_exec_env_t env) { (void)env; return EEB_ABI_VERSION; }

static void n_rt_log(wasm_exec_env_t env, const char *p, uint32_t n)
{
    (void)env;
    ESP_LOGI("guest", "%.*s", (int)n, p);
}

static int64_t n_rt_time_us(wasm_exec_env_t env) { (void)env; return esp_timer_get_time(); }

static NativeSymbol s_natives[] = {
    { "rt_version",  (void *)n_rt_version,  "()i",  NULL },
    { "rt_log",    (void *)n_rt_log,    "(*~)", NULL },
    { "rt_time_us", (void *)n_rt_time_us, "()I",  NULL },
};

bool abi_host_register(void)
{
    return wasm_runtime_register_natives("eeb", s_natives, sizeof(s_natives) / sizeof(s_natives[0]));
}
```

`main/stages.h`：

```c
/* spike 各阶段。spike_main.c 按顺序调用；可能卡死的 stage_spin 永远放最后。 */
#pragma once

void stage_hello(void);
void stage_kernels(void);
void stage_faults(void);
void stage_demos(void);
void stage_spin(void);
```

`main/stage_hello.c`：

```c
#include "stages.h"

#include "bench.h"
#include "esp_log.h"
#include "wamr_host.h"

WH_EMBED(hello);

static const char *TAG = "stage_hello";

void stage_hello(void)
{
    wh_guest_t g;
    bench_mem_log("hello_before");
    if (!wh_guest_load(&g, "hello", WH_EMBED_PTR(hello), WH_EMBED_LEN(hello))) {
        ESP_LOGE(TAG, "BENCH,hello,load_failed=1");
        return;
    }
    uint32_t argv[1] = { 1 };
    const bool ok = wh_guest_call(&g, "run", 1, argv);
    ESP_LOGI(TAG, "BENCH,hello,ok=%d,ret=%u", ok, (unsigned)argv[0]);
    bench_mem_log("hello_loaded");
    wh_guest_unload(&g);
    bench_mem_log("hello_after_first");
    for (int i = 0; i < 50; i++) {
        if (!wh_guest_load(&g, "hello_cycle", WH_EMBED_PTR(hello), WH_EMBED_LEN(hello))) {
            ESP_LOGE(TAG, "BENCH,hello_cycle,fail_at=%d", i);
            return;
        }
        argv[0] = (uint32_t)i;
        wh_guest_call(&g, "run", 1, argv);
        wh_guest_unload(&g);
    }
    bench_mem_log("hello_after_50");
}
```

`main/spike_main.c`：

```c
/*
 * WAMR on EEBadge 可行性验证入口。所有 WAMR 调用都在同一个 spike 任务里（core 1，
 * 16 KB 内部栈；AOT 代码的原生栈帧就在这个任务栈上）。
 */
#include "abi_host.h"
#include "bench.h"
#include "bsp_display.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "stages.h"
#include "wamr_host.h"

static const char *TAG = "spike";

static void spike_task(void *arg)
{
    (void)arg;
    bench_mem_log("spike_boot");
    if (!wh_runtime_init() || !abi_host_register()) {
        ESP_LOGE(TAG, "BENCH,abort,wamr_init");
        vTaskDelete(NULL);
    }
    bench_mem_log("wamr_ready");
    stage_hello();
    ESP_LOGI(TAG, "BENCH,done");
    vTaskDelete(NULL);
}

void app_main(void)
{
    /* 显示栈照常起来：内存占用接近真实固件，Part C 也需要它。 */
    if (bsp_display_start() == NULL) {
        ESP_LOGE(TAG, "BENCH,abort,display");
        return;
    }
    xTaskCreatePinnedToCore(spike_task, "spike", 16384, NULL, 4, NULL, 1);
}
```

- [ ] **Step 5: guest 代码与构建脚本**

`guest/include/eeb_abi_types.h`：

```c
/*
 * EEBadge app ABI v0.1 的数据布局（宿主与 guest 共用）。
 * 仅用于可行性验证：不承诺兼容；正式 ABI 另行设计（服务号 + 版本协商）。
 * 结构体只含显式宽度字段，在 wasm32 与 Xtensa 上布局一致。
 */
#pragma once

#include <stdint.h>

#define EEB_ABI_VERSION  0x00000001u
#define EEB_CANVAS_W     233      /* 逻辑画布，宿主 2x 放大到 466 面板 */
#define EEB_CANVAS_H     233
#define EEB_MAX_TILES    256
#define EEB_MAX_SPRITES  64

enum { EEB_EVT_NONE = 0, EEB_EVT_TOUCH = 1, EEB_EVT_KEY = 2 };
enum { EEB_KEY_SHORT = 0, EEB_KEY_LONG = 1 };

typedef struct {
    int32_t type;      /* EEB_EVT_* */
    int32_t pressed;   /* TOUCH：1 按下，0 抬起 */
    int32_t x, y;      /* TOUCH：面板坐标 0..465 */
    int32_t key;       /* KEY：EEB_KEY_* */
    int32_t t_ms;      /* 开机以来 ms */
} eeb_event_t;

typedef struct {
    int32_t map_off;   /* uint8_t[map_w * map_h] 在线性内存中的偏移 */
    int32_t map_w, map_h;
    int32_t scroll_x, scroll_y;
    int32_t spr_off;   /* fg_sprite_t[n_spr] 的偏移，须 2 字节对齐 */
    int32_t n_spr;
} eeb_tile_frame_t;

_Static_assert(sizeof(eeb_event_t) == 24, "eeb_event_t layout");
_Static_assert(sizeof(eeb_tile_frame_t) == 28, "eeb_tile_frame_t layout");
```

`guest/include/eeb_abi.h`：

```c
/* guest 侧 ABI v0.1：宿主函数导入（wasm 模块名 "eeb"）。 */
#pragma once

#include "eeb_abi_types.h"

#define EEB_IMPORT(n) __attribute__((import_module("eeb"), import_name(n)))
#define EEB_EXPORT(n) __attribute__((export_name(n)))

EEB_IMPORT("rt_version")         uint32_t eeb_rt_version(void);
EEB_IMPORT("rt_log")           void     eeb_rt_log(const char *p, int32_t n);
EEB_IMPORT("rt_time_us")        int64_t  eeb_rt_time_us(void);
/* 有事件时写入 *out 并返回 1，否则返回 0；不阻塞。 */
EEB_IMPORT("in_poll")          int32_t  eeb_in_poll(eeb_event_t *out);
/* 模型 A：提交 233x233 小端 RGB565 帧缓冲，宿主 2x 放大推屏；返回宿主耗时 us。 */
EEB_IMPORT("gfx_present") int32_t  eeb_gfx_present(const uint16_t *fb, int32_t w, int32_t h);
/* 模型 B：一次性上传 4bpp 瓦片（字节数为 128 的倍数）与 16 色调色板（32 字节，面板字节序）。 */
EEB_IMPORT("gfx_tiles_load")    int32_t  eeb_gfx_tiles_load(const uint8_t *tiles, int32_t tiles_len,
                                                                const uint16_t *pal, int32_t pal_len);
/* 模型 B：每帧提交地图与精灵表，宿主渲染并推屏；返回宿主耗时 us。 */
EEB_IMPORT("gfx_tiles_draw")   int32_t  eeb_gfx_tiles_draw(const eeb_tile_frame_t *f);

static inline void eeb_log(const char *s)
{
    int32_t n = 0;
    while (s[n]) {
        n++;
    }
    eeb_rt_log(s, n);
}
```

`guest/include/guest_util.h`：

```c
/* 无 libc 的 guest 拼日志行用的小工具。须在 eeb_abi.h 之后 include。 */
#pragma once

#include <stdint.h>

typedef struct {
    char buf[128];
    int  n;
} gu_line_t;

static inline void gu_s(gu_line_t *l, const char *s)
{
    while (*s && l->n < 127) {
        l->buf[l->n++] = *s++;
    }
}

static inline void gu_i(gu_line_t *l, int64_t v)
{
    char tmp[21];
    int k = 0;
    const int neg = v < 0;
    uint64_t u = neg ? (uint64_t)(-v) : (uint64_t)v;
    do {
        tmp[k++] = (char)('0' + u % 10);
        u /= 10;
    } while (u && k < 20);
    if (neg && l->n < 127) {
        l->buf[l->n++] = '-';
    }
    while (k && l->n < 127) {
        l->buf[l->n++] = tmp[--k];
    }
}

static inline void gu_flush(gu_line_t *l)
{
    eeb_rt_log(l->buf, l->n);
    l->n = 0;
}

/* 每 2 s 打一行 BENCH,guest_fps,app=..,fps_x100=..,host_us=..（host_us 为宿主每帧平均耗时）。 */
static inline void gu_report_fps(const char *app, int frames, int64_t window_us, int64_t host_us)
{
    gu_line_t l = { .n = 0 };
    gu_s(&l, "BENCH,guest_fps,app=");
    gu_s(&l, app);
    gu_s(&l, ",fps_x100=");
    gu_i(&l, window_us ? (int64_t)frames * 100000000 / window_us : 0);
    gu_s(&l, ",host_us=");
    gu_i(&l, frames ? host_us / frames : 0);
    gu_flush(&l);
}
```

`guest/mini_libc.c`：

```c
/* guest 以 -nostdlib 链接：编译器生成的 memcpy/memset/memmove 调用由这里提供。
   以 -mbulk-memory 编译，这些循环会被降成 memory.copy / memory.fill 指令。 */
#include <stddef.h>

void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *dp = d;
    const unsigned char *sp = s;
    while (n--) {
        *dp++ = *sp++;
    }
    return d;
}

void *memset(void *d, int c, size_t n)
{
    unsigned char *dp = d;
    while (n--) {
        *dp++ = (unsigned char)c;
    }
    return d;
}

void *memmove(void *d, const void *s, size_t n)
{
    unsigned char *dp = d;
    const unsigned char *sp = s;
    if (dp < sp) {
        while (n--) {
            *dp++ = *sp++;
        }
    } else {
        while (n--) {
            dp[n] = sp[n];
        }
    }
    return d;
}
```

`guest/imports.txt`：

```
eeb_rt_version
eeb_rt_log
eeb_rt_time_us
eeb_in_poll
eeb_gfx_present
eeb_gfx_tiles_load
eeb_gfx_tiles_draw
```

`guest/hello.c`：

```c
#include "eeb_abi.h"

EEB_EXPORT("run") int32_t run(int32_t x)
{
    eeb_log("hello from guest");
    return x + 42;
}
```

`guest/build.sh`：

```bash
#!/usr/bin/env bash
# 构建 guest：C 源码 → .wasm → Xtensa AOT，产物写到 ../main/embed/。
# 在 esp32/tests/spikes/wasm_host 下由 PowerShell 调用：wsl bash guest/build.sh hello kernels
# 工具链路径来自 ~/.guest-toolchain.env（Task 8）。
set -euo pipefail
[ -f "$HOME/.guest-toolchain.env" ] && . "$HOME/.guest-toolchain.env"
: "${WASI_SDK_PATH:?WASI_SDK_PATH is not set, see Task 8}"
: "${XTENSA_WAMRC:?XTENSA_WAMRC is not set, see Task 8}"

here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../../../.." && pwd)"      # esp32/
cc="$WASI_SDK_PATH/bin/clang"
out="$here/build"
embed="$here/../main/embed"
mkdir -p "$out" "$embed"

fastgfx="$root/components/fastgfx/fastgfx.c"
kernels="$root/components/bench/kernels/kernels.c"
# 共享源码直接编进 guest，保证与 native 同一份实现。
cflags=(--target=wasm32-wasip1 -O3 -mbulk-memory -mnontrapping-fptoint -nostdlib -ffreestanding
        "-I$here/include" "-I$root/components/fastgfx/include" "-I$root/components/bench/kernels")
ldflags=(-Wl,--no-entry -Wl,--initial-memory=1048576 -Wl,--max-memory=4194304 -Wl,-z,stack-size=16384
         -Wl,--gc-sections -Wl,--strip-all "-Wl,--allow-undefined-file=$here/imports.txt")
aotflags=(--target=xtensa --cpu=esp32s3 --opt-level=3 --size-level=0 --disable-simd --disable-ref-types)

aot() {   # aot <输入 wasm> <输出 aot> [额外 wamrc 参数...]
  local in="$1" dst="$2"
  shift 2
  "$XTENSA_WAMRC" "${aotflags[@]}" "$@" -o "$dst" "$in"
}

for app in "${@:-hello}"; do
  case "$app" in
    hello)     srcs=("$here/hello.c") ;;
    kernels)   srcs=("$here/kernels_guest.c" "$kernels" "$fastgfx") ;;
    faults)    srcs=("$here/faults.c") ;;
    faults_mt) srcs=("$here/faults.c") ;;
    bounce)    srcs=("$here/bounce.c") ;;
    scroller)  srcs=("$here/scroller.c" "$kernels" "$fastgfx") ;;
    *) echo "unknown app: $app" >&2; exit 2 ;;
  esac
  if [[ "$app" == faults_mt ]]; then
    # 仅 Task 11 Step 5 使用：共享内存 + 原子指令编译，wamrc 打开线程支持，覆盖 faults.aot。
    "$cc" --target=wasm32-wasip1-threads -matomics "${cflags[@]:1}" "${srcs[@]}" "$here/mini_libc.c" \
          "${ldflags[@]}" -Wl,--shared-memory -o "$out/faults_mt.wasm"
    aot "$out/faults_mt.wasm" "$embed/faults.aot" --bounds-checks=1 --enable-multi-thread
  else
    "$cc" "${cflags[@]}" "${srcs[@]}" "$here/mini_libc.c" "${ldflags[@]}" -o "$out/$app.wasm"
    aot "$out/$app.wasm" "$embed/$app.aot" --bounds-checks=1
    if [[ "$app" == kernels ]]; then
      aot "$out/$app.wasm" "$embed/kernels_nobc.aot" --bounds-checks=0
    fi
  fi
  echo "built $app"
done
```

- [ ] **Step 6: 构建 guest**

Run（在 `esp32/tests/spikes/wasm_host`）: `wsl bash guest/build.sh hello`
Expected: 输出 `built hello`，生成 `main/embed/hello.aot`。

- [ ] **Step 7: 构建固件**

Run（在 `esp32/tests/spikes/wasm_host`）:
```powershell
Copy-Item ../../../dependencies.lock dependencies.lock   # 与生产锁定相同的组件版本
idf.py set-target esp32s3
idf.py build
```
Expected: 构建成功（若因缺少标准声明失败，按 Step 3 末尾的说明加 `wamr_build_compat.h` 后重建）。确认配置生效：
Run: `Select-String -Path sdkconfig -Pattern 'CONFIG_WAMR_ENABLE_AOT=y','CONFIG_WAMR_ENABLE_LIB_PTHREAD=y','CONFIG_ESP_SYSTEM_MEMPROT','CONFIG_SPIRAM_XIP_FROM_PSRAM=y'`
Expected: `CONFIG_WAMR_ENABLE_AOT=y`、`CONFIG_WAMR_ENABLE_LIB_PTHREAD=y`、`# CONFIG_ESP_SYSTEM_MEMPROT is not set`、`CONFIG_SPIRAM_XIP_FROM_PSRAM=y`。若 WAMR 选项缺失，打开 `third_party/wasm-micro-runtime/build-scripts/esp-idf/wamr/Kconfig` 核对名字并修正 `sdkconfig.defaults.spike`，删除 `sdkconfig` 后重建。

确认替换生效（上游 memmap 未参与编译、自己的实现已参与）：
Run: `Select-String -Path build/compile_commands.json -Pattern 'espidf_memmap\.c','wamr_esp32s3_memmap\.c' | ForEach-Object { $_.Matches.Value } | Sort-Object -Unique`
Expected: 只输出 `wamr_esp32s3_memmap.c`。

- [ ] **Step 8: 上板 【需人工】**

```powershell
idf.py -p <PORT> flash
powershell -NoProfile -File ../../../tools/serial_capture.ps1 -Port <PORT> -Seconds 30 > build/spike_hello.log
python ../../../tools/bench_parse.py build/spike_hello.log
```
Expected: 日志含 `guest: hello from guest`、`BENCH,hello,ok=1,ret=43`、`BENCH,done`；无 panic。
记录 G2a：`hello_after_50` 与 `hello_after_first` 的 int_free、psram_free 差值。

若 panic（如 `InstructionFetchError`、`IllegalInstruction`、`StoreProhibited`）或出现 `wamr_port: cache sync failed`：记录完整 backtrace 与日志到报告第 2 节，G2a 不通过，停下上报。这一步同时验证了 `wamr_esp32s3_memmap.c` 的总线偏移与 cache 同步是否正确。

- [ ] **Step 9: Commit**

```bash
cd D:/projects/GitProjects/EEBadge
git add .gitmodules esp32/third_party/wasm-micro-runtime esp32/tests/spikes/wasm_host
git commit -m "feat(spike): WAMR AOT host spike project with hello guest"
```

---

### Task 10: AOT 与 native 性能对比（G2b）

**Files:**
- Create: `esp32/tests/spikes/wasm_host/guest/kernels_guest.c`
- Create: `esp32/tests/spikes/wasm_host/main/stage_kernels.c`
- Modify: `esp32/tests/spikes/wasm_host/main/CMakeLists.txt`（整体替换）
- Modify: `esp32/tests/spikes/wasm_host/main/spike_main.c`（`spike_task` 整体替换）
- Modify: `esp32/docs/reports/2026-10-app-runtime-spikes.md`（第 2 节）

**Interfaces:**
- Consumes: Task 4 kernels、Task 9 宿主封装
- Produces: 日志 `BENCH,kernel,name=<pattern|sprites|tiles>,impl=<native_psram|native_int|aot_bc|aot_nobc>,ok=..,sum=..,us_per_iter=..`

- [ ] **Step 1: guest 核**

`guest/kernels_guest.c`：

```c
#include "eeb_abi.h"
#include "kernels.h"

static k_scene_t s_scene;
static uint16_t  s_fb[K_LW * K_LW];
static uint16_t  s_strip[2 * K_LW * 32];
static uint16_t  s_line[K_LW];

EEB_EXPORT("k_init") void g_k_init(void) { k_scene_init(&s_scene); }
EEB_EXPORT("k_pattern_n") uint32_t g_k_pattern_n(int32_t n) { return k_run_pattern(s_fb, n); }
EEB_EXPORT("k_sprites_n") uint32_t g_k_sprites_n(int32_t n) { return k_run_sprites(&s_scene, s_fb, n); }
EEB_EXPORT("k_tiles_n") uint32_t g_k_tiles_n(int32_t n) { return k_run_tiles(&s_scene, s_line, s_strip, n); }
```

- [ ] **Step 2: 宿主阶段**

`main/stage_kernels.c`：

```c
#include "stages.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "kernels.h"
#include "wamr_host.h"

WH_EMBED(kernels);
WH_EMBED(kernels_nobc);

static const char *TAG = "stage_kernels";

#define N_ITERS 60

static void log_kernel(const char *name, const char *impl, bool ok, uint32_t sum, int64_t us)
{
    ESP_LOGI(TAG, "BENCH,kernel,name=%s,impl=%s,ok=%d,sum=%08x,us_per_iter=%lld",
             name, impl, ok, (unsigned)sum, (long long)(us / N_ITERS));
}

/* native_psram：所有缓冲都在 PSRAM，与 guest 线性内存同一位置，用来算 AOT 开销；
   native_int：场景与条带在内部 SRAM，代表宿主瓦片引擎（模型 B）的最佳情况。 */
static void native_run(const char *impl, uint32_t scene_caps, uint32_t strip_caps)
{
    k_scene_t *s = heap_caps_malloc(sizeof(k_scene_t), scene_caps);
    uint16_t *fb = heap_caps_malloc(K_LW * K_LW * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    uint16_t *strip = heap_caps_malloc(2 * K_LW * 32 * sizeof(uint16_t), strip_caps);
    uint16_t *line = heap_caps_malloc(K_LW * sizeof(uint16_t), strip_caps);
    if (s && fb && strip && line) {
        int64_t t0 = esp_timer_get_time();
        uint32_t sum = k_run_pattern(fb, N_ITERS);
        log_kernel("pattern", impl, true, sum, esp_timer_get_time() - t0);

        k_scene_init(s);
        t0 = esp_timer_get_time();
        sum = k_run_sprites(s, fb, N_ITERS);
        log_kernel("sprites", impl, true, sum, esp_timer_get_time() - t0);

        k_scene_init(s);
        t0 = esp_timer_get_time();
        sum = k_run_tiles(s, line, strip, N_ITERS);
        log_kernel("tiles", impl, true, sum, esp_timer_get_time() - t0);
    } else {
        ESP_LOGW(TAG, "BENCH,skip,kernel_%s,no_mem", impl);
    }
    heap_caps_free(s);
    heap_caps_free(fb);
    heap_caps_free(strip);
    heap_caps_free(line);
}

static void guest_run(const char *impl, const uint8_t *aot, size_t len)
{
    static const char *const fns[] = { "k_pattern_n", "k_sprites_n", "k_tiles_n" };
    static const char *const names[] = { "pattern", "sprites", "tiles" };
    wh_guest_t g;
    if (!wh_guest_load(&g, impl, aot, len)) {
        return;
    }
    for (int i = 0; i < 3; i++) {
        uint32_t argv[1] = { 0 };
        wh_guest_call(&g, "k_init", 0, argv);
        argv[0] = N_ITERS;
        const int64_t t0 = esp_timer_get_time();
        const bool ok = wh_guest_call(&g, fns[i], 1, argv);
        log_kernel(names[i], impl, ok, argv[0], esp_timer_get_time() - t0);
    }
    wh_guest_unload(&g);
}

void stage_kernels(void)
{
    native_run("native_psram", MALLOC_CAP_SPIRAM, MALLOC_CAP_SPIRAM);
    native_run("native_int", MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    guest_run("aot_bc", WH_EMBED_PTR(kernels), WH_EMBED_LEN(kernels));
    guest_run("aot_nobc", WH_EMBED_PTR(kernels_nobc), WH_EMBED_LEN(kernels_nobc));
}
```

- [ ] **Step 3: 接入**

`main/CMakeLists.txt` 整体替换为：

```cmake
idf_component_register(
    SRCS "spike_main.c" "wamr_host.c" "abi_host.c" "stage_hello.c" "stage_kernels.c"
    INCLUDE_DIRS "." "../guest/include"
    REQUIRES wasm-micro-runtime bsp_eebadge bench fastgfx strip_pipe esp_timer
    EMBED_FILES "embed/hello.aot" "embed/kernels.aot" "embed/kernels_nobc.aot")
```

`main/spike_main.c` 中 `spike_task` 整体替换为：

```c
static void spike_task(void *arg)
{
    (void)arg;
    bench_mem_log("spike_boot");
    if (!wh_runtime_init() || !abi_host_register()) {
        ESP_LOGE(TAG, "BENCH,abort,wamr_init");
        vTaskDelete(NULL);
    }
    bench_mem_log("wamr_ready");
    stage_hello();
    stage_kernels();
    ESP_LOGI(TAG, "BENCH,done");
    vTaskDelete(NULL);
}
```

- [ ] **Step 4: 构建并上板 【需人工】**

```powershell
wsl bash guest/build.sh hello kernels
idf.py build
idf.py -p <PORT> flash
powershell -NoProfile -File ../../../tools/serial_capture.ps1 -Port <PORT> -Seconds 90 > build/spike_kernels.log
python ../../../tools/bench_parse.py build/spike_kernels.log
```
Expected: `### kernel` 表 12 行（3 核 × 4 实现；若出现 `BENCH,skip,kernel_native_int,no_mem` 则为 9 行，记录后以 native_psram 为基准）；每个 `name` 的各行 `sum` 完全相同；所有 `ok=1`。
若 `sum` 不一致：记录，G2b 不通过（说明 AOT 执行结果错误），停下上报。

- [ ] **Step 5: 填报告第 2.1 节**

在报告「## 2. WAMR（Part B）」下写：

```markdown
### 2.1 加载与内存
- hello：ok/ret …；load_us …
- 50 次循环：int_free 差 … B，psram_free 差 … B
- kernels.aot：bytes …，load_us …

### 2.2 AOT 性能（us_per_iter）

| 核 | native_int | native_psram | aot_bc | aot_nobc | aot_bc / native_psram | 边界检查开销 aot_bc / aot_nobc |
|---|---|---|---|---|---|---|
| pattern | | | | | | |
| sprites | | | | | | |
| tiles | | | | | | |

校验和一致：是/否
推论：瓦片引擎放 guest SDK（库）每帧 ≈ aot_bc(tiles) us；放宿主（ABI）每帧 ≈ native_int(tiles) us。
```

- [ ] **Step 6: Commit**

```bash
cd D:/projects/GitProjects/EEBadge
git add esp32/tests/spikes/wasm_host esp32/docs/reports/2026-10-app-runtime-spikes.md
git commit -m "feat(spike): AOT vs native kernel benchmark; report section 2.1-2.2"
```

---

### Task 11: 故障隔离、看门狗与 MEMPROT（G2c–G2e）

**Files:**
- Create: `esp32/tests/spikes/wasm_host/guest/faults.c`
- Create: `esp32/tests/spikes/wasm_host/main/stage_faults.c`
- Modify: `esp32/tests/spikes/wasm_host/main/CMakeLists.txt`（整体替换）
- Modify: `esp32/tests/spikes/wasm_host/main/spike_main.c`（`spike_task` 整体替换）
- Modify: `esp32/docs/reports/2026-10-app-runtime-spikes.md`（第 2.3 节）

**Interfaces:**
- Consumes: Task 9 宿主封装
- Produces: 日志 `BENCH,fault,name=..,returned_ok=..,ret=..,elapsed_ms=..`、`BENCH,fault,terminate_sent`、`BENCH,fault,name=..,stuck=1`、`BENCH,trap,fn=..,exception=..`

- [ ] **Step 1: guest**

`guest/faults.c`：

```c
#include "eeb_abi.h"

/* 写线性内存之外：应触发 out of bounds trap，宿主存活。 */
EEB_EXPORT("oob_write") int32_t oob_write(void)
{
    volatile int32_t *p = (volatile int32_t *)0x7FFFFFF0;
    *p = 1;
    return 0;
}

/* 申请 64 MiB，超过 --max-memory=4 MiB：memory.grow 应返回 -1 而不是崩溃。 */
EEB_EXPORT("grow_huge") int32_t grow_huge(void)
{
    return (int32_t)__builtin_wasm_memory_grow(0, 1024);
}

/* 死循环但每轮调用宿主：宿主调用返回处会检查终止标志。 */
EEB_EXPORT("spin_with_calls") int32_t spin_with_calls(void)
{
    int64_t x = 0;
    for (;;) {
        x += eeb_rt_time_us();
    }
    return (int32_t)x;
}

/* 纯计算死循环：只有 AOT 代码里插了挂起检查才打得断。 */
EEB_EXPORT("spin_pure") int32_t spin_pure(void)
{
    volatile uint32_t x = 0;
    for (;;) {
        x++;
    }
    return (int32_t)x;
}
```

- [ ] **Step 2: 宿主阶段**

`main/stage_faults.c`：

```c
#include "stages.h"

#include "bench.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "wamr_host.h"

WH_EMBED(faults);

static const char *TAG = "stage_faults";

static void on_terminate(void *arg)
{
    wasm_runtime_terminate((wasm_module_inst_t)arg);
    ESP_LOGW(TAG, "BENCH,fault,terminate_sent");
}

static void on_stuck(void *arg)
{
    ESP_LOGE(TAG, "BENCH,fault,name=%s,stuck=1", (const char *)arg);
}

/* arm_watchdog：3 s 后 wasm_runtime_terminate()，10 s 后若仍未返回打印 stuck=1。 */
static void run_fault(const char *fn, bool arm_watchdog)
{
    wh_guest_t g;
    if (!wh_guest_load(&g, fn, WH_EMBED_PTR(faults), WH_EMBED_LEN(faults))) {
        ESP_LOGE(TAG, "BENCH,fault,name=%s,load_failed=1", fn);
        return;
    }
    esp_timer_handle_t t_term = NULL, t_stuck = NULL;
    if (arm_watchdog) {
        const esp_timer_create_args_t a1 = { .callback = on_terminate, .arg = g.inst, .name = "wd_term" };
        const esp_timer_create_args_t a2 = { .callback = on_stuck, .arg = (void *)fn, .name = "wd_stuck" };
        ESP_ERROR_CHECK(esp_timer_create(&a1, &t_term));
        ESP_ERROR_CHECK(esp_timer_create(&a2, &t_stuck));
        ESP_ERROR_CHECK(esp_timer_start_once(t_term, 3000000));
        ESP_ERROR_CHECK(esp_timer_start_once(t_stuck, 10000000));
    }
    uint32_t argv[1] = { 0 };
    const int64_t t0 = esp_timer_get_time();
    const bool ok = wh_guest_call(&g, fn, 0, argv);
    const int64_t ms = (esp_timer_get_time() - t0) / 1000;
    if (t_term) {
        esp_timer_stop(t_term);
        esp_timer_delete(t_term);
    }
    if (t_stuck) {
        esp_timer_stop(t_stuck);
        esp_timer_delete(t_stuck);
    }
    ESP_LOGI(TAG, "BENCH,fault,name=%s,returned_ok=%d,ret=%d,elapsed_ms=%lld", fn, ok, (int)argv[0], (long long)ms);
    wh_guest_unload(&g);
}

void stage_faults(void)
{
    bench_mem_log("faults_before");
    run_fault("oob_write", false);
    run_fault("grow_huge", false);
    run_fault("spin_with_calls", true);
    bench_mem_log("faults_after");
}

void stage_spin(void)
{
    /* 永远最后执行：若纯计算循环打断不了，这个调用不会返回，日志出现 stuck=1。 */
    run_fault("spin_pure", true);
}
```

- [ ] **Step 3: 接入**

`main/CMakeLists.txt` 整体替换为：

```cmake
idf_component_register(
    SRCS "spike_main.c" "wamr_host.c" "abi_host.c" "stage_hello.c" "stage_kernels.c" "stage_faults.c"
    INCLUDE_DIRS "." "../guest/include"
    REQUIRES wasm-micro-runtime bsp_eebadge bench fastgfx strip_pipe esp_timer
    EMBED_FILES "embed/hello.aot" "embed/kernels.aot" "embed/kernels_nobc.aot" "embed/faults.aot")
```

`spike_task` 整体替换为：

```c
static void spike_task(void *arg)
{
    (void)arg;
    bench_mem_log("spike_boot");
    if (!wh_runtime_init() || !abi_host_register()) {
        ESP_LOGE(TAG, "BENCH,abort,wamr_init");
        vTaskDelete(NULL);
    }
    bench_mem_log("wamr_ready");
    stage_hello();
    stage_kernels();
    stage_faults();
    ESP_LOGI(TAG, "BENCH,done");
    stage_spin();
    ESP_LOGI(TAG, "BENCH,spin_done");
    vTaskDelete(NULL);
}
```

- [ ] **Step 4: 构建并上板 【需人工】**

```powershell
wsl bash guest/build.sh hello kernels faults
idf.py build
idf.py -p <PORT> flash
powershell -NoProfile -File ../../../tools/serial_capture.ps1 -Port <PORT> -Seconds 120 > build/spike_faults.log
python ../../../tools/bench_parse.py build/spike_faults.log
```
Expected：
- `oob_write`：`returned_ok=0`，且有 `BENCH,trap,fn=oob_write,exception=...out of bounds...`
- `grow_huge`：`returned_ok=1,ret=-1`
- `spin_with_calls`：`BENCH,fault,terminate_sent` 后 `returned_ok=0`，`elapsed_ms` 在 3000–3500
- `faults_before` 与 `faults_after` 内存差 ≤ 2048 B
- `spin_pure`：出现 `returned_ok=0`（被打断 → G2d 通过）**或** `stuck=1` 且无 `BENCH,spin_done`（G2d 不通过）

- [ ] **Step 5: 仅当 G2d 不通过时——multi-thread AOT 变体**

目的：确认 `--enable-multi-thread` 能否让 AOT 插入挂起检查。
```powershell
wsl bash guest/build.sh faults_mt
idf.py build
idf.py -p <PORT> flash
powershell -NoProfile -File ../../../tools/serial_capture.ps1 -Port <PORT> -Seconds 120 > build/spike_faults_mt.log
```
（`faults_mt` 覆盖 `main/embed/faults.aot`，只用于这次观察；结束后执行 `wsl bash guest/build.sh faults` 还原。）
记录：wasm-ld 或 wamrc 是否报错；若构建成功，`spin_pure` 是否被打断。两种结果都写入报告；G2d 维持原判，另注明"multi-thread 变体：…"。

- [ ] **Step 6: MEMPROT 实验**

目的：给"是否关闭内存保护"的产品决策提供证据。
```powershell
(Get-Content sdkconfig) -replace '^# CONFIG_ESP_SYSTEM_MEMPROT is not set$','CONFIG_ESP_SYSTEM_MEMPROT=y' | Set-Content sdkconfig
idf.py build
idf.py -p <PORT> flash
powershell -NoProfile -File ../../../tools/serial_capture.ps1 -Port <PORT> -Seconds 30 > build/spike_memprot.log
```
Expected：`stage_hello` 调用 guest 时 panic（记录 `Guru Meditation` 行与原因，例如 `Memory protection fault` / `InstructionFetchError`），或加载阶段失败。原样记录到报告。然后还原并重新烧录：
```powershell
(Get-Content sdkconfig) -replace '^CONFIG_ESP_SYSTEM_MEMPROT=y$','# CONFIG_ESP_SYSTEM_MEMPROT is not set' | Set-Content sdkconfig
idf.py build
idf.py -p <PORT> flash
```

- [ ] **Step 7: 填报告第 2.3 节**

```markdown
### 2.3 故障隔离

| 用例 | 期望 | 实际（returned_ok / ret / elapsed_ms / exception） | 结论 |
|---|---|---|---|
| oob_write | trap，宿主存活 | | |
| grow_huge | ret=-1 | | |
| spin_with_calls | 3.0–3.5 s 被终止 | | |
| spin_pure | 被终止或 stuck | | |
| spin_pure（multi-thread 变体，如执行） | | | |

- 故障前后内存差：int … B，psram … B
- MEMPROT=y 现象：（粘贴 panic 首行与原因）

### 2.4 Gate 结论

| Gate | 结论 | 依据 |
|---|---|---|
| G2a | | |
| G2b | | |
| G2c | | |
| G2d | | |
| G2e | | |
```

- [ ] **Step 8: Commit**

```bash
cd D:/projects/GitProjects/EEBadge
git add esp32/tests/spikes/wasm_host esp32/docs/reports/2026-10-app-runtime-spikes.md
git commit -m "feat(spike): fault isolation, watchdog and MEMPROT experiments; report section 2"
```

---

## Part C：ABI v0.1 端到端

### Task 12: 完整 ABI 宿主实现 + 按键

**Files:**
- Modify: `esp32/tests/spikes/wasm_host/main/abi_host.h`（整体替换）
- Modify: `esp32/tests/spikes/wasm_host/main/abi_host.c`（整体替换）
- Modify: `esp32/tests/spikes/wasm_host/main/spike_main.c`（`app_main` 整体替换，增加按键回调与 include）

**Interfaces:**
- Consumes: Task 2（`bsp_touch_read`、`bsp_display_exclusive_t`）、Task 3（`strip_pipe_frame`）、Task 1（fastgfx）、Task 9（`eeb_abi_types.h`）
- Produces:
  - `bool abi_host_register(void);`（注册 7 个函数）
  - `void abi_host_set_display(const bsp_display_exclusive_t *ex);`
  - `void abi_host_post_key(int key);`
  - 7 个 native：`rt_version "()i"`、`rt_log "(*~)"`、`rt_time_us "()I"`、`in_poll "(i)i"`、`gfx_present "(iii)i"`、`gfx_tiles_load "(*~*~)i"`、`gfx_tiles_draw "(i)i"`

- [ ] **Step 1: 头文件**

`main/abi_host.h`：

```c
#pragma once

#include <stdbool.h>

#include "bsp_display.h"

/* 在 WAMR 模块名 "eeb" 下注册 ABI v0.1 的 7 个宿主函数。 */
bool abi_host_register(void);
/* 进入独占显示并启动 strip_pipe 之后调用：画图函数用它的面板尺寸。 */
void abi_host_set_display(const bsp_display_exclusive_t *ex);
/* 按键回调里调用，key 为 EEB_KEY_*；队列满则丢弃。 */
void abi_host_post_key(int key);
```

- [ ] **Step 2: 实现**

`main/abi_host.c`：

```c
/*
 * ABI v0.1 宿主实现（仅验证用）：7 个 native 函数注册在 wasm 模块名 "eeb" 下。
 * 所有 guest 指针都按（偏移, 长度, 对齐）校验后才转成宿主指针；校验失败时 WAMR 在模块
 * 实例上设置异常，本次 wasm 调用随即以 trap 结束。对齐检查不可省：Xtensa 上未对齐的
 * 16/32 位访问会触发 LoadStoreAlignment 异常，那是宿主崩溃而不是 guest trap。
 */
#include "abi_host.h"

#include <stdlib.h>
#include <string.h>

#include "eeb_abi_types.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "fastgfx.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "strip_pipe.h"
#include "wasm_export.h"

static bsp_display_exclusive_t s_ex;
static QueueHandle_t s_keyq;
static uint8_t  *s_tiles;              /* 内部 SRAM，EEB_MAX_TILES * 128 B */
static int       s_n_tiles;
static uint16_t  s_pal[16];
static uint16_t  s_line[EEB_CANVAS_W];
static bool      s_touch_down;
static int       s_touch_x, s_touch_y;
static int64_t   s_touch_polled_us;

static void *guest_ptr(wasm_exec_env_t env, uint32_t off, uint32_t size, uint32_t align)
{
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    if (off % align) {
        wasm_runtime_set_exception(inst, "eeb: misaligned pointer");
        return NULL;
    }
    if (!wasm_runtime_validate_app_addr(inst, off, size)) {
        return NULL;   /* WAMR 已设置 out of bounds 异常 */
    }
    return wasm_runtime_addr_app_to_native(inst, off);
}

static uint32_t n_rt_version(wasm_exec_env_t env) { (void)env; return EEB_ABI_VERSION; }

static void n_rt_log(wasm_exec_env_t env, const char *p, uint32_t n)
{
    (void)env;
    ESP_LOGI("guest", "%.*s", (int)n, p);
}

static int64_t n_rt_time_us(wasm_exec_env_t env) { (void)env; return esp_timer_get_time(); }

static int32_t n_in_poll(wasm_exec_env_t env, uint32_t out_off)
{
    eeb_event_t *out = guest_ptr(env, out_off, sizeof(eeb_event_t), 4);
    if (!out) {
        return 0;
    }
    const int64_t now = esp_timer_get_time();
    int key;
    if (s_keyq && xQueueReceive(s_keyq, &key, 0) == pdTRUE) {
        memset(out, 0, sizeof(*out));
        out->type = EEB_EVT_KEY;
        out->key = key;
        out->t_ms = (int32_t)(now / 1000);
        return 1;
    }
    if (now - s_touch_polled_us < 10000) {   /* 触摸最多 100 Hz 采样 */
        return 0;
    }
    s_touch_polled_us = now;
    bsp_touch_point_t tp;
    if (bsp_touch_read(&tp) != ESP_OK) {
        return 0;
    }
    const bool moved = tp.pressed && (abs((int)tp.x - s_touch_x) >= 2 || abs((int)tp.y - s_touch_y) >= 2);
    if (tp.pressed == s_touch_down && !moved) {
        return 0;
    }
    s_touch_down = tp.pressed;
    if (tp.pressed) {
        s_touch_x = tp.x;
        s_touch_y = tp.y;
    }
    memset(out, 0, sizeof(*out));
    out->type = EEB_EVT_TOUCH;
    out->pressed = tp.pressed;
    out->x = s_touch_x;
    out->y = s_touch_y;
    out->t_ms = (int32_t)(now / 1000);
    return 1;
}

static void fill_surface(int x0, int y0, int w, int h, uint16_t *buf, void *ctx)
{
    (void)x0; (void)w;
    fg_upscale2x_swap((const uint16_t *)ctx, EEB_CANVAS_W, y0 / 2, h / 2, buf);
}

static int32_t n_gfx_present(wasm_exec_env_t env, uint32_t fb_off, int32_t w, int32_t h)
{
    if (w != EEB_CANVAS_W || h != EEB_CANVAS_H) {
        wasm_runtime_set_exception(wasm_runtime_get_module_inst(env), "eeb: surface must be 233x233");
        return -1;
    }
    const uint16_t *fb = guest_ptr(env, fb_off, (uint32_t)(w * h * 2), 2);
    if (!fb) {
        return -1;
    }
    const int64_t t0 = esp_timer_get_time();
    if (strip_pipe_frame(0, s_ex.height, 0, s_ex.width, false, true, fill_surface, (void *)fb, NULL) != ESP_OK) {
        return -1;
    }
    return (int32_t)(esp_timer_get_time() - t0);
}

static int32_t n_gfx_tiles_load(wasm_exec_env_t env, const uint8_t *tiles, uint32_t tiles_len,
                                  const uint8_t *pal, uint32_t pal_len)
{
    (void)env;
    if (tiles_len == 0 || tiles_len % FG_TILE_BYTES || tiles_len > EEB_MAX_TILES * FG_TILE_BYTES ||
        pal_len != sizeof(s_pal)) {
        return -1;
    }
    if (!s_tiles) {
        s_tiles = heap_caps_malloc(EEB_MAX_TILES * FG_TILE_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    if (!s_tiles) {
        return -2;
    }
    memcpy(s_tiles, tiles, tiles_len);
    memcpy(s_pal, pal, sizeof(s_pal));
    s_n_tiles = (int)(tiles_len / FG_TILE_BYTES);
    return 0;
}

typedef struct {
    fg_tilemap_t       m;
    const fg_sprite_t *spr;
    int                n;
} tiles_ctx_t;

static void fill_tiles(int x0, int y0, int w, int h, uint16_t *buf, void *ctx)
{
    (void)x0; (void)w;
    const tiles_ctx_t *c = ctx;
    fg_render_strip_2x(&c->m, c->spr, c->n, EEB_CANVAS_W, y0 / 2, h / 2, s_line, buf);
}

/* 渲染时按索引读 s_tiles：任何越过已上传数量的索引都会读出界，必须在渲染前拒绝。 */
static bool indices_ok(const uint8_t *map, int n_map, const fg_sprite_t *spr, int n_spr)
{
    for (int i = 0; i < n_map; i++) {
        if (map[i] >= s_n_tiles) {
            return false;
        }
    }
    for (int i = 0; i < n_spr; i++) {
        if (spr[i].tile >= s_n_tiles) {
            return false;
        }
    }
    return true;
}

static int32_t n_gfx_tiles_draw(wasm_exec_env_t env, uint32_t f_off)
{
    wasm_module_inst_t inst = wasm_runtime_get_module_inst(env);
    const eeb_tile_frame_t *fp = guest_ptr(env, f_off, sizeof(eeb_tile_frame_t), 4);
    if (!fp) {
        return -1;
    }
    const eeb_tile_frame_t f = *fp;
    if (!s_tiles || f.map_w <= 0 || f.map_h <= 0 || f.map_w > 1024 || f.map_h > 64 ||
        f.n_spr < 0 || f.n_spr > EEB_MAX_SPRITES) {
        wasm_runtime_set_exception(inst, "eeb: bad tile frame");
        return -1;
    }
    const uint8_t *map = guest_ptr(env, (uint32_t)f.map_off, (uint32_t)(f.map_w * f.map_h), 1);
    const fg_sprite_t *spr = NULL;
    if (f.n_spr) {
        spr = guest_ptr(env, (uint32_t)f.spr_off, (uint32_t)(f.n_spr * sizeof(fg_sprite_t)), 2);
    }
    if (!map || (f.n_spr && !spr)) {
        return -1;
    }
    if (!indices_ok(map, f.map_w * f.map_h, spr, f.n_spr)) {
        wasm_runtime_set_exception(inst, "eeb: tile index out of range");
        return -1;
    }
    const tiles_ctx_t c = {
        .m = { s_tiles, s_pal, map, f.map_w, f.map_h, f.scroll_x, f.scroll_y },
        .spr = spr,
        .n = f.n_spr,
    };
    const int64_t t0 = esp_timer_get_time();
    if (strip_pipe_frame(0, s_ex.height, 0, s_ex.width, false, true, fill_tiles, (void *)&c, NULL) != ESP_OK) {
        return -1;
    }
    return (int32_t)(esp_timer_get_time() - t0);
}

static NativeSymbol s_natives[] = {
    { "rt_version",         (void *)n_rt_version,         "()i",     NULL },
    { "rt_log",           (void *)n_rt_log,           "(*~)",    NULL },
    { "rt_time_us",        (void *)n_rt_time_us,        "()I",     NULL },
    { "in_poll",          (void *)n_in_poll,          "(i)i",    NULL },
    { "gfx_present", (void *)n_gfx_present, "(iii)i",  NULL },
    { "gfx_tiles_load",    (void *)n_gfx_tiles_load,    "(*~*~)i", NULL },
    { "gfx_tiles_draw",   (void *)n_gfx_tiles_draw,   "(i)i",    NULL },
};

bool abi_host_register(void)
{
    if (!s_keyq) {
        s_keyq = xQueueCreate(8, sizeof(int));
    }
    return s_keyq && wasm_runtime_register_natives("eeb", s_natives, sizeof(s_natives) / sizeof(s_natives[0]));
}

void abi_host_set_display(const bsp_display_exclusive_t *ex)
{
    s_ex = *ex;
}

void abi_host_post_key(int key)
{
    if (s_keyq) {
        xQueueSend(s_keyq, &key, 0);
    }
}
```

- [ ] **Step 3: 按键接入**

`main/spike_main.c`：在 include 区加 `#include "bsp_button.h"` 与 `#include "eeb_abi_types.h"`；`app_main` 整体替换为：

```c
static void on_button(bsp_button_id_t id, bsp_button_event_t ev, void *user)
{
    (void)user;
    if (id == BSP_BUTTON_USER) {
        abi_host_post_key(ev == BSP_BUTTON_EVENT_LONG_PRESS ? EEB_KEY_LONG : EEB_KEY_SHORT);
    }
}

void app_main(void)
{
    /* 显示栈照常起来：内存占用接近真实固件，Part C 也需要它。 */
    if (bsp_display_start() == NULL) {
        ESP_LOGE(TAG, "BENCH,abort,display");
        return;
    }
    /* double_click_ms = 0：短按松手即上报，不等双击窗口。 */
    bsp_button_init(on_button, 1000, 0, NULL);
    xTaskCreatePinnedToCore(spike_task, "spike", 16384, NULL, 4, NULL, 1);
}
```

- [ ] **Step 4: 编译**

Run（在 `esp32/tests/spikes/wasm_host`）: `idf.py build`
Expected: 构建成功（此时尚无 demo，行为与 Task 11 相同）。

- [ ] **Step 5: Commit**

```bash
cd D:/projects/GitProjects/EEBadge
git add esp32/tests/spikes/wasm_host/main
git commit -m "feat(spike): ABI v0.1 host (events, surface present, tile engine present)"
```

---

### Task 13: 两个 demo 端到端测量（G3）

**Files:**
- Create: `esp32/tests/spikes/wasm_host/guest/bounce.c`
- Create: `esp32/tests/spikes/wasm_host/guest/scroller.c`
- Create: `esp32/tests/spikes/wasm_host/main/stage_demos.c`
- Modify: `esp32/tests/spikes/wasm_host/main/CMakeLists.txt`（整体替换）
- Modify: `esp32/tests/spikes/wasm_host/main/spike_main.c`（`spike_task` 整体替换）
- Modify: `esp32/docs/reports/2026-10-app-runtime-spikes.md`（第 3 节）

**Interfaces:**
- Consumes: Task 12 ABI、Task 4 kernels（scroller 复用场景生成）
- Produces: 日志 `BENCH,guest_fps,app=<bounce|scroller>,fps_x100=..,host_us=..`、`BENCH,demo,name=..,ok=..,frames=..,elapsed_ms=..`

- [ ] **Step 1: guest demo**

`guest/bounce.c`（模型 A：guest 自己画 233×233 帧缓冲）：

```c
#include "eeb_abi.h"
#include "guest_util.h"

#define W       EEB_CANVAS_W
#define H       EEB_CANVAS_H
#define N_BALLS 24
#define RUN_US  20000000

typedef struct {
    int x, y, dx, dy;
    uint16_t c;
} ball_t;

static uint16_t s_fb[W * H];
static ball_t   s_balls[N_BALLS];

static uint32_t rnd(uint32_t *s)
{
    *s = *s * 1664525u + 1013904223u;
    return *s >> 8;
}

static void fill_rect(int x, int y, int w, int h, uint16_t c)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > W) { w = W - x; }
    if (y + h > H) { h = H - y; }
    for (int j = 0; j < h; j++) {
        uint16_t *p = s_fb + (y + j) * W + x;
        for (int i = 0; i < w; i++) {
            p[i] = c;
        }
    }
}

EEB_EXPORT("main_loop") int32_t main_loop(void)
{
    if (eeb_rt_version() != EEB_ABI_VERSION) {
        eeb_log("BENCH,guest,abi_mismatch=1");
        return -1;
    }
    uint32_t seed = 7;
    for (int i = 0; i < N_BALLS; i++) {
        s_balls[i].x = (int)(rnd(&seed) % (W - 16));
        s_balls[i].y = (int)(rnd(&seed) % (H - 16));
        s_balls[i].dx = 1 + (int)(rnd(&seed) % 3);
        s_balls[i].dy = 1 + (int)(rnd(&seed) % 3);
        s_balls[i].c = (uint16_t)rnd(&seed);
    }
    int px = W / 2, py = H / 2, frames = 0, win_frames = 0;
    int64_t host_us = 0;
    const int64_t t_start = eeb_rt_time_us();
    int64_t t_win = t_start;
    for (;;) {
        eeb_event_t e;
        while (eeb_in_poll(&e)) {
            if (e.type == EEB_EVT_KEY) {
                return frames;
            }
            if (e.type == EEB_EVT_TOUCH && e.pressed) {
                px = e.x / 2;
                py = e.y / 2;
            }
        }
        for (int y = 0; y < H; y++) {
            const uint16_t c = (uint16_t)(((y * 31 / H) << 11) | 0x0010);
            uint16_t *row = s_fb + y * W;
            for (int x = 0; x < W; x++) {
                row[x] = c;
            }
        }
        for (int i = 0; i < N_BALLS; i++) {
            ball_t *b = &s_balls[i];
            b->x += b->dx;
            b->y += b->dy;
            if (b->x < 0 || b->x > W - 16) { b->dx = -b->dx; b->x += 2 * b->dx; }
            if (b->y < 0 || b->y > H - 16) { b->dy = -b->dy; b->y += 2 * b->dy; }
            fill_rect(b->x, b->y, 16, 16, b->c);
        }
        fill_rect(px - 8, py - 8, 16, 16, 0xFFFF);
        host_us += eeb_gfx_present(s_fb, W, H);
        frames++;
        win_frames++;
        const int64_t now = eeb_rt_time_us();
        if (now - t_win >= 2000000) {
            gu_report_fps("bounce", win_frames, now - t_win, host_us);
            win_frames = 0;
            host_us = 0;
            t_win = now;
        }
        if (now - t_start >= RUN_US) {
            return frames;
        }
    }
}
```

`guest/scroller.c`（模型 B：宿主瓦片引擎，接近横版过关的渲染负载）：

```c
#include <stdint.h>

#include "eeb_abi.h"
#include "guest_util.h"
#include "kernels.h"

#define RUN_US 20000000

static k_scene_t s_scene;

EEB_EXPORT("main_loop") int32_t main_loop(void)
{
    if (eeb_rt_version() != EEB_ABI_VERSION) {
        eeb_log("BENCH,guest,abi_mismatch=1");
        return -1;
    }
    k_scene_init(&s_scene);
    if (eeb_gfx_tiles_load(s_scene.tiles, (int32_t)sizeof(s_scene.tiles),
                             s_scene.pal, (int32_t)sizeof(s_scene.pal)) != 0) {
        eeb_log("BENCH,guest,upload_failed=1");
        return -1;
    }
    eeb_tile_frame_t f;
    fg_tilemap_t m;
    int frames = 0, win_frames = 0, hero_x = -1, hero_y = -1;
    int64_t host_us = 0;
    const int64_t t_start = eeb_rt_time_us();
    int64_t t_win = t_start;
    for (;;) {
        eeb_event_t e;
        while (eeb_in_poll(&e)) {
            if (e.type == EEB_EVT_KEY) {
                return frames;
            }
            if (e.type == EEB_EVT_TOUCH && e.pressed) {
                hero_x = e.x / 2 - 8;
                hero_y = e.y / 2 - 8;
            }
        }
        k_scene_step(&s_scene, frames, &m);
        if (hero_x >= 0) {
            s_scene.spr[0].x = (int16_t)hero_x;
            s_scene.spr[0].y = (int16_t)hero_y;
        }
        f.map_off = (int32_t)(uintptr_t)s_scene.map;
        f.map_w = K_MAP_W;
        f.map_h = K_MAP_H;
        f.scroll_x = m.scroll_x;
        f.scroll_y = m.scroll_y;
        f.spr_off = (int32_t)(uintptr_t)s_scene.spr;
        f.n_spr = K_NSPR;
        host_us += eeb_gfx_tiles_draw(&f);
        frames++;
        win_frames++;
        const int64_t now = eeb_rt_time_us();
        if (now - t_win >= 2000000) {
            gu_report_fps("scroller", win_frames, now - t_win, host_us);
            win_frames = 0;
            host_us = 0;
            t_win = now;
        }
        if (now - t_start >= RUN_US) {
            return frames;
        }
    }
}
```

- [ ] **Step 2: 宿主阶段**

`main/stage_demos.c`：

```c
#include "stages.h"

#include "abi_host.h"
#include "bench.h"
#include "bsp_display.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "strip_pipe.h"
#include "wamr_host.h"

WH_EMBED(bounce);
WH_EMBED(scroller);

static const char *TAG = "stage_demos";

static void run_demo(const char *name, const uint8_t *aot, size_t len)
{
    wh_guest_t g;
    bench_mem_log("demo_before");
    if (!wh_guest_load(&g, name, aot, len)) {
        return;
    }
    uint32_t argv[1] = { 0 };
    const int64_t t0 = esp_timer_get_time();
    const bool ok = wh_guest_call(&g, "main_loop", 0, argv);
    ESP_LOGI(TAG, "BENCH,demo,name=%s,ok=%d,frames=%d,elapsed_ms=%lld",
             name, ok, (int)argv[0], (long long)((esp_timer_get_time() - t0) / 1000));
    wh_guest_unload(&g);
    bench_mem_log("demo_after");
}

void stage_demos(void)
{
    bsp_display_exclusive_t ex;
    if (bsp_display_exclusive_begin(BSP_DISPLAY_EXCL_PAUSE_LVGL, &ex) != ESP_OK) {
        ESP_LOGE(TAG, "BENCH,skip,demos_exclusive");
        return;
    }
    if (strip_pipe_start(&ex) != ESP_OK) {
        bsp_display_exclusive_end();
        ESP_LOGE(TAG, "BENCH,skip,demos_pipe");
        return;
    }
    abi_host_set_display(&ex);
    ESP_LOGI(TAG, "BENCH,demo_start,name=bounce");
    run_demo("bounce", WH_EMBED_PTR(bounce), WH_EMBED_LEN(bounce));
    ESP_LOGI(TAG, "BENCH,demo_start,name=scroller");
    run_demo("scroller", WH_EMBED_PTR(scroller), WH_EMBED_LEN(scroller));
    strip_pipe_stop();
    bsp_display_exclusive_end();
}
```

- [ ] **Step 3: 接入**

`main/CMakeLists.txt` 整体替换为：

```cmake
idf_component_register(
    SRCS "spike_main.c" "wamr_host.c" "abi_host.c"
         "stage_hello.c" "stage_kernels.c" "stage_faults.c" "stage_demos.c"
    INCLUDE_DIRS "." "../guest/include"
    REQUIRES wasm-micro-runtime bsp_eebadge bench fastgfx strip_pipe esp_timer
    EMBED_FILES "embed/hello.aot" "embed/kernels.aot" "embed/kernels_nobc.aot"
                "embed/faults.aot" "embed/bounce.aot" "embed/scroller.aot")
```

`spike_task` 整体替换为：

```c
static void spike_task(void *arg)
{
    (void)arg;
    bench_mem_log("spike_boot");
    if (!wh_runtime_init() || !abi_host_register()) {
        ESP_LOGE(TAG, "BENCH,abort,wamr_init");
        vTaskDelete(NULL);
    }
    bench_mem_log("wamr_ready");
    stage_hello();
    stage_kernels();
    stage_faults();
    stage_demos();
    ESP_LOGI(TAG, "BENCH,done");
    stage_spin();
    ESP_LOGI(TAG, "BENCH,spin_done");
    vTaskDelete(NULL);
}
```

- [ ] **Step 4: 构建并上板 【需人工】**

```powershell
wsl bash guest/build.sh hello kernels faults bounce scroller
idf.py build
idf.py -p <PORT> flash
powershell -NoProfile -File ../../../tools/serial_capture.ps1 -Port <PORT> -Seconds 150 > build/spike_demos.log
python ../../../tools/bench_parse.py build/spike_demos.log
```

人工操作与观察：
1. 日志出现 `BENCH,demo_start,name=bounce`：屏幕上 24 个彩色方块弹跳、蓝紫渐变背景；手指按住拖动，白方块跟随。约 10 秒后**短按 KEY**，demo 应立即结束（`BENCH,demo,name=bounce,...`）。
2. `BENCH,demo_start,name=scroller`：横向滚动的瓦片世界与圆形精灵；触摸处出现并停留一个精灵。**不要按键**，等 20 秒自然结束。
3. 两个 demo 期间无错行、无花屏；结束后 UI 恢复。

Expected：`### guest_fps` 表有 bounce、scroller 两组数据；`### demo` 两行 `ok=1`。

- [ ] **Step 5: 填报告第 3 节**

```markdown
## 3. ABI 端到端（Part C）

| demo | 模型 | fps（稳定窗口的中位数） | 宿主每帧 us（host_us） | guest 每帧 us（1e6/fps − host_us） |
|---|---|---|---|---|
| bounce | A：guest 帧缓冲 + 宿主 2x 放大 | | | |
| scroller | B：宿主瓦片引擎 | | | |

- 触摸跟随：bounce（是/否），scroller（是/否）；KEY 退出：（是/否，延迟感受）
- demo 前后内存差：int … B，psram … B

| Gate | 结论 | 依据 |
|---|---|---|
| G3a | | |
| G3b | | |
| G3c | | |
```

- [ ] **Step 6: 恢复生产固件 【需人工】**

在 `esp32/`：`idf.py build` 后 `idf.py -p <PORT> flash`。Expected: 设备回到正常 UI，素材仍在（分区表未变）。

- [ ] **Step 7: Commit**

```bash
cd D:/projects/GitProjects/EEBadge
git add esp32/tests/spikes/wasm_host esp32/docs/reports/2026-10-app-runtime-spikes.md
git commit -m "feat(spike): end-to-end ABI demos (surface and tile models); report section 3"
```

---

### Task 14: 结论与决策

**Files:**
- Modify: `esp32/docs/reports/2026-10-app-runtime-spikes.md`（第 4 节）

- [ ] **Step 1: 汇总 Gate 表**

在第 4 节开头放一张 G1a–G3c 的总表（结论 + 一句依据），不重复细节。

- [ ] **Step 2: 按下列决策规则写结论（每条给出"选择 + 数据依据"）**

1. **游戏图形模型：**
   - scroller ≥ 30 fps 且 `native_int(tiles) < aot_bc(tiles)` 明显（比值 > 1.3）→ 正式 ABI 以"宿主瓦片/精灵引擎"为主（模型 B），模型 A 作为自绘后备；
   - 若 `aot_bc(tiles)` 与 native 接近（比值 ≤ 1.3）→ 瓦片引擎可做成 guest SDK 库，ABI 只保留 surface 提交（接口更少、更稳）；
   - 若两者都 < 20 fps → 列出瓶颈（传输 = `raw` 上限；渲染 = render_us），给出方向：圆形裁剪（见 `raw circle` 收益）、局部刷新、逻辑分辨率降为 155×155（3x）。
2. **独占模式：** 以 G1b/G1c/G1d 选择 KEEP 或 PAUSE 作为 runtime 默认；若 KEEP 内存不足，写明必须 PAUSE，且触摸走 `bsp_touch_read()`。
3. **条带流水线：** 以 `serial` vs `pipe` 的差异说明是否保留推屏任务。
4. **WAMR 安全：**
   - G2d 通过 → 看门狗用 `wasm_runtime_terminate`；
   - G2d 不通过 → 写明后备方案候选：AOT 编译加 `--enable-multi-thread`（若 Step 5 证明有效）、或看门狗超时后整机软重启回 Launcher；
   - MEMPROT：写明关闭的影响（S3 PMS 失效范围）与 G2e 证据，列为**待产品负责人拍板**的决策项。
5. **内存预算：** 用 `mem` 数据写出游戏运行时可用的内部 SRAM 与 PSRAM（`excl_pause`、`demo_before` 时的 free / largest），给后续"资源预算"设计用。

- [ ] **Step 3: 后续计划清单（本计划不做，逐条一句话）**

- 子系统架构规格：宿主集成 API、移植层（必选/可选能力）、资源预算与降级（附录 A.7）；
- 正式 ABI v1：少量固定入口 + 按服务编号扩展、每个服务独立版本与能力协商；纳入音频输出、**麦克风输入（吹气检测等）**、IMU（`app_snapshot_motion_get`）、电量、设置、存储、网络、闹钟/通知；
- 安装包格式、分区调整（storage 拆出 app 区，需 USB 重刷，BLE OTA 迁移不了分区）、USB/BLE 安装（复用 ble_ota 分块与验签）；
- Launcher 接入与生命周期（暂停/恢复/退出、系统手势优先、看门狗）；
- UI 模式轻应用（番茄钟）：控件级 UI 与后台闹钟服务；
- 音频混音器（音调合成 + ADPCM/Opus）；
- PC 模拟器（基于现有 lv_sim_win 实现同一套 ABI）；
- 开放的商店协议与可自建的参考服务端（服务端按目标芯片统一编译 AOT）；
- SDK 打包、模板与文档。

- [ ] **Step 4: Commit**

```bash
git add esp32/docs/reports/2026-10-app-runtime-spikes.md
git commit -m "docs(report): app runtime spike conclusions and decisions"
```

---

## 自检记录（计划作者已完成）

- 覆盖：显示吞吐/往返/触摸（Task 5、7）、WAMR 基本可用/性能/故障/MEMPROT（Task 9–11）、ABI 端到端两种图形模型（Task 12–13）、结论（Task 14）；每个 Gate 都有对应的日志字段与报告位置。
- 类型一致性：`fg_sprite_t`（6 字节）在 fastgfx.h 定义并 `_Static_assert`；`eeb_event_t`（24）、`eeb_tile_frame_t`（28）在 eeb_abi_types.h 定义并断言；`sp_fill_fn` 签名在 strip_pipe.h 定义，bench 与 abi_host 的回调都按 `(int x0, int y0, int w, int h, uint16_t *buf, void *ctx)` 实现；`wh_guest_load` 四参数版本在 Task 9 定义并在 10、11、13 一致使用。
- 已知需要执行者现场确认的外部事实：Task 8 的上游 WAMR tag 与 `build_llvm.py` 参数、WASI SDK 下载文件名；Task 9 Step 1 的上游平台层现状与 Kconfig 选项名；Task 9 Step 7 是否需要 `wamr_build_compat.h`；Task 2 Step 4 的触摸结构体字段名（已核对 esp_lcd_touch 1.2.1：`x`、`y`、`strength`）。每处都给了核对方法与处理方式。
- 原创性：全文不出现参考过的第三方项目名称；WAMR 用上游官方正式版本，S3 适配 `wamr_esp32s3_memmap.c` 按 ESP-IDF 地址映射与 cache API 自行编写；ABI 入口名（`rt_version`、`rt_log`、`rt_time_us`、`in_poll`、`gfx_present`、`gfx_tiles_load`、`gfx_tiles_draw`）为本项目自定。

---

## 附录 A：调研总结（选型依据）

> 本附录记录调研结论与依据，**不列出参考过的具体第三方项目名称**（见 Global Constraints 的原创性约束）。只点名本项目直接依赖的官方上游组件。

### A.1 要解决的问题

- **开发者体验：** 开发者只拿 SDK（头文件 + 工具链 + 模拟器），不需要设备固件源码，就能写应用、打包成一个安装包，像给手机装应用一样装到设备上。应用可以分享、复用。
- **子系统形态：** 设备侧是一个**可嵌入的子系统**，插进任意 ESP-IDF 工程；不同硬件通过移植层适配。
- **首个目标设备：** EEBadge（ESP32-S3R8，8 MB 八线 PSRAM，16 MB Flash，CO5300 466×466 圆形 AMOLED（QSPI），CST820 触摸，ES8311 喇叭与麦克风，QMI8658 IMU，按键）。
- **两类典型应用：** 轻应用（番茄钟、表盘、互动小玩意、主题包）；稍重的游戏（横版过关类、倾斜控制类、吹气竞速类）。

### A.2 技术路线比较

| 路线 | 做法 | 优点 | 缺点 | 结论 |
|---|---|---|---|---|
| 原生代码动态加载 | 应用编译成 ELF 或位置无关代码，运行时重定位后执行（ESP-IDF 有官方 elf_loader 组件） | 性能最高，可直接用 C | 没有隔离，应用崩溃会拖垮整机；二进制和芯片架构绑定；ABI 靠符号表，难管理 | 不作为第三方应用格式 |
| **WebAssembly（WAMR AOT）** | 应用编译成 `.wasm`，再按目标芯片 AOT 成机器码；宿主通过导入函数提供能力 | 沙箱隔离（边界检查）；支持多种语言；同一份源码适配多种芯片；AOT 接近原生速度 | 有额外内存开销；跨边界调用有成本；AOT 要按芯片架构分别产出，且和运行时版本严格对齐 | **选定** |
| 脚本 / 字节码（JS、Lua、Python 等） | 设备上跑解释器，应用是脚本或字节码 | 门槛最低，天然安全 | 全屏游戏性能不够；解释器本身占内存 | 以后可以作为轻应用的补充 |
| 整机固件切换 | 每个"应用"都是一份完整固件，放在不同 OTA 分区，切换时重启 | 实现最简单 | 开发者要拿到整套工程，不满足"只用 SDK 开发" | 不采用 |

### A.3 现有开源方案的共性不足（即本项目的差异化方向）

调研了几类现有的开源方案：完整的 WASM 应用平台、官方 HMI 框架的动态运行时、ESP32 上带应用管理的"操作系统"、JS 组件运行时。它们的共性问题如下：

1. **多为"整机操作系统"形态。** 自带系统界面和主循环，很难作为子系统嵌进已有的产品固件；运行时层就算分层干净，工程上也往往打包成一个整体。
2. **分发绑定作者自营的云服务。** 商店服务端和设备通信协议不开放，第三方很难自建。
3. **缺少 PC 模拟器。** 开发必须有真机。
4. **应用能力不完整。** 应用侧普遍不开放网络和麦克风，也没有控件级 UI，"小程序"类应用很难做。
5. **只支持一种开发语言。** AOT 要求开发者在本地按芯片架构各编一份，而且要和固件运行时的版本严格对齐。
6. **有的动态运行时只执行一次 `main` 就退出。** 没有帧回调和输入投递，承载不了游戏；画布接口只有填充和打单点。
7. **安全链路不完整。** 包签名校验没接入安装路径；脚本可以绕过权限声明直接访问文件；没有看门狗。

**本项目的方向：** 可嵌入的子系统；开放的商店协议和可自建的服务端（由服务端统一按目标芯片编译 AOT）；PC 模拟器；轻应用 UI 与网络、麦克风能力；手机蓝牙安装。

### A.4 EEBadge 平台已确认的事实

- **内部 SRAM：** 约 222 KiB，最大连续空闲块实测 68–82 KB。刷屏走 PARTIAL 模式的 32 行 SRAM 条带，PSRAM 直接 DMA 会欠载错行。
- **PSRAM：** 8 MB。开了 XIP_FROM_PSRAM，固件（约 2 MB）会被拷进 PSRAM，取指和数据共用同一条八线总线。游戏运行时估计可用 3–4 MB，前提是系统释放壁纸和 GIF 缓存；以 Task 7 的 mem 数据为准。
- **Flash：** 16 MB，双 3 MiB OTA 分区加 9 MiB storage。storage 是裸的素材格式，没有文件系统。装应用要拆出应用分区，必须用 USB 重刷，BLE OTA 迁移不了分区。
- **屏幕：** CO5300 走 QSPI 80 MHz，一帧 434 KB，理论传输时间 ≥ 10.9 ms/帧。刷新区域要按 2 像素对齐，像素是大端 RGB565。
- **esp_lvgl_adapter：** 提供 dummy draw（LVGL 不出图，应用直接推屏）和 pause/resume。但它的"等待传输完成"只有一个事件位，同时有两次传输在进行时会被提前唤醒，所以需要用专门的推屏任务保证单次在途（Task 3）。
- **上游 WAMR：** 它的 ESP-IDF 平台层在 S3 + IDF 6.x 上不能把 AOT 代码放 PSRAM，需要自己写适配（背景第 6 条、Task 9 Step 2）。
- **MEMPROT：** `CONFIG_ESP_SYSTEM_MEMPROT` 要关闭，AOT 才能在 PSRAM 执行。这是安全取舍，待产品决策。
- **电源键：** 现有硬件读不到电源键的短按（MOS 管阈值问题），应用输入以触摸、用户键、IMU 为主。

### A.5 显示模式设计

- **UI 模式（默认）：** 宿主用 LVGL 实现控件和画布，应用**永远不直接接触 LVGL**，这样 ABI 不会随 LVGL 版本变动。系统状态栏、通知正常显示。
- **游戏模式（在 manifest 里声明）：** 独占显示。借鉴 8 位游戏机时代常见的"瓦片 + 调色板 + 逐行渲染"思路，宿主直接把画面渲染进内部 SRAM 条带，不经过 PSRAM 整帧缓冲。
  - 逻辑画布 233×233，放大 2 倍铺满 466。
  - 瓦片用 4bpp：256 块只要 32 KB，可以放进内部 SRAM。
- **系统抢占：** 低电量、闹钟、充电这类事件发生时，先暂停应用、退出独占，再由 LVGL 显示；处理完回到应用。系统手势和长按 KEY 永远先由宿主处理，再加看门狗兜底，保证用户一定能退出。
- **两种独占方式：** 保持 LVGL 运行（另外分配条带），或暂停 LVGL（借用它的 draw buffer）。以 Task 7 的数据决定默认用哪种。

### A.6 两类典型应用的资源评估（估算，待 Part C 实测）

**番茄钟**
- 资源：AOT 代码 30–80 KB，线性内存 64–128 KB，资源 20–50 KB，安装包 < 200 KB。
- 需要的能力：定时、画圆弧和文字（字体由宿主提供，含中文）、触摸和按键、提示音、KV 存储、时间。
- 难点不在资源，在**后台语义**：用户离开应用后到点还要提醒。需要系统级的闹钟/通知服务，由宿主负责响铃和重新拉起应用。RTC 的 INT 脚没有连线，深睡只能用芯片自己的定时唤醒。

**横版过关类游戏**

| 资源 | 格式 | 估算 |
|---|---|---|
| 瓦片（256 块 16×16） | 4bpp 调色板 | 32 KB |
| 角色、敌人、道具精灵（约 150 帧） | 4bpp | 约 30 KB |
| 视差背景（可选） | 压缩 | 50–200 KB |
| 关卡地图（8 关） | 每格 1 字节 | 约 32 KB |
| 音效（约 20 个） | ADPCM / Opus | 约 60 KB |
| 背景音乐 | 音调序列（Opus 约 400 KB / 3 分钟） | 10–50 KB |
| **安装包合计** | | **约 0.3–1 MB** |
| 运行时内存 | AOT 代码 + 线性内存 + 解码纹理 | **约 1–2 MB（PSRAM）** |

- 帧率：按条带渲染设计，目标 30 fps（G1a、G3a 验证）。
- 输入：圆屏小，虚拟手柄会挡住画面。建议用**倾斜控制方向 + 点击跳跃**，或者做成自动跑酷。

**吹气竞速类游戏**
- 用麦克风按帧计算能量（RMS）来检测吹气，CPU 开销可以忽略。
- 需要 ABI 提供**麦克风输入服务**（v0.1 没有，纳入 v1），并在 manifest 里声明权限。

### A.7 做成子系统需要考虑的问题（设计清单）

1. **与宿主固件的边界（最关键）**
   - 主循环、任务、CPU 核归谁：子系统运行在宿主给的任务里，不接管 `app_main`。
   - 屏幕交接：进入独占、退出独占、系统弹窗抢占。
   - 输入优先级：系统手势和系统按键永远先由宿主处理。
   - 其他需要协调的：音频混音、电源和休眠、共享 I2C 总线。
   - 内存预算：宿主给子系统分多少内部 SRAM 和 PSRAM，分配失败怎么降级。
   - 存储分区。
   - **宿主集成 API：** `init(config, ports)`、`install/uninstall/list`、`launch/suspend/resume/stop`，外加事件回调和状态查询。它直接决定"插进任意 ESP32 工程"能不能成立。
2. **移植层**
   - 必选的要少：显示（推像素、像素格式、尺寸）、输入、时钟、块存储、内存分配器。
   - 可选的靠能力声明：音频输出和输入、IMU、振动、网络。缺失的能力由平台层提供"不可用"实现，服务集合保持完整。
   - 提供两套参考适配：一套基于 `esp_lcd` + `esp_lvgl_adapter`，一套只用裸 `esp_lcd`。
3. **ABI 与兼容**
   - 少量固定入口，能力按服务编号扩展；每个服务单独带版本号，做能力协商。
   - 统一用逻辑坐标，资源用句柄引用，事件用固定长度结构。
   - 定好冻结策略，配一套一致性测试，用来认证设备是否兼容。
4. **安全**
   - 强制边界检查。
   - 看门狗必须能打断纯计算的死循环（G2d）。
   - MEMPROT 的取舍要有人拍板。
   - 资源配额：内存、存储、CPU 时间。
   - manifest 声明权限，安装前做预检。
   - 签名链：开发者签名、商店签名、吊销机制。
   - AOT 是原生机器码，签名只能证明来源，不能证明安全。
5. **分发**
   - 开发者上传 `.wasm`，由商店服务端按目标芯片统一编译 AOT，保证和设备运行时版本对齐。
   - 开放商店协议，提供可自建的参考服务端。
   - 安装渠道：USB、手机蓝牙、Wi-Fi，支持离线安装。
   - 事务式安装和失败回滚，空间不足时给出提示。
6. **开发体验**
   - PC 模拟器（复用现有 `lv_sim_win` 实现同一套 ABI）。
   - C/C++ 先上，以后再加其他能编译到 WASM 的语言。
   - 项目模板、日志、截图、输入注入。
7. **轻应用 UI**
   - 声明式控件或受限的控件代理，加上网络服务，"小程序"类应用才能成立。

### A.8 命名

- 中间层与接口命名为 TinyRT（Tiny Runtime），接口前缀 `tinyrt_`；面向用户的商城和社区品牌另定。
- 定名时查重要覆盖这些渠道：
  - 网络搜索；
  - GitHub 用户名和组织名；
  - npm、PyPI 包名；
  - 域名；
  - 中国商标网第 9 类（软件）和第 42 类（在线服务）、USPTO。
- 避免使用与知名游戏相近的前缀、字体或视觉元素。

### A.9 原创性原则

- 可以参考现有方案的思路和经验教训，但代码、文档、命名、ABI 入口名以及其他独有的设计标识都由本项目自己编写。
- 只依赖官方上游组件（ESP-IDF、LVGL、esp_lvgl_adapter、WAMR、WASI SDK），并遵守它们的许可证，保留它们的版权声明。
- 仓库内（代码、注释、文档、提交信息）不出现参考过的第三方项目名称。
