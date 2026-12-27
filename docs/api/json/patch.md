# `reflect.json.patch` API reference

Module: `reflect.json.patch` (`import reflect.json.patch;`). Namespace:
`reflect::json::patch`. Experimental project API.

Deterministic JSON Patch (RFC 6902) and JSON Pointer (RFC 6901) support.
Operation grammar, pointer syntax, and `apply_patch` semantics follow RFC
6902/RFC 6901; the API surface, error contract, and `diff` algorithm are
project-specific.

## Alias and functions

```cpp
using parse_options = engine::format::parse_options;

engine::result<engine::document> apply_patch(
    const engine::document& target_doc,
    const engine::document& patch_doc);

engine::result<engine::document> apply_patch(
    const engine::document& target_doc,
    std::string_view patch_json,
    const parse_options& options = {});

engine::result<engine::document> apply_patch(
    std::string_view target_json,
    std::string_view patch_json,
    const parse_options& options = {});

engine::result<engine::document> diff(
    const engine::document& left,
    const engine::document& right);

engine::result<engine::document> diff_json(
    std::string_view left_json,
    std::string_view right_json,
    const parse_options& options = {});
```

## `apply_patch` contract

Operations run in array order on a deep copy; the caller's target document is
never modified, and any failure returns an error with no partial document.
Supported operations: `add`, `remove`, `replace`, `move`, `copy`, `test`.

Pointer rules (RFC 6901):

- `""` is the whole document.
- A nonempty pointer must start with `/`; segments are split on `/`; `~1`
  decodes to `/` and `~0` decodes to `~` (left-to-right, so `~01` decodes to
  `~1` as a literal string, not `/`).
- Array indices are `"0"` or a nonzero digit followed by digits (leading zeros
  and signs are invalid). `-` appends only for `add` and is a literal object key
  when the parent is an object. For `remove`/`replace`/`test`/`move`, `-` is
  invalid on arrays.
- Array `add` accepts indices `0..size` and inserts; array
  `remove`/`replace`/`test` require an existing index. Object `add` replaces an
  existing member in place or appends a new member. `add` at `""` and
  `replace` at `""` replace the whole document; `remove` at `""` fails with
  `invalid_pointer`.
- `move` is remove followed by add; source and destination pointers are
  compared by decoded token sequence. A move whose destination is a proper
  child of the source fails with `conflict`; a move to the same decoded
  location is a validated no-op (source must resolve). `copy` snapshots the
  source value before adding it, so copying into a child of the source works.
- `test` uses the deep equality below. Successful operations preserve value
  kinds and string/number sign details of the source values (including
  `-0.0`).
- Returned documents follow the engine document node accounting contract:
  `node_count()` counts stored nodes in the result arenas, including the
  initial null node and any unreachable nodes retained while copying the
  target or superseding a finalized container, not only nodes reachable from
  `root()`. `root().size()` is the logical root arity. Each edited container
  is materialized once during finalization; structural edits do not append a
  new container node per operation.

Deep equality (shared by `test` and `diff`):

- null equals null; booleans compare by value; numbers compare by exact
  mathematical value (`1 == 1.0`, `-0.0 == 0.0`, integer/double comparisons are
  exact); strings compare byte-wise; arrays compare by length and element
  order; objects compare by key set and equal member values regardless of
  member order.
- Duplicate object keys in low-level documents are canonicalized before
  patching/diffing: the last value for a key wins at the key's first position
  (matching the default `last_wins` parse policy). Operation object members
  (`op`, `path`, `value`, `from`) are read with last-member-wins semantics on
  low-level documents; textual overloads resolve duplicates per
  `parse_options::duplicates` first.

## Patch error contract

Parse failures from textual overloads carry the parser's byte offset and
1-based line/column. Semantic operation failures leave `offset`, `line`, and
`column` at 0 because the document model does not retain token offsets.

Validation order per operation: operation object, `op` presence/type, `path`
presence/type, recognized op name, required `value`/`from` presence/type,
pointer syntax for `path` then `from`, then execution.

| `code` | `message` | `path` |
| --- | --- | --- |
| `type_mismatch` | `patch must be an array` | `""` |
| `type_mismatch` | `operation must be an object` | `/<index>` |
| `missing_key` | `missing op`, `missing path`, `missing value`, `missing from` | `/<index>` |
| `type_mismatch` | `op must be a string`, `path must be a string`, `from must be a string` | `/<index>` |
| `syntax` | `unknown patch operation '<op>'` | `/<index>` |
| `invalid_pointer` | `pointer must start with '/'`, `invalid pointer escape`, `invalid array index in pointer`, `cannot remove document root` | pointer |
| `missing_key` | `missing key '<key>'` | pointer |
| `out_of_range` | `array index out of range` | pointer |
| `type_mismatch` | `pointer step into scalar value` | pointer |
| `conflict` | `test failed: values are not equal` | target pointer |
| `conflict` | `move destination is inside source` | destination pointer |

Notes:

- Pointer/operation semantic errors have zero offset/line/column and the path
  shown above; pointer syntax errors use the raw pointer string as `path`.
- `apply_patch(target_doc, patch_json, options)` parses the patch first, then
  applies it to `target_doc`; parser errors come from the patch input.
- `apply_patch(target_json, patch_json, options)` parses target first, then
  patch; the first parse error is returned.

## `diff` contract

`diff(left, right)` produces a deterministic RFC 6902 patch containing only
`add`, `remove`, and `replace` operations such that applying it to `left`
yields a document semantically equal to `right` under the equality above. The
`result` wrapper matches `apply_patch`; for valid in-memory documents `diff`
cannot fail.

Rules:

- Equal values emit nothing (an equal pair produces `[]`).
- Both objects: walk `left` members in order; keys absent from `right` emit
  `remove`, common keys recurse; then walk `right` members in order and emit
  `add` for keys absent from `left`. Member order differences alone emit
  nothing.
- Both arrays: recurse on the common index range in ascending order; extra
  `left` elements emit `remove` in descending index order; extra `right`
  elements emit `add` with path `-` in ascending order.
- Otherwise emit `replace` with the `right` value.
- Operation objects list members in the order `op`, `path`, `value` (or `op`,
  `path` for `remove`). Path tokens escape `~` as `~0` and `/` as `~1`.
- Output depends only on input values, with no ordering heuristics.
- `diff_json` parses both inputs with the same `parse_options` and propagates
  the first parse error (`left` first, then `right`), forwarding all options
  (including duplicate policy and `allow_trailing`).

## Ownership, lifetime, and thread safety

- Inputs are read-only; `apply_patch` and `diff` return new owning
  `engine::document` values. The internal conversion handles arbitrarily deep
  documents iteratively for stack safety.
- Functions use only local state and are safe to call concurrently on separate
  inputs; concurrent read-only access to the same immutable input documents is
  safe. Malformed input and patch failures return errors; allocation failures
  can propagate as `std::bad_alloc`.
