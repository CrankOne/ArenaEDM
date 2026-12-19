"""Schema and generator errors."""

from __future__ import annotations


class ArenaEDMError(Exception):
    """Base error for the optional generator."""


class SchemaError(ArenaEDMError):
    """Raised when YAML documents fail ArenaEDM schema 1.0 checks."""

    def __init__(
        self,
        message: str,
        *,
        path: str | None = None,
        type_name: str | None = None,
        attr_name: str | None = None,
    ) -> None:
        self.path = path
        self.type_name = type_name
        self.attr_name = attr_name
        parts = []
        if path:
            parts.append(path)
        if type_name:
            parts.append(type_name)
        if attr_name:
            parts.append(attr_name)
        prefix = "::".join(parts)
        super().__init__(f"{prefix}: {message}" if prefix else message)
