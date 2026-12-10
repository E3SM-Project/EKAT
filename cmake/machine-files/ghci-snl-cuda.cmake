# Common settings for our ghci images
include(${CMAKE_CURRENT_LIST_DIR}/ghci-snl.cmake)

# Compiler flags
# NOTE: CMAKE_CXX_COMPILER is the host compiler, and Kokkos only swaps it with nvcc_wrapper for
#       the targets that link to Kokkos. So we cannot set CMAKE_CXX_FLAGS* to anything that the host
#       compiler does not understand (e.g., nvcc flags like --fmad=false), or TPLs would fail to build.
#       (EkatBuildKokkos adds --fmad=false to the kokkos target in debug builds.)
include(${CMAKE_CURRENT_LIST_DIR}/compilers/gnu.cmake)

# Enable CUDA in kokkos
include (${CMAKE_CURRENT_LIST_DIR}/kokkos/cuda.cmake)

# Currently, we have 2 GPUs/node on Blake, and we run a SINGLE build per node, so we can fit 2 ranks there
set(EKAT_TEST_MAX_RANKS 2 CACHE STRING "Upper limit on ranks for mpi tests")
