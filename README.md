# infsim

A discrete-event simulator of a vLLM-style LLM inference serving engine, written in C++20.

infsim models the parts of a serving engine that decide how fast it is under load: how the KV cache is laid out in GPU memory, which requests get admitted into the running batch, and what happens when memory runs out. The goal is to compare scheduling and preemption policies (throughput, latency, KV-cache utilization) quickly and reproducibly, without needing a GPU.

## Design

- **Workload generator.** Produces reproducible synthetic request streams:
  - Poisson (exponential gaps) or constant arrivals;
  - Gamma, log-normal or constant prompt and output lengths, clamped to configurable bounds;
  - independent seeded random streams per variable, so changing one distribution leaves the others identical and each experiment changes one factor at a time.
- **Block manager (paged KV cache).** Fixed-size KV blocks, as in PagedAttention:
  - a per-request block table;
  - prefill allocation of ceil(tokens / block_size) blocks;
  - one new block during decoding only when the last block is full;
  - blocks freed on completion or preemption, and a utilization metric.
- **Scheduler.** Continuous batching with preemption when the block pool is exhausted, either by recomputation or by swapping a request's blocks to CPU memory.
- **Metrics.** Per-request time to first token, end-to-end latency, number of preemptions, plus system throughput and KV-cache utilization over time.

## Status

- [x] Workload generator, with GoogleTest coverage
- [x] Block manager API
- [x] Block manager implementation, with GoogleTest coverage
- [x] Scheduler: continuous batching, recompute preemption, pluggable admission and preemption policies
- [ ] Scheduler: swap preemption
- [ ] Cost model for prefill and decode steps, metrics and experiments

## Build and test

```bash
cmake -S . -B build
cmake --build build
ctest --test-dir build
```

Requires CMake ≥ 3.20 and a C++20 compiler. GoogleTest is fetched automatically.

## References

- Kwon et al., *Efficient Memory Management for Large Language Model Serving with PagedAttention*, SOSP 2023.
- Kim et al., *The Effect of Scheduling and Preemption on the Efficiency of LLM Inference Serving* (InferMax), arXiv:2411.07447.
