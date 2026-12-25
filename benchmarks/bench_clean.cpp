#include "bench_common.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

import reflect;

namespace {

inline std::uint64_t fnv1a(std::string_view bytes) noexcept {
  std::uint64_t hash = 14695981039346656037ULL;
  for (const char value : bytes) {
    hash ^= static_cast<unsigned char>(value);
    hash *= 1099511628211ULL;
  }
  return hash;
}

inline void hash_u64(std::uint64_t& hash, std::uint64_t value) noexcept {
  for (int shift = 0; shift < 64; shift += 8) {
    hash ^= (value >> shift) & 0xFFU;
    hash *= 1099511628211ULL;
  }
}

inline void hash_tag(std::uint64_t& hash, std::uint8_t tag) noexcept {
  hash ^= tag;
  hash *= 1099511628211ULL;
}

inline void hash_bytes(std::uint64_t& hash, std::string_view bytes) noexcept {
  hash_u64(hash, bytes.size());
  for (const char value : bytes) {
    hash ^= static_cast<unsigned char>(value);
    hash *= 1099511628211ULL;
  }
}

inline void hash_double(std::uint64_t& hash, double value) noexcept {
  const double normalized = value == 0.0 ? 0.0 : value;
  std::uint64_t bits = 0;
  static_assert(sizeof(bits) == sizeof(normalized));
  std::memcpy(&bits, &normalized, sizeof(bits));
  hash_u64(hash, bits);
}

// Independent semantic hash over Reflect's document model. Numbers are
// normalized to double so canonical/prune number normalization still compares
// equal to the input.
bool hash_value(const reflect::engine::value& value,
                std::uint64_t& hash) noexcept {
  using reflect::engine::kind;
  switch (value.type()) {
    case kind::null_value:
      hash_tag(hash, 0);
      return true;
    case kind::boolean:
      hash_tag(hash, 1);
      hash_tag(hash, value.as_bool() ? 1 : 0);
      return true;
    case kind::integer:
      hash_tag(hash, 2);
      hash_double(hash, static_cast<double>(value.as_int64()));
      return true;
    case kind::floating:
      hash_tag(hash, 2);
      hash_double(hash, value.as_double());
      return true;
    case kind::string:
      hash_tag(hash, 3);
      hash_bytes(hash, value.as_string());
      return true;
    case kind::array: {
      hash_tag(hash, 4);
      hash_u64(hash, value.size());
      for (std::size_t i = 0; i < value.size(); ++i) {
        if (!hash_value(value[i], hash)) {
          return false;
        }
      }
      return true;
    }
    case kind::object: {
      // Object key order is not semantically meaningful (canonical sorts keys),
      // so hash members in byte-lexicographic key order.
      std::vector<std::pair<std::string_view, std::size_t>> order;
      order.reserve(value.size());
      for (std::size_t i = 0; i < value.size(); ++i) {
        order.emplace_back(value.key_at(i), i);
      }
      std::sort(order.begin(), order.end(),
                [](const auto& left, const auto& right) {
                  return left.first < right.first;
                });
      hash_tag(hash, 5);
      hash_u64(hash, value.size());
      for (const auto& [key, index] : order) {
        hash_bytes(hash, key);
        if (!hash_value(value[index], hash)) {
          return false;
        }
      }
      return true;
    }
  }
  return false;
}

std::uint64_t semantic_hash(std::string_view text, bool& ok) {
  auto parsed = reflect::json::parse(text);
  if (!parsed) {
    ok = false;
    return 0;
  }
  std::uint64_t hash = 1469598103934665603ULL;
  if (!hash_value(parsed->root(), hash)) {
    ok = false;
    return 0;
  }
  return hash;
}

std::uint64_t value_hash(const reflect::engine::value& value, bool& ok) {
  std::uint64_t hash = 1469598103934665603ULL;
  if (!hash_value(value, hash)) {
    ok = false;
    return 0;
  }
  return hash;
}

bench::result make_result(const bench::options& opts,
                          const std::string& tier, const std::string& mode,
                          const std::string& payload_name, std::size_t bytes,
                          int iterations, const bench::timing& metrics) {
  bench::result out;
  out.label = bench::run_label();
  out.benchmark = "reflect_bench_clean";
  out.mode = mode;
  out.payload = payload_name;
  out.isa = bench::active_isa_name();
  out.requested_isa = opts.isa.empty() ? "auto" : opts.isa;
  out.compiler = bench::compiler_info();
  out.build_type = bench::build_type();
  out.arch = bench::target_arch();
  out.tier = tier;
  out.bytes = bytes;
  out.iterations = iterations;
  out.warmup = opts.warmup;
  out.metrics = metrics;
  return out;
}

bool known_payload(const std::string& name) {
  for (const std::string& candidate : bench::payload_names()) {
    if (candidate == name) {
      return true;
    }
  }
  return false;
}

bool mode_enabled(const std::string& requested, std::string_view name) {
  return requested.empty() || requested == "all" || requested == name;
}

}  // namespace

