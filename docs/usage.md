# Usage guide

This guide covers building Reflect and using every public mode: DOM, on-demand,
typed reflection, modern diagnostics and options, checked access, serializer
options, the deterministic `reflect.json.clean` toolkit, JSON Patch, streams,
validation, file I/O, the fluent builder, SIMD controls, format adapters,
benchmarks, and CI. All Reflect-specific APIs are experimental; see
`docs/api-reference.md` for the full function list, exact clean/patch/stream
contracts, and the original/derived/standard classification.

## Requirements and build

- CMake 4.0 or newer
- Ninja
- GCC 16 or newer, or Clang 23 or newer (MSVC is the Windows target; SIMD
  runtime dispatch is fully exercised on Linux in CI)

```bash
cmake --preset gcc-debug
cmake --build --preset gcc-debug
ctest --preset gcc-debug
```

Release and Clang presets:

```bash
cmake --preset gcc-release
cmake --build --preset gcc-release
ctest --preset gcc-release

cmake --preset clang-debug
cmake --build --preset clang-debug
ctest --preset clang-debug
```

Presets use `g++-16` / `clang++-23` from `PATH`. The library target is
`reflect::reflect`; consumers import the umbrella module:

```cpp
import reflect;
```

## Error handling model

Fallible operations return `reflect::engine::result<T>`, an alias for
`std::expected<T, reflect::engine::error>`. `error` contains:

- `offset`: byte offset in the original input
- `message`: human-readable diagnostic
- `code`: `reflect::engine::error_code` (default `syntax`), with
  `error_code_name(code)` returning its name
- `line`, `column`: 1-based location filled on the error path by
  `reflect::engine::locate_error` (0 when not located; columns count bytes)
- `path`: pointer-like field/index path such as `/address/zip` or `/scores/1`,
  with `~0` escaping `~` and `~1` escaping `/`

```cpp
#include <print>
import reflect;

auto parsed = reflect::json::parse(input);
if (!parsed) {
  std::println(stderr, "{}",
               reflect::engine::format_error(input, parsed.error()));
  return 1;
}
```

`format_error` renders `line L, column C (byte B): message`, appends
` at <path>` when a path is known, and adds the source line with a caret. If
line/column were not located (for example a DOM conversion error with
`offset == 0`), it falls back to `byte B: message` and still shows the path.

The error codes are `syntax`, `unexpected_eof`, `invalid_literal`,
`invalid_string`, `invalid_escape`, `invalid_utf8`, `invalid_number`,
`number_out_of_range`, `max_depth`, `trailing_data`, `type_mismatch`,
`missing_key`, `missing_field`, `unknown_field`, `duplicate_key`,
`out_of_range`, `invalid_pointer`, `conflict`, and `custom`. Parser, scanner,
lexer, on-demand, clean, and reflection paths populate codes; parser, scanner,
on-demand, and clean errors locate line and column against the input, while
DOM reflection and DOM checked getters populate paths with offset 0 and
line/column 0 because DOM nodes do not retain source offsets.

The legacy `error{offset, message}` constructor still works; it leaves `code`
as `syntax` and `path` empty. Malformed input never throws. Checked accessors
(`get<T>()`, `get<int64_t>()`, `get_path<T>()`, ...) return `result`; unchecked
convenience accessors (`as_int64()`, `as_string()`, ...) return zero/empty on
mismatch.

Error location by layer:

- Parser, scanner, on-demand, clean parse/serialization errors, patch textual
  parse, and stream errors locate byte offset, line, and column against the
  source input. Clean `merge` conflicts are semantic errors and carry offset
  0/line 0/column 0 with the conflict path.
- DOM checked getters, DOM reflection conversion, and JSON Patch semantic
  operation failures have offset/line/column 0 and carry a populated `path`;
  DOM parity free helpers (`get_array`, `get_object`, `get_bool`, `get_int64`,
  `get_double`, `get_string`, `count_elements`) always report an empty path.
- Stream document errors are offset-rebased to the full stream input and
  prefixed with the document index (`/<index>...`); framing errors use
  `/<next-document-index>`.
- File I/O helpers use `error_code::custom` with a descriptive message for
  filesystem failures; JSON parse errors from `parse_file` remain parser
  errors unchanged.

## Parse options and duplicate policies

`reflect::json::parse_options` is an alias for
`reflect::engine::format::parse_options`:

```cpp
struct parse_options {
  std::size_t max_depth = 512;
  bool allow_trailing = false;
  bool validate_utf8 = true;
  reflect::engine::format::duplicate_keys duplicates =
      reflect::engine::format::duplicate_keys::last_wins;
};
```

`max_depth` is clamped to `reflect::engine::format::hard_max_depth` (4096) by
all frontends and by `json::builder`, so a huge limit cannot exhaust the call
stack. The recursive DOM parser (used by `parser::parse` and by
reflection/on-demand typed fallbacks that materialize a DOM) additionally caps
container nesting at 1024 for stack safety and reports `max_depth` beyond that;
the scanner-backed on-demand `document::parse`/`parse`, scanner, stream,
builder, and direct typed reader paths enforce the 4096 clamp. The `clean`
functions (`minify`, `pretty`, `canonical`, `prune`, `merge`, `fingerprint`,
`shape`) take no `parse_options` and use the default limit of 512 nesting.
`parse_options` defaults to `duplicates = last_wins`; the fluent
`json::builder` has a separate `builder_options` whose default is `reject`.

`duplicate_keys` has three policies:

- `last_wins` (default): the last value wins and keeps the first key position.
- `first_wins`: the first value and position win.
- `reject`: parsing fails with `duplicate_key` at the duplicate key offset.

```cpp
reflect::json::parse_options options;
options.duplicates = reflect::engine::format::duplicate_keys::reject;
options.max_depth = 64;
options.allow_trailing = false;
options.validate_utf8 = true;

auto strict = reflect::json::parse(input, options);
```

