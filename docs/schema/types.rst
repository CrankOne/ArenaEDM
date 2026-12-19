Types
=====

A type name is a C++ identifier. The type body is a mapping.

Type keys
---------

``$doc``
    Optional documentation of the compound type.

``$naturalKey``
    Optional C++ type that identifies instances of this compound in a
    collection.

``$customGetters``
    Optional mapping of extra numeric getters. Each getter requires
    ``cpp`` and ``doc``. ``cpp`` is a C++ expression that uses ``obj``.

``$inherits``
    Optional list of type forms. The key is reserved so later generators
    can emit public bases. Schema 1.0 accepts the key and requires each
    entry to be a valid type form.

Every other key that does not start with ``$`` is an attribute.

Pools
-----

Every declared compound type is a pooled type. After the documents are
merged, ArenaEDM assigns each type a unique ``PoolTraits<T>::id``. File
order and file names do not affect those IDs. IDs are assigned from the
sorted type names so that the same merged model always receives the same
IDs.

Generated structs take ``arenaedm::LocalMemory &`` when they contain
collections. Optional nested compounds and shared hits use
``arenaedm::mem::Ref<T>``.

References between types
------------------------

A short form such as ``rawData: RawData @ ...`` or a long form with
``type: { ref: RawData }`` refers to a declared compound. After merge,
that name must exist. The generated field is a nullable
``arenaedm::mem::Ref<RawData>``.

A type may refer to itself. The toy ``Score`` type in
:download:`../examples/toy-event.yaml` does that.

External types
--------------

Names that are not declared compounds and not builtins must appear in
``$extern-types``. ``DetKey`` in the toy example is such a name. The
headers that declare those types belong in ``$include-decl``.
