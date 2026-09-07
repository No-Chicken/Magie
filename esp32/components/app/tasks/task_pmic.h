#pragma once

/*
 * 启动 PMIC 监控任务，负责 IRQ/轮询采集、快照发布和状态事件。
 * 启动入口应先调用 svc_power_init() 应用电源策略；配置失败不阻止采集。
 * PMIC 初始化失败时记录错误并退出任务。
 */
void task_pmic_start(void);
