// Minimal Arduino shim so the controller UI and link code compile on the host (UI preview only).
#pragma once

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define LOW 0
#define HIGH 1
#define INPUT 0
#define OUTPUT 1

uint32_t millis();
void delay(uint32_t ms);
void pinMode(int pin, int mode);
int digitalRead(int pin);

#define log_i(fmt, ...) printf("[I] " fmt "\n", ##__VA_ARGS__)
#define log_w(fmt, ...) printf("[W] " fmt "\n", ##__VA_ARGS__)
#define log_e(fmt, ...) printf("[E] " fmt "\n", ##__VA_ARGS__)
#define log_d(fmt, ...) ((void)0)

#ifdef __cplusplus
extern "C" {
#endif
static inline size_t strlcpy(char *dst, const char *src, size_t size)
{
    size_t n = strlen(src);
    if (size)
    {
        size_t c = n < size - 1 ? n : size - 1;
        memcpy(dst, src, c);
        dst[c] = 0;
    }
    return n;
}
#ifdef __cplusplus
}
#endif
