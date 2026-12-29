#include <jwmem/malloc.h>

#include <jw/align.h>
#include <sys/mman.h>
#include <errno.h>
#include <stdbool.h>
#include <jw/panic.h>
#include <pthread.h>

#include <jwobj/typereg.h>

JW_REG_STATIC_TYPEID(jw_malloc_iface_t)

static jwcxx_typereg_iface_t *g_regp = nullptr;

__attribute__((constructor)) void _jw_malloc_reg_type() {
    g_regp = jwcxx_get_global_registry();
    g_regp->vtbl_p->add_type(g_regp, "jw_malloc_iface_t", jw_typeid_of(jw_malloc_iface_t), 0);
}

struct _jw_malloc_impl {
    jw_malloc_iface_t   ma_base;
    jw_byte            *ma_heap_start_p;
//  jw_byte            *ma_heap_frontier_p;
    jw_byte            *ma_heap_end_p;
    _jw_malloc_chunk   *ma_free_head_chunk_p;
//  _jw_malloc_chunk   *ma_free_tail_chunk_p;
    pthread_mutex_t     ma_mutex;
    jw_size_t           _ma_mmap_size;
};

static void _jw_malloc_cleanup(void *_this) JW_NOEXCEPT;
static void _jw_malloc_destroy(void *_this) JW_NOEXCEPT;
static int _jw_malloc_reset(void *_this) JW_NOEXCEPT;
static void *_jw_malloc_alloc(void *_this, jw_size_t size) JW_NOEXCEPT;
static void *_jw_malloc_alloc_unlocked(void *_this, jw_size_t size) JW_NOEXCEPT;
static void _jw_malloc_dealloc_unlocked(void *_this, void *ptr, jw_size_t size) JW_NOEXCEPT;
static void _jw_malloc_dealloc(void *_this, void *ptr, jw_size_t size) JW_NOEXCEPT;
static int _jw_malloc_lock(void *_this) JW_NOEXCEPT;
static int _jw_malloc_unlock(void *_this) JW_NOEXCEPT;

LIBJWCXX_INTERFACE_DECL_FULL_VTBL(_jw_malloc_iface_t)

static LIBJWCXX_INTERFACE_VTBL_FULL(_jw_malloc_iface_t) _g_alloc_vtbl = {
    ._off_to_top    = 0L,
    ._rtti_p        = nullptr,
    ._base          = {
        ._cleanup           = &_jw_malloc_cleanup,
        ._destroy           = &_jw_malloc_destroy,
        ._reset             = &_jw_malloc_reset,
        .alloc              = &_jw_malloc_alloc,
        .dealloc            = &_jw_malloc_dealloc,
        .alloc_unlocked     = &_jw_malloc_alloc_unlocked,
        .dealloc_unlocked   = &_jw_malloc_dealloc_unlocked,
        .lock               = &_jw_malloc_lock,
        .unlock             = &_jw_malloc_unlock,
    }
};

#define _jw_malloc_get_prev_chunk(chunk_p) \
    (_jw_malloc_chunk*)((char*)(chunk_p) - (chunk_p)->mc_prev_chunk_size)

#define _jw_malloc_get_next_chunk(chunk_p) \
    (_jw_malloc_chunk*)((char*)(chunk_p) + (chunk_p)->mc_size)

#define _jw_malloc_is_chunk_inuse(chunk_p) \
    ((void*)(chunk_p)->mc_next_free_chunk_p == (void*)-1)

#define _jw_malloc_mark_chunk_allocated(chunk_p) \
    ((chunk_p)->mc_next_free_chunk_p = (_jw_malloc_chunk*)-1)

#define JWMALLOC_PAGE_SIZE 4096UL

#define _jw_malloc_align_up(size) jw_align_off(size, JWMALLOC_ALIGN)
#define _jw_malloc_align_up_pgsz(size) jw_align_off(size, JWMALLOC_PAGE_SIZE)


