#!/usr/bin/env python3
"""Bench helper for the Bluetooth link (docs/bluetooth.md). Standard library only.

  pairing.py code  --key src/certs/private-key.pem --id <device id> --nonce <16 hex digits>
  pairing.py frame '{"id":1,"op":"status"}' [--mtu 247]

"code" is also the reference for Command Center: it computes the pairing code from
the device's private key and the nonce in the advertisement.
"frame" prints the bytes to write from a generic app such as nRF Connect.
"""
import argparse
import hashlib
import hmac
import re


def pem_body(pem: str) -> str:
    match = re.search(r"-----BEGIN [^-]*-----(.*?)-----END ", pem, re.S)
    if not match:
        raise SystemExit("no PEM block in the key file")
    return re.sub(r"[ \t\r\n]", "", match.group(1))


def ble_key(pem: str, device_id: str) -> bytes:
    return hmac.new(pem_body(pem).encode(), b"hyphen-ble-v1:" + device_id.encode(), hashlib.sha256).digest()


def code(key: bytes, nonce: bytes) -> str:
    digest = hmac.new(key, nonce, hashlib.sha256).digest()
    return f"{int.from_bytes(digest[:8], 'big') % 1000000:06d}"


def frames(message: bytes, mtu: int):
    size = min(mtu - 3, 244) - 1
    chunks = [message[i:i + size] for i in range(0, len(message), size)] or [b""]
    for i, chunk in enumerate(chunks):
        header = (i & 0x3F) | (0x80 if i == 0 else 0) | (0x40 if i == len(chunks) - 1 else 0)
        yield bytes([header]) + chunk


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    c = commands.add_parser("code")
    c.add_argument("--key", required=True)
    c.add_argument("--id", required=True)
    c.add_argument("--nonce", required=True)
    f = commands.add_parser("frame")
    f.add_argument("message")
    f.add_argument("--mtu", type=int, default=247)
    args = parser.parse_args()
    if args.command == "code":
        nonce = bytes.fromhex(args.nonce)
        if len(nonce) != 8:
            raise SystemExit("the nonce is 8 bytes (16 hex digits)")
        with open(args.key, encoding="ascii") as key:
            print(code(ble_key(key.read(), args.id), nonce))
    else:
        for frame in frames(args.message.encode(), args.mtu):
            print(frame.hex())


if __name__ == "__main__":
    main()
