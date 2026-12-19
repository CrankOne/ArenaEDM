Generic C++ templates for generated ArenaEDM sources.

- `decl.hh.j2` writes the merged header
- `impl.cc.j2` writes constructors, reset helpers, and getters

`--template-dir` can replace this directory. A user directory may also
provide `manifest.json`:

```
{
  "outputs": [
    {"template": "decl.hh.j2", "path": "include/{namespace_path}/{stem}.hh"},
    {"template": "impl.cc.j2", "path": "src/{stem}.cc"}
  ]
}
```

The same templates are packaged under `python/arenaedm/templates/generic/`.
