/* SPDX-License-Identifier: MIT
 * burn - stands in for a runaway program next to our arm loops: N threads spinning at normal priority for S seconds.
 *   burn [threads] [seconds]  */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
static volatile int stop; static volatile unsigned long sink;
static void *spin(void *a) { (void)a; unsigned long x = 1; while (!stop) x = x * 6364136223846793005ul + 1; sink = x; return NULL; }
int main(int argc, char **argv)
{
    int n = argc > 1 ? atoi(argv[1]) : 4, s = argc > 2 ? atoi(argv[2]) : 300;
    pthread_t th[64]; if (n > 64) n = 64;
    for (int i = 0; i < n; i++) pthread_create(&th[i], NULL, spin, NULL);
    struct timespec ts = { s, 0 }; nanosleep(&ts, NULL); stop = 1;
    for (int i = 0; i < n; i++) pthread_join(th[i], NULL);
    printf("burn: %d threads for %d s\n", n, s); return 0;
}
