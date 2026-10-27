/*
 * EEBadge 的 BSP
 *
 * 自己写的板级支持包。板上所有外设都归它管 —— 屏幕（CO5300 AMOLED 走 QSPI +
 * LVGL adapter）、电容触摸、IMU、RTC、音频 codec、PMIC、用户按键 —— 每个都用
 * 一小组高层 API 暴露出去。不依赖微雪的 BSP。
 *
 * 这个头文件只是个汇总入口，本身不声明任何东西：每个外设一个头文件，与实现文件
 * 一一对应（bsp_display.h ↔ bsp_display.c，等等）。
 *
 * 想少拉一点东西进来时，直接 include 需要的那个即可 —— 比如只用电量的代码
 * include "bsp_pmic.h"，就不会顺带把 LVGL 拖进自己的翻译单元。
 *
 * 这里是稳定的、与具体板子无关的 API。引脚、尺寸、装了哪些控制器都在选中的板型
 * 配置里（components/bsp_eebadge/boards/<board>/board.h），属于 BSP 实现的私有
 * 信息 —— BSP 之上的调用方绝不该依赖它们。
 */
#pragma once

#include "bsp_audio.h"
#include "bsp_button.h"
#include "bsp_display.h"
#include "bsp_imu.h"
#include "bsp_pmic.h"
#include "bsp_rtc.h"
#include "bsp_haptic.h"
#include "bsp_acc_port.h"
