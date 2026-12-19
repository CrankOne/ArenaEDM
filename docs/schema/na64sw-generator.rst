Current na64sw generator
========================

This page records how ``na64sw`` ``utils/evstruct/generate.py`` behaves
today, and which of those behaviours ArenaEDM schema 1.0 rejects. The
na64sw checkout is not modified by ArenaEDM. A compatibility loader for
``presets/event-struct/*.yaml`` belongs to later na64sw integration.

The current presets use ``$version: '0.1'`` or ``'0.1.dev'``. ArenaEDM
schema 1.0 is a separate contract. Toy schemas are the first ArenaEDM
inputs.

What the current generator accepts without a schema error
---------------------------------------------------------

The current generator performs almost no schema validation. In
particular it accepts, or proceeds through:

* unknown keys at document, type, and attribute level
* ``$prealloc``, ``hdqlOpts``, ``enable_by_macro``, and ``attrIndex``
* ``$preambule-incl`` as the preamble key
* ``deft`` and ``deftCpp`` as reset overrides
* a missing ``$version``, defaulting to the latest translator
* ``$version: '0.1.dev'``, which is read as ``0.1``
* duplicate type names, where a later assignment replaces the earlier
  pool record
* a type name that is not yet known, treated as a POD C type
* a reference to a type declared in a later file, treated as POD because
  resolution follows input order
* unknown feature names, which are ignored while known names are kept
* ``staticSize`` written as the string ``'[3]'``
* ``idxBy`` omitted, defaulting to ``int``
* ``getter: null``
* README spellings that the code does not use: ``desc`` for ``doc``,
  ``traits`` for ``features``, ``ambigious`` for ``ambig``

Several of those cases fail later for other reasons. An omitted
``features`` list raises ``KeyError`` because the encoded flag set is
not a known container. A short form without ``@`` raises
``RuntimeError``. Those failures are not schema diagnostics.

The current generator also depends on input order:

* includes of generated headers succeed only when the referenced type
  was rendered earlier
* pool IDs restart at 0 in every YAML file
* the compound-type macro is snapshotted before the root document is
  merged, so the last document's types can be omitted
* the root type name ``Event`` is hardcoded

What ArenaEDM rejects
---------------------

ArenaEDM schema 1.0 rejects the silent cases above:

* unknown keys
* duplicate types
* unresolved names
* unknown collection features
* omitted ``features``
* a missing root
* a missing namespace
* ``$version`` other than ``"1.0"``

ArenaEDM uses ``$preamble-decl``, ``$preamble-impl``, ``doc``,
``features``, and ``reset``. Compatibility aliases for the na64sw
spellings can be added with the later compatibility loader.

What ArenaEDM keeps
-------------------

The useful model stays:

* one YAML mapping per document
* short ``Type @ doc`` and ``Type[N] @ doc`` forms
* long attribute mappings
* ``setOf``, ``idxBy``, ``features``, and ``staticSize``
* ``oneOf`` unions, including a collection of unions
* ``$customGetters``
* ``$naturalKey``
* nullable refs and shared collection elements
* ``$include-decl`` and preamble text

Pool IDs become unique for the merged model. The root type is chosen
with ``--root``.
