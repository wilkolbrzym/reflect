#include "bench_common.hpp"

#include <glaze/glaze.hpp>
#include <simdjson.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

import reflect;

namespace bench_cmp {

struct record {
  std::int64_t id = 0;
  std::string name;
  bool active = false;
  double score = 0.0;
};

auto reflect_fields(const record&) {
  return std::tuple{
      reflect::engine::field{"id", &record::id},
      reflect::engine::field{"name", &record::name},
      reflect::engine::field{"active", &record::active},
      reflect::engine::field{"score", &record::score},
  };
}

inline void hash_u64(std::uint64_t& hash, std::uint64_t value) {
  for (int shift = 0; shift < 64; shift += 8) {
    hash ^= (value >> shift) & 0xFFU;
    hash *= 1099511628211ULL;
  }
}

inline void hash_tag(std::uint64_t& hash, std::uint8_t tag) {
  hash ^= tag;
  hash *= 1099511628211ULL;
}

inline void hash_bytes(std::uint64_t& hash, std::string_view bytes) {
  hash_u64(hash, bytes.size());
  for (const char value : bytes) {
    hash ^= static_cast<unsigned char>(value);
    hash *= 1099511628211ULL;
  }
}

inline void hash_double(std::uint64_t& hash, double value) {
  const double normalized = value == 0.0 ? 0.0 : value;
  std::uint64_t bits = 0;
  static_assert(sizeof(bits) == sizeof(normalized));
  std::memcpy(&bits, &normalized, sizeof(bits));
  hash_u64(hash, bits);
}

bool hash_reflect_value(const reflect::engine::value& value,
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
      hash_u64(hash, value.size());
      for (std::size_t i = 0; i < value.size(); ++i) {
        if (!hash_reflect_value(value[i], hash)) {
          return false;
        }
      }
      return true;
    }
    case kind::object: {
      hash_tag(hash, 5);
      hash_u64(hash, value.size());
      for (std::size_t i = 0; i < value.size(); ++i) {
        hash_bytes(hash, value.key_at(i));
        if (!hash_reflect_value(value[i], hash)) {
          return false;
        }
      }
      return true;
    }
  }
  return false;
}

bool hash_simdjson_value(simdjson::dom::element element,
                         std::uint64_t& hash) {
  switch (element.type()) {
    case simdjson::dom::element_type::NULL_VALUE:
      hash_tag(hash, 0);
      return true;
    case simdjson::dom::element_type::BOOL: {
      bool value = false;
      if (element.get_bool().get(value) != simdjson::SUCCESS) {
        return false;
      }
      hash_tag(hash, 1);
      hash_tag(hash, value ? 1 : 0);
      return true;
    }
    case simdjson::dom::element_type::INT64: {
      std::int64_t value = 0;
      if (element.get_int64().get(value) != simdjson::SUCCESS) {
        return false;
      }
      hash_tag(hash, 2);
      hash_double(hash, static_cast<double>(value));
      return true;
    }
    case simdjson::dom::element_type::UINT64: {
      std::uint64_t value = 0;
      if (element.get_uint64().get(value) != simdjson::SUCCESS) {
        return false;
      }
      hash_tag(hash, 2);
      hash_double(hash, static_cast<double>(value));
      return true;
    }
    case simdjson::dom::element_type::DOUBLE: {
      double value = 0.0;
      if (element.get_double().get(value) != simdjson::SUCCESS) {
        return false;
      }
      hash_tag(hash, 2);
      hash_double(hash, value);
      return true;
    }
    case simdjson::dom::element_type::STRING: {
      std::string_view value;
      if (element.get_string().get(value) != simdjson::SUCCESS) {
        return false;
      }
      hash_tag(hash, 3);
      hash_bytes(hash, value);
      return true;
    }
    case simdjson::dom::element_type::ARRAY: {
      simdjson::dom::array array;
      if (element.get_array().get(array) != simdjson::SUCCESS) {
        return false;
      }
      hash_tag(hash, 4);
      hash_u64(hash, array.size());
      for (simdjson::dom::element child : array) {
        if (!hash_simdjson_value(child, hash)) {
          return false;
        }
      }
      return true;
    }
    case simdjson::dom::element_type::OBJECT: {
      simdjson::dom::object object;
      if (element.get_object().get(object) != simdjson::SUCCESS) {
        return false;
      }
      hash_tag(hash, 5);
      hash_u64(hash, object.size());
      for (simdjson::dom::key_value_pair field : object) {
        hash_bytes(hash, field.key);
        if (!hash_simdjson_value(field.value, hash)) {
          return false;
        }
      }
      return true;
    }
    default:
      return false;
  }
}

