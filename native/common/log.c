/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "log.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

static pthread_mutex_t g_log_lock = PTHREAD_MUTEX_INITIALIZER;

int64_t slimvine_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t) ts.tv_sec * 1000000000LL + (int64_t) ts.tv_nsec;
}

void slimvine_log(const char *fmt, ...) {
    char line[2048];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    if ((size_t) n >= sizeof(line) - 1) {
        n = (int) sizeof(line) - 2;
    }
    line[n++] = '\n';
    line[n] = 0;
    pthread_mutex_lock(&g_log_lock);
    fwrite(line, 1, (size_t) n, stderr);
    fflush(stderr);
    pthread_mutex_unlock(&g_log_lock);
}
