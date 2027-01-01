#!/usr/bin/env python3
"""The finished firmware: collect what was built, sign it, pack it, check it.

Needs Python 3.9 and openssl, nothing else. See docs/signed-firmware.md.

  firmware.py collect FOLDER        copies the built files out of .pio
  firmware.py text FOLDER           writes the line that gets signed, FOLDER/signed.txt
  firmware.py sign FOLDER KEYFILE   signs it here, with a key of your own
  firmware.py pack FOLDER           checks the signature and writes the one file for Command Center
  firmware.py check FILE            checks such a file
  firmware.py key KEYFILE           makes a new key, protected by a password
"""
import base64
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SOFTWARE = "hyphen-os"
KIND = "hyphen-firmware-1"
APP = "firmware.bin"
# Where each file goes over USB. Over the air only the last one is used.
PLACES = [
    (0x1000, "bootloader.bin"),
    (0x8000, "partitions.bin"),
    (0xE000, "boot_app0.bin"),
    (0x10000, APP),
]
WORD = re.compile(r"[\w.+-]+")


class Problem(Exception):
    pass


def define(name):
    found = re.search(rf'^#define {name} "([^"]+)"$', (ROOT / "include/version.h").read_text(), re.M)
    if not found or not WORD.fullmatch(found[1]):
        raise Problem(f"No usable {name} in include/version.h")
    return found[1]


def trusted_keys(header=ROOT / "include/system/firmware-keys.h"):
    """The keys that the boards trust, without what is in comments."""
    code = re.sub(r"^\s*//.*$", "", header.read_text(), flags=re.M)
    return re.findall(r"-----BEGIN PUBLIC KEY-----\n.+?\n-----END PUBLIC KEY-----", code, re.S)


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def parts_list(files):
    """One line per file: address, size, checksum, name."""
    return "".join(f"{at} {len(files[name])} {sha256(files[name])} {name}\n" for at, name in PLACES)


def signed_text(files, version, board):
    app = files[APP]
    return " ".join([KIND, SOFTWARE, version, board, str(len(app)), sha256(app), sha256(parts_list(files).encode())])


def read_folder(folder):
    return {name: (Path(folder) / name).read_bytes() for _, name in PLACES}


def openssl(*arguments, **more):
    return subprocess.run(["openssl", *map(str, arguments)], capture_output=True, **more)


def signed_by(text, signature, keys):
    """The number of the key that signed this text, counted from 1, or 0."""
    with tempfile.TemporaryDirectory() as folder:
        sig, pem = Path(folder, "sig"), Path(folder, "pem")
        sig.write_bytes(signature)
        for number, key in enumerate(keys, 1):
            pem.write_text(key + "\n")
            if openssl("dgst", "-sha256", "-verify", pem, "-signature", sig, input=text.encode()).returncode == 0:
                return number
    return 0


def check_package(package, keys):
    """Raises a Problem when anything in the package isn't what was signed."""
    try:
        files = {name: base64.b64decode(package["files"][name], validate=True) for _, name in PLACES}
        text, signature = package["signed"], base64.b64decode(package["signature"], validate=True)
        kind, software, version, board, *_ = text.split(" ")
    except (KeyError, TypeError, ValueError) as problem:
        raise Problem(f"This is no firmware package: {problem!r}")
    number = signed_by(text, signature, keys)
    if not number:
        raise Problem("The signature is wrong, or from a key that isn't in firmware-keys.h")
    if text != signed_text(files, version, board) or package.get("parts") != parts_list(files):
        raise Problem("The files are not the signed ones")
    return f"{software} {version} for {board}, {len(files[APP])} bytes, signed with key {number} of {len(keys)}"


def collect(folder):
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    core = Path(os.environ.get("PLATFORMIO_CORE_DIR", Path.home() / ".platformio"))
    built = ROOT / ".pio/build/firmware"
    fixed = core / "packages/framework-arduinoespressif32/tools/partitions"
    for _, name in PLACES:
        shutil.copyfile((fixed if name == "boot_app0.bin" else built) / name, folder / name)
    print(signed_text(read_folder(folder), define("BUILD_VERSION"), define("HYPHEN_BOARD")))


def text(folder):
    line = signed_text(read_folder(folder), define("BUILD_VERSION"), define("HYPHEN_BOARD"))
    Path(folder, "signed.txt").write_text(line)  # no new line at the end, it would be signed too
    print(line)


def sign(folder, key):
    text(folder)
    # openssl asks for the password of the key itself
    if subprocess.run(["openssl", "dgst", "-sha256", "-sign", key, "-out", str(Path(folder, "signature.bin")),
                       str(Path(folder, "signed.txt"))]).returncode:
        raise Problem("openssl didn't sign it")


def pack(folder):
    files = read_folder(folder)
    version, board = define("BUILD_VERSION"), define("HYPHEN_BOARD")
    package = {
        "signed": signed_text(files, version, board),
        "signature": base64.b64encode(Path(folder, "signature.bin").read_bytes()).decode(),
        "parts": parts_list(files),
        "files": {name: base64.b64encode(files[name]).decode() for _, name in PLACES},
    }
    print(check_package(package, trusted_keys()))
    target = Path(folder, f"{SOFTWARE}-{version}-{board}.json")
    target.write_text(json.dumps(package, indent=1) + "\n")
    print(target)


def check(file):
    try:
        package = json.loads(Path(file).read_text())
    except ValueError as problem:
        raise Problem(f"This is no firmware package: {problem}")
    print(check_package(package, trusted_keys()))


def key(file):
    file = Path(file).expanduser().resolve()
    if file.exists():
        raise Problem(f"{file} exists already")
    if ROOT in file.parents:
        raise Problem("Not inside the repository, please. A private key must never be committed")
    old = os.umask(0o077)  # for you only
    made = subprocess.run(["openssl", "genpkey", "-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256",
                           "-aes-256-cbc", "-out", str(file)])
    os.umask(old)
    if made.returncode:
        file.unlink(missing_ok=True)
        raise Problem("openssl didn't make a key")
    print("\nNow the password once more, to read the public part. Only this part goes into firmware-keys.h:\n")
    subprocess.run(["openssl", "pkey", "-in", str(file), "-pubout"])


def main(arguments):
    commands = {"collect": (collect, 1), "text": (text, 1), "sign": (sign, 2), "pack": (pack, 1),
                "check": (check, 1), "key": (key, 1)}
    command, count = commands.get(arguments[0] if arguments else "", (None, 0))
    if not command or len(arguments) != count + 1:
        print(__doc__)
        return 2
    try:
        command(*arguments[1:])
    except (Problem, FileNotFoundError) as problem:
        print(f"Error: {problem}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
