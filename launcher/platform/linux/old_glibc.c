// LCS_PORTABLE (launcher/CMakeLists.txt): the linker sends these calls here (--wrap), and each goes on to the function's
// first x86-64 version. The newest ones differ in error reporting and in reading "0b..." numbers only, and need glibc 2.38.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/random.h>

#define OLD(name, function) __asm__(".symver " #name "," #function "@GLIBC_2.2.5")

double old_fmod(double, double);
float old_fmodf(float, float);
float old_hypotf(float, float);
long old_strtol(const char *, char **, int);
unsigned long old_strtoul(const char *, char **, int);
int old_vsscanf(const char *, const char *, va_list);
OLD(old_fmod, fmod);
OLD(old_fmodf, fmodf);
OLD(old_hypotf, hypotf);
OLD(old_strtol, strtol);
OLD(old_strtoul, strtoul);
OLD(old_vsscanf, vsscanf);

double __wrap_fmod(double a, double b) { return old_fmod(a, b); }
float __wrap_fmodf(float a, float b) { return old_fmodf(a, b); }
float __wrap_hypotf(float a, float b) { return old_hypotf(a, b); }
long __wrap___isoc23_strtol(const char *text, char **end, int base) { return old_strtol(text, end, base); }
unsigned long __wrap___isoc23_strtoul(const char *text, char **end, int base) { return old_strtoul(text, end, base); }
int __wrap___isoc23_sscanf(const char *text, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    const int n = old_vsscanf(text, format, args);
    va_end(args);
    return n;
}
unsigned __wrap_arc4random(void) // the C++ runtime's std::random_device; new in glibc 2.36
{
    unsigned value;
    if (getrandom(&value, sizeof(value), 0) != (ssize_t)sizeof(value))
        abort();
    return value;
}
