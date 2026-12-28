# JSON Patch (`reflect.json.patch`)

`reflect.json.patch` implements deterministic RFC 6902 JSON Patch over the
DOM model and deterministic diff generation. All operations run on a deep copy
of the target; failures return an error and never expose a partial document.
The target document is never modified.

```cpp
#include <cstdio>
#include <print>
#include <string>
import reflect;

int main() {
  const std::string target = R"({"name":"Alice","tags":["c++"]})";
  const std::string patch_text = R"([
    {"op":"add","path":"/age","value":30},
    {"op":"add","path":"/tags/-","value":"simd"},
    {"op":"test","path":"/name","value":"Alice"},
    {"op":"replace","path":"/name","value":"Bob"}
  ])";

  // Parse target and patch separately so parse errors render against the
  // text that failed: target for target parse errors, patch_text for patch
  // parse errors. Semantic patch failures have offset/line/column 0 and carry
  // path plus code.
  auto target_doc = reflect::json::parse(target);
  if (!target_doc) {
    std::println(stderr, "{}",
                 reflect::engine::format_error(target, target_doc.error()));
    return 1;
  }

  auto patched = reflect::json::patch::apply_patch(*target_doc, patch_text);
  if (!patched) {
    std::println(stderr, "{}",
                 reflect::engine::format_error(patch_text, patched.error()));
    return 1;
  }

  // Deterministic diff: only add/remove/replace, stable output ordering.
  auto patch = reflect::json::patch::diff_json(
      R"({"a":1,"b":2})", R"({"a":1,"b":3})");
  if (!patch) {
    return 1;
  }

  // In-memory overload:
  auto patch_doc = reflect::json::parse(patch_text);
  if (!patch_doc) {
    return 1;
  }
  auto applied = reflect::json::patch::apply_patch(*target_doc, *patch_doc);
  if (!applied) {
    return 1;
  }
  std::println("patched={}", reflect::json::stringify(*patched));
  std::println("diff={}", reflect::json::stringify(*patch));
  return 0;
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
and parser codes for malformed patch/target text. See
[patch.md](../api/json/patch.md) for the complete code/message/path table and
validation order. `diff` emits `add`, `remove`, and `replace` only; object
member order differences alone produce no
operations; array prefixes recurse, extra left elements are removed in
descending index order, and extra right elements are added with path `-` in
ascending order. `diff_json` parses left first, then right, using the same
`parse_options`; textual `apply_patch` parses target first, then patch.

The overloads are:

- `apply_patch(const document&, const document&)` on two in-memory documents,
  returning `result<document>`.
- `apply_patch(const document&, std::string_view patch_json,
  const parse_options& = {})` and `apply_patch(std::string_view target_json,
  std::string_view patch_json, const parse_options& = {})`, returning
  `result<document>`; `parse_options` applies only to the textual overloads.
- `diff(const document&, const document&)` and `diff_json(std::string_view,
  std::string_view, const parse_options& = {})`, returning `result<document>`
  containing the patch array.

See `examples/patch/patch.cpp`.
