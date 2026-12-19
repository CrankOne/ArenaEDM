Public EDM headers:

- `reset.hh` — reset helpers for scalars, arrays, refs, variants, and collections
- `xmacro.hh` — one-level field X-macros
- `traits.hh` — traits expanded from those X-macros
- `identity.hh` — write/read identity tables
- `visit.hh` — static attribute walk
- `memory_codec.hh` — in-memory collection-plus-ID codec

Optional ROOT I/O lives in `include/arenaedm/io/` and is built only with
`ARENAEDM_WITH_ROOT=ON`.
