#pragma once

/*
 * 启动 IMU 采样任务。没有 IMU 应答时安静退出。
 *
 * 轮询式——这块板子没有把芯片的中断脚接出来。它自己拥有 bsp_imu_init()，因为采样率
 * 是这个任务的决定。采样率、摇一摇的调参、以及它喂哪两条通道，都在 task_imu.c 顶部。
 */
void task_imu_start(void);