bool hash_glaze_value(const glz::generic& value, std::uint64_t& hash) {
  if (value.holds<std::nullptr_t>()) {
    hash_tag(hash, 0);
    return true;
  }
  if (const auto* flag = value.get_if<bool>()) {
    hash_tag(hash, 1);
    hash_tag(hash, *flag ? 1 : 0);
    return true;
  }
  if (const auto* number = value.get_if<double>()) {
    hash_tag(hash, 2);
    hash_double(hash, *number);
    return true;
  }
  if (const auto* text = value.get_if<std::string>()) {
    hash_tag(hash, 3);
    hash_bytes(hash, *text);
    return true;
  }
  if (const auto* array = value.get_if<glz::generic::array_t>()) {
    hash_tag(hash, 4);
    hash_u64(hash, array->size());
    for (const auto& child : *array) {
      if (!hash_glaze_value(child, hash)) {
        return false;
      }
    }
    return true;
  }
  if (const auto* object = value.get_if<glz::generic::object_t>()) {
    hash_tag(hash, 5);
    hash_u64(hash, object->size());
    for (const auto& [key, child] : *object) {
      hash_bytes(hash, key);
      if (!hash_glaze_value(child, hash)) {
        return false;
      }
    }
    return true;
  }
  return false;
}

inline std::uint64_t hash_output(std::string_view bytes) {
  std::uint64_t hash = 1469598103934665603ULL;
  hash_bytes(hash, bytes);
  return hash;
}

void hash_records(const std::vector<record>& records, std::uint64_t& hash) {
  hash_u64(hash, records.size());
  for (const record& item : records) {
    hash_double(hash, static_cast<double>(item.id));
    hash_bytes(hash, item.name);
    hash_tag(hash, item.active ? 1 : 0);
    hash_double(hash, item.score);
  }
}

struct simdjson_ondemand_state {
  simdjson::dom::parser dom_parser;
  simdjson::ondemand::parser ondemand_parser;
  simdjson::padded_string padded;
  explicit simdjson_ondemand_state(const std::string& payload)
      : padded(payload) {}
};

struct row {
  std::string library;
  std::string mode;
  std::string payload;
  double median_mib_per_s = 0.0;
  double median_ns_per_op = 0.0;
  std::uint64_t checksum = 0;
};

struct outcome {
  bool ok = false;
  bench::timing timing;
};

template <class Fn>
outcome measure(const bench::options& opts, std::size_t bytes, Fn&& fn) {
  outcome result;
  bool ok = true;
  result.timing = bench::measure(
      [&]() -> std::uint64_t {
        const auto value = fn();
        if (!value) {
          ok = false;
          return 0;
        }
        return *value;
      },
      opts.iterations > 0 ? opts.iterations : 50, opts.warmup, bytes);
  result.ok = ok;
  return result;
}

}  // namespace bench_cmp

