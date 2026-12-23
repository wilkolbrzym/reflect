#include "bench_common.hpp"

#include <charconv>
#include <cstdlib>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#if defined(__linux__)
#include <malloc.h>
#endif

import reflect;

namespace bench {
namespace {

bool parse_positive_int(std::string_view text, int& out) {
  if (text.empty()) {
    return false;
  }
  int value = 0;
  const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (ec != std::errc{} || ptr != text.data() + text.size() || value <= 0) {
    return false;
  }
  out = value;
  return true;
}

bool parse_nonnegative_int(std::string_view text, int& out) {
  if (text.empty()) {
    return false;
  }
  int value = 0;
  const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (ec != std::errc{} || ptr != text.data() + text.size() || value < 0) {
    return false;
  }
  out = value;
  return true;
}

bool parse_positive_size(std::string_view text, std::size_t& out) {
  if (text.empty()) {
    return false;
  }
  std::size_t value = 0;
  const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (ec != std::errc{} || ptr != text.data() + text.size() || value == 0) {
    return false;
  }
  out = value;
  return true;
}

void append_fixed(std::string& payload, long long scaled, int decimals) {
  if (scaled < 0) {
    payload.push_back('-');
    scaled = -scaled;
  }
  long long divisor = 1;
  for (int i = 0; i < decimals; ++i) {
    divisor *= 10;
  }
  payload += std::to_string(scaled / divisor);
  payload.push_back('.');
  long long fraction = scaled % divisor;
  long long place = divisor / 10;
  while (place > 0) {
    payload.push_back(static_cast<char>('0' + (fraction / place) % 10));
    place /= 10;
  }
}

void append_record_object(std::string& payload, int index) {
  payload += "{\"id\":";
  payload += std::to_string(index);
  payload += ",\"name\":\"user";
  payload += std::to_string(index);
  payload += "\",\"active\":";
  payload += (index % 2 == 0) ? "true" : "false";
  payload += ",\"score\":";
  const int whole = index % 100;
  const int hundredths = (index * 7) % 100;
  payload += std::to_string(whole);
  payload.push_back('.');
  payload.push_back(static_cast<char>('0' + (hundredths / 10)));
  payload.push_back(static_cast<char>('0' + (hundredths % 10)));
  payload.push_back('}');
}

std::string generate_records(std::size_t target_bytes) {
  std::string payload;
  payload.reserve(target_bytes + 256);
  payload.push_back('[');
  int index = 0;
  while (payload.size() < target_bytes) {
    if (index != 0) {
      payload.push_back(',');
    }
    append_record_object(payload, index);
    ++index;
  }
  payload.push_back(']');
  return payload;
}

std::string generate_strings(std::size_t target_bytes) {
  std::string payload;
  payload.reserve(target_bytes + 512);
  payload.push_back('[');
  int index = 0;
  while (payload.size() < target_bytes) {
    if (index != 0) {
      payload.push_back(',');
    }
    payload += "{\"key\":\"k";
    payload += std::to_string(index);
    payload += "\",\"value\":";
    switch (index % 4) {
      case 0:
        payload +=
            "\"plain-ascii-text-without-escapes-0123456789-"
            "abcdefghijklmnopqrstuvwxyz\"";
        break;
      case 1:
        payload += "\"line one\\nline two\\tquote: \\\" slash: \\\\ end\"";
        break;
      case 2:
        payload += "\"utf8-caf\xC3\xA9-euro-\xE2\x82\xAC-cjk-\xE4\xB8\xAD\"";
        break;
      default:
        payload += "\"escaped-unicode-\\u00e9-\\u20ac-end\"";
        break;
    }
    payload += ",\"repeat\":\"short\"}";
    ++index;
  }
  payload.push_back(']');
  return payload;
}

std::string generate_numbers(std::size_t target_bytes) {
  std::string payload;
  payload.reserve(target_bytes + 512);
  payload.push_back('[');
  int index = 0;
  bool first = true;
  auto push_separator = [&payload, &first]() {
    if (!first) {
      payload.push_back(',');
    }
    first = false;
  };
  while (payload.size() < target_bytes) {
    push_separator();
    payload += std::to_string(index);
    push_separator();
    payload += std::to_string(-static_cast<long long>(index) * 7919LL);
    push_separator();
    payload += std::to_string(static_cast<long long>(index) * 1000003LL);
    push_separator();
    payload += std::to_string(index % 1000);
    payload.push_back('.');
    const int decimals = (index * 13) % 100;
    payload.push_back(static_cast<char>('0' + (decimals / 10)));
    payload.push_back(static_cast<char>('0' + (decimals % 10)));
    push_separator();
    if (index % 2 == 0) {
      payload += "1.25e+10";
    } else {
      payload += "-6.02e-23";
    }
    ++index;
  }
  payload.push_back(']');
  return payload;
}

std::string generate_nested(std::size_t target_bytes) {
  std::string payload;
  payload.reserve(target_bytes + 512);
  payload.push_back('[');
  int index = 0;
  while (payload.size() < target_bytes) {
    if (index != 0) {
      payload.push_back(',');
    }
    payload += "{\"id\":";
    payload += std::to_string(index);
    payload += ",\"tags\":[\"alpha\",\"beta\",\"gamma\"],\"meta\":{";
    payload += "\"active\":";
    payload += (index % 3 == 0) ? "true" : "false";
    payload += ",\"scores\":[1.5,2.5,3.5],\"info\":{\"level\":";
    payload += std::to_string(index % 16);
    payload += ",\"label\":\"nested-node\"}}}";
    ++index;
  }
  payload.push_back(']');
  return payload;
}

const char* const kRegions[] = {"us-east-1", "us-west-2", "eu-west-1",
                                "ap-south-1"};
const char* const kServices[] = {"gateway", "auth", "catalog", "orders",
                                 "search", "payments"};
const char* const kLevels[] = {"DEBUG", "INFO", "WARN", "ERROR"};

void append_telemetry_object(std::string& payload, int index) {
  const int service_index = index % 6;
  const int region_index = (index / 6) % 4;
  const long long latency_scaled = 500 + (index * 37) % 25000;
  const long long p50 = 300 + (index * 11) % 5000;
  const long long p95 = 1000 + (index * 53) % 25000;
  const long long p99 = 2500 + (index * 97) % 50000;
  payload += "{\"id\":";
  payload += std::to_string(index);
  payload += ",\"timestamp\":\"2026-12-23T";
  payload.push_back(static_cast<char>('0' + (index / 3600) % 10));
  payload.push_back(static_cast<char>('0' + (index / 360) % 10));
  payload.push_back(static_cast<char>('0' + (index / 60) % 10));
  payload.push_back(static_cast<char>('0' + (index / 10) % 10));
  payload.push_back(static_cast<char>('0' + index % 10));
  payload += ":00.000Z\",\"service\":\"";
  payload += kServices[service_index];
  payload += "\",\"region\":\"";
  payload += kRegions[region_index];
  payload += "\",\"status\":";
  payload += std::to_string(index % 7 == 0 ? 500 : 200);
  payload += ",\"latency_ms\":";
  append_fixed(payload, latency_scaled, 2);
  payload += ",\"ok\":";
  payload += (index % 7 == 0) ? "false" : "true";
  payload += ",\"cpu\":";
  append_fixed(payload, (index * 13) % 100, 2);
  payload += ",\"memory_mb\":";
  payload += std::to_string(64 + (index * 29) % 2048);
  payload += ",\"tags\":[\"prod\",\"";
  payload += (index % 3 == 0) ? "edge" : "core";
  payload += "\"],\"metrics\":{\"p50\":";
  append_fixed(payload, p50, 2);
  payload += ",\"p95\":";
  append_fixed(payload, p95, 2);
  payload += ",\"p99\":";
  append_fixed(payload, p99, 2);
  payload += "},\"message\":\"request ";
  payload += std::to_string(index);
  payload += " completed\"}";
}

std::string generate_telemetry(std::size_t target_bytes) {
  std::string payload;
  payload.reserve(target_bytes + 512);
  payload.push_back('[');
  int index = 0;
  while (payload.size() < target_bytes) {
    if (index != 0) {
      payload.push_back(',');
    }
    append_telemetry_object(payload, index);
    ++index;
  }
  payload.push_back(']');
  return payload;
}

std::string generate_config(std::size_t target_bytes) {
  std::string payload;
  payload.reserve(target_bytes + 1024);
  payload += "{\n  \"version\": \"1.4.0\",\n  \"environment\": \"production\",\n";
  payload += "  \"server\": {\n    \"host\": \"0.0.0.0\",\n";
  payload += "    \"port\": 8080,\n    \"workers\": 16,\n";
  payload += "    \"timeouts\": {\n      \"read_ms\": 5000,\n";
  payload += "      \"write_ms\": 10000,\n      \"idle_ms\": 60000\n    }\n";
  payload += "  },\n  \"features\": [\n";
  payload += "    {\"name\": \"metrics\", \"enabled\": true, \"sample_rate\": 0.25},\n";
  payload += "    {\"name\": \"tracing\", \"enabled\": true, \"sample_rate\": 0.05},\n";
  payload += "    {\"name\": \"cache\", \"enabled\": false, \"sample_rate\": 1.0}\n";
  payload += "  ],\n  \"services\": [";
  int index = 0;
  while (payload.size() < target_bytes) {
    if (index != 0) {
      payload += ",";
    }
    payload += "\n    {\n";
    payload += "      \"name\": \"service-";
    payload += std::to_string(index);
    payload += "\",\n      \"replicas\": ";
    payload += std::to_string(2 + index % 8);
    payload += ",\n      \"cpu_limit\": ";
    append_fixed(payload, 250 + (index * 75) % 2000, 2);
    payload += ",\n      \"memory_limit_mb\": ";
    payload += std::to_string(256 + (index * 128) % 4096);
    payload += ",\n      \"regions\": [\"us-east-1\", \"eu-west-1\"],\n";
    payload += "      \"health_check\": {\n        \"path\": \"/healthz\",\n";
    payload += "        \"interval_s\": 10,\n        \"timeout_s\": 2\n";
    payload += "      }\n    }";
    ++index;
  }
  payload += "\n  ]\n}\n";
  return payload;
}

std::string generate_geojson(std::size_t target_bytes) {
  std::string payload;
  payload.reserve(target_bytes + 512);
  payload += "{\"type\":\"FeatureCollection\",\"bbox\":[-125.0,24.0,-66.0,49.0],";
  payload += "\"features\":[";
  int index = 0;
  while (payload.size() < target_bytes) {
    if (index != 0) {
      payload.push_back(',');
    }
    const long long base_lon = -122000000LL + (index % 1000) * 1234LL;
    const long long base_lat = 37000000LL + (index % 1000) * 777LL;
    payload += "{\"type\":\"Feature\",\"id\":";
    payload += std::to_string(index);
    payload += ",\"properties\":{\"name\":\"Region ";
    payload += std::to_string(index);
    payload += "\",\"population\":";
    payload += std::to_string(1000 + (index * 7919) % 9000000);
    payload += ",\"active\":";
    payload += (index % 5 != 0) ? "true" : "false";
    payload += "},\"geometry\":{\"type\":\"Polygon\",\"coordinates\":[[[";
    append_fixed(payload, base_lon, 6);
    payload.push_back(',');
    append_fixed(payload, base_lat, 6);
    payload += "],[";
    append_fixed(payload, base_lon + 250000LL, 6);
    payload.push_back(',');
    append_fixed(payload, base_lat + 10000LL, 6);
    payload += "],[";
    append_fixed(payload, base_lon + 180000LL, 6);
    payload.push_back(',');
    append_fixed(payload, base_lat + 220000LL, 6);
    payload += "],[";
    append_fixed(payload, base_lon - 40000LL, 6);
    payload.push_back(',');
    append_fixed(payload, base_lat + 130000LL, 6);
    payload += "],[";
    append_fixed(payload, base_lon, 6);
    payload.push_back(',');
    append_fixed(payload, base_lat, 6);
    payload += "]]]}}";
    ++index;
  }
  payload += "]}";
  return payload;
}

std::string generate_products(std::size_t target_bytes) {
  std::string payload;
  payload.reserve(target_bytes + 512);
  payload.push_back('[');
  int index = 0;
  while (payload.size() < target_bytes) {
    if (index != 0) {
      payload.push_back(',');
    }
    payload += "{\"sku\":\"SKU-";
    payload += std::to_string(100000 + index);
    payload += "\",\"name\":\"";
    if (index % 7 == 0) {
      payload += "Caf\xC3\xA9";
    } else if (index % 11 == 0) {
      payload += "Gadget\\u2122";
    } else {
      payload += "Product";
    }
    payload += " ";
    payload += std::to_string(index);
    payload += "\",\"brand\":\"";
    payload += (index % 4 == 0) ? "Northwind" : (index % 4 == 1 ? "Acme" : "Globex");
    payload += "\",\"category\":\"";
    payload += (index % 5 == 0)   ? "electronics"
               : (index % 5 == 1) ? "home"
               : (index % 5 == 2) ? "outdoors"
               : (index % 5 == 3) ? "books"
                                  : "toys";
    payload += "\",\"price\":";
    append_fixed(payload, 199 + (index * 7919) % 250000, 2);
    payload += ",\"currency\":\"USD\",\"stock\":";
    payload += std::to_string((index * 31) % 500);
    payload += ",\"rating\":";
    append_fixed(payload, 15 + (index * 17) % 36, 1);
    payload += ",\"tags\":[\"";
    payload += (index % 2 == 0) ? "new" : "sale";
    payload += "\",\"";
    payload += (index % 3 == 0) ? "featured" : "standard";
    payload += "\"],\"dimensions\":{\"width\":";
    append_fixed(payload, 50 + (index * 13) % 500, 2);
    payload += ",\"height\":";
    append_fixed(payload, 40 + (index * 19) % 400, 2);
    payload += ",\"depth\":";
    append_fixed(payload, 20 + (index * 23) % 200, 2);
    payload += "},\"description\":\"Reliable product ";
    payload += std::to_string(index);
    payload += " for everyday use.\"}";
    ++index;
  }
  payload.push_back(']');
  return payload;
}

void append_event_object(std::string& payload, int index) {
  payload += "{\"timestamp\":\"2026-12-23T12:";
  payload.push_back(static_cast<char>('0' + (index / 10) % 10));
  payload.push_back(static_cast<char>('0' + index % 10));
  payload += ":00Z\",\"level\":\"";
  payload += kLevels[index % 4];
  payload += "\",\"service\":\"";
  payload += kServices[(index + 2) % 6];
  payload += "\",\"trace_id\":\"";
  payload += std::to_string(
      100000000ULL +
      static_cast<unsigned long long>(index) * 2654435761ULL % 899999999ULL);
  payload += "\",\"latency_ms\":";
  append_fixed(payload, 100 + (index * 83) % 5000, 2);
  payload += ",\"message\":\"";
  if (index % 9 == 0) {
    payload += "error: \\\"timeout\\\" after retry\\nbackend unavailable";
  } else if (index % 9 == 1) {
    payload += "GET /api/v1/items/";
    payload += std::to_string(index);
    payload += " 200 ok";
  } else {
    payload += "processed event ";
    payload += std::to_string(index);
  }
  payload += "\",\"attributes\":{\"user_id\":";
  payload += std::to_string(10000 + (index * 37) % 900000);
  payload += ",\"region\":\"";
  payload += kRegions[index % 4];
  payload += "\",\"retries\":";
  payload += std::to_string(index % 3);
  payload += "}}";
}

std::string generate_events(std::size_t target_bytes) {
  std::string payload;
  payload.reserve(target_bytes + 512);
  payload.push_back('[');
  int index = 0;
  while (payload.size() < target_bytes) {
    if (index != 0) {
      payload.push_back(',');
    }
    append_event_object(payload, index);
    ++index;
  }
  payload.push_back(']');
  return payload;
}

std::string generate_ndjson(std::size_t target_bytes) {
  std::string payload;
  payload.reserve(target_bytes + 512);
  int index = 0;
  while (payload.size() < target_bytes) {
    append_event_object(payload, index);
    payload.push_back('\n');
    ++index;
  }
  return payload;
}

std::string generate_unicode_escaped(std::size_t target_bytes) {
  std::string payload;
  payload.reserve(target_bytes + 512);
  payload.push_back('[');
  int index = 0;
  while (payload.size() < target_bytes) {
    if (index != 0) {
      payload.push_back(',');
    }
    payload += "{\"id\":";
    payload += std::to_string(index);
    payload += ",\"kind\":\"unicode\",\"raw\":\"";
    switch (index % 6) {
      case 0:
        payload += "plain ascii text with spaces and 0123456789";
        break;
      case 1:
        payload += "escaped \\\"quotes\\\" and \\\\backslash\\\\ and \\n newline";
        break;
      case 2:
        payload += "caf\xC3\xA9 \xE2\x82\xAC \xE4\xB8\xAD\xE6\x96\x87 \xF0\x9F\x98\x80";
        break;
      case 3:
        payload += "\\u00e9\\u20ac\\u4e2d\\u6587\\ud83d\\ude00";
        break;
      case 4:
        payload += "tab\\tcr\\rbackspace\\bformfeed\\f slash\\/ done";
        break;
      default:
        payload += "mixed \\u20ac and raw \xE2\x82\xAC and \\\"quoted\\\"";
        break;
    }
    payload += "\",\"note\":\"";
    payload += (index % 3 == 0) ? "secondary\\u00e9-field" : "secondary-field";
    payload += "\"}";
    ++index;
  }
  payload.push_back(']');
  return payload;
}

std::string generate_numeric_arrays(std::size_t target_bytes) {
  std::string payload;
  payload.reserve(target_bytes + 1024);
  payload += "{\"i64\":[";
  int index = 0;
  while (payload.size() < target_bytes / 4) {
    if (index != 0) {
      payload.push_back(',');
    }
    payload += std::to_string(static_cast<long long>(index) * 7919LL - 500000LL);
    ++index;
  }
  payload += "],\"f64\":[";
  index = 0;
  bool first = true;
  while (payload.size() < target_bytes / 2) {
    if (!first) {
      payload.push_back(',');
    }
    first = false;
    append_fixed(payload, static_cast<long long>(index) * 137LL - 250000LL, 3);
    ++index;
  }
  payload += "],\"sci\":[";
  index = 0;
  first = true;
  while (payload.size() < target_bytes * 3 / 4) {
    if (!first) {
      payload.push_back(',');
    }
    first = false;
    if (index % 2 == 0) {
      payload += "1.25e+";
    } else {
      payload += "-6.02e-";
    }
    payload += std::to_string(1 + index % 20);
    ++index;
  }
  payload += "],\"matrix\":[";
  index = 0;
  while (payload.size() < target_bytes) {
    if (index != 0) {
      payload.push_back(',');
    }
    payload += "[";
    for (int column = 0; column < 8; ++column) {
      if (column != 0) {
        payload.push_back(',');
      }
      append_fixed(payload, (static_cast<long long>(index) * 31LL +
                             static_cast<long long>(column) * 17LL) %
                                10000LL - 5000LL,
                   2);
    }
    payload += "]";
    ++index;
  }
  payload += "]}";
  return payload;
}

void append_wide_object(std::string& payload, int index) {
  payload += "{\"id\":";
  payload += std::to_string(index);
  for (int field = 1; field < 96; ++field) {
    payload.push_back(',');
    if (field == 17) {
      payload += "\"name\":\"wide-name-";
      payload += std::to_string(index);
      payload += "\"";
    } else if (field == 41) {
      payload += "\"email\":\"user";
      payload += std::to_string(index);
      payload += "@example.com\"";
    } else if (field == 63) {
      payload += "\"status\":\"";
      payload += (index % 2 == 0) ? "active" : "paused";
      payload += "\"";
    } else if (field == 80) {
      payload += "\"updated_at\":";
      payload += std::to_string(1766000000 + index * 60);
    } else if (field == 20) {
      payload += "\"score\":";
      append_fixed(payload, 100 + (index * 7) % 900, 2);
    } else {
      payload += "\"attr_";
      payload += std::to_string(field);
      payload += "\":";
      if (field % 3 == 0) {
        payload += "\"value-";
        payload += std::to_string(field);
        payload += "\"";
      } else if (field % 3 == 1) {
        payload += std::to_string(field * 13 + index);
      } else {
        payload += (field % 2 == 0) ? "true" : "false";
      }
    }
  }
  payload.push_back('}');
}

std::string generate_wide_objects(std::size_t target_bytes) {
  std::string payload;
  payload.reserve(target_bytes + 512);
  payload.push_back('[');
  int index = 0;
  while (payload.size() < target_bytes) {
    if (index != 0) {
      payload.push_back(',');
    }
    append_wide_object(payload, index);
    ++index;
  }
  payload.push_back(']');
  return payload;
}

std::string generate_long_strings(std::size_t target_bytes) {
  static constexpr std::string_view chunk =
      "plain-ascii-0123456789-\\\"quoted\\\"-\\\\-slash-\\n-\\t-"
      "caf\xC3\xA9-\xE2\x82\xAC-\xE4\xB8\xAD-\\u20ac-";
  const std::size_t chunk_len = chunk.size();
  const std::size_t text_target =
      target_bytes > 64 ? target_bytes / 4 : 64;
  std::string text;
  text.reserve(text_target + chunk_len);
  while (text.size() < text_target) {
    text += chunk;
  }
  std::string payload;
  payload.reserve(target_bytes + 512);
  payload.push_back('[');
  int index = 0;
  while (payload.size() < target_bytes) {
    if (index != 0) {
      payload.push_back(',');
    }
    payload += "{\"id\":";
    payload += std::to_string(index);
    payload += ",\"kind\":\"blob\",\"text\":\"";
    payload += text;
    payload += "\",\"note\":\"long-string-payload\"}";
    ++index;
  }
  payload.push_back(']');
  return payload;
}

std::string generate_deep_nesting(std::size_t target_bytes) {
  std::string payload;
  payload.reserve(target_bytes + 2048);
  payload.push_back('[');
  int index = 0;
  while (payload.size() < target_bytes) {
    if (index != 0) {
      payload.push_back(',');
    }
    payload += "{\"root\":";
    constexpr int depth = 48;
    for (int level = 0; level < depth; ++level) {
      payload += "{\"level\":";
      payload += std::to_string(level);
      payload += ",\"child\":";
    }
    payload += "{\"leaf\":true,\"id\":";
    payload += std::to_string(index);
    payload += ",\"label\":\"bottom\"}";
    for (int level = 0; level < depth; ++level) {
      payload.push_back('}');
    }
    payload.push_back('}');
    ++index;
  }
  payload.push_back(']');
  return payload;
}

std::string generate_whitespace_stress(std::size_t target_bytes) {
  std::string payload;
  payload.reserve(target_bytes + 1024);
  payload += "{\n\t\"meta\" : {\n\t\t\"kind\" : \"whitespace-stress\",\n";
  payload += "\t\t\"version\" : 2\n\t},\n\t\"items\" : [\n";
  int index = 0;
  while (payload.size() < target_bytes) {
    if (index != 0) {
      payload += ",\n";
    }
    payload += "\t\t{\n";
    payload += "\t\t\t\"id\" : ";
    payload += std::to_string(index);
    payload += ",\n\t\t\t\"name\" : \"entry-";
    payload += std::to_string(index);
    payload += "\",\n\t\t\t\"values\" : [ ";
    for (int value = 0; value < 4; ++value) {
      if (value != 0) {
        payload += " , ";
      }
      payload += std::to_string(index * 7 + value);
    }
    payload += " ],\n\t\t\t\"nested\" : {\n";
    payload += "\t\t\t\t\"flag\" : ";
    payload += (index % 2 == 0) ? "true" : "false";
    payload += ",\n\t\t\t\t\"text\" : \"  spaced   value  \"\n";
    payload += "\t\t\t}\n\t\t}";
    ++index;
  }
  payload += "\n\t]\n}\n";
  return payload;
}

std::string generate_numeric_stress(std::size_t target_bytes) {
  static constexpr std::string_view shapes[] = {
      "0", "-0", "1", "-1", "42", "-9007199254740991",
      "9007199254740991", "123456789012345", "0.0", "-0.0",
      "3.141592653589793", "2.718281828459045", "1.25e+10",
      "-6.02e-23", "1e-300", "1e300", "1.7976931348623157e308",
      "2.2250738585072014e-308", "123456.789012345", "-0.000000123456"};
  std::string payload;
  payload.reserve(target_bytes + 512);
  payload.push_back('[');
  int index = 0;
  bool first = true;
  while (payload.size() < target_bytes) {
    if (!first) {
      payload.push_back(',');
    }
    first = false;
    constexpr std::size_t shape_count = sizeof(shapes) / sizeof(shapes[0]);
    const std::string_view shape =
        shapes[static_cast<std::size_t>(index) % shape_count];
    if (shape.find('.') == std::string_view::npos &&
        shape.find('e') == std::string_view::npos && index > 19) {
      payload += std::to_string(static_cast<long long>(index) * 7919LL);
    } else {
      payload += shape;
    }
    ++index;
  }
  payload.push_back(']');
  return payload;
}

std::string generate_patch_target(std::size_t target_bytes) {
  std::string payload;
  payload.reserve(target_bytes + 512);
  payload += "{\"name\":\"inventory\",\"version\":1,\"items\":[";
  int index = 0;
  while (payload.size() < target_bytes) {
    if (index != 0) {
      payload.push_back(',');
    }
    payload += "{\"id\":";
    payload += std::to_string(index);
    payload += ",\"name\":\"item-";
    payload += std::to_string(index);
    payload += "\",\"price\":";
    append_fixed(payload, 100 + (index * 37) % 9000, 2);
    payload += ",\"quantity\":";
    payload += std::to_string(1 + index % 100);
    payload += ",\"tags\":[\"";
    payload += (index % 2 == 0) ? "alpha" : "beta";
    payload += "\",\"gamma\"]}";
    ++index;
  }
  payload += "]}";
  return payload;
}

}  // namespace

bool parse_size_list(std::string_view text, std::vector<std::size_t>& out) {
  if (text.empty()) {
    return false;
  }
  std::size_t start = 0;
  while (start <= text.size()) {
    const std::size_t comma = text.find(',', start);
    const std::size_t end =
        comma == std::string_view::npos ? text.size() : comma;
    const std::string_view token = text.substr(start, end - start);
    if (token.empty()) {
      return false;
    }
    std::size_t value = 0;
    bool ok = true;
    for (const char c : token) {
      if (c < '0' || c > '9') {
        ok = false;
        break;
      }
      const std::size_t digit = static_cast<std::size_t>(c - '0');
      if (value > (static_cast<std::size_t>(-1) - digit) / 10) {
        ok = false;
        break;
      }
      value = value * 10 + digit;
    }
    if (!ok || value == 0) {
      return false;
    }
    out.push_back(value);
    if (comma == std::string_view::npos) {
      break;
    }
    start = comma + 1;
  }
  return true;
}

std::vector<std::size_t> default_large_sizes() {
  return {16ULL * 1024ULL * 1024ULL, 64ULL * 1024ULL * 1024ULL,
          128ULL * 1024ULL * 1024ULL, 256ULL * 1024ULL * 1024ULL};
}

std::vector<std::string> hard_payload_names() {
  return {"strings",         "unicode_escaped",  "numeric_arrays",
          "numeric_stress",  "wide_objects",     "long_strings",
          "deep_nesting",    "whitespace_stress", "events"};
}

std::vector<run_case> build_run_plan(
    const options& opts, const std::vector<std::string>& standard_payloads,
    int default_iterations, const std::vector<std::string>& hard_payloads) {
  std::vector<run_case> plan;
  const bool has_tier = [&]() {
    return opts.tier == "standard" || opts.tier == "large" ||
           opts.tier == "hard" || opts.tier == "all";
  }();
  (void)has_tier;
  const bool explicit_payload =
      opts.payload_set && opts.payload != "all";
  auto add_cases = [&](const std::string& tier,
                       const std::vector<std::string>& payloads) {
    std::vector<std::size_t> sizes;
    if (tier == "large") {
      if (!opts.sizes.empty()) {
        sizes = opts.sizes;
      } else if (!opts.large_sizes.empty()) {
        sizes = opts.large_sizes;
      } else {
        sizes = default_large_sizes();
      }
    } else if (!opts.sizes.empty()) {
      sizes = opts.sizes;
    } else {
      sizes.push_back(opts.bytes);
    }
    const int iterations = opts.iterations > 0
                               ? opts.iterations
                               : (tier == "large" ? 3 : default_iterations);
    for (const std::size_t size : sizes) {
      for (const std::string& payload : payloads) {
        plan.push_back(run_case{tier, payload, size, iterations});
      }
    }
  };
  if (opts.tier == "standard" || opts.tier == "all") {
    add_cases("standard", standard_payloads);
  }
  if (opts.tier == "hard" || opts.tier == "all") {
    std::vector<std::string> payloads;
    if (explicit_payload) {
      payloads.push_back(opts.payload);
    } else if (opts.payload == "all") {
      payloads = hard_payload_names();
    } else if (!hard_payloads.empty()) {
      payloads = hard_payloads;
    } else {
      payloads = hard_payload_names();
    }
    add_cases("hard", payloads);
  }
  if (opts.tier == "large" || opts.tier == "all") {
    std::vector<std::string> payloads;
    if (explicit_payload) {
      payloads.push_back(opts.payload);
    } else if (opts.payload == "all") {
      payloads = standard_payloads;
    } else {
      payloads.push_back("records");
    }
    add_cases("large", payloads);
  }
  return plan;
}

std::vector<std::string> supported_isas() {
  std::vector<std::string> names;
  const std::string_view candidates[] = {
      "swar", "sse2", "sse42", "avx2", "avx512", "neon"};
  for (const std::string_view name : candidates) {
    reflect::simd::isa parsed = reflect::simd::isa::swar;
    if (reflect::simd::parse_isa_name(name, parsed) &&
        reflect::simd::is_isa_supported(parsed)) {
      names.emplace_back(name);
    }
  }
  return names;
}

std::string compiler_info() {
#if defined(__clang__)
  return "Clang " __clang_version__;
#elif defined(__GNUC__)
  return "GCC " __VERSION__;
#elif defined(_MSC_VER)
  return "MSVC " + std::to_string(_MSC_VER);
#else
  return "unknown";
#endif
}

std::string build_type() {
#ifdef REFLECT_BENCH_BUILD_TYPE
  if constexpr (sizeof(REFLECT_BENCH_BUILD_TYPE) > 1) {
    return REFLECT_BENCH_BUILD_TYPE;
  }
#endif
#if defined(NDEBUG)
  return "Release";
#else
  return "Debug";
#endif
}

std::string target_arch() {
#if defined(__x86_64__) || defined(_M_X64)
  return "x86_64";
#elif defined(__aarch64__) || defined(_M_ARM64)
  return "aarch64";
#else
  return "unknown";
#endif
}

std::string active_isa_name() {
  return std::string{reflect::simd::isa_name(reflect::simd::active_isa())};
}

std::string run_label() {
  const char* raw = std::getenv("REFLECT_BENCH_LABEL");
  return raw == nullptr ? std::string{} : std::string{raw};
}

std::vector<std::string> payload_names() {
  return {"records",
          "strings",
          "numbers",
          "nested",
          "telemetry",
          "config",
          "geojson",
          "products",
          "events",
          "ndjson",
          "unicode_escaped",
          "numeric_arrays",
          "wide_objects",
          "long_strings",
          "deep_nesting",
          "whitespace_stress",
          "numeric_stress",
          "patch_target"};
}

std::string generate_payload(std::string_view name, std::size_t target_bytes) {
  if (name == "records") {
    return generate_records(target_bytes);
  }
  if (name == "strings") {
    return generate_strings(target_bytes);
  }
  if (name == "numbers") {
    return generate_numbers(target_bytes);
  }
  if (name == "nested") {
    return generate_nested(target_bytes);
  }
  if (name == "telemetry") {
    return generate_telemetry(target_bytes);
  }
  if (name == "config") {
    return generate_config(target_bytes);
  }
  if (name == "geojson") {
    return generate_geojson(target_bytes);
  }
  if (name == "products") {
    return generate_products(target_bytes);
  }
  if (name == "events") {
    return generate_events(target_bytes);
  }
  if (name == "ndjson") {
    return generate_ndjson(target_bytes);
  }
  if (name == "unicode_escaped") {
    return generate_unicode_escaped(target_bytes);
  }
  if (name == "numeric_arrays") {
    return generate_numeric_arrays(target_bytes);
  }
  if (name == "wide_objects") {
    return generate_wide_objects(target_bytes);
  }
  if (name == "long_strings") {
    return generate_long_strings(target_bytes);
  }
  if (name == "deep_nesting") {
    return generate_deep_nesting(target_bytes);
  }
  if (name == "whitespace_stress") {
    return generate_whitespace_stress(target_bytes);
  }
  if (name == "numeric_stress") {
    return generate_numeric_stress(target_bytes);
  }
  if (name == "patch_target") {
    return generate_patch_target(target_bytes);
  }
  return {};
}

memory_status read_memory_status() {
  memory_status out;
  std::ifstream status("/proc/self/status");
  std::string line;
  while (std::getline(status, line)) {
    if (line.rfind("VmRSS:", 0) == 0) {
      std::size_t pos = 0;
      while (pos < line.size() && (line[pos] < '0' || line[pos] > '9')) {
        ++pos;
      }
      std::size_t value = 0;
      std::from_chars(line.data() + pos, line.data() + line.size(), value);
      out.rss_bytes = static_cast<std::uint64_t>(value) * 1024ULL;
    } else if (line.rfind("VmHWM:", 0) == 0) {
      std::size_t pos = 0;
      while (pos < line.size() && (line[pos] < '0' || line[pos] > '9')) {
        ++pos;
      }
      std::size_t value = 0;
      std::from_chars(line.data() + pos, line.data() + line.size(), value);
      out.peak_rss_bytes = static_cast<std::uint64_t>(value) * 1024ULL;
    }
  }
  std::ifstream meminfo("/proc/meminfo");
  while (std::getline(meminfo, line)) {
    if (line.rfind("MemAvailable:", 0) == 0) {
      std::size_t pos = 0;
      while (pos < line.size() && (line[pos] < '0' || line[pos] > '9')) {
        ++pos;
      }
      std::size_t value = 0;
      std::from_chars(line.data() + pos, line.data() + line.size(), value);
      out.available_bytes = static_cast<std::uint64_t>(value) * 1024ULL;
    }
  }
  return out;
}

bool reset_peak_rss() {
  std::ofstream clear_refs("/proc/self/clear_refs");
  if (!clear_refs) {
    return false;
  }
  clear_refs << "5\n";
  return static_cast<bool>(clear_refs);
}

bool gc_release_memory() {
#if defined(__linux__) && defined(M_MMAP_THRESHOLD)
  return malloc_trim(0) != 0;
#else
  return false;
#endif
}

int current_cpu() {
#if defined(__linux__)
  const int cpu = sched_getcpu();
  return cpu >= 0 ? cpu : -1;
#else
  return -1;
#endif
}

int pin_current_thread() {
#if defined(__linux__)
  cpu_set_t allowed;
  CPU_ZERO(&allowed);
  if (sched_getaffinity(0, sizeof(allowed), &allowed) != 0) {
    return -1;
  }
  int chosen = sched_getcpu();
  if (chosen < 0 || !CPU_ISSET(static_cast<unsigned>(chosen), &allowed)) {
    chosen = -1;
    for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
      if (CPU_ISSET(static_cast<unsigned>(cpu), &allowed)) {
        chosen = cpu;
        break;
      }
    }
  }
  if (chosen < 0) {
    return -1;
  }
  cpu_set_t target;
  CPU_ZERO(&target);
  CPU_SET(static_cast<unsigned>(chosen), &target);
  if (sched_setaffinity(0, sizeof(target), &target) != 0) {
    return -1;
  }
  return chosen;
#else
  return -1;
#endif
}

