/**
 * darksys.h - Darksys (DARKula SYStems) Handle-based sparse pool ("slot map")
 *
 * darksys-1.0.0_dev
 *
 * GNU C note:
 * - This header uses GNU C and statement expressions.
 * - Darksys targets GCC and the Motorola 68000.
 * - 16-bit members preference for optimal 68K performance.
 *
 *
 * Stores up to `capacity` records of `params` void* fields each, packed contiguously in `pool` so
 * that iteration is a plain linear pointer walk.
 *
 * Every active record is reachable through a stable handle:
 *
 *     handles[slot] -> handle
 *     lookup[handle] -> slot
 *
 * Both tables are kept in sync with a swap-and-pop removal scheme. Removing a record moves the last
 * active record into the freed slot, while preserving the handle of the moved record. The pointers
 * stored in `pool` are therefore kept associated with their original handles.
 *
 * darksys_add() is O(1).
 * darksys_remove() is O(params), because removing a record copies its `params` pointer fields into
 * the freed slot.
 *
 *
 * Capacity ceiling:
 *
 * `capacity` is a uint16_t, and DARKSYS_INVALID_HANDLE is 0xFFFF, so the largest usable capacity is
 * 0xFFFF (65535 handles: 0..0xFFFE). CAPACITY must be in the range 1..65535. Values outside the
 * uint16_t range are converted modulo 65536 when stored, so the caller must keep them in range.
 *
 * PARAMS must be in the range 1..65535. The convenience macros DARKSYS_ADD and DARKSYS_FOREACH
 * support at most five fields; the lower-level darksys_add()/DARKSYS_DATA() interface is not limited
 * to five fields by those macros.
 *
 *
 * Storage vs. view (DARKSYS_DECLARE + DARKSYS_BIND):
 *
 * DARKSYS_DECLARE lays out the raw memory (pool/lookup/handles + the two sizing fields). It does NOT
 * carry count/next/free_head -- that triplet is part of the darksys_t view, not the storage.
 * DARKSYS_BIND therefore gives you a *fresh* pool over whatever bytes happen to be in the storage
 * arrays.
 *
 * Consequence: two darksys_t bound to the same storage share pool[], lookup[] and handles[] (same
 * memory), but each carries its OWN count/next/free_head. Mixing operations across two such views will
 * corrupt the tables. Bind once, keep one darksys_t, and use darksys_clear() (or a single re-BIND)
 * when you want to start over.
 */
#pragma once

#include <stdint.h>

typedef uint16_t darksys_handle_t;
typedef void **darksys_data_t;

#define DARKSYS_INVALID_HANDLE ((darksys_handle_t)0xFFFFu)

typedef struct
{
    darksys_data_t pool;
    uint16_t *lookup;  // handle -> slot while active, free-list link while free
    uint16_t *handles; // slot -> handle (dense)

    uint16_t capacity;
    uint16_t params;
    uint16_t count;     // active records right now
    uint16_t next;      // next handle to issue from the bump allocator
    uint16_t free_head; // head of the free-handle list, or INVALID
} darksys_t;

/* ============================================================================
 * PRIVATE
 * ============================================================================ */

#define _DARKSYS_NARGS(...) _DARKSYS_NARGS_I(__VA_ARGS__, 5, 4, 3, 2, 1)
#define _DARKSYS_NARGS_I(_1, _2, _3, _4, _5, N, ...) N

#define _DARKSYS_WRITE_N(N, SYSTEM, ...) _DARKSYS_WRITE_N_I(N, SYSTEM, __VA_ARGS__)
#define _DARKSYS_WRITE_N_I(N, SYSTEM, ...) _DARKSYS_WRITE_##N(SYSTEM, __VA_ARGS__)

