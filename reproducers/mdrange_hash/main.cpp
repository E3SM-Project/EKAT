// Standalone reproducer for the HOMME "internal_diagnostics_level=1" CUDA crash.
//
// Mimics Homme::hash(tl, Real**** v, accum): a rank-4 MDRangePolicy parallel_reduce
// with a user-defined reducer (uint64 modular sum), a HOST-space result view type,
// and a singleton time-level slot. It is run many times, while checking that no host
// memory / FP state changes behind our back.
//
// Usage: repro [nelem=48] [niter=2000] [impl=md|md_tile|md3|flat|all] [mpi=0|1]
//   md       : rank-4 MDRangePolicy, default tiles (what HOMME does)
//   md_tile  : same, explicit tiles {16,1,2,4} (no padding of the singleton dim)
//   md3      : rank-3 MDRangePolicy with the time level fixed in the lambda
//   flat     : flat RangePolicy (the workaround)
//   mpi=1    : after each reduction, MPI_Allreduce the hash like Homme's InternalDiagnostics.cpp
//              (user-defined MPI_Op created on every call and never freed, MPI_LONG_LONG_INT,
//               uninitialized receive buffer: all deliberately kept as in HOMME)
#include <Kokkos_Core.hpp>
#include <mpi.h>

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

HashType hash_md_tile (const int tl, const View4& v) {
  HashType accum;
  Kokkos::parallel_reduce(
    Kokkos::MDRangePolicy<ExecSpace, Kokkos::Rank<4>>(
      {0, tl, 0, 0},
      {v.extent_int(0), tl+1, v.extent_int(2), v.extent_int(3)},
      {16, 1, 2, 4}),
    KOKKOS_LAMBDA(int i0, int i1, int i2, int i3, HashType& a) {
      hash(v(i0,i1,i2,i3), a);
    }, HashReducer<>(accum));
  return accum;
}

HashType hash_md3 (const int tl, const View4& v) {
  HashType accum;
  Kokkos::parallel_reduce(
    Kokkos::MDRangePolicy<ExecSpace, Kokkos::Rank<3>>(
      {0, 0, 0},
      {v.extent_int(0), v.extent_int(2), v.extent_int(3)}),
    KOKKOS_LAMBDA(int i0, int i2, int i3, HashType& a) {
      hash(v(i0,tl,i2,i3), a);
    }, HashReducer<>(accum));
  return accum;
}

// ---- MPI part: same as Homme's InternalDiagnostics.cpp ----
static void reduce_hash (void* invec, void* inoutvec, int* len, MPI_Datatype*) {
  const int n = *len;
  const auto* s = reinterpret_cast<const HashType*>(invec);
  auto* d = reinterpret_cast<HashType*>(inoutvec);
  for (int i = 0; i < n; ++i) hash(s[i], d[i]);
}
static int all_reduce_HashType (MPI_Comm comm, const HashType* sendbuf, HashType* rcvbuf, int count) {
  static_assert(sizeof(long long int) == sizeof(HashType), "size");
  MPI_Op op;
  MPI_Op_create(reduce_hash, true, &op);
  return MPI_Allreduce(sendbuf, rcvbuf, count, MPI_LONG_LONG_INT, op, comm);
  MPI_Op_free(&op); // unreachable, as in Homme: the op is leaked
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
  MPI_Init(&argc, &argv);
  Kokkos::initialize(argc, argv);
  int rank = 0, nranks = 1;
  MPI_Comm_rank(MPI_COMM_WORLD, &rank);
  MPI_Comm_size(MPI_COMM_WORLD, &nranks);
  int rc = 0;
  {
    const int nelem = argc>1 ? std::atoi(argv[1]) : 48;
    const int niter = argc>2 ? std::atoi(argv[2]) : 2000;
    const std::string impl = argc>3 ? argv[3] : "all";
    const int use_mpi = argc>4 ? std::atoi(argv[4]) : 0;
    const int ntl = 3, np = 4, tl = 1;

    View4 v("v", nelem, ntl, np, np);
    auto h = Kokkos::create_mirror_view(v);
    for (int i0=0;i0<nelem;++i0) for (int i1=0;i1<ntl;++i1)
      for (int i2=0;i2<np;++i2) for (int i3=0;i3<np;++i3)
        h(i0,i1,i2,i3) = 1e5 + 0.001*(i0*1.7 + i1*13.3 + i2*0.37 + i3*0.071);
    Kokkos::deep_copy(v, h);
    Kokkos::fence();
    const HashType ref = hash_ref(tl, h);
    HashType refs[3] = {hash_ref(0,h), hash_ref(1,h), hash_ref(2,h)};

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

    if (rank==0)
      std::printf("repro: nelem=%d niter=%d impl=%s mpi=%d nranks=%d ref=%llx\n", nelem, niter,
                  impl.c_str(), use_mpi, nranks, (unsigned long long)ref);

    struct Impl { const char* name; HashType (*f)(const int, const View4&); };
    const Impl all[] = {{"md",hash_md},{"md_tile",hash_md_tile},{"md3",hash_md3},{"flat",hash_flat}};

    for (int it=0; it<niter; ++it) {
      for (const auto& im : all) {
        if (impl!="all" && impl!=im.name) continue;
        if (!use_mpi) { check(it, im.name, im.f(tl, v)); continue; }
        // Like Homme::print_global_state_hash: 5 hashes, then a user-op allreduce
        // into an UNinitialized buffer
        const int tls[5] = {0,1,2,1,2};
        HashType accum[5];
        for (int k=0;k<5;++k) accum[k] = im.f(tls[k], v);
        HashType gaccum[5];
        all_reduce_HashType(MPI_COMM_WORLD, accum, gaccum, 5);
        bool ok = check(it, im.name, accum[1]);
        for (int k=0;k<5;++k) {
          const HashType expect = refs[tls[k]] * (HashType)nranks;
          if (gaccum[k] != expect) { ++nbad_hash; ok = false;
            std::printf("[r%d] BAD GHASH it=%d impl=%s k=%d got=%llx expect=%llx\n", rank, it, im.name, k,
                        (unsigned long long)gaccum[k], (unsigned long long)expect); }
        }
        if (rank==0 && (it%500==0)) { // mimic Homme's fprintf(stderr, ...) on root
          std::fprintf(stderr, "hxxhash> %14d %1d %16llx (%s)\n", it, 0, (unsigned long long)gaccum[0], im.name);
        }
      }
    }
    Kokkos::fence();
    std::printf("[r%d] SUMMARY bad_hash=%ld bad_canary=%ld bad_sec=%ld\n", rank, nbad_hash, nbad_canary, nbad_sec);
    rc = (nbad_hash || nbad_canary || nbad_sec) ? 1 : 0;
    delete hc;
  }
  Kokkos::finalize();
  MPI_Finalize();
  return rc;
}