JWMALLOC_EXPORT jw_malloc_iface_t *
jw_malloc_create(jw_size_t mem_size) JW_NOEXCEPT {
    mem_size = _jw_malloc_align_up(mem_size);
    jw_size_t _mahdr_size = _jw_malloc_align_up(sizeof(struct _jw_malloc_impl));
    jw_size_t _map_size = _jw_malloc_align_up_pgsz(mem_size + _mahdr_size);

    void *_mem = mmap(
        nullptr,
        _map_size,
        PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS,
        -1,
        0L
    );
    if (_mem == MAP_FAILED) return nullptr;

    auto _alloc_p = (struct _jw_malloc_impl*)_mem;

    int _err = pthread_mutex_init(&_alloc_p->ma_mutex, nullptr);
    if (_err) {
        errno = _err;
        munmap(_mem, _map_size);
        return nullptr;
    }

    jw_byte *_heap_start_p = (jw_byte*)_mem + _mahdr_size;
    auto _chunk_p = (_jw_malloc_chunk *)_heap_start_p;

    _alloc_p->ma_base.vtbl_p        = &_g_alloc_vtbl._base;
    _g_alloc_vtbl._rtti_p           = g_regp->vtbl_p->lookup(g_regp, jw_typeid_of(jw_malloc_iface_t));

    _alloc_p->ma_heap_start_p       = _heap_start_p;
//  _alloc_p->ma_heap_frontier_p    = _heap_start_p;
    _alloc_p->ma_heap_end_p         = _heap_start_p + mem_size;
    _alloc_p->ma_free_head_chunk_p  = _chunk_p;
//  _alloc_p->ma_free_tail_chunk_p  = nullptr;
    _alloc_p->_ma_mmap_size         = _map_size;

    _chunk_p->mc_prev_chunk_size    = 0UL;
    _chunk_p->mc_size               = mem_size;
    _chunk_p->mc_prev_free_chunk_p  = nullptr;
    _chunk_p->mc_next_free_chunk_p  = nullptr;
//  _chunk_p->mc_is_free            = true;

    return (jw_malloc_iface_t*)_alloc_p;
}


JWMALLOC_EXPORT void jw_malloc_destroy(jw_malloc_iface_t *mahndl) JW_NOEXCEPT {
    if (mahndl) mahndl->vtbl_p->_destroy(mahndl);   
}

#include <jw/logger.h>

JWMALLOC_EXPORT void *_jw_malloc_heap_start(const jw_malloc_iface_t *mahndl) JW_NOEXCEPT {
    if (!mahndl) return nullptr;
    auto _alloc_p = (struct _jw_malloc_impl*)mahndl;
    return _alloc_p->ma_heap_start_p;
}
JWMALLOC_EXPORT void *_jw_malloc_heap_end(const jw_malloc_iface_t *mahndl) JW_NOEXCEPT {
    if (!mahndl) return nullptr;
    auto _alloc_p = (struct _jw_malloc_impl*)mahndl;
    return _alloc_p->ma_heap_end_p;
}
JWMALLOC_EXPORT _jw_malloc_chunk *_jw_malloc_free_head_chunk(const jw_malloc_iface_t *mahndl) JW_NOEXCEPT {
    if (!mahndl) return nullptr;
    auto _alloc_p = (struct _jw_malloc_impl*)mahndl;
    return _alloc_p->ma_free_head_chunk_p;
}


static void _jw_malloc_cleanup(void *_this) JW_NOEXCEPT {
    jw_logger_logfmt("jw_malloc_iface_t::~jw_malloc_iface_t()");
    (void)_this;
}
static void _jw_malloc_destroy(void *_this) JW_NOEXCEPT {
    jw_logger_logfmt("jw_malloc_iface_t::operator delete(void *)");
    if (!_this) {
        errno = EINVAL;
        return;
    }
    ((jw_malloc_iface_t*)_this)->vtbl_p->_cleanup(_this);
    auto _alloc_p = (struct _jw_malloc_impl*)_this;
    
    int _err = pthread_mutex_destroy(&_alloc_p->ma_mutex);
    if (_err) {
        errno = _err;
        return;
    }

    munmap(_alloc_p, _alloc_p->_ma_mmap_size);
}

