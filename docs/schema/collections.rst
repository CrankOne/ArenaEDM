Collections
===========

A collection attribute uses a long-form ``type`` mapping with ``setOf``.

.. code-block:: yaml

   hits:
     type:
       setOf: Hit
       idxBy: DetKey
       features: [sparse]
     doc: Hits recorded in this event

Keys
----

``setOf``
    Element type. It may be a type name or a nested type form, including
    a union.

``idxBy``
    Key type. For the linear enumerated unambiguous case this is
    ``size_t``. Other collections must name the key type.

``features``
    Non-empty list. The allowed values are ``ordered``, ``sparse``, and
    ``ambig``.

``staticSize``
    Positive integer, or a list of positive integers, for a fixed C
    array. Short forms such as ``float[4]`` expand to this form.

``mainAssociation``
    Optional boolean. When ``setOf`` is a declared compound, the default
    is true and the collection is the main association of that compound
    with the parent type.

Features and containers
-----------------------

The feature bits select the ArenaEDM container:

* ``ordered`` and neither ``sparse`` nor ``ambig``, with ``idxBy: size_t``
  and a trivial scalar ``setOf``, uses ``std::vector``
* ``sparse`` uses ``std::unordered_map``
* ``ambig`` uses an unordered multimap unless ``ordered`` is also set
* ``ordered`` with ``sparse`` uses ``std::map``
* ``ordered`` with ``ambig`` uses ``std::multimap``

``features`` must be present. An empty list is rejected. Unknown feature
names are rejected.

When ``setOf`` is a declared compound, the stored value is
``arenaedm::mem::Ref<T>``. Several collections may share the same hit
instance.

Fixed arrays
------------

``staticSize`` is legal only with ``features: [ordered]``. Combining
``staticSize`` with ``sparse`` or ``ambig`` is rejected. A fixed array of
a declared compound stores ``arenaedm::mem::Ref<T>`` elements.

Linear enumerated collections
-----------------------------

The common practical case is an ordered collection with ``size_t`` keys
of trivial values:

.. code-block:: yaml

   samples:
     type:
       setOf: int
       idxBy: size_t
       features: [ordered]
     doc: Linear enumerated samples

That case uses ``std::vector``.
