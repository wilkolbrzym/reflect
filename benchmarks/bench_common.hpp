#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bench {

struct options {
  bool json = false;
  bool list_isas = false;
  std::string isa;
  std::string payload = "records";
  std::string mode;
  int iterations = 0;
  int warmup = 3;
  std::size_t bytes = 262144;
};

// Returns -1 when execution should continue, otherwise the process exit code.
int parse_common_args(int argc, char** argv, options& opts);

std::vector<std::string> supported_isas();
std::string compiler_info();
std::string build_type();
std::string target_arch();
std::string active_isa_name();
std::string run_label();

std::vector<std::string> payload_names();
std::string generate_payload(std::string_view name, std::size_t target_bytes);

struct timing {
  double min_ns_per_op = 0.0;
  double median_ns_per_op = 0.0;
  double p95_ns_per_op = 0.0;
  double mean_ns_per_op = 0.0;
  double min_mib_per_s = 0.0;
  double median_mib_per_s = 0.0;
  double p95_mib_per_s = 0.0;
  double mean_mib_per_s = 0.0;
  std::uint64_t checksum = 0;
  bool checksum_stable = true;
};

template <class Fn>
timing measure(Fn&& fn, int iterations, int warmup, std::size_t bytes_per_op) {
  volatile std::uint64_t sink = 0;
  std::uint64_t last_checksum = 0;
  for (int i = 0; i < warmup; ++i) {
    const std::uint64_t value = fn();
    sink = sink ^ value;
  }
  std::vector<double> samples;
  samples.reserve(static_cast<std::size_t>(iterations));
  bool have_checksum = false;
  std::uint64_t first_checksum = 0;
  bool checksum_stable = true;
  for (int i = 0; i < iterations; ++i) {
    const auto start = std::chrono::steady_clock::now();
    const std::uint64_t value = fn();
    const auto end = std::chrono::steady_clock::now();
    sink = sink ^ value;
    last_checksum = value;
    if (!have_checksum) {
      first_checksum = value;
      have_checksum = true;
    } else if (value != first_checksum) {
      checksum_stable = false;
    }
    samples.push_back(std::chrono::duration<double, std::nano>(end - start).count());
  }
  std::sort(samples.begin(), samples.end());
  const std::size_t count = samples.size();
  const double median =
      count % 2 == 0 ? (samples[count / 2 - 1] + samples[count / 2]) * 0.5
                     : samples[count / 2];
  const std::size_t p95_index =
      count == 0 ? 0 : std::min(count - 1, (count * 95 + 99) / 100 - 1);
  double sum = 0.0;
  for (const double value : samples) {
    sum += value;
  }
  const double mean = count == 0 ? 0.0 : sum / static_cast<double>(count);
  const double mib = static_cast<double>(bytes_per_op) / (1024.0 * 1024.0);
  timing result;
  result.min_ns_per_op = count == 0 ? 0.0 : samples.front();
  result.median_ns_per_op = median;
  result.p95_ns_per_op = count == 0 ? 0.0 : samples[p95_index];
  result.mean_ns_per_op = mean;
  result.min_mib_per_s = count == 0 || samples.back() <= 0.0
                             ? 0.0
                             : mib * 1e9 / samples.back();
  result.median_mib_per_s =
      median > 0.0 ? mib * 1e9 / median : 0.0;
  result.p95_mib_per_s = result.p95_ns_per_op > 0.0
                             ? mib * 1e9 / result.p95_ns_per_op
                             : 0.0;
  result.mean_mib_per_s = mean > 0.0 ? mib * 1e9 / mean : 0.0;
  result.checksum = last_checksum;
  result.checksum_stable = checksum_stable;
  return result;
}

struct result {
  std::string benchmark;
  std::string label;
  std::string mode;
  std::string payload;
  std::string isa;
  std::string requested_isa;
  std::string compiler;
  std::string build_type;
  std::string arch;
  std::size_t bytes = 0;
  int iterations = 0;
  int warmup = 0;
  timing metrics;
};

void print_result(const result& value, const options& opts);

}  // namespace bench
