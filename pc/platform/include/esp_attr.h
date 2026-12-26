#pragma once
#define IRAM_ATTR
#define DRAM_ATTR
#define EXT_RAM_BSS_ATTR
#define EXT_RAM_NOINIT_ATTR
#define RTC_DATA_ATTR
#define RTC_NOINIT_ATTR
#define RTC_FAST_ATTR
#define WORD_ALIGNED_ATTR __attribute__((aligned(4)))
#define DMA_ATTR __attribute__((aligned(64)))
#ifndef __NOINIT_ATTR
#define __NOINIT_ATTR
#endif
#define COREDUMP_DRAM_ATTR
