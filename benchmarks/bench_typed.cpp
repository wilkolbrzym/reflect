#include "bench_common.hpp"

#include <string>
#include <tuple>
#include <vector>

import reflect;

struct benchmark_record {
  int id = 0;
  std::string name;
  bool active = false;
  double score = 0.0;
};

auto reflect_fields(const benchmark_record&) {
  return std::tuple{
      reflect::engine::field{"id", &benchmark_record::id},
      reflect::engine::field{"name", &benchmark_record::name},
      reflect::engine::field{"active", &benchmark_record::active},
      reflect::engine::field{"score", &benchmark_record::score},
  };
}

namespace {

bench::result make_result(const bench::options& opts,
                          const std::string& tier, const std::string& mode,
                          std::size_t bytes, int iterations,
                          const bench::timing& metrics) {
  bench::result out;
  out.label = bench::run_label();
  out.benchmark = "reflect_bench_typed";
  out.mode = mode;
  out.payload = opts.payload;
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

}  // namespace

int main(int argc, char** argv) {
  bench::options opts;
  const int status = bench::parse_common_args(argc, argv, opts);
  if (status >= 0) {
    return status;
  }

  if (opts.payload != "records") {
    std::fprintf(stderr,
                 "error: typed benchmark only supports payload 'records'\n");
    return 1;
  }

  bool run_parse = false;
  bool run_stringify = false;
  const std::string& mode = opts.mode;
  if (mode.empty() || mode == "parse" || mode == "typed_parse") {
    run_parse = true;
  } else if (mode == "stringify" || mode == "typed_stringify") {
    run_stringify = true;
  } else if (mode == "both" || mode == "all") {
    run_parse = true;
    run_stringify = true;
  } else {
    std::fprintf(stderr,
                 "error: unknown mode '%s' (expected parse, stringify, both)\n",
                 mode.c_str());
    return 1;
  }

  const int default_iterations = 50;
  const std::vector<bench::run_case> plan = bench::build_run_plan(
      opts, {"records"}, default_iterations, {"records"});
  for (const bench::run_case& run : plan) {
    bench::reset_peak_rss();
    const std::string payload =
        bench::generate_payload("records", run.bytes);
    if (payload.empty()) {
      std::fprintf(stderr, "error: failed to generate records payload\n");
      return 1;
    }
    const int iterations = run.iterations;

  if (run_parse) {
    bool parse_ok = true;
    const bench::timing metrics = bench::measure(
        [&]() -> std::uint64_t {
          auto parsed =
              reflect::json::parse<std::vector<benchmark_record>>(payload);
          if (!parsed) {
            parse_ok = false;
            return 0;
          }
          std::uint64_t checksum =
              static_cast<std::uint64_t>(parsed->size());
          if (!parsed->empty()) {
            const benchmark_record& first = parsed->front();
            const benchmark_record& last = parsed->back();
            checksum += static_cast<std::uint64_t>(first.id);
            checksum += static_cast<std::uint64_t>(last.id);
            checksum += static_cast<std::uint64_t>(first.name.size());
          }
          return checksum;
        },
        iterations, opts.warmup, payload.size(), opts.rounds);
    if (!parse_ok) {
      std::fprintf(stderr, "error: typed parse failed for records payload\n");
      return 1;
    }
    bench::print_result(make_result(opts, run.tier, "typed_parse",
                                    payload.size(), iterations, metrics),
                        opts);
  }

  if (run_stringify) {
    auto parsed = reflect::json::parse<std::vector<benchmark_record>>(payload);
    if (!parsed) {
      std::fprintf(stderr, "error: typed parse failed while preparing stringify\n");
      return 1;
    }
    const std::vector<benchmark_record> values = std::move(*parsed);
    const bench::timing metrics = bench::measure(
        [&]() -> std::uint64_t {
          const std::string out = reflect::json::stringify(values);
          const std::uint64_t first =
              out.empty() ? 0ULL
                          : static_cast<std::uint64_t>(
                                static_cast<unsigned char>(out.front()));
          return static_cast<std::uint64_t>(out.size()) ^ first;
        },
        iterations, opts.warmup, payload.size(), opts.rounds);
    bench::print_result(make_result(opts, run.tier, "typed_stringify",
                                    payload.size(), iterations, metrics),
                        opts);
  }
    bench::gc_release_memory();
  }
  return 0;
}
