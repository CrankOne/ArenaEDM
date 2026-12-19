"""Optional ArenaEDM generator package."""

from arenaedm.errors import ArenaEDMError, SchemaError
from arenaedm.resolve import load_model

__version__ = "0.1.0"

__all__ = ["ArenaEDMError", "SchemaError", "load_model", "__version__"]
