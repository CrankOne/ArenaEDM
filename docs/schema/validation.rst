Validation
==========

``arenaedm validate`` loads every input, merges the types, and checks the
schema. Generation runs the same checks.

Accepted inputs
---------------

The validator accepts a document when:

* the YAML root is a mapping
* ``$version`` is ``"1.0"``
* every document, type, attribute, collection, union, and getter key is
  known
* every type name is unique in the merged set
* every referenced compound is declared in some input file
* every other non-builtin type name is listed in ``$extern-types``
* ``--root`` names a declared type
* ``--namespace`` is a C++ nested name
* every collection has a legal ``features`` list
* ``staticSize`` appears only on ordered, unambiguous collections
* every short form contains ``@`` and documentation text

Rejected inputs
---------------

The validator rejects:

* unknown keys, including leftovers from older generators
* duplicate type names
* unresolved names, including misspelled compound types
* a missing or unknown ``--root``
* a missing ``--namespace``
* empty ``features``, or names such as ``ambigious``
* ``staticSize`` together with ``sparse`` or ``ambig``
* a short form without documentation
* a type body that is not a mapping
* ``$version`` values other than ``"1.0"``

Unknown type names are errors. They are never treated as plain C types.

Order
-----

Validation does not depend on the order of input files, the order of
type declarations, or the order of attributes, except that attribute
order defines field indices inside one type.

Diagnostics name the file, the type, and the attribute when those are
known.