int parse_common_args(int argc, char** argv, options& opts) {
  auto take_value = [&](std::string_view arg, std::string_view name, int& index,
                        std::string_view& value) -> int {
    if (arg == name) {
      if (index + 1 >= argc) {
        return -1;
      }
      value = argv[++index];
      return 1;
    }
    if (arg.size() > name.size() && arg.substr(0, name.size()) == name &&
        arg[name.size()] == '=') {
      value = arg.substr(name.size() + 1);
      return 1;
    }
    return 0;
  };

  for (int index = 1; index < argc; ++index) {
    const std::string_view arg = argv[index];
    std::string_view value;
    int status = 0;
    if (arg == "--json") {
      opts.json = true;
    } else if (arg == "--list-isas") {
      opts.list_isas = true;
    } else if (arg == "--no-pin") {
      opts.pin = false;
    } else if (arg == "--help" || arg == "-h") {
      std::printf(
          "options: --json --isa <name|auto> --list-isas --iterations <n> "
          "--warmup <n> --rounds <n> --bytes <n> --sizes <n[,n...]> "
          "--large-bytes <n[,n...]> --payload <name> --mode <name> "
          "--tier <standard|large|hard|all> --no-pin\n");
      return 0;
    } else if ((status = take_value(arg, "--isa", index, value)) != 0) {
      if (status < 0) {
        std::fprintf(stderr, "error: --isa requires a value\n");
        return 1;
      }
      opts.isa = std::string{value};
    } else if ((status = take_value(arg, "--iterations", index, value)) != 0) {
      if (status < 0 || !parse_positive_int(value, opts.iterations)) {
        std::fprintf(stderr, "error: --iterations requires a positive integer\n");
        return 1;
      }
    } else if ((status = take_value(arg, "--warmup", index, value)) != 0) {
      if (status < 0 || !parse_nonnegative_int(value, opts.warmup)) {
        std::fprintf(stderr, "error: --warmup requires a non-negative integer\n");
        return 1;
      }
    } else if ((status = take_value(arg, "--rounds", index, value)) != 0) {
      if (status < 0 || !parse_positive_int(value, opts.rounds)) {
        std::fprintf(stderr, "error: --rounds requires a positive integer\n");
        return 1;
      }
    } else if ((status = take_value(arg, "--bytes", index, value)) != 0) {
      if (status < 0 || !parse_positive_size(value, opts.bytes)) {
        std::fprintf(stderr, "error: --bytes requires a positive integer\n");
        return 1;
      }
    } else if ((status = take_value(arg, "--payload", index, value)) != 0) {
      if (status < 0) {
        std::fprintf(stderr, "error: --payload requires a value\n");
        return 1;
      }
      opts.payload = std::string{value};
      opts.payload_set = true;
    } else if ((status = take_value(arg, "--sizes", index, value)) != 0) {
      if (status < 0 || !parse_size_list(value, opts.sizes)) {
        std::fprintf(stderr,
                     "error: --sizes requires comma-separated positive integers\n");
        return 1;
      }
    } else if ((status = take_value(arg, "--large-bytes", index, value)) != 0) {
      if (status < 0 || !parse_size_list(value, opts.large_sizes)) {
        std::fprintf(stderr,
                     "error: --large-bytes requires comma-separated positive "
                     "integers\n");
        return 1;
      }
    } else if ((status = take_value(arg, "--mode", index, value)) != 0) {
      if (status < 0) {
        std::fprintf(stderr, "error: --mode requires a value\n");
        return 1;
      }
      opts.mode = std::string{value};
    } else if ((status = take_value(arg, "--tier", index, value)) != 0) {
      if (status < 0) {
        std::fprintf(stderr, "error: --tier requires a value\n");
        return 1;
      }
      opts.tier = std::string{value};
      if (opts.tier != "standard" && opts.tier != "large" &&
          opts.tier != "hard" && opts.tier != "all") {
        std::fprintf(stderr,
                     "error: --tier must be standard, large, hard, or all\n");
        return 1;
      }
    } else {
      std::fprintf(stderr, "error: unknown argument '%s'\n", argv[index]);
      return 1;
    }
  }

  if (opts.list_isas) {
    for (const std::string& name : supported_isas()) {
      std::printf("%s\n", name.c_str());
    }
    return 0;
  }

  if (!opts.isa.empty() && opts.isa != "auto") {
    reflect::simd::isa parsed = reflect::simd::isa::swar;
    if (!reflect::simd::parse_isa_name(opts.isa, parsed) ||
        !reflect::simd::set_isa_override(parsed)) {
      std::fprintf(stderr, "error: ISA '%s' is not supported on this platform\n",
                   opts.isa.c_str());
      return 2;
    }
  } else {
    reflect::simd::clear_isa_override();
  }
  if (opts.pin) {
    opts.pinned_cpu = pin_current_thread();
  }
  return -1;
}

