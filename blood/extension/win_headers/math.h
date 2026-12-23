#ifndef _MATH_H_
#define _MATH_H_
#include <stddef.h>
double floor(double);
double ceil(double);
double fabs(double);
double trunc(double);
double fmod(double, double);
double sqrt(double);
double exp(double);
double log(double);
double log10(double);
double pow(double, double);
double sin(double);
double cos(double);
double tan(double);
double atan2(double, double);
double round(double);
double rint(double);
double nearbyint(double);
double copysign(double, double);
double hypot(double, double);
double frexp(double, int *);
double ldexp(double, int);
double fmin(double, double);
double fmax(double, double);
double fmod(double, double);
double pow(double, double);
double scalbn(double, int);
double log2(double);
#define INFINITY (__builtin_inff())
#define NAN (__builtin_nanf(""))
#define HUGE_VAL (__builtin_huge_val())
#define M_PI 3.14159265358979323846
#define isnan(x) __builtin_isnan(x)
#define isinf(x) __builtin_isinf_sign(x)
#define isfinite(x) __builtin_isfinite(x)
#define signbit(x) __builtin_signbit(x)
double acos(double);
double asin(double);
double atan(double);
long lrint(double);
double cosh(double);
double sinh(double);
double tanh(double);
double acosh(double);
double asinh(double);
double atanh(double);
double expm1(double);
double log1p(double);
double cbrt(double);
double modf(double, double *);
double log2(double);
#endif
