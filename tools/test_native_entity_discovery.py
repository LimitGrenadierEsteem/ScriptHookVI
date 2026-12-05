"""Synthetic PE metadata fixtures; no title-derived data."""
import hashlib
import pathlib
import struct
import tempfile
import unittest

from native_entity_discovery import inventory, scan


def synthetic_image():
    image = bytearray(0x800)
    def write(fmt, offset, *args):
        struct.pack_into(fmt, image, offset, *args)
    image[0:2] = b"MZ"
    write("<I", 60, 0x80)
    image[0x80:0x84] = b"PE\0\0"
    write("<HH", 0x84, 0x8664, 2)
    write("<H", 0x94, 0xf0)
    opt = 0x98
    write("<H", opt, 0x20b)
    base = 0x140000000
    write("<Q", opt+24, base)
    write("<I", opt+108, 16)
    st = opt+0xf0
    write("<4I", st+8, 0x200, 0x1000, 0x200, 0x200)
    write("<I", st+36, 0x60000020)
    write("<4I", st+48, 0x400, 0x2000, 0x400, 0x400)
    write("<I", st+76, 0x40000040)
    name = b".?AVSyntheticEntityPool@@\0"
    image[0x450:0x450+len(name)] = name
    # MSVC-like locator -> type descriptor / hierarchy, self RVA checked.
    write("<6I", 0x500, 1, 0, 0, 0x2040, 0x2140, 0x2100)
    write("<4I", 0x540, 0, 0, 1, 0x2160)
    write("<I", 0x560, 0x2140)
    write("<QQ", 0x580, base+0x2100, base+0x1000)
    return image


class InventoryTests(unittest.TestCase):
    def test_linked_type_does_not_authorize_abi(self):
        report = inventory(synthetic_image())
        self.assertEqual(report["unique_vtable_linked_types"], 1)
        self.assertEqual(report["candidate_type_counts"]["entity"]["vtable_linked_types"], 1)
        self.assertEqual(report["candidate_type_counts"]["pool_or_allocator"]["vtable_linked_types"], 1)
        self.assertFalse(report["gameplay_abi_verified"])
        self.assertFalse(report["capability_authorization"])
        self.assertNotIn("SyntheticEntityPool", str(report))

    def test_name_alone_is_not_linked(self):
        image = synthetic_image()
        struct.pack_into("<I", image, 0x514, 0)
        report = inventory(image)
        self.assertEqual(report["unique_candidates"], 1)
        self.assertEqual(report["unique_locator_types"], 0)
        self.assertEqual(report["unique_vtable_linked_types"], 0)

    def test_vtable_requires_executable_target(self):
        image = synthetic_image()
        struct.pack_into("<Q", image, 0x588, 0x140002000)
        report = inventory(image)
        self.assertEqual(report["unique_locator_types"], 1)
        self.assertEqual(report["unique_vtable_linked_types"], 0)

    def test_invalid_hierarchy_rejected(self):
        image = synthetic_image()
        struct.pack_into("<I", image, 0x548, 4097)
        self.assertEqual(inventory(image)["unique_locator_types"], 0)

    def test_malformed_pe_refused(self):
        with self.assertRaises(ValueError):
            inventory(b"MZ" + b"\0"*62)
        image = synthetic_image()
        struct.pack_into("<I", image, 0x19c, 0xffffffff)
        with self.assertRaises(ValueError):
            inventory(image)

    def test_guarded_payload_requires_both_hashes(self):
        with tempfile.TemporaryDirectory() as directory:
            p=pathlib.Path(directory)/"wrapped.exe"
            payload=synthetic_image()
            prefix=b"MZ"+b"\\0"*62
            data=prefix+payload+b"SUNWARD-GUARD-V1"+struct.pack("<QQ",len(prefix),len(payload))
            p.write_bytes(data)
            wrapper_hash=hashlib.sha256(data).hexdigest()
            payload_hash=hashlib.sha256(payload).hexdigest()
            report=scan(p,wrapper_hash,payload_hash)
            self.assertEqual(report["payload_sha256"],payload_hash)
            self.assertEqual(report["unique_vtable_linked_types"],1)
            with self.assertRaisesRegex(ValueError,"payload SHA-256 mismatch"):
                scan(p,wrapper_hash,"0"*64)
            self.assertEqual(p.read_bytes(),data)

    def test_hash_gate_and_read_only_file(self):
        with tempfile.TemporaryDirectory() as directory:
            p = pathlib.Path(directory) / "fixture.exe"
            data = synthetic_image()
            p.write_bytes(data)
            with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
                scan(p, "0"*64)
            report = scan(p, hashlib.sha256(data).hexdigest())
            self.assertEqual(report["unique_vtable_linked_types"], 1)
            self.assertEqual(p.read_bytes(), data)


if __name__ == "__main__":
    unittest.main(verbosity=2)
