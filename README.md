# ArenaEDM

Standalone event-data model runtime and generator.

## Rationale

This library is intended for generating hierarchical data models for
streamed I/O. A typical example and its primary use case is the event data
model (EDM) in experimental high-energy physics (HEP), although the library
itself makes no assumptions about a particular application domain.

Originally developed within the [NA64](https://na64.web.cern.ch/) software
ecosystem, ArenaEDM has been extracted into a standalone project in the
context of a possible migration of NA64 to [podio](https://github.com/AIDASoft/podio).
The primary motivation for this separation, however, is to preserve and further
develop an alternative approach to EDM design, independently of the
architectural choices made by the experiment.

While addressing a similar class of problems and haing comparable performance,
the two projects differ substantially in their design principles. ArenaEDM
favours direct access to data members, lightweight references, arena-based
memory management, and compile-time generic programming over elaborate
generated interfaces and fine-grained object lifetime management. Particular
emphasis is placed on minimizing indirection, preserving the natural semantics
of C++ data structures, and keeping the transient data representation largely
independent of the persistence backend.

## Technical Structure

The C++ library is what applications link to allocate, reset, and later
serialize generated EDMs. It provides `MemoryBlock`, `mem::Ref`, pools,
map traits, reset helpers, and one-level field X-macros. Event-structure
generation is optional: a tree that already has generated sources only needs
the C++ library.

## Build the library

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

C++ unit tests use Google Test. Coverage instrumentation is optional:

```
cmake -S . -B build-cov -DARENAEDM_ENABLE_COVERAGE=ON -DCMAKE_BUILD_TYPE=Debug
cmake --build build-cov --target coverage
```

The `coverage` target writes a report under `build-cov/coverage/`. Install
`gcovr` for a line-coverage summary and HTML report.

On-disk codecs are off by default. The core library builds with no ROOT,
Avro, or HDF5.

ROOT I/O, when enabled:

```
source ~/sw/bin/thisroot.sh
cmake -S . -B build-root -DARENAEDM_WITH_ROOT=ON -DCMAKE_PREFIX_PATH=$HOME/sw
cmake --build build-root
ctest --test-dir build-root --output-on-failure
```

The core library is C++17. The ROOT codec target compiles as C++20 because
this ROOT distribution requires it. Applications that write ROOT files
include `arenaedm/io/root_codec.hh` and link `ArenaEDM::arenaedm_root`.

## Optional generator

```
python3 -m pip install -e ./python
arenaedm validate --root Event --namespace arenaedm::toy docs/examples/toy-event.yaml
arenaedm generate --root Event --namespace arenaedm::toy --output-dir out docs/examples/toy-event.yaml
arenaedm dump --root Event --namespace arenaedm::toy -o model.json docs/examples/toy-event.yaml
```

`--root` and `--namespace` are required. `--namespace ns1::ns2` means nested
namespaces. Input files may be given in any order. `--template-dir` selects
user templates; the default set is `generic`.

## Layout

- `include/arenaedm/` — public C++ headers
- `include/arenaedm/mem/` — `Ref`, `MemoryBlock`, pools, map traits
- `include/arenaedm/edm/` — reset helpers, one-level X-macros, traits, visitor I/O
- `include/arenaedm/io/` — optional ROOT codec
- `src/` — library sources
- `python/` — optional generator package
- `templates/` — generic C++ templates
- `schema/edm-1.0.yaml` — normative YAML key catalogue
- `tests/` — unit tests and toy schemas
- `docs/` — runtime and schema documentation
- `docs/schema/` — structured YAML syntax pages
