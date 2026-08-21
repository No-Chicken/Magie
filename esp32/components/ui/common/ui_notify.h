/*
 * ui_notify — 投递给「当前页」的通知 id。
 *
 * 为什么单独一个头文件而不直接用 app_event_id_t：页面因此不需要 include
 * app_bridge.h，也就不需要知道通知是从 esp_event 来的还是从别处来的。
 * app_event_id_t -> ui_notify_id_t 的映射只存在于 ui.c 一处。
 *
 * 两类刷新的分界（见设计文档）：
 *  - 数据更新（计数、电量、时间）走 app_bridge 的 UI 队列 + 页面 setter，
 *    永远不加通知 id；
 *  - 只有「必须投给当前页」的广播才走这里 —— 页面自己无法知道自己是不是
 *    当前页，这个分发只能由页面管理器做。
 */
#pragma once

typedef enum {
    UI_NOTIFY_LANG_CHANGED = 1,   /*!< 界面语言已切换，需刷新文本与字体 */
    UI_NOTIFY_SETTINGS_CHANGED,   /*!< 设置项被非 UI 来源改变（暂无发送方） */
} ui_notify_id_t;
