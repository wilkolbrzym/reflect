# `reflect.json.builder` API reference

Module: `reflect.json.builder` (`import reflect.json.builder;`). Namespace:
`reflect::json`. Experimental project API.

Fluent JSON construction. Values are emitted directly into `engine::builder`
document storage while open-container frames and temporary entry, element, and
key-byte buffers track pending state. The underlying DOM storage allocation
contract, pool limits, and failure semantics are documented in
[design/allocator-contract.md](../../design/allocator-contract.md).

Structural/scalar misuse and conversion failures in `value<T>` or embedded DOM
values latch a sticky error. The builder emits directly into `engine::builder`
document storage and shares its 32-bit node, text, element, and member storage
limits; allocation and storage-limit failures during construction, container
close, `build()`, and value conversion are caught and latched as sticky custom
errors with the allocation-free messages `out of memory` and `storage limit
exceeded` instead of propagating. `str()` returns an error without consuming
the staged value when compilation or serialization hits those failures, and
serializer option validation still throws `std::invalid_argument` for an
oversized pretty indent.

## `builder_options`

```cpp
struct builder_options {
  engine::format::duplicate_keys duplicates =
      engine::format::duplicate_keys::reject;
  std::size_t max_depth = 512;
};
```

- `duplicates`: default is `reject` (unlike `parse_options`, whose default is
  `last_wins`). `first_wins` keeps the first value and drops later duplicate
  values; discarded scalar values and `value()` payloads are dropped without
  conversion or validation. `last_wins` replaces the earlier value in place
  while preserving the key's original insertion position.
- `max_depth`: counts open containers. `0` permits a scalar root only; `1`
  permits one top-level container whose children must be scalars (except
  optional/scalar wrappers that do not introduce a container); values are
  clamped to `engine::format::hard_max_depth` (`4096`).
- Options are copied into the builder at construction; later changes to the
  caller's `builder_options` do not affect the builder. `options()` returns a
  const reference to the stored copy.

## `class builder`

```cpp
class builder {
 public:
  explicit builder(builder_options options = {});
  builder(const builder&) = delete;
  builder& operator=(const builder&) = delete;
  builder(builder&&) noexcept = default;
  builder& operator=(builder&&) noexcept = default;

  builder& begin_object();
  builder& end_object();
  builder& begin_array();
  builder& end_array();
  builder& key(std::string_view name);

  builder& null();
  builder& boolean(bool input);
  builder& integer(std::int64_t input);
  builder& number(double input);
  builder& string(std::string_view input);

  template <class T>
  builder& value(const T& input);
  builder& value(const engine::value& input);
  builder& value(const engine::document& input);

  engine::result<engine::document> build();
  engine::result<std::string> str(const write_options& options = {});
  void clear() noexcept;

  bool ok() const noexcept;
  bool failed() const noexcept;
  const engine::error& error() const noexcept;
  bool empty() const noexcept;
  bool complete() const noexcept;
  std::size_t depth() const noexcept;
  const builder_options& options() const noexcept;
};
```

### Construction rules

- `begin_object`/`begin_array` open a container; `end_object`/`end_array`
  close the matching container. `key(name)` is valid only inside an object and
  must be followed by a value before the next key or close.
- Scalar methods insert the next array element, object member value (after
  `key`), or root value.
- `value<T>` inserts a C++ value:
  - `nullptr` -> JSON null.
  - `bool`, signed/unsigned integrals (unsigned values above `INT64_MAX`
    become finite doubles), floating point (non-finite rejected), `std::string`
    / `std::string_view`, C string pointers (`nullptr` -> null), and char
    arrays (trailing NUL removed when present).
  - `std::optional`, `std::vector` (including `vector<bool>`), `std::array`,
    `std::pair`, `std::tuple`, string-keyed `std::map`/`std::unordered_map`
    (unordered maps sorted by key bytes), enums (numeric or `reflect_enum`
    names), `reflect_fields` structs, and listed bases via `reflect_bases`.
  - Unsupported types fail at compile time (`static_assert`).
  - Keys and strings are copied into builder-owned staging buffers and the
    engine document arena; the source may be destroyed immediately afterward.
- `value(const engine::value&)` copies an existing DOM subtree into engine
  builder document storage, using temporary entry/element buffers for nested
  containers. Object duplicate members are resolved according to `duplicates`;
  non-finite floating values fail with `number_out_of_range`; nesting is
  checked against `max_depth` relative to the current builder depth.
  `value(const engine::document&)` embeds the document root.
- Insertion order and key/string bytes are preserved exactly.

### Errors and sticky state

The first structural/scalar misuse latches an error and all later chained
operations become no-ops. Latched errors have `offset == 0`, `line == 0`,
`column == 0`, and empty path.

Misuse and error codes:

- `key()` outside an object: `type_mismatch`, `key() is only valid inside an
  object`.
- Value in an object without a key: `syntax`, `object value requires key()
  before the value`.
- Second key before the previous value: `syntax`, `key() called before the
  previous key '<name>' received a value`.
- Duplicate key under `reject`: `duplicate_key`, `duplicate object key
  '<name>'` (latched at `key()`; even a first_wins skipped key still requires a
  value before the next key/close).