The same options are accepted by `reflect::json::parse`, `parse<T>`,
`reflect::json::ondemand::parse`, `ondemand::parse<T>`,
`ondemand::document::parse`, the `parse_owning(input, parse_options)`
overload, and `reflect::json::scanner::build`. DOM and on-demand lookups resolve duplicates
according to the selected policy; object iteration on-demand still sees the
original members in source order. Setting `validate_utf8 = false` disables
validation of raw bytes inside strings only; `\u` escapes and surrogate pairs
are still validated strictly. `allow_trailing = true` accepts extra bytes after
the first complete JSON value.

## DOM mode (`reflect::json`)

Parse the complete document into a compact arena and access values through
lightweight views.

```cpp
#include <print>
#include <string>
import reflect;

int main() {
  std::string input = R"({"name":"Alice","age":30,"tags":["c++","simd"]})";
  auto doc = reflect::json::parse(input);
  if (!doc) {
    return 1;
  }

  auto root = doc->root();
  std::string_view name = root["name"].as_string();
  std::int64_t age = root["age"].as_int64();
  std::string_view first_tag = root["tags"][0].as_string();

  // Checked lookup:
  auto maybe_age = root.find("age");
  bool has_age = maybe_age.has_value();

  // Serialize back to compact JSON:
  std::string student_json = reflect::json::stringify(*doc);
  return name == "Alice" && age == 30 && first_tag == "c++" && has_age &&
                 !student_json.empty()
             ? 0
             : 1;
}
```

### DOM value API

`document::root()` returns a `value`. Missing keys and out-of-range indices
return a null view, so chained lookups are safe. The `reflect::json` aliases
`document`, `value`, and `parse_options` refer to the engine/format types.

`document` provides convenience accessors that delegate to the root:
`size()`, `empty()`, `type()`, `contains(key)`, `operator[](key)`, and
positional `operator[](index)`. Integral indexes are supported on both
`document` and `value` (excluding `bool` and `char`), so `doc[0]` and
`root[0]` select the positional overload unambiguously.

- Type queries: `type()`, `is_null()`, `is_bool()`, `is_int64()`,
  `is_double()`, `is_number()`, `is_string()`, `is_array()`, `is_object()`.
- Parity helpers: `is_scalar()` (null/bool/number/string; false for arrays and
  objects; default handles are null and scalar), `number_type()` returning
  `std::optional<reflect::engine::number_type>` (`signed_integer` for
  `kind::integer`, `floating_point` for `kind::floating`; `unsigned_integer`
  is reserved and never reported by the DOM model), `get_number_type()`
  (alias), `is_number_type(expected)`, and `is_negative()` (negative integer
  value or floating sign bit; integer `-0` is stored as `0` and is not
  negative while `-0.0` is negative).
- Unchecked reads: `as_bool()`, `as_int64()`, `as_double()`, `as_string()`.
- Structure: `size()`, `empty()`, `contains(key)`, `operator[](key)`,
  `operator[](index)` (array element or object member position), `key_at(index)`,
  `find(key)`.
- Object member order is preserved; `key_at(i)` and `value[i]` address the
  same position. `size()` is the element/member count or string byte length;
  scalars have size 0.
- Strings and keys are views into document-owned arena storage; keep the
  `document` alive while using them.

### Checked DOM access

`reflect::json::get<T>` and the pointer helpers return `result` values with
codes and paths instead of null views on failure:

```cpp
const auto doc = reflect::json::parse(input);
if (!doc) {
  return 1;
}

// Checked root and key access:
auto age = reflect::json::get<int>(*doc, "age");
auto name = reflect::json::get<std::string>(doc->root(), "name");

// JSON Pointer lookup:
auto score = reflect::json::get_path<int>(*doc, "/scores/1");
auto node = reflect::json::find_path(*doc, "/address/city");

if (!score) {
  // score.error().code is type_mismatch, missing_key, out_of_range,
  // invalid_pointer, or a conversion code; path is "/scores/1".
  std::println(stderr, "{}",
               reflect::engine::format_error(input, score.error()));
}
```

`get<T>(doc, key)` returns `type_mismatch` if the root is not an object,
`missing_key` when the key is absent, and prefixes conversion error paths with
`"/" + escaped key`. `find_path` validates RFC 6901 syntax (`""` is root,
segments must follow `/`, `~0`/`~1` decode, array indexes have no leading
zeros) and returns the located `value`; `get_path<T>` additionally converts it
with `engine::from_value<T>`. Both DOM `find_path`/`get_path` and on-demand
`at`/`at_pointer`/`get_path` pre-validate all `~` escapes across the pointer
before traversal, so malformed escapes report `invalid_pointer` even when an
earlier segment is missing; leading-slash failures report `"pointer must start
with '/'"` in both layers. This works on documents, standalone `value` views,
and on-demand document/value/owning handles.

For direct scalar/container checks without going through reflection, use the
DOM parity helpers. They return `result` with `type_mismatch` and an empty path
on mismatch:

```cpp
auto array = reflect::json::get_array(doc->root()["items"]);
if (!array) {
  return report(array.error()); // "expected array"
}
std::size_t count = reflect::json::count_elements(*array);

auto name = reflect::json::get_string((*array)[0]["name"]);
auto age = reflect::json::get_int64((*array)[0]["age"]);
auto score = reflect::json::get_double((*array)[0]["score"]); // int or float
bool active = reflect::json::get_bool((*array)[0]["active"]).value_or(false);
auto object = reflect::json::get_object(doc->root()["meta"]);
```

