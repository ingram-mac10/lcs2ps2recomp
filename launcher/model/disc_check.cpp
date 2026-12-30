#include "disc_check.h"

#include "system.h"

#include "disc/iso_image.h"
#include "disc/lcs_disc_id.h"
#include "util/sha1.h"

#include <algorithm>
#include <cctype>

namespace fs = std::filesystem;

namespace launcher
{
    namespace
    {
        std::string lower(std::string s)
        {
            for (char &c : s)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        }

        DiscResult fail(const char *code, std::string message, std::string boot = {})
        {
            return {false, code, std::move(message), std::move(boot)};
        }
    }

    namespace
    {
        // SYSTEM.CNF's "BOOT2 = cdrom0:\\SLUS_214.23;1" -> "SLUS_214.23", empty when there is none
        std::string bootExecutable(const std::string &cnf)
        {
            size_t at = cnf.find("BOOT2");
            if (at == std::string::npos || (at = cnf.find("cdrom0:", at)) == std::string::npos)
                return {};
            at += 7;
            while (at < cnf.size() && cnf[at] == '\\')
                ++at;
            return cnf.substr(at, cnf.find_first_of("; \r\n", at) - at);
        }

        // another release, in words a player can act on
        std::string describeOther(const std::string &elf)
        {
            if (elf == "SLES_541.35" || elf == "SLES_541.36")
                return "this is the European disc of Liberty City Stories (" + elf + "). It isn't supported: its program is a "
                       "different build, so the recompiled code would not match it. Use the USA disc (SLUS-21423)";
            return "this disc is another game (" + elf + "). Only GTA: Liberty City Stories for the USA (SLUS-21423) is supported";
        }
    }

    DiscResult checkDisc(const fs::path &path)
    {
        std::error_code ec;
        if (!fs::is_regular_file(path, ec))
            return fail("not_found", "file not found: " + pathText(path));
        const std::string ext = lower(pathText(path.extension()));
        if (ext == ".bin" || ext == ".cue" || ext == ".img" || ext == ".mdf" || ext == ".nrg")
            return fail("not_iso", "this is a " + ext + " image; the game reads .iso files only. Convert it to .iso first "
                                   "(for a PS2 DVD the .bin is usually an ISO already: try renaming it to .iso)");
        if (ext == ".chd")
            return fail("not_iso", "this is a .chd; the game reads .iso files only. Convert it with chdman: "
                                   "chdman extractdvd -i game.chd -o game.iso");
        if (ext == ".cso" || ext == ".zso")
            return fail("not_iso", "this is a compressed " + ext + "; the game reads .iso files only. Decompress it "
                                   "first (maxcso --decompress)");
        if (ext == ".zip" || ext == ".7z" || ext == ".rar" || ext == ".gz")
            return fail("not_iso", "this is an archive; extract the .iso from it first (7-Zip can open all of these)");

        lcs::IsoImage iso;
        if (!iso.open(path))
            return fail("not_iso", "not a readable ISO image (" + iso.error() + ")");
        lcs::IsoEntry cnf;
        std::string boot;
        if (iso.find("SYSTEM.CNF", cnf) && !cnf.isDirectory && cnf.size < 4096)
        {
            std::string text(cnf.size, '\0');
            if (iso.readBytes(uint64_t(cnf.lba) * lcs::IsoImage::kSectorSize, text.size(), text.data()))
                boot = bootExecutable(text);
        }
        if (boot.empty())
            return fail("not_ps2", "not a PS2 game disc (no SYSTEM.CNF)");
        std::string upper = boot;
        for (char &c : upper)
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (upper != lcs::disc::kElfName)
            return fail("other_release", describeOther(upper), boot);
        lcs::IsoEntry elf;
        if (!iso.find(lcs::disc::kElfName, elf) || elf.isDirectory)
            return fail("not_ps2", std::string(lcs::disc::kElfName) + " is missing from the image (a damaged copy?)", boot);
        std::vector<uint8_t> bytes(elf.size);
        iso.readBytes(uint64_t(elf.lba) * lcs::IsoImage::kSectorSize, bytes.size(), bytes.data());
        const std::string sha1 = lcs::sha1Hex(bytes.data(), bytes.size());
        if (sha1 != lcs::disc::kElfSha1)
            return fail("unsupported_build", "an unsupported build of the game's executable (SHA-1 " + sha1 +
                                                 "): a modified or damaged copy?", boot);
        return {true, "ok", lcs::disc::kTitle, boot};
    }

    std::vector<fs::path> discCandidates(const fs::path &root)
    {
        std::vector<fs::path> dirs = {root, root.parent_path()};
        if (const char *image = std::getenv("APPIMAGE"); image && *image) // next to the AppImage
            dirs.push_back(pathFrom(image).parent_path());
        for (Folder f : {Folder::Downloads, Folder::Desktop, Folder::Documents})
            if (fs::path p = knownFolder(f); !p.empty())
                dirs.push_back(p);
        std::vector<fs::path> found;
        auto consider = [&](const fs::path &file) {
            std::error_code ec;
            if (lower(pathText(file.extension())) != ".iso" || !fs::is_regular_file(file, ec))
                return;
            const uintmax_t size = fs::file_size(file, ec);
            if (ec || size < (512ull << 20) || size > (9ull << 30)) // a DVD image (LCS is ~4 GB)
                return;
            if (std::find(found.begin(), found.end(), file) == found.end())
                found.push_back(file);
        };
        for (const fs::path &dir : dirs)
        {
            std::error_code ec;
            for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
                 it.increment(ec))
            {
                if (it->is_directory(ec) && dir != root && dir != root.parent_path())
                {
                    std::error_code inner;
                    for (fs::directory_iterator sub(it->path(), fs::directory_options::skip_permission_denied, inner), e2;
                         !inner && sub != e2; sub.increment(inner))
                        consider(sub->path());
                }
                else
                    consider(it->path());
            }
        }
        // the likeliest first: a name that says Liberty City Stories or LCS
        auto likely = [](const fs::path &p) {
            const std::string name = lower(pathText(p.filename()));
            return name.find("liberty city stories") != std::string::npos || name.find("lcs") != std::string::npos;
        };
        std::stable_sort(found.begin(), found.end(), [&](const fs::path &a, const fs::path &b) {
            const bool va = likely(a);
            const bool vb = likely(b);
            return va > vb;
        });
        return found;
    }
}
