"""Load, merge, and validate ArenaEDM YAML schema 1.0 documents."""

from __future__ import annotations

import re
from pathlib import Path
from typing import Any

import yaml

from arenaedm.errors import SchemaError

SCHEMA_VERSION = "1.0"

DOCUMENT_KEYS = {
    "$version",
    "$doc",
    "$include-decl",
    "$include-impl",
    "$preamble-decl",
    "$preamble-impl",
    "$extern-types",
}
TYPE_KEYS = {"$doc", "$naturalKey", "$inherits", "$customGetters"}
ATTR_KEYS = {"type", "doc", "getter", "reset"}
COLLECTION_KEYS = {"setOf", "idxBy", "features", "staticSize", "mainAssociation"}
UNION_KEYS = {"oneOf"}
CPPTYPE_KEYS = {"cppType"}
REF_KEYS = {"ref"}
GETTER_KEYS = {"cpp", "doc"}
FEATURES = {"ordered", "sparse", "ambig"}

BUILTINS = {
    "bool",
    "char",
    "signed char",
    "unsigned char",
    "short",
    "unsigned short",
    "int",
    "unsigned",
    "unsigned int",
    "long",
    "unsigned long",
    "long long",
    "unsigned long long",
    "float",
    "double",
    "long double",
    "int8_t",
    "uint8_t",
    "int16_t",
    "uint16_t",
    "int32_t",
    "uint32_t",
    "int64_t",
    "uint64_t",
    "size_t",
    "ptrdiff_t",
}

SHORT_RE = re.compile(
    r"^(?P<type>.+?)(?P<arrays>(?:\s*\[[^\]]+\])+)?\s*@\s*(?P<doc>.+)$"
)
ARRAY_RE = re.compile(r"\[\s*([0-9]+(?:\s*,\s*[0-9]+)*)\s*\]")
IDENT_RE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")


def is_identifier(name: str) -> bool:
    return bool(IDENT_RE.match(name))


def parse_static_size(text: str, *, path: str, type_name: str, attr_name: str) -> list[int]:
    sizes: list[int] = []
    for match in ARRAY_RE.finditer(text):
        for part in match.group(1).split(","):
            value = int(part.strip())
            if value <= 0:
                raise SchemaError(
                    "static size must be a positive integer",
                    path=path,
                    type_name=type_name,
                    attr_name=attr_name,
                )
            sizes.append(value)
    if not sizes:
        raise SchemaError(
            f"invalid array suffix {text!r}",
            path=path,
            type_name=type_name,
            attr_name=attr_name,
        )
    return sizes


def parse_short_form(
    text: str, *, path: str, type_name: str, attr_name: str
) -> dict[str, Any]:
    match = SHORT_RE.match(text.strip())
    if not match:
        raise SchemaError(
            f'short form {text!r} must look like "Type @ documentation"',
            path=path,
            type_name=type_name,
            attr_name=attr_name,
        )
    type_name_text = match.group("type").strip()
    arrays = match.group("arrays")
    doc = match.group("doc").strip()
    if not type_name_text or not doc:
        raise SchemaError(
            "short form requires a type and documentation",
            path=path,
            type_name=type_name,
            attr_name=attr_name,
        )
    if arrays:
        return {
            "type": {
                "setOf": type_name_text,
                "staticSize": parse_static_size(
                    arrays, path=path, type_name=type_name, attr_name=attr_name
                ),
                "features": ["ordered"],
            },
            "doc": doc,
        }
    return {"type": {"name": type_name_text}, "doc": doc}


def _require_mapping(value: Any, message: str, **loc: str) -> dict[str, Any]:
    if not isinstance(value, dict):
        raise SchemaError(message, **loc)
    return value


def _unknown_keys(mapping: dict[str, Any], allowed: set[str], message: str, **loc: str) -> None:
    unknown = sorted(set(mapping) - allowed)
    if unknown:
        raise SchemaError(f"{message}: {', '.join(unknown)}", **loc)