static int _jw_malloc_reset(void *_this) JW_NOEXCEPT {
    if (!_this) {
        errno = EINVAL;
        return -1;
    }
    auto _alloc_p = (struct _jw_malloc_impl*)_this;
    
    int err = pthread_mutex_lock(&_alloc_p->ma_mutex);
    if (err) {
        errno = err;
        return -1;
    }

    auto _chunk_p = (_jw_malloc_chunk *)_alloc_p->ma_heap_start_p;
    _chunk_p->mc_prev_chunk_size    = 0UL;
    _chunk_p->mc_size               = _alloc_p->ma_heap_end_p - _alloc_p->ma_heap_start_p;
    _chunk_p->mc_prev_free_chunk_p  = nullptr;
    _chunk_p->mc_next_free_chunk_p  = nullptr;
//  _chunk_p->mc_is_free            = true;

    _alloc_p->ma_free_head_chunk_p  = _chunk_p;
//  _alloc_p->ma_free_tail_chunk_p  = _chunk_p;
//  _alloc_p->ma_heap_frontier_p    = _alloc_p->ma_heap_start_p;

    err = pthread_mutex_unlock(&_alloc_p->ma_mutex);
    if (err) {
        errno = err;
        return -1;
    }

    return 0;
}

#define _JWMALLOC_MIN_CHUNK_SIZE _jw_malloc_align_up(sizeof(_jw_malloc_chunk) + 32u)
//#define _JWMALLOC_MIN_CHUNK_SIZE sizeof(_jw_malloc_chunk)

static void _jw_malloc_freelist_push(
    struct _jw_malloc_impl *alloc_p,
    _jw_malloc_chunk       *chunk_p
) JW_NOEXCEPT {
    JW_PANIC_IF(!alloc_p || !chunk_p);
//  JW_PANIC_IF(!alloc_p->ma_free_head_chunk_p);
    chunk_p->mc_prev_free_chunk_p = nullptr;
    chunk_p->mc_next_free_chunk_p = alloc_p->ma_free_head_chunk_p;

    if (alloc_p->ma_free_head_chunk_p)
        alloc_p->ma_free_head_chunk_p->mc_prev_free_chunk_p = chunk_p;

    alloc_p->ma_free_head_chunk_p = chunk_p;
}

static void _jw_malloc_freelist_unlink(
    struct _jw_malloc_impl *alloc_p,
    _jw_malloc_chunk       *chunk_p
) JW_NOEXCEPT {
    JW_PANIC_IF(!alloc_p || !chunk_p);
//  JW_PANIC_IF(!chunk_p->mc_prev_free_chunk_p && !chunk_p->mc_next_free_chunk_p);

    if (chunk_p->mc_prev_free_chunk_p) {
        chunk_p->mc_prev_free_chunk_p->mc_next_free_chunk_p = chunk_p->mc_next_free_chunk_p;
    } else {
        alloc_p->ma_free_head_chunk_p = chunk_p->mc_next_free_chunk_p;
    }

    if (chunk_p->mc_next_free_chunk_p) {
        chunk_p->mc_next_free_chunk_p->mc_prev_free_chunk_p = chunk_p->mc_prev_free_chunk_p;
    }

    chunk_p->mc_prev_free_chunk_p = nullptr;
    chunk_p->mc_next_free_chunk_p = nullptr;
}

static _jw_malloc_chunk *_jw_malloc_split_chunk(
    _jw_malloc_chunk   *chunk_p,
    size_t              new_chunk_size,
    _jw_malloc_chunk  **out_next_chunk_pp
) JW_NOEXCEPT {
    JW_PANIC_IF(!chunk_p);
    JW_PANIC_IF(new_chunk_size < _JWMALLOC_MIN_CHUNK_SIZE);
    JW_PANIC_IF(_jw_malloc_align_up(new_chunk_size) != new_chunk_size);

    auto _next_chunk_p = (_jw_malloc_chunk *)((char*)chunk_p + new_chunk_size);
    size_t _next_chunk_size = chunk_p->mc_size - new_chunk_size;
    if (_next_chunk_size < _JWMALLOC_MIN_CHUNK_SIZE) return chunk_p;

    _next_chunk_p->mc_prev_chunk_size   = new_chunk_size;
    _next_chunk_p->mc_size              = _next_chunk_size;
    _next_chunk_p->mc_prev_free_chunk_p = nullptr;
    _next_chunk_p->mc_next_free_chunk_p = nullptr;

    chunk_p->mc_size    = new_chunk_size;

    if (out_next_chunk_pp) *out_next_chunk_pp = _next_chunk_p;
    return chunk_p;
}

