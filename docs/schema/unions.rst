Unions
======

A union attribute uses ``oneOf``. Each alternative has a name and a type.

.. code-block:: yaml

   payload:
     type:
       oneOf:
         hits: Hit @ Hit payload
         cluster:
           type:
             ref: Cluster
           doc: Cluster payload
     doc: Optional typed payload

The generated field is
``std::variant<std::monostate, ...>``. ``std::monostate`` is the empty
state after ``reset()``.

Alternative values may be short strings or long mappings with ``type``
and ``doc``. Alternative types follow the same rules as ordinary
attributes: declared compounds become refs, builtins and extern types
stay values, and nested collections are allowed.

A collection may store unions:

.. code-block:: yaml

   hitRefs:
     type:
       setOf:
         oneOf:
           cluster: Cluster @ Cluster measurement
           score: Score @ Another score
       idxBy: DetKey
       features: [sparse, ambig]
     doc: Measurements that form this score

Union alternative names are identifiers and are unique inside that
``oneOf`` mapping.
