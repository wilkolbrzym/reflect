# `reflect.engine.reflection` API reference

Module: `reflect.engine.reflection` (`import reflect.engine.reflection;`).
Namespace: `reflect::engine`. Experimental project API.

This module provides ADL descriptors and typed conversions between engine
documents/values and C++ types. It imports `reflect.engine` and is imported by
`reflect.engine.format` and the JSON typed adapters. Names in the exported
`reflect::engine::detail` namespace are implementation details shared with
sibling modules, not stable public API.

## Descriptors

```cpp
template <class T>
struct field {
  std::string_view name;
  T member;
};

template <class T>
struct base {
  using type = T;
};

template <class T>
using base_descriptor = base<T>;

template <class E>
struct enum_entry {
  E value;
  std::string_view name;
};
```

### ADL hooks

Define hooks in the namespace of `T`:

```cpp
auto reflect_fields(const T&) {
  return std::tuple{
      reflect::engine::field{"name", &T::name},
      reflect::engine::field{"value", &T::value},
  };
}

// Optional: list every public base in base-clause order.
auto reflect_bases(const Derived&) {
  return std::tuple{
      reflect::engine::base<BaseA>{},
      reflect::engine::base<BaseB>{},
  };
}

// Optional enum name table.
auto reflect_enum(const Mode&) {
  return std::tuple{
      reflect::engine::enum_entry<Mode>{Mode::fast, "fast"},
      reflect::engine::enum_entry<Mode>{Mode::safe, "safe"},
  };
}
```

- `reflect_fields` returns a tuple of `field` descriptors whose `member` is a
  member pointer. Field order is serialization order.
- `reflect_bases` returns a tuple of `base<Base>` descriptors. Only listed
  bases are traversed; list every public base in base-clause order. ADL cannot
  see bases or access control, so an omitted base silently contributes no
  fields.
- Bases are visited depth first before the type's own fields. Each base type
  is visited once per root object, so virtual and non-virtual diamonds
  serialize the shared base once through the first path. Non-listed bases
  (including non-public bases) and other non-virtual diamond subobjects are not
  part of the typed view. A listed base without reflection hooks is a valid
  hollow base. Cycles in `reflect_bases` are diagnosed by compile-time
  `static_assert`s during traversal.
- `reflect_enum` returns a tuple of `enum_entry<E>`. The table is detected with
  ADL `reflect_enum(E{})` and cached in a function-local static per enum type
  on first use; the returned tuple must be stable for the lifetime of the
  process.
- Descriptor `name` string_views are used during conversion; they may refer to
  runtime storage, but must remain valid for the duration of each conversion
  call. Cached per-descriptor metadata stores each name's length and first byte;
  when two names share a first byte it also stores a one-time copy of the
  declared names and a deterministic open-addressing hash table so collisions
  resolve without a linear member walk. Lookup still compares live name bytes,
  and hooks whose live names differ from the cached snapshot fall back to a
  linear scan, preserving exact results and duplicate/missing-field diagnostics
  for caller-owned runtime storage that changes between calls.

Compile-time validation of `reflect_bases` and `reflect_fields` rejects
malformed tuple results, non-base descriptors, cyclic base hierarchies, and
listed bases that are not base classes of `T` with `static_assert` messages
prefixed `reflect.engine.reflection:`.

## Traits

```cpp
template <class T>
inline constexpr bool contains_string_view_v;
template <class T>
inline constexpr bool has_string_view_members_v; // alias of contains_string_view_v

template <class T>
inline constexpr bool has_reflect_bases_v;

template <class T>
inline constexpr bool field_names_unique_v;
template <class T>
inline constexpr bool has_duplicate_field_names_v;
```

- `contains_string_view_v` / `has_string_view_members_v`: true when `T` or a
  nested/inherited reflected member contains `std::string_view` (including
  through `optional`, `vector`, `array`, `pair`, `tuple`, maps, and reflected
  types). Used by typed parse entry points to reject transient `string_view`
  members at compile time.
- `has_reflect_bases_v`: true when `reflect_bases(const T&)` is found by ADL.
- `field_names_unique_v`: true when all serialized field names across bases and
  the type are unique. When `reflect_fields`/`reflect_bases` are
  `constexpr`-evaluable and `T` is default-constructible, uniqueness is
  inspected at compile time; otherwise the trait reports true (no guarantee is
  possible) and runtime duplicate checks apply where available. Compile-time
  support and uniqueness results are cached per type for the translation unit.
