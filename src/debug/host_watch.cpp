// LCS_HOST_WATCH=<hex guest address>[,<writes to skip>]: a write watchpoint that also sees the runtime's own C++ (the
// stubs, syscalls and IOP), which LCS_WATCH does not. The address's page is made read-only; a write to it faults, is let
// through for one instruction (x86's trap flag), and a changed word at the address prints the host call stack.
// Slow while the page is busy. x86-64 Linux only.
#include "debug/host_watch.h"

#if defined(__linux__) && defined(__x86_64__)
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <execinfo.h>
#include <sys/mman.h>
#include <ucontext.h>
#include <unistd.h>

namespace
{
    constexpr greg_t kTrapFlag = 0x100;
    uint8_t *g_page = nullptr;
    uint8_t *g_word = nullptr;
    size_t g_pageSize = 0;
    uint32_t g_last = 0;
    int g_skip = 0;
    struct sigaction g_oldSegv, g_oldTrap;

    void onFault(int sig, siginfo_t *info, void *context)
    {
        auto *at = static_cast<uint8_t *>(info->si_addr);
        if (at < g_page || at >= g_page + g_pageSize)
        {
            sigaction(SIGSEGV, &g_oldSegv, nullptr); // not ours: the fault repeats into the crash handler
            return;
        }
        (void)sig;
        mprotect(g_page, g_pageSize, PROT_READ | PROT_WRITE);
        static_cast<ucontext_t *>(context)->uc_mcontext.gregs[REG_EFL] |= kTrapFlag;
    }

    void onStep(int, siginfo_t *, void *context)
    {
        static_cast<ucontext_t *>(context)->uc_mcontext.gregs[REG_EFL] &= ~kTrapFlag;
        uint32_t now;
        std::memcpy(&now, g_word, 4);
        if (now != g_last)
        {
            if (g_skip-- <= 0)
            {
                char line[96];
                const int n = std::snprintf(line, sizeof(line), "[host-watch] %08x -> %08x, written by:\n", g_last, now);
                (void)!write(2, line, static_cast<size_t>(n));
                void *frames[24];
                backtrace_symbols_fd(frames, backtrace(frames, 24), 2);
            }
            g_last = now;
        }
        mprotect(g_page, g_pageSize, PROT_READ);
    }
}

namespace lcs
{
    void configureHostWatch(uint8_t *rdram)
    {
        const char *spec = std::getenv("LCS_HOST_WATCH");
        unsigned address = 0;
        if (!spec || std::sscanf(spec, "%x,%d", &address, &g_skip) < 1)
            return;
        void *warm[1];
        backtrace(warm, 1); // loads libgcc now, not inside the handler
        g_pageSize = static_cast<size_t>(sysconf(_SC_PAGESIZE));
        g_word = rdram + (address & 0x01FFFFFCu);
        g_page = reinterpret_cast<uint8_t *>(reinterpret_cast<uintptr_t>(g_word) & ~(g_pageSize - 1u));
        std::memcpy(&g_last, g_word, 4);
        struct sigaction action = {};
        action.sa_flags = SA_SIGINFO | SA_ONSTACK;
        action.sa_sigaction = onFault;
        sigaction(SIGSEGV, &action, &g_oldSegv);
        action.sa_sigaction = onStep;
        sigaction(SIGTRAP, &action, &g_oldTrap);
        if (mprotect(g_page, g_pageSize, PROT_READ) != 0)
            std::perror("[host-watch] mprotect");
        else
            std::fprintf(stderr, "[host-watch] armed at %08x\n", address);
    }
}
#else
namespace lcs
{
    void configureHostWatch(uint8_t *) {}
}
#endif
