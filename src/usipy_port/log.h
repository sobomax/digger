#pragma once

#include "public/usipy_platform.h"

#define USIPY_LOL_INFO 0
#define USIPY_LOL_ERR  1

#define USIPY_LOGI(tag, fmt, args...) \
  usipy_log_write(USIPY_LOL_INFO, tag, fmt, ## args)
#define USIPY_LOGE(tag, fmt, args...) \
  usipy_log_write(USIPY_LOL_ERR, tag, fmt, ## args)

/*
 * Debug logging: compiled and checked always, written only in a build with
 * USIPY_DEBUG_LOG defined to non-zero.
 */
#ifndef USIPY_DEBUG_LOG
#define USIPY_DEBUG_LOG 0
#endif
#define USIPY_LOGD(tag, fmt, args...) do { \
    if (USIPY_DEBUG_LOG) \
        usipy_log_write(USIPY_LOL_INFO, tag, fmt, ## args); \
  } while (0)