int main(int argc, char** argv) {
  bench::options opts;
  const int status = bench::parse_common_args(argc, argv, opts);
  if (status >= 0) {
    return status;
  }

  if (!known_payload(opts.payload) && opts.payload != "all") {
    std::fprintf(stderr, "error: unknown payload '%s'\n", opts.payload.c_str());
    return 1;
  }

  const std::string& mode = opts.mode;
  if (!mode.empty() && mode != "all" && mode != "minify" &&
      mode != "pretty" && mode != "pretty_sorted" &&
      mode != "canonical" && mode != "prune" &&
      mode != "merge" && mode != "fingerprint" && mode != "shape") {
    std::fprintf(stderr,
                 "error: unknown mode '%s' (expected minify, pretty, "
                 "pretty_sorted, canonical, prune, merge, fingerprint, "
                 "shape, all)\n",
                 mode.c_str());
    return 1;
  }

  const int default_iterations = 50;
  std::vector<std::string> standard_payloads;
  if (opts.payload == "all") {
    standard_payloads = bench::payload_names();
  } else {
    standard_payloads.push_back(opts.payload);
  }
  const std::vector<bench::run_case> plan =
      bench::build_run_plan(opts, standard_payloads, default_iterations);
  for (const bench::run_case& run : plan) {
  const std::string& payload_name = run.payload;
  bench::reset_peak_rss();
  const std::string payload =
      bench::generate_payload(payload_name, run.bytes);
  if (payload.empty()) {
    std::fprintf(stderr, "error: failed to generate payload '%s'\n",
                 payload_name.c_str());
    return 1;
  }
  const int iterations = run.iterations;

  auto input_doc = reflect::json::parse(payload);
  if (!input_doc) {
    std::fprintf(stderr, "error: failed to parse generated payload\n");
    return 1;
  }
  bool verify_ok = true;
  const std::uint64_t input_hash = value_hash(input_doc->root(), verify_ok);
  if (!verify_ok) {
    std::fprintf(stderr, "error: failed to hash generated payload\n");
    return 1;
  }

  bool clean_ok = true;
  const auto check_text_equivalence = [&](std::string_view name,
                                          std::string_view output) {
    bool ok = true;
    const std::uint64_t output_hash = semantic_hash(output, ok);
    if (!ok || output_hash != input_hash) {
      std::fprintf(stderr,
                   "error: clean::%.*s verification failed for payload '%s'\n",
                   static_cast<int>(name.size()), name.data(),
                   payload_name.c_str());
      return false;
    }
    return true;
  };

  if (mode_enabled(mode, "minify")) {
    auto probe = reflect::json::clean::minify(payload);
    if (!probe || !check_text_equivalence("minify", *probe)) {
      return 1;
    }
    const bench::timing metrics = bench::measure(
        [&]() -> std::uint64_t {
          auto out = reflect::json::clean::minify(payload);
          if (!out) {
            clean_ok = false;
            return 0;
          }
          return fnv1a(*out);
        },
        iterations, opts.warmup, payload.size(), opts.rounds);
    if (!clean_ok) {
      std::fprintf(stderr, "error: clean::minify failed during measurement\n");
      return 1;
    }
    bench::print_result(make_result(opts, run.tier, "clean_minify", payload_name,
                                    payload.size(), iterations, metrics),
                        opts);
  }

  if (mode_enabled(mode, "pretty")) {
    const reflect::json::clean::pretty_options pretty_options{};
    auto probe = reflect::json::clean::pretty(payload, pretty_options);
    if (!probe || !check_text_equivalence("pretty", *probe)) {
      return 1;
    }
    const bench::timing metrics = bench::measure(
        [&]() -> std::uint64_t {
          auto out = reflect::json::clean::pretty(payload, pretty_options);
          if (!out) {
            clean_ok = false;
            return 0;
          }
          return fnv1a(*out);
        },
        iterations, opts.warmup, payload.size(), opts.rounds);
    if (!clean_ok) {
      std::fprintf(stderr, "error: clean::pretty failed during measurement\n");
      return 1;
    }
    bench::print_result(make_result(opts, run.tier, "clean_pretty", payload_name,
                                    payload.size(), iterations, metrics),
                        opts);
  }

  if (mode_enabled(mode, "pretty_sorted")) {
    reflect::json::clean::pretty_options pretty_sorted_options{};
    pretty_sorted_options.sort_keys = true;
    auto probe = reflect::json::clean::pretty(payload, pretty_sorted_options);
    if (!probe || !check_text_equivalence("pretty_sorted", *probe)) {
      return 1;
    }
    const bench::timing metrics = bench::measure(
        [&]() -> std::uint64_t {
          auto out =
              reflect::json::clean::pretty(payload, pretty_sorted_options);
          if (!out) {
            clean_ok = false;
            return 0;
          }
          return fnv1a(*out);
        },
        iterations, opts.warmup, payload.size(), opts.rounds);
    if (!clean_ok) {
      std::fprintf(stderr,
                   "error: clean::pretty sorted failed during measurement\n");
      return 1;
    }
    bench::print_result(make_result(opts, run.tier, "clean_pretty_sorted",
                                    payload_name, payload.size(), iterations,
                                    metrics),
                        opts);
  }

  if (mode_enabled(mode, "canonical")) {
    const reflect::json::clean::canonical_options canonical_options{};
    auto probe = reflect::json::clean::canonical(payload, canonical_options);
    if (!probe || !check_text_equivalence("canonical", *probe)) {
      return 1;
    }
    const bench::timing metrics = bench::measure(
        [&]() -> std::uint64_t {
          auto out = reflect::json::clean::canonical(payload, canonical_options);
          if (!out) {
            clean_ok = false;
            return 0;
          }
          return fnv1a(*out);
        },
        iterations, opts.warmup, payload.size(), opts.rounds);
    if (!clean_ok) {
      std::fprintf(stderr, "error: clean::canonical failed during measurement\n");
      return 1;
    }
    bench::print_result(make_result(opts, run.tier, "clean_canonical", payload_name,
                                    payload.size(), iterations, metrics),
                        opts);
  }

  if (mode_enabled(mode, "prune")) {
    const reflect::json::clean::prune_options prune_options{};
    auto probe = reflect::json::clean::prune(payload, prune_options);
    if (!probe || !check_text_equivalence("prune", *probe)) {
      return 1;
    }
    const bench::timing metrics = bench::measure(
        [&]() -> std::uint64_t {
          auto out = reflect::json::clean::prune(payload, prune_options);
          if (!out) {
            clean_ok = false;
            return 0;
          }
          return fnv1a(*out);
        },
        iterations, opts.warmup, payload.size(), opts.rounds);
    if (!clean_ok) {
      std::fprintf(stderr, "error: clean::prune failed during measurement\n");
      return 1;
    }
    bench::print_result(make_result(opts, run.tier, "clean_prune", payload_name,
                                    payload.size(), iterations, metrics),
                        opts);
  }

  if (mode_enabled(mode, "merge")) {
    reflect::json::clean::merge_options merge_options{};
    merge_options.concat_arrays = true;
    auto probe = reflect::json::clean::merge(payload, payload, merge_options);
    if (!probe) {
      std::fprintf(stderr, "error: clean::merge probe failed\n");
      return 1;
    }
    auto merged_doc = reflect::json::parse(*probe);
    if (!merged_doc || !merged_doc->root().is_array() ||
        merged_doc->root().size() != input_doc->root().size() * 2) {
      std::fprintf(stderr, "error: clean::merge verification failed\n");
      return 1;
    }
    bool merge_ok = true;
    const std::size_t count = input_doc->root().size();
    for (std::size_t i = 0; i < count; ++i) {
      const std::uint64_t expected = value_hash(input_doc->root()[i], merge_ok);
      const std::uint64_t first = value_hash(merged_doc->root()[i], merge_ok);
      const std::uint64_t second =
          value_hash(merged_doc->root()[count + i], merge_ok);
      if (!merge_ok || expected != first || expected != second) {
        std::fprintf(stderr,
                     "error: clean::merge content verification failed at %zu\n",
                     i);
        return 1;
      }
    }
    const std::size_t merge_bytes = payload.size() * 2;
    const bench::timing metrics = bench::measure(
        [&]() -> std::uint64_t {
          auto out = reflect::json::clean::merge(payload, payload, merge_options);
          if (!out) {
            clean_ok = false;
            return 0;
          }
          return fnv1a(*out);
        },
        iterations, opts.warmup, merge_bytes, opts.rounds);
    if (!clean_ok) {
      std::fprintf(stderr, "error: clean::merge failed during measurement\n");
      return 1;
    }
    bench::print_result(make_result(opts, run.tier, "clean_merge", payload_name,
                                    merge_bytes, iterations, metrics),
                        opts);
  }

  if (mode_enabled(mode, "fingerprint")) {
    auto probe = reflect::json::clean::fingerprint(payload);
    auto canonical_probe =
        reflect::json::clean::canonical(payload);
    if (!probe || !canonical_probe ||
        probe->value != fnv1a(*canonical_probe) ||
        probe->hex().size() != 16) {
      std::fprintf(stderr, "error: clean::fingerprint verification failed\n");
      return 1;
    }
    const bench::timing metrics = bench::measure(
        [&]() -> std::uint64_t {
          auto digest = reflect::json::clean::fingerprint(payload);
          if (!digest) {
            clean_ok = false;
            return 0;
          }
          return digest->value;
        },
        iterations, opts.warmup, payload.size(), opts.rounds);
    if (!clean_ok) {
      std::fprintf(stderr,
                   "error: clean::fingerprint failed during measurement\n");
      return 1;
    }
    bench::print_result(make_result(opts, run.tier, "clean_fingerprint", payload_name,
                                    payload.size(), iterations, metrics),
                        opts);
  }

  if (mode_enabled(mode, "shape")) {
    auto probe = reflect::json::clean::shape(payload);
    if (!probe) {
      std::fprintf(stderr, "error: clean::shape probe failed\n");
      return 1;
    }
    auto shape_doc = reflect::json::parse(*probe);
    if (!shape_doc || !shape_doc->root().is_object() ||
        shape_doc->root()["type"].as_string() != "array") {
      std::fprintf(stderr, "error: clean::shape verification failed\n");
      return 1;
    }
    const bench::timing metrics = bench::measure(
        [&]() -> std::uint64_t {
          auto out = reflect::json::clean::shape(payload);
          if (!out) {
            clean_ok = false;
            return 0;
          }
          return fnv1a(*out);
        },
        iterations, opts.warmup, payload.size(), opts.rounds);
    if (!clean_ok) {
      std::fprintf(stderr, "error: clean::shape failed during measurement\n");
      return 1;
    }
    bench::print_result(make_result(opts, run.tier, "clean_shape", payload_name,
                                    payload.size(), iterations, metrics),
                        opts);
  }
  bench::gc_release_memory();
  }

  return 0;
}
