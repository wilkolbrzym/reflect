# `reflect.engine` API reference

Module: `reflect.engine` (`import reflect.engine;`). Namespace:
`reflect::engine`. Experimental project API.

The engine owns the format-neutral error model, flat document storage, view
type, and bottom-up builder. It imports no format module. Names in the exported
`reflect::engine::detail` namespace (pool storage, `value_access`, numeric
helpers) are implementation details shared with sibling modules, not stable
public API.

## Error model and diagnostics

### `kind`

```cpp
enum class kind : std::uint8_t {
  null_value,
  boolean,
  integer,
  floating,
  string,
  array,
  object,
};
```

`integer` is stored as `std::int64_t`; `floating` is stored as `double`.
Integer lexemes outside `int64_t` are stored as `double` and reported as
`floating`.

### `number_type`

```cpp
enum class number_type : std::uint8_t {
  signed_integer,
  unsigned_integer,
  floating_point,
};
```

Numeric classification reported by `value::number_type()`:

- `signed_integer`: `kind::integer` (`int64_t` storage).
- `floating_point`: `kind::floating` (fractions, exponents, non-finite values,
  and integer lexemes outside `int64_t`).
- `unsigned_integer`: reserved for API parity with the on-demand module and
  never reported by the DOM `value::number_type()`.

Non-numbers and default/invalid handles return `std::nullopt`.

### `error_code`

```cpp
enum class error_code : std::uint16_t {
  syntax = 0,
  unexpected_eof,
  invalid_literal,
  invalid_string,
  invalid_escape,
  invalid_utf8,
  invalid_number,
  number_out_of_range,
  max_depth,
  trailing_data,
  type_mismatch,
  missing_key,
  missing_field,
  unknown_field,
  duplicate_key,
  out_of_range,
  invalid_pointer,
  conflict,
  custom,
};
```

- Syntax/structure codes come from scanners, parsers, lexers, on-demand
  parsing, and `clean`: `syntax`, `unexpected_eof`, `invalid_literal`,
  `invalid_string`, `invalid_escape`, `invalid_utf8`, `invalid_number`,
  `number_out_of_range`, `max_depth`, `trailing_data`, `duplicate_key`.
- Reflection and checked access add `type_mismatch`, `missing_key`,
  `missing_field`, `out_of_range`, `invalid_pointer`, and `conflict`.
- `unknown_field` is reserved for future schema extensions; current reflection
  ignores unknown object keys and does not emit it.
- `custom` covers non-syntax failures such as input larger than 32-bit offsets
  (`"input too large"`), filesystem failures in `reflect.json.io`, unexpected
  conversion exceptions in `reflect.json.builder`, and an unknown stream format.

```cpp
inline constexpr std::string_view error_code_name(error_code) noexcept;
inline constexpr bool is_syntax_error(error_code) noexcept;
```

`error_code_name` returns the enumerator name. An unknown numeric value
returns `"custom"`.

`is_syntax_error` returns true for the input-syntax and structure codes
`syntax`, `unexpected_eof`, `invalid_literal`, `invalid_string`,
`invalid_escape`, `invalid_utf8`, `invalid_number`, `number_out_of_range`,
`max_depth`, `trailing_data`, and `duplicate_key`. It returns false for
`type_mismatch`, `missing_key`, `missing_field`, `unknown_field`,
`out_of_range`, `invalid_pointer`, `conflict`, `custom`, and unknown numeric
values. The classification is exact and does not inspect `message` or `path`.

### `error`

```cpp
struct error {
  std::size_t offset = 0;
  std::string message;
  error_code code = error_code::syntax;
  std::uint32_t line = 0;
  std::uint32_t column = 0;
  std::string path;

  error() = default;
  error(std::size_t offset, std::string message);
  error(std::size_t offset, std::string message, error_code code,
        std::uint32_t line = 0, std::uint32_t column = 0,
        std::string path = {});

  bool has_location() const noexcept;
};
```

- `offset`: byte offset into the original input.
- `message`: human-readable diagnostic.
- `code`: failure classification (default `syntax`).
- `line`/`column`: 1-based line and 1-based byte column; `0` until located.
  Columns count bytes, not Unicode code points; only `\n` starts a new line.
- `path`: pointer-like path with `~0` for `~` and `~1` for `/`, for example
  `/address/zip` or `/scores/1`.
