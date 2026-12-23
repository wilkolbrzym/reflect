#pragma once

#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif

#include <algorithm>
#include <chrono>
#include <functional>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(__linux__)
#include <sched.h>
#include <unistd.h>
#endif

namespace bench {

struct options {
  bool json = false;
  bool list_isas = false;
  bool pin = true;
  std::string isa;
  std::string payload = "records";
  std::string mode;
  std::string tier = "standard";
  bool payload_set = false;
  int iterations = 0;
  int warmup = 3;
  int rounds = 1;
  int pinned_cpu = -1;
  std::size_t bytes = 262144;
  std::vector<std::size_t> sizes;
  std::vector<std::size_t> large_sizes;
};

struct run_case {
  std::string tier;
  std::string payload;
  std::size_t bytes = 0;
  int iterations = 0;
};

bool parse_size_list(std::string_view text, std::vector<std::size_t>& out);
std::vector<std::size_t> default_large_sizes();
std::vector<std::string> hard_payload_names();

// Builds the tier/payload/size/iteration matrix. When --payload was not given,
// standard_payloads is used for the standard tier, hard_payload_names() for the
// hard tier, and "records" for the large tier; explicit --payload overrides.
std::vector<run_case> build_run_plan(
    const options& opts, const std::vector<std::string>& standard_payloads,
    int default_iterations,
    const std::vector<std::string>& hard_payloads = {});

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

struct memory_status {
  std::uint64_t rss_bytes = 0;
  std::uint64_t peak_rss_bytes = 0;
  std::uint64_t available_bytes = 0;
};

memory_status read_memory_status();
bool reset_peak_rss();
bool gc_release_memory();

// Pins the calling thread to one allowed CPU when affinity APIs are usable.
// Returns the pinned CPU id, or -1 when pinning is unavailable/disabled.
int pin_current_thread();
int current_cpu();

struct timing {
  double min_ns_per_op = 0.0;
  double median_ns_per_op = 0.0;
  double p95_ns_per_op = 0.0;
  double mean_ns_per_op = 0.0;
  double min_mib_per_s = 0.0;
  double median_mib_per_s = 0.0;
  double p95_mib_per_s = 0.0;
  double mean_mib_per_s = 0.0;
  double min_cpu_ns_per_op = 0.0;
  double median_cpu_ns_per_op = 0.0;
  double p95_cpu_ns_per_op = 0.0;
  double mean_cpu_ns_per_op = 0.0;
  double min_cpu_mib_per_s = 0.0;
  double median_cpu_mib_per_s = 0.0;
  double p95_cpu_mib_per_s = 0.0;
  double mean_cpu_mib_per_s = 0.0;
  double cv_percent = 0.0;
  double cpu_cv_percent = 0.0;
  double cpu_per_wall = 0.0;
  std::size_t stalled_iterations = 0;
  int samples = 0;
  int rounds = 0;
  std::uint64_t checksum = 0;
  bool checksum_stable = true;
};

inline double wall_now_ns() noexcept {
  return static_cast<double>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(
          std::chrono::steady_clock::now().time_since_epoch())
          .count());
}

inline double cpu_now_ns() noexcept {
#if defined(CLOCK_THREAD_CPUTIME_ID)
  timespec value{};
  if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &value) == 0) {
    return static_cast<double>(value.tv_sec) * 1e9 +
           static_cast<double>(value.tv_nsec);
  }
#endif
  return wall_now_ns();
}

inline double median_sorted(const std::vector<double>& values) noexcept {
  if (values.empty()) {
    return 0.0;
  }
  const std::size_t count = values.size();
  return count % 2 == 0 ? (values[count / 2 - 1] + values[count / 2]) * 0.5
                        : values[count / 2];
}

inline double percentile_sorted(const std::vector<double>& values,
                                int percentile) noexcept {
  if (values.empty()) {
    return 0.0;
  }
  const std::size_t count = values.size();
  const std::size_t p = static_cast<std::size_t>(percentile);
  const std::size_t index =
      std::min(count - 1, (count * p + 99) / 100 - (p == 0 ? 0 : 1));
  return values[index];
}

inline double coefficient_of_variation(const std::vector<double>& values,
                                       double mean) noexcept {
  if (values.size() < 2 || mean <= 0.0) {
    return 0.0;
  }
  double sum_squares = 0.0;
  for (const double value : values) {
    const double diff = value - mean;
    sum_squares += diff * diff;
  }
  const double variance =
      sum_squares / static_cast<double>(values.size() - 1);
  return std::sqrt(variance) / mean * 100.0;
}

struct sample {
  double wall_ns = 0.0;
  double cpu_ns = 0.0;
};