- `has_duplicate_field_names_v`: `!field_names_unique_v`.

Duplicate field name behavior:

- When names are compile-time-inspectable and duplicated, typed serialization,
  parsing, and reflection traversal hit `static_assert`s.
- With non-inspectable hooks, DOM/value extraction, inherited on-demand
  parsing, and `json::builder::value<T>` reject duplicate declared names at
  runtime with `error_code::duplicate_key`; direct `engine::to_document<T>` has
  no error channel and requires constexpr-inspectable hooks for a duplicate
  guarantee. On-demand direct typed extraction of flat non-inherited
  descriptors keeps descriptor-order matching; use DOM/value extraction when
  duplicate detection is required.
- Runtime duplicate errors use message
  `duplicate reflected field name '<name>'` and path `/<escaped name>`.

## Conversion API

```cpp
inline constexpr std::size_t reflection_max_depth = 4096;

template <class T>
document to_document(const T& input);

template <class T>
result<document> try_to_document(const T& input);

template <class T>
result<T> from_document(const document& doc);

template <class T>
result<T> from_value(const value& input);
```

- `to_document` builds a new owning document from a C++ value. It reserves
  storage from a size pass and is deterministic.
- `try_to_document` is the additive fallible counterpart to `to_document`. It
  returns the same document on success and reports unlisted `reflect_enum`
  values as `type_mismatch` (`enum value is not listed in reflect_enum`) and
  nesting beyond `reflection_max_depth` as `max_depth`
  (`maximum nesting depth exceeded`). Errors use the same
  `field '<name>': ...` message prefixes and pointer-like paths as
  `from_document`/`from_value`; allocation failures can still propagate as
  `std::bad_alloc`. Validation follows serialization traversal order,
  including key-byte sorting for `std::unordered_map`, so the first reported
  error for a value with multiple invalid entries is deterministic.
- `from_document` converts the root value; `from_value` converts a value view.
  Both return `result<T>` with reflection errors (offset 0, line 0, column 0,
  populated path).
- Depth limit: reflected container nesting is bounded by
  `reflection_max_depth` (4096), matching `engine::format::hard_max_depth`.
  The root starts at depth 0; optional and enum wrappers do not add depth, and
  each vector, fixed sequence, map/unordered_map, or reflected object
  (including inherited objects) increments depth for its elements/fields. Up
  to 4096 nested containers are accepted; entering a container at depth 4096
  or deeper fails.
  - `from_document`/`from_value` return `error_code::max_depth` with message
    `maximum nesting depth exceeded`. Enclosing field/index wrappers still add
    their usual `field '<name>': ` message prefix and path segments.
  - `try_to_document` returns the same `max_depth` error; `to_document` throws
    `std::length_error` with `what()` message
    `maximum nesting depth exceeded`.
- `to_document` can also throw `std::invalid_argument` with message
  `enum value is not listed in reflect_enum` when an enum with a
  `reflect_enum` table has an unlisted value; allocation failures can also
  propagate. All malformed-value errors on conversion are returned as values.
- `try_to_document` is the fallible path for callers that need conversion
  errors (`type_mismatch`, `max_depth`) as values without changing the existing
  throwing `to_document` signature.
- `json::builder::value<T>` catches conversion exceptions according to its
  own contract (see [builder](../json/builder.md)).
  `json::stringify<T>`/`stringify_to<T>` propagate conversion exceptions,
  including the depth `std::length_error`, when they use the `to_document`
  fallback path (see [serializer](../json/serializer.md)); `json::try_stringify`
  returns the same conversion errors as `result<std::string>`.

## Supported value types

- `bool`.
- Integral types. Signed values store as `int64_t`. Unsigned values at or
  below `INT64_MAX` store as `int64_t`; unsigned values above `INT64_MAX`
  become finite `double` (and are therefore read back as floating, not as
  integers). Narrow and unsigned reads are range checked; out-of-range input
  is `out_of_range` with message `integer out of range`. A JSON floating value
  is not accepted for an integral target (`type_mismatch`, `expected integer`).
- Floating-point types. Reading accepts any number (`is_number()`), converts
  via `as_double`, and rejects non-finite results or non-finite narrowing with
  `number_out_of_range` and message `number out of range`. Serializing a
  non-finite floating value stores `null` on `to_document` rather than failing.
