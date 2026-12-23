#include "bench_common.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

import reflect;

namespace {

bench::result make_result(const bench::options& opts,
                          const std::string& tier, const std::string& mode,
                          const std::string& payload_name, std::size_t bytes,
                          int iterations, const bench::timing& metrics) {
  bench::result out;
  out.label = bench::run_label();
  out.benchmark = "reflect_bench_simd";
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

std::string make_classify_buffer(std::size_t target_bytes) {
  std::string buffer = bench::generate_payload("records", target_bytes);
  if (buffer.size() < 64) {
    buffer.append(64 - buffer.size(), ' ');
  }
  const std::size_t remainder = buffer.size() % 64;
  if (remainder != 0) {
    buffer.append(64 - remainder, ' ');
  }
  return buffer;
}

std::string make_plain_buffer(std::size_t target_bytes) {
  std::size_t size = target_bytes < 1024 ? 1024 : target_bytes;
  size = (size / 64) * 64;
  std::string buffer(size, 'a');
  for (std::size_t index = 1020; index < buffer.size(); index += 1021) {
    buffer[index] = '"';
  }
  return buffer;
}

std::string make_whitespace_buffer(std::size_t target_bytes) {
  std::size_t size = target_bytes < 64 ? 64 : target_bytes;
  size = (size / 64) * 64;
  static constexpr char whitespace[] = {' ', '\t', '\n', '\r'};
  std::string buffer(size, ' ');
  for (std::size_t index = 0; index < buffer.size(); ++index) {
    buffer[index] = whitespace[index % 4];
  }
  return buffer;
}

std::string make_digits_buffer(std::size_t target_bytes, std::size_t& chunks) {
  constexpr std::size_t chunk_size = 18;
  std::size_t count = target_bytes / chunk_size;
  if (count == 0) {
    count = 1;
  }
  std::string buffer;
  buffer.reserve(count * chunk_size);
  for (std::size_t index = 0; index < count; ++index) {
    std::string digits = std::to_string((index * 7919U + 13U) % 1000000000U);
    if (digits.size() < chunk_size) {
      buffer.append(chunk_size - digits.size(), '0');
    }
    buffer += digits;
  }
  chunks = count;
  return buffer;
}

bool mode_enabled(const std::string& requested, std::string_view name) {
  return requested == "all" || requested == name;
}

}  // namespace

int main(int argc, char** argv) {
  bench::options opts;
  const int status = bench::parse_common_args(argc, argv, opts);
  if (status >= 0) {
    return status;
  }

  const std::string& mode = opts.mode;
  const bool all = mode.empty() || mode == "all";
  if (!all && mode != "classify" && mode != "plain" && mode != "whitespace" &&
      mode != "digits") {
    std::fprintf(stderr,
                 "error: unknown mode '%s' (expected classify, plain, "
                 "whitespace, digits, all)\n",
                 mode.c_str());
    return 1;
  }
  const int default_iterations = 200;
  const std::vector<bench::run_case> plan = bench::build_run_plan(
      opts, {opts.payload}, default_iterations, {opts.payload});
  const std::string requested = mode.empty() ? "all" : mode;
  for (const bench::run_case& run : plan) {
  const int iterations = run.iterations;

  if (mode_enabled(requested, "classify")) {
    const std::string buffer = make_classify_buffer(run.bytes);
    const std::size_t blocks = buffer.size() / 64;
    const char* const data = buffer.data();
    const bench::timing metrics = bench::measure(
        [&]() -> std::uint64_t {
          std::uint64_t checksum = 0;
          for (std::size_t block = 0; block < blocks; ++block) {
            const reflect::simd::block_masks masks =
                reflect::simd::classify_block(data + block * 64);
            checksum ^= masks.whitespace;
            checksum ^= masks.structural;
            checksum ^= masks.quote;
            checksum ^= masks.backslash;
            checksum ^= masks.control;
            checksum ^= masks.non_ascii;
            checksum ^= masks.digits;
          }
          return checksum;
        },
        iterations, opts.warmup, blocks * 64, opts.rounds);
    bench::print_result(
        make_result(opts, run.tier, "simd_classify", run.payload, blocks * 64, iterations, metrics),
        opts);
  }

  if (mode_enabled(requested, "plain")) {
    const std::string buffer = make_plain_buffer(run.bytes);
    const std::string_view view = buffer;
    const bench::timing metrics = bench::measure(
        [&]() -> std::uint64_t {
          std::uint64_t checksum = 0;
          std::size_t position = 0;
          while (position < view.size()) {
            const std::size_t end = reflect::simd::scan_plain_run(view, position);
            checksum += static_cast<std::uint64_t>(end - position);
            if (end >= view.size()) {
              break;
            }
            position = end + 1;
          }
          return checksum;
        },
        iterations, opts.warmup, view.size(), opts.rounds);
    bench::print_result(make_result(opts, run.tier, "simd_scan_plain", run.payload, view.size(),
                                    iterations, metrics),
                        opts);
  }

  if (mode_enabled(requested, "whitespace")) {
    const std::string buffer = make_whitespace_buffer(run.bytes);
    const std::string_view view = buffer;
    const bench::timing metrics = bench::measure(
        [&]() -> std::uint64_t {
          const std::size_t end = reflect::simd::skip_whitespace(view, 0);
          return static_cast<std::uint64_t>(end);
        },
        iterations, opts.warmup, view.size(), opts.rounds);
    bench::print_result(make_result(opts, run.tier, "simd_skip_whitespace", run.payload, view.size(),
                                    iterations, metrics),
                        opts);
  }

  if (mode_enabled(requested, "digits")) {
    std::size_t chunks = 0;
    const std::string buffer = make_digits_buffer(run.bytes, chunks);
    const char* const data = buffer.data();
    bool digits_ok = true;
    const bench::timing metrics = bench::measure(
        [&]() -> std::uint64_t {
          std::uint64_t checksum = 0;
          for (std::size_t chunk = 0; chunk < chunks; ++chunk) {
            std::uint64_t value = 0;
            if (!reflect::simd::parse_u64_digits(data + chunk * 18, 18, value)) {
              digits_ok = false;
              return 0;
            }
            checksum ^= value;
          }
          return checksum;
        },
        iterations, opts.warmup, chunks * 18, opts.rounds);
    if (!digits_ok) {
      std::fprintf(stderr, "error: parse_u64_digits rejected benchmark input\n");
      return 1;
    }
    bench::print_result(make_result(opts, run.tier, "simd_parse_u64_digits", run.payload, chunks * 18,
                                    iterations, metrics),
                        opts);
  }
  bench::gc_release_memory();
  }

  return 0;
}