`get_double` accepts either integer or floating storage but rejects non-finite
values from low-level builder documents with `number_out_of_range`;
`get_int64` requires `kind::integer` (an integer lexeme stored as double is
`type_mismatch`); `get_string` returns a `string_view` into live document
storage; `count_elements` returns array/object arity and 0 for scalars including
strings. Each checked getter has both `engine::value` and `engine::document`
overloads. Typically these compose with `find_path`/`get_path<T>` or checked
`get<T>`.

### Builder API

There are two builders. The low-level `reflect::engine::builder` appends
nodes bottom-up and returns node indices:

```cpp
reflect::engine::builder b;
b.reserve(16, 64, 4, 4);
auto name = b.make_string("Alice");
auto age = b.make_int64(30);
auto tags = b.make_array({b.make_string("c++"), b.make_string("simd")});
auto root = b.make_object({{"name", name}, {"age", age}, {"tags", tags}});
reflect::engine::document doc = b.finish(root);
```

`make_array_from` and `make_object_from` append from contiguous arrays without
creating an intermediate `std::vector`, which is what the JSON parser uses.

`reflect::json::builder` is the fluent, exception-free JSON construction API.
It stages values, preserves insertion order, and compiles to an
`engine::document` only on `build()` or `str()`:

```cpp
reflect::json::builder_options builder_options;
builder_options.duplicates =
    reflect::engine::format::duplicate_keys::reject; // default
builder_options.max_depth = 512;

reflect::json::builder b(builder_options);
b.begin_object()
    .key("name").string("Alice")
    .key("age").integer(30)
    .key("tags").begin_array().string("c++").string("simd").end_array()
    .end_object();

auto doc = b.build();
if (!doc) {
  // First structural/scalar misuse is latched in b.error()/doc.error();
  // all later chained calls were no-ops.
  return report(doc.error());
}
std::string text = reflect::json::stringify(*doc);
```

`b.key(...)` is required before every object value; `value<T>(x)` inserts
scalars, strings, `nullptr`, optional, vector, fixed-size array/pair/tuple,
string-keyed maps, enums (numeric or `reflect_enum` names), and
`reflect_fields` structs; `value(engine::value)` or `value(engine::document)`
embeds a copied DOM subtree. `str(write_options)` builds and serializes in one
call. `failed()`/`ok()`, `error()`, `complete()`, `empty()`, `depth()`, and
`clear()` inspect or reset state. `build()`/`str()` consume a completed value
and reset the builder for reuse; incomplete-input errors (`syntax`) do not
latch, so you can finish the document or clear it. Non-finite numbers latch
`number_out_of_range`; duplicate keys follow `builder_options::duplicates`
(default `reject`), and nested values respect `max_depth` (clamped to 4096).

### JSON policy

- RFC 8259 strict syntax, UTF-8 validation, surrogate-pair validation.
- Maximum nesting depth: 512 by default (`parse_options::max_depth`).
- Duplicate object keys follow `parse_options::duplicates`: `last_wins`
  (default, first key position preserved), `first_wins`, or `reject`.
- Trailing data is rejected by default (`trailing_data`); set
  `allow_trailing = true` to accept bytes after the first value.
- Integer tokens that fit `int64_t` become integers; larger or fractional
  tokens become finite doubles. Out-of-range/non-finite values are errors.
- Non-finite doubles serialize as `null`.

## Reflection and typed JSON

The stable reflection interface works across GCC 16 and Clang 23 through ADL.

```cpp
#include <string>
#include <tuple>
#include <vector>
import reflect;

struct person {
  std::string name;
  int age;
  std::vector<int> scores;
};

auto reflect_fields(const person&) {
  return std::tuple{
      reflect::engine::field{"name", &person::name},
      reflect::engine::field{"age", &person::age},
      reflect::engine::field{"scores", &person::scores},
  };
}

person alice{"Alice", 30, {1, 2, 3}};
std::string text = reflect::json::stringify(alice);

auto parsed = reflect::json::parse<person>(text);
if (!parsed) {
  report(parsed.error());
} else {
  consume(*parsed);
}
```

Supported field types: booleans, integrals (range checked), floating point,
`std::string`, `std::string_view`, `std::vector<T>`, `std::array<T, N>`,
`std::pair<A, B>`, `std::tuple<Ts...>`, `std::map`/`std::unordered_map` with
`std::string`/`std::string_view` keys, enums, `std::optional<T>`, and nested
reflectable structs (including types with listed bases via `reflect_bases`).
Fixed-size sequences map to JSON arrays of exact length
(wrong length is `type_mismatch`); maps map to JSON objects, with unordered
maps serialized sorted by key bytes for deterministic output. `std::optional`
fields may be absent or `null`; missing non-optional fields are errors with the
field name in the message and `missing_field` code.

Enums serialize/parse as their underlying integer by default. Define an ADL
`reflect_enum` hook to use string names instead:

```cpp
enum class color : int { red = 1, green = 2, blue = 3 };

auto reflect_enum(const color&) {
  return std::tuple{
      reflect::engine::enum_entry<color>{color::red, "red"},
      reflect::engine::enum_entry<color>{color::green, "green"},
      reflect::engine::enum_entry<color>{color::blue, "blue"},
  };
}

// {"c":"green"} <-> color::green
std::string text = reflect::json::stringify(color::green); // "\"green\""
auto parsed_color = reflect::json::parse<color>(text);
```

With `reflect_enum`, parsing accepts only listed names (`type_mismatch` for
non-strings or unknown names, message `unknown enum value '<x>'`); an unlisted
value passed to `to_document`/`stringify` throws `std::invalid_argument`.
`json::builder::value` catches that conversion exception and latches an error
instead. Typed `parse<T>` and `ondemand::parse<T>` reject types containing
`string_view` members at compile time.

`parse<T>` accepts the same `parse_options` as DOM parsing and reports error
codes plus pointer-like paths:

