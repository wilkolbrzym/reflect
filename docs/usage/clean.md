# JSON clean toolkit (`reflect.json.clean`)

`reflect.json.clean` provides deterministic cleanup and inspection operations
over strict JSON input. Every function validates input and returns
`engine::result<...>` with codes, offsets, and line/column on failure. There is
no heuristic repair or lenient fix mode: malformed JSON is rejected; the
toolkit never guesses missing commas, quotes, brackets, or values.

```cpp
#include <print>
#include <string>
import reflect;

int main() {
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

  // FNV-1a 64-bit fingerprint over canonical output:
  auto digest = reflect::json::clean::fingerprint(raw);

  // Structural summary as compact JSON:
  auto summary = reflect::json::clean::shape(R"([{"a":1},{"a":2.5}])");

  if (!compact || !formatted || !canonical || !pruned || !merged || !digest ||
      !summary) {
    return 1;
  }
  std::println("minify={}", *compact);
  std::println("canonical={}", *canonical);
  std::println("fingerprint={} ({})", digest->hex(), digest->value);
  std::println("shape={}", *summary);
  return 0;
}
```

## Contracts

- `minify(input)`: validates strict JSON and strips whitespace outside strings;
  preserves all lexemes, order, duplicates, escapes, and number spellings.
- `pretty(input, options)`: validates and reformats from the scanner tape;
  preserves scalar and key lexemes (including duplicates); `sort_keys` sorts
  decoded keys stably. `pretty_options` defaults: `indent = 2`,
  `sort_keys = false`, `trailing_newline = false`. `indent` must not exceed
  `reflect::json::max_pretty_indent` (65536); this is validated before input
  parsing, and larger values return `out_of_range` with message
  `indent exceeds maximum supported value` at offset 0, line 0, and column 0.
- `canonical(input, options)`: no whitespace; decoded keys deduplicated per
  policy and sorted by unsigned UTF-8 bytes; minimal string escapes (or ASCII
  escapes with `ascii_only`); exact `int64` integers (including `-0` -> `0`) or
  shortest round-trip doubles; overflow fails with `number_out_of_range`.
  `canonical_options` defaults: `duplicates = last_wins`, `ascii_only = false`.
- `prune(input, options)`: parses a DOM and recursively removes selected nulls,
  empty arrays, and empty objects; order preserved; root never dropped.
  `prune_options` defaults: all three removals are `true`.
- `merge(left, right, options)`: deep object merge, optional array
  concatenation, deep-equal values keep left, conflicts resolved by
  `prefer_left`, `prefer_right`, or `reject` (`conflict` code, message
  `"merge conflict"`, escaped path; empty path for root conflicts).
  `merge_options` defaults: `policy = prefer_right`, `concat_arrays = false`.
- `fingerprint(input)`: non-cryptographic FNV-1a 64-bit hash of default
  canonical output; invariant to whitespace/key order/escape and number
  spellings; returns `digest{value, hex()}` where `hex()` is 16 lowercase hex
  characters.
- `shape(input)`: deterministic structural JSON summary with scalar types
  `null`/`boolean`/`integer`/`number`/`string`, merged array `items`, sorted
  object `fields`, `required` intersection across merged objects, and `mixed`
  for incompatible kinds.

`reflect::json` re-exports the option/result types (`pretty_options`,
`canonical_options`, `prune_options`, `merge_options`, `conflict_policy`,
`digest`) and provides top-level convenience functions `minify`, `pretty`,
`canonical`, `prune`, `merge`, `fingerprint`, and `shape` that forward to
`reflect.json.clean`.

See `examples/clean/clean.cpp` for a runnable tour and
[../api/json/clean.md](../api/json/clean.md) for the complete contract table.
