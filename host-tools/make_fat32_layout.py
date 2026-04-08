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

CLUSTER_BIN = 3
CLUSTER_ETC = 4
CLUSTER_TMP = 5
CLUSTER_MOTD = 6
CLUSTER_README = 7

MOTD = b"MyVibeOS FAT32 demo volume."
README = b"/bin is reserved for later user programs."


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
    if name == '.':
        entry[0:11] = b'.          '
    else:
        entry[0:11] = b'..         '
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


def main(path):
    size = os.path.getsize(path)
    if size != TOTAL_SECTORS * SECTOR_SIZE:
        raise SystemExit(f"expected 64 MiB image, got {size} bytes")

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
    put_le32(fsinfo, 488, TOTAL_SECTORS - (RESERVED_SECTORS + FAT_COUNT * SECTORS_PER_FAT) - 6)
    put_le32(fsinfo, 492, 8)
    put_le16(fsinfo, 510, 0xAA55)

    fat = bytearray(SECTORS_PER_FAT * SECTOR_SIZE)
    entries = [0x0FFFFFF8, 0xFFFFFFFF, 0x0FFFFFFF, 0x0FFFFFFF, 0x0FFFFFFF,
               0x0FFFFFFF, 0x0FFFFFFF, 0x0FFFFFFF]
    for idx, value in enumerate(entries):
        put_le32(fat, idx * 4, value)

    root = bytearray(SECTOR_SIZE)
    root[0:32] = dirent('BIN', 0x10, CLUSTER_BIN, 0)
    root[32:64] = dirent('ETC', 0x10, CLUSTER_ETC, 0)
    root[64:96] = dirent('TMP', 0x10, CLUSTER_TMP, 0)

    bindir = bytearray(SECTOR_SIZE)
    bindir[0:32] = dot_entry('.', CLUSTER_BIN)
    bindir[32:64] = dot_entry('..', ROOT_CLUSTER)
    bindir[64:96] = dirent('README.TXT', 0x20, CLUSTER_README, len(README))

    etcdir = bytearray(SECTOR_SIZE)
    etcdir[0:32] = dot_entry('.', CLUSTER_ETC)
    etcdir[32:64] = dot_entry('..', ROOT_CLUSTER)
    etcdir[64:96] = dirent('MOTD.TXT', 0x20, CLUSTER_MOTD, len(MOTD))

    tmpdir = bytearray(SECTOR_SIZE)
    tmpdir[0:32] = dot_entry('.', CLUSTER_TMP)
    tmpdir[32:64] = dot_entry('..', ROOT_CLUSTER)

    with open(path, 'r+b') as f:
        f.seek(0)
        f.write(b'\x00' * size)
        write_sector(f, 0, bytes(boot))
        write_sector(f, 1, bytes(fsinfo))
        write_sector(f, 6, bytes(boot))
        write_sector(f, 7, bytes(fsinfo))
        for fat_index in range(FAT_COUNT):
            f.seek((RESERVED_SECTORS + fat_index * SECTORS_PER_FAT) * SECTOR_SIZE)
            f.write(fat)
        write_cluster(f, ROOT_CLUSTER, bytes(root))
        write_cluster(f, CLUSTER_BIN, bytes(bindir))
        write_cluster(f, CLUSTER_ETC, bytes(etcdir))
        write_cluster(f, CLUSTER_TMP, bytes(tmpdir))
        write_cluster(f, CLUSTER_MOTD, MOTD)
        write_cluster(f, CLUSTER_README, README)


if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise SystemExit('usage: make_fat32_layout.py <disk.img>')
    main(sys.argv[1])
