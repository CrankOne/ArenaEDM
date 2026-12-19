import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PYTHON = ROOT / "python"
TOY = ROOT / "docs" / "examples" / "toy-event.yaml"
BUILD_LIB = ROOT / "build"


def run_cli(args, cwd=None):
    env = os.environ.copy()
    env["PYTHONPATH"] = str(PYTHON) + os.pathsep + env.get("PYTHONPATH", "")
    return subprocess.run(
        [sys.executable, "-m", "arenaedm", *args],
        cwd=cwd or ROOT,
        env=env,
        text=True,
        capture_output=True,
    )


class GeneratorTests(unittest.TestCase):
    def test_validate_toy(self):
        result = run_cli(
            ["validate", "--root", "Event", "--namespace", "arenaedm::toy", str(TOY)]
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("root Event", result.stdout)

    def test_missing_root_and_namespace(self):
        missing_root = run_cli(["validate", "--namespace", "arenaedm::toy", str(TOY)])
        self.assertNotEqual(missing_root.returncode, 0)
        missing_ns = run_cli(["validate", "--root", "Event", str(TOY)])
        self.assertNotEqual(missing_ns.returncode, 0)

    def test_namespace_nested_parse(self):
        result = run_cli(
            ["validate", "--root", "Event", "--namespace", "arenaedm::toy", str(TOY)]
        )
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_rejects_unknown_key_and_type(self):
        with tempfile.TemporaryDirectory() as tmp:
            bad_key = Path(tmp) / "bad-key.yaml"
            bad_key.write_text(
                '$version: "1.0"\n'
                "Hit:\n"
                "  energy:\n"
                "    type: { cppType: double }\n"
                "    doc: e\n"
                "    hdqlOpts: {}\n"
            )
            result = run_cli(
                ["validate", "--root", "Hit", "--namespace", "toy", str(bad_key)]
            )
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("unknown attribute keys", result.stderr)

            bad_type = Path(tmp) / "bad-type.yaml"
            bad_type.write_text('$version: "1.0"\nHit:\n  raw: Missing @ gone\n')
            result = run_cli(
                ["validate", "--root", "Hit", "--namespace", "toy", str(bad_type)]
            )
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("unresolved type", result.stderr)

    def test_order_independent_split_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            hits = Path(tmp) / "hits.yaml"
            event = Path(tmp) / "event.yaml"
            hits.write_text(
                """
$version: "1.0"
$extern-types: [DetKey]
Hit:
  energy: double @ Deposited energy
"""
            )
            event.write_text(
                """
$version: "1.0"
$extern-types: [DetKey]
Event:
  hits:
    type:
      setOf: Hit
      idxBy: DetKey
      features: [sparse]
    doc: Hits
"""
            )
            first = run_cli(
                [
                    "dump",
                    "--root",
                    "Event",
                    "--namespace",
                    "arenaedm::toy",
                    "-o",
                    str(Path(tmp) / "a.json"),
                    str(hits),
                    str(event),
                ]
            )
            second = run_cli(
                [
                    "dump",
                    "--root",
                    "Event",
                    "--namespace",
                    "arenaedm::toy",
                    "-o",
                    str(Path(tmp) / "b.json"),
                    str(event),
                    str(hits),
                ]
            )
            self.assertEqual(first.returncode, 0, first.stderr)
            self.assertEqual(second.returncode, 0, second.stderr)
            a = json.loads((Path(tmp) / "a.json").read_text())
            b = json.loads((Path(tmp) / "b.json").read_text())
            self.assertEqual(a["type_names"], b["type_names"])
            self.assertEqual(
                [t["pool_id"] for t in a["types"]],
                [t["pool_id"] for t in b["types"]],
            )

    def test_generate_and_compile_toy(self):
        if not (BUILD_LIB / "libarenaedm.a").is_file():
            self.skipTest("C++ library is not built")
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp)
            result = run_cli(
                [
                    "generate",
                    "--root",
                    "Event",
                    "--namespace",
                    "arenaedm::toy",
                    "--output-dir",
                    str(out),
                    str(TOY),
                ]
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            header = out / "include" / "arenaedm" / "toy" / "Event.hh"
            source = out / "src" / "Event.cc"
            self.assertTrue(header.is_file())
            self.assertTrue(source.is_file())
            detkey = out / "include" / "toy_detkey.hh"
            detkey.write_text(
                """
#pragma once
#include <cstddef>
#include <functional>
struct DetKey {
    int id;
    bool operator==(const DetKey & other) const { return id == other.id; }
};
namespace std {
template<> struct hash<DetKey> {
    size_t operator()(const DetKey & key) const { return static_cast<size_t>(key.id); }
};
}
"""
            )
            # The toy schema includes no DetKey header; inject one for compilation.
            text = header.read_text().replace(
                '#include "arenaedm/arenaedm.hh"',
                '#include "arenaedm/arenaedm.hh"\n#include "toy_detkey.hh"',
            )
            header.write_text(text)
            main = out / "main.cc"
            main.write_text(
                """
#include "arenaedm/toy/Event.hh"
#include <iostream>
int main() {
    arenaedm::mem::MemoryBlock block(1 << 16);
    arenaedm::LocalMemory lmem(block);
    auto event = lmem.create<arenaedm::toy::Event>(lmem);
    auto hit = lmem.create<arenaedm::toy::Hit>();
    hit->energy = 3.5;
    event->hits.emplace(DetKey{7}, hit);
    arenaedm::util::reset(*event);
    if (!event->hits.empty()) return 1;
    if (hit->energy != 3.5) return 1;
    return 0;
}
"""
            )
            compile = subprocess.run(
                [
                    "g++",
                    "-std=c++17",
                    "-I",
                    str(ROOT / "include"),
                    "-I",
                    str(BUILD_LIB / "include"),
                    "-I",
                    str(out / "include"),
                    str(source),
                    str(main),
                    str(BUILD_LIB / "libarenaedm.a"),
                    "-o",
                    str(out / "toy"),
                ],
                text=True,
                capture_output=True,
            )
            self.assertEqual(compile.returncode, 0, compile.stderr)
            run = subprocess.run([str(out / "toy")], text=True, capture_output=True)
            self.assertEqual(run.returncode, 0, run.stderr)


if __name__ == "__main__":
    unittest.main()
