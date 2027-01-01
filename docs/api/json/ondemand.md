# `reflect.json.ondemand` API reference

Module: `reflect.json.ondemand` (`import reflect.json.ondemand;`). Namespace:
`reflect::json::ondemand`. Experimental project API.

The on-demand reader validates the complete input eagerly through the scanner
and then exposes lazy, tape-backed views without materializing a DOM. Names
follow a simdjson-like accessor style; the API and implementation are project
code.

## Numeric classification

```cpp
enum class number_type : std::uint8_t {
  signed_integer,
  unsigned_integer,
  floating_point,
};
```

- `signed_integer`: integer lexeme in `[-2^63, 2^63 - 1]`.
- `unsigned_integer`: integer lexeme in `[2^63, 2^64 - 1]`.
- `floating_point`: lexeme with a fraction/exponent, or an integer outside both
  64-bit integer ranges (converted through `double`).

Legacy `type()`/`is_int64()`/`is_double()` keep historical behavior: integers
outside `int64_t` are reported as `floating`. `is_integer()` reports
`number_type` of signed or unsigned integer; `is_negative()` checks for a
leading `-` in the lexeme (so `-0` and `-0.0` are negative on this view).

## Parsing entry points

```cpp
engine::result<document> parse(std::string_view input);
engine::result<document> parse(
    std::string_view input,
    const engine::format::parse_options& options);

engine::result<owning_document> parse_owning(std::string input);
engine::result<owning_document> parse_owning(
    std::string input, const engine::format::parse_options& options);

template <class T>
engine::result<T> parse(std::string_view input);
template <class T>
engine::result<T> parse(
    std::string_view input,
    const engine::format::parse_options& options);
```

`document::parse` is also public with the same signatures as `parse`.

- Validation is eager over the complete input with `parse_options` forwarded
  to the scanner (`max_depth` clamped to `hard_max_depth`, `allow_trailing`,
  `validate_utf8`, `duplicates`). Value conversion is lazy.
- Depth: scanner-backed on-demand accepts up to the clamped `4096` limit and
  is not subject to the recursive DOM parser's `1024` cap.
- Input larger than `std::uint32_t` offsets returns `error_code::custom`,
  message `"input too large"`.
- Parse errors inherit scanner diagnostics, byte offsets, and 1-based located
  line/column.
- Numeric policy: on-demand parse accepts the full numeric lexical range.
  `get_double()` and typed floating conversion reject non-finite/overflow
  results with `number_out_of_range`; finite overflow parses to `inf` in
  `as_double()` and is rejected by checked access. Nonzero values that
  underflow to zero convert to signed zero (`-1e-400` preserves the negative
  sign) rather than failing. `as_int64()` returns 0 for non-integers/out of
  range.
- `parse<T>` attempts a success-only direct typed read and falls back to
  parsing a `document` plus typed extraction, preserving canonical errors. It
  `static_assert`s that `T` does not contain `std::string_view` members
  (including inherited/nested members). A compatibility specialization
  `parse<std::string_view>(input, options)` handles a top-level unescaped
  string only: it returns a zero-copy view into the caller input and rejects
  escaped strings with `type_mismatch` (`escaped string cannot be returned as
  string_view`) and non-strings with `expected string`.

### Allocation failures

Escaped string and key decoding may allocate for the decoded buffer and the
per-document decoded cache. Unescaped strings and keys remain zero-copy.

- Non-noexcept result-returning APIs — `value::get_string()`,
  `document::get_string()`, `owning_document::get_string()`, typed
  `get<T>()`, `get(key)`, `get_path<T>()`, `to()`, `document::get*()`, and
  `parse<T>()` — propagate `std::bad_alloc` when decoding or allocating their
  result fails (including tape-control metadata allocation during parse).
  They never report success with an empty or truncated decoded value, and a
  failed decode leaves the decoded cache unchanged.
- Noexcept string accessors (`value::as_string()`,
  `raw_json_string::value()`/`unescape()`, `value::key_at()`) never throw. If
  decoding an escaped string fails to allocate they return an empty view;
  use `get_string()` when allocation failure must be distinguished from an
  empty string.
- Noexcept lookups (`operator[]`, `find*`, `contains`, `object_lookup`
  `find_field*`, and `at`/`at_pointer`) treat an escaped key that cannot be
  decoded as a non-match rather than comparing it as an empty key. They
  return an invalid handle, `nullopt`/`false`, or a deterministic
  `missing_key` error (with the fixed fallback message `missing key` when the
  full key diagnostic cannot be allocated) instead of terminating. The
  noexcept fallback paths catch only `std::bad_alloc` and never attempt a heap
  allocation for fallback messages.
  Dereferencing an `object_view` iterator whose escaped key cannot be decoded
  yields an empty key and an invalid value.
- Non-noexcept pointer queries (`resolve`, `find`, `contains`) and diagnostic
  construction may propagate `std::bad_alloc`; noexcept `value::at` and
  `document::at` return an invalid handle on allocation failure.

## `class document`

Move-only, non-owning view over caller input plus an owned structural tape.

