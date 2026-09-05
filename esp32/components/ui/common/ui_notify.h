/*
 * ui_notify — 投递给「当前页」的通知 id。
 *
 * 为什么单独一个头文件而不直接用 app_event_id_t：页面因此不需要 include
 * app_bridge.h，也就不需要知道通知是从 esp_event 来的还是从别处来的。
 * app_event_id_t -> ui_notify_id_t 的映射只存在于 ui.c 一处。
 *
 * 只有「必须投给当前页」的广播才走这里——页面自己无法知道自己是不是当前页，
 * 这个分发只能由页面管理器做。数据更新（电量、时间）不在这里：页面直接读快照
 * 或由 setter 喂，不需要经过当前页分发。
 */
#pragma once

typedef enum {
    UI_NOTIFY_LANG_CHANGED = 1,   /*!< 界面语言已切换，需刷新文本与字体 */
    UI_NOTIFY_SETTINGS_CHANGED,   /*!< 设置项被非 UI 来源改变（暂无发送方） */
    UI_NOTIFY_KEY_SHORT,
    UI_NOTIFY_KEY_DOUBLE,
    UI_NOTIFY_KEY_LONG,
    UI_NOTIFY_ASSETS_CHANGED,     /*!< 素材目录变了（蓝牙传进来一个/删掉一个），
                                       显示素材的页面要丢掉解码缓存并重建 */
} ui_notify_id_t;