```cpp
auto parsed = reflect::json::parse<person>(text, parse_options{});
if (!parsed) {
  // Example path: /address/zip, /scores/1
  std::println(stderr, "{}",
               reflect::engine::format_error(text, parsed.error()));
}
```

The path is assembled from field names, map keys, and vector/array indices
with `~0`/`~1` escaping. DOM conversion errors use offset 0 because DOM nodes
do not retain source offsets; on-demand typed parsing locates errors against
its source input. `reflect::json::to_document<T>`, `from_document<T>`, and
`from_value<T>` are convenience wrappers over the engine reflection functions.

### Inherited and diamond members

Status note: reflection inheritance/diamond support is experimental and
unmerged (PR #19; ported to the latest stack in PR #34). Do not merge it
without explicit maintainer approval; the API may change.

Portable ADL cannot enumerate base classes or check access, so inheritance is
declared explicitly with `reflect_bases` returning `reflect::engine::base<T>`
descriptors. List every public base in base-clause order; a listed base is
visited depth first before the derived type's own fields and only once per
root object, so virtual and non-virtual diamonds emit the shared base fields
once through the first path. `constexpr` hooks also enable compile-time
duplicate field-name detection across the hierarchy.

```cpp
struct entity {
  int id = 0;
};

struct named : entity {
  std::string name;
};

constexpr auto reflect_fields(const entity&) {
  return std::tuple{reflect::engine::field{"id", &entity::id}};
}
constexpr auto reflect_fields(const named&) {
  return std::tuple{reflect::engine::field{"name", &named::name}};
}
constexpr auto reflect_bases(const named&) {
  return std::tuple{reflect::engine::base<entity>{}};
}

named value;
value.id = 7;
value.name = "Ada";
// {"id":7,"name":"Ada"}
std::string text = reflect::json::stringify(value);
auto parsed = reflect::json::parse<named>(text); // DOM or ondemand
```

The same traversal and field ordering apply to DOM, on-demand, `get<T>`,
`get_path<T>`, and `json::builder::value<T>`. Types with `reflect_bases` but
no `reflect_fields` (base-only derived types) are supported; an empty
`reflect_bases` tuple still selects the inherited traversal path.

Compile-time duplicate-name detection requires constexpr-inspectable hooks
(evaluable for a default-constructible `T`). For non-constexpr hooks, duplicate
declared names in inherited hierarchies are rejected at runtime with
`error_code::duplicate_key` during DOM/on-demand parsing and by
`json::builder::value<T>` conversion; direct `engine::to_document<T>` and
`stringify<T>` have no error channel and require constexpr-inspectable hooks
to guarantee duplicate detection. Flat `reflect_fields` types without
`reflect_bases` keep their existing field-matching behavior.

## On-demand mode (`reflect::json.ondemand`)

On-demand validates the input and builds a compact structural tape but does
not materialize DOM nodes. Unescaped strings stay zero-copy views into the
caller's input; numbers are converted only when accessed.

```cpp
#include <string>
import reflect;

int main() {
  const std::string text =
      R"({"user":{"name":"Alice","tags":["c++","simd"]}})";
  auto doc = reflect::json::ondemand::parse(text);
  if (!doc) {
    return 1;
  }

  auto root = doc->root();
  std::string_view name = root["user"]["name"].as_string();
  std::string_view second_tag = root["user"]["tags"][1].as_string();

  std::size_t tag_count = 0;
  for (auto tag : root["user"]["tags"].elements()) {
    if (!tag.as_string().empty()) {
      ++tag_count;
    }
  }

  for (auto [key, value] : root["user"].items()) {
    // key is std::string_view; value is a lazy value
  }

  auto by_pointer = doc->at("/user/tags/0"); // RFC 6901 JSON Pointer
  return name == "Alice" && second_tag == "simd" && tag_count == 2 &&
                 by_pointer.as_string() == "c++"
             ? 0
             : 1;
}
```

### Lifetimes and ownership

- `document::parse(view)` borrows `view`; keep the input buffer alive while the
  document or any of its values are used.
- `parse_owning(std::string)` moves input into an `owning_document`; moving the
  owner keeps views pointing into the owned storage.
- A `value` is a small copyable handle into its document; it remains valid
  while the document is alive. Do not use values from a moved-from document.
- Escaped strings are decoded into a per-document scratch area; the returned
  `std::string_view` is stable while the document lives.
- `raw()` returns the exact input slice for a token (including quotes for
  strings); `raw_string()` returns the bytes between the quotes with escapes
  intact; `get_raw_json_string()` returns a `raw_json_string` handle exposing
  both `raw()` and decoded `value()`.

### Options, lookups, and checks

`parse`, `document::parse`, `parse<T>`, and `parse_owning(input, parse_options)`
accept `parse_options` (the one-argument `parse_owning(std::string)` uses
defaults). The document stores the selected duplicate policy and exposes
`duplicate_policy()`; object lookups (`operator[]`, `find`, `at`, checked
getters) resolve duplicate keys according to that policy, while iteration visits
members in source order.

`document`, `value`, and `owning_document` support key lookup,
`operator[](std::string_view)`, integral positional `operator[](I)` (excluding
`bool` and `char`, so `v[0]` is unambiguous), and `operator[](std::size_t)`
(array indexing for on-demand values). They also provide checked access:

- `get<T>()` converts the current value with diagnostics.
- `get<T>(key)` requires an object, reports `type_mismatch` or `missing_key`,
  and prefixes conversion errors with `"/" + escaped key`.
- `get_path<T>(pointer)` resolves an RFC 6901 pointer and converts it; pointer
  failures report `invalid_pointer`, `missing_key`, `out_of_range`, or
  `type_mismatch` with the pointer in `path`.
- `to<T>()` remains a compatibility alias of `get<T>()`.

On-demand parse validation is eager over the complete input; value conversion
is lazy. Failures locate against the source input when it is available, so
`line` and `column` are populated for parse and checked access errors.

### On-demand parity helpers and typed accessors

`ondemand::value`, `ondemand::document`, and `ondemand::owning_document` expose
parity helpers matching the DOM names where practical:

- `is_scalar()`, `is_integer()` (signed or unsigned integer in range),
  `is_negative()` (leading `-` in the source lexeme, so `-0` and `-0.0` are
  negative on this tape view), `count_elements()` (alias of `size()`; 0 for
  scalars including strings), `current_depth()` (root is 0), and
  `current_location()`.
- `number_type()` returning `std::optional<ondemand::number_type>` where
  `signed_integer` is `[-2^63, 2^63 - 1]`, `unsigned_integer` is
  `[2^63, 2^64 - 1]`, and `floating_point` is a fraction/exponent or an
  integer outside both 64-bit ranges; `get_number_type()` is an alias and
  `is_number_type(expected)` compares it. This differs from DOM
  `engine::number_type`, where the document model stores all out-of-int64
  integers as `floating_point` and never reports `unsigned_integer`.
- Checked scalar getters on values: `get_string()`, `get_bool()`, `get_int64()`,
  `get_int32()`, `get_int16()`, `get_int8()`, `get_uint64()`, `get_uint32()`,
  `get_uint16()`, `get_uint8()`, `get_double()`, `get_raw_json_string()`,
  `get_array()`, `get_object()`; `document` and `owning_document` expose the
  same root accessors. Narrow getters range check (`out_of_range`);
  unsigned getters reject negatives/fractions with `type_mismatch`; `get_double()`
  rejects non-finite results with `number_out_of_range`.

```cpp
auto doc = reflect::json::ondemand::parse(text);
auto value = doc->root()["n"];
if (auto kind = value.number_type();
    kind && *kind == reflect::json::ondemand::number_type::unsigned_integer) {
  auto magnitude = value.get_uint64();
  if (magnitude) {
    consume(*magnitude);
  }
}
auto names = doc->root()["names"].get_array();
if (names) {
  for (auto item : *names) {
    auto name = item.get_string();
    // ...
  }
}
auto field_value = doc->root().find_field("age"); // alias of find()
```

On-demand typed extraction (`get<T>()`, `get<T>(key)`, `get_path<T>()`,
`get_array()`, `get_object()`) supports the same reflection categories as DOM
typed conversion, including fixed-size arrays/pairs/tuples, string-keyed maps,
numeric or `reflect_enum` named enums, and `reflect_fields` structs.

### Checked versus unchecked access

```cpp
auto name = root["user"]["name"].get<std::string_view>();
if (!name) {
  // wrong type or malformed request; error has code and path
}
auto age = doc->get<int>("age");             // key lookup on document/value
auto first = doc->get_path<int>("/users/0"); // JSON Pointer with diagnostics
auto score = root["user"]["score"].get_int64(); // result<int64_t>

// Wrong-type access through convenience accessors yields zero/empty.
```

`at(pointer)` stays unchecked and returns a null value on failure; use
`get_path<T>()` or `at()` followed by a checked getter when an error is needed.
On-demand failures locate against the source input, so `line`/`column` are
populated when available.

### Typed extraction directly from on-demand

```cpp
auto people = reflect::json::ondemand::parse<std::vector<person>>(text, options);
if (!people) {
  // error.offset points into the input when available; path and code are set
}
```

This path reads values directly from the tape without constructing a DOM.

## Serializer options

`reflect::json::write_options` controls JSON output for both DOM values and
typed values:

```cpp
struct write_options {
  bool pretty = false;
  std::size_t indent = 2;
  bool sort_keys = false;
  bool escape_non_ascii = false;
  bool trailing_newline = false;
};
```

```cpp
reflect::json::write_options options;
options.pretty = true;
options.sort_keys = true;
options.escape_non_ascii = true;

const std::string text = reflect::json::stringify(*doc, options);
std::string buffer;
reflect::json::stringify_to(buffer, person{"Alice", 30, {1, 2}}, options);
```

- `pretty` indents objects and arrays with `indent` spaces per level and uses
  `": "` after keys; empty containers stay `[]` and `{}`; scalar roots print
  without added newlines unless `trailing_newline` is true.
- `sort_keys` sorts object keys recursively by decoded UTF-8 byte order.
- `escape_non_ascii` encodes non-ASCII code points as `\uXXXX` (with surrogate
  pairs above `U+FFFF`); invalid bytes are escaped as `\u00XX` so output stays
  valid JSON.
- `trailing_newline` appends one `\n`.
- `stringify_to` clears the target string and reuses its capacity.
- The serializer works from DOM values with `std::to_chars`; it normalizes
  number and string spellings. Use `reflect.json.clean` when lexeme or token
  preservation is required.
- `stringify<T>` and `stringify_to<T>` accept the same options after converting
  the value with `engine::to_document`.

## JSON clean toolkit (`reflect.json.clean`)

`reflect.json.clean` provides deterministic cleanup and inspection operations
over strict JSON input. Every function validates input and returns
`engine::result<...>` with codes, offsets, and line/column on failure. There is
**no heuristic repair or lenient fix mode**: malformed JSON is rejected; the
toolkit never guesses missing commas, quotes, brackets, or values.

```cpp
import reflect;

const std::string raw =
    R"({ "users" : [ { "name" : "A" , "tags" : [ ] } ] , "meta" : null })";

// Remove insignificant whitespace, preserving every token lexeme:
auto compact = reflect::json::clean::minify(raw);

// Reformat from the scanner tape, preserving scalar/key lexemes:
reflect::json::clean::pretty_options pretty_options;
pretty_options.indent = 4;
pretty_options.sort_keys = true;
pretty_options.trailing_newline = true;
auto formatted = reflect::json::clean::pretty(raw, pretty_options);

// Deterministic canonical form: sorted keys, minimal escapes, normalized
// numbers. Duplicate policy is configurable:
reflect::json::clean::canonical_options canonical_options;
canonical_options.duplicates =
    reflect::engine::format::duplicate_keys::reject;
canonical_options.ascii_only = true;
auto canonical = reflect::json::clean::canonical(raw, canonical_options);

// Recursively drop nulls and empty containers (root is kept):
reflect::json::clean::prune_options prune_options;
prune_options.remove_nulls = true;
prune_options.remove_empty_arrays = true;
prune_options.remove_empty_objects = true;
auto pruned = reflect::json::clean::prune(raw, prune_options);

// Deep merge with conflict policy and optional array concatenation:
reflect::json::clean::merge_options merge_options;
merge_options.policy = reflect::json::clean::conflict_policy::reject;
merge_options.concat_arrays = false;
auto merged = reflect::json::clean::merge(
    R"({"a":{"x":1}})", R"({"a":{"y":2}})", merge_options);
// merged: {"a":{"x":1,"y":2}}; conflicts carry code conflict and a path.

// FNV-1a 64-bit fingerprint over canonical output:
auto digest = reflect::json::clean::fingerprint(raw);
if (digest) {
  std::string hex = digest->hex();  // 16 lowercase hex characters
}

// Structural summary as compact JSON:
auto summary = reflect::json::clean::shape(R"([{"a":1},{"a":2.5}])");
// {"type":"array","items":{"type":"object","fields":
//   {"a":{"type":"number"}},"required":["a"]}}
```

Summary of contracts (exact rules are in `docs/api-reference.md`):

- `minify(input)`: validates strict JSON and strips whitespace outside strings;
  preserves all lexemes, order, duplicates, escapes, and number spellings.
- `pretty(input, options)`: validates and reformats from the scanner tape;
  preserves scalar and key lexemes (including duplicates); `sort_keys` sorts
  decoded keys stably.
- `canonical(input, options)`: no whitespace; decoded keys deduplicated per
  policy and sorted by unsigned UTF-8 bytes; minimal string escapes (or ASCII
  escapes with `ascii_only`); exact `int64` integers (including `-0` -> `0`) or
  shortest round-trip doubles; overflow fails with `number_out_of_range`.
- `prune(input, options)`: parses a DOM and recursively removes selected nulls,
  empty arrays, and empty objects; order preserved; root never dropped.
- `merge(left, right, options)`: deep object merge, optional array
  concatenation, deep-equal values keep left, conflicts resolved by
  `prefer_left`, `prefer_right`, or `reject` (`conflict` code, message
  `"merge conflict"`, escaped path; empty path for root conflicts).
- `fingerprint(input)`: non-cryptographic FNV-1a 64-bit hash of default
  canonical output; invariant to whitespace/key order/escape and number
  spellings; returns `digest{value, hex()}`.
- `shape(input)`: deterministic structural JSON summary with scalar types
  `null`/`boolean`/`integer`/`number`/`string`, merged array `items`, sorted
  object `fields`, `required` intersection across merged objects, and `mixed`
  for incompatible kinds.

## JSON Patch (`reflect::json.patch`)

`reflect::json.patch` implements deterministic RFC 6902 JSON Patch over the
DOM model and deterministic diff generation. All operations run on a deep copy
of the target; failures return an error and never expose a partial document.
The target document is never modified.

```cpp
#include <print>
#include <string>

import reflect;

const std::string target = R"({"name":"Alice","tags":["c++"]})";
const std::string patch_text = R"([
  {"op":"add","path":"/age","value":30},
  {"op":"add","path":"/tags/-","value":"simd"},
  {"op":"test","path":"/name","value":"Alice"},
  {"op":"replace","path":"/name","value":"Bob"}
])";

auto patched = reflect::json::patch::apply_patch(target, patch_text);
if (!patched) {
  // Parse failures carry offset/line/column relative to the text that was
  // parsed (target for target parse errors, patch_text for patch parse
  // errors); semantic patch failures have offset/line/column 0 and carry
  // path plus code. Render against whichever text actually failed to parse.
  std::println(stderr, "{}",
               reflect::engine::format_error(patch_text, patched.error()));
  return 1;
}

// Deterministic diff: only add/remove/replace, stable output ordering.
auto patch = reflect::json::patch::diff_json(
    R"({"a":1,"b":2})", R"({"a":1,"b":3})");
// patch -> [{"op":"replace","path":"/b","value":3}]

// In-memory overloads:
auto target_doc = reflect::json::parse(target);
auto patch_doc = reflect::json::parse(patch_text);
if (target_doc && patch_doc) {
  auto applied = reflect::json::patch::apply_patch(*target_doc, *patch_doc);
}
```

Supported operations: `add`, `remove`, `replace`, `move`, `copy`, `test`.
Pointer rules follow RFC 6901: `""` is the whole document, otherwise the
pointer starts with `/`; `~1` is `/` and `~0` is `~`; array indices are `0` or
nonzero digits followed by digits; `-` appends only for `add` and is a literal
object key when the parent is an object. Array `add` accepts `0..size` and
inserts; remove/replace/test require an existing index; object `add` replaces
an existing member in place or appends. Adding/replacing at `""` replaces the
document; removing `""` fails with `invalid_pointer`. `move` compares decoded
tokens, rejects moving a value into its own proper descendant with `conflict`,
and treats a move to the same decoded location as a validated no-op. `copy`
clones the source first. `test` compares deep values: numbers by exact
mathematical value (`1 == 1.0`, `-0.0 == 0.0`), strings byte-wise, arrays
order-sensitive, objects key-set/order-insensitive.

Error codes include `type_mismatch` (`patch must be an array`, `operation must
be an object`, field type errors), `missing_key` (`missing op/path/value/from`,
`missing key '<key>'`), `syntax` (`unknown patch operation '<op>'`),
`invalid_pointer`, `out_of_range` (`array index out of range`), `conflict`
(`test failed: values are not equal`, `move destination is inside source`),
and parser codes for malformed patch/target text. See `docs/api-reference.md`
for the complete code/message/path table and validation order. `diff` emits `add`,
`remove`, and `replace` only; object member order differences alone produce no
operations; array prefixes recurse, extra left elements are removed in
descending index order, and extra right elements are added with path `-` in
ascending order. `diff_json` parses left first, then right, using the same
`parse_options`; textual `apply_patch` parses target first, then patch.

## Document streams (`reflect.json.stream`)

Multi-document parsing supports several framing conventions without
materializing a DOM per document:

```cpp
#include <print>
#include <string>

import reflect;

const std::string ndjson =
    "{\"id\":1}\n{\"id\":2}\n{\"id\":3}\n";

auto stream = reflect::json::parse_many(ndjson);
for (const auto& doc : stream) {
  auto id = doc.get<int>("id");
  std::size_t position = doc.index();
  std::size_t offset = doc.offset();
  // doc.root(), doc.get_path<T>(pointer), doc.document(), doc.source()
}

if (stream.failed()) {
  const reflect::engine::error& problem = *stream.error();
  std::println(stderr, "{}",
               reflect::engine::format_error(ndjson, problem));
}

// Explicit format and parse options:
reflect::json::stream_options options;
options.format = reflect::json::stream_format::newline_delimited;
options.value_options.duplicates =
    reflect::engine::format::duplicate_keys::reject;
auto strict = reflect::json::parse_many(ndjson, options);

// Owning stream and typed collection:
auto owned = reflect::json::parse_many_owning(ndjson,
    reflect::json::stream_format::whitespace_delimited);
auto ids = reflect::json::parse_many_typed<int>(ndjson);
```

`stream_format` values: `whitespace_delimited` (default; NDJSON/JSON Lines),
`newline_delimited` (one document per line, blank lines skipped, no raw LF
inside a document), `comma_delimited` (single comma separators, no trailing or
repeated commas), `comma_delimited_array` (a single array whose elements are
yielded as documents, no trailing comma or trailing content), and
`json_sequence` (RFC 7464 style `0x1E` record separators with optional JSON
whitespace). `parse_many_typed<T>` rejects `T` with `string_view` members at
compile time. Framing errors use path `/<next-document-index>`; document
errors use `/<document-index>...`, are offset-rebased to the full stream, and
carry line/column. `parse_many` borrows input; keep it alive and unmoved.
`parse_many_owning` stores input in move-stable heap storage. Range-for stops
at the first error; inspect `failed()`/`error()`.

## Validation (`reflect.json.validate`)

```cpp
#include <print>

import reflect;

auto valid = reflect::json::validate(input);
if (!valid) {
  std::println(stderr, "{}",
               reflect::engine::format_error(input, valid.error()));
}
bool ok = reflect::json::is_valid(input);
auto count = reflect::json::validate_many(
    ndjson, reflect::json::stream_options{});
if (!count) {
  // error is absolute in stream input, path "/<index>..."
}
bool many_ok = reflect::json::is_valid_many(ndjson,
    reflect::json::stream_format::whitespace_delimited);
```

`validate(input, parse_options)` validates one complete JSON text through the
scanner; `is_valid` is the boolean convenience wrapper; `validate_many`
returns the document count and reports the first error with stream-relative
document paths; `is_valid_many` is its boolean wrapper. Diagnostics are the
same scanner diagnostics, with byte offset and 1-based line/column.
`reflect::json` re-exports the `clean` option/result types and
provides top-level convenience functions `minify`, `pretty`, `canonical`,
`prune`, `merge`, `fingerprint`, and `shape` that forward to
`reflect.json.clean`.

## File I/O (`reflect::json.io`)

Binary-safe helpers for reading, writing, and parsing files:

```cpp
#include <filesystem>
#include <print>

import reflect;

reflect::json::parse_options options;
options.max_depth = 128;
auto doc = reflect::json::io::parse_file("input.json", options);
if (!doc) {
  std::println(stderr, "{}", doc.error().message);
  return 1;
}

reflect::json::write_options write;
write.pretty = true;
auto saved = reflect::json::io::write_file("output.json", *doc, write);

auto raw = reflect::json::io::read_text_file("notes.txt");
auto written = reflect::json::io::write_text_file("copy.txt",
                                                 raw.value_or(""));
```

`read_text_file`/`write_text_file` read/write exact bytes in binary mode with
no newline translation or trimming; `parse_file` applies `parse_options` and
preserves parser errors; `write_file` serializes a document or value with
`write_options`. Filesystem failures return `engine::error_code::custom` with
a descriptive message and zero location.

## SIMD controls

`reflect.simd` supports `swar`, `sse2`, `sse42`, `avx2`, `avx512` (F+BW), and
`neon` (AArch64). Dispatch selects the best supported runtime ISA; the
benchmark harness and tests can force a path:

```cpp
import reflect;

if (reflect::simd::set_isa_override(reflect::simd::isa::avx2)) {
  // AVX2 kernels are now used by classify/scan functions.
}
reflect::simd::clear_isa_override();
```

Environment override for processes/tests/benchmarks:

```bash
REFLECT_ISA=avx2 ./build/benchmarks/reflect_bench_parse --iterations 20
REFLECT_ISA=swar ./build/benchmarks/reflect_bench_parse --iterations 20
```

If the requested ISA is unavailable on the CPU, `set_isa_override` returns
false and the environment value is ignored in favor of `best_isa()`.

Low-level kernels are exported for format authors:

```cpp
auto masks = reflect::simd::classify_block(bytes); // 64 readable bytes
std::size_t stop = reflect::simd::scan_plain_run(text, start);
std::size_t after_space = reflect::simd::skip_whitespace(text, pos);
std::int64_t value = 0;
bool ok = reflect::simd::parse_i64_fast(token.data(), token.size(), value);
```

`classify_block` requires 64 readable bytes; use `classify_tail(data, size)`
for tails of `0..64` bytes.

## Adding a format

1. Create `src/formats/<name>/` with `scanner.cppm`, `ondemand.cppm`,
   `parser.cppm`, `serializer.cppm`, `reflect.cppm`, and a `<name>.cppm`
   umbrella; add an optional `clean.cppm` only if the format has deterministic
   cleanup operations.
2. Implement a format tag with ADL hooks `format_name`, `format_parse`,
   `format_stringify` (see `reflect.engine.format`), forwarding
   `parse_options` consistently and returning structured error codes.
3. Reuse `reflect.simd` kernels and `reflect.engine` builder/reflection; the
   engine must never import a format or mention format names.
4. Add module files to the root `CMakeLists.txt`, export the umbrella through
   `src/reflect.cppm`, add tests with `// @test <format>.*` markers, and add a
   benchmark registration.
5. Run `python3 scripts/ci/style_check.py` and the full test suite.

`docs/format-guide.md` contains a full worked example and boundary rules.

## Benchmarks

Internal benchmarks cover DOM, on-demand, typed extraction, and SIMD kernels:

```bash
cmake -S . -B build/bench -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_COMPILER=g++-16 \
  -DREFLECT_BUILD_TESTS=OFF \
  -DREFLECT_BUILD_EXAMPLES=OFF \
  -DREFLECT_BUILD_BENCHMARKS=ON \
  -DREFLECT_WARNINGS_AS_ERRORS=ON
cmake --build build/bench --parallel
build/bench/benchmarks/reflect_bench_parse --iterations 20
build/bench/benchmarks/reflect_bench_parse --isa avx2 --json
build/bench/benchmarks/reflect_bench_ondemand --iterations 20
build/bench/benchmarks/reflect_bench_simd --mode all --json
```

The multi-ISA runner and comparison tools are documented in
`benchmarks/README.md`. The fair comparison against Glaze `v9.1.0` and
simdjson `v5.5.0` is reproducible with:

```bash
bash scripts/ci/run_external_compare.sh --iterations 100
```

Results and methodology are in `benchmarks/COMPARISON.md` and summarized in
`docs/results.md`.

## Tests and CI

```bash
ctest --preset gcc-debug
ctest --test-dir build/gcc-debug -L 'parser|ondemand' --output-on-failure
ctest --test-dir build/gcc-debug -R '^simd\.' --output-on-failure
```

The test suite has named focused tests. Tests are named with `// @test`
markers and grouped by labels: `engine`, `simd`, `lexer`, `scanner`,
`ondemand`, `stream`, `validate`, `parser`, `serializer`, `reflection`,
`inheritance`, `format`, `clean`, `builder`, `io`, `patch`, `dom_api`,
`stability`, `final`, `perf_dom`, `perf_typed`, `perf_simd`, `api`, `style`,
and `architecture`. `scripts/ci/select_tests.py` maps changed paths to
labels for smart CI; `scripts/ci/style_check.py` enforces no emoji,
modules-only library sources, format-agnostic engine/SIMD layers, umbrella
exports, and test LOC at least 2x library LOC, while the
`style.*`/`architecture.*` tests enforce ASCII, line length, tabs, trailing
whitespace, and module/architecture rules.

CI workflows:

- `.github/workflows/ci.yml`: style/architecture, GCC 16 and Clang 23 builds,
  selected or full test suite, aggregate required gate.
- `.github/workflows/benchmarks.yml`: native x86 ISA matrix, AVX-512 under
  Intel SDE 10.17, QEMU x86 CPU models, native ARM64 NEON, and aggregate
  benchmark summary.

Cross-compiling for AArch64 NEON locally (requires a GCC 16 aarch64 cross
toolchain such as `g++-16-aarch64-linux-gnu` and `qemu-user`):

```bash
cmake -S . -B build/arm -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/aarch64-linux-gnu.cmake \
  -DCMAKE_BUILD_TYPE=Release \
  -DREFLECT_BUILD_TESTS=OFF -DREFLECT_BUILD_EXAMPLES=OFF \
  -DREFLECT_BUILD_BENCHMARKS=ON
cmake --build build/arm --parallel
qemu-aarch64 -L /usr/aarch64-linux-gnu build/arm/benchmarks/reflect_bench_parse \
  --iterations 5
```

## Exceptions, threads, and limits

- Normal APIs do not throw for malformed input; errors are returned in
  `std::expected`. One documented exception: serializing an enum value that is
  not listed in its `reflect_enum` table through `engine::to_document` /
  `reflect::json::stringify` throws `std::invalid_argument`; the fluent
  `json::builder::value` catches conversion exceptions and latches an error
  value instead.
- Benchmark comparison code may use third-party exceptions internally; that is
  outside the Reflect library.
- Default parser depth limit is 512 (`parse_options::max_depth`), clamped to
  `engine::format::hard_max_depth` (4096). Scanner input size is capped by
  32-bit byte offsets. Duplicate-key policy defaults to
  last-value-wins with first position and is configurable with
  `parse_options::duplicates`. Trailing data is rejected unless
  `allow_trailing = true`. Raw string bytes are UTF-8 validated unless
  `validate_utf8 = false` (escape validation always remains strict).
- `reflect.simd` dispatch override is process-global; tests restore/clear it.
- Documents and tapes are move-only; values/views are lightweight handles, not
  owning values.
- `reflect.json.clean` intentionally provides no heuristic repair or lenient
  fix mode; every operation validates strict JSON and returns an error value on
  malformed input.
