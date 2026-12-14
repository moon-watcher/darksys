# Darksys — DARKula SYStems handle-based sparse pool (slot map)

`darksys.h` is a single-header slot map for C: up to `capacity` records of `params` `void *` fields each, packed contiguously so iteration is a plain linear pointer walk. Each active record is accessed through a stable handle. Removing a different record does not change the handle of the record moved into its slot.

Darksys is built for GCC on the Motorola 68000 (including Sega Genesis / Mega Drive projects using [SGDK](https://github.com/Stephane-D/SGDK)), and can also be used on a normal host.

Current version: **darksys-1.0.0_dev**

- [Darksys — DARKula SYStems handle-based sparse pool (slot map)](#darksys--darkula-systems-handle-based-sparse-pool-slot-map)
  - [Core idea](#core-idea)
  - [Storage vs. view — a footgun to know about](#storage-vs-view--a-footgun-to-know-about)
  - [Getting a `darksys_t`](#getting-a-darksys_t)
  - [Adding and removing records](#adding-and-removing-records)
  - [Iterating](#iterating)
  - [Checking handle validity](#checking-handle-validity)
  - [API reference](#api-reference)
  - [Complexity](#complexity)
  - [Limits](#limits)
  - [Gotchas](#gotchas)
  - [Using this from SGDK](#using-this-from-sgdk)

## Core idea

Every active record is reachable through a stable **handle**, kept in sync with the record's current **slot** (its position in the dense `pool[]` array) through two parallel tables:

```text
handles[slot]  -> handle
lookup[handle] -> slot
```

Both tables are kept in sync with a swap-and-pop removal scheme. Removing a record moves the *last* active record into the freed slot and updates both tables together, so `pool[]` stays dense — no holes to skip during iteration — while the moved record keeps its original handle.

The `lookup[]` entry of a free handle is reused as the next link in the free-handle list. This avoids allocating a separate free-list array.

## Storage vs. view — a footgun to know about

`DARKSYS_DECLARE` lays out the raw memory: `pool` / `lookup` / `handles` plus `capacity` / `params`. It does **not** carry `count` / `next` / `free_head` — that bookkeeping triplet lives on the `darksys_t` *view*, not in the storage. `DARKSYS_BIND` therefore hands you a **fresh** view (`count = 0`, `next = 0`, `free_head = DARKSYS_INVALID_HANDLE`) over the storage arrays.

Consequence: two `darksys_t` objects bound to the *same* storage share `pool[]`, `lookup[]` and `handles[]`, but each carries its **own** `count` / `next` / `free_head`. Using both views at once corrupts the tables, since each thinks it alone owns the bookkeeping. Bind once, keep one `darksys_t` around, and use `darksys_clear()` when you want to empty it. Do not bind a second view over storage that is already in use.

## Getting a `darksys_t`

```c
// Dynamic allocation

darksys_t pool = DARKSYS_ALLOC(malloc, 64, 3);  // 64 records, 3 void * fields each

// Check pool, lookup and handles before using the system.
// If allocation was partial, DARKSYS_FREE can release the non-NULL blocks.

darksys_handle_t h = DARKSYS_ADD(&pool, sprite, &x, &y);

DARKSYS_FREE(free, &pool);

// Static storage
DARKSYS_DECLARE(storage, 64, 3);
darksys_t static_pool = DARKSYS_BIND(storage);
```

Both `DARKSYS_ALLOC` and `DARKSYS_BIND` expand to a `(darksys_t){...}` compound literal, so they work anywhere a `darksys_t` expression is legal — a declaration initializer, a plain assignment to reassign an existing variable, a function argument, and so on.

`DARKSYS_ALLOC` takes an allocator compatible with `malloc`'s signature, `void *alloc(size)`, such as `malloc` or an appropriate platform allocator. It allocates three separate blocks: `pool`, `lookup` and `handles`. The caller must check all three pointers before using the system. Pass the matching deallocator to `DARKSYS_FREE`.

`DARKSYS_DECLARE` creates static or automatic storage without allocating memory dynamically. `DARKSYS_BIND` creates the runtime view over that storage.

## Adding and removing records

```c
darksys_handle_t h = DARKSYS_ADD(&pool, sprite, &x, &y);
// h is DARKSYS_INVALID_HANDLE if the argument count did not match params,
// or the pool is full.

if (darksys_valid(&pool, h))
{
    void **row = DARKSYS_DATA(&pool, h);  // row[0..params-1], in write order
}

darksys_remove(&pool, h);  // O(params); caller must know h is valid
```

`DARKSYS_ADD` reserves a record and writes its fields in one call. It supports between one and five fields; the number of fields must match the system's `params` value. If the count does not match, or the pool is full, it returns `DARKSYS_INVALID_HANDLE` and writes nothing.

The lower-level `darksys_add()` reserves a handle and slot without writing the record's fields. It is not limited by the five-field convenience macro. Use `DARKSYS_DATA()` to access the row afterwards.

`darksys_remove()` uses swap-and-pop. The last active record is copied into the removed record's slot, and the moved record's `lookup` entry is updated. The removed handle is added to the free-handle list for reuse. `darksys_remove()` does **not** validate the handle; call `darksys_valid()` first unless validity is already guaranteed by the call site.

## Iterating

```c
DARKSYS_FOREACH(&pool, Sprite *sprite, int16_t *x, int16_t *y, {
    sprite->x += *x;
    sprite->y += *y;
});
```

Each bound name is a full declaration (`Sprite *sprite`, `int16_t *x`, etc.). The macro expands it as a declaration initialized from that field on every iteration, so there is no need to pre-declare the locals separately. The macro visits active records in **pool order**, not handle order.

The values bound by `DARKSYS_FOREACH` are **copies** of the stored `void *` fields. If a field points to externally owned data (the common case), write through that pointer as usual. To replace the pointer stored in the current record, assign to `_pool[N]` for the N-th field (zero-based); `_pool` points to the first field of the current row and remains in scope inside the loop body.

`DARKSYS_FOREACH` snapshots `count` before starting and walks the pool forwards by incrementing `_pool` by `params` after each record. Do not call `darksys_remove()` or `darksys_clear()` from its body: removing or clearing records changes the dense layout while the traversal is using its original count and position. `darksys_add()` may be called, but records added during the traversal are not visited by that traversal.

The macro supports between one and five bound fields. The underlying record layout and the lower-level `darksys_add()` / `DARKSYS_DATA()` operations are not restricted to five fields by the convenience macro.

## Checking handle validity

```c
uint16_t ok = darksys_valid(&pool, h);
```

Returns nonzero if `h` has been issued (`h < next`) and the slot it maps to is still active and points back to it. This detects a handle while it is on the free list, including when its old slot has since been occupied by another record.

This is **not generation-based stale-handle protection**. Handles are reused from the free list. Once the same numeric handle is issued again, an older copy of that handle also passes `darksys_valid()`. `darksys_clear()` resets the handle sequence as well, so an old handle value can become valid again after subsequent additions.

## API reference

| Symbol                                    | What it does                                                                                   |
| ----------------------------------------- | ---------------------------------------------------------------------------------------------- |
| `DARKSYS_ALLOC(alloc, capacity, params)`  | Allocates the three heap-backed arrays and returns a `darksys_t` view.                         |
| `DARKSYS_FREE(free, system)`              | Releases the three arrays allocated by `DARKSYS_ALLOC`. Does not clear or destroy records.     |
| `DARKSYS_DECLARE(name, capacity, params)` | Declares static or automatic storage (no `darksys_t` view yet).                                |
| `DARKSYS_BIND(name)`                      | Creates a fresh `darksys_t` view over `DARKSYS_DECLARE` storage.                               |
| `DARKSYS_ADD(system, ...)`                | Adds a record and writes its fields in one call; supports 1–5 fields.                          |
| `DARKSYS_DATA(system, handle)`            | Returns a pointer to the first field of the handle's record. Does not validate the handle.     |
| `DARKSYS_FOREACH(system, ..., code)`      | Iterates active records, binding one local per field; supports 1–5 fields.                     |
| `darksys_add(system)`                     | Reserves a slot and handle without writing its fields.                                         |
| `darksys_valid(system, handle)`           | Checks whether the handle currently maps to an active record; not generation-safe after reuse. |
| `darksys_remove(system, handle)`          | Swap-and-pop removal; handle must be known-valid.                                              |
| `darksys_clear(system)`                   | Empties the system and resets the handle allocator, retaining the storage and capacity.        |

## Complexity

| Operation                     | Cost                                                                     |
| ----------------------------- | ------------------------------------------------------------------------ |
| `darksys_add` / `DARKSYS_ADD` | O(1)                                                                     |
| `darksys_valid`               | O(1)                                                                     |
| `DARKSYS_DATA`                | O(1)                                                                     |
| `DARKSYS_FOREACH`             | O(count) for a fixed number of bound fields; contiguous linear traversal |
| `darksys_remove`              | O(params) — copies the moved record's fields                             |
| `darksys_clear`               | O(1) — resets only the bookkeeping fields                                |

## Limits

`capacity`, `params`, `count`, `next`, `free_head`, handles and slots are `uint16_t`. `DARKSYS_INVALID_HANDLE` is `0xFFFF`, so the largest supported capacity is **65535** records, using handles `0x0000` through `0xFFFE`.

Both `capacity` and `params` must be in the range **1..65535**. Values outside the `uint16_t` range are converted when stored and can silently wrap; keep the supplied values within range. The product `capacity * params` and the resulting allocation size must also fit the size type and the available address space.

`DARKSYS_ADD` and `DARKSYS_FOREACH` support at most five fields because their convenience macros are explicitly defined for one through five. The lower-level storage and access functions do not impose that five-field limit.

## Gotchas

- **`darksys_remove()` does not validate its handle.** It is intended for handles already known to be valid (freshly returned by `darksys_add()` / `DARKSYS_ADD`, or checked with `darksys_valid()`). Passing a never-issued handle can read `lookup[]` out of bounds; removing the same handle twice corrupts `count` and the free list. Guard it with `darksys_valid()` wherever validity is not already guaranteed.

- **Handle reuse is not generation-safe.** A removed handle is placed on the free list and can be issued again. Once its numeric value is reused, an old copy of that value cannot be distinguished from the new handle. `darksys_clear()` resets the sequence too. Use your own generation scheme if old references must be distinguishable after reuse.

- **Do not bind two views over one storage block at once.** They share the arrays but have separate `count` / `next` / `free_head` state; mixing operations corrupts the system.

- **Do not remove or clear records inside `DARKSYS_FOREACH`.** The loop snapshots `count` and advances through the dense pool forwards. Removal changes the contents and positions being traversed. Adding records is allowed, but newly added records are not visited until a later traversal.

- **Values bound by `DARKSYS_FOREACH` are copies.** For pointer fields, modifying the pointed-to object works normally. To change the pointer stored in a row, write to `_pool[N]` for that field (zero-based).

- **The convenience macros support at most five fields.** `DARKSYS_ADD` requires its argument count to equal `params`; `DARKSYS_FOREACH` requires one through five field declarations. `PARAMS` itself must be at least one.

- **`DARKSYS_ALLOC` evaluates `CAPACITY` and `PARAMS` more than once.** Pass plain values or side-effect-free expressions, not expressions such as `capacity++`. `DARKSYS_FREE` captures its `SYSTEM` argument once.

- **`DARKSYS_ALLOC` does not handle allocation failure or partial cleanup.** Check `pool`, `lookup` and `handles` before using the system. If allocation is partial, release the non-NULL blocks with the matching deallocator; `DARKSYS_FREE` calls the deallocator on all three pointers, so use it only if that deallocator accepts NULL (as standard `free()` does).

- **GNU C is required.** `DARKSYS_ADD` uses a statement expression (`({ ... })`), so use GCC or Clang in GNU C mode rather than a strict ISO-C-only mode.

## Using this from SGDK

```c
#include <genesis.h>
#include "darksys.h"

darksys_t pool = DARKSYS_ALLOC(MEM_alloc, 64, 3);
// ...
DARKSYS_FREE(MEM_free, &pool);
```

This version of `darksys.h` includes `<stdint.h>` itself. The older instruction not to include `<stdint.h>` because the header supplied no standard includes no longer applies to this file. If your SGDK version or toolchain has compatibility definitions that conflict with the standard header, adjust the include setup for that toolchain rather than adding duplicate integer typedefs.
