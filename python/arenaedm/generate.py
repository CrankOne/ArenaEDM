"""Render generated C++ from a resolved ArenaEDM model."""

from __future__ import annotations

import json
from pathlib import Path
from typing import Any

from jinja2 import Environment, FileSystemLoader, StrictUndefined

from arenaedm.errors import ArenaEDMError

GENERIC_OUTPUTS = (
    ("decl.hh.j2", "include/{namespace_path}/{stem}.hh"),
    ("impl.cc.j2", "src/{stem}.cc"),
)


def default_template_dir() -> Path:
    here = Path(__file__).resolve()
    candidates = [
        here.parents[2] / "templates" / "cpp",
        here.parent / "templates" / "generic",
    ]
    for candidate in candidates:
        if (candidate / "decl.hh.j2").is_file():
            return candidate
    raise ArenaEDMError("generic templates were not found")


def load_outputs(template_dir: Path) -> list[tuple[str, str]]:
    manifest = template_dir / "manifest.json"
    if manifest.is_file():
        data = json.loads(manifest.read_text())
        outputs = data.get("outputs")
        if not isinstance(outputs, list) or not outputs:
            raise ArenaEDMError(f"{manifest} must contain a non-empty outputs list")
        result = []
        for item in outputs:
            result.append((item["template"], item["path"]))
        return result
    return list(GENERIC_OUTPUTS)


def render_model(
    model: dict[str, Any],
    *,
    output_dir: str | Path,
    template_dir: str | Path | None = None,
    stem: str | None = None,
) -> list[Path]:
    templates = Path(template_dir) if template_dir else default_template_dir()
    env = Environment(
        loader=FileSystemLoader(str(templates)),
        undefined=StrictUndefined,
        keep_trailing_newline=True,
        trim_blocks=True,
        lstrip_blocks=True,
    )
    context = dict(model)
    context["stem"] = stem or model["root"]
    written: list[Path] = []
    out_root = Path(output_dir)
    for template_name, path_tmpl in load_outputs(templates):
        template = env.get_template(template_name)
        rendered = template.render(**context)
        dest = out_root / path_tmpl.format(**context)
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_text(rendered)
        written.append(dest)
    return written
