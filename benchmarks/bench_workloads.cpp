#include "bench_common.hpp"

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
  out.benchmark = "reflect_bench_workloads";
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

std::vector<std::string> single_document_payloads() {
  std::vector<std::string> names;
  for (const std::string& name : bench::payload_names()) {
    if (name != "ndjson") {
      names.push_back(name);
    }
  }
  return names;
}

}  // namespace

int main(int argc, char** argv) {
  bench::options opts;
  const int status = bench::parse_common_args(argc, argv, opts);
  if (status >= 0) {
    return status;
  }
  const std::string mode = opts.mode.empty() ? "validate" : opts.mode;
  if (mode != "validate" && mode != "validate_many" && mode != "stream" &&
      mode != "stream_single" && mode != "patch") {
    std::fprintf(stderr,
                 "error: unknown mode '%s' (expected validate, validate_many, "
                 "stream, stream_single, patch)\n",
                 mode.c_str());
    return 1;
  }

  if (!opts.payload_set) {
    if (mode == "validate_many" || mode == "stream" ||
        mode == "stream_single") {
      opts.payload = mode == "stream_single" ? "records" : "ndjson";
      opts.payload_set = true;
    } else if (mode == "patch") {
      opts.payload = "patch_target";
      opts.payload_set = true;
    }
  }
  if (!known_payload(opts.payload) && opts.payload != "all") {
    std::fprintf(stderr, "error: unknown payload '%s'\n", opts.payload.c_str());
    return 1;
  }
  if (mode == "patch" && opts.payload != "patch_target" &&
      opts.payload != "all") {
    std::fprintf(stderr, "error: patch mode requires payload 'patch_target'\n");
    return 1;
  }
  if (mode == "validate" && opts.payload == "ndjson") {
    std::fprintf(stderr,
                 "error: validate mode evaluates one document; use "
                 "validate_many for ndjson\n");
    return 1;
  }

  std::vector<std::string> standard_payloads;
  if (opts.payload == "all") {
    if (mode == "validate") {
      standard_payloads = single_document_payloads();
    } else if (mode == "patch") {
      standard_payloads = {"patch_target"};
    } else {
      standard_payloads = {"ndjson"};
    }
  } else {
    standard_payloads = {opts.payload};
  }
  std::vector<std::string> hard_payloads = {"records"};
  if (mode == "validate") {
    hard_payloads = bench::hard_payload_names();
  } else if (mode == "patch") {
    hard_payloads = {"patch_target"};
  } else {
    hard_payloads = {"ndjson"};
  }
  const std::vector<bench::run_case> plan =
      bench::build_run_plan(opts, standard_payloads, 50, hard_payloads);

  static constexpr std::string_view kPatch =
      "[{\"op\":\"test\",\"path\":\"/name\",\"value\":\"inventory\"},"
      "{\"op\":\"replace\",\"path\":\"/items/0/price\",\"value\":123.45},"
      "{\"op\":\"add\",\"path\":\"/items/-\",\"value\":{\"id\":999999,"
      "\"name\":\"added\",\"price\":1.0,\"quantity\":1,"
      "\"tags\":[\"new\"]}},"
      "{\"op\":\"remove\",\"path\":\"/items/1\"}]";
  static constexpr std::string_view kSmallRecord =
      "{\"name\":\"John Doe\",\"age\":30,\"active\":true,"
      "\"balance\":12345.67}";

  for (const bench::run_case& run : plan) {
    const std::string& payload_name = run.payload;
    if (mode == "validate" && payload_name == "ndjson") {
      continue;
    }
    if (mode == "patch" && payload_name != "patch_target") {
      std::fprintf(stderr, "error: patch mode requires payload 'patch_target'\n");
      return 1;
    }
    bench::reset_peak_rss();
    const std::string payload =
        mode == "stream_single"
            ? std::string{kSmallRecord}
            : bench::generate_payload(payload_name, run.bytes);
    if (payload.empty()) {
      std::fprintf(stderr, "error: failed to generate payload '%s'\n",
                   payload_name.c_str());
      return 1;
    }
    const int iterations =
        mode == "stream_single" && opts.iterations == 0 ? 20000 : run.iterations;
    const int warmup =
        mode == "stream_single" && opts.warmup == 3 ? 1000 : opts.warmup;

    if (mode == "validate") {
      bool ok = true;
      const bench::timing metrics = bench::measure(
          [&]() -> std::uint64_t {
            if (!reflect::json::validate(payload)) {
              ok = false;
              return 0;
            }
            return static_cast<std::uint64_t>(payload.size());
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      if (!ok) {
        std::fprintf(stderr, "error: validate failed for payload '%s'\n",
                     payload_name.c_str());
        return 1;
      }
      bench::print_result(make_result(opts, run.tier, "validate", payload_name,
                                      payload.size(), iterations, metrics),
                          opts);
    } else if (mode == "validate_many") {
      bool ok = true;
      const bench::timing metrics = bench::measure(
          [&]() -> std::uint64_t {
            auto count = reflect::json::validate_many(
                payload, reflect::json::stream_format::newline_delimited);
            if (!count) {
              ok = false;
              return 0;
            }
            return static_cast<std::uint64_t>(*count);
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      if (!ok) {
        std::fprintf(stderr, "error: validate_many failed for payload '%s'\n",
                     payload_name.c_str());
        return 1;
      }
      bench::print_result(
          make_result(opts, run.tier, "validate_many", payload_name,
                      payload.size(), iterations, metrics),
          opts);
    } else if (mode == "stream") {
      bool ok = true;
      const bench::timing metrics = bench::measure(
          [&]() -> std::uint64_t {
            auto documents = reflect::json::parse_many(
                payload, reflect::json::stream_format::newline_delimited);
            std::uint64_t hash = 1469598103934665603ULL;
            for (;;) {
              auto next = documents.next();
              if (!next) {
                ok = false;
                return 0;
              }
              if (!*next) {
                break;
              }
              const std::string_view source = (*next)->source();
              hash ^= fnv1a(source);
              hash *= 1099511628211ULL;
            }
            return hash;
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      if (!ok) {
        std::fprintf(stderr, "error: stream parse failed for payload '%s'\n",
                     payload_name.c_str());
        return 1;
      }
      bench::print_result(make_result(opts, run.tier, "stream_ndjson",
                                      payload_name, payload.size(), iterations,
                                      metrics),
                          opts);
    } else if (mode == "stream_single") {
      bool ok = true;
      const bench::timing metrics = bench::measure(
          [&]() -> std::uint64_t {
            auto documents = reflect::json::parse_many(payload);
            auto first = documents.next();
            if (!first || !*first) {
              ok = false;
              return 0;
            }
            const std::string_view source = (*first)->source();
            const auto root = (*first)->root();
            std::uint64_t hash = fnv1a(source);
            hash ^= static_cast<std::uint64_t>(root.size());
            hash *= 1099511628211ULL;
            hash ^= static_cast<std::uint64_t>(
                root["name"].as_string().size());
            auto end = documents.next();
            if (!end || *end) {
              ok = false;
              return 0;
            }
            return hash;
          },
          iterations, warmup, payload.size(), opts.rounds);
      if (!ok) {
        std::fprintf(stderr,
                     "error: stream_single failed for payload '%s'\n",
                     payload_name.c_str());
        return 1;
      }
      bench::print_result(make_result(opts, run.tier, "stream_single",
                                      "small_record", payload.size(),
                                      iterations, metrics),
                          opts);
    } else {
      bool ok = true;
      const bench::timing metrics = bench::measure(
          [&]() -> std::uint64_t {
            auto applied = reflect::json::patch::apply_patch(payload, kPatch);
            if (!applied) {
              ok = false;
              return 0;
            }
            return static_cast<std::uint64_t>(applied->node_count()) +
                   static_cast<std::uint64_t>(applied->root().size());
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      if (!ok) {
        std::fprintf(stderr, "error: patch apply failed for payload '%s'\n",
                     payload_name.c_str());
        return 1;
      }
      bench::print_result(make_result(opts, run.tier, "patch_apply",
                                      payload_name, payload.size(), iterations,
                                      metrics),
                          opts);
    }
    bench::gc_release_memory();
  }
  return 0;
}