```cpp
class document {
 public:
  document() = default;
  document(document&&) noexcept;
  document& operator=(document&&) noexcept;
  ~document();
  document(const document&) = delete;
  document& operator=(const document&) = delete;

  static engine::result<document> parse(
      std::string_view input,
      const engine::format::parse_options& options = {});

  void rebind_input(std::string_view input) noexcept;
  std::string_view input() const noexcept;
  std::size_t size() const noexcept;   // input byte size
  bool empty() const noexcept;         // input byte size == 0
  bool valid() const noexcept;         // tape has tokens

  value root() const noexcept;
  void rewind() const noexcept; // deterministic no-op; tape is stateless
  value operator[](std::string_view key) const noexcept;
  template <std::size_t N>
  value operator[](const char (&key)[N]) const noexcept;
  value operator[](std::size_t index) const noexcept;
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value operator[](I index) const noexcept;

  value at(std::string_view pointer) const noexcept;
  value at(std::size_t index) const noexcept;
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value at(I index) const noexcept;
  value at_pointer(std::string_view pointer) const noexcept;
  bool contains(std::string_view key) const noexcept;

  engine::kind type() const noexcept;
  std::string_view raw() const noexcept;
  std::string_view raw_json() const noexcept;
  std::string to_debug_string() const;

  std::optional<number_type> number_type() const noexcept;
  std::optional<number_type> get_number_type() const noexcept;
  bool is_number_type(number_type expected) const noexcept;
  bool is_scalar() const noexcept;
  bool is_integer() const noexcept;
  bool is_negative() const noexcept;
  std::size_t count_elements() const noexcept;
  std::size_t current_depth() const noexcept;
  const char* current_location() const noexcept;

  engine::result<raw_json_string> get_raw_json_string() const;
  engine::result<array_view> get_array() const noexcept;
  engine::result<object_view> get_object() const noexcept;

  object_lookup lookup() const noexcept;
  std::optional<value> find_field(std::string_view key) const noexcept;
  std::optional<value> find_field_unordered(
      std::string_view key) const noexcept;
  template <std::size_t N>
  std::optional<value> find_field(const char (&key)[N]) const noexcept;
  template <std::size_t N>
  std::optional<value> find_field_unordered(
      const char (&key)[N]) const noexcept;

  engine::result<std::string_view> get_string() const;
  engine::result<std::int64_t> get_int64() const;
  engine::result<std::int32_t> get_int32() const;
  engine::result<std::int16_t> get_int16() const;
  engine::result<std::int8_t> get_int8() const;
  engine::result<std::uint64_t> get_uint64() const;
  engine::result<std::uint32_t> get_uint32() const;
  engine::result<std::uint16_t> get_uint16() const;
  engine::result<std::uint8_t> get_uint8() const;
  engine::result<double> get_double() const;
  engine::result<bool> get_bool() const;

  template <class T>
  engine::result<T> get() const;
  template <class T>
  engine::result<T> get(std::string_view key) const;
  template <class T, std::size_t N>
  engine::result<T> get(const char (&key)[N]) const;
  template <class T>
  engine::result<T> get_path(std::string_view pointer) const;
  template <class T>
  engine::result<T> to() const;

  engine::format::duplicate_keys duplicate_policy() const noexcept;
  const scanner::structural_index& index() const noexcept;
  std::size_t token_count() const noexcept;
};
```

Document semantics:

- `document()` is invalid (`valid() == false`, `token_count() == 0`); `root()`
  returns an invalid value. `document::parse` returns a valid document for any
  successfully validated JSON text (including `null`).
- Move construction transfers the storage and shared tape control to the
  target; the moved-from document becomes invalid/empty (`valid() == false`,
  `token_count() == 0`, `root()` invalid) and may be reused by move assignment.
  Handles and views obtained before the move (`value`, `raw_json_string`,
  `array_view`, `object_view`, their iterators, and `object_lookup`) follow the
  transferred storage to the target and stay valid while the target is alive.
- Move assignment transfers storage and control from the source: source
  handles follow the moved storage to the target, while handles that referred
  to the target's previous contents are invalidated deterministically. An
  invalidated handle behaves like an invalid/default handle:
  `value::valid()` and `value::failed()` report false/true, `type()` reports
  `kind::null_value`, `is_null()` remains false, `offset()` is 0, `source()`
  and `raw()` are empty, `current_location()` is `nullptr`, `size()` is 0,
  `empty()` is true, and unchecked accessors return their null/empty/default
  values; checked getters return `type_mismatch` with offset 0. An invalidated
  `raw_json_string` reports invalid and empty views; an invalidated
  `array_view`/`object_view` reports `size() == 0`, `empty() == true`, and
  empty `begin() == end()` ranges; an invalidated iterator dereferences to an
  invalid value or empty member view; an invalidated `object_lookup` reports
  invalid, size 0, position 0, `at_end() == true`, and `find_field*` returns
  `type_mismatch`/`expected object` with offset 0. Self move assignment leaves
  the document and its handles unchanged.
- Handles carry a generation-tagged reference to shared tape-control metadata.
  Invalidated or stale handles remain safe to inspect after the owning
  document is moved from, overwritten, or destroyed; they never resurrect old
  values, including after the control slot is reused by a later document.
  Destroying the document returns its control slot to the bounded pool, and
  retaining a handle does not extend the lifetime of caller-owned borrowed
  input: raw and unescaped string views still require the input buffer to
  remain alive.