namespace {

std::string json_escape(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (const char c : text) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\b':
        out += "\\b";
        break;
      case '\f':
        out += "\\f";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default: {
        const unsigned char byte = static_cast<unsigned char>(c);
        if (byte < 0x20U) {
          static constexpr char hex[] = "0123456789abcdef";
          out += "\\u00";
          out.push_back(hex[(byte >> 4U) & 0x0FU]);
          out.push_back(hex[byte & 0x0FU]);
        } else {
          out.push_back(c);
        }
        break;
      }
    }
  }
  return out;
}

}  // namespace

void print_result(const result& value, const options& opts) {
  result filled = value;
  if (filled.tier.empty()) {
    filled.tier = opts.tier;
  }
  if (filled.pinned_cpu < 0) {
    filled.pinned_cpu = opts.pinned_cpu;
  }
  if (filled.rounds == 0) {
    filled.rounds = filled.metrics.rounds;
  }
  if (filled.rss_peak_bytes == 0) {
    filled.rss_peak_bytes = read_memory_status().peak_rss_bytes;
  }
  const result& value_ref = filled;
  (void)value_ref;
  const unsigned long long checksum =
      static_cast<unsigned long long>(filled.metrics.checksum);
  if (opts.json) {
    std::printf(
        "{\"benchmark\":\"%s\",\"label\":\"%s\",\"mode\":\"%s\",\"payload\":\"%s\","
        "\"isa\":\"%s\",\"requested_isa\":\"%s\",\"compiler\":\"%s\","
        "\"build_type\":\"%s\",\"arch\":\"%s\",\"tier\":\"%s\",\"bytes\":%zu,"
        "\"iterations\":%d,\"warmup\":%d,\"rounds\":%d,\"pinned_cpu\":%d,"
        "\"rss_peak_bytes\":%llu,\"min_mib_per_s\":%.3f,"
        "\"median_mib_per_s\":%.3f,\"p95_mib_per_s\":%.3f,"
        "\"mean_mib_per_s\":%.3f,\"min_ns_per_op\":%.3f,"
        "\"median_ns_per_op\":%.3f,\"p95_ns_per_op\":%.3f,"
        "\"mean_ns_per_op\":%.3f,\"min_cpu_mib_per_s\":%.3f,"
        "\"median_cpu_mib_per_s\":%.3f,\"p95_cpu_mib_per_s\":%.3f,"
        "\"mean_cpu_mib_per_s\":%.3f,\"min_cpu_ns_per_op\":%.3f,"
        "\"median_cpu_ns_per_op\":%.3f,\"p95_cpu_ns_per_op\":%.3f,"
        "\"mean_cpu_ns_per_op\":%.3f,\"cv_percent\":%.3f,"
        "\"cpu_cv_percent\":%.3f,\"cpu_per_wall\":%.3f,"
        "\"stalled_iterations\":%zu,\"samples\":%d,\"checksum\":%llu,"
        "\"checksum_stable\":%s}\n",
        json_escape(filled.benchmark).c_str(), json_escape(filled.label).c_str(),
        json_escape(filled.mode).c_str(), json_escape(filled.payload).c_str(),
        json_escape(filled.isa).c_str(), json_escape(filled.requested_isa).c_str(),
        json_escape(filled.compiler).c_str(), json_escape(filled.build_type).c_str(),
        json_escape(filled.arch).c_str(), json_escape(filled.tier).c_str(),
        filled.bytes, filled.iterations, filled.warmup, filled.rounds,
        filled.pinned_cpu, static_cast<unsigned long long>(filled.rss_peak_bytes),
        filled.metrics.min_mib_per_s, filled.metrics.median_mib_per_s,
        filled.metrics.p95_mib_per_s, filled.metrics.mean_mib_per_s,
        filled.metrics.min_ns_per_op, filled.metrics.median_ns_per_op,
        filled.metrics.p95_ns_per_op, filled.metrics.mean_ns_per_op,
        filled.metrics.min_cpu_mib_per_s, filled.metrics.median_cpu_mib_per_s,
        filled.metrics.p95_cpu_mib_per_s, filled.metrics.mean_cpu_mib_per_s,
        filled.metrics.min_cpu_ns_per_op, filled.metrics.median_cpu_ns_per_op,
        filled.metrics.p95_cpu_ns_per_op, filled.metrics.mean_cpu_ns_per_op,
        filled.metrics.cv_percent, filled.metrics.cpu_cv_percent,
        filled.metrics.cpu_per_wall, filled.metrics.stalled_iterations,
        filled.metrics.samples, checksum,
        filled.metrics.checksum_stable ? "true" : "false");
  } else {
    std::printf(
        "benchmark=%s label=%s tier=%s mode=%s payload=%s isa=%s requested_isa=%s "
        "bytes=%zu iterations=%d warmup=%d rounds=%d pinned_cpu=%d rss_peak_bytes=%llu "
        "min_mib_per_s=%.2f median_mib_per_s=%.2f p95_mib_per_s=%.2f "
        "mean_mib_per_s=%.2f min_ns_per_op=%.2f median_ns_per_op=%.2f "
        "p95_ns_per_op=%.2f mean_ns_per_op=%.2f min_cpu_mib_per_s=%.2f "
        "median_cpu_mib_per_s=%.2f p95_cpu_mib_per_s=%.2f "
        "mean_cpu_mib_per_s=%.2f min_cpu_ns_per_op=%.2f "
        "median_cpu_ns_per_op=%.2f p95_cpu_ns_per_op=%.2f "
        "mean_cpu_ns_per_op=%.2f cv_percent=%.2f cpu_cv_percent=%.2f "
        "cpu_per_wall=%.3f stalled_iterations=%zu samples=%d checksum=%llu "
        "checksum_stable=%s compiler=\"%s\" arch=%s build_type=%s\n",
        filled.benchmark.c_str(), filled.label.c_str(), filled.tier.c_str(),
        filled.mode.c_str(), filled.payload.c_str(), filled.isa.c_str(),
        filled.requested_isa.c_str(), filled.bytes, filled.iterations,
        filled.warmup, filled.rounds, filled.pinned_cpu,
        static_cast<unsigned long long>(filled.rss_peak_bytes),
        filled.metrics.min_mib_per_s, filled.metrics.median_mib_per_s,
        filled.metrics.p95_mib_per_s, filled.metrics.mean_mib_per_s,
        filled.metrics.min_ns_per_op, filled.metrics.median_ns_per_op,
        filled.metrics.p95_ns_per_op, filled.metrics.mean_ns_per_op,
        filled.metrics.min_cpu_mib_per_s, filled.metrics.median_cpu_mib_per_s,
        filled.metrics.p95_cpu_mib_per_s, filled.metrics.mean_cpu_mib_per_s,
        filled.metrics.min_cpu_ns_per_op, filled.metrics.median_cpu_ns_per_op,
        filled.metrics.p95_cpu_ns_per_op, filled.metrics.mean_cpu_ns_per_op,
        filled.metrics.cv_percent, filled.metrics.cpu_cv_percent,
        filled.metrics.cpu_per_wall, filled.metrics.stalled_iterations,
        filled.metrics.samples, checksum,
        filled.metrics.checksum_stable ? "true" : "false",
        filled.compiler.c_str(), filled.arch.c_str(), filled.build_type.c_str());
  }
  std::fflush(stdout);
}

}  // namespace bench