// Writes the fields of the record just placed at slot (count - 1).
// ROW must be a darksys_data_t lvalue already pointing at the first field of that record (see
// DARKSYS_ADD): each field is stored through (ROW)++, which compiles to (An)+ addressing. The
// (count - 1) * params multiply is therefore done exactly once per add, in DARKSYS_ADD, with the
// operands cast so GCC sees an unsigned 16x16 -> 32 product (mulu.w) instead of an int multiply
// (__mulsi3 on a plain 68000). Do not fold the multiply back into the per-field stores.
#define _DARKSYS_WRITE_1(ROW, A) (*(ROW)++ = (A))
#define _DARKSYS_WRITE_2(ROW, A, B) (_DARKSYS_WRITE_1(ROW, A), *(ROW)++ = (B))
#define _DARKSYS_WRITE_3(ROW, A, B, C) (_DARKSYS_WRITE_2(ROW, A, B), *(ROW)++ = (C))
#define _DARKSYS_WRITE_4(ROW, A, B, C, D) (_DARKSYS_WRITE_3(ROW, A, B, C), *(ROW)++ = (D))
#define _DARKSYS_WRITE_5(ROW, A, B, C, D, E) (_DARKSYS_WRITE_4(ROW, A, B, C, D), *(ROW)++ = (E))

#define _DARKSYS_FOREACH_DISPATCH(N, SYSTEM, ...) _DARKSYS_FOREACH_DISPATCH_I(N, SYSTEM, __VA_ARGS__)
#define _DARKSYS_FOREACH_DISPATCH_I(N, SYSTEM, ...) _DARKSYS_FOREACH_##N(SYSTEM, __VA_ARGS__)

#define _DARKSYS_FOREACH_NARGS(...) _DARKSYS_FOREACH_NARGS_I(__VA_ARGS__, 6, 5, 4, 3, 2, 1, 0)
#define _DARKSYS_FOREACH_NARGS_I(_1, _2, _3, _4, _5, _6, N, ...) N

#define _DARKSYS_FOREACH_2(SYSTEM, A, IT) _DARKSYS_FOREACH_RUN(SYSTEM, A = _pool[0]; IT)
#define _DARKSYS_FOREACH_3(SYSTEM, A, B, IT) _DARKSYS_FOREACH_RUN(SYSTEM, A = _pool[0]; B = _pool[1]; IT)
#define _DARKSYS_FOREACH_4(SYSTEM, A, B, C, IT) _DARKSYS_FOREACH_RUN(SYSTEM, A = _pool[0]; B = _pool[1]; C = _pool[2]; IT)
#define _DARKSYS_FOREACH_5(SYSTEM, A, B, C, D, IT) _DARKSYS_FOREACH_RUN(SYSTEM, A = _pool[0]; B = _pool[1]; C = _pool[2]; D = _pool[3]; IT)
#define _DARKSYS_FOREACH_6(SYSTEM, A, B, C, D, E, IT) _DARKSYS_FOREACH_RUN(SYSTEM, A = _pool[0]; B = _pool[1]; C = _pool[2]; D = _pool[3]; E = _pool[4]; IT)

// `_pool` stays in scope inside IT: to write a field back in place (e.g. a system integrating
// position += velocity) assign to `_pool[N]` for the N-th bound field, the same slot the value was
// just read from. This is a plain `+= params` pointer walk -- no indexing, no multiply anywhere.
// Do not call darksys_remove() or darksys_clear() from IT: this forward traversal snapshots count
// and assumes that the dense records are not removed while it is running. darksys_add() may append
// records, but records added during the traversal are not visited by that traversal.
#define _DARKSYS_FOREACH_RUN(SYSTEM, CODE) \
    darksys_t *_system = (SYSTEM);         \
    darksys_data_t _pool = _system->pool;  \
    uint16_t _count = _system->count;      \
    uint16_t _params = _system->params;    \
                                           \
    while (_count--)                       \
    {                                      \
        CODE;                              \
        _pool += _params;                  \
    }

/* ============================================================================
 * PUBLIC API
 * ============================================================================ */