int main(int argc, char** argv) {
  bench::options opts;
  opts.iterations = 50;
  opts.warmup = 5;
  opts.bytes = 262144;
  for (int index = 1; index < argc; ++index) {
    const std::string_view arg{argv[index]};
    if (arg == "--iterations" && index + 1 < argc) {
      opts.iterations = std::atoi(argv[++index]);
    } else if (arg == "--bytes" && index + 1 < argc) {
      opts.bytes = static_cast<std::size_t>(std::strtoull(argv[++index], nullptr, 10));
    } else if (arg == "--help" || arg == "-h") {
      std::printf("usage: reflect_bench_against_libs [--iterations N] [--bytes N]\n");
      return 0;
    } else {
      std::fprintf(stderr, "unknown argument: %.*s\n",
                   static_cast<int>(arg.size()), arg.data());
      return 1;
    }
  }
  if (opts.bytes < 1024) {
    opts.bytes = 1024;
  }
  if (opts.iterations < 1) {
    opts.iterations = 1;
  }

  std::printf("Reflect vs Glaze v9.1.0 vs simdjson v5.5.0\n");
  std::printf("Compiler: %s | flags: -O3 -DNDEBUG -march=native | "
              "iterations=%d warmup=%d bytes=%zu\n",
              bench::compiler_info().c_str(), opts.iterations, opts.warmup,
              opts.bytes);

  std::vector<bench_cmp::row> rows;
  std::map<std::pair<std::string, std::string>, std::uint64_t> expected;
  bool all_ok = true;

  const auto add_row = [&](const std::string& library,
                           const std::string& mode,
                           const std::string& payload,
                           const bench_cmp::outcome& result) {
    if (!result.ok) {
      std::fprintf(stderr, "FAILED: %s / %s / %s\n", library.c_str(),
                   mode.c_str(), payload.c_str());
      all_ok = false;
      return;
    }
    bench_cmp::row entry;
    entry.library = library;
    entry.mode = mode;
    entry.payload = payload;
    entry.median_mib_per_s = result.timing.median_mib_per_s;
    entry.median_ns_per_op = result.timing.median_ns_per_op;
    entry.checksum = result.timing.checksum;
    rows.push_back(std::move(entry));
    const auto key = std::make_pair(mode, payload);
    const auto found = expected.find(key);
    if (found == expected.end()) {
      expected.emplace(key, entry.checksum);
    } else if (found->second != entry.checksum) {
      std::fprintf(stderr,
                   "CHECKSUM MISMATCH: %s / %s / %s: got %llu expected %llu\n",
                   library.c_str(), mode.c_str(), payload.c_str(),
                   static_cast<unsigned long long>(entry.checksum),
                   static_cast<unsigned long long>(found->second));
      all_ok = false;
    }
  };

  for (const std::string payload_name : {"records", "strings", "numbers", "nested"}) {
    const std::string payload = bench::generate_payload(payload_name, opts.bytes);
    if (payload.empty()) {
      std::fprintf(stderr, "failed to generate payload %s\n", payload_name.c_str());
      return 1;
    }
    const std::size_t bytes = payload.size();
    bench_cmp::simdjson_ondemand_state simd_state(payload);

    // DOM parse only: materialize each library's generic document.
    add_row("reflect DOM", "dom_parse", payload_name,
            bench_cmp::measure(opts, bytes, [&]() {
              auto doc = reflect::json::parse(payload);
              if (!doc) {
                return std::optional<std::uint64_t>{};
              }
              return std::optional<std::uint64_t>{doc->root().size()};
            }));
    add_row("simdjson DOM", "dom_parse", payload_name,
            bench_cmp::measure(opts, bytes, [&]() {
              simdjson::dom::element root;
              if (simd_state.dom_parser.parse(simd_state.padded).get(root) !=
                  simdjson::SUCCESS) {
                return std::optional<std::uint64_t>{};
              }
              simdjson::dom::array array;
              if (root.get_array().get(array) != simdjson::SUCCESS) {
                return std::optional<std::uint64_t>{};
              }
              return std::optional<std::uint64_t>{array.size()};
            }));
    add_row("glaze generic DOM", "dom_parse", payload_name,
            bench_cmp::measure(opts, bytes, [&]() {
              glz::generic document;
              const auto error = glz::read_json(document, payload);
              if (error) {
                return std::optional<std::uint64_t>{};
              }
              const auto* array = document.get_if<glz::generic::array_t>();
              if (array == nullptr) {
                return std::optional<std::uint64_t>{};
              }
              return std::optional<std::uint64_t>{array->size()};
            }));

    // DOM parse plus recursive checksum over every key and value.
    add_row("reflect DOM", "dom_parse_checksum", payload_name,
            bench_cmp::measure(opts, bytes, [&]() {
              auto doc = reflect::json::parse(payload);
              if (!doc) {
                return std::optional<std::uint64_t>{};
              }
              std::uint64_t hash = 1469598103934665603ULL;
              if (!bench_cmp::hash_reflect_value(doc->root(), hash)) {
                return std::optional<std::uint64_t>{};
              }
              return std::optional<std::uint64_t>{hash};
            }));
    add_row("simdjson DOM", "dom_parse_checksum", payload_name,
            bench_cmp::measure(opts, bytes, [&]() {
              simdjson::dom::element root;
              if (simd_state.dom_parser.parse(simd_state.padded).get(root) !=
                  simdjson::SUCCESS) {
                return std::optional<std::uint64_t>{};
              }
              std::uint64_t hash = 1469598103934665603ULL;
              if (!bench_cmp::hash_simdjson_value(root, hash)) {
                return std::optional<std::uint64_t>{};
              }
              return std::optional<std::uint64_t>{hash};
            }));
    add_row("glaze generic DOM", "dom_parse_checksum", payload_name,
            bench_cmp::measure(opts, bytes, [&]() {
              glz::generic document;
              const auto error = glz::read_json(document, payload);
              if (error) {
                return std::optional<std::uint64_t>{};
              }
              std::uint64_t hash = 1469598103934665603ULL;
              if (!bench_cmp::hash_glaze_value(document, hash)) {
                return std::optional<std::uint64_t>{};
              }
              return std::optional<std::uint64_t>{hash};
            }));

    if (payload_name == "records") {
      // Reflect's DOM-backed typed path (parse into document, then extract)
      // alongside the documented on-demand typed path.
      add_row("reflect DOM typed", "typed_records", payload_name,
              bench_cmp::measure(opts, bytes, [&]() {
                auto parsed = reflect::json::parse<
                    std::vector<bench_cmp::record>>(payload);
                if (!parsed) {
                  return std::optional<std::uint64_t>{};
                }
                std::uint64_t hash = 1469598103934665603ULL;
                bench_cmp::hash_records(*parsed, hash);
                return std::optional<std::uint64_t>{hash};
              }));
      add_row("reflect ondemand typed", "typed_records", payload_name,
              bench_cmp::measure(opts, bytes, [&]() {
                auto parsed = reflect::json::ondemand::parse<
                    std::vector<bench_cmp::record>>(payload);
                if (!parsed) {
                  return std::optional<std::uint64_t>{};
                }
                std::uint64_t hash = 1469598103934665603ULL;
                bench_cmp::hash_records(*parsed, hash);
                return std::optional<std::uint64_t>{hash};
              }));
      add_row("simdjson ondemand typed", "typed_records", payload_name,
              bench_cmp::measure(opts, bytes, [&]() {
                try {
                  simdjson::ondemand::document document =
                      simd_state.ondemand_parser.iterate(simd_state.padded);
                  simdjson::ondemand::array array = document.get_array();
                  std::vector<bench_cmp::record> records;
                  for (auto element : array) {
                    simdjson::ondemand::object object = element.get_object();
                    bench_cmp::record item;
                    item.id = object["id"].get_int64();
                    const std::string_view name = object["name"].get_string();
                    item.name.assign(name);
                    item.active = object["active"].get_bool();
                    item.score = object["score"].get_double();
                    records.push_back(std::move(item));
                  }
                  std::uint64_t hash = 1469598103934665603ULL;
                  bench_cmp::hash_records(records, hash);
                  return std::optional<std::uint64_t>{hash};
                } catch (...) {
                  return std::optional<std::uint64_t>{};
                }
              }));
      add_row("glaze typed", "typed_records", payload_name,
              bench_cmp::measure(opts, bytes, [&]() {
                auto parsed =
                    glz::read_json<std::vector<bench_cmp::record>>(payload);
                if (!parsed) {
                  return std::optional<std::uint64_t>{};
                }
                std::uint64_t hash = 1469598103934665603ULL;
                bench_cmp::hash_records(*parsed, hash);
                return std::optional<std::uint64_t>{hash};
              }));

      // Stringify benchmarks on the same pre-parsed records document/values.
      // simdjson has no serializer, so only Reflect and Glaze are compared.
      auto reflect_doc = reflect::json::parse(payload);
      glz::generic glaze_doc;
      const auto glaze_doc_error = glz::read_json(glaze_doc, payload);
      auto reflect_rows = reflect::json::parse<
          std::vector<bench_cmp::record>>(payload);
      auto glaze_rows =
          glz::read_json<std::vector<bench_cmp::record>>(payload);
      if (!reflect_doc || glaze_doc_error || !reflect_rows || !glaze_rows) {
        std::fprintf(stderr, "failed to prepare stringify inputs for records\n");
        return 1;
      }

      add_row("reflect DOM", "dom_stringify", payload_name,
              bench_cmp::measure(opts, bytes, [&]() {
                const std::string out = reflect::json::stringify(*reflect_doc);
                return std::optional<std::uint64_t>{
                    bench_cmp::hash_output(out)};
              }));
      add_row("glaze generic DOM", "dom_stringify", payload_name,
              bench_cmp::measure(opts, bytes, [&]() {
                auto out = glz::write_json(glaze_doc);
                if (!out) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{
                    bench_cmp::hash_output(*out)};
              }));

      std::string reflect_out;
      std::string glaze_out;
      add_row("reflect DOM", "dom_stringify_to", payload_name,
              bench_cmp::measure(opts, bytes, [&]() {
                reflect::json::stringify_to(reflect_out, *reflect_doc);
                return std::optional<std::uint64_t>{
                    bench_cmp::hash_output(reflect_out)};
              }));
      add_row("glaze generic DOM", "dom_stringify_to", payload_name,
              bench_cmp::measure(opts, bytes, [&]() {
                const auto error = glz::write_json(glaze_doc, glaze_out);
                if (error) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{
                    bench_cmp::hash_output(glaze_out)};
              }));

      add_row("reflect typed", "typed_stringify", payload_name,
              bench_cmp::measure(opts, bytes, [&]() {
                const std::string out =
                    reflect::json::stringify(*reflect_rows);
                return std::optional<std::uint64_t>{
                    bench_cmp::hash_output(out)};
              }));
      add_row("glaze typed", "typed_stringify", payload_name,
              bench_cmp::measure(opts, bytes, [&]() {
                auto out = glz::write_json(*glaze_rows);
                if (!out) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{
                    bench_cmp::hash_output(*out)};
              }));

      std::string reflect_typed_out;
      std::string glaze_typed_out;
      add_row("reflect typed", "typed_stringify_to", payload_name,
              bench_cmp::measure(opts, bytes, [&]() {
                reflect::json::stringify_to(reflect_typed_out, *reflect_rows);
                return std::optional<std::uint64_t>{
                    bench_cmp::hash_output(reflect_typed_out)};
              }));
      add_row("glaze typed", "typed_stringify_to", payload_name,
              bench_cmp::measure(opts, bytes, [&]() {
                const auto error =
                    glz::write_json(*glaze_rows, glaze_typed_out);
                if (error) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{
                    bench_cmp::hash_output(glaze_typed_out)};
              }));
    }
  }

  std::printf("\n| Library | Mode | Payload | Median MiB/s | Median ns/op | Checksum |\n");
  std::printf("| --- | --- | --- | ---: | ---: | ---: |\n");
  for (const auto& entry : rows) {
    std::printf("| %s | %s | %s | %.2f | %.1f | %llu |\n",
                entry.library.c_str(), entry.mode.c_str(),
                entry.payload.c_str(), entry.median_mib_per_s,
                entry.median_ns_per_op,
                static_cast<unsigned long long>(entry.checksum));
  }
  return all_ok ? 0 : 1;
}
