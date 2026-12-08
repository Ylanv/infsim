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

## Timing assumptions and metric definitions

### Step cost model (v1: roofline)

The scheduler has no clock. The simulator advances time by the duration of each step. A GPU overlaps memory traffic and compute, so the slower of the two sets the step time (the roofline model):

$$
t_{\text{step}} = c_{\text{overhead}} + \max\Big(\underbrace{c_0 + c_{\text{kv}} \cdot \text{context\_tokens}}_{\text{memory}},\;\; \underbrace{c_{\text{flop}} \cdot (\text{prefill\_tokens} + \text{decode\_tokens})}_{\text{compute}}\Big)
$$

| Term | Meaning | Derivation |
|---|---|---|
| $c_0$ | Reading all weights once per step. | weight bytes / effective bandwidth |
| $c_{\text{kv}}$ | Reading the KV cache of the decoding requests. | KV bytes per token / effective bandwidth |
| $c_{\text{flop}}$ | Compute per token processed, prefill **or decode**. | 2 × params FLOPs / effective FP16 FLOP/s |
| $c_{\text{overhead}}$ | Fixed cost per step: kernel launches, CPU scheduling. 0 for now; a calibration parameter. | measured (Step 7) |

- **Effective** bandwidth and FLOP/s are the peak values times `bandwidth_efficiency` and `compute_efficiency`. Both are 1.0 for the spec presets; Step 7 calibration fits these two factors (and the overhead) to measurements.
- `prefill_tokens` is the sum of the prefill lengths in the step. A recompute after preemption counts `prompt + generated` tokens.
- `decode_tokens` is the number of requests decoded in the step (one token each).
- `context_tokens` is the sum, over the requests decoded in the step, of the tokens whose KV the decode reads: `prompt + generated` (all earlier tokens, plus the one just appended). Prefills don't count here.
- KV bytes per token = 2 (K and V) × layers × KV heads × head dim × 2 bytes (FP16).
- The step time is computed in `double` microseconds and rounded once per step to whole microseconds, so the error is at most 0.5 µs per step. $c_0 \ge 1$ µs is required, so every step takes time and the clock strictly increases, even in a step where everything was preempted.

**Batching is nearly free only up to the ridge point.** A decode step costs about $c_0$ while $c_{\text{flop}} \cdot \text{tokens} < c_0$, i.e. up to $c_0 / c_{\text{flop}}$ tokens per step, which for FP16 weights equals peak FLOP/s ÷ bandwidth (the arithmetic-intensity ridge): **≈ 52 on the GTX 1660 preset, ≈ 153 on the A100 preset**. Beyond that the step is compute-bound and its time grows linearly with the batch (200 decodes on the GTX 1660 take ≈ 200 × 248 µs ≈ 50 ms, not 12.9 ms). Without this term, a model where large batches are free would favour whichever policy admits the most requests, which is exactly the comparison this project makes.

**Max, not sum.** Summing memory and compute (no overlap) is the conservative alternative; we use `max` because memory and compute overlap on a GPU and it is the model from the Step 1 notes. Step 7 measurements decide whether a correction is needed.

#### Presets

| | `gtx1660_1b` (default) | `a100_8b` |
|---|---|---|
| Model | Llama-3.2-1B: 1.24 B params, 16 layers, 8 KV heads, head dim 64 | Llama-3-8B: 8.03 B params, 32 layers, 8 KV heads, head dim 128 |
| GPU | GTX 1660: 6 GiB, 192 GB/s, ≈ 10 TFLOP/s FP16 (2 × FP32; to be checked) | A100-80GB SXM: 80 GiB, 2.039 TB/s, 312 TFLOP/s FP16 tensor |
| Weights (FP16) | 2.48 GB | 16.06 GB |
| KV per token | 32 KiB | 128 KiB |
| $c_0$ | 12.9 ms | 7.88 ms |
| $c_{\text{kv}}$ | 0.171 µs/token | 0.064 µs/token |
| $c_{\text{flop}}$ | 248 µs/token | 51.5 µs/token |
| Ridge point ($c_0 / c_{\text{flop}}$) | ≈ 52 tokens/step | ≈ 153 tokens/step |
| Status | **Spec values, to be replaced by measurements in Step 7.** This is the preset results are validated on. | **Spec-derived, not validated.** Used only to show that trends hold at datacenter scale. |

#### KV-cache capacity

$$
\text{num\_blocks} = \left\lfloor \frac{\text{memory} \times \text{gpu\_memory\_utilization} - \text{weights} - \text{activations}}{\text{block\_size} \times \text{KV bytes per token}} \right\rfloor
$$

With `gpu_memory_utilization = 0.9` and `block_size = 16`:

| | `gtx1660_1b` | `a100_8b` |
|---|---|---|
| Activation reserve (assumed, to be measured) | 0.5 GiB | 4 GiB |
| Memory left for KV | 2.59 GiB | 53.0 GiB |
| `num_blocks` | 5 304 (84 864 tokens) | 27 157 (434 512 tokens) |

#### Known limitations of v1

- **Prefill cost is linear in prompt length.** The quadratic attention term matters for long prompts (Vidur, §3–4). Adding it later means one more term, $c_{\text{attn}} \cdot \sum L^2$, and one more field in `StepPlan`; the `CostModel` interface already allows that.
- The spec presets assume peak bandwidth and FLOP/s (both efficiencies 1.0) and no per-step overhead. Real kernels reach less, so these step times are lower bounds until calibrated.
- Perfect overlap of memory and compute (`max`); real kernels overlap only partly, so the truth lies between `max` and the sum.
- No tensor parallelism; the KV reads of prefills (attention over their own prompt) are not counted.

