#pragma once
#include <stdbool.h>
/* 初始化阶段串行访问；初始化后由设置服务拥有。
 * 主机冷启动测试在没有服务任务运行时重置就绪状态。 */
extern bool svc_settings_ready;
