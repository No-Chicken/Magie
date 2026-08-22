#pragma once

/*
 * Start the IMU sampling task (polled -- the part's interrupt pins are
 * unconnected on this board). Rate is set by IMU_RATE in task_imu.c.
 *
 * Feeds two channels: app_snapshot_motion_publish() with every sample, for
 * consumers that want the latest value when they draw, and APP_EVT_SHAKE when the
 * sample stream looks like a deliberate shake.
 *
 * Owns bsp_imu_init(): the sample rate is this task's decision, so it is the
 * thing that should be configuring the sensor. Exits quietly if no IMU responds.
 */
void task_imu_start(void);
