// E098 part 2a, measurement tool only: advises huge pages for every anonymous mapping of at least 2 MiB, so that also the
// bundled jemalloc of DuckDB, which is built without its `thp` option, uses them. Loaded with LD_PRELOAD.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <sys/mman.h>
typedef void *(*mmap_function)(void *, size_t, int, int, int, off_t);
void *mmap(void *address, size_t length, int protection, int flags, int descriptor, off_t offset) {
  static mmap_function real_mmap;
  if (!real_mmap) real_mmap = (mmap_function)dlsym(RTLD_NEXT, "mmap");
  void *mapping = real_mmap(address, length, protection, flags, descriptor, offset);
  if (mapping != MAP_FAILED && (flags & MAP_ANONYMOUS) && length >= (2u << 20)) madvise(mapping, length, MADV_HUGEPAGE);
  return mapping;
}
