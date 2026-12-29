/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SLIMVINE_LOG_H
#define SLIMVINE_LOG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int64_t slimvine_now_ns(void);
void slimvine_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#ifdef __cplusplus
}
#endif

#endif
