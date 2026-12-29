#pragma once
#include <errno.h>
#include <stddef.h>
#define AVERROR(e) (-(e))
#define AV_ERROR_MAX_STRING_SIZE 64
int av_strerror(int error, char* text, size_t size);