- Closing without an open container or closing the wrong container:
  `type_mismatch` (`end_object() without matching begin_object()`,
  `end_array() without matching begin_array()`, `end_object() cannot close an
  array`, `end_array() cannot close an object`).
- Closing an object with a pending key: `syntax`, `object key '<name>' has no
  value`.
- Depth exceeded: `max_depth`, `maximum nesting depth exceeded`.
- Non-finite `number()`: `number_out_of_range`, `number() requires a finite
  double value`. Non-finite floating values reached through reflected
  containers/structs: `number_out_of_range`, `value contains a non-finite
  number`. Non-finite values in embedded DOM values: `number_out_of_range`,
  `value contains a non-finite number`.
- Second root value: `trailing_data`, `a root value is already present; call
  clear() before building another`.
- Unlisted enum value with `reflect_enum`: `type_mismatch`, `enum value is not
  listed in reflect_enum`.
- Duplicate reflected field name (runtime non-constexpr hooks): `duplicate_key`,
  `duplicate reflected field name '<name>'`.
- Conversion exceptions thrown by user/home types during `value<T>`, or
  allocation/conversion exceptions while staging an embedded DOM value through
  `value(engine::value)`/`value(engine::document)`: `std::invalid_argument`
  maps to `type_mismatch` with `value conversion failed: <what>`;
  `std::bad_alloc` maps to `custom` with the stable allocation-free message
  `out of memory`; `std::length_error` maps to `custom` with the stable
  allocation-free message `storage limit exceeded`; other `std::exception`
  types map to `custom` with `value conversion failed: <what>`, and unknown
  exceptions map to `custom` with the fixed message
  `value conversion failed with an unknown exception`. Latching leaves the
  builder failed with no partial staged value. If formatting that
  message fails with `std::bad_alloc`, the same error code is latched with the
  stable allocation-free fallback `out of memory`.
- Allocation failures in builder staging (container frames, key storage and
  hash index, staged value attachment, reflected `value<T>` conversion/attach,
  embedded DOM value conversion/attach, and container close) are caught and
  never propagate. Mutating operations latch `custom` with the stable
  allocation-free message `out of memory` (or `storage limit exceeded` for
  32-bit storage limits). A failed `end_object()`/`end_array()` keeps the
  frame open and latches the error before exposing a partial attachment;
  failed key/scalar/value operations latch without fabricating a value or
  member. `clear()` recovers the builder.

### Build, reuse, and state

- `build()`:
  - If a sticky error is latched, returns that error unchanged.
  - If containers are unclosed, a key is pending, or there is no root value,
    returns `syntax` errors (`cannot build: unclosed object/array`, `cannot
    build: key '<name>' has no value`, `cannot build: document has no root
    value`). These incomplete-input errors do **not** latch and do not clear
    state, so the caller can finish the document and call `build()` again or
    call `clear()`.
  - On success, finishes the in-progress `engine::builder` document with
    `finish()`, resets the builder state (including latched error) while keeping
    options, and returns the document. The returned document is immutable and
    safe for concurrent reads.
- `str(options)`: validates and compiles the staged value, then calls
  `reflect::json::stringify(doc, options)`. Successful calls consume the
  value/reset the builder; failed validation returns the same errors as
  `build()` without consuming state. If `options.pretty` is true and
  `options.indent > reflect::json::max_pretty_indent` (65536), `str` throws
  `std::invalid_argument` with message `write_options::indent exceeds maximum
  supported value` without consuming staged state. If compiling or serializing
  fails with an allocation or storage-limit failure, `str()` returns `custom`
  (`out of memory` or `storage limit exceeded`) without consuming the staged
  value; the builder remains complete and `str()` or `build()` can be retried.
- `clear()`: resets all state including a latched error, keeps `options`.
- `ok()` == `!failed()`. `failed()` reports a latched error.
  `error()` returns the stored error (default error when none).
  `empty()` is true when there is no open frame and no root value.
  `complete()` is true when `!failed()`, no frame is open, and a root value is
  present. `depth()` is the number of open frames. Note a failed builder can
  have `empty()` true when no root value was emitted.
- Builder is move-only; move construction/assignment transfer the in-progress
  engine document and staging state. Self move assignment leaves the builder
  unchanged; a moved-from builder remains valid but its state is unspecified
  and `clear()` resets it for reuse. Keys/strings are owned by builder and
  document storage, so moved or destroyed input strings do not affect the
  builder.

## Ownership, lifetime, and thread safety

- The builder owns the in-progress `engine::builder` document (nodes,
  elements, members, and text) plus temporary frame, entry, element, and
  key-byte staging buffers. `build()` finishes and moves the engine document
  into the returned `engine::document`.
- A builder instance is not thread-safe; use one builder per thread. Separate
  builder instances and immutable returned documents can be used concurrently.

## Usage

```cpp
import reflect;

int main() {
  reflect::json::builder b;
  b.begin_object()
      .key("name").string("demo")
      .key("items").begin_array()
          .integer(1).integer(2)
      .end_array()
   .end_object();
  auto text = b.str(); // consumes on success
  if (!text) {
    auto error = b.error(); // or text.error()
    (void)error;
  }
}
```
