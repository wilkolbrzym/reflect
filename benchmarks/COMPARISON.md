# Fair comparison: Reflect vs Glaze vs simdjson

This benchmark compares Reflect 0.1 against pinned releases of two mature JSON
libraries:

- Glaze `v9.1.0` (`glaze/` checkout at `/tmp/bench-deps-pinned/glaze`)
- simdjson `v5.5.0` (`singleheader/` at `/tmp/bench-deps-pinned/simdjson`)

The adapted Glaze `v9.1.0` benchmark-suite comparison (generic DOM, lazy
on-demand, whitespace skipping, UTF-8 validation, string/float writing, and
scalar number parsing) is documented in
[GLAZE_SUITE.md](GLAZE_SUITE.md), including GCC 16 and Clang 23 results and
API caveats.

## Methodology

- Host: AMD EPYC 7763 (Zen 3), 4 vCPU, 16 GB RAM, Linux 6.8.0-1073-azure x86_64, no native AVX-512 (AVX2 native)
- Compiler: GCC 16.0.1 20260315 (experimental) [trunk r16-8100-g3aca3bae8ee]
- Flags for every unit (Reflect modules, `simdjson.cpp`, Glaze headers, harness):
  `-O3 -DNDEBUG -std=c++26 -march=native`, with `-fno-builtin-memcpy` added for
  the GCC 16 snapshot workaround (`-DCMAKE_CXX_FLAGS=-fno-builtin-memcpy`);
  the same flags are recorded by the harness output header
- Build type: Release, warnings-as-errors for Reflect, no LTO
- Payloads: deterministic generators from `benchmarks/bench_support.cpp`,
  target 262,144 bytes (`records`, `strings`, `numbers`, `nested`)
- Warmup: 5 iterations; measured iterations: 10; min/median/p95 reported
- Timing: `std::chrono::steady_clock` wrapped around one full operation; the
  checksum is computed inside each timed operation and XORed into a volatile sink
- Date: 2026-12-23

Every row was validated for checksum stability across iterations and for an
identical checksum across all three libraries for every payload and mode. The
harness exits non-zero on any failure, unstable checksum, or cross-library
checksum mismatch.

### Modes

| Mode | Work performed by each library |
| --- | --- |
| `dom_parse` | Parse the complete payload into the library's generic document. Checksum is the root array element count. |
| `dom_parse_checksum` | Parse the complete payload and recursively hash every key, scalar, array, and object in document order. |
| `ondemand_parse` | Validate/index the document and count root array elements. Reflect uses `ondemand::parse`; simdjson uses `ondemand::parser::iterate` + `count_elements`; Glaze uses `validate_json` + `lazy_json().root().size()`. |
| `ondemand_traverse` | Recursively iterate and consume every value and key on demand, hashing with a shared scalar-tag scheme plus explicit array/object start/end tags. |
| `ondemand_index` | Parse/index and access the first three root array elements by positional index, then recursively hash the selected elements. |
| `ondemand_key_lookup` | Iterate every root object element and look up named fields in source order (`records`: id/name/active/score; `strings`: key/value/repeat; `nested`: id/tags/meta plus nested fields), consuming and hashing values. Omitted for `numbers` (no object keys). |
| `typed_records` | Parse the `records` payload into an identical `std::vector<record>` and hash every record. |
| `dom_stringify`, `dom_stringify_to` | Serialize the prepared `records` generic DOM document (returning string or reusing output buffer). |
| `typed_stringify`, `typed_stringify_to` | Serialize the prepared `records` typed vector (returning string or reusing output buffer). |

### Fairness notes

- All libraries read the same payload bytes, use the same compiler flags and
  iteration/warmup counts, and compute the same shared checksum over consumed
  results inside the timed region. `result.ok`, checksum stability, and
  cross-library equality are all checked.
- simdjson DOM and on-demand parsers are reused across iterations as intended by
  simdjson's API. Its required `padded_string` is created once from the payload
  before timing and is byte-identical to the payload. The on-demand parser is
  rebound on every iteration via `parser.iterate(padded)`.
- Reflect and Glaze use fresh result objects per iteration (their idiomatic
  result-returning APIs); Reflect on-demand input is a plain `string_view` with no
  padding ceremony.
