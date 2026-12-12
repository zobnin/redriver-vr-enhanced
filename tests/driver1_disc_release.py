"""Driver 1 import names an unsupported release before it reads any game file."""
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True  # Keep the shared helper's cache out of tests/.
from disc_import import SECTOR, iso


def disc(serial, tree):
    return iso({"SYSTEM.CNF": f"BOOT = cdrom:\\{serial};1\r\n".encode("ascii"),
                serial: b"PS-X EXE".ljust(SECTOR, b"\0"), **tree})


def main():
    exe = Path(sys.argv[1]).resolve()
    driver = {"DRIVER": {"MISSIONS": {"MISSION.BLK": b"missions"}}}
    cases = [
        (disc("SLES_123.45", driver), "The European Driver disc SLES_123.45 is not supported"),
        (disc("SLUS_011.61", {"DRIVER2": {"FRONTEND.BIN": b"ui"}}), "Not a Driver disc (boots SLUS_011.61)"),
        # The US release passes on to the content checks.
        (disc("SLUS_008.42", driver), "Missing or unsupported disc resource: SLUS_008.42"),
    ]
    with tempfile.TemporaryDirectory() as work:
        image, dest = Path(work)/"driver.iso", Path(work)/"data"
        for content, message in cases:
            image.write_bytes(content)
            result = subprocess.run([exe, image, dest], capture_output=True, text=True)
            assert result.returncode == 1 and message in result.stderr, result.stderr
            assert not dest.exists()


if __name__ == "__main__":
    main()
