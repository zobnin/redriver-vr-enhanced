"""Exercise the public CLI with small PS1-like ISO directories and numbered media."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

SECTOR = 2048


def record(name, sector, size, directory=False):
    name = name.encode("ascii")
    data = bytearray(33 + len(name) + (len(name) % 2 == 0))
    data[0] = len(data)
    struct.pack_into("<I", data, 2, sector)
    struct.pack_into("<I", data, 10, size)
    data[25] = 2 if directory else 0
    data[32] = len(name)
    data[33:33 + len(name)] = name
    return data


def make_disc(mask):
    movies = ({"0": {"RENDER1.STR": b"opening"}} if mask & 1 else {})
    if mask & 2:
        movies["1"] = {"RENDER16.STR": b"second"}
    serial = "SLUS_013.18" if mask == 2 else "SLUS_011.61"
    tree = {"SYSTEM.CNF": f"BOOT = cdrom:\\{serial};1\r\n".encode("ascii"),
            serial: b"PS-X EXE".ljust(SECTOR, b"\0"),
            "DRIVER2": {"DATA": {"FEFONT.BNK": b"font"}, "GFX": {"FONT2.FNT": b"font"},
                        "MISSIONS": {"MISSIONS.BLK": b"missions"}, "FRONTEND.BIN": b"ui", "FMV": movies}}
    return iso(tree)


def iso(tree):
    """Lay out a nested dict of names and bytes as a 2,048-byte-sector ISO 9660 image."""
    blocks = [bytearray(SECTOR) for _ in range(17)]

    def append(value):
        sector = len(blocks)
        blocks.append(bytearray(SECTOR))
        if isinstance(value, dict):
            blob = bytearray()
            for name, contents in value.items():
                child, size = append(contents)
                directory = isinstance(contents, dict)
                blob += record(name if directory else name + ";1", child, size, directory)
            blocks[sector][:len(blob)] = blob
            return sector, SECTOR
        blocks[sector][:len(value)] = value
        return sector, len(value)

    root, size = append(tree)
    pvd = blocks[16]
    pvd[:7] = b"\1CD001\1"
    struct.pack_into("<I", pvd, 80, len(blocks))
    struct.pack_into("<H", pvd, 128, SECTOR)
    pvd[156:190] = record("\0", root, size, True)
    return b"".join(blocks)


def raw(iso):
    return b"".join(b"\0"*24 + iso[i:i+SECTOR] + b"x"*280 for i in range(0,len(iso),SECTOR))


def main():
    exe = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as work:
        base = Path(work)
        dest = base/"installation"
        first, second, both, bad = (base/f"track-{n}" for n in range(4))
        first.write_bytes(make_disc(1))
        second.write_bytes(raw(make_disc(2)))
        both.write_bytes(raw(make_disc(3)))
        def run(*paths, ok=True):
            result = subprocess.run([exe, dest, *paths], capture_output=True, text=True)
            assert (result.returncode == 0) == ok, result.stderr
        run(second, first)
        install = dest/"install"
        cd1, cd2 = install/"Driver2CD1.bin", install/"Driver2CD2.bin"
        assert cd2.read_bytes() == second.read_bytes()
        installed = cd1.read_bytes()
        assert b"".join(installed[i+24:i+2072] for i in range(0,len(installed),2352)) == first.read_bytes()
        assert b"REDRIVER2-ISO2048" in installed[:2352]
        config = dest/"config.ini"
        assert b"install/Driver2CD1.bin" in config.read_bytes()
        config.write_bytes(b"custom settings")
        for content in (both.read_bytes(), raw(make_disc(0)), second.read_bytes()[:-2352], b"unrelated"):
            bad.write_bytes(content)
            run(bad, ok=False)
            assert cd1.read_bytes() == installed and cd2.read_bytes() == second.read_bytes()
        run(first, second)
        assert config.read_bytes() == b"custom settings"
        assert not (install/".driver2-import.tmp").exists()


if __name__ == "__main__":
    main()