- `has_location()` returns `line != 0`. `line == 0` is the unlocated sentinel;
  `offset == 0` can be a real location at byte 0 or an unlocated fallback, so
  callers that need to distinguish the two must check `has_location()` rather
  than `offset`.

### `locate_error`

```cpp
inline constexpr std::uint32_t next_error_line(std::uint32_t line) noexcept;
inline void locate_error(std::string_view input, error& value) noexcept;
inline void locate_error(std::string_view input, error& value,
                         error_location_cache& cache) noexcept;
```

Fills `line` and `column` from `value.offset`. If `value.line != 0`, the call
returns immediately and preserves existing location fields. Offsets beyond
`input.size()` are treated as `input.size()` for line/column calculation; the
stored `error::offset` itself is not modified. An empty input with offset 0
locates at line 1, column 1. Line increments saturate at `std::uint32_t` max
(`next_error_line(max) == max`, never wrapping to 0 or 1); column values
saturate at `std::uint32_t` max as well. The plain overload is pure and
thread-safe.

`error_location_cache` holds an incremental locator cursor for repeated
diagnostics over one input view. Calls with the same input and non-decreasing
offsets scan only newly covered bytes, so locating repeated failed accesses is
linear in input size; repeated offsets scan nothing and earlier offsets rescan
from byte 0 without moving the cursor backwards. Results for `offset`, `line`,
and `column` are identical to the plain overload. The backing buffer contents
must remain unchanged while the cache is active; passing a different data
pointer or size resets the cache automatically, but callers must call
`cache.reset()` after mutating or rebinding the buffer in place, including
same-address same-size mutations. A cache tied to one input must not be shared
across threads without external synchronization.

### `format_error`

```cpp
inline std::string format_error(const error& value);
inline std::string format_error(std::string_view input, const error& value);
```

`format_error(value)` renders the header and location without a source
snippet:

- When `line != 0`: `line L, column C (byte B): message`.
- Otherwise: `byte B: message`.
- Appends ` at <path>` when `path` is nonempty.

`format_error(input, value)` renders the same header, message, and path, then
appends a source snippet when the source line is nonempty:

- Appends a newline, two spaces, the source line, a newline, two spaces,
  spaces up to the failing byte, and `^`. Offsets beyond input are clamped for
  the caret. An empty source line produces no snippet/caret.
- The header text before the snippet is byte-identical to
  `format_error(value)`.

Malformed or unlocated errors are handled without validation exceptions;
memory allocation failures can propagate as `std::bad_alloc`.

### `result`

```cpp
template <class T>
using result = std::expected<T, error>;
```