def normalize_type_form(
    form: Any, *, path: str, type_name: str, attr_name: str
) -> dict[str, Any]:
    if isinstance(form, str):
        return {"name": form.strip()}
    mapping = _require_mapping(
        form,
        "type form must be a string or mapping",
        path=path,
        type_name=type_name,
        attr_name=attr_name,
    )
    keys = set(mapping)
    if "cppType" in mapping:
        cpp = mapping.get("cppType")
        if not isinstance(cpp, str) or not cpp.strip():
            raise SchemaError(
                "cppType must be a non-empty string",
                path=path,
                type_name=type_name,
                attr_name=attr_name,
            )
        _unknown_keys(
            mapping,
            CPPTYPE_KEYS,
            "unknown cppType keys",
            path=path,
            type_name=type_name,
            attr_name=attr_name,
        )
        return {"cppType": cpp.strip()}
    if keys == REF_KEYS:
        ref = mapping.get("ref")
        if not isinstance(ref, str) or not ref.strip():
            raise SchemaError(
                "ref must be a non-empty string",
                path=path,
                type_name=type_name,
                attr_name=attr_name,
            )
        return {"ref": ref.strip()}
    if "oneOf" in mapping:
        _unknown_keys(
            mapping,
            UNION_KEYS,
            "unknown union keys",
            path=path,
            type_name=type_name,
            attr_name=attr_name,
        )
        alts = mapping["oneOf"]
        if not isinstance(alts, dict) or not alts:
            raise SchemaError(
                "oneOf must be a non-empty mapping",
                path=path,
                type_name=type_name,
                attr_name=attr_name,
            )
        normalized = {}
        for alt_name, alt_def in alts.items():
            if not is_identifier(str(alt_name)):
                raise SchemaError(
                    f"union alternative {alt_name!r} is not an identifier",
                    path=path,
                    type_name=type_name,
                    attr_name=attr_name,
                )
            normalized[str(alt_name)] = normalize_attribute(
                alt_def, path=path, type_name=type_name, attr_name=f"{attr_name}.{alt_name}"
            )
        return {"oneOf": normalized}
    if "setOf" in mapping:
        _unknown_keys(
            mapping,
            COLLECTION_KEYS,
            "unknown collection keys",
            path=path,
            type_name=type_name,
            attr_name=attr_name,
        )
        collected = mapping["setOf"]
        if isinstance(collected, dict) or isinstance(collected, str):
            collected_form = normalize_type_form(
                collected, path=path, type_name=type_name, attr_name=attr_name
            )
        else:
            raise SchemaError(
                "setOf must be a type name or type form",
                path=path,
                type_name=type_name,
                attr_name=attr_name,
            )
        features = mapping.get("features")
        if not isinstance(features, list) or not features:
            raise SchemaError(
                "features must be a non-empty list",
                path=path,
                type_name=type_name,
                attr_name=attr_name,
            )
        feature_set = []
        for feature in features:
            if feature not in FEATURES:
                raise SchemaError(
                    f"unknown collection feature {feature!r}",
                    path=path,
                    type_name=type_name,
                    attr_name=attr_name,
                )
            if feature not in feature_set:
                feature_set.append(feature)
        static_size = mapping.get("staticSize")
        sizes: list[int] | None = None
        if static_size is not None:
            if isinstance(static_size, int):
                sizes = [static_size]
            elif isinstance(static_size, list) and static_size:
                sizes = list(static_size)
            elif isinstance(static_size, str):
                sizes = parse_static_size(
                    static_size if static_size.startswith("[") else f"[{static_size}]",
                    path=path,
                    type_name=type_name,
                    attr_name=attr_name,
                )
            else:
                raise SchemaError(
                    "staticSize must be a positive integer or list of integers",
                    path=path,
                    type_name=type_name,
                    attr_name=attr_name,
                )
            if any(not isinstance(v, int) or v <= 0 for v in sizes):
                raise SchemaError(
                    "staticSize must contain positive integers",
                    path=path,
                    type_name=type_name,
                    attr_name=attr_name,
                )
            if feature_set != ["ordered"]:
                raise SchemaError(
                    "staticSize requires features: [ordered]",
                    path=path,
                    type_name=type_name,
                    attr_name=attr_name,
                )
        idx_by = mapping.get("idxBy")
        if idx_by is not None and (not isinstance(idx_by, str) or not idx_by.strip()):
            raise SchemaError(
                "idxBy must be a type name",
                path=path,
                type_name=type_name,
                attr_name=attr_name,
            )
        main_assoc = mapping.get("mainAssociation", None)
        if main_assoc is not None and not isinstance(main_assoc, bool):
            raise SchemaError(
                "mainAssociation must be a boolean",
                path=path,
                type_name=type_name,
                attr_name=attr_name,
            )
        result = {
            "setOf": collected_form,
            "features": feature_set,
        }
        if idx_by is not None:
            result["idxBy"] = idx_by.strip()
        if sizes is not None:
            result["staticSize"] = sizes
        if main_assoc is not None:
            result["mainAssociation"] = main_assoc
        return result
    if "name" in mapping and len(mapping) == 1:
        return {"name": str(mapping["name"]).strip()}
    raise SchemaError(
        "type form must be cppType, ref, setOf, oneOf, or a type name",
        path=path,
        type_name=type_name,
        attr_name=attr_name,
    )


