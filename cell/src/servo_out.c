/* SPDX-License-Identifier: MIT
 * servo_out.c - optional hardware output: the six joints of our scaled arm as hobby-servo pulses on a PCA9685 PWM
 * board over I2C, mapped the way the QNX Baby Robot Arm's arm_controller does it (cell/BABY_ARM.md): channel 0 base,
 * 1 shoulder, 2 elbow, 3 wrist pitch, 4 wrist roll, 5 gripper; 50 Hz; angle -> percent of the servo span -> off-count
 * between the per-servo limits, written as on=500, off=count. Our own implementation (no code copied).
 *
 * NOT TESTED ON HARDWARE: we have no arm. Off unless vr_cell is started with --servo-out (I2C, QNX only) or
 * --servo-out dry (prints the pulses, any OS). Runs in its own 50 Hz thread at normal priority; the 1 kHz loop never
 * waits for it.
 */
#include "servo_out.h"
#include "arm.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>
#ifdef __QNXNTO__
#include <devctl.h>
#include <hw/i2c.h>
#endif

#define PCA_ADDR 0x40
#define R_MODE1 0x00
#define R_MODE2 0x01
#define R_PRESCALE 0xFE
#define R_LED0_ON_L 0x06
#define R_ALL_OFF_H 0xFD

static const int PULSE_MIN[6] = { 602, 602, 602, 602, 602, 620 };     /* off-counts per servo (their arm_control.py) */
static const int PULSE_MAX[6] = { 1012, 1012, 1012, 1012, 1012, 930 };
static const double SPAN_DEG[6] = { 270, 270, 270, 180, 180, 180 };
#define GRIP_PCT_CLOSED 15.0                /* their gripper safety window (start_robot.sh) */
#define GRIP_PCT_OPEN   65.0
#define GRIP_OPEN_M     0.11                /* our widest finger opening (VS_F_MAXOPEN) maps to the open end */

static int mode_dry;
/* owner Dec 14: the latest pulses, sent in the joints telemetry so the page can show what this process drives */
static pthread_mutex_t last_mx = PTHREAD_MUTEX_INITIALIZER; static int last_c[6], have_last;
int servo_last(int c[6]) { pthread_mutex_lock(&last_mx); int h = have_last; if (h) memcpy(c, last_c, sizeof last_c); pthread_mutex_unlock(&last_mx); return h; }
#ifdef __QNXNTO__
static int fd = -1;
#endif

#ifdef __QNXNTO__
static int i2c_write(unsigned char reg, unsigned char val)
{
    struct { i2c_send_t h; unsigned char b[2]; } m;
    m.h.slave.addr = PCA_ADDR; m.h.slave.fmt = I2C_ADDRFMT_7BIT; m.h.len = 2; m.h.stop = 1;
    m.b[0] = reg; m.b[1] = val;
    return devctl(fd, DCMD_I2C_SEND, &m, sizeof m, NULL) == EOK ? 0 : -1;
}
#else
static int i2c_write(unsigned char reg, unsigned char val) { (void)reg; (void)val; return -1; }
#endif

/* joint angle (rad, servo convention: 0 = centre) -> off-count; gripper from its opening in metres */
int servo_count(int ch, double v)
{
    double pct;
    if (ch == 5) {
        double f = v / GRIP_OPEN_M; if (f < 0) f = 0; if (f > 1) f = 1;
        pct = GRIP_PCT_CLOSED + f * (GRIP_PCT_OPEN - GRIP_PCT_CLOSED);
    } else {
        double half = SPAN_DEG[ch] / 2 * M_PI / 180;
        if (v > half) v = half;
        if (v < -half) v = -half;
        pct = (v + half) / (2 * half) * 100;
    }
    return (int)(PULSE_MIN[ch] + pct / 100 * (PULSE_MAX[ch] - PULSE_MIN[ch]));
}

/* our joint angles -> their servo radians (BABY_ARM.md): base relative to facing -y, shoulder sign flipped */
static void to_servo(const double q[6], double s[6])
{
    double b = q[0] + M_PI / 2; while (b > M_PI) b -= 2 * M_PI; while (b < -M_PI) b += 2 * M_PI;
    s[0] = b; s[1] = -q[1]; s[2] = q[2]; s[3] = q[3]; s[4] = q[4]; s[5] = q[5];
}

static void set_channel(int ch, int count)
{
    unsigned char r = (unsigned char)(R_LED0_ON_L + 4 * ch);
    i2c_write(r, 500 & 0xFF); i2c_write(r + 1, 500 >> 8);
    i2c_write(r + 2, (unsigned char)(count & 0xFF)); i2c_write(r + 3, (unsigned char)(count >> 8));
}

static void *servo_thread(void *arg)
{
    (void)arg;
    struct timespec ts = { 0, 20000000 };     /* 50 Hz, like their controller */
    int k = 0, enabled = 0;
    for (;;) {
        nanosleep(&ts, NULL);
        double q[6], s[6]; v3 t; int g;
        arm_snapshot6(q, &t, &g);
        to_servo(q, s);
        int c[6]; for (int i = 0; i < 6; i++) c[i] = servo_count(i, s[i]);
        pthread_mutex_lock(&last_mx); memcpy(last_c, c, sizeof c); have_last = 1; pthread_mutex_unlock(&last_mx);
        if (mode_dry) {
            if (k++ == 0)                       /* once: the pulses now go out in the joints telemetry */
                printf("SERVO dry ch0..5 off-counts %d %d %d %d %d %d (on=500, 50 Hz)\n", c[0], c[1], c[2], c[3], c[4], c[5]);
            fflush(stdout);
            continue;
        }
        for (int i = 0; i < 6; i++) set_channel(i, c[i]);
        if (!enabled) { i2c_write(R_ALL_OFF_H, 0x00); enabled = 1; }   /* every channel valid first, then outputs on */
    }
    return NULL;
}

int servo_start(const char *how)
{
    mode_dry = how && !strcmp(how, "dry");
    if (!mode_dry) {
#ifdef __QNXNTO__
        fd = open("/dev/i2c1", O_RDWR);
        if (fd < 0) { perror("servo-out: /dev/i2c1"); return -1; }
        unsigned speed = 100000; devctl(fd, DCMD_I2C_SET_BUS_SPEED, &speed, sizeof speed, NULL);
        i2c_write(R_ALL_OFF_H, 0x10);                         /* all outputs full-off while we set up */
        i2c_write(R_MODE2, 0x04 | 0x20);                      /* totem-pole outputs */
        i2c_write(R_MODE1, 0x01);                             /* respond to all-call, oscillator on */
        usleep(5000);
        int prescale = (int)floor(25000000.0 / 4096.0 / 50.0 - 1.0 + 0.5);   /* 50 Hz -> 121 */
        i2c_write(R_MODE1, 0x11);                             /* sleep to change the prescaler */
        i2c_write(R_PRESCALE, (unsigned char)prescale);
        i2c_write(R_MODE1, 0x01); usleep(5000); i2c_write(R_MODE1, 0x81);   /* wake, restart */
#else
        fprintf(stderr, "servo-out: I2C output is QNX only; use --servo-out dry\n");
        return -1;
#endif
    }
    pthread_t th;
    return pthread_create(&th, NULL, servo_thread, NULL) == 0 ? 0 : -1;
}
