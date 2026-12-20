C++ runtime
===========

The ArenaEDM library is the runtime that generated event-data models use.
It is C++17, raises ``arenaedm::Error`` with ``snprintf()`` messages, and
has no logging facility.

Memory
------

``arenaedm::mem::MemoryBlock`` is a bounded bump allocator. It may wrap an
external buffer or own one. ``reset()`` rewinds the cursor. Objects taken
from the block must be destroyed before that reset.

``arenaedm::mem::Ref<T>`` is ``std::shared_ptr<T>``.

``arenaedm::LocalMemory`` is ``mem::Pools<mem::MemoryBlock>``. Each pooled
type has a unique ``PoolTraits<T>::id``. ``create<T>(args...)`` constructs
an object in the memory block and keeps a pool reference to it.

Collections
-----------

``MapTraits`` selects a container from key type, value type, and
``MapTag`` bits:

* ordered, sparse, and ambiguous flags choose ``std::map``,
  ``std::unordered_map``, ``std::multimap``, or ``std::unordered_multimap``
* the common practical case of linear enumerated unambiguous collection,
  ordered with ``size_t`` keys of trivial values, uses ``std::vector``

``Map<KeyT, ValueT, Tag>`` is the collection of ``Ref<ValueT>`` used by
generated association fields.

Reset
-----

``arenaedm::edm::reset()`` sets arithmetic values to NaN or ``min()``,
walks C arrays, drops refs and pointers, selects ``std::monostate`` in
variants, and clears containers.

X-macros
--------

A generated type publishes a one-level field list:

.. code-block:: cpp

   #define _M_arenaedm_Hit_fields(m) \\
       m(0, energy, double, "", "deposited energy") \\
       m(1, time,   float,  "", "hit time")

``m`` receives ``(index, name, cppType, staticSize, doc)``. A ``cppType``
that contains commas is parenthesized. Traits expand the same macro
through ``_M_arenaedm_traits_visit()``.

Visitor I/O
-----------

The static visitor walks a compound through ``Traits<T>::for_each_attr``.
Each field callback receives the X-macro index and a readable label.
It records identity for shared refs, stores collections as keys plus IDs
or values, and writes union discriminants. ``MemoryCodec`` is the
in-memory collection-plus-ID backend used by unit tests.

ROOT I/O
--------

ROOT I/O is optional at CMake configure time. Enable it with
``ARENAEDM_WITH_ROOT=ON`` after ``source ~/sw/bin/thisroot.sh``. The core
library stays C++17. The ROOT codec target compiles as C++20 because this
ROOT distribution requires it.

``RootCodec`` writes one collection per compound type. Each TTree row or
RNTuple entry is one event. ``arenaedm_ids`` lists the object IDs of that
type, and every field is a column with one value per object. Those IDs are
assigned from 1 for each type in one event. TFile keeps the readable field
names. The reader restores fields by X-macro index.
The reader creates every object of a type, keeps the pointer, then restores fields.
Hash-map collections are reserved to the stored size before insert.
References are IDs, so shared hits and self-references keep identity.
Per-event identity tables are selected by ``PoolTraits<T>::id`` and indexed
by the dense object ID. They allocate from a ``MemoryBlock`` owned by the
codec. The table objects themselves are placement-newed in that block.
The default scratch size is 1 MiB.
ROOT column buffers stay on the heap. ``set_format()`` chooses
``RootFormat::TTree`` or ``RootFormat::RNTuple`` for writing.
Readers select the layout from the file version. ``write()`` and ``read()``
store or restore one event. ``open_output()`` / ``write_event()`` and
``open_input()`` / ``read_event()`` keep a file open for a sequence of
events. Include ``arenaedm/io/root_codec.hh`` and link
``ArenaEDM::arenaedm_root``.
