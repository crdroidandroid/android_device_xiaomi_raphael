/*
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#ifdef __ANDROID__
#include <android/log.h>
#define GFLOG(prio, ...) __android_log_print(ANDROID_LOG_##prio, "goodix_fp", __VA_ARGS__)
#else
#include <stdio.h>
#define GFLOG(prio, fmt, ...) fprintf(stderr, #prio " goodix_fp: " fmt "\n", ##__VA_ARGS__)
#endif
