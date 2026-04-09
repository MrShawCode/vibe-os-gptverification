#!/usr/bin/env python3
import os
import struct
import sys

SECTOR_SIZE = 512
TOTAL_SECTORS = 131072
RESERVED_SECTORS = 32
FAT_COUNT = 2
SECTORS_PER_CLUSTER = 1
SECTORS_PER_FAT = 1024
ROOT_CLUSTER = 2
LABEL = b"MYVIBEOS   "


def put_le16(buf, offset, value):
    buf[offset:offset + 2] = struct.pack("<H", value)


def put_le32(buf, offset, value):
    buf[offset:offset + 4] = struct.pack("<I", value)


def mk_short(name):
    base, dot, ext = name.partition('.')
    base = base.upper().encode('ascii')[:8].ljust(8, b' ')
    ext = ext.upper().encode('ascii')[:3].ljust(3, b' ')
    return base + ext


def dirent(name, attr, cluster, size):
    entry = bytearray(32)
    entry[0:11] = mk_short(name)
    entry[11] = attr
    put_le16(entry, 20, (cluster >> 16) & 0xffff)
    put_le16(entry, 26, cluster & 0xffff)
    put_le32(entry, 28, size)
    return bytes(entry)


def dot_entry(name, cluster):
    entry = bytearray(32)
    entry[0:11] = b'.          ' if name == '.' else b'..         '
    entry[11] = 0x10
    put_le16(entry, 20, (cluster >> 16) & 0xffff)
    put_le16(entry, 26, cluster & 0xffff)
    return bytes(entry)


def write_sector(f, lba, data):
    if len(data) > SECTOR_SIZE:
        raise ValueError("sector overflow")
    f.seek(lba * SECTOR_SIZE)
    f.write(data.ljust(SECTOR_SIZE, b'\x00'))


def write_cluster(f, cluster, data):
    data_start = RESERVED_SECTORS + FAT_COUNT * SECTORS_PER_FAT
    lba = data_start + (cluster - 2) * SECTORS_PER_CLUSTER
    write_sector(f, lba, data)


def split_clusters(data, cluster_size):
    return [data[i:i + cluster_size] for i in range(0, len(data), cluster_size)] or [b'']


def allocate_chain(fat_entries, count):
    start = len(fat_entries)
    for _ in range(count):
        fat_entries.append(0)
    for idx in range(start, start + count - 1):
        fat_entries[idx] = idx + 1
    fat_entries[start + count - 1] = 0x0FFFFFFF
    return start


def build_directory(entries):
    data = bytearray(SECTOR_SIZE)
    offset = 0
    for item in entries:
        data[offset:offset + 32] = item
        offset += 32
    return bytes(data)


