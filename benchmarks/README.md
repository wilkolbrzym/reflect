# Benchmarks

`bench_parse.cpp` measures parsing throughput on a generated JSON payload and
reports MB/s and nanoseconds per operation with warmup and repeated runs.

The project does not make an unmeasured claim of being faster than Glaze or
simdjson. A comparison requires running the same payload against those
libraries with recorded compiler flags and hardware.
