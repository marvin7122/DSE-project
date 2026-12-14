Some brainstorming.

Major deliverables
- Slides for presentation 1 (due 15.10.2026)
- project report (due 25.02.2027)
- github repository containing code & simulations (due 25.02.2027)
- slides for presentation (25.02.2027)

Report outline:
1. Introduction
  - Goal
  - The paper
  - What this project does
2. Background
    - ChainedHash joins
    - Hash tables: open addressing, chaining
    - Modern cpus:
      - Cache hierarchy
      - Cpu caches
      - CPU instruction level parallelism
      - Instruction pipelining
      - Out of order execution
      - Speculative execution
      - How does one optimize applications for modern CPUS?
          - Improving cache locality
          - Reducing the # of branch misses
          - Use weak memory ordering if possible
  - Instrumentation
    - Hardware event counters
    - Statistical profiling
  - Perf
    - Flame graphs
    -Program simulation
3. Measurement methodology
  - Timing and hardware counters
  - Profiling
  - Perf 
  - Flamegraphs
  - Cachegrind
4. Validating the setup
  - Machines used
5. The unchained hash table
  - Layout
  - Hashing
  - Bloom tags
  - Probe
  - Parallel build
6. Review of competitors
  - Chained
  - Chained with partitioning
  - Robin hood hashing
7. Reproduction results
  - Optimization
  - Techniques from the literature
  - Profiling results
  -Optimizations and their effects
8. Conclusion

How to even write such a report?