- Glaze v9.1.0 `glz::lazy_json` is truly lazy (no upfront index or validation).
  For `ondemand_parse`, Glaze additionally runs `glz::validate_json` so all three
  libraries validate the full input, then counts root elements; for traversal,
  index, and key lookup, Glaze scans on demand. Glaze lazy string access uses
  `get<std::string>()`, which unescapes (and allocates) escaped strings; Reflect
  decodes escaped strings into per-document scratch and keeps unescaped strings
  zero-copy; simdjson returns decoded `string_view` backed by its parser buffer.
- Generic DOM and on-demand numeric checksums normalize numbers to `double`
  because `glz::generic` stores all numbers as `double`; every payload number in
  this suite is exactly representable in `double` (typed records use exact
  `int64_t`).
- On-demand traversal hashes arrays/objects with start/end tags instead of a
  pre-counted size, so single-pass on-demand iterators do not need an extra full
  container scan. Positional indexing uses the first three root elements; simdjson
  single-pass `document.at` rewinds between positions, Reflect uses its tape index,
  and Glaze builds the lazy view's `index()` once per operation.
- Key lookup uses each library's idiomatic named-key access in source order:
  Reflect `operator[]` (stateless scan), simdjson `find_field` (ordered lookup),
  and Glaze lazy `operator[]` (scan from current position/object start).
- Reflect typed rows: `reflect DOM typed` parses DOM then extracts;
  `reflect ondemand typed` uses direct typed on-demand extraction; Glaze uses
  `glz::read_json`; simdjson uses `ondemand::parser::iterate` with manual extraction
  into the same `record` struct.
- No LTO is enabled for any library.

## Results (10 iterations, median, 262,144-byte target payloads)

