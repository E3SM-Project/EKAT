cmake_minimum_required(VERSION 3.18)
project(mdrange_hash_repro CXX)

# Needs an installed Kokkos (pass -DKokkos_ROOT=<install>, or CMAKE_PREFIX_PATH).
# For CUDA, use the nvcc_wrapper from that install (or a CUDA-aware compiler) as CMAKE_CXX_COMPILER.
find_package(Kokkos REQUIRED)

add_executable(repro main.cpp)
target_link_libraries(repro Kokkos::kokkos)