def normalize_attribute(
    value: Any, *, path: str, type_name: str, attr_name: str
) -> dict[str, Any]:
    if isinstance(value, str):
        parsed = parse_short_form(
            value, path=path, type_name=type_name, attr_name=attr_name
        )
        parsed["type"] = normalize_type_form(
            parsed["type"] if "setOf" not in parsed["type"] else parsed["type"],
            path=path,
            type_name=type_name,
            attr_name=attr_name,
        )
        if "setOf" in parsed["type"] and "name" in parsed["type"].get("setOf", {}):
            pass
        return parsed
    mapping = _require_mapping(
        value,
        "attribute must be a short string or mapping",
        path=path,
        type_name=type_name,
        attr_name=attr_name,
    )
    _unknown_keys(
        mapping,
        ATTR_KEYS,
        "unknown attribute keys",
        path=path,
        type_name=type_name,
        attr_name=attr_name,
    )
    if "type" not in mapping or "doc" not in mapping:
        raise SchemaError(
            "long attribute form requires type and doc",
            path=path,
            type_name=type_name,
            attr_name=attr_name,
        )
    if not isinstance(mapping["doc"], str) or not mapping["doc"].strip():
        raise SchemaError(
            "doc must be a non-empty string",
            path=path,
            type_name=type_name,
            attr_name=attr_name,
        )
    getter = mapping.get("getter", None)
    if getter is not None and not isinstance(getter, bool):
        raise SchemaError(
            "getter must be true or false",
            path=path,
            type_name=type_name,
            attr_name=attr_name,
        )
    reset = mapping.get("reset")
    if reset is not None and not isinstance(reset, str):
        raise SchemaError(
            "reset must be a C++ snippet string",
            path=path,
            type_name=type_name,
            attr_name=attr_name,
        )
    result = {
        "type": normalize_type_form(
            mapping["type"], path=path, type_name=type_name, attr_name=attr_name
        ),
        "doc": mapping["doc"].strip(),
    }
    if getter is not None:
        result["getter"] = getter
    if reset is not None:
        result["reset"] = reset
    return result


