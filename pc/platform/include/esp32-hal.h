#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp32-hal-log.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "pgmspace.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LOW 0x0
#define HIGH 0x1
#define INPUT 0x01
#define OUTPUT 0x03
#define PULLUP 0x04
#define INPUT_PULLUP 0x05
#define PULLDOWN 0x08
#define INPUT_PULLDOWN 0x09
#define OUTPUT_OPEN_DRAIN 0x13
unsigned long millis(void);
unsigned long micros(void);
void delay(uint32_t ms);
void delayMicroseconds(uint32_t us);
void yield(void);
void pinMode(uint8_t pin, uint8_t mode);
void digitalWrite(uint8_t pin, uint8_t value);
int digitalRead(uint8_t pin);
void* ps_malloc(size_t size);
void* ps_calloc(size_t n, size_t size);
void* ps_realloc(void* ptr, size_t size);
bool psramFound(void);
bool psramInit(void);
uint32_t getCpuFrequencyMhz(void);
bool setCpuFrequencyMhz(uint32_t mhz);
uint32_t getXtalFrequencyMhz(void);
uint32_t getApbFrequency(void);
float temperatureRead(void);
#ifdef __cplusplus
}
#endif