| Bytes | Library | Mode | Payload | Min MiB/s | Median MiB/s | P95 MiB/s | Min ns/op | Median ns/op | P95 ns/op | Checksum | Stable |
| ---: | --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| 262150 | reflect DOM | dom_parse | records | 377.47 | 502.97 | 377.47 | 417448.0 | 497057.0 | 662326.0 | 4527 | yes |
| 262150 | simdjson DOM | dom_parse | records | 520.16 | 556.66 | 520.16 | 427266.0 | 449117.0 | 480636.0 | 4527 | yes |
| 262150 | glaze generic DOM | dom_parse | records | 67.75 | 75.61 | 67.75 | 2243432.0 | 3306414.5 | 3690080.0 | 4527 | yes |
| 262150 | reflect DOM | dom_parse_checksum | records | 262.36 | 281.68 | 262.36 | 866485.0 | 887540.0 | 952917.0 | 5007745767561004273 | yes |
| 262150 | simdjson DOM | dom_parse_checksum | records | 308.84 | 348.30 | 308.84 | 700226.0 | 717788.5 | 809499.0 | 5007745767561004273 | yes |
| 262150 | glaze generic DOM | dom_parse_checksum | records | 80.29 | 96.91 | 80.29 | 2559321.0 | 2579865.5 | 3113735.0 | 5007745767561004273 | yes |
| 262150 | reflect ondemand | ondemand_parse | records | 574.65 | 604.29 | 574.65 | 409694.0 | 413717.0 | 435061.0 | 4527 | yes |
| 262150 | simdjson ondemand | ondemand_parse | records | 1281.07 | 1419.45 | 1281.07 | 175507.0 | 176128.5 | 195154.0 | 4527 | yes |
| 262150 | glaze lazy | ondemand_parse | records | 417.43 | 421.36 | 417.43 | 582887.0 | 593336.0 | 598917.0 | 4527 | yes |
| 262150 | reflect ondemand | ondemand_traverse | records | 201.21 | 212.16 | 201.21 | 1172736.0 | 1178387.0 | 1242497.0 | 5177840867522671106 | yes |
| 262150 | simdjson ondemand | ondemand_traverse | records | 312.58 | 316.49 | 312.58 | 780385.0 | 789927.5 | 799801.0 | 5177840867522671106 | yes |
| 262150 | glaze lazy | ondemand_traverse | records | 160.44 | 162.87 | 160.44 | 1521657.0 | 1534972.0 | 1558265.0 | 5177840867522671106 | yes |
| 262150 | reflect ondemand | ondemand_index | records | 585.90 | 595.71 | 585.90 | 414152.0 | 419677.0 | 426706.0 | 6992363068338697937 | yes |
| 262150 | simdjson ondemand | ondemand_index | records | 1751.03 | 1895.26 | 1751.03 | 131786.0 | 131911.0 | 142776.0 | 6992363068338697937 | yes |
| 262150 | glaze lazy | ondemand_index | records | 777.48 | 914.68 | 777.48 | 249195.0 | 273324.5 | 321560.0 | 6992363068338697937 | yes |
| 262150 | reflect ondemand | ondemand_key_lookup | records | 209.86 | 214.22 | 209.86 | 1163139.0 | 1167055.5 | 1191311.0 | 12738924243972210101 | yes |
| 262150 | simdjson ondemand | ondemand_key_lookup | records | 481.50 | 600.70 | 481.50 | 391359.0 | 416191.0 | 519228.0 | 12738924243972210101 | yes |
| 262150 | glaze lazy | ondemand_key_lookup | records | 198.37 | 207.16 | 198.37 | 1187965.0 | 1206795.5 | 1260310.0 | 12738924243972210101 | yes |
| 262150 | reflect DOM typed | typed_records | records | 683.86 | 704.29 | 683.86 | 353800.0 | 354976.5 | 365582.0 | 1029167187392814099 | yes |
| 262150 | reflect ondemand typed | typed_records | records | 692.78 | 710.40 | 692.78 | 350523.0 | 351920.5 | 360873.0 | 1029167187392814099 | yes |
| 262150 | simdjson ondemand typed | typed_records | records | 494.52 | 518.23 | 494.52 | 470387.0 | 482420.0 | 505552.0 | 1029167187392814099 | yes |
| 262150 | glaze typed | typed_records | records | 549.30 | 570.60 | 549.30 | 431103.0 | 438142.0 | 455139.0 | 1029167187392814099 | yes |
| 262150 | reflect DOM | dom_stringify | records | 171.62 | 184.01 | 171.62 | 1328737.0 | 1358643.5 | 1456746.0 | 5891855090973859950 | yes |
| 262150 | glaze generic DOM | dom_stringify | records | 222.24 | 238.62 | 222.24 | 1027516.0 | 1047698.5 | 1124918.0 | 5891855090973859950 | yes |
| 262150 | reflect DOM | dom_stringify_to | records | 186.50 | 189.53 | 186.50 | 1315833.0 | 1319069.0 | 1340519.0 | 5891855090973859950 | yes |
| 262150 | glaze generic DOM | dom_stringify_to | records | 217.45 | 242.77 | 217.45 | 1009021.0 | 1029825.5 | 1149724.0 | 5891855090973859950 | yes |
| 262150 | reflect typed | typed_stringify | records | 260.26 | 270.36 | 260.26 | 913043.0 | 924699.0 | 960602.0 | 5891855090973859950 | yes |
| 262150 | glaze typed | typed_stringify | records | 454.51 | 461.87 | 454.51 | 533865.0 | 541289.5 | 550056.0 | 5891855090973859950 | yes |
| 262150 | reflect typed | typed_stringify_to | records | 270.00 | 272.82 | 270.00 | 909516.0 | 916373.5 | 925957.0 | 5891855090973859950 | yes |
| 262150 | glaze typed | typed_stringify_to | records | 462.16 | 470.33 | 462.16 | 524508.0 | 531556.5 | 540948.0 | 5891855090973859950 | yes |
| 262151 | reflect DOM | dom_parse | strings | 675.20 | 693.28 | 675.20 | 358298.0 | 360612.5 | 370270.0 | 3017 | yes |
| 262151 | simdjson DOM | dom_parse | strings | 1273.10 | 1356.34 | 1273.10 | 183863.0 | 184324.0 | 196376.0 | 3017 | yes |
| 262151 | glaze generic DOM | dom_parse | strings | 286.17 | 287.67 | 286.17 | 861406.0 | 869070.0 | 873629.0 | 3017 | yes |
| 262151 | reflect DOM | dom_parse_checksum | strings | 331.69 | 342.02 | 331.69 | 722057.0 | 730963.0 | 753745.0 | 17879853826724474342 | yes |
| 262151 | simdjson DOM | dom_parse_checksum | strings | 447.72 | 455.03 | 447.72 | 540328.0 | 549429.5 | 558401.0 | 17879853826724474342 | yes |
| 262151 | glaze generic DOM | dom_parse_checksum | strings | 184.59 | 185.84 | 184.59 | 1334619.0 | 1345303.5 | 1354425.0 | 17879853826724474342 | yes |
| 262151 | reflect ondemand | ondemand_parse | strings | 799.94 | 831.55 | 799.94 | 299147.0 | 300650.5 | 312533.0 | 3017 | yes |
| 262151 | simdjson ondemand | ondemand_parse | strings | 2349.49 | 2610.79 | 2349.49 | 95618.0 | 95759.0 | 106409.0 | 3017 | yes |
| 262151 | glaze lazy | ondemand_parse | strings | 576.93 | 591.10 | 576.93 | 419523.0 | 422948.5 | 433338.0 | 3017 | yes |
| 262151 | reflect ondemand | ondemand_traverse | strings | 216.04 | 219.43 | 216.04 | 1135367.0 | 1139354.5 | 1157248.0 | 54702907969133570 | yes |
| 262151 | simdjson ondemand | ondemand_traverse | strings | 403.12 | 422.67 | 403.12 | 579891.0 | 591487.5 | 620176.0 | 54702907969133570 | yes |
| 262151 | glaze lazy | ondemand_traverse | strings | 185.13 | 186.57 | 185.13 | 1332735.0 | 1339993.5 | 1350408.0 | 54702907969133570 | yes |
| 262151 | reflect ondemand | ondemand_index | strings | 759.52 | 828.09 | 759.52 | 299518.0 | 301908.0 | 329164.0 | 9452454913657429951 | yes |
| 262151 | simdjson ondemand | ondemand_index | strings | 2966.84 | 3366.73 | 2966.84 | 74159.0 | 74258.0 | 84267.0 | 9452454913657429951 | yes |
| 262151 | glaze lazy | ondemand_index | strings | 1295.44 | 1631.57 | 1295.44 | 148237.0 | 153231.0 | 192990.0 | 9452454913657429951 | yes |
| 262151 | reflect ondemand | ondemand_key_lookup | strings | 223.17 | 224.87 | 223.17 | 1108537.0 | 1111793.5 | 1120269.0 | 13879012146707133307 | yes |
| 262151 | simdjson ondemand | ondemand_key_lookup | strings | 634.71 | 652.10 | 634.71 | 382814.0 | 383385.0 | 393894.0 | 13879012146707133307 | yes |
| 262151 | glaze lazy | ondemand_key_lookup | strings | 221.11 | 222.63 | 221.11 | 1117504.0 | 1122988.5 | 1130669.0 | 13879012146707133307 | yes |
| 262156 | reflect DOM | dom_parse | numbers | 531.40 | 567.77 | 531.40 | 422548.0 | 440341.0 | 470477.0 | 31360 | yes |
| 262156 | simdjson DOM | dom_parse | numbers | 530.42 | 589.39 | 530.42 | 414684.0 | 424185.5 | 471349.0 | 31360 | yes |
| 262156 | glaze generic DOM | dom_parse | numbers | 294.66 | 295.20 | 294.66 | 837211.0 | 846929.0 | 848462.0 | 31360 | yes |
| 262156 | reflect DOM | dom_parse_checksum | numbers | 237.14 | 242.58 | 237.14 | 1005234.0 | 1030646.5 | 1054296.0 | 8208270015774997732 | yes |
| 262156 | simdjson DOM | dom_parse_checksum | numbers | 322.31 | 323.43 | 322.31 | 763474.0 | 772996.5 | 775676.0 | 8208270015774997732 | yes |
| 262156 | glaze generic DOM | dom_parse_checksum | numbers | 207.13 | 211.19 | 207.13 | 1117303.0 | 1183822.0 | 1207031.0 | 8208270015774997732 | yes |
| 262156 | reflect ondemand | ondemand_parse | numbers | 474.16 | 482.75 | 474.16 | 511894.0 | 517885.5 | 527273.0 | 31360 | yes |
| 262156 | simdjson ondemand | ondemand_parse | numbers | 1734.16 | 1947.98 | 1734.16 | 128159.0 | 128344.0 | 144169.0 | 31360 | yes |
| 262156 | glaze lazy | ondemand_parse | numbers | 546.03 | 556.64 | 546.03 | 442485.0 | 449147.5 | 457874.0 | 31360 | yes |
| 262156 | reflect ondemand | ondemand_traverse | numbers | 150.23 | 154.34 | 150.23 | 1601506.0 | 1619875.0 | 1664203.0 | 901189939629919736 | yes |
| 262156 | simdjson ondemand | ondemand_traverse | numbers | 347.13 | 349.32 | 347.13 | 706136.0 | 715714.0 | 720233.0 | 901189939629919736 | yes |
| 262156 | glaze lazy | ondemand_traverse | numbers | 169.31 | 173.55 | 169.31 | 1433101.0 | 1440566.0 | 1476614.0 | 901189939629919736 | yes |
| 262156 | reflect ondemand | ondemand_index | numbers | 477.09 | 486.00 | 477.09 | 501145.0 | 514429.0 | 524037.0 | 15322755650784566355 | yes |
| 262156 | simdjson ondemand | ondemand_index | numbers | 2335.70 | 2532.30 | 2335.70 | 98554.0 | 98729.0 | 107039.0 | 15322755650784566355 | yes |
| 262156 | glaze lazy | ondemand_index | numbers | 1325.25 | 1395.78 | 1325.25 | 178864.0 | 179119.0 | 188652.0 | 15322755650784566355 | yes |
| 262178 | reflect DOM | dom_parse | nested | 458.62 | 462.99 | 458.62 | 529718.0 | 540037.0 | 545187.0 | 1994 | yes |
| 262178 | simdjson DOM | dom_parse | nested | 646.76 | 684.21 | 646.76 | 364099.0 | 365431.5 | 386591.0 | 1994 | yes |
| 262178 | glaze generic DOM | dom_parse | nested | 144.34 | 150.55 | 144.34 | 1645959.0 | 1660832.0 | 1732250.0 | 1994 | yes |
| 262178 | reflect DOM | dom_parse_checksum | nested | 196.82 | 208.02 | 196.82 | 1177786.0 | 1201986.0 | 1270359.0 | 2134034218392299113 | yes |
| 262178 | simdjson DOM | dom_parse_checksum | nested | 292.33 | 295.07 | 292.33 | 831090.0 | 847360.0 | 855315.0 | 2134034218392299113 | yes |
| 262178 | glaze generic DOM | dom_parse_checksum | nested | 105.69 | 107.92 | 105.69 | 2298355.0 | 2316885.0 | 2365631.0 | 2134034218392299113 | yes |
| 262178 | reflect ondemand | ondemand_parse | nested | 481.15 | 524.49 | 481.15 | 454858.0 | 476719.0 | 519659.0 | 1994 | yes |
| 262178 | simdjson ondemand | ondemand_parse | nested | 1137.39 | 1240.48 | 1137.39 | 201125.0 | 201561.0 | 219830.0 | 1994 | yes |
| 262178 | glaze lazy | ondemand_parse | nested | 363.24 | 365.99 | 363.24 | 672243.0 | 683164.0 | 688334.0 | 1994 | yes |
| 262178 | reflect ondemand | ondemand_traverse | nested | 181.33 | 182.81 | 181.33 | 1364935.0 | 1367745.0 | 1378851.0 | 7601779604369431894 | yes |
| 262178 | simdjson ondemand | ondemand_traverse | nested | 279.97 | 281.26 | 279.97 | 878117.0 | 888982.5 | 893075.0 | 7601779604369431894 | yes |
| 262178 | glaze lazy | ondemand_traverse | nested | 121.80 | 123.11 | 121.80 | 2028102.0 | 2030906.5 | 2052728.0 | 7601779604369431894 | yes |
| 262178 | reflect ondemand | ondemand_index | nested | 536.60 | 541.12 | 536.60 | 455499.0 | 462061.5 | 465959.0 | 3734584065072376360 | yes |
| 262178 | simdjson ondemand | ondemand_index | nested | 1540.16 | 1628.33 | 1540.16 | 153256.0 | 153551.0 | 162342.0 | 3734584065072376360 | yes |
| 262178 | glaze lazy | ondemand_index | nested | 970.92 | 1030.12 | 970.92 | 242131.0 | 242722.5 | 257520.0 | 3734584065072376360 | yes |
| 262178 | reflect ondemand | ondemand_key_lookup | nested | 196.96 | 200.44 | 196.96 | 1241164.0 | 1247421.0 | 1269467.0 | 10468646241902388963 | yes |
| 262178 | simdjson ondemand | ondemand_key_lookup | nested | 488.11 | 556.89 | 488.11 | 448126.0 | 448977.5 | 512245.0 | 10468646241902388963 | yes |
| 262178 | glaze lazy | ondemand_key_lookup | nested | 163.40 | 164.07 | 163.40 | 1515806.0 | 1523981.5 | 1530183.0 | 10468646241902388963 | yes |

