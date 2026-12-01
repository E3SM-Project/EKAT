# MDRange hash-reduce reproducer

Standalone (Kokkos-only) reproducer for a CUDA failure seen in E3SM/HOMME when
`internal_diagnostics_level=1` (HOMME hashes the state with a rank-4
`MDRangePolicy` `parallel_reduce`, using a uint64 modular-sum reducer with a
`HostSpace` result view). It repeatedly runs that reduction (and a flat
`RangePolicy` equivalent), compares against a host reference, and watches
host-side canaries and FP behavior for unexpected changes.

Build (needs an installed Kokkos):

    cmake -S . -B build -DKokkos_ROOT=<kokkos-install> -DCMAKE_CXX_COMPILER=<kokkos-install>/bin/nvcc_wrapper
    cmake --build build
    mpirun -n 2 ./build/repro [nelem=48] [niter=2000] [impl=md|md_tile|md3|flat|all] [mpi=0|1]

Exit code is nonzero if any hash mismatch or canary/FP change is detected.
