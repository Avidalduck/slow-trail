"""Validate an embedded-icon homebrew build, then create a reproducible SD ZIP."""
import argparse
import hashlib
from pathlib import Path
import struct
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

IMAGE_LIMIT = 512 * 1024
ZIP_LIMIT = 304 * 1024
SD_PATH = "3ds/slow-trail/slow-trail.3dsx"


def validate(image, icon):
    def require(ok, reason):
        if not ok:
            raise ValueError(reason)

    require(44 <= len(image) <= IMAGE_LIMIT, "missing, truncated or >512 KiB image")
    magic, header, reloc, version, flags, code, rodata, data, bss, off, size, romfs = struct.unpack_from(
        "<4sHH9I", image
    )
    require(magic == b"3DSX" and header == 44 and reloc == 8, "3DSX header")
    require(not (version or flags or romfs), "expected a standalone 3DSX")
    require(code > 0 and data >= bss, "invalid sections")
    require(header + 3 * reloc + code + rodata + data - bss <= off, "section overlap")
    require(size == 14016 and off + size == len(image), "truncated or misplaced SMDH")
    require(image[off:] == icon and icon[:4] == b"SMDH", "wrong embedded icon")
    require("Slow Trail".encode("utf-16-le") in icon, "missing title")


def pack(folder, output):
    image = (folder / "slow-trail.3dsx").read_bytes()
    validate(image, (folder / "slow-trail.smdh").read_bytes())
    files = {SD_PATH: image, "PLAY.txt": (folder / "PLAY.txt").read_bytes()}
    output.parent.mkdir(parents=True, exist_ok=True)
    with ZipFile(output, "w") as z:
        for name, data in files.items():
            item = ZipInfo(name)
            item.external_attr = 0o100644 << 16
            z.writestr(item, data, compress_type=ZIP_DEFLATED, compresslevel=9)
    with ZipFile(output) as z:
        if z.testzip() or {name: z.read(name) for name in z.namelist()} != files:
            raise ValueError("SD archive failed readback")
    if output.stat().st_size > ZIP_LIMIT:
        raise ValueError("SD ZIP exceeds project budget of 304 KiB")
    print(f"{len(image):,} bytes in 3DSX, {output.stat().st_size:,} bytes in SD ZIP")
    print(f"3DSX SHA256 {hashlib.sha256(image).hexdigest()}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("output", nargs="?", type=Path, default=Path("build/Slow-Trail.zip"))
    pack(Path(__file__).resolve().parents[1], parser.parse_args().output)
