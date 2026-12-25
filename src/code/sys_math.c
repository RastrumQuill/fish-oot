#include "sys_math.h"
#include "fishmod_trig.h"

f32 sFactorialTbl[] = { 1.0f,    1.0f,     2.0f,      6.0f,       24.0f,       120.0f,      720.0f,
                        5040.0f, 40320.0f, 362880.0f, 3628800.0f, 39916800.0f, 479001600.0f };

f32 Math_FactorialF(f32 n) {
    f32 ret = 1.0f;
    s32 i;

    for (i = n; i > 1; i--) {
        ret *= i;
    }
    return ret;
}

f32 Math_Factorial(s32 n) {
    f32 ret;
    s32 i;

    if ((u32)n > 12U) {
        ret = sFactorialTbl[12];
        for (i = 13; i <= n; i++) {
            ret *= i;
        }
    } else {
        ret = sFactorialTbl[n];
    }
    return ret;
}

f32 Math_PowF(f32 base, s32 exp) {
    f32 ret = 1.0f;

    while (exp > 0) {
        exp--;
        ret *= base;
    }
    return ret;
}

/**
 * @param angle radians
 * @return sin(angle)
 */
f32 Math_SinF(f32 angle) {
    // fish-oot: the same angle conversion, then a polynomial instead of the sine table (fishmod_trig.h)
    return Fishmod_SinBinang((s16)(angle * (0x7FFF / M_PI)));
}

/**
 * @param angle radians
 * @return cos(angle)
 */
f32 Math_CosF(f32 angle) {
    return Fishmod_CosBinang((s16)(angle * (0x7FFF / M_PI))); // fish-oot: as Math_SinF
}

/**
 * fish-oot: is cos(angle) zero as the original sine table had it? The table's steps made it exactly 0 for 32 binangs in
 * a row at each crossing; Math_CosF's polynomial gives 0 for one only. For the enemies that wait for a 0 to do
 * something (En_Bb, En_Tp): the same angles as ever.
 * @param angle radians
 */
s32 Math_CosIsZeroF(f32 angle) {
    return (((s16)(angle * (0x7FFF / M_PI)) + 0x4000 + 0x10) & 0x7FE0) == 0;
}
