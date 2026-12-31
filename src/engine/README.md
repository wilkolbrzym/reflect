# Engine

`reflect.engine` is the single format-agnostic engine.

- `engine.cppm`: flat arena-backed `document`, lightweight `value` views,
  bottom-up `builder`, `error_code`, `error`, `kind`, `number_type`, `result`,
  `locate_error`, and `format_error`.
- `reflection.cppm`: ADL `reflect_fields`/`reflect_bases`/`reflect_enum`
  descriptors (`field`, `base`, `enum_entry`) plus `to_document`,
  `try_to_document`, `from_document`, and `from_value` for scalars, strings,
  vectors, optionals,
  `std::array`, `std::pair`, `std::tuple`, string-keyed
  maps/unordered_maps, enums, and nested reflectable structs (including
  inherited and diamond bases).
- `format.cppm`: `reflect.engine.format`, the small format frontend contract.
  It defines `duplicate_keys`, `parse_options`, `hard_max_depth`,
  `effective_max_depth`, the `format_frontend` concept, and generic `parse`,
  `parse_typed`, `stringify_document`, `stringify`, and `format_name` adapters
  over ADL hooks.

## Error model

Fallible APIs return `result<T>` (`std::expected<T, error>`). `error` contains:

- `offset`: byte offset in the input
- `message`: human-readable detail
- `code`: `error_code` (default `syntax`) with `error_code_name()`
- `line`, `column`: 1-based location filled on the error path by
  `locate_error(input, error)`; columns count bytes and 0 means not located
- `path`: pointer-like field/index path with `~0`/`~1` escaping, for example
  `/address/zip` or `/scores/1`

`error{offset, message}` is kept for compatibility; the full constructor takes
`offset, message, code, line, column, path`. `locate_error` clamps the offset
to the input, preserves existing nonzero line values, and saturates line and
column at `uint32_t` max (line never wraps to the 0 sentinel). The
`error_location_cache` overload reuses an incremental cursor for repeated
diagnostics with identical results when the input buffer stays immutable;
callers must `reset()` it after in-place or same-size buffer mutation.
`format_error(input,
error)` renders line/column/byte, message, optional path, and a source-line
caret. Parser, scanner, lexer, on-demand, clean, and reflection layers populate
codes; parse-style errors locate line/column, and reflection/checked access
populate paths.

## Document and checked access

`document` is move-only and owns its node, element, member, and text arenas.
Node 0 is always null; nodes are 16 bytes or less. `document` provides `root`,
`node_count`, `capacity`, `size`, `empty`, `type`, `contains`, and key/index
`operator[]` delegating to the root. `value` is a lightweight view with type
checks, unchecked `as_*` conversions, structure queries, string/index/key
lookup, `key_at`, and `find`. Integral `operator[]` overloads (excluding `bool`
and `char`) select positional access so `v[0]` is unambiguous. Missing keys,
wrong kinds, and out-of-range indices yield the null view.

Numeric classification uses `engine::number_type` (`signed_integer`,
`unsigned_integer`, `floating_point`); the DOM stores integers as `int64_t` and
everything outside that range as `double`, so `value::number_type()` reports
only `signed_integer` or `floating_point` (`unsigned_integer` is reserved for
API parity). `value::is_scalar()` is true for null/bool/number/string and false
for arrays/objects (a default/out-of-range handle is null and scalar);
`is_number_type()` compares classification; `is_negative()` checks the stored
integer value or floating sign bit. `value` and `document` expose checked
scalar getters (`get_bool`, `get_int64`, `get_int32/16/8`,
`get_uint64/32/16/8`, `get_double`, `get_string`) and container getters
(`get_array`, `get_object`) returning `result<value>`; `document` forwards the
root `is_*`, `number_type`, `is_number_type`, `is_negative`, and `as_*`
accessors. Generic `get<T>()`/`get_path<T>()` and `count_elements` stay in
`reflect.json.reflect` because `reflect.engine` does not import
`reflect.engine.reflection`. The JSON layer also re-exports free-function
parity helpers (`get_array`, `get_object`, `get_bool`, `get_int64`,
`get_double`, `get_string`, `count_elements`) delegating to these members.
DOM nodes do not retain per-node source lexeme slices, so there is no `raw()`
equivalent; use `as_string()`/`get_string()` and the serializer.

Checked access is layered above the DOM using `engine::from_value<T>` (and
`from_document<T>` for roots). Conversion errors carry codes (`type_mismatch`,
`missing_field`, `out_of_range`, `number_out_of_range`) and a path built from
field names and vector indices. DOM conversion errors have offset 0 and no
line/column because DOM nodes do not retain source offsets. Reflection supports
exact-length `std::array`/`std::pair`/`std::tuple` arrays, string-keyed
`std::map`/`std::unordered_map` objects (unordered maps serialize sorted by key
bytes), numeric enums, and named enums via `reflect_enum` (unlisted values
throw `std::invalid_argument` on `to_document`, or return `type_mismatch` from
the fallible `try_to_document`).

## Format contract and parse options

`parse_options` in `reflect.engine.format` is forwarded unchanged to format
frontends:

```cpp
enum class duplicate_keys : std::uint8_t { last_wins, first_wins, reject };

struct parse_options {
  std::size_t max_depth = 512;
  bool allow_trailing = false;
  bool validate_utf8 = true;
  duplicate_keys duplicates = duplicate_keys::last_wins;
};

inline constexpr std::size_t hard_max_depth = 4096;
```

A format frontend is a default-constructible tag type with ADL customization
functions in its namespace:

```cpp
std::string_view format_name(const FormatTag&);
reflect::engine::result<reflect::engine::document> format_parse(
    const FormatTag&, std::string_view, reflect::engine::format::parse_options);
std::string format_stringify(
    const FormatTag&, const reflect::engine::document&);
```

Formats apply each option that is meaningful to their syntax and report
`duplicate_key` on `reject`. The engine contains no format-specific code and
imports no format module. Errors are values; parsing and reflection never throw
for malformed input.

## Reflection

The stable reflection customization is a function in the user's namespace:

```cpp
auto reflect_fields(const person&) {
  return std::tuple{
      reflect::engine::field{"name", &person::name},
      reflect::engine::field{"age", &person::age},
  };
}
```

GCC 16 and GCC 17 snapshots expose P2996 `std::meta` with `-freflection`.
GCC 16/17 and Clang 23 are supported through the portable ADL layer, which
remains the stable cross-compiler interface. Unknown object keys are currently
ignored; `error_code::unknown_field` is reserved.
Inherited and diamond members are declared with `reflect_bases` returning
`std::tuple` of `reflect::engine::base<Base>` descriptors; listed bases are
visited depth first before own fields and once per root object. Inheritance
support is experimental and opt-in through `reflect_bases`.
