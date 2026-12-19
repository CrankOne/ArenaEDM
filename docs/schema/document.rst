Documents
=========

A schema input is a YAML mapping. File names do not define type identity.
The generator loads every input, then resolves names against the merged set.

CLI
---

Two options are required:

* ``--root TypeName`` selects the root compound type. The name ``Event``
  has no special meaning inside the generator.
* ``--namespace ns1::ns2`` selects the generated C++ namespace. The value
  is one argument. ``ns1::ns2`` means nested namespaces ``ns1`` and
  ``ns2``. A single identifier is allowed.

``arenaedm validate`` and ``arenaedm dump`` use the same two options.

Document keys
-------------

Reserved document keys start with ``$``. Every other top-level key is a
type name.

``$version``
    Required. ArenaEDM schema 1.0 uses the string ``"1.0"``.

``$doc``
    Optional documentation for the document as a whole.

``$include-decl``
    Optional list of headers included by generated declarations.

``$include-impl``
    Optional list of headers included by generated sources.

``$preamble-decl``
    Optional C++ text inserted into generated headers, after the includes.

``$preamble-impl``
    Optional C++ text inserted into generated sources.

``$extern-types``
    Optional list of C++ type names that are legal in attributes and are
    not declared in the YAML documents. Builtin scalars listed in
    ``schema/edm-1.0.yaml`` do not need to be repeated here.

Type names must be unique across the whole input set. A type declared in
one file may be referenced from another file, regardless of the order of
the files on the command line.

Example
-------

.. code-block:: yaml

   $version: "1.0"
   $doc: Toy hit types
   $extern-types:
     - DetKey

   Hit:
     $doc: Elementary measurement
     energy: double @ Deposited energy
