# Changelog

All notable changes to Reflect are recorded here. Dates are UTC.

## Unreleased

### Added

- **api, build, ci, docs, json, parser, serializer, tests, tooling:** Design ReflectSan and add opt-in runtime, hooks, and tooling ([#84](https://github.com/wilkolbrzym/reflect/pull/84)).
- **api, docs, json, parser, tests, tooling:** Add decode and builder witness hooks ([#180](https://github.com/wilkolbrzym/reflect/pull/180)).
- **api, docs, json, tests, tooling:** Add mark history witness and C ABI witness hooks ([#216](https://github.com/wilkolbrzym/reflect/pull/216)).
- **api, build, ci, docs, json, tests, tooling:** Add JSON Pointer token and lookup API ([#242](https://github.com/wilkolbrzym/reflect/pull/242)).
- **api, docs, json, reflection, tests:** Add checked value accessors and JSON pointer builders ([#226](https://github.com/wilkolbrzym/reflect/pull/226)).
- **build, ci, docs, tests, tooling:** Add optional Clang pass plugin prototype ([#217](https://github.com/wilkolbrzym/reflect/pull/217)).
- **build, ci, docs, tests, tooling:** Extend Clang pass prototype to signed overflow and shifts ([#235](https://github.com/wilkolbrzym/reflect/pull/235)).
- **api, build, ci, docs, json, parser, performance, tests, tooling:** Add padded input types and stateful DOM parser facade ([#214](https://github.com/wilkolbrzym/reflect/pull/214)).
- **api, ci, docs, json, tests, tooling:** Add on-demand JSON Pointer queries and token-sequence setters ([#305](https://github.com/wilkolbrzym/reflect/pull/305)).
- **api, docs, json, reflection, tests:** Add DOM iteration views and diagnostic helpers ([#211](https://github.com/wilkolbrzym/reflect/pull/211)).
- **api, build, ci, docs, json, tests, tooling:** Add unified cross-format facade over engine format contract ([#213](https://github.com/wilkolbrzym/reflect/pull/213)).
- **api, build, ci, docs, json, tests, tooling:** Add on-demand and stream framing adapters to reflect.format ([#228](https://github.com/wilkolbrzym/reflect/pull/228)).
- **api, diagnostics, docs, json, serializer, tests:** Add write-option validation and error location helpers ([#600](https://github.com/wilkolbrzym/reflect/pull/600)).
- **api, docs, json, tests:** Complete reflect.json.dom parser overload matrix ([#604](https://github.com/wilkolbrzym/reflect/pull/604)).
- **api, docs, json, reflection, tests:** Complete checked-access forwarding parity for DOM and owning_document ([#603](https://github.com/wilkolbrzym/reflect/pull/603)).

### Changed

- **serializer, simd, tests:** Performance: Use AVX2 plain-run scan in string escaping ([#81](https://github.com/wilkolbrzym/reflect/pull/81)).
- **simd, tests:** Performance: Streamline dispatch fast path and cover clear/resolve entries ([#95](https://github.com/wilkolbrzym/reflect/pull/95)).
- **ci:** CI: Grant auto-label workflow pull request write permission ([#92](https://github.com/wilkolbrzym/reflect/pull/92)).
- **json, performance, tests:** Performance: Dispatch long string scans to SIMD ([#94](https://github.com/wilkolbrzym/reflect/pull/94)).
- **docs, repo:** Docs: Treat automated review comments as advisory ([#99](https://github.com/wilkolbrzym/reflect/pull/99)).
- **ci, docs, repo:** Docs: Open pull requests when starting work on issues ([#101](https://github.com/wilkolbrzym/reflect/pull/101)).
- **json, parser, performance, simd:** Performance: Accelerate string and number validation ([#80](https://github.com/wilkolbrzym/reflect/pull/80)).
- **ci, docs, tests, tooling:** CI: Configure review-only CodeRabbit guidance and advisory review policy ([#100](https://github.com/wilkolbrzym/reflect/pull/100)).
- **ci, json, performance, tests, tooling:** Performance: Bench: add deterministic JSON Patch benchmark coverage ([#83](https://github.com/wilkolbrzym/reflect/pull/83)).
- **json, parser, tests:** Performance: Reduce DOM duplicate key scans and integer digit work ([#102](https://github.com/wilkolbrzym/reflect/pull/102)).
- **performance, serializer, tests:** Performance: Audit stringify and clean throughput ([#103](https://github.com/wilkolbrzym/reflect/pull/103)).
- **docs, json, performance, tests:** Performance: Cache object lookups and positional indexing ([#104](https://github.com/wilkolbrzym/reflect/pull/104)).
- **json, performance, tests:** Performance: Streamline lazy on-demand scan pipeline ([#105](https://github.com/wilkolbrzym/reflect/pull/105)).
- **ci, docs, tests, tooling:** CI: Add fail-closed CI gate, manifest, and adaptive test budgets ([#108](https://github.com/wilkolbrzym/reflect/pull/108)).
- **simd, tests:** Performance: Optimize AVX2 scanning kernels ([#110](https://github.com/wilkolbrzym/reflect/pull/110)).
- **performance, serializer, tests:** Performance: Scan escaped strings and keys with SIMD ([#111](https://github.com/wilkolbrzym/reflect/pull/111)).
- **json, performance, tests:** Performance: Optimize minify, prune, shape, and canonical paths ([#113](https://github.com/wilkolbrzym/reflect/pull/113)).
- **json, performance, tests:** Performance: Optimize stream and validation throughput ([#114](https://github.com/wilkolbrzym/reflect/pull/114)).
- **ci, docs, tests, tooling:** CI: Wire adaptive fuzz and stress budgets into workflows ([#126](https://github.com/wilkolbrzym/reflect/pull/126)).
- **api, json, performance, tests:** Performance: Optimize arena growth for large documents ([#115](https://github.com/wilkolbrzym/reflect/pull/115)).
- **json, lexer, tests:** Performance: Optimize lexer scanning throughput ([#116](https://github.com/wilkolbrzym/reflect/pull/116)).
- **json, performance, tests:** Performance: Optimize merge, pretty, and prune fallback paths ([#133](https://github.com/wilkolbrzym/reflect/pull/133)).
- **json, performance, reflection, tests:** Performance: Reduce typed conversion and builder allocation overhead ([#119](https://github.com/wilkolbrzym/reflect/pull/119)).
- **api, json, performance, tests:** Performance: Streamline JSON Patch conversion and diff hot paths ([#125](https://github.com/wilkolbrzym/reflect/pull/125)).
- **ci, docs:** Docs: Remove CodeRabbit configuration and references ([#165](https://github.com/wilkolbrzym/reflect/pull/165)).
- **docs, json, tests:** Tests: Expand stream and validation edge coverage ([#162](https://github.com/wilkolbrzym/reflect/pull/162)).
- **ci, docs, tests, tooling:** CI: Calibrate adaptive budgets and verify timeout wiring ([#158](https://github.com/wilkolbrzym/reflect/pull/158)).
- **ci, docs, tooling:** CI: Make canary cadence and release kind configurable ([#170](https://github.com/wilkolbrzym/reflect/pull/170)).
- **ci, repo:** Chore: Add todo: later deferred-work label ([#188](https://github.com/wilkolbrzym/reflect/pull/188)).
- **numbers, simd, tests:** Performance: Streamline integer parsing and dispatch kernels ([#128](https://github.com/wilkolbrzym/reflect/pull/128)).
- **docs:** Docs: Document reflection depth and file IO limits ([#190](https://github.com/wilkolbrzym/reflect/pull/190)).
- **build, json, tests:** Build: Support 32-bit x86 SSE2 build and tests ([#189](https://github.com/wilkolbrzym/reflect/pull/189)).
- **json, performance, tests:** Performance: Streamline stage1 and stage2 hot paths ([#129](https://github.com/wilkolbrzym/reflect/pull/129)).
- **docs, performance:** Docs: Refresh performance snapshot for 2026-12-24 ([#195](https://github.com/wilkolbrzym/reflect/pull/195)).
- **performance, serializer, tests:** Performance: Streamline serializer number and formatting hot paths ([#131](https://github.com/wilkolbrzym/reflect/pull/131)).
- **json, performance, tests:** Performance: Streamline stream and validation hot paths ([#135](https://github.com/wilkolbrzym/reflect/pull/135)).
- **json, parser, tests:** Performance: Streamline DOM parser hot paths ([#121](https://github.com/wilkolbrzym/reflect/pull/121)).
- **docs, json, performance, tests:** Performance: Streamline lookup and traversal caches ([#123](https://github.com/wilkolbrzym/reflect/pull/123)).
- **ci, docs, tests, tooling:** CI: Schedule canary releases hourly with main-move recovery ([#209](https://github.com/wilkolbrzym/reflect/pull/209)).
- **json, performance, serializer, simd, tests:** Performance: Optimize string escape scanning and writing ([#225](https://github.com/wilkolbrzym/reflect/pull/225)).
- **json, tests:** Performance: Streamline JSON Patch conversion and diff hot paths ([#238](https://github.com/wilkolbrzym/reflect/pull/238)).
- **json, lexer, tests:** Performance: Streamline lexer scanning hot paths ([#239](https://github.com/wilkolbrzym/reflect/pull/239)).
- **json, reflection, tests:** Performance: Streamline reflected conversion hot paths ([#241](https://github.com/wilkolbrzym/reflect/pull/241)).
- **api, json, numbers, parser, performance, tests:** Performance: Add fast decimal double parser with Eisel-Lemire scaling ([#222](https://github.com/wilkolbrzym/reflect/pull/222)).
- **build, ci, docs, json, parser, simd, tests, tooling:** Tests: Exercise compiled AVX2 scanner and parser fast paths ([#183](https://github.com/wilkolbrzym/reflect/pull/183)).
- **json, tests:** Performance: Streamline JSON Patch diff and apply hot paths ([#249](https://github.com/wilkolbrzym/reflect/pull/249)).
- **json, reflection, tests:** Performance: Streamline reflected parse and conversion paths ([#251](https://github.com/wilkolbrzym/reflect/pull/251)).
- **api, docs, json, performance, tests:** Performance: Add ordered object lookup cursor ([#187](https://github.com/wilkolbrzym/reflect/pull/187)).
- **json, tests:** Performance: Streamline typed JSON builder construction and file IO paths ([#261](https://github.com/wilkolbrzym/reflect/pull/261)).
- **json, reflection, tests:** Performance: Reduce inherited object extraction allocations and key scans ([#260](https://github.com/wilkolbrzym/reflect/pull/260)).
- **json, tests:** Performance: Apply JSON Patch directly over engine values ([#262](https://github.com/wilkolbrzym/reflect/pull/262)).
- **json, lexer, tests:** Performance: Fix DOM parse layout regression from lexer scan changes ([#259](https://github.com/wilkolbrzym/reflect/pull/259)).
- **api, docs, json, performance, tests:** Performance: Trim parse overhead and hot field access paths ([#245](https://github.com/wilkolbrzym/reflect/pull/245)).
- **docs, json, performance, simd, tests, unicode:** Performance: Add SIMD UTF-8 validation kernel and scanner integration ([#218](https://github.com/wilkolbrzym/reflect/pull/218)).
- **ci, docs, tests, tooling:** CI: Wire ReflectSan witness budgets and align sanitize plans ([#204](https://github.com/wilkolbrzym/reflect/pull/204)).
- **build, json, performance, tests:** Performance: Add tiny-document fast paths and streamline streaming validation ([#299](https://github.com/wilkolbrzym/reflect/pull/299)).
- **build, ci, docs, tests, tooling:** CI: Add opt-in ReflectSan full/fuzz workflow and calibrate budgets ([#224](https://github.com/wilkolbrzym/reflect/pull/224)).
- **api, json, parser, performance, tests:** Performance: Reduce small-document parse latency and avoid large-document probes ([#309](https://github.com/wilkolbrzym/reflect/pull/309)).
- **docs, json, performance, tests:** Performance: Reuse mutable array and object slots for JSON Patch edits ([#310](https://github.com/wilkolbrzym/reflect/pull/310)).
- **ci, tests:** CI: Instrument fuzz targets for libFuzzer coverage ([#316](https://github.com/wilkolbrzym/reflect/pull/316)).
- **api, build, ci, docs, json, parser, performance, tests, tooling:** Performance: Add borrowed DOM parse and reusable parse buffers ([#229](https://github.com/wilkolbrzym/reflect/pull/229)).
- **json, performance, tests:** Performance: Speed up non-newline stream framing ([#257](https://github.com/wilkolbrzym/reflect/pull/257)).
- **docs:** Docs: Make usage snippets compile as shown ([#386](https://github.com/wilkolbrzym/reflect/pull/386)).
- **json, performance, serializer, tests:** Performance: Streamline serializer integer writing and small stringify latency ([#301](https://github.com/wilkolbrzym/reflect/pull/301)).
- **api, json, performance, reflection, tests:** Performance: Close scalar float and double parse gap ([#303](https://github.com/wilkolbrzym/reflect/pull/303)).
- **docs:** Docs: Align ReflectSan report contract with implementation ([#401](https://github.com/wilkolbrzym/reflect/pull/401)).
- **ci, docs:** Docs: Align witness overhead range with benchmark matrix ([#403](https://github.com/wilkolbrzym/reflect/pull/403)).
- **ci, docs, tooling:** Docs: Update ReflectSan implemented and proposed status ([#414](https://github.com/wilkolbrzym/reflect/pull/414)).
- **json, performance, simd, tests:** Performance: Optimize digit parsing, AVX2 classification, and whitespace skipping ([#314](https://github.com/wilkolbrzym/reflect/pull/314)).
- **json, performance, tests:** Performance: Reduce shape inference allocations with a flat arena ([#307](https://github.com/wilkolbrzym/reflect/pull/307)).
- **json, performance, tests:** Performance: Streamline clean canonical, merge, and small-document paths ([#308](https://github.com/wilkolbrzym/reflect/pull/308)).
- **docs, json, parser, performance, tests:** Performance: Add direct small-document validation path and streamline newline setup ([#312](https://github.com/wilkolbrzym/reflect/pull/312)).
- **api, docs, json, performance, tests:** Performance: Publish positional cache entries lock-free for at and rewind ([#311](https://github.com/wilkolbrzym/reflect/pull/311)).
- **json, performance, tests:** Performance: Accelerate newline framing scans and build cleanly under GCC 16 ([#313](https://github.com/wilkolbrzym/reflect/pull/313)).
- **api, json, parser, tests:** Performance: Reduce small-document parse overhead and C++26 zero-fill latency ([#298](https://github.com/wilkolbrzym/reflect/pull/298)).
- **api, json, tests:** Performance: Reduce small builder allocation churn ([#304](https://github.com/wilkolbrzym/reflect/pull/304)).
- **docs:** Docs: Document reflect.json.dom across API and layout guides ([#416](https://github.com/wilkolbrzym/reflect/pull/416)).
- **api, build, ci, docs, json, performance, tests, tooling:** Performance: Add lazy stage1 cursor and lazy on-demand views ([#300](https://github.com/wilkolbrzym/reflect/pull/300)).
- **build, ci, docs, json, performance, serializer, tests, tooling:** Performance: Streamline float and small/pretty serialization latency ([#297](https://github.com/wilkolbrzym/reflect/pull/297)).
- **json, performance, tests:** Performance: Build JSON Patch diff paths lazily for unchanged subtrees ([#326](https://github.com/wilkolbrzym/reflect/pull/326)).
- **ci, tooling:** CI: Enforce standard free GitHub-hosted runner labels ([#447](https://github.com/wilkolbrzym/reflect/pull/447)).
- **api, json, performance, tests:** Performance: Eliminate staged tree allocations in large builder construction ([#320](https://github.com/wilkolbrzym/reflect/pull/320)).
- **json, performance, tests:** Performance: Vectorize minify whitespace compaction ([#186](https://github.com/wilkolbrzym/reflect/pull/186)).
- **api, docs, json, parser, performance, tests:** Performance: Speed up DOM object key lookup ([#219](https://github.com/wilkolbrzym/reflect/pull/219)).
- **json, parser, performance, simd:** Performance: Append stage2 tokens without zero-filling tape ([#221](https://github.com/wilkolbrzym/reflect/pull/221)).
- **docs:** Docs: Clarify API reference index and refresh test metrics ([#539](https://github.com/wilkolbrzym/reflect/pull/539)).
- **docs:** Docs: Align architecture and design docs with implementation ([#527](https://github.com/wilkolbrzym/reflect/pull/527)).
- **docs:** Docs: Align lazy scan contract with implementation ([#532](https://github.com/wilkolbrzym/reflect/pull/532)).
- **docs:** Docs: Align validate_many, owning_document, and sanitize contracts ([#535](https://github.com/wilkolbrzym/reflect/pull/535)).
- **docs:** Docs: Define module ABI and class layout policy ([#542](https://github.com/wilkolbrzym/reflect/pull/542)).
- **docs:** Docs: Align usage index, ReflectSan surface, and design contracts ([#547](https://github.com/wilkolbrzym/reflect/pull/547)).
- **docs:** Docs: Correct API overview and module maps ([#540](https://github.com/wilkolbrzym/reflect/pull/540)).
- **docs, repo:** Docs: Align contribution policies and JSON contracts ([#550](https://github.com/wilkolbrzym/reflect/pull/550)).
- **docs:** Docs: Refresh test metrics and on-demand cache description ([#554](https://github.com/wilkolbrzym/reflect/pull/554)).
- **docs:** Docs: Fix usage and error contract documentation ([#522](https://github.com/wilkolbrzym/reflect/pull/522)).
- **docs:** Docs: Require maintainer commit authorship ([#559](https://github.com/wilkolbrzym/reflect/pull/559)).
- **api, docs, json, tests:** Docs: Fix builder storage contracts and module inventory ([#529](https://github.com/wilkolbrzym/reflect/pull/529)).
- **docs:** Docs: Document escape block and escape run helpers ([#562](https://github.com/wilkolbrzym/reflect/pull/562)).
- **build, docs, json, reflection, simd, tests:** Tests: Close stability coverage gaps ([#541](https://github.com/wilkolbrzym/reflect/pull/541)).
- **api, build, ci, docs, json, lexer, parser, simd, tests, tooling:** Build: Add MSVC portability guards and fallbacks ([#543](https://github.com/wilkolbrzym/reflect/pull/543)).
- **api, build, tests:** Tests: Cover witness fatal and fuzz allocation failures ([#549](https://github.com/wilkolbrzym/reflect/pull/549)).
- **ci, docs, repo, tooling:** CI: Add deterministic fail-closed automerge pipeline ([#561](https://github.com/wilkolbrzym/reflect/pull/561)).
- **ci, docs, json, tooling:** CI: Align selector and manifest test plans ([#516](https://github.com/wilkolbrzym/reflect/pull/516)).
- **build, ci, docs, json, tests, tooling:** Tests: Add deterministic conformance corpus ([#564](https://github.com/wilkolbrzym/reflect/pull/564)).
- **ci, docs, json, tooling:** Docs: Reconcile repository metadata, labels, and test selection ([#526](https://github.com/wilkolbrzym/reflect/pull/526)).
- **build, simd:** Build: Add install/export rules and CMake package config ([#402](https://github.com/wilkolbrzym/reflect/pull/402)).
- **ci, docs, json, repo, tooling:** CI: Add format-scoped test labels and engine boundary rules ([#565](https://github.com/wilkolbrzym/reflect/pull/565)).
- **docs:** Docs: Reconcile move lifetime, references, and benchmark snapshot ([#568](https://github.com/wilkolbrzym/reflect/pull/568)).
- **docs:** Docs: Refresh ReflectSan implementation status ([#584](https://github.com/wilkolbrzym/reflect/pull/584)).
- **build, docs, tests:** Build: Document and test installed package consumers ([#577](https://github.com/wilkolbrzym/reflect/pull/577)).
- **build, ci, docs, performance, tooling:** Build: Bump Jsonifier to v1.1.0 ([#576](https://github.com/wilkolbrzym/reflect/pull/576)).
- **docs, json, parser, performance, simd, tests:** Performance: Consume padded tail padding in parser and scanner loads ([#585](https://github.com/wilkolbrzym/reflect/pull/585)).
- **docs, json, reflection, tests:** Performance: Hash colliding reflected field names in typed dispatch ([#587](https://github.com/wilkolbrzym/reflect/pull/587)).
- **api, tests:** Performance: Trim redundant handle checks in DOM key lookup ([#590](https://github.com/wilkolbrzym/reflect/pull/590)).
- **api, docs:** Docs: Document DOM and builder allocation contract ([#602](https://github.com/wilkolbrzym/reflect/pull/602)).
- **api, docs:** Docs: Add API ergonomics review and recommended patterns ([#598](https://github.com/wilkolbrzym/reflect/pull/598)).
- **api, build, json, simd:** Chore: Trim unused standard includes from modules ([#607](https://github.com/wilkolbrzym/reflect/pull/607)).
- **ci, tests, tooling:** CI: Cover C, header, and CMake files in style check ([#570](https://github.com/wilkolbrzym/reflect/pull/570)).
- **build, docs, json, reflection, tests:** Performance: Reduce compile-time metadata evaluation ([#610](https://github.com/wilkolbrzym/reflect/pull/610)).
- **api, docs, json, parser, tests:** Performance: Avoid duplicate member writes for nested DOM objects ([#613](https://github.com/wilkolbrzym/reflect/pull/613)).
- **docs, tooling:** Docs: Align API status with implemented CLI and CI ([#589](https://github.com/wilkolbrzym/reflect/pull/589)).
- **ci, tooling:** CI: Avoid duplicate benchmark step summaries ([#612](https://github.com/wilkolbrzym/reflect/pull/612)).
- **ci, tooling:** CI: Extend determinism checks to C++ implementation units ([#581](https://github.com/wilkolbrzym/reflect/pull/581)).
- **docs, json, performance, tests:** Performance: Replace handle refcounts with generation-tagged control slots ([#592](https://github.com/wilkolbrzym/reflect/pull/592)).

### Fixed

- **api, docs, json, numbers, reflection, serializer, tests:** DOM/on-demand pointer and unsigned contracts plus stringify_to nested aliasing ([#82](https://github.com/wilkolbrzym/reflect/pull/82)).
- **build, ci, performance, tests, tooling:** Build comparison harness without external deps ([#136](https://github.com/wilkolbrzym/reflect/pull/136)).
- **json, serializer, tests:** Stabilize serializer, clean, patch, and stream paths ([#139](https://github.com/wilkolbrzym/reflect/pull/139)).
- **api, json, tests:** Stabilize engine and on-demand paths ([#140](https://github.com/wilkolbrzym/reflect/pull/140)).
- **json, parser, tests:** Stabilize parser, scanner, and lexer fast paths ([#142](https://github.com/wilkolbrzym/reflect/pull/142)).
- **json, reflection, tests:** Stabilize reflection, builder, and IO paths ([#151](https://github.com/wilkolbrzym/reflect/pull/151)).
- **simd, tests:** Harden SIMD portability and kernel bounds ([#150](https://github.com/wilkolbrzym/reflect/pull/150)).
- **json, tests:** Avoid recursive node destruction and copying ([#163](https://github.com/wilkolbrzym/reflect/pull/163)).
- **json, tests:** Bound typed extraction error fallback ([#164](https://github.com/wilkolbrzym/reflect/pull/164)).
- **build, ci, docs, tests, tooling:** Harden runtime, C ABI, and CLI edge cases ([#161](https://github.com/wilkolbrzym/reflect/pull/161)).
- **json, lexer, parser, tests:** Remove byte-order assumptions from format scanners ([#171](https://github.com/wilkolbrzym/reflect/pull/171)).
- **api, docs, json, tests:** Synchronize lazy lookup caches for shared documents ([#168](https://github.com/wilkolbrzym/reflect/pull/168)).
- **json, reflection, tests:** Harden reflection traversal and file IO ([#169](https://github.com/wilkolbrzym/reflect/pull/169)).
- **simd, tests:** Guard SSE2 dispatch on 32-bit x86 ([#176](https://github.com/wilkolbrzym/reflect/pull/176)).
- **ci, tests, tooling:** Exclude release job check run from main verification ([#231](https://github.com/wilkolbrzym/reflect/pull/231)).
- **api, ci, docs, tests, tooling:** Own report entry text and validate C ABI enums ([#185](https://github.com/wilkolbrzym/reflect/pull/185)).
- **build, ci, docs, tests, tooling:** Handle versioned GCC flags and run on-demand TSan tests ([#202](https://github.com/wilkolbrzym/reflect/pull/202)).
- **build, json, tests:** Construct builder root without optional::emplace ([#295](https://github.com/wilkolbrzym/reflect/pull/295)).
- **api, build, ci, docs, json, parser, reflection, serializer, tests, tooling:** Harden deep extraction, IO errors, duplicate fields, and builder limits ([#315](https://github.com/wilkolbrzym/reflect/pull/315)).
- **json, serializer, tests:** Load SWAR words in little-endian lane order ([#327](https://github.com/wilkolbrzym/reflect/pull/327)).
- **api, build, docs, tests, tooling:** Keep noexcept validators allocation-free ([#354](https://github.com/wilkolbrzym/reflect/pull/354)).
- **api, build, docs, json, tests:** Harden lazy scan cursor and allocation failure paths ([#519](https://github.com/wilkolbrzym/reflect/pull/519)).
- **api, docs, reflection, serializer:** Add fallible enum serialization contract ([#533](https://github.com/wilkolbrzym/reflect/pull/533)).
- **api, tests, tooling:** Re-export the core API from the sanitize umbrella ([#353](https://github.com/wilkolbrzym/reflect/pull/353)).
- **ci, docs, tooling:** Classify markdown paths as documentation ([#548](https://github.com/wilkolbrzym/reflect/pull/548)).
- **api, docs, tests, tooling:** Freeze and document the C ABI report capacity ([#366](https://github.com/wilkolbrzym/reflect/pull/366)).
- **api, build, docs, json, tests:** Latch conversion exceptions for embedded DOM values ([#365](https://github.com/wilkolbrzym/reflect/pull/365)).
- **api, build, docs, json, tests:** Avoid terminating on allocation failure in noexcept lookups ([#368](https://github.com/wilkolbrzym/reflect/pull/368)).
- **api, build, docs, tests:** Contain exceptions in replay artifact writer ([#379](https://github.com/wilkolbrzym/reflect/pull/379)).
- **build, ci, tests:** Pass empty option layer to fuzz environment resolution ([#385](https://github.com/wilkolbrzym/reflect/pull/385)).
- **docs, serializer, tests:** Validate options on typed stringify paths ([#546](https://github.com/wilkolbrzym/reflect/pull/546)).
- **json, tests:** Make temporary directories unique across processes ([#545](https://github.com/wilkolbrzym/reflect/pull/545)).
- **docs, tooling:** Bound and validate reflectsan inspect input files ([#388](https://github.com/wilkolbrzym/reflect/pull/388)).
- **build, ci, docs, performance, tooling:** Pair C/C++ compilers in presets and fix aarch64 toolchain ([#514](https://github.com/wilkolbrzym/reflect/pull/514)).
- **ci, docs, tooling:** Harden release and changelog automation races ([#528](https://github.com/wilkolbrzym/reflect/pull/528)).
- **api, docs, tests, tooling:** Bump C ABI version to 2 ([#530](https://github.com/wilkolbrzym/reflect/pull/530)).
- **api, docs, json, parser, tests:** Align depth diagnostics and bound error location work ([#538](https://github.com/wilkolbrzym/reflect/pull/538)).
- **build, ci, performance, simd, tests, tooling:** Harden CMake flags, SIMD exports, and ReflectSan C++17 ([#523](https://github.com/wilkolbrzym/reflect/pull/523)).
- **api, build, docs, json, reflection, simd, tests:** Handle builder allocation failures safely ([#525](https://github.com/wilkolbrzym/reflect/pull/525)).
- **ci, tooling:** Accept manual benchmark runs for PR head gates ([#390](https://github.com/wilkolbrzym/reflect/pull/390)).
- **api, docs, tests, tooling:** Stage replay artifacts before publishing ([#536](https://github.com/wilkolbrzym/reflect/pull/536)).
- **api, docs, json, tests:** Clamp stream_document::absolute_offset to the document slice ([#389](https://github.com/wilkolbrzym/reflect/pull/389)).
- **api, build, docs, json, tests:** Propagate allocation failures in ondemand and padded_string ([#534](https://github.com/wilkolbrzym/reflect/pull/534)).
- **api, docs, tooling:** Preserve plugin manifest and typed load proofs ([#537](https://github.com/wilkolbrzym/reflect/pull/537)).
- **ci, docs, tooling:** Harden workflow validation, ReflectSan bounds, and concurrency ([#515](https://github.com/wilkolbrzym/reflect/pull/515)).
- **api, build, docs, json, tests:** Allocate padded_string storage once ([#391](https://github.com/wilkolbrzym/reflect/pull/391)).
- **ci, tooling:** Handle SIGKILL timeout status in stress workflow ([#392](https://github.com/wilkolbrzym/reflect/pull/392)).
- **api, docs, tests, tooling:** Assign report sequences per thread ([#393](https://github.com/wilkolbrzym/reflect/pull/393)).
- **api, build, docs, json, parser, tests:** Preserve and invalidate document handles across moves ([#531](https://github.com/wilkolbrzym/reflect/pull/531)).
- **api, json, reflection, serializer, tests:** Stage aliasing views and scan reflection names ([#517](https://github.com/wilkolbrzym/reflect/pull/517)).
- **api, json, tests:** Reset moved-from padded_string storage ([#424](https://github.com/wilkolbrzym/reflect/pull/424)).
- **api, build, tests, tooling:** Cover witness report allocation failure in ABI parity ([#428](https://github.com/wilkolbrzym/reflect/pull/428)).
- **docs, tooling:** Implement reflectsan replay subcommand ([#400](https://github.com/wilkolbrzym/reflect/pull/400)).
- **build, tests, tooling:** Validate ReflectSan decimal size options ([#422](https://github.com/wilkolbrzym/reflect/pull/422)).
- **api, build, ci, tests, tooling:** Derive C ABI test defaults from build config ([#420](https://github.com/wilkolbrzym/reflect/pull/420)).
- **ci, docs, tooling:** Use dedicated token for automerge branch updates ([#563](https://github.com/wilkolbrzym/reflect/pull/563)).
- **ci, tests, tooling:** Use real delimiters in fuzz corpus seeds ([#399](https://github.com/wilkolbrzym/reflect/pull/399)).
- **build, ci, tooling:** Classify ReflectSan plugin paths as sanitize builds ([#418](https://github.com/wilkolbrzym/reflect/pull/418)).
- **docs, tooling:** Report stdout write failures from reflectsan CLI ([#407](https://github.com/wilkolbrzym/reflect/pull/407)).
- **ci, docs, tests, tooling:** Include both sanitize phases in job timeout ceiling ([#566](https://github.com/wilkolbrzym/reflect/pull/566)).
- **api, json, tests:** Locate document errors from cached line state ([#415](https://github.com/wilkolbrzym/reflect/pull/415)).
- **api, tooling:** Reject embedded NUL bytes in CLI paths and arguments ([#419](https://github.com/wilkolbrzym/reflect/pull/419)).
- **ci, tooling:** Verify GCC 16 installs before and after apt ([#567](https://github.com/wilkolbrzym/reflect/pull/567)).
- **docs, json, tests:** Preserve and invalidate document handles across moves ([#569](https://github.com/wilkolbrzym/reflect/pull/569)).
- **api, docs, json, tests:** Invalidate lazy scan views and cursors on document moves ([#586](https://github.com/wilkolbrzym/reflect/pull/586)).
- **api, json, tests:** Isolate pointer set replacement to selected branch ([#588](https://github.com/wilkolbrzym/reflect/pull/588)).
- **docs, json, serializer, tests:** Align discarded duplicate and try_stringify error paths ([#591](https://github.com/wilkolbrzym/reflect/pull/591)).

### Security

- **docs, json, numbers, serializer, tests:** Bound pretty indentation and guard separator writes ([#352](https://github.com/wilkolbrzym/reflect/pull/352)).
- **api, build, json, tests:** Free small pool allocations through the large header ([#417](https://github.com/wilkolbrzym/reflect/pull/417)).

## 2026-12-23 - Conformance, fuzzing, and stability hardening

### Added

- Experimental opt-in reflection inheritance and diamond support through ADL
  `reflect_bases(const T&)` returning `reflect::engine::base<Base>`
  descriptors, with compile-time unique-name checks for constexpr hooks,
  runtime duplicate rejection in parsing and `json::builder`, cycle
  diagnostics, and DOM/on-demand/stream/typed parity.
- Repository conformance test suite (`tests/conformance/test_conformance.cpp`)
  and deterministic self-tests for the CI selector, style checker, and
  conformance checker.
- Four Clang libFuzzer targets under `tests/fuzz/` (DOM/clean, on-demand,
  stream/patch, typed/builder/inheritance), built with
  `REFLECT_BUILD_FUZZERS=ON` and run by the 60-minute `Fuzz` workflow.
- `Sanitizer stress` workflow: two 60-minute full-suite ASan+UBSan loops on
  GCC 16 and Clang 23, using all available cores.
- CI coverage for GCC 16 and Clang 23 Debug/Release builds, GCC 16 and
  Clang 23 ASan+UBSan, and native ARM64 NEON tests; benchmark workflow covers
  native GCC 16 and Clang 23 x86, Intel SDE AVX-512, QEMU x86 CPU models, and
  native ARM64 NEON.
- CodeQL code scanning workflow for actions, C/C++, and Python: scans on
  pushes to `main`, a full repository scan every Sunday at 03:23 UTC,
  label-gated pull request scans (`codeql`), and manual dispatch; Dependabot
  daily checks for GitHub Actions and the CI CMake requirement (tracked in
  `requirements.txt`) with alerts, security updates, secret scanning, push
  protection, and private vulnerability reporting enabled.
- Mandatory pull request labels (`type:*` and `area:*`) enforced by the label
  guard workflow and documented in `CONTRIBUTING.md` and the PR template.
- JSON Patch deep-document stack safety: iterative DOM conversion, equality,
  and diff traversal with linear deep-path work, inline stacks, and regression
  coverage at depth 4096 (arrays) and 2048 (objects) under Clang ASan+UBSan.
- Stability fixes for recursive reflection traits, inherited/plain typed
  underflow diagnostics, saturated lazy-exponent validation, on-demand
  `last_wins` map duplicates, and builder duplicate policies when embedding
  low-level documents.
- Serializer stability fixes: `stringify_to` detects direct and view-based
  self-aliasing (including reflected/container fields), recursive reflected
  type graphs are cycle-safe and fall back to full engine conversion, and deep
  builder documents serialize iteratively past depth 256 while preserving all
  write options.
- Serializer traversal optimization: container views are acquired once and
  scalar writes are inlined in the iterative path, improving normal-payload
  stringify throughput by 22-31% versus the previous revision with identical
  output checksums.
- Engine member helper bounds checks reject out-of-arena text ranges and
  null-byte comparisons; deterministic scanner fast/legacy differential fuzz
  matrix added.

### Changed

- Style checks reject UTF-8 BOMs, CRLF line endings, tabs, and trailing
  whitespace in repository text files.
- Reflection inheritance status and documentation are updated for the
  experimental opt-in API.
- AVX-512 remains developer-mode only: kernels are compiled and testable, but
  automatic dispatch selects AVX2/SSE/SWAR (or NEON on AArch64) and AVX-512
  requires both CPU support and `REFLECT_ENABLE_AVX512=1` plus an explicit ISA
  override. It is never auto-dispatched.
- Current verification metrics: 1239 focused CTest tests; style check reports
  2.20x test/library LOC (42,037 test LOC / 19,112 library LOC).

## 2026-12-23 - Patch, parity, streams, validation, builder, I/O, reflection breadth

This update adds scanner/on-demand/DOM optimizations, direct typed parsing,
reflection container breadth, builder/io/stream/validate modules, JSON Patch,
parity helpers, stability tests, and audit fixes.

### Added

- New module `reflect.json.patch` (`src/formats/json/patch.cppm`), exported by
  `reflect.json`:
  - `apply_patch(target_doc, patch_doc)`,
    `apply_patch(target_doc, patch_json, options)`, and
    `apply_patch(target_json, patch_json, options)` implementing RFC 6902
    operations `add`, `remove`, `replace`, `move`, `copy`, and `test` over
    RFC 6901 pointers. Operations run in order on a deep copy; failures return
    no partial document and leave the target unmodified.
  - Deterministic `diff(left, right)` and
    `diff_json(left_json, right_json, options)` emitting only `add`, `remove`,
    and `replace` with stable member order (`op`, `path`, `value`) and stable
    pointer token escaping.
  - Documented error contract: semantic failures use zero offset/line/column
    with `type_mismatch`, `missing_key`, `syntax`, `invalid_pointer`,
    `out_of_range`, or `conflict` codes and operation/pointer paths; textual
    parse failures keep parser offsets and line/column.
- DOM parity helpers:
  - `engine::number_type` (`signed_integer`, `unsigned_integer`,
    `floating_point`) and `value::is_scalar`, `number_type`,
    `get_number_type`, `is_number_type`, `is_negative`.
  - `reflect::json::get_array`, `get_object`, `get_bool`, `get_int64`,
    `get_double`, `get_string`, and `count_elements` overloads for DOM values
    and documents.
  - On-demand parity/typed APIs on `document`, `value`, and `owning_document`:
    `is_scalar`, `is_integer`, `is_negative`, `number_type`,
    `get_number_type`, `is_number_type`, `count_elements`, `current_depth`,
    `current_location`, scalar getters (`get_int8/16/32/64`,
    `get_uint8/16/32/64`, `get_bool`, `get_double`, `get_string`),
    `find_field`/`find_field_unordered` aliases, and `to_debug_string`.
    `document`, `value`, and `owning_document` also expose
    `get_raw_json_string`, `get_array`, and `get_object`. On-demand
    `number_type` distinguishes `unsigned_integer` (`2^63..2^64-1`) from
    `floating_point`, unlike DOM storage classification.
- Reflection breadth:
  - `std::array<T, N>`, `std::pair<A, B>`, and `std::tuple<Ts...>` convert to
    exact-length JSON arrays.
  - `std::map` and `std::unordered_map` with `std::string`/`std::string_view`
    keys convert to JSON objects; unordered maps serialize sorted by key bytes.
  - Enums serialize/parse as underlying integers by default, or as listed
    string names through ADL `reflect_enum` returning `engine::enum_entry<E>`
    descriptors.
  - `contains_string_view_v`/`has_string_view_members_v` traits and
    compile-time rejection of transient `string_view` members in typed parse.
- New module `reflect.json.builder` (`src/formats/json/builder.cppm`):
  fluent `json::builder` with `builder_options`
  (`duplicates = reject` default, `max_depth = 512` clamped to 4096),
  `begin_object`/`begin_array`/`end_object`/`end_array`, `key`, scalar
  builders, reflection-backed `value<T>` (including arrays/pairs/tuples/maps,
  enums, structs), `value(engine::value/document)`, `build`, `str`, `clear`,
  and state inspectors. First misuse latches an error; later calls are no-ops.
- New module `reflect.json.io` (`src/formats/json/io.cppm`):
  `read_text_file`, `write_text_file`, `parse_file`, and `write_file`
  overloads for documents/values, with binary-safe exact I/O and
  `error_code::custom` filesystem failures.
- New module `reflect.json.stream` (`src/formats/json/stream.cppm`):
  `stream_format` (`whitespace_delimited`, `newline_delimited`,
  `comma_delimited`, `comma_delimited_array`, RFC 7464-style `json_sequence`),
  `stream_options`, `stream_document`, `document_stream`,
  `owning_document_stream`, `parse_many`, `parse_many_owning`, and
  `parse_many_typed` with stream-rebased diagnostics and document-index paths.
  Top-level aliases are exported from `reflect::json`.
- New module `reflect.json.validate` (`src/formats/json/validate.cppm`):
  `validate`, `is_valid`, `validate_many`, `is_valid_many`, plus
  `reflect::json` aliases/re-exports for clean option types and top-level
  wrappers for `minify`, `pretty`, `canonical`, `prune`, `merge`,
  `fingerprint`, and `shape`.
- `engine::format::hard_max_depth` (4096) and `effective_max_depth` depth
  clamp exported and applied consistently.
- Tests: new `patch.*`, `dom_api.*`, `stability.*`, `final.*`, and
  `builder.*`/`io.*`/`stream.*`/`validate.*` suites, including audit edge
  cases (UTF-8/duplicate interactions, depth clamp, builder/I/O/stream/validate
  edges, direct typed fallback) and RFC 6902 examples/diff roundtrip
  properties.
- Documentation: updated `README.md`, `CHANGELOG.md`, `docs/api-reference.md`,
  `docs/usage.md`, `docs/architecture.md`, `docs/design/api-design.md`,
  `docs/format-guide.md`, `docs/roadmap.md`, `docs/results.md`, module READMEs,
  `examples/README.md`, and `tests/README.md`. APIs are classified as
  original/experimental, derived from external conventions/standards (RFC 6902,
  RFC 6901, RFC 7464, NDJSON, simdjson-like parity naming), or standard.

### Added (reflection inheritance experiment)

- Experimental reflection inheritance/diamond support through the opt-in ADL
  `reflect_bases(const T&)` returning `reflect::engine::base<Base>` descriptors
  (`base<T>`, `base_descriptor<T>` aliases). Bases are traversed depth first
  before own fields and visited once per root object, so virtual and
  non-virtual diamonds emit shared base members once. Includes compile-time
  duplicate field-name checks for constexpr hooks, runtime duplicate rejection
  in parsing and `json::builder`, cycle diagnostics, reflection breadth for
  inherited DOM/on-demand/stream/typed conversions, and sanitizer-safe
  constexpr deduplication. The API remains experimental and may change.

### Changed

- DOM and on-demand numeric/parity helpers report exact integer ranges without
  changing legacy `kind()`/`is_int64()`/`is_double()` behavior.
- Direct typed parsing, engine pools, scanner stage 2, on-demand typed paths,
  DOM parser fast paths, and builder/io/scanner audit fixes from the merged
  branch are part of this update; documentation describes their public
  behavior without new performance claims.
- Reflection serialization/parsing now accepts the expanded container and enum
  categories above; unlisted named enum serialization throws
  `std::invalid_argument`, while `json::builder::value` catches conversion
  exceptions and latches an error.
- `raw_string()` documentation clarified: it returns bytes between quotes with
  escapes intact (not a quoted slice); `raw()` remains the full token slice.

### Intentionally not included

- No heuristic JSON repair, tolerant parser, or lenient fix function was
  added.
- No new benchmark throughput claims are made for the new APIs. Measured
  tables and baselines are recorded in `docs/results.md` and
  `benchmarks/COMPARISON.md`, including the latest fair comparison snapshot.

## 2026-12-20 - API modernization and clean toolkit

### Added

- Error model: `reflect::engine::error_code` with `syntax`, `unexpected_eof`,
  `invalid_literal`, `invalid_string`, `invalid_escape`, `invalid_utf8`,
  `invalid_number`, `number_out_of_range`, `max_depth`, `trailing_data`,
  `type_mismatch`, `missing_key`, `missing_field`, `unknown_field`,
  `duplicate_key`, `out_of_range`, `invalid_pointer`, `conflict`, and `custom`,
  plus `error_code_name()`.
- Diagnostics: `error` now carries `code` (default `syntax`), 1-based `line`
  and `column`, and an escaped pointer-like `path` (for example `/address/zip`,
  `/scores/1`); the legacy `error{offset, message}` constructor remains.
  `locate_error(input, error)` fills line/column from a byte offset, and
  `format_error(input, error)` renders line/column/byte, message, path, and a
  caret snippet. Parser, scanner, lexer, on-demand, DOM reflection, and clean
  errors populate codes and diagnostics.
- Options and conflict resolution: `reflect::engine::format::duplicate_keys`
  (`last_wins` default, `first_wins`, `reject`) and `parse_options`
  (`max_depth = 512`, `allow_trailing = false`, `validate_utf8 = true`,
  `duplicates = last_wins`). JSON `parse(input, options)`,
  `parse<T>(input, options)`, on-demand `parse`/`parse<T>`/`parse_owning`/
  `document::parse`, and `scanner::build(input, options)` accept options; DOM
  and on-demand lookup resolve duplicates per policy, and `reject` fails with
  `duplicate_key`. `allow_trailing` and `validate_utf8` are honored (disabling
  `validate_utf8` skips raw UTF-8 checks; `\u` escapes still validate).
- Ergonomic API: `engine::document` gained `size`, `empty`, `type`, `contains`,
  and key/index `operator[]`; integral positional `operator[]` (for example
  unambiguous `v[0]`) on engine and on-demand document/value/owning document;
  `reflect::json` aliases `document`, `value`, `parse_options`;
  `reflect::engine::from_value<T>`; checked DOM access
  `reflect::json::get<T>(doc/value)`, `get<T>(doc/value, key)`,
  `find_path(doc/value, pointer)`, and `get_path<T>(doc/value, pointer)`;
  on-demand `get<T>()`, `get<T>(key)`, and `get_path<T>(pointer)` diagnostics
  with codes and paths. `get<T>()` and `to<T>()` remain aliases.
- Serializer options: `reflect::json::write_options` (`pretty`, `indent`,
  `sort_keys`, `escape_non_ascii`, `trailing_newline`), `stringify` overloads
  for document/value/typed values with options, and `stringify_to` overloads
  that clear and reuse the target buffer. Key sorting uses decoded UTF-8 byte
  order recursively; `escape_non_ascii` emits `\uXXXX`/surrogate pairs and
  escapes invalid bytes as `\u00XX`.
- New module `reflect.json.clean` (`src/formats/json/clean.cppm`), exported by
  the `reflect.json` umbrella:
  - `minify(input)`: strict validation then whitespace removal outside
    strings, preserving all token lexemes, order, duplicates, escapes, and
    number spellings.
  - `pretty(input, pretty_options)`: validates and reformats from the scanner
    tape, preserving scalar/key lexemes; optional indentation, stable decoded
    key sorting, and trailing newline.
  - `canonical(input, canonical_options)`: deterministic form with no
    whitespace, sorted/deduplicated decoded keys per policy, minimal escapes
    (or ASCII `\uXXXX`/surrogate escapes), normalized numbers (exact int64 or
    shortest round-trip double; overflow is `number_out_of_range`).
  - `prune(input, prune_options)`: recursively removes nulls and empty
    arrays/objects while preserving order; root is never dropped.
  - `merge(left, right, merge_options)`: deep object merge, optional array
    concatenation, deep-equal values keep left, conflicts resolved with
    `prefer_left`/`prefer_right`/`reject` (`conflict` code and escaped path).
  - `fingerprint(input)`: non-cryptographic FNV-1a 64-bit digest over default
    canonical output, with 16-character lowercase `hex()`.
  - `shape(input)`: deterministic compact JSON structural summary with merged
    array item shapes, sorted object fields, and `required` intersections.
- Tests: new `tests/api/test_api_modern.cpp` (`api.*`) and
  `tests/clean/test_clean.cpp` (`clean.*`) suites covering error
  codes/diagnostics, options and duplicate policies, ergonomic and checked
  access, serializer options, and all clean contracts.
- Documentation: updated `README.md`, `docs/api-reference.md`, `docs/usage.md`,
  `docs/architecture.md`, `docs/format-guide.md`, `docs/design/api-design.md`
  (implementation reconciliation), `docs/roadmap.md`, and module READMEs.

### Changed

- DOM parser, on-demand parser/lookup, scanner, and lexer propagate structured
  error codes and duplicate-key policies; parser/scanner/on-demand paths locate
  line and column on the error path.
- Serializer supports pretty printing, recursive key sorting, ASCII escaping,
  trailing newline, and buffer reuse while keeping compact output as default.
- `reflect.json` exports the new clean module; `reflect` umbrella unchanged in
  module list because `reflect.json` is already exported.

### Intentionally not included

- No heuristic JSON repair or lenient fixing function was added. `clean`
  operations are deterministic transforms over strictly validated JSON and
  return errors for malformed input. `parse_options::validate_utf8 = false`
  only disables raw UTF-8 validation; it does not repair malformed escapes,
  structure, or trailing commas.
- No benchmark throughput claims are made for the new APIs or clean toolkit.

## 2026-12-20

### Added

- `reflect.simd`: runtime-dispatched SIMD/SWAR layer with SWAR, SSE2, SSE4.2,
  AVX2, and NEON classifiers (AVX-512BW is developer-mode opt-in, added later
  and never auto-dispatched); plain-run scan, whitespace skip, SWAR integer
  parsing; `REFLECT_ISA` and programmatic ISA overrides.
- `reflect.json.scanner`: SIMD structural pass, full syntax/UTF-8/escape/number
  validation, and compact preorder tape.
- `reflect.json.ondemand`: lazy zero-copy document/value API, array/object
  views with structured bindings, JSON Pointer `at()`, owning documents,
  direct typed `ondemand::parse<T>` without DOM materialization.
- `reflect.engine.format`: format frontend concept, ADL hooks
  (`format_name`, `format_parse`, `format_stringify`), and generic
  `parse`, `parse_typed`, `stringify_document`, `stringify` adapters.
- Benchmarks: `reflect_bench_ondemand`, `reflect_bench_simd`,
  `reflect_bench_typed`, shared payload/support harness, and optional fair
  comparison executable `reflect_bench_against_libs` against pinned Glaze
  `v9.1.0` and simdjson `v5.5.0`.
- Multi-ISA benchmark CI workflow `.github/workflows/benchmarks.yml`:
  native x86 forced ISA matrix, AVX-512 via Intel SDE 10.17, QEMU x86 CPU
  models, native ARM64 NEON (`ubuntu-24.04-arm`), JSON artifacts, and
  aggregate summary.
- Documentation: `docs/usage.md`, `docs/api-reference.md`, `docs/results.md`,
  `docs/format-guide.md`, design proposals in `docs/design/`, architecture
  and roadmap updates.
- Example `examples/ondemand.cpp`.

### Changed

- `reflect.engine`: compact 16-byte nodes, reserved builder arenas,
  `make_array_from`/`make_object_from` zero-copy append helpers, faster lookup.
- JSON DOM parser: pointer-based fast paths for strings, numbers, and
  whitespace; reusable scratch buffers; builder reservation; SIMD/SWAR
  scanning hooks; exact legacy error offsets/messages preserved.
- JSON serializer: chunked escape scanning and reserved output.
- Reflection: allocation reductions and preserved error messages.
- Smart CI: labels `simd`, `scanner`, `ondemand`, `format`; updated path
  selection and architecture/style rules for the new modules.
- Test suite expanded from 508 to 621 tests; test/library LOC ratio 2.01x.

### Performance

Fair comparison on the 256 KiB `records` payload (GCC 16.2, `-O3 -DNDEBUG
-march=native`, median of 100 runs, identical verified checksums):

| Operation | Reflect | Glaze v9.1.0 | simdjson v5.5.0 |
| --- | ---: | ---: | ---: |
| Generic DOM parse | 140.8 MiB/s | 181.8 MiB/s | 767.1 MiB/s |
| DOM parse + full checksum | 115.2 MiB/s | 129.8 MiB/s | 325.9 MiB/s |
| Typed `vector<record>` parse + checksum | 81.9 MiB/s | 435.6 MiB/s | 501.1 MiB/s |

DOM parse improved from the 73.86 MiB/s baseline to 136.9 MiB/s in the
internal benchmark; on-demand mode and the fair comparison harness were added.
At the time of that update Reflect was slower than Glaze and simdjson; see
`docs/results.md` and `benchmarks/COMPARISON.md` for the current snapshot and
next optimization targets.

### Verification

- GCC 16 Debug/Release: 621/621 tests.
- Clang 23 Debug: 621/621 tests.
- AArch64 GCC 16 cross + `qemu-aarch64` (NEON): 621/621 tests.
- AVX-512 SIMD tests under Intel SDE `-spr`: pass (historical pre-gate run;
  AVX-512 is now developer-mode opt-in and never auto-dispatched).
- `scripts/ci/style_check.py`: pass (4682 library LOC / 9413 test LOC, 2.01x).
