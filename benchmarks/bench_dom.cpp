#include "bench_common.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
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

bench::result make_result(const bench::options& opts, const std::string& tier,
                          const std::string& mode,
                          const std::string& payload_name, std::size_t bytes,
                          int iterations, const bench::timing& metrics) {
  bench::result out;
  out.label = bench::run_label();
  out.benchmark = "reflect_bench_dom";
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

std::uint64_t parse_checksum(const reflect::engine::document& doc) noexcept {
  return static_cast<std::uint64_t>(doc.node_count()) +
         static_cast<std::uint64_t>(doc.root().size());
}

}  // namespace

int main(int argc, char** argv) {
  bench::options opts;
  const int status = bench::parse_common_args(argc, argv, opts);
  if (status >= 0) {
    return status;
  }
  const std::string mode = opts.mode.empty() ? "parse" : opts.mode;
  if (mode != "parse" && mode != "parse_many" && mode != "all" &&
      mode != "borrowed" && mode != "reuse") {
    std::fprintf(stderr,
                 "error: unknown mode '%s' (expected parse, parse_many, all, "
                 "borrowed, reuse)\n",
                 mode.c_str());
    return 1;
  }
  if (!known_payload(opts.payload) && opts.payload != "all") {
    std::fprintf(stderr, "error: unknown payload '%s' (expected records, "
                         "strings, numbers, nested, ndjson, all)\n",
                 opts.payload.c_str());
    return 1;
  }
  if (mode == "parse_many") {
    opts.payload = "ndjson";
    opts.payload_set = true;
  }

  if (mode == "borrowed" || mode == "reuse") {
    std::vector<std::string> payloads;
    if (opts.payload == "all") {
      for (const std::string& name : bench::payload_names()) {
        if (name != "ndjson") {
          payloads.push_back(name);
        }
      }
    } else {
      payloads = {opts.payload};
    }
    const std::vector<bench::run_case> plan =
        bench::build_run_plan(opts, payloads, 50);
    for (const bench::run_case& run : plan) {
      bench::reset_peak_rss();
      const std::string payload =
          bench::generate_payload(run.payload, run.bytes);
      if (payload.empty()) {
        std::fprintf(stderr, "error: failed to generate payload '%s'\n",
                     run.payload.c_str());
        return 1;
      }
      const int iterations = run.iterations;
      reflect::json::dom::parser parser;
      const reflect::json::dom::padded_string padded{payload};
      bool ok = true;
      if (mode == "borrowed") {
        const bench::timing borrowed = bench::measure(
            [&]() -> std::uint64_t {
              auto doc = parser.parse_borrowed(
                  reflect::json::padded_string_view{padded});
              if (!doc) {
                ok = false;
                return 0;
              }
              return parse_checksum(*doc);
            },
            iterations, opts.warmup, payload.size(), opts.rounds);
        auto baseline_doc = reflect::json::parse(payload);
        auto borrowed_doc = parser.parse_borrowed(
            reflect::json::padded_string_view{padded});
        if (!ok || !baseline_doc || !borrowed_doc ||
            reflect::json::stringify(*baseline_doc) !=
                reflect::json::stringify(*borrowed_doc)) {
          std::fprintf(stderr,
                       "error: borrowed parse mismatch for '%s'\n",
                       run.payload.c_str());
          return 1;
        }
        bench::print_result(
            make_result(opts, run.tier, "facade_borrowed_parse",
                        run.payload, payload.size(), iterations, borrowed),
            opts);
      } else {
        reflect::engine::document target;
        const bench::timing reuse = bench::measure(
            [&]() -> std::uint64_t {
              auto parsed = parser.parse_into(target, payload);
              if (!parsed) {
                ok = false;
                return 0;
              }
              return parse_checksum(target);
            },
            iterations, opts.warmup, payload.size(), opts.rounds);
        auto baseline_doc = reflect::json::parse(payload);
        if (!ok || !baseline_doc ||
            reflect::json::stringify(*baseline_doc) !=
                reflect::json::stringify(target)) {
          std::fprintf(stderr, "error: parse_into mismatch for '%s'\n",
                       run.payload.c_str());
          return 1;
        }
        bench::print_result(
            make_result(opts, run.tier, "facade_parse_into", run.payload,
                        payload.size(), iterations, reuse),
            opts);
      }
      bench::gc_release_memory();
    }
  }

  if (mode == "parse" || mode == "all") {
    std::vector<std::string> payloads;
    if (opts.payload == "all") {
      for (const std::string& name : bench::payload_names()) {
        if (name != "ndjson") {
          payloads.push_back(name);
        }
      }
    } else {
      payloads = {opts.payload};
    }
    const std::vector<bench::run_case> plan =
        bench::build_run_plan(opts, payloads, 50);
    for (const bench::run_case& run : plan) {
      bench::reset_peak_rss();
      const std::string payload =
          bench::generate_payload(run.payload, run.bytes);
      if (payload.empty()) {
        std::fprintf(stderr, "error: failed to generate payload '%s'\n",
                     run.payload.c_str());
        return 1;
      }
      const int iterations = run.iterations;
      reflect::json::dom::parser parser;
      const reflect::json::dom::padded_string padded{payload};

      bool ok = true;
      const bench::timing baseline = bench::measure(
          [&]() -> std::uint64_t {
            auto doc = reflect::json::parse(payload);
            if (!doc) {
              ok = false;
              return 0;
            }
            return parse_checksum(*doc);
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      const bench::timing facade = bench::measure(
          [&]() -> std::uint64_t {
            auto doc = parser.parse(payload);
            if (!doc) {
              ok = false;
              return 0;
            }
            return parse_checksum(*doc);
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      const bench::timing padded_timing = bench::measure(
          [&]() -> std::uint64_t {
            auto doc = parser.parse(padded);
            if (!doc) {
              ok = false;
              return 0;
            }
            return parse_checksum(*doc);
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      if (!ok) {
        std::fprintf(stderr, "error: DOM parse failed for payload '%s'\n",
                     run.payload.c_str());
        return 1;
      }
      auto baseline_doc = reflect::json::parse(payload);
      auto facade_doc = parser.parse(padded);
      if (!baseline_doc || !facade_doc ||
          reflect::json::stringify(*baseline_doc) !=
              reflect::json::stringify(*facade_doc) ||
          baseline.checksum != facade.checksum ||
          baseline.checksum != padded_timing.checksum) {
        std::fprintf(stderr, "error: parse checksum mismatch for '%s'\n",
                     run.payload.c_str());
        return 1;
      }
      bench::print_result(make_result(opts, run.tier, "baseline_parse",
                                      run.payload, payload.size(), iterations,
                                      baseline),
                          opts);
      bench::print_result(make_result(opts, run.tier, "facade_parse",
                                      run.payload, payload.size(), iterations,
                                      facade),
                          opts);
      bench::print_result(make_result(opts, run.tier, "facade_padded_parse",
                                      run.payload, payload.size(), iterations,
                                      padded_timing),
                          opts);
      bench::gc_release_memory();
    }
  }

  if (mode == "parse_many" || mode == "all") {
    if (!opts.payload_set || opts.payload != "ndjson") {
      opts.payload = "ndjson";
      opts.payload_set = true;
    }
    const std::vector<bench::run_case> plan =
        bench::build_run_plan(opts, {"ndjson"}, 50);
    for (const bench::run_case& run : plan) {
      bench::reset_peak_rss();
      const std::string payload =
          bench::generate_payload(run.payload, run.bytes);
      if (payload.empty()) {
        std::fprintf(stderr, "error: failed to generate payload '%s'\n",
                     run.payload.c_str());
        return 1;
      }
      const int iterations = run.iterations;
      reflect::json::dom::parser parser;

      bool ok = true;
      const bench::timing baseline = bench::measure(
          [&]() -> std::uint64_t {
            auto stream = reflect::json::parse_many(
                payload, reflect::json::stream_format::newline_delimited);
            std::uint64_t hash = 1469598103934665603ULL;
            std::size_t count = 0;
            for (;;) {
              auto next = stream.next();
              if (!next) {
                ok = false;
                return 0;
              }
              if (!*next) {
                break;
              }
              hash ^= fnv1a((*next)->source());
              hash *= 1099511628211ULL;
              ++count;
            }
            return hash ^ count;
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      const bench::timing facade = bench::measure(
          [&]() -> std::uint64_t {
            auto stream = parser.parse_many(
                payload, reflect::json::stream_format::newline_delimited);
            std::uint64_t hash = 1469598103934665603ULL;
            std::size_t count = 0;
            for (;;) {
              auto next = stream.next();
              if (!next) {
                ok = false;
                return 0;
              }
              if (!*next) {
                break;
              }
              hash ^= fnv1a((*next)->source());
              hash *= 1099511628211ULL;
              ++count;
            }
            return hash ^ count;
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      if (!ok || baseline.checksum != facade.checksum) {
        std::fprintf(stderr, "error: parse_many checksum mismatch for '%s'\n",
                     run.payload.c_str());
        return 1;
      }
      bench::print_result(make_result(opts, run.tier, "baseline_parse_many",
                                      run.payload, payload.size(), iterations,
                                      baseline),
                          opts);
      bench::print_result(make_result(opts, run.tier, "facade_parse_many",
                                      run.payload, payload.size(), iterations,
                                      facade),
                          opts);
      bench::gc_release_memory();
    }
  }
  return 0;
}
