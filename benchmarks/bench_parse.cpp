#include "bench_common.hpp"

import reflect;

namespace {

bool known_payload(const std::string& name) {
  for (const std::string& candidate : bench::payload_names()) {
    if (candidate == name) {
      return true;
    }
  }
  return false;
}

bench::result make_result(const bench::options& opts,
                          const std::string& tier, const std::string& mode,
                          const std::string& payload_name, std::size_t bytes,
                          int iterations, const bench::timing& metrics) {
  bench::result out;
  out.label = bench::run_label();
  out.benchmark = "reflect_bench_parse";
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

}  // namespace

int main(int argc, char** argv) {
  bench::options opts;
  const int status = bench::parse_common_args(argc, argv, opts);
  if (status >= 0) {
    return status;
  }

  bool run_parse = false;
  bool run_stringify = false;
  const std::string& mode = opts.mode;
  if (mode.empty() || mode == "parse" || mode == "dom_parse") {
    run_parse = true;
  } else if (mode == "stringify" || mode == "dom_stringify") {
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

  if (!known_payload(opts.payload) && opts.payload != "all") {
    std::fprintf(stderr,
                 "error: unknown payload '%s' (expected records, strings, "
                 "numbers, nested, all)\n",
                 opts.payload.c_str());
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

    if (run_parse) {
      bool parse_ok = true;
      const bench::timing metrics = bench::measure(
          [&]() -> std::uint64_t {
            auto doc = reflect::json::parse(payload);
            if (!doc) {
              parse_ok = false;
              return 0;
            }
            return static_cast<std::uint64_t>(doc->node_count()) +
                   static_cast<std::uint64_t>(doc->root().size());
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      if (!parse_ok) {
        std::fprintf(stderr, "error: DOM parse failed for payload '%s'\n",
                     payload_name.c_str());
        return 1;
      }
      bench::print_result(make_result(opts, run.tier, "dom_parse", payload_name,
                                      payload.size(), iterations, metrics),
                          opts);
    }

    if (run_stringify) {
      auto doc = reflect::json::parse(payload);
      if (!doc) {
        std::fprintf(stderr, "error: DOM parse failed for payload '%s'\n",
                     payload_name.c_str());
        return 1;
      }
      const bench::timing metrics = bench::measure(
          [&]() -> std::uint64_t {
            const std::string out = reflect::json::stringify(*doc);
            const std::uint64_t first =
                out.empty() ? 0ULL
                            : static_cast<std::uint64_t>(
                                  static_cast<unsigned char>(out.front()));
            return static_cast<std::uint64_t>(out.size()) ^ first;
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      bench::print_result(make_result(opts, run.tier, "dom_stringify", payload_name,
                                      payload.size(), iterations, metrics),
                          opts);
    }
    bench::gc_release_memory();
  }
  return 0;
}
