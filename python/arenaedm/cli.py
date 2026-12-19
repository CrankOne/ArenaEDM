"""ArenaEDM generator CLI skeleton.

`--root` and `--namespace` are required. Generation itself is not implemented
in this skeleton.
"""

from __future__ import annotations

import argparse
import sys


def parse_namespace(value: str) -> list[str]:
    parts = value.split("::")
    if not value or any(not part.isidentifier() for part in parts):
        raise argparse.ArgumentTypeError(
            "namespace must be a C++ nested name such as ns1::ns2"
        )
    return parts


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(prog="arenaedm")
    sub = parser.add_subparsers(dest="command", required=True)

    def add_common(p: argparse.ArgumentParser) -> None:
        p.add_argument("--root", required=True, help="Root type name")
        p.add_argument(
            "--namespace",
            required=True,
            type=parse_namespace,
            help="Target C++ namespace, for example arenaedm::toy",
        )
        p.add_argument("inputs", nargs="+", help="YAML schema files")

    gen = sub.add_parser("generate", help="Generate C++ sources from YAML")
    add_common(gen)
    gen.add_argument("--templates", default="generic")
    gen.add_argument("--template-dir")
    gen.add_argument("--output-dir", default=".")

    val = sub.add_parser("validate", help="Validate YAML schemas")
    add_common(val)

    dump = sub.add_parser("dump", help="Dump the resolved model as JSON")
    add_common(dump)
    dump.add_argument("-o", "--output", required=True)

    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    sys.stderr.write(
        "arenaedm %s: generator is not implemented in this skeleton\n"
        % args.command
    )
    return 2


if __name__ == "__main__":
    raise SystemExit(main())
