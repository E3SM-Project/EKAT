cmake_minimum_required(VERSION 3.18)
project(mdrange_hash_repro CXX)

# Kokkos source dir (e.g. EKAT's extern/kokkos). The CUDA arch etc. are passed on the cmake line.
set(KOKKOS_SRC "" CACHE PATH "Path to the Kokkos source tree")
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_subdirectory(${KOKKOS_SRC} kokkos)

add_executable(repro main.cpp)
target_link_libraries(repro Kokkos::kokkos)
