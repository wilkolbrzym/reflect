# Builders

There are two builders. The low-level `reflect::engine::builder` appends
nodes bottom-up and returns node indices:

```cpp
#include <print>
import reflect;

int main() {
  reflect::engine::builder b;
  b.reserve(16, 64, 4, 4);
  auto name = b.make_string("Alice");
  auto age = b.make_int64(30);
  auto tags = b.make_array({b.make_string("c++"), b.make_string("simd")});
  auto root = b.make_object({{"name", name}, {"age", age}, {"tags", tags}});
  reflect::engine::document doc = b.finish(root);
  std::println("{}", reflect::json::stringify(doc));
  return 0;
}
```

`make_array_from` and `make_object_from` append from contiguous arrays without
creating an intermediate `std::vector`, which is what the JSON parser uses.

## Fluent JSON builder

`reflect::json::builder` is the fluent JSON construction API. It emits values
directly into `engine::builder` document storage while open-container frames
and temporary key, entry, and element buffers track pending state, preserves
insertion order, and finishes the document in `build()` or `str()`.

Structural/scalar misuse and conversion failures in `value<T>` or embedded DOM
values latch a sticky error. Allocation and shared 32-bit storage-limit
failures are caught and latched as sticky custom errors with allocation-free
messages (`out of memory` or `storage limit exceeded`); `str()` returns those
errors without consuming the staged value, while serializer option validation
still throws `std::invalid_argument` for an oversized pretty indent. See
[api/json/builder.md](../api/json/builder.md) for the full contract.

```cpp
#include <print>
#include <string>
import reflect;

int main() {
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
    std::println(stderr, "{}", doc.error().message);
    return 1;
  }
  std::string text = reflect::json::stringify(*doc);
  std::println("{}", text);
  return 0;
}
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
Allocation failures in builder staging latch `custom` with the stable
allocation-free message `out of memory` (or `storage limit exceeded` for
32-bit storage limits) instead of escaping; a failed container close keeps
its frame open, and `str()` compile or serialization allocation failures return
an error without consuming the staged value.

`builder` exposes `begin_object()`, `end_object()`, `begin_array()`,
`end_array()`, `key(std::string_view)`, `null()`, `boolean(bool)`,
`integer(std::int64_t)`, `number(double)`, `string(std::string_view)`,
`value(const T&)`, `value(const engine::value&)`, `value(const
engine::document&)`, `build()`, `str(const write_options& = {})`, `clear()`,
`ok()`, `failed()`, `error()`, `empty()`, `complete()`, `depth()`, and
`options()`.

See `examples/builder/builder.cpp`.
