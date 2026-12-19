"""ArenaEDM generator CLI.

`--root` and `--namespace` are required. `--namespace ns1::ns2` means nested
namespaces.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

from arenaedm.errors import ArenaEDMError
from arenaedm.generate import render_model
from arenaedm.resolve import load_model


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
    gen.add_argument("--stem", help="Output file stem; defaults to the root type name")

    val = sub.add_parser("validate", help="Validate YAML schemas")
    add_common(val)

    dump = sub.add_parser("dump", help="Dump the resolved model as JSON")
    add_common(dump)
    dump.add_argument("-o", "--output", required=True)

    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        model = load_model(args.inputs, args.root, args.namespace)
        if args.command == "validate":
            sys.stdout.write(
                "validated %d type(s), root %s, namespace %s\n"
                % (len(model["types"]), model["root"], model["namespace_cpp"])
            )
            return 0
        if args.command == "dump":
            Path(args.output).write_text(json.dumps(model, indent=2, sort_keys=True) + "\n")
            return 0
        if args.templates != "generic" and not args.template_dir:
            raise ArenaEDMError(
                "unknown template set %r; use --templates generic or --template-dir"
                % args.templates
            )
        written = render_model(
            model,
            output_dir=args.output_dir,
            template_dir=args.template_dir,
            stem=args.stem,
        )
        for path in written:
            sys.stdout.write("wrote %s\n" % path)
        return 0
    except ArenaEDMError as exc:
        sys.stderr.write("arenaedm: %s\n" % exc)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
