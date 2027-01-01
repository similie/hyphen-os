"""python3 tools/firmware/test_firmware.py"""
import base64
import copy
import json
import subprocess
import tempfile
import unittest
from pathlib import Path

import firmware as tool

FILES = {name: name.encode() * 50 for _, name in tool.PLACES}


class Package(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        cls.keys = {name: cls.make_key(name) for name in ("daily", "spare", "stranger")}
        cls.trusted = [cls.keys["daily"][1], cls.keys["spare"][1]]

    @classmethod
    def tearDownClass(cls):
        cls.folder.cleanup()

    @classmethod
    def make_key(cls, name):
        file = Path(cls.folder.name, name)
        subprocess.run(["openssl", "genpkey", "-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256", "-out", file],
                       check=True, capture_output=True)
        return file, tool.openssl("pkey", "-in", file, "-pubout", check=True).stdout.decode().strip()

    def package(self, key="daily", files=FILES, board="t-pcie-sim7600"):
        text = tool.signed_text(files, "0.2.0", board)
        signature = tool.openssl("dgst", "-sha256", "-sign", self.keys[key][0], input=text.encode(), check=True).stdout
        return {"signed": text, "signature": base64.b64encode(signature).decode(), "parts": tool.parts_list(files),
                "files": {name: base64.b64encode(data).decode() for name, data in files.items()}}

    def refuses(self, package, words):
        with self.assertRaisesRegex(tool.Problem, words):
            tool.check_package(package, self.trusted)

    def test_takes_both_keys(self):
        self.assertIn("key 1 of 2", tool.check_package(self.package(), self.trusted))
        self.assertIn("key 2 of 2", tool.check_package(self.package("spare"), self.trusted))

    def test_refuses_other_keys(self):
        self.refuses(self.package("stranger"), "signature")
        with self.assertRaises(tool.Problem):
            tool.check_package(self.package(), [])

    def test_refuses_every_changed_file(self):
        for _, name in tool.PLACES:
            package = self.package()
            data = bytearray(FILES[name])
            data[7] ^= 1
            package["files"][name] = base64.b64encode(data).decode()
            self.refuses(package, "not the signed ones")

    def test_refuses_changed_text(self):
        package = self.package()
        package["signed"] = package["signed"].replace("0.2.0", "0.3.0")
        self.refuses(package, "signature")
        package = self.package()
        package["parts"] = package["parts"].replace("4096 ", "8192 ")
        self.refuses(package, "not the signed ones")

    def test_refuses_what_is_no_package(self):
        whole = self.package()
        for name in ("signed", "signature", "files"):
            package = copy.deepcopy(whole)
            del package[name]
            self.refuses(package, "no firmware package")
        self.refuses([], "no firmware package")
        whole["files"]["firmware.bin"] = "not base64!"
        self.refuses(whole, "no firmware package")

    def test_keys_in_comments_do_not_count(self):
        header = Path(self.folder.name, "keys.h")
        key = self.trusted[0]
        header.write_text('// R"(-----BEGIN PUBLIC KEY-----\n//   ...\n//   -----END PUBLIC KEY-----)",\n'
                          f'constexpr const char *KEYS[] = {{\n    R"({key})",\n    nullptr,\n}};\n')
        self.assertEqual([key], tool.trusted_keys(header))

    def test_sign_and_pack(self):
        folder = Path(self.folder.name, "out")
        folder.mkdir()
        for name, data in FILES.items():
            (folder / name).write_bytes(data)
        before, tool.trusted_keys = tool.trusted_keys, lambda: self.trusted
        try:
            tool.sign(folder, self.keys["spare"][0])
            tool.pack(folder)
            version, board = tool.define("BUILD_VERSION"), tool.define("HYPHEN_BOARD")
            file = folder / f"hyphen-os-{version}-{board}.json"
            tool.check(file)
            self.assertEqual(FILES["firmware.bin"], base64.b64decode(json.loads(file.read_text())["files"]["firmware.bin"]))
        finally:
            tool.trusted_keys = before

    def test_never_puts_a_key_into_the_repository(self):
        with self.assertRaisesRegex(tool.Problem, "repository"):
            tool.key(tool.ROOT / "my.key")


if __name__ == "__main__":
    unittest.main()
