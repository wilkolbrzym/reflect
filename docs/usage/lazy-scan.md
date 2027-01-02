# Experimental lazy scan (`reflect.json.lazy_scan`)

Status: experimental, opt-in module. `reflect.json.lazy_scan` is not part of
the stable on-demand API. Its accessor return shapes and allocation-failure
contract were fixed for the experimental module by issue
[#597](https://github.com/wilkolbrzym/reflect/issues/597); removing the
experimental status requires a separate compatibility review. See
[../api/json/lazy_scan.md](../api/json/lazy_scan.md) for the complete API
reference and exactness/fallback rules.

The module keeps only the SIMD stage-1 structural index and validates items
incrementally as a cursor or `view` reaches them. Unvisited input is not
validated. When an access reaches malformed input, the document falls back to
the canonical scanner and returns its exact diagnostics. Keep the input buffer
alive for the lifetime of every `lazy_document`, `cursor`, and `view`.

## Chosen contract

- `view::find_field`, `view::find_field_unordered`, and `view::at_index`
  return `engine::result<std::optional<view>>`. A successful result holding
  `std::nullopt` means the field or index is missing, or the view is not the
  matching container type; an error result carries the canonical scanner
  error when malformed input is reached.
- `view::count_elements()` is `noexcept` and returns
  `engine::result<std::size_t>`. It validates the complete container subtree
  and returns `0` for scalars.
- `lazy_document::root()` returns `engine::result<view>` and consumes the root
  event from a fresh cursor on each call. A malformed root returns the
  canonical scanner error.
- String access matches stable on-demand: `view::as_string()` is `noexcept`
  and returns an empty `std::string_view` for non-strings, decode allocation
  failure, or defensive decode failure; it never throws. `view::get_string()`
  returns `engine::result<std::string_view>` with checked diagnostics and
  propagates `std::bad_alloc` on escaped-string decode allocation failure.
- Noexcept key lookup, indexing, counting, iteration, and `root()` return
  `error_code::custom` with message `out of memory` on allocation failure.
  Escaped-key allocation failures are never compared or delivered as empty
  keys.
- Moving a `lazy_document` invalidates all views and cursors created for the
  source (and for an overwritten destination on move assignment); they are
  not rebound to the moved-to document. Acquire new handles from the moved-to
  document.

## Example

```cpp
#include <cstddef>
#include <print>
#include <string>
#include <string_view>

import reflect;

int main() {
  const std::string input = R"({"id":7,"name":"demo","tags":["a","b"]})";
  auto scanned = reflect::json::lazy::lazy_document::scan(input);
  if (!scanned) {
    return 1;
  }
  auto root = scanned->root();
  if (!root || !root->is_object()) {
    return 1;
  }

  auto name = root->find_field("name");
  if (!name) {
    return 1;  // canonical scanner error reached at malformed input
  }
  if (name->has_value()) {
    std::string_view unchecked = (*name)->as_string();  // noexcept
    auto checked = (*name)->get_string();               // checked
    if (!checked) {
      return 1;
    }
    std::println("name={} checked={}", unchecked, *checked);
  }

  auto tags = root->find_field("tags");
  if (!tags || !tags->has_value()) {
    return 1;
  }
  auto count = (*tags)->count_elements();
  if (!count) {
    return 1;
  }
  for (std::size_t i = 0; i < *count; ++i) {
    auto item = (*tags)->at_index(i);
    if (!item || !item->has_value()) {
      return 1;
    }
    std::println("tag={}", (*item)->as_string());
  }
  return 0;
}
```

## Differences from stable on-demand

- `lazy_scan` validates traversal items on demand instead of validating the
  complete input before root access. Call `lazy_document::validate()` when
  the eager "validate everything first" contract is needed.
- Lookup and indexing use `result<std::optional<view>>` rather than
  `std::optional<value>` so reached malformed input can surface the canonical
  scanner error. `count_elements()` is a `noexcept` `result<std::size_t>` and
  iteration returns `result<void>`.
- Do not mix `lazy_scan` handles with stable on-demand code in generic
  templates that assume identical member names or return shapes. Keep
  `lazy_scan` isolated as an experimental opt-in module.

## Migration notes

- Before the #597 contract, `lazy::view::as_string()` could propagate
  `std::bad_alloc` (and defensively `std::runtime_error`). It is now
  `noexcept` and returns an empty view on non-string, allocation, or defensive
  decode failure. Callers that must distinguish an empty string from an
  allocation failure should call `get_string()` and handle `std::bad_alloc`.
- `find_field`, `find_field_unordered`, `at_index`, `count_elements`, and
  `root()` keep their existing experimental return shapes and `noexcept`
  status; no signature migration is required for them. See the
  [API reference](../api/json/lazy_scan.md) and the
  [API ergonomics review](../api/ergonomics-review.md#311-allocation-failure-contracts-differ)
  for the full contract.