- `input()` is the borrowed view; `size()`/`empty()` report its byte size.
  `rebind_input(new_input)` replaces the borrowed view after backing storage
  moves; offsets in the tape are preserved, so the new input must have the same
  layout/content as the original.
- Root accessors (`type`, `raw`/`raw_json`, parity helpers, scalar getters,
  container/raw-string getters, `find_field*`, `get*`) delegate to `root()`.
  Character-array `operator[]`/`get` treat `key[N]` as a `N-1` byte key; `N ==
  1` is the empty key.
- `current_depth()` returns root depth 0; `current_location()` returns a
  pointer to the root token's first byte or `nullptr` when invalid.
- `find_field` and `find_field_unordered` are order-insensitive aliases of
  `root().find()`; results are identical to a full object scan and honor the
  document's duplicate policy (`first_wins` returns the first match,
  `last_wins` returns the last; `reject` fails at parse time). Per-document
  lookup caches may be populated lazily; population is synchronized, so
  concurrent read-only access is safe.
  Object iteration still visits duplicate members in source order.
- `lookup()` returns a stateful `object_lookup` cursor over the root object
  (invalid when the root is not an object); it is a convenience alias for
  `root().lookup()`.
- `duplicate_policy()` returns the policy stored from parse options.
- `index()` exposes the immutable scanner tape; `token_count()` is its size.

## `class value`

Copyable lazy handle.

```cpp
class value {
 public:
  value() noexcept = default;
  value(const document* doc, std::uint32_t token_index) noexcept;
  value(const document* doc, const scanner::token* token) noexcept;

  bool valid() const noexcept;
  bool failed() const noexcept;
  std::size_t offset() const noexcept;
  std::string_view source() const noexcept;
  const char* current_location() const noexcept;

  engine::kind type() const noexcept;
  bool is_null() const noexcept;
  bool is_bool() const noexcept;
  bool is_int64() const noexcept;
  bool is_double() const noexcept;
  bool is_number() const noexcept;
  bool is_string() const noexcept;
  bool is_array() const noexcept;
  bool is_object() const noexcept;
  bool is_scalar() const noexcept;
  std::optional<number_type> number_type() const noexcept;
  std::optional<number_type> get_number_type() const noexcept;
  bool is_number_type(number_type expected) const noexcept;
  bool is_integer() const noexcept;
  bool is_negative() const noexcept;
  std::size_t current_depth() const noexcept;

  bool as_bool() const noexcept;
  std::int64_t as_int64() const noexcept;
  double as_double() const noexcept;
  std::string_view as_string() const noexcept;
  array_view as_array() const noexcept;
  object_view as_object() const noexcept;

  engine::result<std::string_view> get_string() const;
  engine::result<std::int64_t> get_int64() const;
  engine::result<std::int32_t> get_int32() const;
  engine::result<std::int16_t> get_int16() const;
  engine::result<std::int8_t> get_int8() const;
  engine::result<std::uint64_t> get_uint64() const;
  engine::result<std::uint32_t> get_uint32() const;
  engine::result<std::uint16_t> get_uint16() const;
  engine::result<std::uint8_t> get_uint8() const;
  engine::result<double> get_double() const;
  engine::result<bool> get_bool() const;
  engine::result<raw_json_string> get_raw_json_string() const;
  engine::result<array_view> get_array() const noexcept;
  engine::result<object_view> get_object() const noexcept;

  std::string_view raw() const noexcept;
  std::string_view raw_json() const noexcept;
  std::string_view raw_string() const noexcept;
  std::string_view raw_json_token() const noexcept;
  std::string to_debug_string() const;

  std::size_t size() const noexcept;
  std::size_t count_elements() const noexcept;
  bool empty() const noexcept;
  bool contains(std::string_view key) const noexcept;

  value operator[](std::string_view key) const noexcept;
  template <std::size_t N>
  value operator[](const char (&key)[N]) const noexcept;
  value operator[](std::size_t element_index) const noexcept;
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value operator[](I element_index) const noexcept;
  value at(std::string_view pointer) const noexcept;
  value at(std::size_t index) const noexcept;
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value at(I index) const noexcept;
  value at_pointer(std::string_view pointer) const noexcept;
  std::string_view key_at(std::size_t member_index) const noexcept;
  std::optional<value> find(std::string_view key) const noexcept;
  std::optional<value> find_field(std::string_view key) const noexcept;
  std::optional<value> find_field_unordered(
      std::string_view key) const noexcept;
  template <std::size_t N>
  std::optional<value> find_field(const char (&key)[N]) const noexcept;
  template <std::size_t N>
  std::optional<value> find_field_unordered(
      const char (&key)[N]) const noexcept;
  object_lookup lookup() const noexcept;
  void reset() noexcept; // documented no-op; handles are immutable

  array_view elements() const noexcept;
  object_view members() const noexcept;
  object_view items() const noexcept;

  template <class T>
  engine::result<T> get() const;
  template <class T>
  engine::result<T> get(std::string_view key) const;
  template <class T, std::size_t N>
  engine::result<T> get(const char (&key)[N]) const;
  template <class T>
  engine::result<T> get_path(std::string_view pointer) const;
  template <class T>
  engine::result<T> to() const;
};
```

Value semantics:

