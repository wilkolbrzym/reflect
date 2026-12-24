module;

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <span>

module reflect.sanitize.runtime;

namespace reflect::sanitize::runtime {

std::uint32_t allocate_thread_id() noexcept {
  static std::atomic<std::uint32_t> next_id{0};
  return next_id.fetch_add(1, std::memory_order_relaxed);
}

std::uint32_t current_thread_id() noexcept {
  static thread_local const std::uint32_t identifier = allocate_thread_id();
  return identifier;
}

runtime_state& active_runtime() noexcept {
  static thread_local runtime_state state;
  return state;
}

std::span<const site_descriptor> site_manifest() noexcept {
  static constexpr auto ordered = []() constexpr {
    std::array<site_descriptor, detail::site_descriptor_table.size()> items =
        detail::site_descriptor_table;
    std::sort(items.begin(), items.end(),
              [](const site_descriptor& left, const site_descriptor& right) {
                if (left.site_id != right.site_id) {
                  return left.site_id < right.site_id;
                }
                return left.site_key < right.site_key;
              });
    return items;
  }();
  return ordered;
}

}  // namespace reflect::sanitize::runtime
