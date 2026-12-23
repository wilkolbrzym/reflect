# Glaze benchmark suite attribution

The workloads in `glaze_suite_bench.cpp` are adapted from the benchmark suite
shipped with Glaze `v9.1.0` (https://github.com/stephenberry/glaze):

- `benchmarks/generic_benchmark.cpp`
- `benchmarks/lazy_benchmark.cpp`
- `benchmarks/skip_ws_benchmark.cpp`
- `benchmarks/utf8_benchmark.cpp`
- `benchmarks/string_write_benchmark.cpp`
- `benchmarks/float_write_benchmark.cpp`
- `benchmarks/simple_float_benchmark.cpp`

Glaze is distributed under the MIT License:

```
Copyright (c) 2019 - present, Stephen Berry

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

Only the input generators, payloads, and case shapes are reused. The shared
timing harness, semantic verification, and Reflect adapters are specific to
this repository.
