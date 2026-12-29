#pragma once
#include <stdarg.h>
#define AV_LOG_WARNING 24
void av_log_set_callback(void (*callback)(void*, int, const char*, va_list));