inline timing summarize_samples(std::vector<sample>& samples,
                                std::uint64_t checksum, bool stable,
                                int rounds, std::size_t bytes_per_op) {
  std::vector<double> wall;
  std::vector<double> cpu;
  wall.reserve(samples.size());
  cpu.reserve(samples.size());
  for (const sample& value : samples) {
    wall.push_back(value.wall_ns);
    cpu.push_back(value.cpu_ns);
  }
  std::sort(wall.begin(), wall.end());
  std::sort(cpu.begin(), cpu.end());
  const std::size_t count = wall.size();
  double wall_sum = 0.0;
  double cpu_sum = 0.0;
  for (const double value : wall) {
    wall_sum += value;
  }
  for (const double value : cpu) {
    cpu_sum += value;
  }
  const double wall_mean =
      count == 0 ? 0.0 : wall_sum / static_cast<double>(count);
  const double cpu_mean =
      count == 0 ? 0.0 : cpu_sum / static_cast<double>(count);
  const double wall_median = median_sorted(wall);
  const double cpu_median = median_sorted(cpu);
  const double mib = static_cast<double>(bytes_per_op) / (1024.0 * 1024.0);
  timing result;
  result.samples = static_cast<int>(count);
  result.rounds = rounds;
  result.min_ns_per_op = count == 0 ? 0.0 : wall.front();
  result.median_ns_per_op = wall_median;
  result.p95_ns_per_op = percentile_sorted(wall, 95);
  result.mean_ns_per_op = wall_mean;
  result.min_mib_per_s =
      count == 0 || wall.back() <= 0.0 ? 0.0 : mib * 1e9 / wall.back();
  result.median_mib_per_s =
      wall_median > 0.0 ? mib * 1e9 / wall_median : 0.0;
  result.p95_mib_per_s =
      result.p95_ns_per_op > 0.0 ? mib * 1e9 / result.p95_ns_per_op : 0.0;
  result.mean_mib_per_s = wall_mean > 0.0 ? mib * 1e9 / wall_mean : 0.0;
  result.min_cpu_ns_per_op = count == 0 ? 0.0 : cpu.front();
  result.median_cpu_ns_per_op = cpu_median;
  result.p95_cpu_ns_per_op = percentile_sorted(cpu, 95);
  result.mean_cpu_ns_per_op = cpu_mean;
  result.min_cpu_mib_per_s =
      count == 0 || cpu.back() <= 0.0 ? 0.0 : mib * 1e9 / cpu.back();
  result.median_cpu_mib_per_s =
      cpu_median > 0.0 ? mib * 1e9 / cpu_median : 0.0;
  result.p95_cpu_mib_per_s =
      result.p95_cpu_ns_per_op > 0.0
          ? mib * 1e9 / result.p95_cpu_ns_per_op
          : 0.0;
  result.mean_cpu_mib_per_s =
      cpu_mean > 0.0 ? mib * 1e9 / cpu_mean : 0.0;
  result.cv_percent = coefficient_of_variation(wall, wall_mean);
  result.cpu_cv_percent = coefficient_of_variation(cpu, cpu_mean);
  result.cpu_per_wall =
      wall_median > 0.0 && cpu_median > 0.0 ? cpu_median / wall_median : 0.0;
  result.stalled_iterations = 0;
  if (wall_median > 0.0) {
    const double threshold = wall_median * 2.0;
    for (const double value : wall) {
      if (value > threshold) {
        ++result.stalled_iterations;
      }
    }
  }
  result.checksum = checksum;
  result.checksum_stable = stable;
  return result;
}

template <class Fn>
timing measure(Fn&& fn, int iterations, int warmup, std::size_t bytes_per_op,
               int rounds = 1) {
  if (iterations < 1) {
    iterations = 1;
  }
  if (warmup < 0) {
    warmup = 0;
  }
  if (rounds < 1) {
    rounds = 1;
  }
  volatile std::uint64_t sink = 0;
  for (int i = 0; i < warmup; ++i) {
    const std::uint64_t value = fn();
    sink = sink ^ value;
  }
  std::vector<sample> samples;
  samples.reserve(static_cast<std::size_t>(iterations) *
                  static_cast<std::size_t>(rounds));
  bool have_checksum = false;
  std::uint64_t first_checksum = 0;
  std::uint64_t last_checksum = 0;
  bool checksum_stable = true;
  for (int round = 0; round < rounds; ++round) {
    for (int i = 0; i < iterations; ++i) {
      const double wall_start = wall_now_ns();
      const double cpu_start = cpu_now_ns();
      const std::uint64_t value = fn();
      const double cpu_end = cpu_now_ns();
      const double wall_end = wall_now_ns();
      sink = sink ^ value;
      last_checksum = value;
      if (!have_checksum) {
        first_checksum = value;
        have_checksum = true;
      } else if (value != first_checksum) {
        checksum_stable = false;
      }
      samples.push_back(sample{wall_end - wall_start, cpu_end - cpu_start});
    }
  }
  (void)sink;
  return summarize_samples(samples, last_checksum, checksum_stable, rounds,
                           bytes_per_op);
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
  std::string tier;
  std::size_t bytes = 0;
  int iterations = 0;
  int warmup = 0;
  int rounds = 0;
  int pinned_cpu = -1;
  std::uint64_t rss_peak_bytes = 0;
  timing metrics;
};

void print_result(const result& value, const options& opts);

}  // namespace bench
