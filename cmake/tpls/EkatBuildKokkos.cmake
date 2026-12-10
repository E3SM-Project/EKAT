# Build Kokkos from the submodule, unless already built in this CMake project
if (NOT TARGET Kokkos::kokkos)
  message (STATUS "No Kokkos target already defined. Building locally from submodule")
  set (Kokkos_SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}/../../extern/kokkos)
  set (Kokkos_BINARY_DIR ${CMAKE_BINARY_DIR}/externals/kokkos)

  message (STATUS "  Kokkos_SOURCE_DIR: ${Kokkos_SOURCE_DIR}")
  message (STATUS "  Kokkos_BINARY_DIR: ${Kokkos_BINARY_DIR}")

  add_subdirectory(${Kokkos_SOURCE_DIR} ${Kokkos_BINARY_DIR})

  # In debug CUDA builds, turn off fused multiply-add, so that device results stay BFB with host.
  # NOTE: nvcc flags can't go in CMAKE_CXX_FLAGS (the host compiler may be used for some targets),
  #       so we add it to the kokkos target, to propagate it to all targets linking to kokkos.
  include (EkatUtils)
  IsDebugBuild (EKAT_BUILD_KOKKOS_IS_DEBUG)
  if (Kokkos_ENABLE_CUDA AND EKAT_BUILD_KOKKOS_IS_DEBUG)
    if (Kokkos_ENABLE_COMPILE_AS_CMAKE_LANGUAGE)
      target_compile_options (kokkoscore PUBLIC "$<$<COMPILE_LANGUAGE:CUDA>:--fmad=false>")
    else ()
      target_compile_options (kokkoscore PUBLIC "$<$<COMPILE_LANGUAGE:CXX>:--fmad=false>")
    endif ()
  endif ()

  if (EKAT_DISABLE_TPL_WARNINGS)
    EkatDisableAllWarning(kokkoscore)
    EkatDisableAllWarning(kokkoscontainers)
  endif ()
else ()
  get_target_property(PREV_Kokkos_SOURCE_DIR Kokkos::kokkos SOURCE_DIR)
  message (STATUS "Kokkos target already added in ${PREV_Kokkos_SOURCE_DIR}")
endif()