def main(argv):
    if len(argv) < 2:
        raise SystemExit('usage: make_fat32_layout.py <disk.img> [user-elf ...]')

    image_path = argv[1]
    user_paths = argv[2:]
    size = os.path.getsize(image_path)
    if size != TOTAL_SECTORS * SECTOR_SIZE:
        raise SystemExit(f"expected 64 MiB image, got {size} bytes")

    cluster_size = SECTOR_SIZE * SECTORS_PER_CLUSTER
    fat_entries = [0x0FFFFFF8, 0xFFFFFFFF]

    motd_data = b"MyVibeOS FAT32 demo volume."
    readme_data = b"/bin is reserved for later user programs."

    root_entries = []
    bin_entries = []
    etc_entries = []
    tmp_entries = []
    cluster_payloads = {}

    root_cluster = allocate_chain(fat_entries, 1)
    bin_cluster = allocate_chain(fat_entries, 1)
    etc_cluster = allocate_chain(fat_entries, 1)
    tmp_cluster = allocate_chain(fat_entries, 1)

    root_entries.extend([
        dirent('BIN', 0x10, bin_cluster, 0),
        dirent('ETC', 0x10, etc_cluster, 0),
        dirent('TMP', 0x10, tmp_cluster, 0),
    ])
    bin_entries.extend([
        dot_entry('.', bin_cluster),
        dot_entry('..', root_cluster),
    ])
    etc_entries.extend([
        dot_entry('.', etc_cluster),
        dot_entry('..', root_cluster),
    ])
    tmp_entries.extend([
        dot_entry('.', tmp_cluster),
        dot_entry('..', root_cluster),
    ])

    def add_file(dir_entries, short_name, data):
        chunks = split_clusters(data, cluster_size)
        first_cluster = allocate_chain(fat_entries, len(chunks))
        for idx, chunk in enumerate(chunks):
            cluster_payloads[first_cluster + idx] = chunk
        dir_entries.append(dirent(short_name, 0x20, first_cluster, len(data)))

    add_file(bin_entries, 'README.TXT', readme_data)
    add_file(etc_entries, 'MOTD.TXT', motd_data)

    for user_path in user_paths:
        base = os.path.basename(user_path)
        with open(user_path, 'rb') as fp:
            data = fp.read()
        add_file(bin_entries, base.upper(), data)

    cluster_payloads[root_cluster] = build_directory(root_entries)
    cluster_payloads[bin_cluster] = build_directory(bin_entries)
    cluster_payloads[etc_cluster] = build_directory(etc_entries)
    cluster_payloads[tmp_cluster] = build_directory(tmp_entries)

    boot = bytearray(SECTOR_SIZE)
    boot[0:3] = b'\xeb\x58\x90'
    boot[3:11] = b'MYVIBEOS'
    put_le16(boot, 11, SECTOR_SIZE)
    boot[13] = SECTORS_PER_CLUSTER
    put_le16(boot, 14, RESERVED_SECTORS)
    boot[16] = FAT_COUNT
    put_le16(boot, 17, 0)
    put_le16(boot, 19, 0)
    boot[21] = 0xF8
    put_le16(boot, 22, 0)
    put_le16(boot, 24, 63)
    put_le16(boot, 26, 255)
    put_le32(boot, 28, 0)
    put_le32(boot, 32, TOTAL_SECTORS)
    put_le32(boot, 36, SECTORS_PER_FAT)
    put_le16(boot, 40, 0)
    put_le16(boot, 42, 0)
    put_le32(boot, 44, ROOT_CLUSTER)
    put_le16(boot, 48, 1)
    put_le16(boot, 50, 6)
    boot[64] = 0x80
    boot[66] = 0x29
    put_le32(boot, 67, 0x20260408)
    boot[71:82] = LABEL
    boot[82:90] = b'FAT32   '
    put_le16(boot, 510, 0xAA55)

    fsinfo = bytearray(SECTOR_SIZE)
    put_le32(fsinfo, 0, 0x41615252)
    put_le32(fsinfo, 484, 0x61417272)
    put_le32(fsinfo, 488, TOTAL_SECTORS - (RESERVED_SECTORS + FAT_COUNT * SECTORS_PER_FAT) - len(fat_entries))
    put_le32(fsinfo, 492, len(fat_entries))
    put_le16(fsinfo, 510, 0xAA55)

    fat = bytearray(SECTORS_PER_FAT * SECTOR_SIZE)
    for idx, value in enumerate(fat_entries):
        put_le32(fat, idx * 4, value)

    with open(image_path, 'r+b') as f:
        f.seek(0)
        f.write(b'\x00' * size)
        write_sector(f, 0, bytes(boot))
        write_sector(f, 1, bytes(fsinfo))
        write_sector(f, 6, bytes(boot))
        write_sector(f, 7, bytes(fsinfo))
        for fat_index in range(FAT_COUNT):
            f.seek((RESERVED_SECTORS + fat_index * SECTORS_PER_FAT) * SECTOR_SIZE)
            f.write(fat)
        for cluster, payload in cluster_payloads.items():
            write_cluster(f, cluster, payload)


if __name__ == '__main__':
    main(sys.argv)
