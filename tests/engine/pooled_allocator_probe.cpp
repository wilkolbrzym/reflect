#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string_view>

import reflect.engine;

void reflect_pooled_probe_arm_failure() noexcept;
bool reflect_pooled_probe_failpoint_consumed() noexcept;

namespace {

int failures = 0;

void check(bool condition, const char* what) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
  }
}

}  // namespace

int main() {
  using reflect::engine::builder;
  using reflect::engine::document;

  reflect_pooled_probe_arm_failure();
  {
    builder b;
    const auto name = b.make_string("pool-disabled");
    const auto count = b.make_int64(7);
    const auto root = b.make_object({{"name", name}, {"count", count}});
    document doc = b.finish(root);
    check(doc.root()["name"].as_string() == std::string_view{"pool-disabled"},
          "disabled-pool document preserves string member");
    check(doc.root()["count"].as_int64() == std::int64_t{7},
          "disabled-pool document preserves integer member");
  }
  check(reflect_pooled_probe_failpoint_consumed(),
        "one-time pool state allocation failpoint was consumed");

  if (failures != 0) {
    std::fprintf(stderr, "%d pooled allocator disabled-pool check(s) failed\n",
                 failures);
    return 1;
  }
  std::printf("pooled allocator disabled-pool checks passed\n");
  return 0;
}
