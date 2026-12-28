// autos_time.c - time-of-day, weekday, HH:MM / sun windows (A1).
// Spec encoding (parser): 0..1439 = HH:MM, 2000..3440 = sunrise + (v - 2720), 4000..5440 = sunset + (v - 4720), -1 none.
#include "autos_priv.h"

static int s_yday = -1, s_rise, s_set;
static bool s_ok;

static long days_civil(int y, int m, int d)   // days since 1970-01-01
{
    y -= m <= 2;
    long era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153u * (unsigned)(m + (m > 2 ? -3 : 9)) + 2) / 5 + (unsigned)d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long)doe - 719468;
}

int au_tod(int32_t spec, const struct tm *lt, uint32_t epoch)
{
    if (spec < 0) return -1;
    if (spec < 1440) return spec;
    if (s_yday != lt->tm_yday + lt->tm_year * 400) {
        long loc = days_civil(lt->tm_year + 1900, lt->tm_mon + 1, lt->tm_mday) * 86400L + lt->tm_hour * 3600L +
                   lt->tm_min * 60L + lt->tm_sec;
        int tz = (int)((loc - (long)epoch) / 60);
        s_yday = lt->tm_yday + lt->tm_year * 400;
        s_ok = au_port && au_sun(lt->tm_yday, au_port->lat, au_port->lon, tz, &s_rise, &s_set);
    }
    if (!s_ok) return -1;
    int m = spec < 4000 ? s_rise + spec - 2720 : s_set + spec - 4720;
    return ((m % 1440) + 1440) % 1440;
}

bool au_window(int32_t from, int32_t to, const struct tm *lt, uint32_t epoch)
{
    int f = au_tod(from, lt, epoch), t = au_tod(to, lt, epoch), now = lt->tm_hour * 60 + lt->tm_min;
    if (f < 0 || t < 0 || f == t) return false;
    return f < t ? (now >= f && now < t) : (now >= f || now < t);
}

uint8_t au_daybit(const struct tm *lt) { return (uint8_t)(1u << ((lt->tm_wday + 6) % 7)); }
