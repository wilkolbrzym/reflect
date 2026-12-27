#include "bench_common.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

import reflect;

namespace {

struct small_case {
  const char* name;
  std::string_view input;
};

// Fixed inputs under 512 bytes covering the tiny-document shapes that dominate
// per-call latency: records, arrays, strings, numbers, whitespace-only, empty,
// and malformed documents.
constexpr small_case small_cases[] = {
    {"record_tiny", R"({"id":42,"name":"alpha","active":true})"},
    {"record_nested",
     R"({"id":123456,"name":"alice","email":"a@b.co","active":true,"score":-12.5,"tags":["x","y"]})"},
    {"array_ints", "[1,2,3,4,5,6,7,8,9,10,11,12]"},
    {"array_strings", R"(["alpha","beta","gamma","delta","epsilon","zeta"])"},
    {"string_plain", R"("the quick brown fox jumps over the lazy dog")"},
    {"string_escaped", R"("line\nquote\"tab\tbackslash\\end")"},
    {"number_int", "1234567890123"},
    {"number_double", "-3.141592653589793e+2"},
    {"empty", ""},
    {"whitespace_only", "   \t\n  "},
    {"malformed_trailing", R"({"a":1,})"},
    {"malformed_truncated", R"({"a":[1,2)"},
    {"malformed_literal", "tru"},
};

std::uint64_t mix_hash(std::uint64_t hash, std::uint64_t value) noexcept {
  hash ^= value + 0x9E3779B97F4A7C15ULL + (hash << 6U) + (hash >> 2U);
  return hash;
}

std::uint64_t hash_bytes(std::uint64_t hash, std::string_view bytes) noexcept {
  hash = mix_hash(hash, static_cast<std::uint64_t>(bytes.size()));
  for (const char byte : bytes) {
    hash ^= static_cast<unsigned char>(byte);
    hash *= 0x100000001B3ULL;
  }
  return hash;
}

std::uint64_t hash_value(std::uint64_t hash, const reflect::engine::value& current) {
  hash = mix_hash(hash, static_cast<std::uint64_t>(current.type()));
  switch (current.type()) {
    case reflect::engine::kind::null_value:
      return hash;
    case reflect::engine::kind::boolean:
      return mix_hash(hash, current.as_bool() ? 1U : 0U);
    case reflect::engine::kind::integer:
      return mix_hash(hash, static_cast<std::uint64_t>(current.as_int64()));
    case reflect::engine::kind::floating: {
      const double number = current.as_double();
      return mix_hash(hash, std::bit_cast<std::uint64_t>(number));
    }
    case reflect::engine::kind::string:
      return hash_bytes(hash, current.as_string());
    case reflect::engine::kind::array: {
      hash = mix_hash(hash, current.size());
      for (std::size_t index = 0; index < current.size(); ++index) {
        hash = hash_value(hash, current[index]);
      }
      return hash;
    }
    case reflect::engine::kind::object: {
      hash = mix_hash(hash, current.size());
      for (std::size_t index = 0; index < current.size(); ++index) {
        hash = hash_bytes(hash, current.key_at(index));
        hash = hash_value(hash, current[static_cast<std::size_t>(index)]);
      }
      return hash;
    }
  }
  return hash;
}

std::uint64_t fingerprint_parse_result(
    const reflect::engine::result<reflect::engine::document>& parsed) {
  if (!parsed) {
    const reflect::engine::error& error = parsed.error();
    std::uint64_t hash = 0xCBF29CE484222325ULL;
    hash = mix_hash(hash, error.offset);
    hash = mix_hash(hash, static_cast<std::uint64_t>(error.code));
    hash = mix_hash(hash, error.line);
    hash = mix_hash(hash, error.column);
    hash = hash_bytes(hash, error.message);
    hash = hash_bytes(hash, error.path);
    return hash;
  }
  std::uint64_t hash = 0xCBF29CE484222325ULL;
  hash = mix_hash(hash, parsed->node_count());
  hash = hash_value(hash, parsed->root());
  const std::string rendered = reflect::json::stringify(*parsed);
  hash = hash_bytes(hash, rendered);
  return hash;
}

std::uint64_t timing_digest_parse_result(
    const reflect::engine::result<reflect::engine::document>& parsed) noexcept {
  if (!parsed) {
    const reflect::engine::error& error = parsed.error();
    return (static_cast<std::uint64_t>(error.offset) << 32U) ^
           (static_cast<std::uint64_t>(error.code) << 16U) ^
           (static_cast<std::uint64_t>(error.line) << 8U) ^ error.column ^
           static_cast<std::uint64_t>(error.message.size());
  }
  const reflect::engine::value root = parsed->root();
  return static_cast<std::uint64_t>(parsed->node_count()) ^
         (static_cast<std::uint64_t>(root.type()) << 40U) ^
         (static_cast<std::uint64_t>(root.size()) << 16U);
}

std::uint64_t parse_dom_timing(std::string_view input) {
  return timing_digest_parse_result(reflect::json::parse(input));
}

std::uint64_t parse_ondemand_timing(std::string_view input) {
  auto parsed = reflect::json::ondemand::parse(input);
  if (!parsed) {
    const reflect::engine::error& error = parsed.error();
    return (static_cast<std::uint64_t>(error.offset) << 32U) ^
           (static_cast<std::uint64_t>(error.code) << 16U) ^
           (static_cast<std::uint64_t>(error.line) << 8U) ^ error.column ^
           static_cast<std::uint64_t>(error.message.size());
  }
  const reflect::json::ondemand::value root = parsed->root();
  return static_cast<std::uint64_t>(root.size()) ^
         (static_cast<std::uint64_t>(root.type()) << 40U);
}

struct latency_summary {
  double wall_min_ns = 0.0;
  double wall_p50_ns = 0.0;
  double wall_p95_ns = 0.0;
  double cpu_min_ns = 0.0;
  double cpu_p50_ns = 0.0;
  double cpu_p95_ns = 0.0;
  double cpu_mean_ns = 0.0;
  double cpu_cv_percent = 0.0;
  bool checksum_stable = true;
};

template <class Fn>
latency_summary measure_batches(Fn&& fn, int samples, int batch, int warmup) {
  volatile std::uint64_t sink = 0;
  for (int index = 0; index < warmup; ++index) {
    std::uint64_t warm_sum = 0;
    for (int op = 0; op < batch; ++op) {
      warm_sum ^= fn();
    }
    sink = warm_sum;
  }
  std::vector<double> wall_per_op;
  std::vector<double> cpu_per_op;
  wall_per_op.reserve(static_cast<std::size_t>(samples));
  cpu_per_op.reserve(static_cast<std::size_t>(samples));
  std::uint64_t first_sum = 0;
  bool have_digest = false;
  bool stable = true;
  for (int sample = 0; sample < samples; ++sample) {
    std::uint64_t sample_sum = 0;
    const double wall_start = bench::wall_now_ns();
    const double cpu_start = bench::cpu_now_ns();
    for (int op = 0; op < batch; ++op) {
      sample_sum += fn();
    }
    const double cpu_stop = bench::cpu_now_ns();
    const double wall_stop = bench::wall_now_ns();
    sink = sample_sum;
    wall_per_op.push_back((wall_stop - wall_start) / static_cast<double>(batch));
    cpu_per_op.push_back((cpu_stop - cpu_start) / static_cast<double>(batch));
    if (!have_digest) {
      first_sum = sample_sum;
      have_digest = true;
    } else if (sample_sum != first_sum) {
      stable = false;
    }
  }
  (void)sink;
  std::vector<double> sorted_wall = wall_per_op;
  std::vector<double> sorted_cpu = cpu_per_op;
  std::sort(sorted_wall.begin(), sorted_wall.end());
  std::sort(sorted_cpu.begin(), sorted_cpu.end());
  double cpu_total = 0.0;
  for (const double value : sorted_cpu) {
    cpu_total += value;
  }
  latency_summary out;
  out.wall_min_ns = sorted_wall.front();
  out.wall_p50_ns = bench::median_sorted(sorted_wall);
  out.wall_p95_ns = bench::percentile_sorted(sorted_wall, 95);
  out.cpu_min_ns = sorted_cpu.front();
  out.cpu_p50_ns = bench::median_sorted(sorted_cpu);
  out.cpu_p95_ns = bench::percentile_sorted(sorted_cpu, 95);
  out.cpu_mean_ns = cpu_total / static_cast<double>(sorted_cpu.size());
  out.cpu_cv_percent = bench::coefficient_of_variation(sorted_cpu, out.cpu_mean_ns);
  out.checksum_stable = stable;
  return out;
}

}  // namespace

