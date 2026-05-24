/*
 * lunar.h — 公历 → 农历转换 + 节气 + 干支
 *
 * 数据范围 2024-01-01 ~ 2054-12-31（见 lunar_data.h）。
 * 范围外调 lunar_today 会返回 false。
 */

#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int year;      /* 农历年（公历年法，不是干支） */
    int month;     /* 农历月 1-12 */
    int day;       /* 农历日 1-30 */
    bool is_leap;  /* 闰月 */
} lunar_date_t;

/* 把任意公历日期转农历。返回 false 表示超出数据范围。 */
bool lunar_from_gregorian(int gy, int gm, int gd, lunar_date_t *out);

/* 系统当前公历日期对应的农历。返回 false 同上。 */
bool lunar_today(lunar_date_t *out);

/* 今天是否节气。返回节气名（"立春"...）或 NULL。 */
const char *lunar_solar_term_today(void);

/* 中文格式化 */
const char *lunar_month_name(int month, bool is_leap);  /* "正月" / "闰四月" */
const char *lunar_day_name(int day);                    /* "初一" "十五" "廿三" */

/* 干支年（如 2024 = "甲辰"）和生肖（"龙"）。基于公历年。 */
const char *lunar_year_ganzhi(int gy);
const char *lunar_zodiac(int gy);

#ifdef __cplusplus
}
#endif
