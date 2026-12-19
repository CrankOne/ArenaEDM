"""Merge documents, resolve types, and assign pool IDs."""

from __future__ import annotations

from typing import Any

from arenaedm.errors import SchemaError
from arenaedm.schema import BUILTINS, load_document

FEATURE_TAGS = {
    frozenset({"ordered"}): "ordered",
    frozenset({"sparse"}): "sparse",
    frozenset({"ambig"}): "ambig",
    frozenset({"ordered", "sparse"}): "ordered_sparse",
    frozenset({"ordered", "ambig"}): "ordered_ambig",
    frozenset({"sparse", "ambig"}): "sparse_ambig",
    frozenset({"ordered", "sparse", "ambig"}): "sparse_ambig_ordered",
}

ARITHMETIC = {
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


def _c_string(text: str) -> str:
    return (
        text.replace("\\", "\\\\")
        .replace('"', '\\"')
        .replace("\n", " ")
        .strip()
    )


def _array_suffix(sizes: list[int] | None) -> str:
    if not sizes:
        return ""
    return "".join(f"[{n}]" for n in sizes)


def _is_plain_scalar(name: str, compounds: set[str]) -> bool:
    return name in BUILTINS or (name not in compounds)


class Resolver:
    def __init__(self, documents: list[dict[str, Any]], root: str, namespace: list[str]):
        self.documents = documents
        self.root = root
        self.namespace = namespace
        self.compounds: dict[str, dict[str, Any]] = {}
        self.extern_types: set[str] = set()
        self.include_decl: list[str] = []
        self.include_impl: list[str] = []
        self.preamble_decl: list[str] = []
        self.preamble_impl: list[str] = []

    def merge(self) -> None:
        for doc in self.documents:
            for name in doc["extern_types"]:
                self.extern_types.add(name)
            for header in doc["include_decl"]:
                if header not in self.include_decl:
                    self.include_decl.append(header)
            for header in doc["include_impl"]:
                if header not in self.include_impl:
                    self.include_impl.append(header)
            if doc["preamble_decl"]:
                self.preamble_decl.append(doc["preamble_decl"])
            if doc["preamble_impl"]:
                self.preamble_impl.append(doc["preamble_impl"])
            for type_name, type_def in doc["types"].items():
                if type_name in self.compounds:
                    raise SchemaError(
                        f"duplicate type {type_name}",
                        path=type_def["source"],
                        type_name=type_name,
                    )
                self.compounds[type_name] = type_def
        if self.root not in self.compounds:
            raise SchemaError(f"--root {self.root!r} is not a declared type")

    def known_scalar(self, name: str) -> bool:
        return name in BUILTINS or name in self.extern_types or name in self.compounds

    def resolve_name(
        self, name: str, *, path: str, type_name: str, attr_name: str
    ) -> dict[str, Any]:
        if name in self.compounds:
            return {"kind": "ref", "name": name, "cpp": f"::arenaedm::mem::Ref<{name}>"}
        if name in BUILTINS or name in self.extern_types:
            return {"kind": "scalar", "name": name, "cpp": name}
        raise SchemaError(
            f"unresolved type {name!r}",
            path=path,
            type_name=type_name,
            attr_name=attr_name,
        )

    def resolve_form(
        self, form: dict[str, Any], *, path: str, type_name: str, attr_name: str
    ) -> dict[str, Any]:
        if "name" in form:
            return self.resolve_name(
                form["name"], path=path, type_name=type_name, attr_name=attr_name
            )
        if "cppType" in form:
            cpp = form["cppType"]
            if cpp in self.compounds:
                return {"kind": "ref", "name": cpp, "cpp": f"::arenaedm::mem::Ref<{cpp}>"}
            return {"kind": "scalar", "name": cpp, "cpp": cpp}
        if "ref" in form:
            ref = form["ref"]
            if ref not in self.compounds:
                raise SchemaError(
                    f"unresolved ref {ref!r}",
                    path=path,
                    type_name=type_name,
                    attr_name=attr_name,
                )
            return {"kind": "ref", "name": ref, "cpp": f"::arenaedm::mem::Ref<{ref}>"}
        if "oneOf" in form:
            alts = []
            cpp_parts = ["std::monostate"]
            for alt_name, alt in form["oneOf"].items():
                resolved = self.resolve_form(
                    alt["type"],
                    path=path,
                    type_name=type_name,
                    attr_name=f"{attr_name}.{alt_name}",
                )
                alts.append(
                    {
                        "name": alt_name,
                        "doc": alt["doc"],
                        "type": resolved,
                    }
                )
                cpp_parts.append(resolved["cpp"] + _array_suffix(resolved.get("staticSize")))
            return {
                "kind": "union",
                "alts": alts,
                "cpp": "std::variant<" + ", ".join(cpp_parts) + ">",
            }
        if "setOf" in form:
            collected = self.resolve_form(
                form["setOf"], path=path, type_name=type_name, attr_name=attr_name
            )
            features = form["features"]
            tag = FEATURE_TAGS[frozenset(features)]
            sizes = form.get("staticSize")
            idx_by = form.get("idxBy")
            collected_name = collected.get("name")
            plain = collected["kind"] == "scalar" and (
                collected_name in BUILTINS or collected_name in self.extern_types
            )
            vector_case = (
                features == ["ordered"]
                and (idx_by in (None, "size_t"))
                and collected["kind"] == "scalar"
                and collected_name in BUILTINS
            )
            if sizes:
                elem_cpp = collected["cpp"]
                return {
                    "kind": "array",
                    "collected": collected,
                    "staticSize": sizes,
                    "features": features,
                    "cpp": elem_cpp,
                    "needs_lmem": False,
                }
            if idx_by is None:
                if vector_case:
                    idx_by = "size_t"
                else:
                    raise SchemaError(
                        "idxBy is required unless the collection is an ordered size_t vector of builtins",
                        path=path,
                        type_name=type_name,
                        attr_name=attr_name,
                    )
            if idx_by not in BUILTINS and idx_by not in self.extern_types:
                raise SchemaError(
                    f"idxBy type {idx_by!r} is unresolved",
                    path=path,
                    type_name=type_name,
                    attr_name=attr_name,
                )
            if collected["kind"] == "ref":
                cpp = f"::arenaedm::Map<{idx_by}, {collected['name']}, ::arenaedm::MapTag::{tag}>"
            else:
                value_cpp = collected["cpp"]
                cpp = (
                    f"typename ::arenaedm::MapTraits<{idx_by}, {value_cpp}, "
                    f"::arenaedm::MapTag::{tag}>::type"
                )
            main_assoc = form.get("mainAssociation")
            if main_assoc is None:
                main_assoc = collected["kind"] == "ref"
            return {
                "kind": "collection",
                "collected": collected,
                "idxBy": idx_by,
                "features": features,
                "tag": tag,
                "cpp": cpp,
                "needs_lmem": True,
                "mainAssociation": main_assoc,
                "vector": vector_case and idx_by == "size_t",
                "plain": plain,
            }
        raise SchemaError(
            "internal: unresolved type form",
            path=path,
            type_name=type_name,
            attr_name=attr_name,
        )

    def resolve(self) -> dict[str, Any]:
        self.merge()
        resolved_types = []
        for pool_id, type_name in enumerate(sorted(self.compounds)):
            src = self.compounds[type_name]
            attrs = []
            needs_lmem = False
            collections = []
            for index, (attr_name, attr) in enumerate(src["attrs"].items()):
                resolved = self.resolve_form(
                    attr["type"],
                    path=src["source"],
                    type_name=type_name,
                    attr_name=attr_name,
                )
                if resolved.get("needs_lmem"):
                    needs_lmem = True
                getter = attr.get("getter")
                if getter is None:
                    getter = (
                        resolved["kind"] == "scalar" and resolved.get("name") in ARITHMETIC
                    )
                if attr.get("reset"):
                    reset_mode = "snippet"
                elif resolved["kind"] == "collection":
                    reset_mode = "clear"
                elif resolved["kind"] == "scalar" and resolved.get("name") not in ARITHMETIC:
                    reset_mode = "value"
                else:
                    reset_mode = "edm"
                item = {
                    "name": attr_name,
                    "index": index,
                    "doc": attr["doc"],
                    "doc_c": _c_string(attr["doc"]),
                    "reset": attr.get("reset"),
                    "reset_mode": reset_mode,
                    "getter": bool(getter),
                    "resolved": resolved,
                    "cpp": resolved["cpp"],
                    "staticSize": _array_suffix(resolved.get("staticSize")),
                    "decl": f"{resolved['cpp']} {attr_name}{_array_suffix(resolved.get('staticSize'))}",
                }
                attrs.append(item)
                if resolved["kind"] == "collection":
                    collections.append(item)
            if src["naturalKey"]:
                key = src["naturalKey"]
                if key not in BUILTINS and key not in self.extern_types and key not in self.compounds:
                    raise SchemaError(
                        f"unresolved $naturalKey {key!r}",
                        path=src["source"],
                        type_name=type_name,
                    )
            inherits = []
            for inh in src["inherits"]:
                inherits.append(
                    self.resolve_form(
                        inh,
                        path=src["source"],
                        type_name=type_name,
                        attr_name="$inherits",
                    )
                )
            getters = []
            for getter_name, getter in src["customGetters"].items():
                getters.append(
                    {
                        "name": getter_name,
                        "cpp": getter["cpp"],
                        "doc": getter["doc"],
                        "doc_c": _c_string(getter["doc"]),
                    }
                )
            resolved_types.append(
                {
                    "name": type_name,
                    "doc": src["doc"] or "",
                    "naturalKey": src["naturalKey"],
                    "pool_id": pool_id,
                    "needs_lmem": needs_lmem,
                    "attrs": attrs,
                    "collections": collections,
                    "customGetters": getters,
                    "inherits": inherits,
                    "source": src["source"],
                }
            )
        ns_cpp = "::".join(self.namespace)
        return {
            "schema": "1.0",
            "root": self.root,
            "ns_parts": self.namespace,
            "namespace_cpp": ns_cpp,
            "namespace_path": "/".join(self.namespace),
            "include_decl": self.include_decl,
            "include_impl": self.include_impl,
            "preamble_decl": "\n".join(self.preamble_decl),
            "preamble_impl": "\n".join(self.preamble_impl),
            "extern_types": sorted(self.extern_types),
            "types": resolved_types,
            "type_names": [item["name"] for item in resolved_types],
        }


def load_model(paths: list[str], root: str, namespace: list[str]) -> dict[str, Any]:
    documents = [load_document(path) for path in paths]
    return Resolver(documents, root, namespace).resolve()
