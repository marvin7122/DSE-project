# DSE WS26  developer journal

2026-12-09
Started to copy the paper "Simple, Efficient, and Robust Hash Tables for Join Processing", but decided I need to read 
up on how hash tables work in general first.

I think I will write a research report to report on my research.
This will be more of a living document (I dont think we need to submit one, so its just for me one place to collect the necessary background etc on the project.)

Preliminary outline:
1) Paper review / topic and necessary background to understand it (for example hash joins)
2) Background on datastructure engineering
- cache hierarchy
- cpu caches (also wrt memory access latency)
- CPU instruction level parallelism
  - instruction pipelining
  - out of order execution
  - speculative execution
- how does one optimize applications for modern cpus?
  - improve cache locality
  - reduce # of branch misses
  - use weak memory ordering if possible
- profiling
  - instrumentation
  - hardware event counters
  - statistical profiling
  - perf
  - flame graphs
  - program simulation
3) system architecture
4) and then I guess how I went about it?


