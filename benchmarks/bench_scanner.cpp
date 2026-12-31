#include "bench_common.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

import reflect;

namespace {

std::uint64_t scan_checksum(
    const reflect::json::scanner::structural_index& index) noexcept {
  std::uint64_t hash = 1469598103934665603ULL;
  const auto mix = [&hash](std::uint32_t value) {
    hash ^= value;
    hash *= 1099511628211ULL;
  };
  mix(static_cast<std::uint32_t>(index.size()));
  for (std::size_t i = 0; i < index.size(); ++i) {
    const auto& item = index.at(i);
    mix(item.begin);
    mix(item.end);
    mix(item.subtree_end);
    mix(item.count);
    mix(static_cast<std::uint32_t>(item.kind));
  }
  return hash;
}

bench::result make_result(const bench::options& opts, const std::string& tier,
                          const std::string& mode,
                          const std::string& payload_name, std::size_t bytes,
                          int iterations, const bench::timing& metrics) {
  bench::result out;
  out.label = bench::run_label();
  out.benchmark = "reflect_bench_scanner";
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

std::string make_boundary_payload(std::string_view kind, std::size_t size) {
  if (kind == "string") {
    if (size < 3) {
      return {};
    }
    return "\"" + std::string(size - 2, 'a') + "\"";
  }
  if (kind == "array") {
    if (size < 4) {
      return {};
    }
    return "[" + std::string(size - 3, ' ') + "1]";
  }
  return {};
}

std::string make_padded(std::string_view input, unsigned variant) {
  static constexpr unsigned char junk[] = {
      '"',  '\\', 0x01, 0x1F, 0x80, 0xC3, '}',  ',',
      '[',  ']',  '{',  ':',  '0',  't',  'r',  'u',
      'e',  'n',  0xFF, 0xC0, 0x00, 0x7F, 0x0B, 0x06};
  std::string storage(input.size() + 64U, '\0');
  if (!input.empty()) {
    std::memcpy(storage.data(), input.data(), input.size());
  }
  if (variant != 0) {
    for (std::size_t i = input.size(); i < storage.size(); ++i) {
      storage[i] = static_cast<char>(
          junk[(i + static_cast<std::size_t>(variant) * 5U) %
               (sizeof(junk) / sizeof(junk[0]))]);
    }
  }
  return storage;
}

bool run_case(const bench::options& opts, const std::string& tier,
              const std::string& payload_name, const std::string& input,
              int iterations, int warmup) {
  if (input.empty()) {
    std::fprintf(stderr, "error: empty scanner benchmark payload '%s'\n",
                 payload_name.c_str());
    return false;
  }
  const std::string padded = make_padded(input, 0);
  const std::string garbage_padded = make_padded(input, 3);
  const std::string_view unpadded_view{input.data(), input.size()};
  const std::string_view padded_view{padded.data(), input.size()};
  const std::string_view garbage_view{garbage_padded.data(), input.size()};

  bool ok = true;
  const bench::timing unpadded = bench::measure(
      [&]() -> std::uint64_t {
        auto index = reflect::json::scanner::build(unpadded_view);
        if (!index) {
          ok = false;
          return 0;
        }
        return scan_checksum(*index);
      },
      iterations, warmup, input.size(), opts.rounds);
  const bench::timing padded_timing = bench::measure(
      [&]() -> std::uint64_t {
        auto index = reflect::json::scanner::build_padded(padded_view);
        if (!index) {
          ok = false;
          return 0;
        }
        return scan_checksum(*index);
      },
      iterations, warmup, input.size(), opts.rounds);

  auto baseline = reflect::json::scanner::build(unpadded_view);
  auto actual = reflect::json::scanner::build_padded(padded_view);
  auto garbage = reflect::json::scanner::build_padded(garbage_view);
  if (!ok || !baseline || !actual || !garbage) {
    std::fprintf(stderr, "error: scanner build failed for '%s'\n",
                 payload_name.c_str());
    return false;
  }
  const std::uint64_t expected = scan_checksum(*baseline);
  if (scan_checksum(*actual) != expected ||
      scan_checksum(*garbage) != expected ||
      unpadded.checksum != expected || padded_timing.checksum != expected) {
    std::fprintf(stderr, "error: scanner checksum mismatch for '%s'\n",
                 payload_name.c_str());
    return false;
  }
  if (!unpadded.checksum_stable || !padded_timing.checksum_stable) {
    std::fprintf(stderr, "error: unstable scanner checksum for '%s'\n",
                 payload_name.c_str());
    return false;
  }
  bench::print_result(
      make_result(opts, tier, "scanner_build", payload_name, input.size(),
                  iterations, unpadded),
      opts);
  bench::print_result(
      make_result(opts, tier, "scanner_build_padded", payload_name,
                  input.size(), iterations, padded_timing),
      opts);
  return true;
}

}  // namespace

int main(int argc, char** argv) {
  bench::options opts;
  const int status = bench::parse_common_args(argc, argv, opts);
  if (status >= 0) {
    return status;
  }
  const std::string mode = opts.mode.empty() ? "all" : opts.mode;
  if (mode != "all" && mode != "small" && mode != "large") {
    std::fprintf(stderr,
                 "error: unknown mode '%s' (expected small, large, all)\n",
                 mode.c_str());
    return 1;
  }
  const bool run_small = mode == "all" || mode == "small";
  const bool run_large = mode == "all" || mode == "large";
  if (run_large && !known_payload(opts.payload) && opts.payload != "all") {
    std::fprintf(stderr, "error: unknown payload '%s'\n",
                 opts.payload.c_str());
    return 1;
  }

  if (run_small) {
    const std::vector<std::size_t> sizes = {
        31U, 32U, 33U, 63U, 64U, 65U, 95U, 96U, 97U, 127U, 128U, 129U};
    const int iterations = opts.iterations > 0 ? opts.iterations : 20000;
    const int warmup = std::max(opts.warmup, 100);
    for (const std::size_t size : sizes) {
      for (const std::string_view kind : {"string", "array"}) {
        const std::string input = make_boundary_payload(kind, size);
        const std::string name =
            "boundary_" + std::string{kind} + "_" + std::to_string(size);
        if (!run_case(opts, "boundary", name, input, iterations, warmup)) {
          return 1;
        }
      }
    }
  }

  if (run_large) {
    std::vector<std::string> payloads;
    if (opts.payload == "all") {
      for (const std::string& name : bench::payload_names()) {
        if (name != "ndjson") {
          payloads.push_back(name);
        }
      }
    } else {
      payloads.push_back(opts.payload);
    }
    const std::vector<bench::run_case> plan =
        bench::build_run_plan(opts, payloads, 50);
    for (const bench::run_case& run : plan) {
      bench::reset_peak_rss();
      const std::string payload =
          bench::generate_payload(run.payload, run.bytes);
      if (!run_case(opts, run.tier, run.payload, payload, run.iterations,
                    opts.warmup)) {
        return 1;
      }
      bench::gc_release_memory();
    }
  }
  return 0;
}
