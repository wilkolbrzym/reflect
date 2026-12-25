#include "bench_common.hpp"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

import reflect.engine;
import reflect.engine.format;
import reflect.json.lazy_scan;
import reflect.json.ondemand;
import reflect.json.scanner;

namespace {

std::uint64_t mix_value(std::uint64_t value) noexcept {
  value += 0x9E3779B97F4A7C15ULL;
  value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
  value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
  return value ^ (value >> 31);
}

std::uint64_t token_digest(std::uint32_t kind, std::uint32_t begin,
                           std::uint32_t end, std::uint32_t count) noexcept {
  const std::uint64_t fields =
      (static_cast<std::uint64_t>(begin) << 32) ^
      (static_cast<std::uint64_t>(end) << 1) ^
      (static_cast<std::uint64_t>(count) << 17) ^
      static_cast<std::uint64_t>(kind);
  return mix_value(fields);
}

// Order-independent digest over the canonical token record set. Eager tokens
// hash directly; lazy events hash scalar events and container_end events so
// both sides cover exactly the same (kind, begin, end, count) records.
std::uint64_t checksum_tape(const reflect::json::scanner::structural_index& idx) {
  std::uint64_t sum = 0;
  for (const auto& item : idx.tokens()) {
    sum += token_digest(static_cast<std::uint32_t>(item.kind), item.begin,
                        item.end, item.count);
  }
  return mix_value(sum + static_cast<std::uint64_t>(idx.size()));
}

bench::result make_result(const bench::options& opts, const std::string& tier,
                          const std::string& mode,
                          const std::string& payload_name, std::size_t bytes,
                          int iterations, const bench::timing& metrics) {
  bench::result out;
  out.label = bench::run_label();
  out.benchmark = "reflect_bench_lazy_scan";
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

std::uint64_t lazy_walk_checksum(std::string_view input, bool& ok) {
  auto doc = reflect::json::lazy::lazy_document::scan(input);
  if (!doc) {
    ok = false;
    return 0;
  }
  auto walker = doc->walk();
  std::uint64_t sum = 0;
  std::size_t count = 0;
  for (;;) {
    reflect::json::lazy::event item;
    const auto status = walker.next(item);
    if (status == reflect::json::lazy::cursor_status::end) {
      break;
    }
    if (status == reflect::json::lazy::cursor_status::error) {
      ok = false;
      return 0;
    }
    const bool counted =
        item.container_end ||
        (item.kind != reflect::json::scanner::token_kind::array &&
         item.kind != reflect::json::scanner::token_kind::object);
    if (counted) {
      sum += token_digest(static_cast<std::uint32_t>(item.kind), item.begin,
                          item.end, item.count);
      ++count;
    }
  }
  return mix_value(sum + count);
}

std::uint64_t eager_walk_checksum(std::string_view input, bool& ok) {
  auto index = reflect::json::scanner::build(input);
  if (!index) {
    ok = false;
    return 0;
  }
  return checksum_tape(*index);
}

}  // namespace

int main(int argc, char** argv) {
  bench::options opts;
  const int status = bench::parse_common_args(argc, argv, opts);
  if (status >= 0) {
    return status;
  }

  bool run_eager_scan = false;
  bool run_lazy_open = false;
  bool run_eager_walk = false;
  bool run_lazy_walk = false;
  bool run_lazy_prefix = false;
  bool run_ondemand_parse = false;
  bool run_ondemand_traverse = false;
  bool explicit_traverse = false;
  const std::string& mode = opts.mode;
  if (mode.empty() || mode == "all") {
    run_eager_scan = true;
    run_lazy_open = true;
    run_eager_walk = true;
    run_lazy_walk = true;
    run_lazy_prefix = true;
    run_ondemand_parse = true;
    run_ondemand_traverse = true;
  } else if (mode == "eager_scan") {
    run_eager_scan = true;
  } else if (mode == "lazy_open") {
    run_lazy_open = true;
  } else if (mode == "eager_walk") {
    run_eager_walk = true;
  } else if (mode == "lazy_walk") {
    run_lazy_walk = true;
  } else if (mode == "lazy_prefix") {
    run_lazy_prefix = true;
  } else if (mode == "ondemand_parse") {
    run_ondemand_parse = true;
  } else if (mode == "ondemand_traverse") {
    run_ondemand_traverse = true;
    explicit_traverse = true;
  } else {
    std::fprintf(
        stderr,
        "error: unknown mode '%s' (expected eager_scan, lazy_open, "
        "eager_walk, lazy_walk, lazy_prefix, ondemand_parse, "
        "ondemand_traverse, all)\n",
        mode.c_str());
    return 1;
  }

  if (!known_payload(opts.payload) && opts.payload != "all") {
    std::fprintf(stderr, "error: unknown payload '%s'\n", opts.payload.c_str());
    return 1;
  }

  std::vector<std::string> standard_payloads;
  if (opts.payload == "all") {
    standard_payloads = {"records", "strings", "numbers", "nested",
                         "wide_objects"};
  } else {
    standard_payloads.push_back(opts.payload);
  }
  const std::vector<bench::run_case> plan =
      bench::build_run_plan(opts, standard_payloads, 50);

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

    bool ok = true;
    const std::uint64_t eager_full = eager_walk_checksum(payload, ok);
    if (!ok) {
      std::fprintf(stderr, "error: eager walk failed for '%s'\n",
                   payload_name.c_str());
      return 1;
    }
    const std::uint64_t lazy_full = lazy_walk_checksum(payload, ok);
    if (!ok) {
      std::fprintf(stderr, "error: lazy walk failed for '%s'\n",
                   payload_name.c_str());
      return 1;
    }
    if (eager_full != lazy_full) {
      std::fprintf(stderr,
                   "error: checksum mismatch for '%s': eager=%llu lazy=%llu\n",
                   payload_name.c_str(),
                   static_cast<unsigned long long>(eager_full),
                   static_cast<unsigned long long>(lazy_full));
      return 1;
    }

    if (run_eager_scan) {
      bool scan_ok = true;
      const bench::timing metrics = bench::measure(
          [&]() -> std::uint64_t {
            auto index = reflect::json::scanner::build(payload);
            if (!index) {
              scan_ok = false;
              return 0;
            }
            return static_cast<std::uint64_t>(index->size());
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      if (!scan_ok) {
        std::fprintf(stderr, "error: eager scan failed for '%s'\n",
                     payload_name.c_str());
        return 1;
      }
      bench::print_result(make_result(opts, run.tier, "eager_scan",
                                      payload_name, payload.size(), iterations,
                                      metrics),
                          opts);
    }

    if (run_lazy_open) {
      bool open_ok = true;
      const bench::timing metrics = bench::measure(
          [&]() -> std::uint64_t {
            auto doc = reflect::json::lazy::lazy_document::scan(payload);
            if (!doc) {
              open_ok = false;
              return 0;
            }
            return static_cast<std::uint64_t>(doc->stage1_event_count()) +
                   static_cast<std::uint64_t>(doc->stage1_close_count());
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      if (!open_ok) {
        std::fprintf(stderr, "error: lazy open failed for '%s'\n",
                     payload_name.c_str());
        return 1;
      }
      bench::print_result(make_result(opts, run.tier, "lazy_open",
                                      payload_name, payload.size(), iterations,
                                      metrics),
                          opts);
    }

    if (run_eager_walk) {
      bool walk_ok = true;
      const bench::timing metrics = bench::measure(
          [&]() -> std::uint64_t {
            auto index = reflect::json::scanner::build(payload);
            if (!index) {
              walk_ok = false;
              return 0;
            }
            return checksum_tape(*index);
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      if (!walk_ok) {
        std::fprintf(stderr, "error: eager walk failed for '%s'\n",
                     payload_name.c_str());
        return 1;
      }
      bench::print_result(make_result(opts, run.tier, "eager_walk",
                                      payload_name, payload.size(), iterations,
                                      metrics),
                          opts);
    }

    if (run_lazy_walk) {
      bool walk_ok = true;
      const bench::timing metrics = bench::measure(
          [&]() -> std::uint64_t {
            return lazy_walk_checksum(payload, walk_ok);
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      if (!walk_ok) {
        std::fprintf(stderr, "error: lazy walk failed for '%s'\n",
                     payload_name.c_str());
        return 1;
      }
      bench::print_result(make_result(opts, run.tier, "lazy_walk",
                                      payload_name, payload.size(), iterations,
                                      metrics),
                          opts);
    }

    if (run_lazy_prefix) {
      bool prefix_ok = true;
      constexpr std::size_t kPrefixEvents = 8;
      const bench::timing metrics = bench::measure(
          [&]() -> std::uint64_t {
            auto doc = reflect::json::lazy::lazy_document::scan(payload);
            if (!doc) {
              prefix_ok = false;
              return 0;
            }
            auto walker = doc->walk();
            std::uint64_t checksum = 0;
            for (std::size_t i = 0; i < kPrefixEvents; ++i) {
              reflect::json::lazy::event item;
              const auto next = walker.next(item);
              if (next == reflect::json::lazy::cursor_status::end) {
                break;
              }
              if (next == reflect::json::lazy::cursor_status::error) {
                prefix_ok = false;
                return 0;
              }
              checksum += token_digest(static_cast<std::uint32_t>(item.kind),
                                       item.begin, item.end, item.count);
            }
            return checksum + static_cast<std::uint64_t>(walker.emitted());
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      if (!prefix_ok) {
        std::fprintf(stderr, "error: lazy prefix failed for '%s'\n",
                     payload_name.c_str());
        return 1;
      }
      bench::print_result(make_result(opts, run.tier, "lazy_prefix",
                                      payload_name, payload.size(), iterations,
                                      metrics),
                          opts);
    }

    if (run_ondemand_parse) {
      bool parse_ok = true;
      const bench::timing metrics = bench::measure(
          [&]() -> std::uint64_t {
            auto doc = reflect::json::ondemand::parse(payload);
            if (!doc) {
              parse_ok = false;
              return 0;
            }
            return static_cast<std::uint64_t>(doc->token_count()) +
                   static_cast<std::uint64_t>(doc->root().size());
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      if (!parse_ok) {
        std::fprintf(stderr, "error: on-demand parse failed for '%s'\n",
                     payload_name.c_str());
        return 1;
      }
      bench::print_result(make_result(opts, run.tier, "ondemand_parse",
                                      payload_name, payload.size(), iterations,
                                      metrics),
                          opts);
    }

    if (run_ondemand_traverse &&
        (payload_name == "records" || explicit_traverse)) {
      if (payload_name != "records") {
        std::fprintf(
            stderr,
            "error: on-demand traverse mode requires payload 'records'\n");
        return 1;
      }
      bool traverse_ok = true;
      const bench::timing metrics = bench::measure(
          [&]() -> std::uint64_t {
            auto doc = reflect::json::ondemand::parse(payload);
            if (!doc) {
              traverse_ok = false;
              return 0;
            }
            const auto root = doc->root();
            if (!root.is_array()) {
              traverse_ok = false;
              return 0;
            }
            std::uint64_t checksum = 0;
            std::size_t count = 0;
            for (const auto record : root.elements()) {
              const auto id = record["id"].as_int64();
              const auto name = record["name"].as_string();
              const bool active = record["active"].as_bool();
              const double score = record["score"].as_double();
              checksum += static_cast<std::uint64_t>(id);
              checksum += static_cast<std::uint64_t>(name.size());
              checksum += active ? 1ULL : 0ULL;
              checksum += static_cast<std::uint64_t>(
                  static_cast<std::int64_t>(score * 100.0));
              ++count;
            }
            return checksum + static_cast<std::uint64_t>(count);
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      if (!traverse_ok) {
        std::fprintf(stderr,
                     "error: on-demand traverse failed for 'records'\n");
        return 1;
      }
      bench::print_result(make_result(opts, run.tier, "ondemand_traverse",
                                      payload_name, payload.size(), iterations,
                                      metrics),
                          opts);
    }
    bench::gc_release_memory();
  }
  return 0;
}
