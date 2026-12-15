/* SPDX-License-Identifier: MIT
 * servo_out.h - optional PCA9685 servo output of the arm's six joints (see servo_out.c). NOT TESTED ON HARDWARE.
 */
#ifndef VR_SERVO_OUT_H
#define VR_SERVO_OUT_H
int servo_start(const char *how);     /* "dry" prints the pulses; anything else writes /dev/i2c1 (QNX). 0 ok */
int servo_count(int ch, double v);    /* channel 0-4: servo angle (rad, 0 = centre); 5: gripper opening (m) -> off-count */
#endif
