// autos_sun.c - NOAA simplified sunrise/sunset, float only (A1).
#include <math.h>
#include "autos_priv.h"

#define D2R 0.01745329252f

// yday 0-based, tz_min = local offset from UTC. Returns false when the sun never rises/sets (polar) or no location.
bool au_sun(int yday, float lat, float lon, int tz_min, int *rise, int *set)
{
    if (lat == 0.0f && lon == 0.0f) return false;
    float g = 2.0f * 3.14159265f / 365.0f * (float)yday;
    float eqt = 229.18f * (0.000075f + 0.001868f * cosf(g) - 0.032077f * sinf(g) - 0.014615f * cosf(2 * g) -
                           0.040849f * sinf(2 * g));
    float decl = 0.006918f - 0.399912f * cosf(g) + 0.070257f * sinf(g) - 0.006758f * cosf(2 * g) +
                 0.000907f * sinf(2 * g) - 0.002697f * cosf(3 * g) + 0.00148f * sinf(3 * g);
    float la = lat * D2R;
    float ch = cosf(90.833f * D2R) / (cosf(la) * cosf(decl)) - tanf(la) * tanf(decl);
    if (ch > 1.0f || ch < -1.0f) return false;
    float h = acosf(ch) / D2R;
    *rise = (int)lroundf(720.0f - 4.0f * (lon + h) - eqt) + tz_min;
    *set = (int)lroundf(720.0f - 4.0f * (lon - h) - eqt) + tz_min;
    *rise = ((*rise % 1440) + 1440) % 1440;
    *set = ((*set % 1440) + 1440) % 1440;
    return true;
}
