# JSON conformance corpus

This directory contains the deterministic JSON conformance input corpus used by
`tests/conformance/test_json_corpus.cpp` and selected by the `conformance`
CTest label.

## Provenance and license

All case files in `cases/` are original inputs written for Reflect from
RFC 8259 grammar rules and the documented JSON surface contracts.
No third-party corpus content is included. The corpus is distributed under the
repository's Apache-2.0 license; see `LICENSE` at the repository root. Each
input file contains raw JSON text bytes. The `.input` extension keeps
line-ending and control-character bytes exact so malformed UTF-8, raw control
characters, and whitespace forms are reproducible without normalization. Case
descriptions and expected outcomes live in `manifest.tsv` and `policies.tsv`;
the conformance test validates that every `cases/*.input` file is referenced
exactly once.

## Files

- `cases/*.input`: raw input document bytes.
- `manifest.tsv`: default-option expectations per case and surface:
  `id`, `category`, `file`, `dom`, `ondemand`, `scanner`, `validate`,
  `minify`, `canonical`, `prune`, `stream`, `typed`, `builder`,
  `description`.
- `policies.tsv`: non-default option expectations:
  `id`, `file`, `profile`, `dom`, `ondemand`, `scanner`, `validate`,
  `canonical`, `stream`, `typed`, `description`.

Cells use `-` for not applicable, `ok` or `ok:N` for acceptance (`N` is the
stream document count), and `<code>@<offset>` for rejection with an exact
`reflect::engine::error_code` name and byte offset. Typed cells prefix a
target (`int64`, `double`, `string`, or `record`) before the same outcome
syntax. `policies.tsv` profiles use comma-separated `key=value` pairs for
`duplicates`, `max_depth`, `allow_trailing`, and `validate_utf8`.

Surfaces covered:

- DOM `reflect::json::parse`, `reflect::json::dom::parser::parse`, and
  `validate_dom`.
- On-demand `reflect::json::ondemand::parse`.
- Scanner `reflect::json::scanner::build` and validation `validate`/`is_valid`.
- Clean `minify`, `canonical`, and `prune`; stream `parse_many` with the
  default whitespace-delimited framing.
- Typed `parse<T>` for `int64`, `double`, string, and a reflected record.
- Builder replay of every DOM-accepted document plus exact builder error
  cases (`duplicate_key`, `max_depth`, `trailing_data`,
  `number_out_of_range`) at offset 0.

The corpus is deterministic and small, and runs in the `conformance` CTest
suite. It records where scanner-backed surfaces accept grammar-valid numbers
outside DOM range and where the recursive DOM parser applies its
1024-container cap, while preserving exact per-surface diagnostic codes and
offsets for malformed input.
