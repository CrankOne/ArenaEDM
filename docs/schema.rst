YAML schema
===========

ArenaEDM describes event-data models in YAML. One document or many documents
may be given, in any order. Each document declares types. After the files
are merged, ``--root`` names the single root type and ``--namespace`` names
the C++ namespace of the generated sources.

The generator is optional. These pages define the accepted syntax so that
validation, generation, and later toy schemas share one contract.

The normative key catalogue is ``schema/edm-1.0.yaml``.

.. toctree::
   :maxdepth: 2

   schema/document
   schema/types
   schema/attributes
   schema/collections
   schema/unions
   schema/validation
   schema/na64sw-generator

A complete toy document is in :download:`examples/toy-event.yaml`.
