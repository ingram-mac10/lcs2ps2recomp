#!/usr/bin/env python3
"""A plain ISO 9660 reader, standard library only: tools/lcs_disc.py, the build and the analysis tools read the user's own
disc image with it."""
import struct
import sys

SECTOR = 2048


class IsoImage:
    def __init__(self, path):
        self.f = open(path, "rb")
        pvd = self.read_sectors(16, 1)
        if len(pvd) < SECTOR:
            raise ValueError("too small for a disc image")
        if pvd[0] != 1 or pvd[1:6] != b"CD001":
            raise ValueError("not an ISO 9660 image (no primary volume descriptor)")
        self.volume_id = pvd[40:72].decode("ascii", "replace").strip()
        self.root = self._parse_record(pvd[156:190])

    def read_sectors(self, lba, count):
        self.f.seek(lba * SECTOR)
        return self.f.read(count * SECTOR)

    @staticmethod
    def _parse_record(rec):
        length = rec[0]
        lba = struct.unpack_from("<I", rec, 2)[0]
        size = struct.unpack_from("<I", rec, 10)[0]
        flags = rec[25]
        name_len = rec[32]
        name = rec[33:33 + name_len].decode("ascii", "replace")
        return {"len": length, "lba": lba, "size": size, "dir": bool(flags & 2), "name": name}

    def list_dir(self, rec):
        data = self.read_sectors(rec["lba"], (rec["size"] + SECTOR - 1) // SECTOR)
        pos = 0
        while pos < len(data):
            length = data[pos]
            if length == 0:  # records never straddle sectors; skip to next one
                pos = (pos // SECTOR + 1) * SECTOR
                continue
            r = self._parse_record(data[pos:pos + length])
            pos += length
            if r["name"] in ("\x00", "\x01"):
                continue
            r["name"] = r["name"].split(";")[0]
            yield r

    def walk(self, rec=None, prefix=""):
        rec = rec or self.root
        for r in self.list_dir(rec):
            path = prefix + r["name"]
            if r["dir"]:
                yield from self.walk(r, path + "/")
            else:
                yield path, r

    def find(self, path):
        cur = self.root
        for part in path.replace("\\", "/").strip("/").upper().split("/"):
            for r in self.list_dir(cur):
                if r["name"].upper() == part:
                    cur = r
                    break
            else:
                return None
        return cur

    def read_file(self, rec):
        return self.read_sectors(rec["lba"], (rec["size"] + SECTOR - 1) // SECTOR)[:rec["size"]]


def cmd_ls(iso):
    for path, r in IsoImage(iso).walk():
        print("%8d %10d %s" % (r["lba"], r["size"], path))


def cmd_extract(iso, src, out):
    img = IsoImage(iso)
    rec = img.find(src)
    if not rec or rec["dir"]:
        sys.exit("error: %s not found" % src)
    with open(out, "wb") as f:
        f.write(img.read_file(rec))
