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
  if (!patch) {
    return 1;
  }

  // In-memory overloads:
  auto target_doc = reflect::json::parse(target);
  auto patch_doc = reflect::json::parse(patch_text);
  if (!target_doc || !patch_doc) {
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
[../api-reference.md](../api-reference.md) for the complete
code/message/path table and validation order. `diff` emits `add`, `remove`,
and `replace` only; object member order differences alone produce no
operations; array prefixes recurse, extra left elements are removed in
descending index order, and extra right elements are added with path `-` in
ascending order. `diff_json` parses left first, then right, using the same
`parse_options`; textual `apply_patch` parses target first, then patch.

The overloads are:

- `apply_patch` on `(document, document)` or `(document, patch_json_view)`
  plus optional `parse_options`, returning `result<document>`.
- `apply_patch(target_json, patch_json, parse_options = {})` returning
  `result<document>`.
- `diff(left_document, right_document)` and `diff_json(left_json, right_json,
  parse_options = {})`, returning `result<document>` containing the patch
  array.

See `examples/patch/patch.cpp`.