## Summary (`records`, median MiB/s)

| Operation | Reflect | simdjson v5.5.0 | Glaze v9.1.0 |
| --- | ---: | ---: | ---: |
| Generic DOM parse | 502.97 | 556.66 | 75.61 |
| DOM parse + checksum | 281.68 | 348.30 | 96.91 |
| On-demand parse/index | 604.29 | 1419.45 | 421.36 |
| On-demand traverse | 212.16 | 316.49 | 162.87 |
| On-demand index [0..2] | 595.71 | 1895.26 | 914.68 |
| On-demand key lookup | 214.22 | 600.70 | 207.16 |
| Typed vector<record> parse | 710.40 | 518.23 | 570.60 |
| DOM stringify | 184.01 | - | 238.62 |
| Typed stringify | 270.36 | - | 461.87 |

## Observations

- Reflect on-demand typed extraction is the strongest on-demand row on `records`;
  the remaining gaps are on-demand parse/traverse/key lookup and nested traversal.
- Glaze `lazy_json` is competitive on truly lazy traversal and indexing but does not
  build an upfront index or validate eagerly; its key lookup on escaped strings
  pays unescape allocation per string. simdjson remains fastest on parse/index,
  traversal, indexing, and key lookup across all payloads.
- Reflect DOM beats Glaze generic DOM on every `dom_parse` and
  `dom_parse_checksum` row, is nearly level with simdjson on `numbers` parse
  (567.8 vs 589.4 MiB/s), and lags simdjson most on `strings`/`nested` parse and
  DOM checksum traversal.
