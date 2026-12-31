// Environment variables from before the rename to 0.1.0: every VCS_NAME still works as LCS_NAME, unless that one is set.
// tools/toolchain.py does the same for the tools. Call first thing in main().
#pragma once

#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include "util/set_env.h"
#else
extern char **environ;
#endif

namespace lcs
{
    inline void adoptOldEnvironment()
    {
        std::vector<std::pair<std::string, std::string>> found; // setenv may move `environ`
        for (char **e = environ; e && *e; ++e)
        {
            const std::string entry = *e;
            const size_t eq = entry.find('=');
            if (entry.rfind("VCS_", 0) == 0 && eq != std::string::npos)
                found.emplace_back("LCS_" + entry.substr(4, eq - 4), entry.substr(eq + 1));
        }
        for (const auto &[name, value] : found)
            ::setenv(name.c_str(), value.c_str(), 0);
    }
}