static void *_jw_malloc_alloc_unlocked(void *_this, jw_size_t size) JW_NOEXCEPT {
    if (!_this) {
        errno = EINVAL;
        return nullptr;
    }

    auto _alloc_p = (struct _jw_malloc_impl*)_this;

    jw_size_t _chunk_size = _jw_malloc_align_up(sizeof(_jw_malloc_chunk) + size);
    if (_chunk_size < _JWMALLOC_MIN_CHUNK_SIZE) _chunk_size = _JWMALLOC_MIN_CHUNK_SIZE;

    auto _chunk_p = _alloc_p->ma_free_head_chunk_p;
    void *ptr = nullptr;

    while (_chunk_p) {
        if (_chunk_p->mc_size >= _chunk_size) {
            _jw_malloc_freelist_unlink(_alloc_p, _chunk_p);

            jw_size_t _next_chunk_size = _chunk_p->mc_size - _chunk_size;
            if (_next_chunk_size >= _JWMALLOC_MIN_CHUNK_SIZE) {
                _jw_malloc_chunk *_next_chunk_p = nullptr;
                _jw_malloc_split_chunk(_chunk_p, _chunk_size, &_next_chunk_p);
                _jw_malloc_freelist_push(_alloc_p, _next_chunk_p);

                auto _after_next_chunk_p = _jw_malloc_get_next_chunk(_next_chunk_p);
                if ((jw_byte*)_after_next_chunk_p <= _alloc_p->ma_heap_end_p - _JWMALLOC_MIN_CHUNK_SIZE) {
                    _after_next_chunk_p->mc_prev_chunk_size = _next_chunk_size;
                }
            }

            _jw_malloc_mark_chunk_allocated(_chunk_p);
            ptr = _chunk_p + 1;
            break;
        }

        _chunk_p = _chunk_p->mc_next_free_chunk_p;
    }

    if (!ptr) errno = ENOMEM;
    return ptr;
}

static void *_jw_malloc_alloc(void *_this, jw_size_t size) JW_NOEXCEPT {
    if (!_this) {
        errno = EINVAL;
        return nullptr;
    }

    auto _alloc_p = (struct _jw_malloc_impl*)_this;

    int err = pthread_mutex_lock(&_alloc_p->ma_mutex);
    if (err) {
        errno = err;
        return nullptr;
    }

    void *ptr = _jw_malloc_alloc_unlocked(_this, size);

    err = pthread_mutex_unlock(&_alloc_p->ma_mutex);
    if (err) {
        _jw_malloc_dealloc_unlocked(_this, ptr, size);
        errno = err;
        return nullptr;
    }

    return ptr;
}