### Metric definitions

All times are simulated microseconds.

**Per request:**

| Metric | Definition |
|---|---|
| Arrival | `arrival_time` from the workload. |
| First admission | Start of the request's first prefill step. Never overwritten by a recompute. |
| First token | End of the request's first prefill step. Never overwritten by a recompute. |
| Finish | End of the step in which it emitted EOS or reached `max_output_length`. |
| Preemptions | Number of times it was preempted. |
| TTFT | first token − arrival |
| E2E latency | finish − arrival |
| TPOT | (finish − first token) / (output − 1). Undefined for an output of 1 token, so those requests are left out of TPOT statistics. |
| Queueing time | first admission − arrival |
| Total waiting time | Sum of every waiting period: arrival → first admission, plus each preemption → readmission. This is the part that preemption policies change. |

**Per run:**

| Metric | Definition |
|---|---|
| Throughput | Output tokens generated per second (recomputed tokens don't count), and finished requests per second, over the window from the first arrival to the last finish. |
| Percentiles | p50, p95 and p99 by the nearest-rank method, for TTFT, E2E, TPOT, queueing and total waiting time. |
| KV utilization | Used blocks / total blocks, **weighted by step duration** over busy time (idle gaps, when nothing runs, are excluded and reported as an idle fraction). Measured while the step runs: after admission, before finished requests release their blocks. |
| Batch size | Requests in the step (prefills + decodes), weighted by step duration like utilization. |

- The whole-run window includes the warm-up (empty system) and the drain (queue emptying). Step 6 also measures steady-state throughput, excluding the first and last 10 % of requests, or shows that it makes no difference.
- The CSVs store times as integer microseconds and utilization as used/total block counts. They contain no formatted floats, so the same configuration always produces byte-identical files.

## Status

- [x] Workload generator, with GoogleTest coverage
- [x] Block manager API
- [x] Block manager implementation, with GoogleTest coverage
- [x] Scheduler: continuous batching, recompute preemption, pluggable admission and preemption policies
- [ ] Scheduler: swap preemption
- [x] Cost model: roofline (memory vs compute) with GTX 1660 and A100 presets
- [x] Simulator loop, per-request and per-step metrics, CSV output and summary
- [ ] Memory-aware admission policy (Step 5)
- [ ] Experiments and plots (Step 6): see [Experiments](#experiments)
- [ ] Calibration on the GTX 1660 (Step 7)

## Build and test

```bash
cmake -S . -B build
cmake --build build
ctest --test-dir build
```

Requires CMake ≥ 3.20 and a C++20 compiler. GoogleTest is fetched automatically.

## Run

```bash
./build/inf --preset gtx1660_1b --admission fcfs --requests 1000 --rate 2 --seed 42 --out results
```

- `--preset`: `gtx1660_1b` (default) or `a100_8b`.
- `--admission`: `fcfs` (default) or `skip-ahead`.
- `--rate`: mean arrivals per second (Poisson).
- `--num-blocks`: KV-cache size in 16-token blocks (default: derived from the preset, 5 304 for `gtx1660_1b`).

It writes `results/requests.csv` (one line per request) and `results/steps.csv` (one line per step), and prints a summary with the offered and achieved request rates. The same arguments always produce byte-identical CSVs.

**The defaults are a smoke test.** At 2 requests/s the KV cache is ≈ 2 % used and nothing is ever preempted, so every admission policy gives the same result. See [Experiments](#experiments) for settings that create memory pressure.

## Experiments

Admission policies only differ when memory is scarce. With the default `gtx1660_1b` configuration, there are two regimes, and runs from each answer different questions.

**Capacity.** Throughput plateaus at ≈ 1 240 output tokens/s, i.e. ≈ 8.3 requests/s with the default workload. Below that, the system keeps up with arrivals; above it, it is **overloaded**.

**With the default KV size (5 304 blocks), memory pressure only appears together with overload.** Up to 8 requests/s, KV utilization stays ≤ 23 % with no preemptions, and FCFS and skip-ahead are identical. From ≈ 9 requests/s, preemptions start, but the system is already past capacity.

**Overloaded runs measure the backlog.** When arrivals outpace service, the queue grows without bound, so latencies depend mostly on how many requests the run contains, not on the policy. Report overloaded runs separately, and say that they measure backlog growth. The summary's "offered load" line flags them: the achieved rate stays well below the offered one.

**To compare policies under memory pressure without overload, shrink the KV cache.** At 6 requests/s (below capacity), reducing `--num-blocks` from 5 304 to 1 000 makes memory the bottleneck while FCFS still keeps up with arrivals.

Step 6 therefore sweeps:
- the arrival rate **up to and around capacity** (e.g. 4–10 requests/s), and
- the KV capacity (`--num-blocks`) at a fixed rate below capacity,

with several seeds per point, and plots made in Python from the CSVs.

*First observation (one seed, uncalibrated cost model; not report material yet):* under memory pressure, skip-ahead preempts far more than FCFS (e.g. ≈ 2.4× at 10 requests/s, ≈ 20× at 6 requests/s with 1 000 blocks) and does worse on throughput and tail latency. It fills memory with requests whose outputs then grow, and recomputing the evicted ones wastes work. This motivates a memory-aware policy (Step 5), e.g. FCFS that keeps a reserve of free blocks.

## References

- Kwon et al., *Efficient Memory Management for Large Language Model Serving with PagedAttention*, SOSP 2023.
- Kim et al., *The Effect of Scheduling and Preemption on the Efficiency of LLM Inference Serving* (InferMax), arXiv:2411.07447.
