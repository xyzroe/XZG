// autos_sun.c - NOAA simplified sunrise/sunset, float only (A1). Own sin/cos/acos polynomials: libm's float trig
// (with its rem_pio2 tables) cost ~5.4 KB of flash; these are accurate to ~1e-6 (well under one minute of time).
#include "autos_priv.h"

#define PI_F 3.14159265f
#define D2R  0.01745329252f

static float sin_r(float x)   // any x
{
    x -= 2 * PI_F * (float)(int)(x / (2 * PI_F));   // (-2pi, 2pi)
    if (x > PI_F) x -= 2 * PI_F;
    if (x < -PI_F) x += 2 * PI_F;                    // [-pi, pi]
    if (x > PI_F / 2) x = PI_F - x;
    if (x < -PI_F / 2) x = -PI_F - x;                // [-pi/2, pi/2]
    const float x2 = x * x;
    return x * (1 - x2 / 6 * (1 - x2 / 20 * (1 - x2 / 42 * (1 - x2 / 72 * (1 - x2 / 110)))));
}
static float cos_r(float x) { return sin_r(x + PI_F / 2); }
static float sqrt_r(float v)   // v >= 0
{
    if (v <= 0) return 0;
    float r = v > 1 ? v : 1;
    for (int i = 0; i < 20; i++) r = 0.5f * (r + v / r);
    return r;
}
static float acos_r(float x)   // [-1, 1], Abramowitz & Stegun 4.4.46
{
    const bool neg = x < 0;
    if (neg) x = -x;
    float p = -0.0012624911f;
    p = p * x + 0.0066700901f;
    p = p * x - 0.0170881256f;
    p = p * x + 0.0308918810f;
    p = p * x - 0.0501743046f;
    p = p * x + 0.0889789874f;
    p = p * x - 0.2145988016f;
    p = p * x + 1.5707963050f;
    p *= sqrt_r(1 - x);
    return neg ? PI_F - p : p;
}
static int round_i(float v) { return (int)(v < 0 ? v - 0.5f : v + 0.5f); }

// yday 0-based, tz_min = local offset from UTC. Returns false when the sun never rises/sets (polar) or no location.
bool au_sun(int yday, float lat, float lon, int tz_min, int *rise, int *set)
{
    if (lat == 0.0f && lon == 0.0f) return false;
    float g = 2.0f * PI_F / 365.0f * (float)yday;
    float eqt = 229.18f * (0.000075f + 0.001868f * cos_r(g) - 0.032077f * sin_r(g) - 0.014615f * cos_r(2 * g) -
                           0.040849f * sin_r(2 * g));
    float decl = 0.006918f - 0.399912f * cos_r(g) + 0.070257f * sin_r(g) - 0.006758f * cos_r(2 * g) +
                 0.000907f * sin_r(2 * g) - 0.002697f * cos_r(3 * g) + 0.00148f * sin_r(3 * g);
    float la = lat * D2R;
    float cl = cos_r(la), cd = cos_r(decl);
    if (cl == 0.0f || cd == 0.0f) return false;
    float ch = cos_r(90.833f * D2R) / (cl * cd) - (sin_r(la) / cl) * (sin_r(decl) / cd);
    if (ch > 1.0f || ch < -1.0f) return false;
    float h = acos_r(ch) / D2R;
    *rise = round_i(720.0f - 4.0f * (lon + h) - eqt) + tz_min;
    *set = round_i(720.0f - 4.0f * (lon - h) - eqt) + tz_min;
    *rise = ((*rise % 1440) + 1440) % 1440;
    *set = ((*set % 1440) + 1440) % 1440;
    return true;
}
