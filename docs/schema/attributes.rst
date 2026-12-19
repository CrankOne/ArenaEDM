Attributes
==========

An attribute is one field of a compound type.

Short form
----------

The short form is a string:

.. code-block:: yaml

   energy: double @ Deposited energy
   window: float[4] @ Fixed sample window
   matrix: double[4,4] @ Transformation matrix
   truth: Hit @ Optional nested hit

The text before ``@`` is the type. ``Type[N]`` and ``Type[N,M]`` declare
fixed C arrays. The text after ``@`` is the documentation and is required.

If the type name is a declared compound, the field is a
``arenaedm::mem::Ref``. If the type name is a builtin or an extern type,
the field is that C++ type.

Long form
---------

The long form is a mapping with required ``type`` and ``doc``:

.. code-block:: yaml

   time:
     type:
       cppType: std::pair<int, unsigned>
     doc: Seconds and residual ticks
     getter: false
     reset: "obj.time = {0, 0};"

``type`` is one of:

* ``{ cppType: T }`` for a builtin or extern C++ type
* ``{ ref: Compound }`` for a declared compound
* a collection mapping, see :doc:`collections`
* a union mapping, see :doc:`unions`

``getter: false`` disables the default numeric getter. When ``getter`` is
omitted, scalar builtins receive a getter.

``reset`` is an optional C++ snippet used by generated ``reset()``. When
it is omitted, generated code calls ``arenaedm::edm::reset()`` on the
field.

Attribute names
---------------

Attribute names are C++ identifiers. They are unique inside one type.
The generator assigns field indices from the order of attributes in the
type body. Those indices appear in the one-level X-macro
``_M_arenaedm_<Type>_fields(m)``.