Result-returning parse, scan, validation, access, and conversion APIs return
`result<T>`; malformed input and recovered failures are returned as `error`
values rather than thrown. Not every fallible API has a result channel:
`builder` methods throw `std::length_error` on 32-bit storage-limit violations
(see [`class builder`](#class-builder)), allocation failures can propagate as
`std::bad_alloc`, and `engine::to_document` can throw the documented
conversion exceptions; see [reflection](reflection.md).

### Error path conventions

- Scanner, DOM parser, lexer, on-demand parse, and all `clean` functions carry
  syntax/structure codes with byte offsets and located line/column.
- Reflection and checked access use `type_mismatch`, `missing_key`,
  `missing_field`, `out_of_range`, `number_out_of_range`, `invalid_pointer`,
  and `conflict`; paths are prefixed with each object key or array index.
- DOM `get`/`get_path` and engine `from_value` conversion errors are created
  from DOM nodes that do not retain source offsets: they have `offset == 0`,
  `line == 0`, `column == 0`, and a populated `path`. `format_error` renders
  the byte-0 fallback with path and caret.

## Document and value

### `class document`

Move-only owning document. Node 0 is the initial null node. The default
constructor creates an empty document whose `root()` is an invalid null view
(`node_count() == 0`).

```cpp
class document {
 public:
  document() = default;
  document(document&&) noexcept = default;
  document& operator=(document&&) noexcept = default;
  document(const document&) = delete;
  document& operator=(const document&) = delete;

  value root() const noexcept;
  std::size_t node_count() const noexcept;
  std::size_t capacity() const noexcept;
  std::size_t size() const noexcept;
  bool empty() const noexcept;
  kind type() const noexcept;
  bool contains(std::string_view key) const noexcept;
  value operator[](std::string_view key) const noexcept;
  template <std::size_t N>
  value operator[](const char (&key)[N]) const noexcept;
  value operator[](std::size_t index) const noexcept;

  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value operator[](I index) const noexcept;

  bool is_null() const noexcept;
  bool is_bool() const noexcept;
  bool is_int64() const noexcept;
  bool is_integer() const noexcept;
  bool is_double() const noexcept;
  bool is_number() const noexcept;
  bool is_string() const noexcept;
  bool is_array() const noexcept;
  bool is_object() const noexcept;
  bool is_scalar() const noexcept;
  std::optional<number_type> number_type() const noexcept;
  std::optional<number_type> get_number_type() const noexcept;
  bool is_number_type(number_type expected) const noexcept;
  bool is_negative() const noexcept;

  bool as_bool() const noexcept;
  std::int64_t as_int64() const noexcept;
  double as_double() const noexcept;
  std::string_view as_string() const noexcept;

  result<bool> get_bool() const;
  result<std::int64_t> get_int64() const;
  result<std::int32_t> get_int32() const;
  result<std::int16_t> get_int16() const;
  result<std::int8_t> get_int8() const;
  result<std::uint64_t> get_uint64() const;
  result<std::uint32_t> get_uint32() const;
  result<std::uint16_t> get_uint16() const;
  result<std::uint8_t> get_uint8() const;
  result<double> get_double() const;
  result<std::string_view> get_string() const;
  result<value> get_array() const;
  result<value> get_object() const;
  std::string_view key_at(std::size_t index) const noexcept;
  std::optional<value> find(std::string_view key) const noexcept;
  array_view elements() const noexcept;
  object_view members() const noexcept;
  object_view items() const noexcept;
};
```

- `root()` returns a view of the root node; an empty document returns a
  default null view.
- `node_count()` is the number of stored nodes; `capacity()` is node arena
  capacity; `size()` is `root().size()`; `empty()` is `size() == 0`.
- `contains(key)` tests the root object; other kinds return false.
- `operator[](key)` looks up a root object member; `operator[](index)` selects
  an array element or an object member by position. Missing keys, wrong kinds,
  and out-of-range indices return a null view.
- Predicates and unchecked reads (`is_null` through `is_scalar`, `number_type`,
  `get_number_type`, `is_number_type`, `is_negative`, and `as_bool` through
  `as_string`) forward to the root value and follow the `value` contracts below.
- Checked getters (`get_bool`, `get_int64`, `get_int32/16/8`,
  `get_uint64/32/16/8`, `get_double`, `get_string`, `get_array`, and
  `get_object`) forward to the root value and follow the checked accessor
  contract below. An empty document root is null and fails with
  `type_mismatch`.
- Character-array `operator[]` treats `key[N]` as an `N-1` byte key (excluding
  the terminating NUL), matching the on-demand API. It avoids constructing a
  `std::string_view` and uses fixed-size key comparisons, so short string
  literals are compared inline. The behavior and missing-key semantics are
  identical to the `std::string_view` overload.
- `key_at`, `find`, `elements`, `members`, and `items` forward to the root
  view and follow the same contracts as the `value` members below.
- The integral overload excludes `bool` and `char` so `doc[0]` selects the
  positional overload unambiguously. Negative signed values convert to
  `std::size_t` and therefore miss.
- The document owns node, element, member, and text arenas; they allocate
  through the fixed bounded process-wide pool described in
  [design/allocator-contract.md](../../design/allocator-contract.md). Move
  construction transfers ownership to the target; the moved-from document
  becomes a valid empty document (`node_count() == 0`, `root()` invalid) and
  can be reused by assignment or `parse_into`. Handles and views obtained
  before move construction remain valid and follow the transferred storage to
  the target (including `value`, `array_view`, `object_view`, `member_view`,
  and string/key slices) while the target is alive.
- Move assignment transfers ownership from the source: handles and views from
  the source follow the moved storage to the target. Handles and views that
  referred to the target's previous contents are invalidated deterministically:
  `value::valid()` becomes false, `type()` reports `kind::null_value`, checked
  accessors report `type_mismatch`, unchecked accessors return their null/empty
  defaults, and `array_view`/`object_view` report `size() == 0` and iterate no
  elements. Serializing an invalidated value produces `null`. The moved-from
  document retains no storage pointers and is a valid empty document.
- Handles and views retain an internal reference to the immutable published
  storage they refer to. Invalidated handles therefore remain safe to inspect
  (`value::valid()` is false, accessors return their invalid defaults, views
  are empty) even after the owning document is moved from, overwritten, or
  destroyed; they never resurrect old values. Storage and metadata are
  reclaimed when the last document or handle reference is released, with a
  small bounded reuse cache for metadata objects so repeated document churn
  does not grow memory without bound. Retaining a handle does not extend the
  lifetime of caller-owned borrowed parse input: key and string slices into a
  `parse_borrowed` input buffer remain valid only while that buffer is alive.
- `parse_into` and `parse_into_borrowed` reuse `out`'s capacity when no live
  handle or view retains its previous contents; otherwise they retain that
  storage for the existing handles (invalidated as above) and parse into fresh
  storage. In both cases handles obtained after the call refer to the new
  document. The input view passed to `parse_into*` must not reference storage
  owned by `out`; copy such views into independent storage before reusing the
  slot.
- Document storage uses 32-bit offsets; parser, scanner, and on-demand inputs
  larger than `uint32_t` byte offsets are rejected with `error_code::custom`
  and message `"input too large"`.
- `document` is immutable after construction. Concurrent read-only access to
  the same document is safe; handles and views may be copied or queried
  concurrently with move assignment, slot reuse, and document destruction and
  observe either their valid or invalidated state without dangling references.

### `class value`

Copyable, lightweight, non-owning view into a document node. A
default-constructed or failed lookup handle is a null view.

```cpp
class value {
 public:
  value() noexcept = default;

  bool valid() const noexcept;
  bool failed() const noexcept;
  kind type() const noexcept;
  bool is_null() const noexcept;
  bool is_bool() const noexcept;
  bool is_int64() const noexcept;
  bool is_integer() const noexcept; // alias for is_int64()
  bool is_double() const noexcept;
  bool is_number() const noexcept;
  bool is_string() const noexcept;
  bool is_array() const noexcept;
  bool is_object() const noexcept;
  bool is_scalar() const noexcept;
  std::optional<number_type> number_type() const noexcept;
  std::optional<number_type> get_number_type() const noexcept; // alias
  bool is_number_type(number_type expected) const noexcept;
  bool is_negative() const noexcept;

  bool as_bool() const noexcept;
  std::int64_t as_int64() const noexcept;
  double as_double() const noexcept;
  std::string_view as_string() const noexcept;

  result<bool> get_bool() const;
  result<std::int64_t> get_int64() const;
  result<std::int32_t> get_int32() const;
  result<std::int16_t> get_int16() const;
  result<std::int8_t> get_int8() const;
  result<std::uint64_t> get_uint64() const;
  result<std::uint32_t> get_uint32() const;
  result<std::uint16_t> get_uint16() const;
  result<std::uint8_t> get_uint8() const;
  result<double> get_double() const;
  result<std::string_view> get_string() const;
  result<value> get_array() const;
  result<value> get_object() const;

  std::size_t size() const noexcept;
  bool empty() const noexcept;
  bool contains(std::string_view key) const noexcept;
  value operator[](std::string_view key) const noexcept;
  template <std::size_t N>
  value operator[](const char (&key)[N]) const noexcept;
  value operator[](std::size_t index) const noexcept;

  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value operator[](I index) const noexcept;

  std::string_view key_at(std::size_t index) const noexcept;
  std::optional<value> find(std::string_view key) const noexcept;
  array_view elements() const noexcept;
  object_view members() const noexcept;
  object_view items() const noexcept; // alias for members()
};
```

Type checks and parity helpers:

- `valid()` is true for a handle that refers to a stored document node and has
  not been invalidated by move assignment or document slot reuse; handles from
  a move-constructed document follow its storage to the target. Default
  constructed handles and lookups that produce no node (a non-object key
  lookup, an out-of-range index, or the root of a default/moved-from document)
  return false. `failed()` is `!valid()`. A parsed JSON `null` is valid, and a
  missing key on a parsed object resolves to the stored null node, which is
  valid. An invalidated handle behaves like a default handle: `type()` is
  `kind::null_value`, `is_null()` is true, and unchecked accessors return
  null/empty/default values.
- `is_null` through `is_object` test the node kind. `is_integer()` is an
  alias for `is_int64()` and reports `kind::integer`. `is_scalar()` is true for
  null, boolean, number, and string; false for arrays and objects. Default and
  out-of-range handles are null and therefore scalar.
- `number_type()` returns `signed_integer` for `kind::integer`,
  `floating_point` for `kind::floating`, and `nullopt` otherwise.
  `get_number_type()` and `is_number_type()` are convenience aliases.
- `is_negative()`: integer values are negative when stored `< 0`, so integer
  `-0` is stored as 0 and is not negative; floating values use
  `std::signbit(as_double())`, so `-0.0` is negative; non-numbers are false.

Unchecked conversions:

- `as_bool()` returns true only for a boolean node with value true.
- `as_int64()` returns the stored integer, or 0 for other kinds.
- `as_double()` returns the stored floating value (lazily decoded for
  `make_double_range` nodes) or converts a stored integer; other kinds return
  `0.0`.
- `as_string()` returns a view into document text storage, or an empty view for
  other kinds.

Checked accessors:

- `get_bool()`, `get_int64()`, `get_double()`, `get_string()`, signed narrow
  getters `get_int32/16/8`, unsigned getters `get_uint64/32/16/8`, and
  container getters `get_array`/`get_object` return `result<T>` with exact kind
  checks and no implicit coercion. Container getters return the checked
  `engine::value` handle.
- Kind mismatches return `type_mismatch` with an empty path and messages
  `expected boolean`, `expected integer`, `expected unsigned integer`,
  `expected number`, `expected string`, `expected array`, and
  `expected object`. Null values, default-constructed handles, failed lookups,
  and out-of-range handles classify as null and therefore return
  `type_mismatch`.
- `get_int64()` requires `kind::integer`. A floating node remains
  `type_mismatch` even when its value is integral (`1.0`) or represents an
  integer lexeme stored as double. Integer `-0` is stored as 0 and returned as
  `0`.
- `get_int32/16/8` first require `get_int64()` success, then range-check the
  value and return `out_of_range` with message `integer out of range` on
  narrow overflow. They propagate `get_int64()` failures unchanged.
- `get_uint64()` accepts non-negative `kind::integer` values and, for parsed or
  builder raw-range floating nodes, unsigned integer lexemes such as values in
  `(int64_t max, uint64_t max]` that the DOM stores as `kind::floating`.
  Negative integers other than the lexical `-0` (which yields 0) and fractional
  or exponent lexemes return `type_mismatch` with message
  `expected unsigned integer`; integer lexemes above `uint64_t` and narrow
  unsigned overflows return `out_of_range` with message `integer out of range`.
  Floating storage without a raw integer lexeme (for example
  `builder::make_double(42.0)`) is `type_mismatch`.
- `get_uint32/16/8` first require `get_uint64()` success, then range-check the
  value with the same `out_of_range` contract.
- `get_double()` accepts `kind::integer` or `kind::floating`. Integer storage
  converts to double; floating storage is returned directly (including
  `-0.0`, preserving its sign bit). Non-finite low-level values stored through
  `builder::make_double` (infinity or NaN) return `number_out_of_range` with
  message `number out of range`.
- `get_string()` returns `result<std::string_view>` into document text storage;
  the view remains valid while the owning document is alive. Parsed escape
  sequences are already decoded in document storage, and the empty string
  returns a valid empty view.
- `get_array()` and `get_object()` check the node kind and return the same
  handle as `result<value>`; non-matching values return `type_mismatch` with
  `expected array` or `expected object`.
- All failures have offset 0, line 0, column 0, and an empty path. No message
  or path heuristics are applied.
- `reflect::json::get_bool`, `get_int64`, `get_double`, `get_string`,
  `get_array`, and `get_object` are source-compatible wrappers that delegate to
  these accessors; see
  [json/reflect.md](../json/reflect.md#dom-parity-helpers).

Layering and source slices:

- `reflect.engine` does not import `reflect.engine.reflection`, so generic
  `value::get<T>()`, `get_path<T>()`, typed conversion, and `count_elements`
  remain free functions in `reflect.json.reflect`. The `engine::value` and
  `engine::document` members above cover reflection-independent scalar and
  container checks so callers that only import `reflect.engine` can validate
  kinds and numeric ranges without a JSON dependency.
- DOM nodes store decoded scalar values and arena string/key views, not
  per-node source lexeme offsets, so there is no `raw()`/`raw_json()`/
  `get_raw_json_string()` equivalent on `engine::value` or `engine::document`.
  Use `as_string()`/`get_string()` for string content,
  `as_double()`/`get_double()` for numeric values, and the JSON serializer for
  text output. Raw float ranges created by the parser or builder keep their
  token bytes for lazy decoding, which is what allows `get_uint64()` to accept
  unsigned lexemes stored as floating nodes.

Structure:

- `size()` is the array/object element count or the string byte length; scalars
  have size 0.
- `operator[](std::string_view)` and character-array `operator[](key)` look up
  object members; a missing key on an object resolves to the stored null node,
  which is valid, while non-object handles and invalid handles yield an
  invalid handle. Character-array lookups combine length filtering with
  fixed-size or overlapping short-key comparisons and never read past the key.
- `operator[](std::size_t)` reads an array element or an object member by
  position. Missing keys, wrong kinds, and out-of-range indices return a null
  view. For low-level documents that retain duplicate object members, key
  lookup returns the first matching member; parsed documents already resolved
  duplicates according to the parse policy.
- `key_at(index)` returns the object key at a position, or an empty view for
  non-objects/out-of-range indices.
- `find(key)` returns `std::optional<value>` for object keys, `nullopt`
  otherwise. A present key whose value is JSON null returns an engaged
  optional holding a valid null view.
- Key and string views refer into document-owned storage while the document is
  alive, and follow the storage across document moves. Move assignment and
  `parse_into`/`parse_into_borrowed` slot reuse invalidate views into the
  overwritten contents. A `member_view` or view handle keeps its referenced
  document storage alive while the handle exists, so checking an invalidated
  view is safe even after the owning document is destroyed. For borrowed
  parses, raw key and string slices that point into the caller-provided input
  remain subject to the caller buffer lifetime; retaining the view does not
  extend the input buffer lifetime.

Iteration views:

```cpp
struct member_view {
  std::string_view key;
  reflect::engine::value value;
};

class array_view {
 public:
  class iterator {
   public:
    value operator*() const noexcept;
    iterator& operator++() noexcept;
    bool operator==(const iterator&) const noexcept;
    bool operator!=(const iterator&) const noexcept;
  };
  array_view() noexcept = default;
  iterator begin() const noexcept;
  iterator end() const noexcept;
  std::size_t size() const noexcept;
  bool empty() const noexcept;
};

class object_view {
 public:
  class iterator {
   public:
    member_view operator*() const noexcept;
    iterator& operator++() noexcept;
    bool operator==(const iterator&) const noexcept;
    bool operator!=(const iterator&) const noexcept;
  };
  object_view() noexcept = default;
  iterator begin() const noexcept;
  iterator end() const noexcept;
  std::size_t size() const noexcept;
  bool empty() const noexcept;
};
```

- `value::elements()` returns an `array_view` over array elements in ascending
  index order. For arrays, `size()` equals `value::size()`; for non-arrays,
  strings, and invalid or invalidated handles, the view is empty
  (`size() == 0`).
- `value::members()` returns an `object_view` over object members in stored
  order; `value::items()` is an alias. For objects, `size()` equals
  `value::size()`; for non-objects and invalid or invalidated handles, the
  view is empty.
- `member_view` exposes public `key` and `value` members supporting
  structured bindings (`for (auto [key, val] : root.items())`). Low-level
  documents that retain duplicate object members visit every stored member in
  order.
- Dereferencing yields by value: `array_view::iterator` yields `value`,
  `object_view::iterator` yields `member_view`. Iterators compare equal when
  their positions match; `end()` is one past the last element. Views and
  iterators are copyable, non-owning, and depend on the owning document's
  lifetime; yielded handles follow the same validity rules as element lookup
  (parsed documents always yield valid handles, while a low-level builder can
  store an out-of-range node index).
- Iteration is read-only and deterministic; it does not allocate and performs
  no key lookup. Cost per element is O(1).

## `class builder`

Bottom-up document construction. The builder owns an internal `document`;
node indices are 0-based and node 0 is always the initial null node.

```cpp
class builder {
 public:
  builder();
  void adopt(document&& storage);
  document release_document();

  std::uint32_t make_null();
  std::uint32_t make_bool(bool value);
  std::uint32_t make_int64(std::int64_t value);
  std::uint32_t make_double(double value);
  std::uint32_t make_string(std::string_view value);

  struct object_entry {
    std::string_view key;
    std::uint32_t value;
  };

  void reserve(std::size_t nodes, std::size_t text_bytes = 0,
               std::size_t elements = 0, std::size_t members = 0);

  std::uint32_t make_array(std::vector<std::uint32_t> elements);
  std::uint32_t make_array_from(const std::uint32_t* elements,
                                std::size_t count);
  std::uint32_t make_object(std::vector<object_entry> members);
  std::uint32_t make_object_from(const object_entry* members,
                                 std::size_t count);

  document finish(std::uint32_t root_index);
};
```

- `make_*` methods append a node and return its index. Strings and object keys
  are copied into the document text arena; `make_array_from` and
  `make_object_from` treat a null pointer as count 0 and copy the supplied
  entries/elements.
- `adopt(storage)` moves `storage` into the builder, clears its node, element,
  member, and text contents and any borrowed-source state while retaining the
  buffers' capacities, resets the root index to 0, and starts a fresh document
  with null node 0. `storage` is left in a moved-from state.
- `release_document()` moves the in-progress document out without finishing
  it: no final storage-limit validation, null-node insertion, or root fallback
  is applied, and the builder is left in its default empty state. Parser
  fallback paths use it to detach partial state without finalizing it; a
  subsequent `adopt()` on the released document reuses its allocated capacity.
- Builder storage uses 32-bit offsets, lengths, indices, and counts, with
  `std::numeric_limits<std::uint32_t>::max()` as the limit of each node, text,
  element, and member store. Bulk operations validate before mutating and
  throw `std::length_error` with message
  `document nodes|text|elements|members exceed 32-bit storage limit` instead of
  truncating: `reserve` rejects requested capacities above the ceiling;
  `make_array` and `make_array_from` validate the resulting element count;
  `make_object` and `make_object_from` validate the resulting member count and
  total key bytes against the text limit; `make_object_from_ranges` validates
  the resulting member count; `make_array_since` validates its mark and the
  current element count; `make_object_since` validates its mark, the current
  member count, and the current text size; and `finish` validates all four
  final store sizes. Individual append paths do not check every growth on each
  call: `make_null`, `make_bool`, `make_int64`, `make_double`, `make_string`,
  `make_string_range`, `make_double_range`, `append_text`, `bind_source`,
  `bind_source_external`, `push_element`, and `push_member_range` perform no
  storage-limit check, while `push_member` checks only key text growth and not
  member count. Growth past a 32-bit ceiling through those append paths is
  rejected by `finish()` (or by `make_*_since` or container finalization where
  applicable) rather than by the append call itself; callers must keep every
  store within `std::numeric_limits<std::uint32_t>::max()`. Allocation
  failures from underlying storage growth can propagate as `std::bad_alloc`.
  See [design/allocator-contract.md](../../design/allocator-contract.md) for
  the allocation contract, pool limits, failure behavior, and capacity reuse
  rules.
- `reserve` only grows capacity for non-zero capacities larger than current
  capacity.
- `finish(root_index)` validates the final store sizes and moves the document
  out. If no nodes exist, a null node 0 is created. Root indices outside the
  node range fall back to 0. Unreachable nodes are retained. A moved-from
  builder can be reused; the unattached state starts with a fresh null node on
  the next append.
- The builder is not thread-safe; use one builder per thread. A separate
  builder's `finish` result is immutable and safe for concurrent reads.

### Low-level parser support methods

The builder also exports methods used by the JSON parser and differential
tests. They are part of the module interface but are not the stable public
construction surface; callers constructing documents directly should prefer
`make_*`, `reserve`, and `finish`.

```cpp
std::uint32_t make_double_range(std::uint32_t offset, std::uint32_t length);

std::uint32_t bind_source(std::string_view source);
std::uint32_t bind_source_external(std::string_view source);
std::uint32_t make_string_range(std::uint32_t offset, std::uint32_t length);
std::uint32_t append_text(std::string_view text);
std::string_view text_view(std::uint32_t offset,
                           std::uint32_t length) const noexcept;

std::size_t element_mark() const noexcept;
void push_element(std::uint32_t index);
std::uint32_t element_at(std::size_t index) const noexcept;
std::uint32_t make_array_since(std::size_t mark);

std::size_t member_mark() const noexcept;
void push_member(std::string_view key, std::uint32_t value);
void push_member_range(std::uint32_t key_offset, std::uint32_t key_length,
                       std::uint32_t value);
std::uint32_t make_object_since(std::size_t mark);
void truncate_members(std::size_t mark) noexcept;

struct range_entry {
  std::uint32_t key_offset = 0;
  std::uint32_t key_length = 0;
  std::uint32_t value_index = 0;
};
std::uint32_t make_object_from_ranges(const range_entry* entries,
                                      std::size_t count);

std::size_t member_count() const noexcept;
std::string_view member_key(std::size_t index) const noexcept;
bool member_key_equals(std::size_t index, const char* bytes,
                       std::size_t length) const noexcept;
std::size_t find_member_duplicate(std::size_t begin, std::size_t end,
                                  std::uint32_t key_offset,
                                  std::uint32_t key_length) const noexcept;
bool text_range_equals(std::uint32_t left_offset, std::uint32_t left_length,
                       std::uint32_t right_offset,
                       std::uint32_t right_length) const noexcept;
std::uint32_t member_key_offset(std::size_t index) const noexcept;
std::uint32_t member_key_length(std::size_t index) const noexcept;
std::uint32_t member_value_index(std::size_t index) const noexcept;
void set_member_value_index(std::size_t index, std::uint32_t value) noexcept;
```

Semantics and caveats:

- `bind_source` copies source bytes into the text arena and returns the base
  offset; ranges created with `make_string_range`, `make_double_range`, or
  `push_member_range` refer to that arena. `append_text` copies text and
  returns its base offset. Text ranges remain valid while the finished
  document is alive, including across moves.
- `bind_source_external` stores `source` as the document's borrowed source and,
  when `source.size()` is below the 2^31-byte external-offset threshold,
  returns a flagged base offset. Unescaped string, key, and raw-number ranges
  that use that base refer directly to `source`, while escaped or decoded text
  still uses the document text arena. The caller must keep `source` alive and
  unmodified until the document is destroyed. Sources at or above the external
  offset threshold fall back to `bind_source` and are copied into the text
  arena. Views that overlap the builder's own text arena are never stored as
  the borrowed source: they fall back to `bind_source` and return an arena base
  offset so later arena growth cannot dangle them. A document has one external
  source; calling `bind_source_external` again with a different source view
  also falls back to `bind_source`, leaving ranges already bound to the
  previous external source intact. Repeating the identical externally stored
  source view returns the flagged base again.
- `make_double_range` creates a floating node whose `double` is lazily decoded
  from the bound text range on each `as_double()` read. Invalid, non-finite,
  or out-of-bounds ranges read as `0.0`. Negative zero keeps its sign.
- Marks snapshot the current element/member store size. `push_element` and
  `push_member` append directly. `make_array_since(mark)` and
  `make_object_since(mark)` turn entries appended since `mark` into a
  container; `element_at` returns 0 out of range. Callers must not let a nested
  container append to the same store between a mark and its `make_*_since`.
  `truncate_members(mark)` drops entries appended at or after `mark` and
  ignores marks beyond the current member count.
- `member_key`/`member_key_equals` validate bounds; `member_key_equals`
  returns true for an empty key and `length == 0`. `find_member_duplicate`
  searches `[begin, end)` and returns the first matching member index or
  `end`; out-of-range arguments return `end`. `text_range_equals` returns false
  for unmatched lengths or out-of-bounds ranges, and true for equal empty
  lengths. `member_*` accessors return empty/0 no-ops out of range.
  `make_object_from_ranges` copies `range_entry` records into members without
  copying key text.

## Typical usage

```cpp
#include <cstdint>

import reflect;

using namespace reflect;

int main() {
  engine::builder b;
  const auto name = b.make_string("demo");
  const auto count = b.make_int64(3);
  const auto root = b.make_object({{"name", name}, {"count", count}});
  engine::document doc = b.finish(root);

  engine::value value = doc.root();
  if (value.is_object() && value.contains("count")) {
    const std::int64_t n = value["count"].as_int64();
    (void)n;
  }
  for (auto [key, item] : value.items()) {
    (void)key;
    (void)item;
  }

  auto parsed = json::parse(R"({"items":[1,2,3]})");
  if (!parsed) {
    auto text = engine::format_error(R"({"items":[1,2,3]})",
                                     parsed.error());
    (void)text;
  }
}
```
