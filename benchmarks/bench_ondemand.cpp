#include "bench_common.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <tuple>
#include <vector>

import reflect;

struct ondemand_record {
  int id = 0;
  std::string name;
  bool active = false;
  double score = 0.0;
};

auto reflect_fields(const ondemand_record&) {
  return std::tuple{
      reflect::engine::field{"id", &ondemand_record::id},
      reflect::engine::field{"name", &ondemand_record::name},
      reflect::engine::field{"active", &ondemand_record::active},
      reflect::engine::field{"score", &ondemand_record::score},
  };
}

namespace {

bench::result make_result(const bench::options& opts,
                          const std::string& tier, const std::string& mode,
                          const std::string& payload_name, std::size_t bytes,
                          int iterations, const bench::timing& metrics) {
  bench::result out;
  out.label = bench::run_label();
  out.benchmark = "reflect_bench_ondemand";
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

constexpr std::uint64_t kIndexHashSeed = 1469598103934665603ULL;

void hash_u64(std::uint64_t& hash, std::uint64_t value) {
  for (int shift = 0; shift < 64; shift += 8) {
    hash ^= (value >> shift) & 0xFFU;
    hash *= 1099511628211ULL;
  }
}

void hash_tag(std::uint64_t& hash, std::uint8_t tag) {
  hash ^= tag;
  hash *= 1099511628211ULL;
}

void hash_bytes(std::uint64_t& hash, std::string_view bytes) {
  hash_u64(hash, bytes.size());
  for (const char value : bytes) {
    hash ^= static_cast<unsigned char>(value);
    hash *= 1099511628211ULL;
  }
}

void hash_double(std::uint64_t& hash, double value) {
  const double normalized = value == 0.0 ? 0.0 : value;
  std::uint64_t bits = 0;
  static_assert(sizeof(bits) == sizeof(normalized));
  std::memcpy(&bits, &normalized, sizeof(bits));
  hash_u64(hash, bits);
}

bool hash_ondemand_value(const reflect::json::ondemand::value& value,
                         std::uint64_t& hash) {
  using reflect::engine::kind;
  switch (value.type()) {
    case kind::null_value:
      hash_tag(hash, 0);
      return true;
    case kind::boolean:
      hash_tag(hash, 1);
      hash_tag(hash, value.as_bool() ? 1 : 0);
      return true;
    case kind::integer:
      hash_tag(hash, 2);
      hash_double(hash, static_cast<double>(value.as_int64()));
      return true;
    case kind::floating:
      hash_tag(hash, 2);
      hash_double(hash, value.as_double());
      return true;
    case kind::string:
      hash_tag(hash, 3);
      hash_bytes(hash, value.as_string());
      return true;
    case kind::array: {
      hash_tag(hash, 4);
      for (const auto child : value.elements()) {
        if (!hash_ondemand_value(child, hash)) {
          return false;
        }
      }
      hash_tag(hash, 6);
      return true;
    }
    case kind::object: {
      hash_tag(hash, 5);
      for (const auto member : value.items()) {
        hash_bytes(hash, member.key);
        if (!hash_ondemand_value(member.value, hash)) {
          return false;
        }
      }
      hash_tag(hash, 7);
      return true;
    }
  }
  return false;
}

bool known_payload(const std::string& name) {
  for (const std::string& candidate : bench::payload_names()) {
    if (candidate == name) {
      return true;
    }
  }
  return false;
}

}  // namespace

int main(int argc, char** argv) {
  bench::options opts;
  const int status = bench::parse_common_args(argc, argv, opts);
  if (status >= 0) {
    return status;
  }

  bool run_parse = false;
  bool run_traverse = false;
  bool run_typed = false;
  bool run_index = false;
  bool run_positional = false;
  bool explicit_traverse = false;
  bool explicit_typed = false;
  bool explicit_index = false;
  bool explicit_positional = false;
  const std::string& mode = opts.mode;
  if (mode.empty() || mode == "all") {
    run_parse = true;
    run_traverse = true;
  } else if (mode == "parse" || mode == "ondemand_parse") {
    run_parse = true;
  } else if (mode == "traverse" || mode == "ondemand_traverse") {
    run_traverse = true;
    explicit_traverse = true;
  } else if (mode == "typed" || mode == "ondemand_typed") {
    run_typed = true;
    explicit_typed = true;
  } else if (mode == "index" || mode == "ondemand_index") {
    run_index = true;
    explicit_index = true;
  } else if (mode == "positional" || mode == "ondemand_positional") {
    run_positional = true;
    explicit_positional = true;
  } else if (mode == "both") {
    run_parse = true;
    run_traverse = true;
  } else {
    std::fprintf(stderr,
                 "error: unknown mode '%s' (expected parse, traverse, typed, "
                 "index, positional, both, all)\n",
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
        std::fprintf(stderr, "error: on-demand parse failed for payload '%s'\n",
                     payload_name.c_str());
        return 1;
      }
      bench::print_result(make_result(opts, run.tier, "ondemand_parse", payload_name,
                                      payload.size(), iterations, metrics),
                          opts);
    }

    if (run_traverse && (payload_name == "records" || explicit_traverse)) {
      if (payload_name != "records") {
        std::fprintf(stderr,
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
                     "error: on-demand traverse failed for payload 'records'\n");
        return 1;
      }
      bench::print_result(make_result(opts, run.tier, "ondemand_traverse", payload_name,
                                      payload.size(), iterations, metrics),
                          opts);
    }

    if (run_index && (payload_name == "records" || explicit_index)) {
      bool index_ok = true;
      const bench::timing metrics = bench::measure(
          [&]() -> std::uint64_t {
            auto doc = reflect::json::ondemand::parse(payload);
            if (!doc) {
              index_ok = false;
              return 0;
            }
            const auto root = doc->root();
            const auto array_result = doc->get_array();
            if (!root.is_array() || !array_result || root.size() < 3) {
              index_ok = false;
              return 0;
            }
            const auto array = *array_result;
            std::uint64_t hash = kIndexHashSeed;
            for (std::size_t index = 0; index < 3; ++index) {
              doc->rewind();
              const auto element = doc->at(index);
              const auto view_element = array.at(index);
              if (!element.valid() || element.offset() != view_element.offset()) {
                index_ok = false;
                return 0;
              }
              if (!hash_ondemand_value(element, hash)) {
                index_ok = false;
                return 0;
              }
            }
            return hash;
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      if (!index_ok) {
        std::fprintf(stderr,
                     "error: on-demand index failed for payload '%s'\n",
                     payload_name.c_str());
        return 1;
      }
      bench::print_result(make_result(opts, run.tier, "ondemand_index",
                                      payload_name, payload.size(),
                                      iterations, metrics),
                          opts);
    }

    if (run_positional &&
        (payload_name == "records" || explicit_positional)) {
      if (payload_name != "records") {
        std::fprintf(
            stderr,
            "error: on-demand positional mode requires payload 'records'\n");
        return 1;
      }
      auto doc = reflect::json::ondemand::parse(payload);
      if (!doc) {
        std::fprintf(stderr,
                     "error: on-demand positional parse failed for '%s'\n",
                     payload_name.c_str());
        return 1;
      }
      const auto root = doc->root();
      const auto array_result = doc->get_array();
      if (!root.is_array() || !array_result || root.size() < 3) {
        std::fprintf(stderr,
                     "error: on-demand positional view failed for '%s'\n",
                     payload_name.c_str());
        return 1;
      }
      const auto array = *array_result;
      constexpr std::size_t repeats = 256;
      bool positional_ok = true;
      const bench::timing metrics = bench::measure(
          [&]() -> std::uint64_t {
            std::uint64_t hash = kIndexHashSeed;
            for (std::size_t repeat = 0; repeat < repeats; ++repeat) {
              doc->rewind();
              for (std::size_t index = 0; index < 3; ++index) {
                const auto element = doc->at(index);
                const auto view_element = array.at(index);
                if (!element.valid() ||
                    element.offset() != view_element.offset()) {
                  positional_ok = false;
                  return 0;
                }
                hash_u64(hash, element.offset());
              }
            }
            return hash;
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      if (!positional_ok) {
        std::fprintf(stderr,
                     "error: on-demand positional failed for payload '%s'\n",
                     payload_name.c_str());
        return 1;
      }
      bench::print_result(make_result(opts, run.tier,
                                      "ondemand_positional", payload_name,
                                      payload.size(), iterations, metrics),
                          opts);
    }

    if (run_typed && (payload_name == "records" || explicit_typed)) {
      if (payload_name != "records") {
        std::fprintf(stderr,
                     "error: on-demand typed mode requires payload 'records'\n");
        return 1;
      }
      bool typed_ok = true;
      const bench::timing metrics = bench::measure(
          [&]() -> std::uint64_t {
            auto doc = reflect::json::ondemand::parse(payload);
            if (!doc) {
              typed_ok = false;
              return 0;
            }
            auto parsed = doc->root().to<std::vector<ondemand_record>>();
            if (!parsed) {
              typed_ok = false;
              return 0;
            }
            std::uint64_t checksum =
                static_cast<std::uint64_t>(parsed->size());
            if (!parsed->empty()) {
              checksum += static_cast<std::uint64_t>(parsed->front().id);
              checksum += static_cast<std::uint64_t>(parsed->back().id);
              checksum += static_cast<std::uint64_t>(parsed->front().name.size());
            }
            return checksum;
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      if (!typed_ok) {
        std::fprintf(stderr,
                     "error: on-demand typed extraction failed for 'records'\n");
        return 1;
      }
      bench::print_result(make_result(opts, run.tier, "ondemand_typed", payload_name,
                                      payload.size(), iterations, metrics),
                          opts);
    }
    bench::gc_release_memory();
  }
  return 0;
}
