#!/usr/bin/env python3
"""Build a plaintext Horizon RomFS storage image from a validated NUP package."""

import argparse
from dataclasses import dataclass
import os
from pathlib import Path
import shutil
import struct
import tempfile

import nup


END = 0xffffffff
DATA_START = 0x200
HEADER = struct.Struct('<10Q')
DIRECTORY = struct.Struct('<6I')
FILE = struct.Struct('<IIQQII')


def align(value, boundary):
    return (value + boundary - 1) & -boundary


def name_hash(parent, name):
    value = parent ^ 123456789
    for byte in name:
        value = ((value >> 5) | ((value & 31) << 27)) ^ byte
    return value


@dataclass
class Entry:
    name: bytes
    parent: int
    offset: int
    sibling: int = END
    first_dir: int = END
    first_file: int = END
    data_offset: int = 0
    size: int = 0


def encode_table(entries, record):
    buckets = [END] * max(3, len(entries) * 2 + 1)
    table = bytearray()
    for entry in entries:
        index = name_hash(entry.parent, entry.name) % len(buckets)
        link = buckets[index]
        buckets[index] = entry.offset
        body = (entry.first_dir, entry.first_file) if record is DIRECTORY else (entry.data_offset, entry.size)
        table.extend(record.pack(entry.parent, entry.sibling, *body, link, len(entry.name)))
        table.extend(entry.name)
        table.extend(bytes(-len(entry.name) % 4))
    return struct.pack(f'<{len(buckets)}I', *buckets), table


def write_romfs(package, root, image):
    dirs = [Entry(b'', 0, 0)]
    files = []
    dir_offsets = {'': dirs[0]}
    dir_end, file_end = DIRECTORY.size, 0
    count = 0
    image.seek(DATA_START)
    for relative, subdirs, names in package.walk(root):
        parent = dir_offsets[relative]
        previous = None
        for name in subdirs:
            raw_name = name.encode('utf-8')
            entry = Entry(raw_name, parent.offset, dir_end)
            dir_end += DIRECTORY.size + align(len(raw_name), 4)
            if dir_end >= END:
                raise ValueError('directory table exceeds the RomFS offset range')
            if previous is None:
                parent.first_dir = entry.offset
            else:
                previous.sibling = entry.offset
            previous = entry
            dirs.append(entry)
            dir_offsets[f'{relative}/{name}' if relative else name] = entry
        previous = None
        for name in names:
            raw_name = name.encode('utf-8')
            path = f'{relative}/{name}' if relative else name
            node = package.find(path, root)
            size = package.file_size(node)
            image.seek(align(image.tell(), 16))
            start = image.tell()
            with package.open(node) as source:
                shutil.copyfileobj(source, image, min(size + 1, 4 << 20))
            if image.tell() - start != size:
                raise ValueError(f'incomplete RomFS file: {path}')
            entry = Entry(raw_name, parent.offset, file_end, data_offset=start - DATA_START, size=size)
            file_end += FILE.size + align(len(raw_name), 4)
            if file_end >= END:
                raise ValueError('file table exceeds the RomFS offset range')
            if previous is None:
                parent.first_file = entry.offset
            else:
                previous.sibling = entry.offset
            previous = entry
            files.append(entry)
            count += 1

    image.seek(align(image.tell(), 4))
    layout = [HEADER.size]
    for section in (*encode_table(dirs, DIRECTORY), *encode_table(files, FILE)):
        layout.extend((image.tell(), len(section)))
        image.write(section)
    layout.append(DATA_START)
    image.seek(0)
    image.write(HEADER.pack(*layout))
    return count


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('package', type=Path)
    parser.add_argument('image', type=Path)
    parser.add_argument('--selector', default='base')
    args = parser.parse_args()
    try:
        package = nup.Nup(args.package)
        root = package.find(f'{args.selector}/romfs')
        if args.image.exists():
            raise FileExistsError(args.image)
        with tempfile.TemporaryDirectory(prefix='.horizon-romfs-', dir=args.image.parent) as scratch:
            image = Path(scratch) / 'romfs'
            with image.open('wb') as output:
                count = write_romfs(package, root, output)
            os.link(image, args.image)
        print(f'Wrote {count} files to {args.image}')
    except (OSError, ValueError) as error:
        parser.exit(1, f'[RED] {error}\n')


if __name__ == '__main__':
    main()
