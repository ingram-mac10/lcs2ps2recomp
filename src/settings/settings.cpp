// See settings.h.
#include "settings/settings.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace settings
{
    namespace
    {
        std::vector<Spec> g_specs;
        std::unordered_map<std::string, size_t> g_index;
        std::unordered_map<std::string, int> g_values, g_startValues;
        std::mutex g_mutex; // g_values (read from other threads)
        std::filesystem::path g_ini;
        bool g_keepFile = false; // keepFile()
        std::unordered_set<std::string> g_overridden; // by their environment variable, at load()
        std::unordered_map<std::string, std::string> g_loaded; // every key = value of lcs.ini at load()
        std::map<std::string, std::string> g_state;            // setState() values, written by save()

        bool valid(const Spec &s, int v)
        {
            switch (s.type)
            {
            case Type::Toggle: return v == 0 || v == 1;
            case Type::Integer: return v >= s.min && v <= s.max;
            case Type::Choice:
                return std::any_of(s.choices.begin(), s.choices.end(), [&](const Choice &c) { return c.value == v; });
            case Type::Key: return (v > 0 || (v == 0 && s.optional)) && v < 512;
            case Type::Action: return v == 0;
            }
            return false;
        }

        std::string trim(std::string s)
        {
            while (!s.empty() && (s.back() == '\r' || s.back() == ' ' || s.back() == '\t'))
                s.pop_back();
            size_t i = 0;
            while (i < s.size() && (s[i] == ' ' || s[i] == '\t'))
                ++i;
            return s.substr(i);
        }

        std::unordered_set<std::string> g_dirty; // changed here and not in the file yet

        // The file's version, to notice another program's change
        struct Stamp
        {
            long long seconds = -1, nanoseconds = 0, size = 0;
            unsigned long long inode = 0;
            bool operator==(const Stamp &) const = default;
        };
        Stamp g_seen;
        Stamp stampOf(const std::filesystem::path &path)
        {
#ifdef _WIN32
            if (path.empty())
                return {};
            const HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE)
                return {};
            BY_HANDLE_FILE_INFORMATION info{};
            const bool ok = GetFileInformationByHandle(file, &info) != 0;
            CloseHandle(file);
            if (!ok)
                return {};
            const auto both = [](DWORD high, DWORD low) { return (static_cast<unsigned long long>(high) << 32) | low; };
            const unsigned long long time = both(info.ftLastWriteTime.dwHighDateTime, info.ftLastWriteTime.dwLowDateTime); // 100 ns
            return {static_cast<long long>(time / 10000000u), static_cast<long long>(time % 10000000u) * 100,
                    static_cast<long long>(both(info.nFileSizeHigh, info.nFileSizeLow)), both(info.nFileIndexHigh, info.nFileIndexLow)};
#else
            struct stat st{};
            if (path.empty() || ::stat(path.c_str(), &st) != 0)
                return {};
            return {static_cast<long long>(st.st_mtim.tv_sec), static_cast<long long>(st.st_mtim.tv_nsec),
                    static_cast<long long>(st.st_size), static_cast<unsigned long long>(st.st_ino)};
#endif
        }

        // Held while lcs.ini is read, changed and replaced. On the folder: the file itself is replaced by a rename.
        // Windows: a mutex named after the file's path.
        class FolderLock
        {
        public:
#ifdef _WIN32
            explicit FolderLock(const std::filesystem::path &file)
            {
                std::error_code ec;
                std::wstring name = std::filesystem::weakly_canonical(file, ec).wstring();
                if (ec)
                    name = file.wstring();
                CharLowerW(name.data());
                unsigned long long hash = 14695981039346656037ull; // FNV-1a
                for (const wchar_t c : name)
                    hash = (hash ^ c) * 1099511628211ull;
                m_mutex = CreateMutexW(nullptr, FALSE, (L"Local\\lcs2ps2recomp-settings-" + std::to_wstring(hash)).c_str());
                if (m_mutex)
                    WaitForSingleObject(m_mutex, INFINITE); // its owner ended while holding it: ours now as well
            }
            ~FolderLock()
            {
                if (m_mutex)
                {
                    ReleaseMutex(m_mutex);
                    CloseHandle(m_mutex);
                }
            }
#else
            explicit FolderLock(const std::filesystem::path &file)
            {
                const std::filesystem::path folder = file.has_parent_path() ? file.parent_path() : std::filesystem::path(".");
                m_fd = ::open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
                if (m_fd >= 0)
                    while (::flock(m_fd, LOCK_EX) != 0 && errno == EINTR)
                    {
                    }
            }
            ~FolderLock()
            {
                if (m_fd >= 0)
                    ::close(m_fd);
            }
#endif
            FolderLock(const FolderLock &) = delete;
            FolderLock &operator=(const FolderLock &) = delete;

        private:
#ifdef _WIN32
            HANDLE m_mutex = nullptr;
#else
            int m_fd = -1;
#endif
        };

#ifdef _WIN32
        unsigned long processId() { return GetCurrentProcessId(); }
#else
        long processId() { return ::getpid(); }
#endif

        std::unordered_map<std::string, std::string> readIni(const std::filesystem::path &ini)
        {
            std::unordered_map<std::string, std::string> found;
            std::ifstream in(ini);
            std::string line;
            while (std::getline(in, line))
            {
                const std::string t = trim(line);
                const size_t eq = t.find('=');
                if (t.empty() || t[0] == '#' || t[0] == ';' || eq == std::string::npos)
                    continue;
                found[trim(t.substr(0, eq))] = trim(t.substr(eq + 1));
            }
            return found;
        }

        // Writes the keys changed here into lcs.ini: updated in place or appended, every other line kept as it is now.
        void save()
        {
            if (g_ini.empty() || g_keepFile)
                return;
            const FolderLock folder(g_ini);
            const Stamp before = stampOf(g_ini);
            std::vector<std::string> lines;
            {
                std::ifstream in(g_ini);
                std::string line;
                while (std::getline(in, line))
                    lines.push_back(line);
            }
            std::lock_guard<std::mutex> lock(g_mutex);
            const auto text = [](const std::string &key) {
                const auto st = g_state.find(key);
                return st != g_state.end() ? st->second : std::to_string(g_values[key]);
            };
            std::unordered_set<std::string> written;
            bool changed = false;
            for (std::string &line : lines)
            {
                const std::string t = trim(line);
                const size_t eq = t.find('=');
                if (t.empty() || t[0] == '#' || t[0] == ';' || eq == std::string::npos)
                    continue;
                const std::string key = trim(t.substr(0, eq));
                if (!g_dirty.count(key))
                    continue;
                written.insert(key);
                if (trim(t.substr(eq + 1)) != text(key))
                {
                    line = key + "=" + text(key);
                    changed = true;
                }
            }
            std::vector<std::string> missing;
            for (const std::string &key : g_dirty)
                if (!written.count(key))
                    missing.push_back(key);
            std::sort(missing.begin(), missing.end());
            for (const std::string &key : missing)
            {
                lines.push_back(key + "=" + text(key));
                changed = true;
            }
            if (changed)
            {
                std::filesystem::path tmp = g_ini;
                tmp += ".tmp" + std::to_string(processId());
                std::error_code ec;
                {
                    std::ofstream out(tmp, std::ios::trunc);
                    for (const std::string &line : lines)
                        out << line << "\n";
                    out.close();
                    if (!out)
                        ec = std::make_error_code(std::errc::io_error);
                }
                if (!ec)
                    std::filesystem::rename(tmp, g_ini, ec);
#ifdef _WIN32
                for (int i = 0; i < 20 && ec && std::filesystem::exists(tmp); ++i) // the file is open somewhere (a virus scanner)
                {
                    Sleep(10);
                    std::filesystem::rename(tmp, g_ini, ec);
                }
#endif
                if (ec)
                {
                    std::fprintf(stderr, "[settings] could not write %s\n", g_ini.string().c_str()); // kept in g_dirty
                    std::error_code ignored;
                    std::filesystem::remove(tmp, ignored);
                    return;
                }
            }
            g_dirty.clear();
            if (g_seen == before)
                g_seen = stampOf(g_ini); // else another program's change is still to be taken over by poll()
        }
    }

    void add(Spec spec)
    {
        g_index[spec.key] = g_specs.size();
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_values[spec.key] = spec.defaultValue;
        }
        g_specs.push_back(std::move(spec));
    }

    void handle(const std::string &key, std::function<void(int)> onChange, std::function<int()> read)
    {
        const auto it = g_index.find(key);
        if (it == g_index.end())
            return; // not offered in this build (a graphics card, without a window)
        g_specs[it->second].onChange = std::move(onChange);
        g_specs[it->second].read = std::move(read);
    }

    const std::vector<Spec> &all() { return g_specs; }

    std::vector<std::string> pages()
    {
        std::vector<std::string> out;
        for (const Spec &s : g_specs)
            if (std::find(out.begin(), out.end(), s.page) == out.end())
                out.push_back(s.page);
        return out;
    }

    int value(const std::string &key)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        auto it = g_values.find(key);
        return it != g_values.end() ? it->second : 0;
    }

    bool overridden(const std::string &key) { return g_overridden.count(key) != 0; }

    bool changedSinceStart(const std::string &key)
    {
        auto it = g_startValues.find(key);
        return it != g_startValues.end() && it->second != value(key);
    }

    bool set(const std::string &key, int v)
    {
        auto it = g_index.find(key);
        if (it == g_index.end() || overridden(key))
            return false;
        const Spec &s = g_specs[it->second];
        if (!valid(s, v))
            return false;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            if (g_values[key] == v)
                return true;
            g_values[key] = v;
            g_dirty.insert(key);
            if (!s.setMark.empty())
            {
                g_state[s.setMark] = "1";
                g_dirty.insert(s.setMark);
            }
        }
        save();
        if (s.apply == Apply::Live && s.onChange)
            s.onChange(v);
        return true;
    }

    void load(const std::filesystem::path &ini)
    {
        g_ini = ini;
        std::unordered_map<std::string, std::string> found; // lcs.ini key -> value text
        {
            const FolderLock folder(ini);
            g_seen = stampOf(ini);
            found = readIni(ini);
        }
        auto take = [](const Spec &s, const std::string &text, const char *from) {
            const int v = std::atoi(text.c_str());
            if (!valid(s, v))
            {
                std::fprintf(stderr, "[settings] %s: ignoring %s=%s\n", from, s.key.c_str(), text.c_str());
                return;
            }
            std::lock_guard<std::mutex> lock(g_mutex);
            g_values[s.key] = v;
        };
        const std::string iniName = ini.string();
        for (const Spec &s : g_specs)
        {
            if (auto it = found.find(s.key); it != found.end())
                take(s, it->second, iniName.c_str());
            else if (auto old = found.find(s.alias); !s.alias.empty() && old != found.end())
                take(s, old->second, iniName.c_str());
            if (const char *e = s.env.empty() ? nullptr : std::getenv(s.env.c_str()); e && *e)
            {
                take(s, e, s.env.c_str());
                g_overridden.insert(s.key);
            }
        }
        std::lock_guard<std::mutex> lock(g_mutex);
        g_loaded = std::move(found);
    }

    bool poll()
    {
        if (g_ini.empty() || stampOf(g_ini) == g_seen)
            return false;
        std::unordered_map<std::string, std::string> found;
        {
            const FolderLock folder(g_ini);
            g_seen = stampOf(g_ini);
            if (g_seen.seconds < 0)
                return false; // gone (being replaced by something that doesn't lock): the values stay
            found = readIni(g_ini);
        }
        std::vector<std::pair<const Spec *, int>> changed;
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            for (const Spec &s : g_specs)
            {
                if (s.type == Type::Action || g_dirty.count(s.key) || g_overridden.count(s.key))
                    continue;
                int v = s.defaultValue;
                auto it = found.find(s.key);
                if (it == found.end() && !s.alias.empty())
                    it = found.find(s.alias);
                if (it != found.end())
                    v = std::atoi(it->second.c_str());
                if (!valid(s, v) || g_values[s.key] == v)
                    continue;
                g_values[s.key] = v;
                changed.emplace_back(&s, v);
            }
            for (auto it = g_state.begin(); it != g_state.end();)
                it = g_dirty.count(it->first) ? std::next(it) : g_state.erase(it); // the file has the newest
            g_loaded = std::move(found);
        }
        for (const auto &[s, v] : changed)
        {
            std::fprintf(stderr, "[settings] %s = %d (changed in the file)\n", s->key.c_str(), v);
            if (s->apply == Apply::Live && s->onChange)
                s->onChange(v);
        }
        return !changed.empty();
    }

    void keepFile() { g_keepFile = true; }

    std::string state(const std::string &key)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (auto it = g_state.find(key); it != g_state.end())
            return it->second;
        auto it = g_loaded.find(key);
        return it != g_loaded.end() ? it->second : std::string();
    }

    void setState(const std::vector<std::pair<std::string, std::string>> &values)
    {
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            for (const auto &[key, text] : values)
            {
                g_state[key] = text;
                g_dirty.insert(key);
            }
        }
        save();
    }

    void applyAll()
    {
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            g_startValues = g_values; // what this run starts with (changedSinceStart)
        }
        for (const Spec &s : g_specs)
            if (s.onChange && s.type != Type::Action)
                s.onChange(value(s.key));
    }

    void refresh()
    {
        bool changed = false;
        for (const Spec &s : g_specs)
        {
            if (!s.read)
                continue;
            const int v = s.read();
            std::lock_guard<std::mutex> lock(g_mutex);
            if (valid(s, v) && g_values[s.key] != v)
            {
                g_values[s.key] = v;
                g_dirty.insert(s.key);
                changed = true;
            }
        }
        if (changed)
            save();
    }
}
