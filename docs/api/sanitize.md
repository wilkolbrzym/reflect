# `reflect.sanitize` (prototype)

Status: experimental prototype for ReflectSan. This module provides pure,
deterministic witness validators and a deterministic JSON report writer. The
compiler pass, shadow runtime, CLI, and automatic hooks described in
[../design/reflectsan.md](../design/reflectsan.md) are not part of this
module yet.

## Scope

| Export | Purpose |
| --- | --- |
| `category`, `category_name` | Stable report category (`address`, `temporal`, `arithmetic`, `type`, `reflect`) |
| `code`, `code_name`, `category_of` | Stable numeric diagnostic codes and snake_case names |
| `diagnostic`, `validation_result` | First-violation description with `std::size_t` fields and `no_value` sentinel |
| `check_text_range` | Validate a 32-bit text arena slice against an arena size |
| `check_dom` | Validate flat document node, element, member, and text invariants |
| `check_tape` | Validate preorder structural tape tokens against the source input |
| `check_utf8` | RFC 3629 UTF-8 validation with exact failure codes |
| `report_builder`, `render_report_json` | Deterministic deduplicating report builder and fixed-field JSON writer |

All validators are allocation-free except `check_tape`'s local stack and
return the first violation in a documented fixed order. None consult the
clock, random state, allocation addresses, or environment.

## Diagnostic fields

`diagnostic` fields use `no_value` (`std::numeric_limits<std::size_t>::max`)
when not applicable:

- `index`: position of the offending table entry or byte.
- `offset` and `length`: offending byte range or scalar value.
- `limit`: actual bound that was exceeded.
- `detail`: static ASCII description used as part of deduplication.

`check_text_range` checks offset first (`text_offset_out_of_range`), then
length using subtraction (`text_range_out_of_bounds`), so a full-width length
cannot wrap.

`check_dom` validates in this order: degenerate empty document, root index
(`dom_root_out_of_range`), node zero kind (`dom_node_zero_not_null`), nodes in
index order (kind, flag, slice bounds), elements in index order, then members
in index order (key offset, key length, value index). A node `flag` is valid
only for `boolean` and raw-token `floating` nodes. Text, array, and object
slices must satisfy `offset <= total && length <= total - offset`.

`check_tape` validates preorder tokens in this order: non-empty tape, token
kind, single root/trailing token, range order and input bounds, non-empty
range, kind-specific lexical shape (quoted strings, exact literals, number
prefix, container delimiters), container `subtree_end`, nesting depth, parent
subtree containment, object key/value alternation, and direct child/member
counts when a container subtree closes. `count` is the direct element count
for arrays and the member count for objects.

`check_utf8` reports the sequence start in `offset`, the offending byte in
`index`, and input size in `limit`. It distinguishes truncated sequences,
invalid leads, invalid continuations, overlong forms, surrogates, and code
points above U+10FFFF.

## Report writer

`report_builder` assigns a monotonic `sequence` to every `add` call. A
diagnostic is a duplicate when `(site_id, code, index, offset, length, limit,
detail)` matches an existing entry; the first occurrence wins and increments
`dropped_count`. Entries past the configured cap are also counted in
`dropped_count`.

`render_report_json(report, input_size)` returns compact JSON with fixed field
order and a trailing newline:

```json
{"schema":"reflectsan.report.v1","input_size":null,"error_count":0,"dropped_count":0,"errors":[]}
```

Each error entry contains `sequence`, `site_id`, `category`, `code`, `name`,
`index`, `offset`, `length`, `limit`, and `detail` in that order. Unavailable
numeric fields are `null`; string fields use deterministic escapes with
lowercase hex for control and non-ASCII bytes. The larger runtime schema in
the design document adds site source locations, function, path, provenance,
and mode fields.