static void _jw_malloc_dealloc_unlocked(void *_this, void *ptr, jw_size_t size) JW_NOEXCEPT {
    if (!_this || !ptr) return;
    auto _alloc_p = (struct _jw_malloc_impl*)_this;

    _jw_malloc_chunk *_chunk_p = (_jw_malloc_chunk *)ptr - 1;

    JW_PANIC_IF((jw_byte*)_chunk_p < _alloc_p->ma_heap_start_p);
    JW_PANIC_IF(
        (jw_byte*)_chunk_p + _JWMALLOC_MIN_CHUNK_SIZE > _alloc_p->ma_heap_end_p
    );
    JW_PANIC_IF(size + sizeof(_jw_malloc_chunk) > _chunk_p->mc_size);
    JW_PANIC_IF(!_jw_malloc_is_chunk_inuse(_chunk_p));

    _chunk_p->mc_prev_free_chunk_p = nullptr;
    _chunk_p->mc_next_free_chunk_p = nullptr;

    _jw_malloc_chunk *_prev_chunk_p = _jw_malloc_get_prev_chunk(_chunk_p);
    if (_prev_chunk_p == _chunk_p) _prev_chunk_p = nullptr;

    _jw_malloc_chunk *_next_chunk_p = _jw_malloc_get_next_chunk(_chunk_p);
   
    if (
        (jw_byte*)_prev_chunk_p < _alloc_p->ma_heap_start_p ||
        _prev_chunk_p == _chunk_p
    ) _prev_chunk_p = nullptr;

    if ((jw_byte*)_next_chunk_p >= _alloc_p->ma_heap_end_p) _next_chunk_p = nullptr;

    bool _is_prev_free = (_prev_chunk_p && !_jw_malloc_is_chunk_inuse(_prev_chunk_p));
    bool _is_next_free = (_next_chunk_p && !_jw_malloc_is_chunk_inuse(_next_chunk_p));

    do {
        if (!_is_prev_free && !_is_next_free) { // only this chunk is free
            _jw_malloc_freelist_push(_alloc_p, _chunk_p);
            break;
        } else if (_is_prev_free && !_is_next_free) { // only prev free
            // merge curr into prev, prev already in the freelist
            _prev_chunk_p->mc_size += _chunk_p->mc_size;
            _chunk_p = _prev_chunk_p;

            if (_next_chunk_p)
                _next_chunk_p->mc_prev_chunk_size = _chunk_p->mc_size;

            break;
        } else if (_is_next_free && !_is_prev_free) { // only next free
            // unlink next, merge it into curr and link curr into freelist
            _jw_malloc_freelist_unlink(_alloc_p, _next_chunk_p);
            _chunk_p->mc_size += _next_chunk_p->mc_size;

            auto _after_next_chunk_p = _jw_malloc_get_next_chunk(_next_chunk_p);
            if ((jw_byte*)_after_next_chunk_p <= _alloc_p->ma_heap_end_p - sizeof(_jw_malloc_chunk))
                _after_next_chunk_p->mc_prev_chunk_size = _chunk_p->mc_size;

            _jw_malloc_freelist_push(_alloc_p, _chunk_p);
            break;
        } else { // both neighbours free
            // merge curr,next into prev; prev already in the freelist; unlink next
            _jw_malloc_freelist_unlink(_alloc_p, _next_chunk_p);

            _prev_chunk_p->mc_size += (_chunk_p->mc_size + _next_chunk_p->mc_size);
            _chunk_p = _prev_chunk_p;

            auto _after_next_chunk_p = _jw_malloc_get_next_chunk(_next_chunk_p);
            if ((jw_byte*)_after_next_chunk_p <= _alloc_p->ma_heap_end_p - sizeof(_jw_malloc_chunk))
                _after_next_chunk_p->mc_prev_chunk_size = _chunk_p->mc_size;

            break;
        }
    } while (0);
}


static void _jw_malloc_dealloc(void *_this, void *ptr, jw_size_t size) JW_NOEXCEPT {
    if (!_this || !ptr) return;
    auto _alloc_p = (struct _jw_malloc_impl*)_this;

    int err = pthread_mutex_lock(&_alloc_p->ma_mutex);
    if (err) {
        errno = err;
        return;
    }

    _jw_malloc_dealloc_unlocked(_this, ptr, size);

    err = pthread_mutex_unlock(&_alloc_p->ma_mutex);
    if (err) errno = err;
}


static int _jw_malloc_lock(void *_this) JW_NOEXCEPT {
    if (!_this) {
        errno = EINVAL;
        return -1;
    }
    auto _alloc_p = (struct _jw_malloc_impl*)_this;

    int err = pthread_mutex_lock(&_alloc_p->ma_mutex);
    if (err) {
        errno = err;
        return -1;
    }

    return 0;
}

static int _jw_malloc_unlock(void *_this) JW_NOEXCEPT {
    if (!_this) {
        errno = EINVAL;
        return -1;
    }
    auto _alloc_p = (struct _jw_malloc_impl*)_this;

    int err = pthread_mutex_unlock(&_alloc_p->ma_mutex);
    if (err) {
        errno = err;
        return -1;
    }

    return 0;
}