- On-demand: Reflect is about 2.3x behind simdjson on `records` parse/index
  (604 vs 1419 MiB/s), about 1.5x behind on traversal (212 vs 316), about 2.8x
  behind on key lookup (214 vs 601), and about 3.2x behind on positional indexing
  (596 vs 1895). Reflect on-demand typed extraction leads both libraries on
  `records` (710 vs 518 simdjson / 571 Glaze MiB/s). Reflect typed stringify is
  about 1.7x behind Glaze typed stringify (270 vs 462 MiB/s).
- Main remaining Reflect bottlenecks: per-token validation/tape building in
  `ondemand::parse`, linear object member scans in key lookup and iteration,
  per-escaped-string decode/cache allocation in traversal, and serializer
  throughput relative to Glaze typed stringify.

## Reproduce

```bash
cmake -S . -B /tmp/reflect-build/wave4-bench -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_COMPILER=g++-16 \
  -DCMAKE_CXX_FLAGS="-fno-builtin-memcpy" \
  -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -march=native" \
  -DREFLECT_WARNINGS_AS_ERRORS=ON \
  -DREFLECT_BUILD_TESTS=OFF \
  -DREFLECT_BUILD_EXAMPLES=OFF \
  -DREFLECT_BUILD_BENCHMARKS=ON \
  -DREFLECT_COMPARE_DEPS_DIR=/tmp/bench-deps-pinned
cmake --build /tmp/reflect-build/wave4-bench \
  --target reflect_bench_against_libs --parallel 2
/tmp/reflect-build/wave4-bench/benchmarks/reflect_bench_against_libs \
  --iterations 10 --bytes 262144
# or through the reproducible script (clones pinned tags when deps are absent):
COMPARE_DEPS_DIR=/tmp/bench-deps-pinned \
  bash scripts/ci/run_external_compare.sh --iterations 10 --bytes 262144
# multi-size JSON Lines:
/tmp/reflect-build/wave4-bench/benchmarks/reflect_bench_against_libs \
  --iterations 10 --sizes 65536,262144,1048576 --json
```

The executable exits non-zero if any library fails, if a checksum is unstable, or if
any library's checksum differs from the first library for the same mode/payload/size.