- `std::string`, `std::string_view`. Reading a string_view returns a view into
  the document's storage; the view follows that storage across document moves.
  It becomes invalid when the owning document is destroyed or when move
  assignment or `parse_into`/`parse_into_borrowed` slot reuse overwrites that
  storage, as documented in [engine](engine.md#document-and-value). For
  borrowed parses, raw slices into the caller-provided input remain valid only
  while that input buffer is alive. `to_document` copies the characters.
- `std::optional<T>`. `null` maps to `std::nullopt`; a present value converts
  to `T`. A missing reflected field of optional type is also left as
  `std::nullopt`.
- `std::vector<T>` (including `std::vector<bool>`), `std::array<T, N>`,
  `std::pair<A, B>`, `std::tuple<Ts...>`. Fixed-size sequences map to JSON
  arrays of exact length; a wrong length fails with `type_mismatch` and message
  `array size mismatch: expected N`. Element errors get `/index` path
  segments.
- `std::map<Key, V>` and `std::unordered_map<Key, V>` where `Key` is
  `std::string` or `std::string_view`. Maps map to JSON objects. Map iteration
  order is preserved on serialization; unordered maps are sorted by key bytes so
  output is deterministic. Reading accepts an object and inserts or assigns
  keys; duplicate object keys are resolved by the source document's parse
  policy when parsed. Low-level documents with duplicate members are read in
  member order, so map conversion assigns later occurrences over earlier ones.
- Enums without `reflect_enum`: serialized and parsed as their underlying
  integer; `bool`-underlying enums map to JSON booleans. Values are range
  checked through the underlying integral conversion.
- Enums with `reflect_enum`: serialized only by a listed string name and parsed
  only from a listed string name. A non-string input fails with `type_mismatch`,
  message `expected enum name`; an unknown name fails with `type_mismatch`,
  message `unknown enum value '<x>'`. Serializing an unlisted value through
  `to_document` throws `std::invalid_argument` naming `reflect_enum`;
  `try_to_document` returns `type_mismatch` with message
  `enum value is not listed in reflect_enum` and the same field/index path
  prefixes as conversion errors.
- Types with `reflect_fields`, optionally with listed bases via
  `reflect_bases`. Unknown object keys are ignored. Missing required fields
  fail with `missing_field`, message `missing field '<name>'`; missing optional
  fields become `std::nullopt`. Conversion failures are wrapped with
  `field '<name>': ...` and a path prefixed by `/<escaped name>`. Nested
  object/map keys use `~0`/`~1` escaping; sequence indices use `/N`.

## Error contract

- Codes: `type_mismatch`, `missing_field`, `out_of_range`,
  `number_out_of_range`, `max_depth`, `custom`, and `duplicate_key` for
  runtime duplicate inherited/reflected field names.
- Messages preserve `missing field 'x'`, `field 'x': ...`, `expected ...`,
  `integer out of range`, `number out of range`, and
  `maximum nesting depth exceeded` (a depth failure reached through an
  enclosing field is prefixed with `field '<name>': `).
- Depth failures have `offset == 0`, `line == 0`, `column == 0`, and a
  populated `path` when reached through fields/indices.
- `path` is assembled from field names, map/object keys, and vector/array
  indices with `~0`/`~1` escaping for object keys.
- Conversion errors have `offset == 0`, `line == 0`, `column == 0` because the
  document model does not retain source token offsets.

## Ownership, lifetime, and thread safety

- `to_document` creates a fresh document and copies all scalar/string data.
  `from_document`/`from_value` allocate the returned C++ value; string_view
  members (and string_view map keys) borrow the live document.
- Concurrent read-only conversions from the same immutable document are safe
  if the user's ADL hooks only read shared state. Per-descriptor metadata and
  enum tables are cached in function-local statics; their initialization is
  thread-safe. Hooks must be thread-safe and must return stable enum tables
  and descriptor names valid for the duration of each call.

## Usage

```cpp
#include <string>
#include <tuple>
#include <vector>

import reflect;

struct item {
  std::string name;
  int count = 0;
};

auto reflect_fields(const item&) {
  return std::tuple{
      reflect::engine::field{"name", &item::name},
      reflect::engine::field{"count", &item::count},
  };
}

int main() {
  const item value{"widget", 3};
  reflect::engine::document doc = reflect::engine::to_document(value);
  auto parsed = reflect::engine::from_document<item>(doc);
  if (!parsed) {
    auto& error = parsed.error(); // code, message, path
    (void)error;
  }
}
```
