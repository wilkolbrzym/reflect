#include "bench_common.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

import reflect;

namespace {

inline constexpr std::uint64_t kOffsetBasis = 14695981039346656037ULL;
inline constexpr std::uint64_t kPrime = 1099511628211ULL;

inline void hash_u64(std::uint64_t& hash, std::uint64_t value) noexcept {
  for (int shift = 0; shift < 64; shift += 8) {
    hash ^= (value >> shift) & 0xFFU;
    hash *= kPrime;
  }
}

inline void hash_tag(std::uint64_t& hash, std::uint8_t tag) noexcept {
  hash ^= tag;
  hash *= kPrime;
}

inline void hash_bytes(std::uint64_t& hash, std::string_view bytes) noexcept {
  hash_u64(hash, bytes.size());
  for (const char value : bytes) {
    hash ^= static_cast<unsigned char>(value);
    hash *= kPrime;
  }
}

// Order-preserving structural checksum over a document value. The result is
// deterministic for a given value and includes every key, string, number, and
// container shape.
bool hash_value(const reflect::engine::value& value,
                std::uint64_t& hash) noexcept {
  using reflect::engine::kind;
  switch (value.type()) {
    case kind::null_value:
      hash_tag(hash, 0);
      return true;
    case kind::boolean:
      hash_tag(hash, 1);
      hash_tag(hash, static_cast<std::uint8_t>(value.as_bool() ? 1U : 0U));
      return true;
    case kind::integer:
      hash_tag(hash, 2);
      hash_u64(hash, static_cast<std::uint64_t>(value.as_int64()));
      return true;
    case kind::floating: {
      hash_tag(hash, 3);
      const double number = value.as_double();
      std::uint64_t bits = 0;
      static_assert(sizeof(bits) == sizeof(number));
      std::memcpy(&bits, &number, sizeof(bits));
      hash_u64(hash, bits);
      return true;
    }
    case kind::string:
      hash_tag(hash, 4);
      hash_bytes(hash, value.as_string());
      return true;
    case kind::array: {
      hash_tag(hash, 5);
      hash_u64(hash, value.size());
      for (std::size_t index = 0; index < value.size(); ++index) {
        if (!hash_value(value[index], hash)) {
          return false;
        }
      }
      return true;
    }
    case kind::object: {
      hash_tag(hash, 6);
      hash_u64(hash, value.size());
      for (std::size_t index = 0; index < value.size(); ++index) {
        hash_bytes(hash, value.key_at(index));
        if (!hash_value(value[index], hash)) {
          return false;
        }
      }
      return true;
    }
  }
  return false;
}

std::uint64_t document_checksum(const reflect::engine::document& document,
                                bool& ok) {
  std::uint64_t hash = kOffsetBasis;
  if (!hash_value(document.root(), hash)) {
    ok = false;
    return 0;
  }
  return hash;
}

constexpr std::string_view kPatch =
    "[{\"op\":\"test\",\"path\":\"/name\",\"value\":\"inventory\"},"
    "{\"op\":\"replace\",\"path\":\"/items/0/price\",\"value\":123.45},"
    "{\"op\":\"add\",\"path\":\"/items/-\",\"value\":{\"id\":999999,"
    "\"name\":\"added\",\"price\":1.0,\"quantity\":1,"
    "\"tags\":[\"new\"]}},"
    "{\"op\":\"remove\",\"path\":\"/items/1\"}]";

constexpr int kDeepNestingLevels = 48;

std::string deep_leaf_path(std::size_t element, std::string_view leaf) {
  std::string path = "/";
  path += std::to_string(element);
  path += "/root";
  for (int level = 0; level < kDeepNestingLevels; ++level) {
    path += "/child";
  }
  path.push_back('/');
  path += leaf;
  return path;
}

std::string make_deep_patch(std::size_t element_count) {
  const std::size_t last = element_count == 0 ? 0 : element_count - 1;
  const std::string first_id = deep_leaf_path(0, "id");
  const std::string first_label = deep_leaf_path(0, "label");
  const std::string last_label = deep_leaf_path(last, "label");
  std::string patch;
  patch.reserve(256 + first_id.size() + first_label.size() +
                last_label.size());
  patch += "[{\"op\":\"test\",\"path\":\"";
  patch += first_id;
  patch += "\",\"value\":0},{\"op\":\"replace\",\"path\":\"";
  patch += first_label;
  patch += "\",\"value\":\"updated-bottom\"},{\"op\":\"replace\",\"path\":\"";
  patch += last_label;
  patch += "\",\"value\":\"updated-bottom\"},"
           "{\"op\":\"add\",\"path\":\"/0/patched\",\"value\":true}]";
  return patch;
}

bench::result make_result(const bench::options& opts, const std::string& tier,
                          const std::string& mode,
                          const std::string& payload_name, std::size_t bytes,
                          int iterations, const bench::timing& metrics) {
  bench::result out;
  out.label = bench::run_label();
  out.benchmark = "reflect_bench_patch";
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

bool checksum_matches(const bench::timing& metrics, bool ok,
                      std::uint64_t expected, const char* label,
                      const std::string& payload_name) {
  if (!ok || !metrics.checksum_stable || metrics.checksum != expected) {
    std::fprintf(stderr,
                 "error: checksum verification failed for %s on payload '%s'\n",
                 label, payload_name.c_str());
    return false;
  }
  return true;
}

std::string make_array_edit_target(std::size_t element_count) {
  std::string target;
  target.reserve(element_count * 6 + 2);
  target.push_back('[');
  for (std::size_t index = 0; index < element_count; ++index) {
    if (index != 0) {
      target.push_back(',');
    }
    const long long value = static_cast<long long>(index) * 3 + 7;
    target += std::to_string(value);
  }
  target.push_back(']');
  return target;
}

std::string make_array_edit_patch(std::size_t element_count,
                                  std::size_t operation_count) {
  std::size_t size = element_count;
  std::string patch;
  patch.reserve(operation_count * 56 + 2);
  patch.push_back('[');
  for (std::size_t index = 0; index < operation_count; ++index) {
    if (index != 0) {
      patch.push_back(',');
    }
    const std::size_t kind = index % 10U;
    if (kind == 0 && size > 1) {
      const std::size_t position = (index * 13U) % size;
      patch += "{\"op\":\"remove\",\"path\":\"/";
      patch += std::to_string(position);
      patch += "\"}";
      --size;
    } else if (kind == 1) {
      const std::size_t position = (index * 17U) % (size + 1);
      patch += "{\"op\":\"add\",\"path\":\"/";
      patch += std::to_string(position);
      patch += "\",\"value\":";
      patch += std::to_string(static_cast<long long>(index) + 100000);
      patch += "}";
      ++size;
    } else {
      const std::size_t position = (index * 7919U) % size;
      patch += "{\"op\":\"replace\",\"path\":\"/";
      patch += std::to_string(position);
      patch += "\",\"value\":";
      patch += std::to_string(static_cast<long long>(index) + 200000);
      patch += "}";
    }
  }
  patch.push_back(']');
  return patch;
}

std::string make_object_edit_target(std::size_t object_count) {
  std::string target;
  target.reserve(object_count * 32 + 2);
  target.push_back('{');
  bool first = true;
  for (std::size_t index = 0; index < object_count; ++index) {
    if (!first) {
      target.push_back(',');
    }
    first = false;
    target += "\"k";
    target += std::to_string(index);
    target += "\":";
    target += std::to_string(static_cast<long long>(index) * 3 + 7);
  }
  for (std::size_t index = 0; index < object_count; ++index) {
    target.push_back(',');
    target += "\"r";
    target += std::to_string(index);
    target += "\":";
    target += std::to_string(static_cast<long long>(index) * 5 + 11);
  }
  target.push_back('}');
  return target;
}

std::string make_object_edit_patch(std::size_t object_count,
                                   std::size_t operation_count) {
  std::string patch;
  patch.reserve(operation_count * 56 + 2);
  patch.push_back('[');
  for (std::size_t index = 0; index < operation_count; ++index) {
    if (index != 0) {
      patch.push_back(',');
    }
    const std::size_t kind = index % 10U;
    if (kind == 0 && object_count > index) {
      patch += "{\"op\":\"remove\",\"path\":\"/k";
      patch += std::to_string(index);
      patch += "\"}";
    } else if (kind == 1) {
      patch += "{\"op\":\"add\",\"path\":\"/a";
      patch += std::to_string(index);
      patch += "\",\"value\":";
      patch += std::to_string(static_cast<long long>(index) + 100000);
      patch += "}";
    } else {
      const std::size_t position = (index * 7919U) % object_count;
      patch += "{\"op\":\"replace\",\"path\":\"/r";
      patch += std::to_string(position);
      patch += "\",\"value\":";
      patch += std::to_string(static_cast<long long>(index) + 200000);
      patch += "}";
    }
  }
  patch.push_back(']');
  return patch;
}

int run_object_edits_mode(const bench::options& opts) {
  std::size_t object_count = opts.bytes / 128U;
  if (object_count < 256) {
    object_count = 256;
  }
  if (object_count > 2048) {
    object_count = 2048;
  }
  std::size_t operation_count = object_count / 2;
  if (operation_count < 64) {
    operation_count = 64;
  }
  if (operation_count > 1024) {
    operation_count = 1024;
  }
  const std::string target_text = make_object_edit_target(object_count);
  const std::string patch_text =
      make_object_edit_patch(object_count, operation_count);
  auto target_doc = reflect::json::parse(target_text);
  auto patch_doc = reflect::json::parse(patch_text);
  if (!target_doc || !patch_doc) {
    std::fprintf(stderr,
                 "error: failed to parse object edit benchmark inputs\n");
    return 1;
  }
  auto expected_apply =
      reflect::json::patch::apply_patch(*target_doc, *patch_doc);
  if (!expected_apply) {
    std::fprintf(stderr, "error: object edit probe apply failed\n");
    return 1;
  }
  bool probe_ok = true;
  const std::uint64_t expected_checksum =
      document_checksum(*expected_apply, probe_ok);
  if (!probe_ok) {
    std::fprintf(stderr, "error: object edit checksum probe failed\n");
    return 1;
  }
  const int iterations = opts.iterations > 0 ? opts.iterations : 10;
  bench::reset_peak_rss();
  bench::gc_release_memory();
  bool apply_ok = true;
  const bench::timing metrics = bench::measure(
      [&]() -> std::uint64_t {
        auto applied =
            reflect::json::patch::apply_patch(*target_doc, *patch_doc);
        if (!applied) {
          apply_ok = false;
          return 0;
        }
        bool hash_ok = true;
        const std::uint64_t checksum = document_checksum(*applied, hash_ok);
        if (!hash_ok) {
          apply_ok = false;
          return 0;
        }
        return checksum;
      },
      iterations, opts.warmup, target_text.size(), opts.rounds);
  const std::string payload_name = "object_edits";
  if (!checksum_matches(metrics, apply_ok, expected_checksum,
                        "patch_object_edits", payload_name)) {
    return 1;
  }
  bench::print_result(
      make_result(opts, opts.tier, "patch_object_edits", payload_name,
                  target_text.size(), iterations, metrics),
      opts);
  return 0;
}

int run_array_edits_mode(const bench::options& opts) {
  std::size_t element_count = opts.bytes / 64U;
  if (element_count < 256) {
    element_count = 256;
  }
  if (element_count > 8192) {
    element_count = 8192;
  }
  std::size_t operation_count = element_count / 2;
  if (operation_count < 64) {
    operation_count = 64;
  }
  if (operation_count > 2048) {
    operation_count = 2048;
  }
  const std::string target_text = make_array_edit_target(element_count);
  const std::string patch_text =
      make_array_edit_patch(element_count, operation_count);
  auto target_doc = reflect::json::parse(target_text);
  auto patch_doc = reflect::json::parse(patch_text);
  if (!target_doc || !patch_doc) {
    std::fprintf(stderr,
                 "error: failed to parse array edit benchmark inputs\n");
    return 1;
  }
  auto expected_apply =
      reflect::json::patch::apply_patch(*target_doc, *patch_doc);
  if (!expected_apply) {
    std::fprintf(stderr, "error: array edit probe apply failed\n");
    return 1;
  }
  bool probe_ok = true;
  const std::uint64_t expected_checksum =
      document_checksum(*expected_apply, probe_ok);
  if (!probe_ok) {
    std::fprintf(stderr, "error: array edit checksum probe failed\n");
    return 1;
  }
  const int iterations = opts.iterations > 0 ? opts.iterations : 10;
  bench::reset_peak_rss();
  bench::gc_release_memory();
  bool apply_ok = true;
  const bench::timing metrics = bench::measure(
      [&]() -> std::uint64_t {
        auto applied =
            reflect::json::patch::apply_patch(*target_doc, *patch_doc);
        if (!applied) {
          apply_ok = false;
          return 0;
        }
        bool hash_ok = true;
        const std::uint64_t checksum = document_checksum(*applied, hash_ok);
        if (!hash_ok) {
          apply_ok = false;
          return 0;
        }
        return checksum;
      },
      iterations, opts.warmup, target_text.size(), opts.rounds);
  const std::string payload_name = "array_edits";
  if (!checksum_matches(metrics, apply_ok, expected_checksum,
                        "patch_array_edits", payload_name)) {
    return 1;
  }
  bench::print_result(
      make_result(opts, opts.tier, "patch_array_edits", payload_name,
                  target_text.size(), iterations, metrics),
      opts);
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  bench::options opts;
  const int status = bench::parse_common_args(argc, argv, opts);
  if (status >= 0) {
    return status;
  }

  bool run_apply = false;
  bool run_diff = false;
  bool run_deep = false;
  bool run_array_edits = false;
  bool run_object_edits = false;
  const std::string& mode = opts.mode;
  if (mode.empty() || mode == "all") {
    run_apply = true;
    run_diff = true;
    run_deep = true;
  } else if (mode == "apply_patch" || mode == "apply") {
    run_apply = true;
  } else if (mode == "diff") {
    run_diff = true;
  } else if (mode == "deep" || mode == "deep_document") {
    run_deep = true;
  } else if (mode == "array_edits") {
    run_array_edits = true;
  } else if (mode == "object_edits") {
    run_object_edits = true;
  } else {
    std::fprintf(stderr,
                 "error: unknown mode '%s' (expected apply_patch, diff, deep, "
                 "array_edits, object_edits, all)\n",
                 mode.c_str());
    return 1;
  }
  if (run_array_edits) {
    return run_array_edits_mode(opts);
  }
  if (run_object_edits) {
    return run_object_edits_mode(opts);
  }

  if (!opts.payload_set) {
    opts.payload = "all";
    opts.payload_set = true;
  }
  if (opts.payload != "all" && opts.payload != "patch_target" &&
      opts.payload != "deep_nesting") {
    std::fprintf(stderr,
                 "error: unknown payload '%s' (expected patch_target, "
                 "deep_nesting, all)\n",
                 opts.payload.c_str());
    return 1;
  }
  if (opts.payload == "patch_target" && !run_apply && !run_diff) {
    std::fprintf(stderr,
                 "error: payload 'patch_target' requires apply_patch or diff "
                 "mode\n");
    return 1;
  }
  if (opts.payload == "deep_nesting" && !run_deep) {
    std::fprintf(stderr,
                 "error: payload 'deep_nesting' requires deep mode\n");
    return 1;
  }

  std::vector<std::string> payload_names;
  if (opts.payload == "all") {
    payload_names = {"patch_target", "deep_nesting"};
  } else {
    payload_names = {opts.payload};
  }
  std::vector<bench::run_case> plan;
  for (const std::string& payload_name : payload_names) {
    bench::options local = opts;
    local.payload = payload_name;
    local.payload_set = true;
    const std::vector<bench::run_case> part = bench::build_run_plan(
        local, {payload_name}, 50, {payload_name});
    plan.insert(plan.end(), part.begin(), part.end());
  }

  for (const bench::run_case& run : plan) {
    const bool wants_patch =
        run.payload == "patch_target" && (run_apply || run_diff);
    const bool wants_deep = run.payload == "deep_nesting" && run_deep;
    if (!wants_patch && !wants_deep) {
      continue;
    }
    bench::reset_peak_rss();
    const std::string payload =
        bench::generate_payload(run.payload, run.bytes);
    if (payload.empty()) {
      std::fprintf(stderr, "error: failed to generate payload '%s'\n",
                   run.payload.c_str());
      return 1;
    }
    const int iterations = run.iterations;

    if (wants_patch) {
      auto target_doc = reflect::json::parse(payload);
      auto patch_doc = reflect::json::parse(kPatch);
      if (!target_doc || !patch_doc) {
        std::fprintf(stderr,
                     "error: failed to parse patch benchmark inputs for "
                     "payload '%s'\n",
                     run.payload.c_str());
        return 1;
      }
      auto expected_apply =
          reflect::json::patch::apply_patch(*target_doc, *patch_doc);
      if (!expected_apply) {
        std::fprintf(stderr,
                     "error: patch probe apply failed for payload '%s'\n",
                     run.payload.c_str());
        return 1;
      }
      bool probe_ok = true;
      const std::uint64_t expected_checksum =
          document_checksum(*expected_apply, probe_ok);
      if (!probe_ok) {
        std::fprintf(stderr,
                     "error: checksum probe failed for payload '%s'\n",
                     run.payload.c_str());
        return 1;
      }

      if (run_apply) {
        bool apply_ok = true;
        const bench::timing metrics = bench::measure(
            [&]() -> std::uint64_t {
              auto applied =
                  reflect::json::patch::apply_patch(*target_doc, *patch_doc);
              if (!applied) {
                apply_ok = false;
                return 0;
              }
              bool hash_ok = true;
              const std::uint64_t checksum =
                  document_checksum(*applied, hash_ok);
              if (!hash_ok) {
                apply_ok = false;
                return 0;
              }
              return checksum;
            },
            iterations, opts.warmup, payload.size(), opts.rounds);
        if (!checksum_matches(metrics, apply_ok, expected_checksum,
                              "patch_apply", run.payload)) {
          return 1;
        }
        bench::print_result(
            make_result(opts, run.tier, "patch_apply", run.payload,
                        payload.size(), iterations, metrics),
            opts);
      }

      if (run_diff) {
        auto probe_diff = reflect::json::patch::diff(*target_doc, *expected_apply);
        if (!probe_diff || !probe_diff->root().is_array()) {
          std::fprintf(stderr,
                       "error: patch probe diff failed for payload '%s'\n",
                       run.payload.c_str());
          return 1;
        }
        auto reapplied =
            reflect::json::patch::apply_patch(*target_doc, *probe_diff);
        if (!reapplied ||
            reflect::json::stringify(*reapplied) !=
                reflect::json::stringify(*expected_apply)) {
          std::fprintf(stderr,
                       "error: diff round-trip verification failed for "
                       "payload '%s'\n",
                       run.payload.c_str());
          return 1;
        }
        bool diff_probe_ok = true;
        const std::uint64_t expected_diff_checksum =
            document_checksum(*probe_diff, diff_probe_ok);
        if (!diff_probe_ok) {
          std::fprintf(stderr,
                       "error: diff checksum probe failed for payload '%s'\n",
                       run.payload.c_str());
          return 1;
        }
        bool diff_ok = true;
        const bench::timing metrics = bench::measure(
            [&]() -> std::uint64_t {
              auto diff_doc =
                  reflect::json::patch::diff(*target_doc, *expected_apply);
              if (!diff_doc) {
                diff_ok = false;
                return 0;
              }
              bool hash_ok = true;
              const std::uint64_t checksum =
                  document_checksum(*diff_doc, hash_ok);
              if (!hash_ok) {
                diff_ok = false;
                return 0;
              }
              return checksum;
            },
            iterations, opts.warmup, payload.size(), opts.rounds);
        if (!checksum_matches(metrics, diff_ok, expected_diff_checksum,
                              "patch_diff", run.payload)) {
          return 1;
        }
        bench::print_result(
            make_result(opts, run.tier, "patch_diff", run.payload,
                        payload.size(), iterations, metrics),
            opts);
      }
    } else {
      auto left_doc = reflect::json::parse(payload);
      if (!left_doc || !left_doc->root().is_array() ||
          left_doc->root().size() == 0U) {
        std::fprintf(stderr,
                     "error: failed to parse deep benchmark payload '%s'\n",
                     run.payload.c_str());
        return 1;
      }
      const std::string deep_patch_text =
          make_deep_patch(left_doc->root().size());
      auto deep_patch_doc = reflect::json::parse(deep_patch_text);
      if (!deep_patch_doc) {
        std::fprintf(stderr,
                     "error: failed to parse generated deep patch\n");
        return 1;
      }
      auto right_doc =
          reflect::json::patch::apply_patch(*left_doc, *deep_patch_doc);
      if (!right_doc) {
        std::fprintf(stderr,
                     "error: deep patch probe apply failed for payload '%s': "
                     "%s (%s)\n",
                     run.payload.c_str(), right_doc.error().message.c_str(),
                     right_doc.error().path.c_str());
        return 1;
      }
      bool probe_ok = true;
      const std::uint64_t expected_apply_checksum =
          document_checksum(*right_doc, probe_ok);
      if (!probe_ok) {
        std::fprintf(stderr,
                     "error: deep checksum probe failed for payload '%s'\n",
                     run.payload.c_str());
        return 1;
      }

      bool apply_ok = true;
      const bench::timing apply_metrics = bench::measure(
          [&]() -> std::uint64_t {
            auto applied = reflect::json::patch::apply_patch(*left_doc,
                                                             *deep_patch_doc);
            if (!applied) {
              apply_ok = false;
              return 0;
            }
            bool hash_ok = true;
            const std::uint64_t checksum =
                document_checksum(*applied, hash_ok);
            if (!hash_ok) {
              apply_ok = false;
              return 0;
            }
            return checksum;
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      if (!checksum_matches(apply_metrics, apply_ok, expected_apply_checksum,
                            "patch_deep_apply", run.payload)) {
        return 1;
      }
      bench::print_result(
          make_result(opts, run.tier, "patch_deep_apply", run.payload,
                      payload.size(), iterations, apply_metrics),
          opts);

      auto probe_diff = reflect::json::patch::diff(*left_doc, *right_doc);
      if (!probe_diff || !probe_diff->root().is_array()) {
        std::fprintf(stderr,
                     "error: deep diff probe failed for payload '%s'\n",
                     run.payload.c_str());
        return 1;
      }
      auto reapplied =
          reflect::json::patch::apply_patch(*left_doc, *probe_diff);
      if (!reapplied ||
          reflect::json::stringify(*reapplied) !=
              reflect::json::stringify(*right_doc)) {
        std::fprintf(stderr,
                     "error: deep diff round-trip verification failed for "
                     "payload '%s'\n",
                     run.payload.c_str());
        return 1;
      }
      bool diff_probe_ok = true;
      const std::uint64_t expected_diff_checksum =
          document_checksum(*probe_diff, diff_probe_ok);
      if (!diff_probe_ok) {
        std::fprintf(stderr,
                     "error: deep diff checksum probe failed for payload '%s'\n",
                     run.payload.c_str());
        return 1;
      }
      bool diff_ok = true;
      const bench::timing diff_metrics = bench::measure(
          [&]() -> std::uint64_t {
            auto diff_doc =
                reflect::json::patch::diff(*left_doc, *right_doc);
            if (!diff_doc) {
              diff_ok = false;
              return 0;
            }
            bool hash_ok = true;
            const std::uint64_t checksum =
                document_checksum(*diff_doc, hash_ok);
            if (!hash_ok) {
              diff_ok = false;
              return 0;
            }
            return checksum;
          },
          iterations, opts.warmup, payload.size(), opts.rounds);
      if (!checksum_matches(diff_metrics, diff_ok, expected_diff_checksum,
                            "patch_deep_diff", run.payload)) {
        return 1;
      }
      bench::print_result(
          make_result(opts, run.tier, "patch_deep_diff", run.payload,
                      payload.size(), iterations, diff_metrics),
          opts);
    }
    bench::gc_release_memory();
  }
  return 0;
}
