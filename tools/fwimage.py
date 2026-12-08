#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Checks a raw firmware image, fills in the descriptor's image size and
appends the CRC-32 trailer the firmware verifies at boot.

The checks are the ones a bad image would fail silently on the device:
vector table entries, the descriptor at its fixed offset, the version text
and the size limit of the application area.
"""
import argparse
import struct
import sys
import zlib

APP_BASE = 0x08002800
APP_SIZE = 22 * 1024
RAM_BASE = 0x20000000
RAM_SIZE = 4 * 1024
NUM_VECTORS = 16 + 35
RESERVED_VECTORS = (7, 8, 9, 10, 12, 13)
DESC_OFFSET = 0xD0
DESC_MAGIC = 0x57464754
DESC_FMT = '<IHBBIBBBB40s'


def fail(msg):
    sys.exit('fwimage: error: ' + msg)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--in', dest='inp', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--image-size', required=True,
                    help='__image_size from the link (hex)')
    ap.add_argument('--version', required=True)
    a = ap.parse_args()

    with open(a.inp, 'rb') as f:
        img = bytearray(f.read())
    size = int(a.image_size, 16)
    if len(img) != size:
        fail('raw image is %d bytes, the link says %d' % (len(img), size))
    if size % 4:
        fail('size %d not a multiple of 4' % size)
    if size + 4 > APP_SIZE:
        fail('image %d bytes + trailer exceeds %d' % (size, APP_SIZE))

    vec = struct.unpack_from('<%dI' % NUM_VECTORS, img, 0)
    sp = vec[0]
    if not RAM_BASE < sp <= RAM_BASE + RAM_SIZE or sp % 8:
        fail('initial SP 0x%08x' % sp)
    for i, v in enumerate(vec[1:], 1):
        if i in RESERVED_VECTORS or i in (4, 5, 6):
            if v != 0:
                fail('reserved vector %d = 0x%08x' % (i, v))
            continue
        if not v & 1 or not APP_BASE <= (v & ~1) < APP_BASE + size:
            fail('vector %d = 0x%08x is not a Thumb address in the image'
                 % (i, v))

    d = list(struct.unpack_from(DESC_FMT, img, DESC_OFFSET))
    if d[0] != DESC_MAGIC:
        fail('no descriptor at 0x%x' % DESC_OFFSET)
    text = d[9].rstrip(b'\0').decode('ascii')
    if text != a.version:
        fail('descriptor version %r, expected %r' % (text, a.version))
    if len('V00.' + text) > 57:
        fail('version text too long for the stock driver')
    d[4] = size
    struct.pack_into(DESC_FMT, img, DESC_OFFSET, *d)

    crc = zlib.crc32(img) & 0xFFFFFFFF
    img += struct.pack('<I', crc)
    with open(a.out, 'wb') as f:
        f.write(img)
    print('fwimage: %s: %d bytes (%d + CRC-32 0x%08x), %d bytes free, '
          'reset 0x%08x, version "%s"'
          % (a.out, len(img), size, crc, APP_SIZE - len(img), vec[1], text))


if __name__ == '__main__':
    main()
