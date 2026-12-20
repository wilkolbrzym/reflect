#include <chrono>
#include <cstddef>
#include <print>
#include <string>
#include <string_view>

import reflect;

namespace {

std::string make_payload() {
  constexpr int records = 4000;
  std::string payload;
  payload.reserve(200000);
  payload.push_back('[');
  for (int i = 0; i < records; ++i) {
    if (i != 0) {
      payload.push_back(',');
    }
    payload += "{\"id\":";
    payload += std::to_string(i);
    payload += ",\"name\":\"user";
    payload += std::to_string(i);
    payload += "\",\"active\":";
    payload += (i % 2 == 0) ? "true" : "false";
    payload += ",\"score\":";
    payload += std::to_string(static_cast<double>(i) / 3.0);
    payload.push_back('}');
  }
  payload.push_back(']');
  return payload;
}

}  // namespace

int main() {
  const std::string payload = make_payload();
  constexpr int warmup_iterations = 10;
  constexpr int iterations = 100;

  for (int i = 0; i < warmup_iterations; ++i) {
    auto doc = reflect::json::parse(payload);
    if (!doc) {
      return 1;
    }
  }

  std::size_t checksum = 0;
  const auto start = std::chrono::steady_clock::now();
  for (int i = 0; i < iterations; ++i) {
    auto doc = reflect::json::parse(payload);
    if (!doc) {
      return 1;
    }
    checksum += doc->root().size();
  }
  const auto end = std::chrono::steady_clock::now();

  const double seconds = std::chrono::duration<double>(end - start).count();
  const double mib = static_cast<double>(payload.size()) *
                     static_cast<double>(iterations) / (1024.0 * 1024.0);
  const double ns_per_parse =
      seconds * 1e9 / static_cast<double>(iterations);

  std::println("payload={} bytes iterations={} checksum={}", payload.size(),
               iterations, checksum);
  std::println("throughput={:.2f} MiB/s ns_per_parse={:.1f}", mib / seconds,
               ns_per_parse);
  return 0;
}
