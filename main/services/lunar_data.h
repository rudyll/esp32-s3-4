/*
 * lunar_data.h — 农历查找表（公历 2024-2054 共 31 年）
 *
 * 生成自 Python cnlunar 库（tools/lunar_gen.py）。
 *
 * 结构：
 *   LUNAR_MONTHS[]            按公历日期升序的农历月起点（每个 6 字节）
 *   LUNAR_YEAR_FIRST_IDX[gy]  gy 年首个农历月在数组里的 index
 *   LUNAR_SOLAR_TERMS[gy][24] 每年 24 节气的公历 (月, 日)
 *
 * 体积：384 月 × 6B + 31 × 24 × 2B = ~3.8 KB。
 */

#pragma once

#include <stdint.h>

#define LUNAR_BASE_YEAR        2024
#define LUNAR_END_YEAR         2054
#define LUNAR_YEAR_COUNT       (LUNAR_END_YEAR - LUNAR_BASE_YEAR + 1)
#define LUNAR_TOTAL_MONTHS     384

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t  g_month;     /* 公历月（这个农历月的初一所在公历日期） */
    uint8_t  g_day;       /* 公历日 */
    uint16_t l_year;      /* 农历年 */
    uint8_t  l_month;     /* 农历月 1-12 */
    uint8_t  is_leap;     /* 1 = 闰月 */
} lunar_month_start_t;

extern const lunar_month_start_t LUNAR_MONTHS[];
extern const uint16_t LUNAR_YEAR_FIRST_IDX[];
extern const uint8_t  LUNAR_SOLAR_TERMS[][24][2];

#ifdef __cplusplus
}
#endif
