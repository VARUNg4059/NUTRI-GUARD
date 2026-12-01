"""Generate sector-1 user-block contents for a NEW, unused Classic 1K strip."""

import argparse
import binascii
import struct
from datetime import datetime

if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("--batch", type=int, required=True)
    p.add_argument(
        "--expires", required=True, help="first invalid UTC instant, ISO 8601"
    )
    p.add_argument("--mask", type=lambda s: int(s, 0), required=True)
    args = p.parse_args()
    expiry = datetime.fromisoformat(args.expires.replace("Z", "+00:00"))
    if (
        expiry.utcoffset() is None
        or not 0 < args.batch <= 0xFFFFFFFF
        or not 0 < args.mask < 128
    ):
        p.error("supply timezone, positive uint32 batch and 7-bit nonzero mask")
    if not 0 < expiry.timestamp() <= 0xFFFFFFFF:
        p.error("expiry outside tag range")
    raw = struct.pack(
        "<4sIIBB", b"NG01", args.batch, int(expiry.timestamp()), args.mask, 0
    )
    print("Block 4:", (raw + struct.pack("<H", binascii.crc_hqx(raw, 0xFFFF))).hex(" "))
    print("Block 5:", bytes(16).hex(" "))