- Invalid handles (including handles invalidated by document move assignment
  or owner destruction): `valid()` false, `failed()` true, `type()` reports
  `kind::null_value` for historical compatibility, `is_null()` false,
  `is_scalar()` false, `raw()`/`as_string()` empty, `offset()` 0,
  `source()` empty, `current_location()` `nullptr`, `size()` 0, `empty()`
  true, `current_depth()` 0, subscripts stay invalid. Checked getters return
  `type_mismatch` (`expected ...`) with offset 0 (or the source input if
  available) and located line/column.
- Explicit JSON `null`: `is_null()` true and `is_scalar()` true.
- `offset()` is the token start byte in the document source; `source()` is
  the full input view; `current_location()` points to `source().data() +
  offset()` for valid handles.
- `type()` classifies numbers by `parse_i64_fast`: lexemes that fit `int64_t`
  are `integer`, all other numbers are `floating`; non-numbers map to their
  token kind. `number_type()` provides the exact signed/unsigned/floating
  classification described above.
- `as_bool()` returns true only for the `true` token. `as_int64()` parses
  `int64_t` values and returns 0 for other numbers/invalid. `as_double()`
  parses floating lexemes and returns 0.0 for non-numbers/invalid (overflow
  lexemes can yield non-finite values; use checked `get_double()`).
  `as_string()` returns decoded string content (escaped strings use the
  document's decoded cache) or empty for non-strings. On allocation failure
  it returns empty without throwing; `get_string()` propagates
  `std::bad_alloc` instead.
- `current_depth()` is the nesting depth relative to the document root (root
  is 0), computed from the compact tape by skipping complete sibling subtrees:
  cost is O(ancestors plus preceding siblings), not a full token scan.
- `raw()` / `raw_json` / `raw_json_token` return the full token slice from the
  input (whitespace outside tokens is not included). `raw_string()` returns
  the bytes between quotes with escapes intact, or empty for non-strings.
- `to_debug_string()`: `<invalid>` for failed handles, raw literal text for
  scalars and strings, `<array count=N>` / `<object count=N>` for containers.
- `size()`/`count_elements()`: container arity (element or member count), 0
  for scalars including strings. `empty()` is `size() == 0`.
- `key_at(index)` returns the decoded key for object member position, or empty
  for non-objects/out of range. If an escaped key cannot be decoded due to
  allocation failure it returns empty without throwing.
- `find`/`find_field`/`find_field_unordered` are stateless, order-insensitive
  aliases honoring the document duplicate policy with results identical to a
  full scan. `operator[](key)` uses the same policy-aware lookup. Lookup
  indices are built lazily only for objects with at least eight members;
  smaller objects use a direct tape scan. Positional indexing
  (`operator[](index)`, `document::at`, `array_view::at`, `key_at`) lazily
  caches child token positions in bounded per-document slots with seqlock
  publication and inline storage for the first sixteen cached children. Root
  array positions use a dedicated cache slot, and nested containers use
  deterministic preferred slots, so repeated indexed access and rewinds read
  cached positions without acquiring the cache lock. Cache entries hold only
  token indices and hashes, and every probe rechecks key bytes and the
  duplicate policy, so results and offsets match sequential traversal. Lazily
  populated lookup and positional caches are synchronized for concurrent
  read-only access. Missing keys, wrong kinds, and out-of-range indices return
  invalid handles.
- `lookup()` returns a stateful ordered/unordered `object_lookup` cursor over
  the object; see `class object_lookup`. The cursor methods are distinct from
  the stateless aliases above: they return checked results, never rescan
  consumed members in ordered mode, and expose source-order streaming
  duplicate semantics.
- Character-array subscripts treat `N-1` bytes as the key; `N == 1` is the
  empty key. Integral subscripts exclude `bool`/`char`; negative signed values
  convert to `size_t` and miss.
- `elements()` returns an `array_view`; `members()`/`items()` return an
  `object_view`. Default/invalid input yields an empty view.
- `at(pointer)`/`at_pointer(pointer)` perform pointer lookup; errors return an
  invalid handle. If pointer decoding or diagnostic construction fails to
  allocate, the noexcept accessor also returns an invalid handle instead of
  terminating. `get_path<T>` returns diagnostics located against the input.

## JSON Pointer queries

```cpp
engine::result<value> resolve(const value& root, std::string_view pointer);
engine::result<value> resolve(const document& doc, std::string_view pointer);
engine::result<value> resolve(const owning_document& doc,
                              std::string_view pointer);

std::optional<value> find(const value& root, std::string_view pointer);
std::optional<value> find(const document& doc, std::string_view pointer);
std::optional<value> find(const owning_document& doc,
                          std::string_view pointer);

bool contains(const value& root, std::string_view pointer);
bool contains(const document& doc, std::string_view pointer);
bool contains(const owning_document& doc, std::string_view pointer);
```

- `resolve` traverses the structural tape without materializing a DOM. The
  module imports `reflect.json.pointer` and shares its RFC 6901 token
  validation and decoding walker, so syntax order, escape handling, and array
  index grammar match the DOM pointer helpers.
- Error diagnostics match `reflect.json.pointer::resolve` exactly: the same
  `invalid_pointer`, `missing_key`, `out_of_range`, and `type_mismatch` codes
  and messages, the raw pointer bytes in `path` (including embedded NUL), and
  `offset = line = column = 0`. Invalid root handles report `missing_key`
  with message `invalid root value` before pointer syntax is checked.
- `find` returns the resolved `value` handle or `std::nullopt`; a JSON `null`
  target is a valid engaged handle. `contains` is true exactly when `resolve`
  succeeds. Noexcept lookup and `at` paths treat an escaped member key whose
  decode allocation fails as a miss rather than matching the empty key.
- Object keys are matched using the document's duplicate-key policy; array
  tokens must be `0` or a nonzero digit followed by digits. Scalar roots are
  reachable only with `""`; any nonempty pointer reports
  `pointer step into scalar value` after syntax validation.
- Existing `at`/`at_pointer`/`get_path` keep their located diagnostics.

## `class raw_json_string`

```cpp
class raw_json_string {
 public:
  raw_json_string() noexcept = default;

  bool valid() const noexcept;
  bool is_escaped() const noexcept;
  bool empty() const noexcept;
  std::size_t size() const noexcept;

  std::string_view raw() const noexcept;   // bytes between quotes, escapes intact
  std::string_view value() const noexcept; // decoded UTF-8 content
  std::string_view unescape() const noexcept; // alias of value()

  bool operator==(std::string_view other) const noexcept;
};
```

- Obtained from `get_raw_json_string()` on a string value; default handle is
  invalid. `empty()`/`size()` refer to decoded content. `raw()` points into the
  caller input; `value()` points into input for unescaped strings or into the
  document's decoded cache for escaped strings. Handles follow moved document
  storage and become invalid/empty deterministically when their storage is
  overwritten or the owning document is destroyed; previously obtained
  `std::string_view` values still require the document and input to remain
  alive. `value()` returns empty without throwing if an escaped string cannot
  be decoded due to allocation failure.

## Views

```cpp
struct member_view {
  std::string_view key;
  reflect::json::ondemand::value value;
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
  std::size_t count_elements() const noexcept;
  bool empty() const noexcept;
  value at(std::size_t element_index) const noexcept;
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value at(I element_index) const noexcept;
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
  std::size_t count_elements() const noexcept;
  bool empty() const noexcept;
};
```

- `array_view` iterates elements as `value` copies; `object_view` iterates
  members as `member_view` (supports structured bindings:
  `for (auto [key, val] : root.items())`).
- Views are copyable and retain the shared tape-control reference rather than
  a raw document address. They follow moved document storage (including across
  `owning_document` moves) while the target is alive; views invalidated by
  move assignment or owner destruction report size 0, empty ranges
  (`begin() == end()`), and invalid dereference results. Iterating a document
  with duplicate members visits them in source order.

## `class object_lookup`

Stateful lookup cursor over one validated on-demand object.

```cpp
class object_lookup {
 public:
  object_lookup() noexcept = default;
  explicit object_lookup(const value& object) noexcept;

  bool valid() const noexcept;
  bool is_object() const noexcept;
  std::size_t size() const noexcept;
  std::size_t count_elements() const noexcept;
  bool empty() const noexcept;
  std::size_t position() const noexcept;
  bool at_end() const noexcept;

  void rewind() noexcept;
  void reset() noexcept;

  engine::result<value> find_field(std::string_view key) noexcept;
  engine::result<value> find_field_unordered(
      std::string_view key) noexcept;
  template <std::size_t N>
  engine::result<value> find_field(const char (&key)[N]) noexcept;
  template <std::size_t N>
  engine::result<value> find_field_unordered(
      const char (&key)[N]) noexcept;
};
```

Semantics:

- Constructed from a `value` object (or via `value::lookup()`,
  `document::lookup()`, `owning_document::lookup()`). Copies are independent
  cursors over the same immutable document and retain the shared tape control.
  Moving the owning document transfers storage and the cursor follows to the
  new owner; overwriting the destination's previous document or destroying the
  owner invalidates the cursor deterministically (`valid()` false, `size()` 0,
  `position()` 0, `at_end()` true, `find_field*` returns
  `type_mismatch`/`expected object` with offset 0), matching other borrowed
  handles.
- The cursor starts before member index `0`; `size()` is the object member
  count (`0` for a non-object or invalid handle), `position()` is the member
  index of the next unread member in `[0, size()]`, and `at_end()` is
  `position() == size()`. `rewind()` (alias `reset()`) resets `position()` to
  `0` without scanning.
- `find_field(key)` is the ordered lookup path. It scans forward from the
  current cursor only, skipping every examined member (and complete nested
  value subtrees) without ever revisiting them, and returns the first member
  whose decoded key bytes equal `key`. On a hit, the cursor moves past the
  matched member. On a miss, or when the key occurred before the cursor, the
  cursor moves to the end and the call returns `missing_key`. Ordered lookups
  therefore cost time proportional to the unscanned suffix, not the full
  object.
- `find_field_unordered(key)` scans the remaining suffix first, using the
  same first-match rule. Only when the suffix has no match does it rewind to
  member `0` and scan the consumed prefix up to the saved cursor, advancing
  past the match when found (the cursor may therefore move backwards on a
  prefix hit). If neither scan matches, the cursor stays at the end and the
  call returns `missing_key`. A suffix hit never rescans earlier members.
- Key matching compares decoded bytes exactly. Unescaped keys are compared
  directly against the input slice (SWAR/fixed-width comparisons for literal
  keys); escaped keys (`\uXXXX`, `\n`, `\/`, etc.) are decoded first, so a
  lookup for `"a/b"` matches a member written `"a\/b"` while a lookup for the
  literal text `"a\\/b"` does not. UTF-8 key bytes and embedded NUL bytes
  participate in exact byte comparison. Character-array overloads treat
  `key[N]` as `N - 1` bytes and support the empty key (`N == 1`).
- Duplicate members are streamed in source order: ordered lookups return the
  next matching member at or after the cursor, so repeated lookups observe
  successive duplicates, and unordered lookups return the first match in
  scan order (remaining suffix before rewound prefix). The document's
  `first_wins`/`last_wins` duplicate policy continues to govern the stateless
  `find`/`find_field`/`operator[]` paths; `reject` still fails at parse time.
  Every cursor result also matches a sequential scan of the same member range.
- Empty-key lookups match members whose decoded key is empty. Lookup never
  allocates for matching except decoding escaped keys into the document's
  stable decoded cache; miss errors allocate only the diagnostic message.
  If an escaped key cannot be decoded because allocation fails, the key does
  not match; the noexcept cursor returns a deterministic `missing_key` error
  instead of terminating or matching the empty key. If the missing-key
  diagnostic allocation fails, the noexcept cursor returns the same
  `type_mismatch`/`missing_key` error code, offset, and located line/column
  with the allocation-free fallback message (`expected object` or
  `missing key`) and empty `path` instead of terminating.
- Deterministic errors use the object token as the location (offset 0 and no
  document source for an invalid handle):

| Failure | `code` | `message` |
| --- | --- | --- |
| Non-object, invalid, or default-constructed lookup | `type_mismatch` | `expected object` |
| Key absent from the scanned range, or already consumed in ordered mode | `missing_key` | `missing key '<key>'` |

  Errors include located 1-based line/column from the owning document and an
  empty `path`. Error returns leave the cursor unchanged for non-object
  handles; misses on a valid object leave the cursor at the end. The noexcept
  cursor fallback handles only `std::bad_alloc`; when it prevents building the
  full `missing key '<key>'` diagnostic, the cursor reports `missing_key` with
  the deterministic fallback message `missing key`, while `type_mismatch`
  keeps `expected object`. Fallback messages are short fixed literals copied
  only into existing inline string capacity (or left empty when that capacity
  is insufficient), so fallback paths never attempt a heap allocation. Code,
  offset, line/column, and empty path are preserved in both fallbacks.

## `class owning_document`

Move-only document that owns its input string.

```cpp
class owning_document {
 public:
  owning_document() = default;
  owning_document(const owning_document&) = delete;
  owning_document& operator=(const owning_document&) = delete;
  owning_document(owning_document&&) noexcept;
  owning_document& operator=(owning_document&&) noexcept;

  std::string_view input() const noexcept;
  std::size_t size() const noexcept;
  bool empty() const noexcept;
  bool valid() const noexcept;
  value root() const noexcept;
  void rewind() const noexcept;
  value operator[](std::string_view key) const noexcept;
  template <std::size_t N>
  value operator[](const char (&key)[N]) const noexcept;
  value operator[](std::size_t index) const noexcept;
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value operator[](I index) const noexcept;
  value at(std::string_view pointer) const noexcept;
  value at(std::size_t index) const noexcept;
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value at(I index) const noexcept;
  value at_pointer(std::string_view pointer) const noexcept;
  bool contains(std::string_view key) const noexcept;
  std::optional<value> find_field(std::string_view key) const noexcept;
  std::optional<value> find_field_unordered(
      std::string_view key) const noexcept;
  template <std::size_t N>
  std::optional<value> find_field(const char (&key)[N]) const noexcept;
  template <std::size_t N>
  std::optional<value> find_field_unordered(
      const char (&key)[N]) const noexcept;
  object_lookup lookup() const noexcept;
  engine::kind type() const noexcept;
  std::string_view raw() const noexcept;
  std::string_view raw_json() const noexcept;
  std::string to_debug_string() const;
  std::optional<number_type> number_type() const noexcept;
  std::optional<number_type> get_number_type() const noexcept;
  bool is_number_type(number_type expected) const noexcept;
  bool is_scalar() const noexcept;
  bool is_integer() const noexcept;
  bool is_negative() const noexcept;
  std::size_t count_elements() const noexcept;
  std::size_t current_depth() const noexcept;
  const char* current_location() const noexcept;
  engine::format::duplicate_keys duplicate_policy() const noexcept;
  const scanner::structural_index& index() const noexcept;
  std::size_t token_count() const noexcept;

  engine::result<std::string_view> get_string() const;
  engine::result<std::int64_t> get_int64() const;
  engine::result<std::int32_t> get_int32() const;
  engine::result<std::int16_t> get_int16() const;
  engine::result<std::int8_t> get_int8() const;
  engine::result<std::uint64_t> get_uint64() const;
  engine::result<std::uint32_t> get_uint32() const;
  engine::result<std::uint16_t> get_uint16() const;
  engine::result<std::uint8_t> get_uint8() const;
  engine::result<double> get_double() const;
  engine::result<bool> get_bool() const;
  engine::result<raw_json_string> get_raw_json_string() const;
  engine::result<array_view> get_array() const noexcept;
  engine::result<object_view> get_object() const noexcept;

  template <class T>
  engine::result<T> get() const;
  template <class T>
  engine::result<T> get(std::string_view key) const;
  template <class T, std::size_t N>
  engine::result<T> get(const char (&key)[N]) const;
  template <class T>
  engine::result<T> get_path(std::string_view pointer) const;
  template <class T>
  engine::result<T> to() const;

  const document& as_document() const noexcept;
  document& as_document() noexcept;
};
```

- `input()`, `size()`, and `empty()` refer to the owned input string. All other
  methods mirror `document` root accessors and checked getters, including
  `valid()`, `token_count()`, `duplicate_policy()`, `index()`, and the
  character-array `find_field`/`find_field_unordered` overloads (which treat
  `key[N]` as an `N-1` byte key, so `""` is the empty key).
- `owning_document` is created by `parse_owning` (or default constructed).
  Moves transfer ownership, rebind the internal document to the moved string,
  and update handle owners to the destination document. Handles obtained
  before a move follow the destination document and input, including short
  string inline-storage relocation; overwritten target handles are invalidated
  deterministically as for `document`. Previously returned `std::string_view`
  values are not rewritten and must be reacquired after moving the owning
  document because the internal string move may relocate inline storage.

## Checked scalar accessor error contract

Errors use the failing value's token offset, are located with 1-based
line/column against the document source, and have an empty path unless prefixed
by `get<T>(key)` / `get_path<T>`.

| Accessor | Failure | `code` | `message` |
| --- | --- | --- | --- |
| `get_string` | non-string | `type_mismatch` | `expected string` |
| `get_bool` | non-boolean | `type_mismatch` | `expected boolean` |
| `get_int64` | non-number | `type_mismatch` | `expected integer` |
| `get_int64` | fraction/exponent | `type_mismatch` | `expected integer` |
| `get_int64` | integer outside `int64_t` | `out_of_range` | `integer out of range` |
| `get_int32/16/8` | narrow overflow | `out_of_range` | `integer out of range` |
| `get_double` | non-number | `type_mismatch` | `expected number` |
| `get_double` | non-finite/overflow | `number_out_of_range` | `number out of range` |
| `get_uint64` | non-number, nonzero negative, fraction, exponent | `type_mismatch` | `expected unsigned integer` |
| `get_uint64` | outside `uint64_t` | `out_of_range` | `integer out of range` |
| `get_uint32/16/8` | narrow overflow | `out_of_range` | `integer out of range` |
| `get_raw_json_string` | non-string | `type_mismatch` | `expected string` |
| `get_array` | non-array | `type_mismatch` | `expected array` |
| `get_object` | non-object | `type_mismatch` | `expected object` |

- Signed narrow getters first require `get_int64` success, then range check.
- Unsigned narrow getters first require `get_uint64` success, then range check.
- `get_int32/16/8`, `get_uint32/16/8`, `get_double`, `get_bool`, etc. are also
  available on `document` and `owning_document` root access.
- `get<T>()` / `to<T>()` are aliases; `to<T>()` returns `get<T>()`.
- `get<T>(key)`:
  - Non-object: `type_mismatch`, `expected object`, path `"/" + escaped_key`,
    located at the root token.
  - Missing key: `missing_key`, `missing key '<key>'`,
    path `"/" + escaped_key`, located at the root token.
  - Conversion failure: path prefixed with `"/" + escaped_key` (with `~0`/`~1`
    escaping for the key), offset/location of the failing token.
- `get_path<T>(pointer)` resolves the pointer and converts; conversion error
  path is `pointer + nested_path`. Pointer lookup errors use `invalid_pointer`,
  `missing_key`, `out_of_range`, or `type_mismatch` with `path = pointer`.
  An invalid root handle fails before pointer syntax and the empty-pointer root
  shortcut with `missing_key`, message `invalid root value`, matching DOM
  checked pointer lookup. Pointer syntax is validated before traversal
  (escapes, leading `/`, array indices without leading zeros), matching the DOM
  pointer helpers. Errors are located against the document source at the
  relevant value token (or root for pointer/root errors); `at()`/`at_pointer()`
  return invalid handles instead.

## Typed conversion

`get<T>()`, `get<T>(key)`, `get_path<T>(pointer)`, and `parse<T>` support the
same value categories as engine reflection:

- `bool`, signed/unsigned integrals with range checks, floating point,
  `std::string`, `std::string_view` (live handles return a view into the
  document's decoded/input storage), `std::optional`, `std::vector`,
  `std::array`, `std::pair`, `std::tuple`, string-keyed
  `std::map`/`std::unordered_map`, enums with `reflect_enum` or underlying
  integer, and `reflect_fields` structs, with optional listed bases via
  `reflect_bases`.
- Fixed-size sequences require an exact array length (`type_mismatch`,
  `array size mismatch: expected N`). Missing fields are `missing_field`;
  unknown object keys are ignored. Conversion errors use `type_mismatch`,
  `out_of_range`, `number_out_of_range`, `missing_field`, `duplicate_key`
  (runtime duplicate reflected field names), and `custom` where applicable,
  with paths assembled from keys and indices.
- Enum with `reflect_enum` accepts only listed string names; non-string is
  `expected enum name`, unknown name is `unknown enum value '<x>'`, both
  `type_mismatch`.
- Duplicate object keys follow the document's duplicate policy consistently
  for `get<T>`, map conversion, and `parse<T>`: `first_wins` keeps the first
  matching value, `last_wins` uses the last matching value (skipping invalid
  earlier duplicates for typed map conversion), and `reject` fails parsing.
- Integral typed conversion and checked unsigned getters (`get_uint64`,
  `get_uint32/16/8`) accept the lexical token `-0` as zero for unsigned
  targets. Any other negative integer fails: checked getters report
  `type_mismatch` with message `expected unsigned integer`, while typed
  conversion reports `out_of_range` with `integer out of range`. `-0.0` and
  other fraction/exponent lexemes are not integer tokens and are rejected for
  unsigned extraction.
- Floating typed conversion rejects non-finite results and non-finite narrowing
  with `number_out_of_range`, `number out of range`; on-demand underflow to
  zero is accepted as signed zero.

## Ownership, lifetime, reuse, and threading

- `document` borrows `input` and owns its tape plus shared tape-control
  metadata. Keep the input alive and unmoved for the document's lifetime; call
  `rebind_input` only after relocating storage with identical layout. Values,
  views, keys, and decoded string views remain valid while the document is
  alive; handles follow moved document storage and safely become invalid after
  the storage is overwritten or the document is destroyed.
- Unescaped strings and keys are zero-copy views into the input. Escaped
  strings are decoded once into a per-document cache of uniquely owned entries
  kept at stable addresses and indexed by an open-addressing table; handles
  follow moved storage, and views remain valid until their storage is
  overwritten or the document is destroyed.
- `owning_document` owns its input string; default-constructed owning
  documents are invalid/empty.
- `document` and `owning_document` are move-only; `value`, `raw_json_string`,
  `array_view`, `object_view`, their iterators, and `object_lookup` are
  copyable handles that refer to the shared tape-control slot. A moved-from
  `document` is invalid until rebound/assigned. Document move construction and
  assignment preserve source handles on the transferred storage and
  deterministically invalidate handles of overwritten target storage as
  described under `class document`.
- Concurrent read-only access to the same immutable document is safe. Lazy
  per-document cache population (escaped-string decoding, object key lookup,
  and positional indexing) is synchronized internally, so a shared `const`
  document may be read from multiple threads without pre-warming or external
  locking. Handles may be copied or inspected concurrently for read-only
  access; moving or destroying a document, or mutating/rebinding its input,
  requires exclusive access as before. Independent documents and parses are
  thread-safe.
- `parse<T>` and `get<T>` have no shared mutable state apart from thread-safe
  function-local enum/metadata caches and the synchronized per-document caches
  described above.

## Module ABI and class layout

`reflect.json.ondemand` exports C++26 module types, not a stable binary ABI.
Under the project [module ABI and layout policy](../../architecture.md#module-abi-and-layout-policy),
the size, alignment, and member offsets of exported classes are implementation
details of the exact source, compiler, standard library, and build
configuration. They may change between releases and are not part of any
compatibility freeze:

- `document` owns the structural tape, shared tape-control metadata, and
  mutable lookup/position caches; changing cache capacity, synchronization
  strategy, or control metadata changes its layout. The positional-cache
  update (PR #311) changed its inline cache from 8 to 16 seqlock-published
  atomic slots and removed `position_cache_next_`; the shared move-control
  update added private control state and non-trivial move/destruction
  responsibilities; the handle-lifetime optimization replaced the retained
  control pointer with a packed slot-index/generation identifier.
- `owning_document` embeds `document`, so it inherits every `document` layout
  change.
- `array_view` holds a shared-control handle reference and pointers into the
  document and its tape; adding internal positional-cache state such as the
  private `array_token_` member changes its layout.
- `value`, `raw_json_string`, `array_view`, `object_view`, their iterators,
  and `object_lookup` are handle/cursor types whose layouts (including shared
  control reference state) are likewise not ABI-stable.

Consumers must rebuild all module interface units (BMIs) and object files that
use these types whenever Reflect, the compiler, the standard library, or the
build configuration changes. Do not mix prebuilt BMIs or objects from different
Reflect revisions. No module ABI version is currently defined.

Exact sizes and alignments are intentionally not recorded here because they are
not contract and change with internal implementation choices; for example,
positional-cache or error-location cache additions change `document` and every
type that embeds it. Consumers should never treat an observed `sizeof` or
`alignof` value as a compatibility promise.

## Usage

```cpp
#include <string>
#include <string_view>

import reflect;

int main() {
  const std::string input = R"({"id":7,"name":"demo","tags":["a","b"]})";
  auto parsed = reflect::json::ondemand::parse(input);
  if (!parsed) {
    return 1;
  }
  const reflect::json::ondemand::document& doc = *parsed;
  auto id = doc.root()["id"].get_int64();
  auto name = doc.root().get<std::string>("name");
  auto missing = doc.root().at("/nope"); // invalid handle
  (void)id; (void)name; (void)missing;
}
```
