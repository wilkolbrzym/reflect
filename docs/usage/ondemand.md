# On-demand mode (`reflect::json.ondemand`)

On-demand validates the input and builds a compact structural tape but does
not materialize DOM nodes. Unescaped strings stay zero-copy views into the
caller's input; numbers are converted only when accessed.

```cpp
#include <print>
#include <string>
#include <string_view>
import reflect;

int main() {
  const std::string text =
      R"({"user":{"name":"Alice","age":30,"tags":["c++","simd"]}})";
  auto doc = reflect::json::ondemand::parse(text);
  if (!doc) {
    std::println(stderr, "{}",
                 reflect::engine::format_error(text, doc.error()));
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

  for (auto member : root["user"].items()) {
    // member.key is std::string_view; member.value is a lazy value.
    if (member.key == "name") {
      std::println("iter_name={}", member.value.as_string());
    }
  }

  auto by_pointer = doc->at("/user/tags/0");
  std::println("name={} second={} tags={} pointer={}", name, second_tag,
               tag_count, by_pointer.as_string());
  return 0;
}
```

## Lifetimes and ownership

- `document::parse(view)` borrows `view`; keep the input buffer alive while the
  document or any of its values are used.
- `parse_owning(std::string)` moves input into an `owning_document`
  (returned as `result<owning_document>`); moving an `owning_document`
  transfers ownership and rebinds the internal document to the moved-to input.
  String/view handles borrow internal storage and must be reacquired after the
  move; reacquire document/value handles tied to the moved-from document as
  well, because the internal string move may relocate short inline storage.
- A `value` is a small copyable handle into its document; it remains valid
  while that document is alive and not moved. Do not use values from a
  moved-from document.
- Escaped strings are decoded into a per-document scratch area; the returned
  `std::string_view` is stable while the document lives.
- `raw()` returns the exact input slice for a token (including quotes for
  strings); `raw_string()` returns the bytes between the quotes with escapes
  intact; `get_raw_json_string()` returns a `raw_json_string` handle exposing
  both `raw()` and decoded `value()`.

The separate experimental stage-1 lazy scan module is documented in
[lazy-scan.md](lazy-scan.md). It is not part of stable on-demand; its return
shapes differ (`result<std::optional<view>>` lookups/indexing and noexcept
`result<std::size_t>` counting), while `as_string()` is `noexcept` and returns
empty on decode allocation failure and `get_string()` propagates
`std::bad_alloc`, matching stable on-demand string behavior.

## Options, lookups, and checks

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

## On-demand parity helpers and typed accessors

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
  unsigned getters accept `-0` as zero and reject nonzero negatives/fractions
  with `type_mismatch`; `get_double()`
  rejects non-finite results with `number_out_of_range`.

```cpp
#include <print>
#include <string>
import reflect;

int main() {
  const std::string text =
      R"({"n":18446744073709551615,"names":["Alice","Bob"]})";
  auto doc = reflect::json::ondemand::parse(text);
  if (!doc) {
    return 1;
  }
  auto value = doc->root()["n"];
  if (auto kind = value.number_type();
      kind && *kind == reflect::json::ondemand::number_type::unsigned_integer) {
    auto magnitude = value.get_uint64();
    if (magnitude) {
      std::println("magnitude={}", *magnitude);
    }
  }
  auto names = doc->root()["names"].get_array();
  if (!names) {
    return 1;
  }
  for (auto item : *names) {
    auto name = item.get_string();
    if (!name) {
      return 1;
    }
    std::println("name={}", *name);
  }
  auto field_value = doc->root().find_field("n");
  return field_value ? 0 : 1;
}
```

On-demand typed extraction (`get<T>()`, `get<T>(key)`, `get_path<T>()`,
`get_array()`, `get_object()`) supports the same reflection categories as DOM
typed conversion, including fixed-size arrays/pairs/tuples, string-keyed maps,
numeric or `reflect_enum` named enums, and `reflect_fields` structs.

## Checked versus unchecked access

```cpp
#include <string>
import reflect;

int main() {
  const std::string text = R"({"user":{"name":"Alice"},"age":30})";
  auto doc = reflect::json::ondemand::parse(text);
  if (!doc) {
    return 1;
  }
  auto root = doc->root();
  auto name = root["user"]["name"].get<std::string_view>();
  if (!name) {
    return 1;
  }
  auto age = doc->get<int>("age");
  if (!age) {
    return 1;
  }
  return *name == "Alice" && *age == 30 ? 0 : 1;
}
```

`at(pointer)` stays unchecked and returns a null value on failure; use
`get_path<T>()` or `at()` followed by a checked getter when an error is needed.
On-demand failures locate against the source input, so `line`/`column` are
populated when available.

## Typed extraction directly from on-demand

```cpp
#include <string>
#include <tuple>
#include <vector>
import reflect;

struct person {
  std::string name;
  int age = 0;
};

auto reflect_fields(const person&) {
  return std::tuple{
      reflect::engine::field{"name", &person::name},
      reflect::engine::field{"age", &person::age},
  };
}

int main() {
  const std::string text = R"([{"name":"Alice","age":30}])";
  reflect::json::parse_options options;
  auto people = reflect::json::ondemand::parse<std::vector<person>>(text,
                                                                     options);
  if (!people) {
    return 1;
  }
  return people->size() == 1 && (*people)[0].name == "Alice" ? 0 : 1;
}
```

This path reads values directly from the tape without constructing a DOM.
`reflect::json::ondemand::parse<T>` and `parse_many_typed<T>` reject types
containing `std::string_view` members at compile time; use `std::string`
members or `get<std::string_view>` on a live value.

See [typed-reflection.md](typed-reflection.md) for `reflect_fields`,
`reflect_enum`, and `reflect_bases`, and
[errors-and-options.md](errors-and-options.md) for shared parse options and
diagnostics.
