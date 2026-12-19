#pragma once

/**\file
 * One-level X-macros for generated ArenaEDM types.
 *
 * A generated compound type `Hit` publishes:
 *
 * ```
 * #define ARENAEDM_Hit_FIELDS(F) \
 *     F(0, energy, double, "", "deposited energy") \
 *     F(1, time,   float,  "", "hit time")
 * ```
 *
 * The callback `F` receives `(index, name, cppType, staticSize, doc)`.
 * `staticSize` is empty or a C array suffix such as `[3]`.
 *
 * Traits and visitors expand the same macro. Nested traits tables are not
 * required for field iteration.
 */

#define ARENAEDM_X_IDENTITY(...) __VA_ARGS__

#define ARENAEDM_X_FIELD_NAME(index, name, cppType, staticSize, doc) name
#define ARENAEDM_X_FIELD_TYPE(index, name, cppType, staticSize, doc) cppType
#define ARENAEDM_X_FIELD_DOC(index, name, cppType, staticSize, doc) doc
#define ARENAEDM_X_FIELD_INDEX(index, name, cppType, staticSize, doc) index