// Allocates pool/lookup/handles with ALLOC (e.g. malloc, or SGDK's MEM_alloc) and yields a
// (darksys_t){...} compound literal ready to use. Pair with DARKSYS_FREE.
//
// Usable anywhere a darksys_t expression is expected (assignment, function argument, ternary, return),
// not just as a declaration initializer. It mirrors DARKSYS_BIND.
#define DARKSYS_ALLOC(ALLOC, CAPACITY, PARAMS)                                   \
    (darksys_t)                                                                  \
    {                                                                            \
        .pool = (darksys_data_t)(ALLOC)((CAPACITY) * (PARAMS) * sizeof(void *)), \
        .lookup = (uint16_t *)(ALLOC)((CAPACITY) * sizeof(uint16_t)),            \
        .handles = (uint16_t *)(ALLOC)((CAPACITY) * sizeof(uint16_t)),           \
        .capacity = (CAPACITY),                                                  \
        .params = (PARAMS),                                                      \
        .count = 0,                                                              \
        .next = 0,                                                               \
        .free_head = DARKSYS_INVALID_HANDLE,                                     \
    }

#define DARKSYS_FREE(FREE, SYSTEM) \
    darksys_t *_system = (SYSTEM); \
    (FREE)(_system->pool);         \
    (FREE)(_system->lookup);       \
    (FREE)(_system->handles);

// Declares a statically-sized storage struct (no malloc) named NAME, with CAPACITY records of PARAMS
// fields each. Use DARKSYS_BIND(NAME) to get a `darksys_t` view over it.
//
// The pool is an array of void* fields. darksys_data_t itself is void** (a pointer to the first field
// of a record), so using darksys_data_t as the array element type here would add one pointer level.
//
// The struct carries only pool/lookup/handles and the two sizing fields -- count/next/free_head live on
// the darksys_t view, not here. See the "Storage vs. view" note at the top of this header.
#define DARKSYS_DECLARE(NAME, CAPACITY, PARAMS) \
    struct                                      \
    {                                           \
        void *pool[(CAPACITY) * (PARAMS)];      \
        uint16_t lookup[(CAPACITY)];            \
        uint16_t handles[(CAPACITY)];           \
        uint16_t capacity;                      \
        uint16_t params;                        \
    } NAME = {                                  \
        .capacity = (CAPACITY),                 \
        .params = (PARAMS),                     \
    }

#define DARKSYS_BIND(NAME)                   \
    (darksys_t)                              \
    {                                        \
        .pool = (NAME).pool,                 \
        .lookup = (NAME).lookup,             \
        .handles = (NAME).handles,           \
        .capacity = (NAME).capacity,         \
        .params = (NAME).params,             \
        .count = 0,                          \
        .next = 0,                           \
        .free_head = DARKSYS_INVALID_HANDLE, \
    }

// Pointer to the first field of HANDLE's record. row[0..params-1] are the fields of that record,
// in the order they were written. Does NOT check that HANDLE is valid -- call darksys_valid() first
// if that isn't already known.
#define DARKSYS_DATA(SYSTEM, HANDLE) ((darksys_data_t)((SYSTEM)->pool + (uint32_t)(SYSTEM)->lookup[(HANDLE)] * (SYSTEM)->params))

// Adds a record and writes its fields in one call:
//     darksys_handle_t h = DARKSYS_ADD(&pool, x, y, sprite);
//
// Returns DARKSYS_INVALID_HANDLE (and writes nothing) if the argument count doesn't match `params`,
// or if the pool is full. Supports between one and five fields.
#define DARKSYS_ADD(SYSTEM, ...) ({                                                                                   \
    darksys_t *_system = (SYSTEM);                                                                                    \
    darksys_handle_t _handle = DARKSYS_INVALID_HANDLE;                                                                \
                                                                                                                      \
    if (_DARKSYS_NARGS(__VA_ARGS__) == _system->params && (_handle = darksys_add(_system)) != DARKSYS_INVALID_HANDLE) \
    {                                                                                                                 \
        darksys_data_t _row = _system->pool + (uint32_t)(uint16_t)(_system->count - 1) * _system->params;             \
        _DARKSYS_WRITE_N(_DARKSYS_NARGS(__VA_ARGS__), _row, __VA_ARGS__);                                             \
    }                                                                                                                 \
                                                                                                                      \
    _handle;                                                                                                          \
})

