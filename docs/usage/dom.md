# DOM mode (`reflect::json`)

Parse the complete document into a compact arena and access values through
lightweight views.

```cpp
#include <print>
#include <string>
import reflect;

int main() {
  const std::string input =
      R"({"name":"Alice","age":30,"tags":["c++","simd"]})";
  auto doc = reflect::json::parse(input);
  if (!doc) {
    std::println(stderr, "{}",
                 reflect::engine::format_error(input, doc.error()));
    return 1;
  }

  auto root = doc->root();
  std::string_view name = root["name"].as_string();
  std::int64_t age = root["age"].as_int64();
  std::string_view first_tag = root["tags"][0].as_string();

  auto maybe_age = root.find("age");
  bool has_age = maybe_age.has_value();

  std::println("name={} age={} tags={} first_tag={}", name, age,
               root["tags"].size(), first_tag);
  std::println("compact={}", reflect::json::stringify(*doc));
  return has_age ? 0 : 1;
}
```

## Padded input and stateful parser facade

`reflect.json.dom` provides `padded_string` and `padded_string_view` for
callers that stage inputs with the required trailing padding, plus a stateful
`reflect::json::dom::parser` facade:

```cpp
#include <string_view>
import reflect;

int main() {
  const reflect::json::dom::padded_string input =
      reflect::json::dom::padded_string::copy("{\"a\":1}");
  reflect::json::dom::parser parser;
  auto doc = parser.parse(input);
  return doc && parser.is_valid(input) ? 0 : 1;
}
```

`dom::parser` accepts `std::string_view`, `padded_string`, and
`padded_string_view` across `parse`, `parse_into`, `validate`, `is_valid`,
`validate_dom`, `parse_many`, and `validate_many`, with stored or explicit
`parse_options` (and the existing format/`stream_options` overloads for
streams). Padded parse variants route through the parser's padded entry points
and require 64 readable bytes past the logical input; borrowed parse depends on
that tail for zero-copy scanning. `std::string_view` overloads never read past
`size()`, and validation/stream padded overloads forward only the logical
`view()` bytes without reading padding. `padded_string` is move-only, exposes
zero-filled readable padding, and reuses its allocation through `assign()` and
`reserve()`. See [dom.md](../api/json/dom.md) for the full facade contract.

## DOM value API

`document::root()` returns a `value`. DOM handle lookup and validity semantics
differ from on-demand handles:

- On a valid object, a missing key resolves to the stored null node
  (`valid()` true, `is_null()` true). Explicit JSON `null` is also a valid null
  node.
- A default, failed, or invalidated DOM handle reports
  `type() == kind::null_value` and `is_null() == true` as well.
- Out-of-range indices and lookups on non-objects return an invalid handle.

Use `contains(key)`, `find(key)` (which returns `std::nullopt` for a missing
key), or checked `get<T>`/`get_path<T>` to distinguish an absent key from JSON
`null`, and check `valid()`/`failed()` before treating a handle as present. Do
not use `is_null()` as a presence test. The `reflect::json` aliases `document`,
`value`, and `parse_options` refer to the engine/format types.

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
  other scalars have size 0, so `document::empty()` is true for a scalar root
  (including numbers and booleans) as well as an empty container. Use
  `is_array()`/`is_object()` before reading arity, and `as_string().size()` or
  `get_string()->size()` for string byte length.
- Strings and keys are views into document-owned arena storage; keep the
  `document` alive while using them.

On-demand uses different conventions: `document::size()`/`empty()` report input
byte size and `value::size()` returns 0 for strings, while `valid()`/`failed()`
distinguish invalid from null and `is_null()` is false for invalid handles. See
[ondemand.md](ondemand.md) and the
[API ergonomics review](../api/ergonomics-review.md) before writing code that
is generic over both modes.

## Checked DOM access

`reflect::json::get<T>` and the pointer helpers return `result` values with
codes and paths instead of null views on failure:

```cpp
#include <print>
#include <string>
import reflect;

int main() {
  const std::string input =
      R"({"name":"Alice","scores":[10,20],"address":{"city":"Paris"}})";
  const auto doc = reflect::json::parse(input);
  if (!doc) {
    return 1;
  }

  auto age = reflect::json::get<int>(*doc, "age");
  auto name = reflect::json::get<std::string>(doc->root(), "name");
  auto score = reflect::json::get_path<int>(*doc, "/scores/1");
  auto node = reflect::json::find_path(*doc, "/address/city");

  if (!age) {
    std::println(stderr, "{}",
                 reflect::engine::format_error(input, age.error()));
  }
  if (!score || !node || !name) {
    return 1;
  }
  std::println("name={} score={} city={}", *name, *score,
               node->as_string());
  return 0;
}
```

