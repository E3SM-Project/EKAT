// Standalone reproducer for the HOMME "internal_diagnostics_level=1" CUDA crash.
//
// Mimics Homme::hash(tl, Real**** v, accum): a rank-4 MDRangePolicy parallel_reduce
// with a user-defined reducer (uint64 modular sum), a HOST-space result view type,
// and a singleton time-level slot. It is run many times, while checking that no host
// memory / FP state changes behind our back.
//
// Usage: repro [nelem=48] [niter=2000] [impl=md|flat|both] [nthreads_unused]
#include <Kokkos_Core.hpp>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>

using Real = double;
using HashType = std::uint64_t;

KOKKOS_INLINE_FUNCTION void hash (const HashType v, HashType& accum) {
  constexpr auto first_bit = 1ULL << 63;
  accum += ~first_bit & v;
  accum ^=  first_bit & v;
}
KOKKOS_INLINE_FUNCTION void hash (const double v_, HashType& accum) {
  HashType v;
  std::memcpy(&v, &v_, sizeof(HashType));
  hash(v, accum);
}

// Same as Homme::HashReducer (note: the template param is a *memory space*, default HostSpace)
template <typename MemSpace = Kokkos::HostSpace>
struct HashReducer {
  typedef HashReducer reducer;
  typedef HashType value_type;
  typedef Kokkos::View<value_type*, MemSpace, Kokkos::MemoryUnmanaged> result_view_type;

  KOKKOS_INLINE_FUNCTION HashReducer (value_type& value_) : value(value_) {}
  KOKKOS_INLINE_FUNCTION void join (value_type& dest, const value_type& src) const { hash(src, dest); }
  KOKKOS_INLINE_FUNCTION void init (value_type& val) const { val = 0; }
  KOKKOS_INLINE_FUNCTION value_type& reference () const { return value; }
  KOKKOS_INLINE_FUNCTION bool references_scalar () const { return true; }
  KOKKOS_INLINE_FUNCTION result_view_type view () const { return result_view_type(&value, 1); }
private:
  value_type& value;
};

using ExecSpace = Kokkos::DefaultExecutionSpace;
using View4 = Kokkos::View<Real****, ExecSpace>;

HashType hash_md (const int tl, const View4& v) {
  HashType accum;
  Kokkos::parallel_reduce(
    Kokkos::MDRangePolicy<ExecSpace, Kokkos::Rank<4>>(
      {0, tl, 0, 0},
      {v.extent_int(0), tl+1, v.extent_int(2), v.extent_int(3)}),
    KOKKOS_LAMBDA(int i0, int i1, int i2, int i3, HashType& a) {
      hash(v(i0,i1,i2,i3), a);
    }, HashReducer<>(accum));
  return accum;
}

HashType hash_flat (const int tl, const View4& v) {
  const int n0 = v.extent_int(0), n2 = v.extent_int(2), n3 = v.extent_int(3);
  HashType accum = 0;
  Kokkos::parallel_reduce(
    Kokkos::RangePolicy<ExecSpace>(0, n0*n2*n3),
    KOKKOS_LAMBDA(const int idx, HashType& a) {
      const int i3 = idx % n3; const int r = idx / n3;
      const int i2 = r % n2;   const int i0 = r / n2;
      hash(v(i0,tl,i2,i3), a);
    }, HashReducer<>(accum));
  return accum;
}

// Reference on host
template <typename HView>
HashType hash_ref (const int tl, const HView& h) {
  HashType a = 0;
  for (int i0=0; i0<(int)h.extent(0); ++i0)
    for (int i2=0; i2<(int)h.extent(2); ++i2)
      for (int i3=0; i3<(int)h.extent(3); ++i3)
        hash(h(i0,tl,i2,i3), a);
  return a;
}

// FP/int-conversion probe (NOT a calendar): E3SM's failing run ended up with
// int(fmod(time, secday)) == INT_MIN (what a NaN->int32 conversion gives on x86) for
// perfectly valid inputs. This repeats that same host computation between reductions,
// to see whether the host FP state or conversion ever misbehaves after a CUDA reduce.
static int fmod_to_int (volatile double time, volatile double secday) {
  volatile double m = std::fmod(time, secday);
  return static_cast<int>(m);
}

