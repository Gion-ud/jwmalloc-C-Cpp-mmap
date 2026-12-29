#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#include <jw/types.h>
#include <jw/interface.h>
#include <jwobj/objbase.h>

#ifndef __cplusplus
#endif

typedef struct _jw_malloc_iface_t jw_malloc_iface_t;

#if _JWMALLOC_DYNBUILD == 1
#define JWMALLOC_EXPORT JW_EXPORT
#else
#define JWMALLOC_EXPORT
#endif

JWMALLOC_EXPORT jw_malloc_iface_t *
    jw_malloc_create(jw_size_t mem_size) JW_NOEXCEPT;

JWMALLOC_EXPORT void jw_malloc_destroy(jw_malloc_iface_t *mahndl);

JW_DECL_INTERFACE(_jw_malloc_iface_t) {
    JW_IFACE_DTOR(_jw_malloc_iface_t);
    JW_IFACE_METHOD(_reset, int);
    JW_IFACE_METHOD(alloc, void *, jw_size_t size);
    JW_IFACE_METHOD(dealloc, void, void *ptr, jw_size_t size);
    JW_IFACE_METHOD(alloc_unlocked, void *, jw_size_t size);
    JW_IFACE_METHOD(dealloc_unlocked, void, void *ptr, jw_size_t size);
    JW_IFACE_METHOD(lock, int);
    JW_IFACE_METHOD(unlock, int);
};

typedef union {
    uintptr_t   _m1;
    long double _m2;
} _jw_malloc_align_t;

#define JWMALLOC_ALIGN __alignof__(_jw_malloc_align_t)

typedef struct _jw_malloc_chunk _jw_malloc_chunk;
struct _jw_malloc_chunk {
    jw_size_t           mc_prev_chunk_size;
    jw_size_t           mc_size;
    _jw_malloc_chunk   *mc_prev_free_chunk_p;
    _jw_malloc_chunk   *mc_next_free_chunk_p;
//  int                 mc_is_free;
} __attribute__((aligned(JWMALLOC_ALIGN)));

/*
struct _jw_malloc_chunk_v1 {
    _jw_malloc_chunk   *mc_prev_phys_chunk_p;
    _jw_malloc_chunk   *mc_next_free_chunk_p;
    jw_size_t           mc_size;
    int                 mc_is_free;
} __attribute__((aligned(JWMALLOC_ALIGN)));
*/

JWMALLOC_EXPORT void *_jw_malloc_heap_start(const jw_malloc_iface_t *mahndl) JW_NOEXCEPT;
JWMALLOC_EXPORT void *_jw_malloc_heap_end(const jw_malloc_iface_t *mahndl) JW_NOEXCEPT;
JWMALLOC_EXPORT _jw_malloc_chunk *_jw_malloc_free_head_chunk(const jw_malloc_iface_t *mahndl) JW_NOEXCEPT;

#ifdef __cplusplus
}
#endif