def load_document(path: str | Path) -> dict[str, Any]:
    path = Path(path)
    try:
        raw = yaml.safe_load(path.read_text())
    except yaml.YAMLError as exc:
        raise SchemaError(f"YAML parse error: {exc}", path=str(path)) from exc
    mapping = _require_mapping(raw, "document root must be a mapping", path=str(path))
    version = mapping.get("$version")
    if version != SCHEMA_VERSION:
        raise SchemaError(
            f"$version must be {SCHEMA_VERSION!r}",
            path=str(path),
        )
    unknown_doc = [
        key
        for key in mapping
        if str(key).startswith("$") and key not in DOCUMENT_KEYS
    ]
    if unknown_doc:
        raise SchemaError(
            f"unknown document keys: {', '.join(sorted(unknown_doc))}",
            path=str(path),
        )
    includes_decl = mapping.get("$include-decl", [])
    includes_impl = mapping.get("$include-impl", [])
    extern_types = mapping.get("$extern-types", [])
    for key, value in (
        ("$include-decl", includes_decl),
        ("$include-impl", includes_impl),
        ("$extern-types", extern_types),
    ):
        if not isinstance(value, list) or any(not isinstance(item, str) for item in value):
            raise SchemaError(f"{key} must be a list of strings", path=str(path))
    types: dict[str, Any] = {}
    for key, value in mapping.items():
        if str(key).startswith("$"):
            continue
        type_name = str(key)
        if not is_identifier(type_name):
            raise SchemaError(
                f"type name {type_name!r} is not an identifier",
                path=str(path),
            )
        body = _require_mapping(
            value, "type body must be a mapping", path=str(path), type_name=type_name
        )
        unknown_type = [
            item
            for item in body
            if str(item).startswith("$") and item not in TYPE_KEYS
        ]
        if unknown_type:
            raise SchemaError(
                f"unknown type keys: {', '.join(sorted(unknown_type))}",
                path=str(path),
                type_name=type_name,
            )
        attrs = {}
        for attr_name, attr_def in body.items():
            if str(attr_name).startswith("$"):
                continue
            if not is_identifier(str(attr_name)):
                raise SchemaError(
                    f"attribute name {attr_name!r} is not an identifier",
                    path=str(path),
                    type_name=type_name,
                )
            attrs[str(attr_name)] = normalize_attribute(
                attr_def,
                path=str(path),
                type_name=type_name,
                attr_name=str(attr_name),
            )
        getters = body.get("$customGetters", {})
        if getters:
            getters = _require_mapping(
                getters,
                "$customGetters must be a mapping",
                path=str(path),
                type_name=type_name,
            )
            for getter_name, getter_def in getters.items():
                if not is_identifier(str(getter_name)):
                    raise SchemaError(
                        f"custom getter {getter_name!r} is not an identifier",
                        path=str(path),
                        type_name=type_name,
                    )
                getter_map = _require_mapping(
                    getter_def,
                    "custom getter must be a mapping",
                    path=str(path),
                    type_name=type_name,
                    attr_name=str(getter_name),
                )
                _unknown_keys(
                    getter_map,
                    GETTER_KEYS,
                    "unknown custom getter keys",
                    path=str(path),
                    type_name=type_name,
                    attr_name=str(getter_name),
                )
                if not isinstance(getter_map.get("cpp"), str) or not isinstance(
                    getter_map.get("doc"), str
                ):
                    raise SchemaError(
                        "custom getter requires cpp and doc strings",
                        path=str(path),
                        type_name=type_name,
                        attr_name=str(getter_name),
                    )
        inherits = body.get("$inherits", [])
        if inherits:
            if not isinstance(inherits, list):
                raise SchemaError(
                    "$inherits must be a list",
                    path=str(path),
                    type_name=type_name,
                )
            inherits = [
                normalize_type_form(
                    item, path=str(path), type_name=type_name, attr_name="$inherits"
                )
                for item in inherits
            ]
        natural = body.get("$naturalKey")
        if natural is not None and (not isinstance(natural, str) or not natural.strip()):
            raise SchemaError(
                "$naturalKey must be a type name",
                path=str(path),
                type_name=type_name,
            )
        types[type_name] = {
            "name": type_name,
            "doc": body.get("$doc", ""),
            "naturalKey": natural.strip() if isinstance(natural, str) else None,
            "inherits": inherits or [],
            "customGetters": getters or {},
            "attrs": attrs,
            "source": str(path),
        }
    return {
        "path": str(path),
        "doc": mapping.get("$doc", ""),
        "include_decl": list(includes_decl),
        "include_impl": list(includes_impl),
        "preamble_decl": mapping.get("$preamble-decl") or "",
        "preamble_impl": mapping.get("$preamble-impl") or "",
        "extern_types": list(extern_types),
        "types": types,
    }
