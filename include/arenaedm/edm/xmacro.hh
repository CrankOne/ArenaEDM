#pragma once

/**\file
 * One-level X-macros for generated ArenaEDM types.
 *
 * A generated compound type `Hit` publishes:
 *
 * ```
 * #define _M_arenaedm_Hit_fields(m) \
 *     m(0, energy, double, "", "deposited energy") \
 *     m(1, time,   float,  "", "hit time")
 * ```
 *
 * The callback `m` receives `(index, name, cppType, staticSize, doc)`.
 * `cppType` may contain commas and is then parenthesized, for example
 * `(::arenaedm::mem::Ref<Hit>)`. `staticSize` is empty or a C array
 * suffix such as `[3]`.
 *
 * Traits and visitors expand the same macro. Nested traits tables are not
 * required for field iteration.
 */

#define _M_arenaedm_x_identity(...) __VA_ARGS__

#define _M_arenaedm_x_field_name(index, name, cppType, staticSize, doc) name
#define _M_arenaedm_x_field_type(index, name, cppType, staticSize, doc) cppType
#define _M_arenaedm_x_field_doc(index, name, cppType, staticSize, doc) doc
#define _M_arenaedm_x_field_index(index, name, cppType, staticSize, doc) index