`get<T>(doc, key)` returns `type_mismatch` if the root is not an object,
`missing_key` when the key is absent, and prefixes conversion error paths with
`"/" + escaped key`. `find_path` validates RFC 6901 syntax (`""` is root,
segments must follow `/`, `~0`/`~1` decode, array indexes have no leading
zeros) and returns the located `value`; `get_path<T>` additionally converts it
with `engine::from_value<T>`. DOM checked and pointer errors have offset,
line, and column 0 and a populated path because DOM nodes do not retain token
offsets; on-demand checked access is located against the input. Both DOM
`find_path`/`get_path` and on-demand
`at`/`at_pointer`/`get_path` pre-validate all `~` escapes across the pointer
before traversal, so malformed escapes report `invalid_pointer` even when an
earlier segment is missing; leading-slash failures report
`"pointer must start with '/'"` in both layers. This works on documents,
standalone `value` views, and on-demand document/value/owning handles.
`get<std::optional<T>>(key)` treats explicit JSON `null` as `nullopt` but a
missing key is still `missing_key`; use `contains`/`find` or handle
`missing_key` when the key may be absent.

For direct scalar/container checks without going through reflection, use the
DOM parity helpers. They return `result` with `type_mismatch` and an empty path
on mismatch:

```cpp
#include <print>
#include <string>
import reflect;

int main() {
  const std::string input =
      R"({"items":[{"name":"A","age":1,"score":2.5,"active":true}],"meta":{}})";
  auto doc = reflect::json::parse(input);
  if (!doc) {
    return 1;
  }
  auto array = reflect::json::get_array(doc->root()["items"]);
  if (!array) {
    std::println(stderr, "{}", array.error().message);
    return 1;
  }
  std::size_t count = reflect::json::count_elements(*array);
  auto name = reflect::json::get_string((*array)[0]["name"]);
  auto age = reflect::json::get_int64((*array)[0]["age"]);
  auto score = reflect::json::get_double((*array)[0]["score"]);
  bool active = reflect::json::get_bool((*array)[0]["active"]).value_or(false);
  auto object = reflect::json::get_object(doc->root()["meta"]);
  if (!name || !age || !score || !object) {
    return 1;
  }
  std::println("count={} name={} age={} score={} active={}", count, *name,
               *age, *score, active);
  return 0;
}
```

`get_double` accepts either integer or floating storage but rejects non-finite
values from low-level builder documents with `number_out_of_range`;
`get_int64` requires `kind::integer` (an integer lexeme stored as double is
`type_mismatch`); `get_string` returns a `string_view` into live document
storage; `count_elements` returns array/object arity and 0 for scalars including
strings. Each checked getter has both `engine::value` and `engine::document`
overloads and the same methods are available directly on those types:
`get_int32/16/8` and `get_uint64/32/16/8` range-check narrow and unsigned
integers (`out_of_range`, `integer out of range`), and `get_array`/`get_object`
return the checked handle. `document` also forwards the root predicates
(`is_*`, `number_type`, `is_number_type`, `is_negative`) and unchecked
`as_*` reads. Typically these compose with `find_path`/`get_path<T>` or checked
`get<T>`.

## JSON policy

- RFC 8259 strict syntax, UTF-8 validation, surrogate-pair validation.
- Maximum nesting depth: 512 by default (`parse_options::max_depth`).
- Duplicate object keys follow `parse_options::duplicates`: `last_wins`
  (default, first key position preserved), `first_wins`, or `reject`.
- Trailing data is rejected by default (`trailing_data`); set
  `allow_trailing = true` to accept bytes after the first value.
- Integer tokens that fit `int64_t` become integers; larger or fractional
  tokens become finite doubles. Out-of-range/non-finite values are errors.
- Non-finite doubles serialize as `null`.

See [errors-and-options.md](errors-and-options.md) for `parse_options`,
error codes, and diagnostics, [serialization.md](serialization.md) for
`write_options`, and [builder.md](builder.md) for constructing documents.
