#pragma once

/*
 * 启动 PMIC 监控任务。没有 PMIC 应答时安静退出。
 *
 * 它同时拥有 AXP2101 的一次性 DIY 配置（充电电流、电源键长按时长、低电保护）——
 * 那些都是产品决策，不是芯片属性，所以不放在 BSP。参数和它喂的通道都在
 * task_pmic.c 顶部。
 */
void task_pmic_start(void);
