/*
 * lunar.c
 */

#include "lunar.h"
#include "lunar_data.h"
#include <time.h>
#include <stddef.h>

/* 公历某月之前累计天数（平年） */
static const int DAYS_BEFORE_MONTH[13] = {
    0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334, 365
};

static bool greg_is_leap(int y)
{
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

static int greg_day_of_year(int y, int m, int d)
{
    int doy = DAYS_BEFORE_MONTH[m - 1] + d;
    if (m > 2 && greg_is_leap(y)) doy++;
    return doy;
}

/* 两个同年（或跨年）公历日期之间的天数差，dst - src */
static int greg_diff_days(int sy, int sm, int sd, int dy, int dm, int dd)
{
    if (sy == dy) {
        return greg_day_of_year(dy, dm, dd) - greg_day_of_year(sy, sm, sd);
    }
    /* 仅支持 dst >= src 且跨 1 年（足够覆盖单个农历月） */
    int sd_doy = greg_day_of_year(sy, sm, sd);
    int days_in_sy = greg_is_leap(sy) ? 366 : 365;
    int dd_doy = greg_day_of_year(dy, dm, dd);
    return (days_in_sy - sd_doy) + dd_doy;
}

bool lunar_from_gregorian(int gy, int gm, int gd, lunar_date_t *out)
{
    if (!out) return false;
    if (gy < LUNAR_BASE_YEAR || gy > LUNAR_END_YEAR) return false;

    /* 在 LUNAR_MONTHS 里找包含 (gm, gd) 的农历月起点。
     * 起始扫描位置：上一年最后一个起点（覆盖 1 月 < 春节的情况）。 */
    int idx_start = (gy > LUNAR_BASE_YEAR)
        ? LUNAR_YEAR_FIRST_IDX[gy - LUNAR_BASE_YEAR - 1]
        : 0;
    int idx_end = (gy < LUNAR_END_YEAR)
        ? LUNAR_YEAR_FIRST_IDX[gy - LUNAR_BASE_YEAR + 1]
        : LUNAR_TOTAL_MONTHS;

    int hit = -1;
    for (int i = idx_start; i < idx_end; ++i) {
        const lunar_month_start_t *m = &LUNAR_MONTHS[i];
        /* 起点所在的公历年 = gy 或 gy-1 */
        int start_gy = (m->g_month == 12 || (m->g_month == 1 && m->l_month >= 11)) ? gy - 1 : gy;
        /* 比较 (start_gy, m.g_month, m.g_day) <= (gy, gm, gd) */
        if (start_gy < gy ||
            (start_gy == gy && (m->g_month < gm || (m->g_month == gm && m->g_day <= gd)))) {
            hit = i;
        } else {
            break;
        }
    }
    if (hit < 0) return false;

    const lunar_month_start_t *m = &LUNAR_MONTHS[hit];
    int start_gy = (m->g_month == 12 || (m->g_month == 1 && m->l_month >= 11)) ? gy - 1 : gy;
    int day_in_month = greg_diff_days(start_gy, m->g_month, m->g_day, gy, gm, gd) + 1;

    out->year = m->l_year;
    out->month = m->l_month;
    out->day = day_in_month;
    out->is_leap = (m->is_leap != 0);
    return true;
}

bool lunar_today(lunar_date_t *out)
{
    time_t now = time(NULL);
    struct tm info;
    localtime_r(&now, &info);
    if (info.tm_year < 100) return false;   /* 时间没同步 */
    return lunar_from_gregorian(info.tm_year + 1900, info.tm_mon + 1, info.tm_mday, out);
}

const char *lunar_solar_term_today(void)
{
    static const char *NAMES[24] = {
        "小寒","大寒","立春","雨水","惊蛰","春分","清明","谷雨",
        "立夏","小满","芒种","夏至","小暑","大暑","立秋","处暑",
        "白露","秋分","寒露","霜降","立冬","小雪","大雪","冬至"
    };
    time_t now = time(NULL);
    struct tm info;
    localtime_r(&now, &info);
    if (info.tm_year < 100) return NULL;
    int gy = info.tm_year + 1900;
    if (gy < LUNAR_BASE_YEAR || gy > LUNAR_END_YEAR) return NULL;
    int gm = info.tm_mon + 1, gd = info.tm_mday;
    int yi = gy - LUNAR_BASE_YEAR;
    for (int i = 0; i < 24; ++i) {
        if (LUNAR_SOLAR_TERMS[yi][i][0] == gm && LUNAR_SOLAR_TERMS[yi][i][1] == gd) {
            return NAMES[i];
        }
    }
    return NULL;
}

const char *lunar_month_name(int month, bool is_leap)
{
    static const char *NAMES[12] = {
        "正月","二月","三月","四月","五月","六月",
        "七月","八月","九月","十月","冬月","腊月"
    };
    static const char *LEAP_NAMES[12] = {
        "闰正月","闰二月","闰三月","闰四月","闰五月","闰六月",
        "闰七月","闰八月","闰九月","闰十月","闰冬月","闰腊月"
    };
    if (month < 1 || month > 12) return "?月";
    return is_leap ? LEAP_NAMES[month - 1] : NAMES[month - 1];
}

const char *lunar_day_name(int day)
{
    static const char *NAMES[30] = {
        "初一","初二","初三","初四","初五","初六","初七","初八","初九","初十",
        "十一","十二","十三","十四","十五","十六","十七","十八","十九","二十",
        "廿一","廿二","廿三","廿四","廿五","廿六","廿七","廿八","廿九","三十"
    };
    if (day < 1 || day > 30) return "??";
    return NAMES[day - 1];
}

const char *lunar_year_ganzhi(int gy)
{
    /* 1984 = 甲子。干 = (gy - 4) % 10，支 = (gy - 4) % 12。
     * 拼起来组成 60 个组合，写成静态表避免动态拼接。 */
    static const char *GANZHI[60] = {
        "甲子","乙丑","丙寅","丁卯","戊辰","己巳","庚午","辛未","壬申","癸酉",
        "甲戌","乙亥","丙子","丁丑","戊寅","己卯","庚辰","辛巳","壬午","癸未",
        "甲申","乙酉","丙戌","丁亥","戊子","己丑","庚寅","辛卯","壬辰","癸巳",
        "甲午","乙未","丙申","丁酉","戊戌","己亥","庚子","辛丑","壬寅","癸卯",
        "甲辰","乙巳","丙午","丁未","戊申","己酉","庚戌","辛亥","壬子","癸丑",
        "甲寅","乙卯","丙辰","丁巳","戊午","己未","庚申","辛酉","壬戌","癸亥"
    };
    int idx = ((gy - 4) % 60 + 60) % 60;
    return GANZHI[idx];
}

const char *lunar_zodiac(int gy)
{
    static const char *ZODIAC[12] = {
        "鼠","牛","虎","兔","龙","蛇","马","羊","猴","鸡","狗","猪"
    };
    int idx = ((gy - 4) % 12 + 12) % 12;
    return ZODIAC[idx];
}