// Iterates active records in pool order (not handle order), binding one local per field:
//     DARKSYS_FOREACH(&pool, Sprite *sprite, int16_t *x, int16_t *y, {
//         sprite->x += *x;
//         sprite->y += *y;
//     });
//
// Supports between one and five bound fields. See the write-back note on _DARKSYS_FOREACH_RUN above
// if the loop body needs to update a field in place.
#define DARKSYS_FOREACH(SYSTEM, ...) _DARKSYS_FOREACH_DISPATCH(_DARKSYS_FOREACH_NARGS(__VA_ARGS__), SYSTEM, __VA_ARGS__)

/* ============================================================================
 * FUNCTIONS
 * ============================================================================ */

static inline darksys_handle_t darksys_add(darksys_t *s)
{
    uint16_t capacity = s->capacity;

    // `s->count >= s->capacity` is the real "pool full" check. The second half of the OR is
    // unreachable in practice -- if free_head is INVALID, no handle has ever been freed, so
    // count == next always holds and count < capacity (already checked) implies next < capacity
    // too -- but it costs nothing to keep as a defensive check.
    if (s->count >= capacity)
        return DARKSYS_INVALID_HANDLE;

    darksys_handle_t handle = s->free_head;

    if (handle == DARKSYS_INVALID_HANDLE && s->next >= capacity)
        return DARKSYS_INVALID_HANDLE;

    if (handle != DARKSYS_INVALID_HANDLE)
        // Reuse a handle freed by a previous remove(). While a handle is not in use, lookup[handle]
        // doubles as the free list's "next" pointer.
        s->free_head = s->lookup[handle];
    else
        handle = s->next++;

    uint16_t slot = s->count++;

    s->handles[slot] = handle;
    s->lookup[handle] = slot;

    return handle;
}

// Returns nonzero if `handle` is currently live: it must have been issued (handle < next) and the
// slot it maps to must still point back to it. That second check catches a removed handle while it
// remains free, including when its old slot has been filled by another record.
//
// Handles are reused from the free list, so this is not generation-based stale-handle protection:
// after the same numeric handle is issued again, an older copy of that handle also tests as valid.
// darksys_clear() resets the handle sequence too, so old handles can become valid again after new adds.
static inline uint16_t darksys_valid(const darksys_t *s, darksys_handle_t handle)
{
    if (handle >= s->next)
        return 0;

    uint16_t slot = s->lookup[handle];

    return slot < s->count && s->handles[slot] == handle;
}

// Swap-and-pop removal: the last active record takes the freed slot, so `pool` stays dense and
// iteration never has to skip holes.
//
// The handle of the moved record remains valid because its `handles` and `lookup` entries are
// updated together.
//
// Does NOT validate `handle` -- the caller is expected to only pass handles known to be valid
// (e.g. one just returned by darksys_add(), or checked with darksys_valid()). Calling this with
// a handle that was never issued reads lookup[] out of bounds; calling it twice on the same handle
// corrupts count and the free list. If that can happen in a given call site, guard it with
// darksys_valid().
static inline void darksys_remove(darksys_t *s, darksys_handle_t handle)
{
    uint16_t slot = s->lookup[handle];
    uint16_t last = --s->count;

    if (slot != last)
    {
        // Move the last record into the freed slot. `params` doubles as the loop counter, counting
        // down to 0: on m68k this compiles to DBRA, and the post-incremented pool pointers compile
        // to (An)+ addressing -- the cheapest way to walk memory on this CPU.
        uint16_t params = s->params;
        darksys_data_t dst = s->pool + (uint32_t)slot * params;
        darksys_data_t src = s->pool + (uint32_t)last * params;

        while (params--)
            *dst++ = *src++;

        uint16_t moved = s->handles[last];

        s->handles[slot] = moved;
        s->lookup[moved] = slot;
    }

    s->lookup[handle] = s->free_head;
    s->free_head = handle;
}

static inline void darksys_clear(darksys_t *s)
{
    s->count = 0;
    s->next = 0;
    s->free_head = DARKSYS_INVALID_HANDLE;
}