int main (int argc, char** argv) {
  Kokkos::initialize(argc, argv);
  int rc = 0;
  {
    const int nelem = argc>1 ? std::atoi(argv[1]) : 48;
    const int niter = argc>2 ? std::atoi(argv[2]) : 2000;
    const std::string impl = argc>3 ? argv[3] : "both";
    const int ntl = 3, np = 4, tl = 1;

    View4 v("v", nelem, ntl, np, np);
    auto h = Kokkos::create_mirror_view(v);
    for (int i0=0;i0<nelem;++i0) for (int i1=0;i1<ntl;++i1)
      for (int i2=0;i2<np;++i2) for (int i3=0;i3<np;++i3)
        h(i0,i1,i2,i3) = 1e5 + 0.001*(i0*1.7 + i1*13.3 + i2*0.37 + i3*0.071);
    Kokkos::deep_copy(v, h);
    Kokkos::fence();
    const HashType ref = hash_ref(tl, h);

    // Host canaries: a heap array, a heap double, stack values, and FP-state probes
    std::vector<double> canary(1<<16, 31543200.0);
    double* hc = new double(31543200.0);
    volatile double stack_time = 31543200.0, stack_secday = 86400.0;
    // Also a few allocations made via Kokkos on the host, as CICE-like "module" data
    Kokkos::View<double*,Kokkos::HostSpace> hostv("hostv", 1024);
    Kokkos::deep_copy(hostv, 31543200.0);

    long nbad_hash = 0, nbad_canary = 0, nbad_sec = 0;
    auto check = [&](int it, const char* name, HashType got) {
      bool ok = true;
      if (got != ref) { ++nbad_hash; ok = false;
        std::printf("BAD HASH it=%d impl=%s got=%llx ref=%llx\n", it, name,
                    (unsigned long long)got, (unsigned long long)ref); }
      for (size_t k=0;k<canary.size();++k) if (canary[k] != 31543200.0) {
        ++nbad_canary; ok = false;
        std::printf("BAD CANARY it=%d impl=%s idx=%zu val=%a\n", it, name, k, canary[k]); break; }
      if (*hc != 31543200.0) { ++nbad_canary; ok = false;
        std::printf("BAD HEAPDOUBLE it=%d impl=%s val=%a\n", it, name, *hc); }
      for (int k=0;k<1024;++k) if (hostv(k) != 31543200.0) { ++nbad_canary; ok = false;
        std::printf("BAD HOSTVIEW it=%d impl=%s idx=%d val=%a\n", it, name, k, hostv(k)); break; }
      if (stack_time != 31543200.0 || stack_secday != 86400.0) { ++nbad_canary; ok = false;
        std::printf("BAD STACK it=%d impl=%s\n", it, name); }
      int sec = fmod_to_int(stack_time + 3600.0*(it%5), stack_secday);
      int expect = (int)std::fmod(31543200.0 + 3600.0*(it%5), 86400.0);
      if (sec != expect) { ++nbad_sec; ok = false;
        std::printf("BAD SEC it=%d impl=%s sec=%d expected=%d\n", it, name, sec, expect); }
      return ok;
    };

    std::printf("repro: nelem=%d niter=%d impl=%s ref=%llx\n", nelem, niter, impl.c_str(),
                (unsigned long long)ref);
    for (int it=0; it<niter; ++it) {
      if (impl=="md"   || impl=="both") check(it, "md",   hash_md(tl, v));
      if (impl=="flat" || impl=="both") check(it, "flat", hash_flat(tl, v));
      // a second, differently-shaped reduction (like the other hashes) in between
    }
    Kokkos::fence();
    std::printf("SUMMARY bad_hash=%ld bad_canary=%ld bad_sec=%ld\n", nbad_hash, nbad_canary, nbad_sec);
    rc = (nbad_hash || nbad_canary || nbad_sec) ? 1 : 0;
    delete hc;
  }
  Kokkos::finalize();
  return rc;
}
