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

std::uint64_t record_checksum(
    const std::vector<benchmark_record>& records) {
  std::uint64_t checksum = static_cast<std::uint64_t>(records.size());
  if (!records.empty()) {
    const benchmark_record& first = records.front();
    const benchmark_record& last = records.back();
    checksum += static_cast<std::uint64_t>(first.id);
    checksum += static_cast<std::uint64_t>(last.id);
    checksum += static_cast<std::uint64_t>(first.name.size());
  }
  return checksum;
}

std::uint64_t document_checksum(const reflect::engine::document& doc) {
  const reflect::engine::value root = doc.root();
  std::uint64_t checksum =
      doc.node_count() * 0x9e3779b97f4a7c15ULL;
  checksum ^= static_cast<std::uint64_t>(root.size()) + 0x517cc1b727220a95ULL;
  if (root.is_array() && root.size() != 0) {
    const reflect::engine::value first = root[std::size_t{0}];
    const reflect::engine::value last = root[root.size() - 1];
    if (first.is_object()) {
      checksum ^= static_cast<std::uint64_t>(first["id"].as_int64());
      checksum ^= static_cast<std::uint64_t>(first["name"].as_string().size());
      checksum ^= static_cast<std::uint64_t>(first["active"].as_bool() ? 1 : 0);
    }
    if (last.is_object()) {
      checksum ^= static_cast<std::uint64_t>(last["id"].as_int64()) << 1U;
      checksum ^= static_cast<std::uint64_t>(last["name"].as_string().size())
                  << 2U;
    }
  }
  return checksum;
}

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
  bool run_from_document = false;
  bool run_to_document = false;
  bool run_builder = false;
  const std::string& mode = opts.mode;
  if (mode.empty() || mode == "parse" || mode == "typed_parse") {
    run_parse = true;
  } else if (mode == "stringify" || mode == "typed_stringify") {
    run_stringify = true;
  } else if (mode == "from_document") {
    run_from_document = true;
  } else if (mode == "to_document") {
    run_to_document = true;
  } else if (mode == "builder") {
    run_builder = true;
  } else if (mode == "both" || mode == "all") {
    run_parse = true;
    run_stringify = true;
  } else {
    std::fprintf(
        stderr,
        "error: unknown mode '%s' (expected parse, stringify, from_document, "
        "to_document, builder, both)\n",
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
          return record_checksum(*parsed);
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

  if (run_from_document) {
    auto dom = reflect::json::parse(payload);
    if (!dom) {
      std::fprintf(stderr,
                   "error: DOM parse failed while preparing from_document\n");
      return 1;
    }
    bool extract_ok = true;
    const bench::timing metrics = bench::measure(
        [&]() -> std::uint64_t {
          auto extracted =
              reflect::engine::from_document<std::vector<benchmark_record>>(
                  *dom);
          if (!extracted) {
            extract_ok = false;
            return 0;
          }
          return record_checksum(*extracted);
        },
        iterations, opts.warmup, payload.size(), opts.rounds);
    if (!extract_ok) {
      std::fprintf(stderr,
                   "error: from_document failed for records payload\n");
      return 1;
    }
    bench::print_result(make_result(opts, run.tier, "dom_from_document",
                                    payload.size(), iterations, metrics),
                        opts);
  }

  if (run_to_document) {
    auto parsed = reflect::json::parse<std::vector<benchmark_record>>(payload);
    if (!parsed) {
      std::fprintf(stderr,
                   "error: typed parse failed while preparing to_document\n");
      return 1;
    }
    const std::vector<benchmark_record> values = std::move(*parsed);
    bool build_ok = true;
    const bench::timing metrics = bench::measure(
        [&]() -> std::uint64_t {
          const reflect::engine::document doc =
              reflect::engine::to_document(values);
          if (doc.node_count() == 0) {
            build_ok = false;
            return 0;
          }
          return document_checksum(doc);
        },
        iterations, opts.warmup, payload.size(), opts.rounds);
    if (!build_ok) {
      std::fprintf(stderr,
                   "error: to_document failed for records payload\n");
      return 1;
    }
    bench::print_result(make_result(opts, run.tier, "dom_to_document",
                                    payload.size(), iterations, metrics),
                        opts);
  }

  if (run_builder) {
    auto parsed = reflect::json::parse<std::vector<benchmark_record>>(payload);
    if (!parsed) {
      std::fprintf(stderr,
                   "error: typed parse failed while preparing builder\n");
      return 1;
    }
    const std::vector<benchmark_record> values = std::move(*parsed);
    bool build_ok = true;
    const bench::timing metrics = bench::measure(
        [&]() -> std::uint64_t {
          reflect::json::builder out;
          out.begin_array();
          for (const benchmark_record& item : values) {
            out.begin_object();
            out.key("id").integer(item.id);
            out.key("name").string(item.name);
            out.key("active").boolean(item.active);
            out.key("score").number(item.score);
            out.end_object();
          }
          out.end_array();
          reflect::engine::result<reflect::engine::document> built = out.build();
          if (!built) {
            build_ok = false;
            return 0;
          }
          return document_checksum(*built);
        },
        iterations, opts.warmup, payload.size(), opts.rounds);
    if (!build_ok) {
      std::fprintf(stderr, "error: builder failed for records payload\n");
      return 1;
    }
    bench::print_result(make_result(opts, run.tier, "json_builder",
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
