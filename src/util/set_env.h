// setenv on Windows, which has only _putenv_s.
#pragma once

#ifdef _WIN32
#include <cstdlib>

inline int setenv(const char *name, const char *value, int overwrite)
{
    return !overwrite && std::getenv(name) ? 0 : _putenv_s(name, value);
}
#endif
