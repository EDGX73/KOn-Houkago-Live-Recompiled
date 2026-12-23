"""Decode/encode K-On GBIX/UVRT textures (.uvr) used for 2D sprites and text.

Supported here: palette datatype 3 (ABGR8888) with indexed8 (0x8A/0x8C) or
indexed4 (0x86/0x88) PSP-swizzled pixels -- the forms used by the menus.
See docs/ASSET_FORMATS.md.  `decode` writes a PNG; `encode` rebuilds a .uvr
from an edited PNG, keeping the original header and palette layout (the PNG
colours must exist in the original palette, or a new palette is built when
the image has at most the original palette size).
"""
from __future__ import annotations

import argparse
from pathlib import Path
import struct
from PIL import Image


class UvrTexture:
    MAGIC_GBIX = b"GBIX"
    MAGIC_UVRT = b"UVRT"
    SUPPORTED_IMAGE_TYPES = (0x86, 0x88, 0x8A, 0x8C)

    def __init__(self) -> None:
        self.width: int = 0
        self.height: int = 0
        self.image_depth: int = 0
        self.color_palette: list[tuple[int, int, int, int]] = []
        self.pixel_offset: int = 0

    def parse(self, data: bytes) -> None:
        if data[:4] != self.MAGIC_GBIX or data[16:20] != self.MAGIC_UVRT:
            raise ValueError("not a GBIX/UVRT texture")
        datatype = data[0x18]
        imagetype = data[0x19]
        self.width, self.height = struct.unpack_from("<HH", data, 0x1C)
        if datatype != 3 or imagetype not in self.SUPPORTED_IMAGE_TYPES:
            raise ValueError(f"unsupported texture type {datatype:#x}/{imagetype:#x}")
        bits = 8 if imagetype in (0x8A, 0x8C) else 4
        palette_size = 1 << bits
        self.image_depth = bits
        self.color_palette = [
            struct.unpack_from("<4B", data, 0x20 + i * 4)
            for i in range(palette_size)
        ]
        self.pixel_offset = 0x20 + palette_size * 4

    def unswizzle(self, raw: bytes) -> bytes:
        row_bytes = self.width * self.image_depth // 8
        out = bytearray(row_bytes * self.height)
        src = 0
        for by in range(0, self.height, 8):
            for bx in range(0, row_bytes, 16):
                for y in range(8):
                    start = (by + y) * row_bytes + bx
                    out[start:start + 16] = raw[src:src + 16]
                    src += 16
        return bytes(out)

    def swizzle(self, linear: bytes) -> bytes:
        row_bytes = self.width * self.image_depth // 8
        out = bytearray()
        for by in range(0, self.height, 8):
            for bx in range(0, row_bytes, 16):
                for y in range(8):
                    start = (by + y) * row_bytes + bx
                    out += linear[start:start + 16]
        return bytes(out)

    def decode(self, path: Path) -> Image.Image:
        data = path.read_bytes()
        self.parse(data)
        pixel_bytes = self.width * self.height * self.image_depth // 8
        raw_pixels = data[self.pixel_offset:self.pixel_offset + pixel_bytes]
        linear = self.unswizzle(raw_pixels)
        if self.image_depth == 8:
            indices = list(linear)
        else:
            indices = [v for b in linear for v in (b & 15, b >> 4)]
        image = Image.new("RGBA", (self.width, self.height))
        image.putdata([tuple(self.color_palette[i]) for i in indices])
        return image

    def encode(self, original: Path, png: Path, output: Path) -> None:
        data = bytearray(original.read_bytes())
        self.parse(bytes(data))
        palette = list(self.color_palette)
        image = Image.open(png).convert("RGBA")
        if image.size != (self.width, self.height):
            raise ValueError("edited image must keep the original size")
        pixels = list(image.getdata())
        lookup = {tuple(c): i for i, c in reversed(list(enumerate(palette)))}
        missing = sorted({p for p in pixels if p not in lookup})
        if missing:
            used = sorted(set(pixels))
            if len(used) > len(palette):
                raise ValueError(f"{len(used)} colours do not fit a {len(palette)}-entry palette")
            palette = used + [(0, 0, 0, 0)] * (len(palette) - len(used))
            lookup = {c: i for i, c in enumerate(palette)}
            for i, color in enumerate(palette):
                struct.pack_into("<4B", data, 0x20 + i * 4, *color)
        indices = [lookup[p] for p in pixels]
        if self.image_depth == 8:
            linear = bytes(indices)
        else:
            linear = bytes(
                indices[i] | (indices[i + 1] << 4)
                for i in range(0, len(indices), 2)
            )
        end = self.pixel_offset + len(linear)
        data[self.pixel_offset:end] = self.swizzle(linear)
        output.write_bytes(bytes(data))


def parse(data: bytes) -> tuple[int, int, int, list[tuple[int, int, int, int]], int]:
    texture = UvrTexture()
    texture.parse(data)
    return (
        texture.width,
        texture.height,
        texture.image_depth,
        texture.color_palette,
        texture.pixel_offset,
    )


def unswizzle(raw: bytes, width: int, height: int, bits: int) -> bytes:
    texture = UvrTexture()
    texture.width = width
    texture.height = height
    texture.image_depth = bits
    return texture.unswizzle(raw)


def swizzle(linear: bytes, width: int, height: int, bits: int) -> bytes:
    texture = UvrTexture()
    texture.width = width
    texture.height = height
    texture.image_depth = bits
    return texture.swizzle(linear)


def decode(path: Path) -> Image.Image:
    return UvrTexture().decode(path)


def encode(original: Path, png: Path, output: Path) -> None:
    UvrTexture().encode(original, png, output)


def main() -> None:
    parser = argparse.ArgumentParser()
    subparsers = parser.add_subparsers(dest="command", required=True)

    decode_parser = subparsers.add_parser("decode")
    decode_parser.add_argument("uvr", type=Path)
    decode_parser.add_argument("png", type=Path)

    encode_parser = subparsers.add_parser("encode")
    encode_parser.add_argument("original", type=Path)
    encode_parser.add_argument("png", type=Path)
    encode_parser.add_argument("output", type=Path)

    args = parser.parse_args()
    if args.command == "decode":
        final_image = UvrTexture().decode(args.uvr)
        final_image.save(args.png)
    else:
        UvrTexture().encode(args.original, args.png, args.output)


if __name__ == "__main__":
    main()
