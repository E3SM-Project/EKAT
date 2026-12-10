# Compiler flags for GNU compilers (and compilers with GNU-like flags, e.g., nvcc_wrapper/hipcc hosts).
# NOTE: these are the flags used by EKAT's CI (the ghci machines). They are NOT needed to build EKAT,
#       and they are not meant as a recommendation for other projects.
# This file only handles compiler stuff: no backend/arch/MPI settings.
# NOTE: these are cache variables set WITHOUT FORCE, so a machine file that wants different values
#       for some of them must set them BEFORE including this file.

set (CMAKE_CXX_FLAGS "-Wall" CACHE STRING "")

# NOTE: do not use -Og: the FPE tests (tests/core/debug_tools_tests.cpp) fail with it.
set (CMAKE_CXX_FLAGS_DEBUG "-g -O0" CACHE STRING "")

# Release builds (keep -DNDEBUG explicit: overriding the CMake default would otherwise drop it)
set (CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG" CACHE STRING "")
