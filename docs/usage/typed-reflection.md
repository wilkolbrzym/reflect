# Reflection and typed JSON

The stable reflection interface works across GCC 16 and Clang 23 through ADL.

```cpp
#include <print>
#include <string>
#include <tuple>
#include <vector>
import reflect;

struct person {
  std::string name;
  int age = 0;
  std::vector<int> scores;
};

auto reflect_fields(const person&) {
  return std::tuple{
      reflect::engine::field{"name", &person::name},
      reflect::engine::field{"age", &person::age},
      reflect::engine::field{"scores", &person::scores},
  };
}

int main() {
  person alice{"Alice", 30, {1, 2, 3}};
  std::string text = reflect::json::stringify(alice);
  auto parsed = reflect::json::parse<person>(text);
  if (!parsed) {
    std::println(stderr, "{}",
                 reflect::engine::format_error(text, parsed.error()));
    return 1;
  }
  std::println("text={} age={}", text, parsed->age);
  return 0;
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

## Named enums

Enums serialize/parse as their underlying integer by default. Define an ADL
`reflect_enum` hook to use string names instead:

```cpp
#include <string>
#include <tuple>
import reflect;

enum class color : int { red = 1, green = 2, blue = 3 };

auto reflect_enum(const color&) {
  return std::tuple{
      reflect::engine::enum_entry<color>{color::red, "red"},
      reflect::engine::enum_entry<color>{color::green, "green"},
      reflect::engine::enum_entry<color>{color::blue, "blue"},
  };
}

int main() {
  const std::string text = reflect::json::stringify(color::green);
  auto parsed = reflect::json::parse<color>(text);
  return parsed && *parsed == color::green ? 0 : 1;
}
```

With `reflect_enum`, parsing accepts only listed names (`type_mismatch` for
non-strings or unknown names, message `unknown enum value '<x>'`); an unlisted
value passed to `to_document`/`stringify` throws `std::invalid_argument`.
Use the additive fallible helpers `engine::try_to_document`,
`json::try_to_document`, or `json::try_stringify` to receive a documented
`result` error (`type_mismatch`, message
`enum value is not listed in reflect_enum`, with field/index path prefixes)
instead of an exception. `json::builder::value` catches that conversion
exception and latches an error instead. Typed `parse<T>` and
`ondemand::parse<T>` reject types containing `string_view` members at compile
time.

## Typed parse errors and options

`parse<T>` accepts the same `parse_options` as DOM parsing and reports error
codes plus pointer-like paths:

```cpp
#include <print>
#include <string>
#include <tuple>
#include <vector>
import reflect;

struct address {
  std::string city;
  std::string zip;
};

struct profile {
  address home;
  std::vector<int> scores;
};

auto reflect_fields(const address&) {
  return std::tuple{
      reflect::engine::field{"city", &address::city},
      reflect::engine::field{"zip", &address::zip},
  };
}

auto reflect_fields(const profile&) {
  return std::tuple{
      reflect::engine::field{"home", &profile::home},
      reflect::engine::field{"scores", &profile::scores},
  };
}

int main() {
  const std::string text =
      R"({"home":{"city":"Paris","zip":75000},"scores":[1,"x"]})";
  auto parsed = reflect::json::parse<profile>(text,
                                              reflect::json::parse_options{});
  if (!parsed) {
    std::println(stderr, "{}",
                 reflect::engine::format_error(text, parsed.error()));
    return 1;
  }
  return 0;
}
```

The path is assembled from field names, map keys, and vector/array indices
with `~0`/`~1` escaping. DOM conversion errors use offset 0 because DOM nodes
do not retain source offsets; on-demand typed parsing locates errors against
its source input. `reflect::json::to_document<T>`, `from_document<T>`, and
`from_value<T>` are convenience wrappers over the engine reflection functions
`reflect::engine::to_document`, `from_document`, and `from_value`;
`reflect::json::try_to_document<T>` wraps `reflect::engine::try_to_document`
for fallible document conversion, and `reflect::json::try_stringify<T>` wraps
the same fallible conversion path for typed JSON output.

## Depth limit

Reflected conversion and serialization bound container nesting at
`reflect::engine::reflection_max_depth` (4096), matching
`engine::format::hard_max_depth`. The root starts at depth 0; each nested
vector, fixed sequence, map, or reflected object level counts as one
container, so up to 4096 nested containers are accepted. `from_document<T>` and
`from_value<T>` return `error_code::max_depth` with message
`maximum nesting depth exceeded` (nested field/index prefixes and paths are
preserved). `to_document` and `stringify` throw `std::length_error` with
message `maximum nesting depth exceeded` beyond the bound. This limit applies
to DOM/value conversion regardless of how the document was created, including
documents built directly through `engine::builder`.

## Inherited and diamond members

Status note: reflection inheritance/diamond support is experimental and
opt-in through `reflect_bases`; the API may change.

Portable ADL cannot enumerate base classes or check access, so inheritance is
declared explicitly with `reflect_bases` returning `reflect::engine::base<T>`
descriptors. List every public base in base-clause order; a listed base is
visited depth first before the derived type's own fields and only once per
root object, so virtual and non-virtual diamonds emit the shared base fields
once through the first path. `constexpr` hooks also enable compile-time
duplicate field-name detection across the hierarchy.

```cpp
#include <string>
#include <tuple>
import reflect;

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

int main() {
  named value;
  value.id = 7;
  value.name = "Ada";
  // {"id":7,"name":"Ada"}
  const std::string text = reflect::json::stringify(value);
  auto parsed = reflect::json::parse<named>(text);
  return parsed && parsed->id == 7 && parsed->name == "Ada" ? 0 : 1;
}
```

The same traversal and field ordering apply to DOM, on-demand, `get<T>`,
`get_path<T>`, and `json::builder::value<T>`. Types with `reflect_bases` but
no `reflect_fields` (base-only derived types) are supported; an empty
`reflect_bases` tuple still selects the inherited traversal path.

Compile-time duplicate-name detection requires constexpr-inspectable hooks
(evaluable for a default-constructible `T`). For non-constexpr hooks, duplicate
declared names are rejected at runtime with `error_code::duplicate_key` during
DOM/value extraction, inherited on-demand parsing, and
`json::builder::value<T>` conversion; direct `engine::to_document<T>` and
`stringify<T>` have no error channel and require constexpr-inspectable hooks
to guarantee duplicate detection. On-demand direct typed extraction of flat
`reflect_fields` types without `reflect_bases` keeps descriptor-order matching;
use DOM/value extraction when duplicate detection is required.

See the runnable example `examples/typed/reflection.cpp` and
[../api/core/reflection.md](../api/core/reflection.md) for the complete
reflection surface.