int main(int argc, char** argv) {
  int samples = 101;
  int batch = 256;
  int warmup = 8;
  bool run_dom = true;
  bool run_ondemand = true;
  const char* filter = nullptr;
  for (int index = 1; index < argc; ++index) {
    const std::string_view arg = argv[index];
    if (arg == "--dom") {
      run_dom = true;
      run_ondemand = false;
    } else if (arg == "--ondemand") {
      run_dom = false;
      run_ondemand = true;
    } else if (arg == "--samples" && index + 1 < argc) {
      samples = std::stoi(argv[++index]);
    } else if (arg == "--batch" && index + 1 < argc) {
      batch = std::stoi(argv[++index]);
    } else if (arg == "--warmup" && index + 1 < argc) {
      warmup = std::stoi(argv[++index]);
    } else if (arg == "--filter" && index + 1 < argc) {
      filter = argv[++index];
    } else {
      std::fprintf(stderr,
                   "usage: %s [--dom|--ondemand] [--samples N] [--batch N] "
                   "[--warmup N] [--filter NAME]\n",
                   argv[0]);
      return 2;
    }
  }
  if (samples < 1 || batch < 1 || warmup < 0) {
    std::fprintf(stderr, "error: samples/batch must be positive\n");
    return 2;
  }
  const int pinned = bench::pin_current_thread();
  std::printf(
      "small_parse_benchmark cpu=%d samples=%d batch=%d warmup=%d\n",
      pinned, samples, batch, warmup);
  std::printf(
      "mode case bytes input_checksum wall_p50_ns wall_p95_ns wall_min_ns "
      "cpu_p50_ns cpu_p95_ns cpu_min_ns cpu_cv_percent stable\n");
  for (const small_case& entry : small_cases) {
    if (filter != nullptr && std::strcmp(filter, entry.name) != 0) {
      continue;
    }
    if (run_dom) {
      const auto parsed = reflect::json::parse(entry.input);
      const std::uint64_t full_checksum = fingerprint_parse_result(parsed);
      const latency_summary metrics =
          measure_batches(
              [input = entry.input] { return parse_dom_timing(input); },
              samples, batch, warmup);
      std::printf(
          "dom %s %zu %016llx %.2f %.2f %.2f %.2f %.2f %.2f %.2f %s\n",
          entry.name, entry.input.size(),
          static_cast<unsigned long long>(full_checksum), metrics.wall_p50_ns,
          metrics.wall_p95_ns, metrics.wall_min_ns, metrics.cpu_p50_ns,
          metrics.cpu_p95_ns, metrics.cpu_min_ns, metrics.cpu_cv_percent,
          metrics.checksum_stable ? "yes" : "no");
    }
    if (run_ondemand) {
      const auto parsed = reflect::json::ondemand::parse(entry.input);
      std::uint64_t full_checksum = 0xCBF29CE484222325ULL;
      if (!parsed) {
        const reflect::engine::error& error = parsed.error();
        full_checksum = mix_hash(full_checksum, error.offset);
        full_checksum = mix_hash(full_checksum, static_cast<std::uint64_t>(error.code));
        full_checksum = mix_hash(full_checksum, error.line);
        full_checksum = mix_hash(full_checksum, error.column);
        full_checksum = hash_bytes(full_checksum, error.message);
      } else {
        const reflect::json::ondemand::value root = parsed->root();
        full_checksum = mix_hash(full_checksum, root.size());
        full_checksum = mix_hash(full_checksum, static_cast<std::uint64_t>(root.type()));
      }
      const latency_summary metrics =
          measure_batches(
              [input = entry.input] { return parse_ondemand_timing(input); },
              samples, batch, warmup);
      std::printf(
          "ondemand %s %zu %016llx %.2f %.2f %.2f %.2f %.2f %.2f %.2f %s\n",
          entry.name, entry.input.size(),
          static_cast<unsigned long long>(full_checksum), metrics.wall_p50_ns,
          metrics.wall_p95_ns, metrics.wall_min_ns, metrics.cpu_p50_ns,
          metrics.cpu_p95_ns, metrics.cpu_min_ns, metrics.cpu_cv_percent,
          metrics.checksum_stable ? "yes" : "no");
    }
  }
  return 0;
}
