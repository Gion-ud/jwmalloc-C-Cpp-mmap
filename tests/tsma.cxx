#define _JWFMT_HAS_LIBJWSTRM 1
#include <jwstrm1/stream.hxx>
#include <jwstrm1/fdstrm.hxx>
#include <jwfmt/format.hxx>
#include <jwfmt/logger.hxx>
#include <jwmem/malloc.h>
#include <jwcxx/memory.hxx>
#include <jwcxx/vector.hxx>
#include <jwcxx/array.hxx>
#include <utility>
#include <jwobj/registry.hxx>

namespace jwheap {
struct malloc_handle {
private:
    jw_malloc_iface_t  *m_alloc_p = nullptr;
public:
    operator bool() const JW_NOEXCEPT { return (!!m_alloc_p); }
    ~malloc_handle() JW_NOEXCEPT {
        delete m_alloc_p;
        //jw_malloc_destroy(m_alloc_p);
    }

    malloc_handle(const malloc_handle &) = delete;
    malloc_handle &operator=(const malloc_handle &) = delete;

    malloc_handle(jw_size_t mem_size) JW_NOEXCEPT
        :
        m_alloc_p(jw_malloc_create(mem_size)) {}

    decltype(m_alloc_p) operator->() noexcept { return m_alloc_p; }

    void *_heap_start() const JW_NOEXCEPT {
        return _jw_malloc_heap_start(m_alloc_p);
    }
    
    void *_heap_end() const JW_NOEXCEPT {
        return _jw_malloc_heap_end(m_alloc_p);
    }

    _jw_malloc_chunk *_free_list_head() const JW_NOEXCEPT {
        return _jw_malloc_free_head_chunk(m_alloc_p);
    }

    const jwcxx::type_info *__get_rtti() noexcept {
        return jw_iface_get_rtti(m_alloc_p);
    }
};

}

int main() {
    jwheap::malloc_handle mahndl(8192u);
    if (!mahndl) {
        jwfmt_log_fatal("jwheap::malloc_handle::create failed: {}", strerror(errno));
        return 1;
    }

    jwcxx::array<jw_memblock_t, 64> _memharr;
    jwcxx::fixed_vector<jw_memblock_t> memhv(_memharr);

    jwfmt::println("malloc 64 entries");
    for (jw_size_t i = 0UL; i != jwcxx::c_array_length(_memharr); ++i) {
        jw_memblock_t mh = { nullptr, ((i * 4) % 7 * 3) };
        if (!mh.mb_size) mh.mb_size = 8;
        jwfmt::println("[{}] malloc size: {}", i, mh.mb_size);
        mh.mb_addr = mahndl->alloc(mh.mb_size);

        if (!mh.mb_addr) {
            jwfmt_log_fatal("mahndl.alloc failed: {}", strerror(errno));
            continue;
        }

        memset(mh.mb_addr, 'C', mh.mb_size);
        jwfmt::println("{}", fmt::string_view((char*)mh.mb_addr, mh.mb_size));

        memhv.push_back(std::move(mh));
    }
    jwfmt::println("\nsuccessful malloc count: {}", memhv.length());

    for (auto &mhref : memhv) {
        jwfmt::println("deallocating entry [{}]", &mhref - memhv.begin());
        mahndl->dealloc(mhref.mb_addr, mhref.mb_size);
    }
    memhv.clear();

    jwfmt::println("\nsuccessful deallocated all entries");

//  mahndl->_reset();
    jwfmt::println("round 2: malloc 64 entries");
    for (jw_size_t i = 0UL; i != jwcxx::c_array_length(_memharr); ++i) {
        jw_memblock_t mh = { nullptr, (i * 11) % 3 * 13 };
        jwfmt::println("[{}] malloc size: {}", i, mh.mb_size);
        
        mh.mb_addr = mahndl->alloc(mh.mb_size);

        if (!mh.mb_addr) {
            jwfmt_log_fatal("mahndl.alloc failed: {}", strerror(errno));
            continue;
        }

        memset(mh.mb_addr, 'C', mh.mb_size);
        jwfmt::println("content: {} END", fmt::string_view((char*)mh.mb_addr, mh.mb_size));
        

        memhv.push_back(std::move(mh));
    }
    jwfmt::println("\nsuccessful malloc count: {}", memhv.length());

    for (auto &mhref : memhv) {
        jwfmt::println("deallocating entry [{}]", &mhref - memhv.begin());
        mahndl->dealloc(mhref.mb_addr, mhref.mb_size);
    }
    memhv.clear();

    jwfmt::println("\nsuccessful deallocated all entries");

    jwstrm::cout->flush();

    auto *heap_start_p = (jw_byte*)mahndl._heap_start();
    auto *chunk_p = (_jw_malloc_chunk*)heap_start_p;
    auto *heap_end_p = (jw_byte*)mahndl._heap_end();

    while ((jw_byte*)chunk_p < heap_end_p) {
        jwfmt::strm_println(
            jwstrm::stdout_fdstrm,
            "block: off={}; prev_size={}; size={}",
            (jw_byte*)chunk_p - heap_start_p,
            chunk_p->mc_prev_chunk_size,
            chunk_p->mc_size
        );

        chunk_p = (_jw_malloc_chunk*)((char*)chunk_p + chunk_p->mc_size);
    }

    jwfmt::println("");
    chunk_p = mahndl._free_list_head();
    //auto *heap_start_p = (jw_byte*)mahndl._heap_start();
    while (chunk_p) {
        jwfmt::println(
            "Free block: off={}; prev_size={}; size={}",
            (jw_byte*)chunk_p - heap_start_p,
            chunk_p->mc_prev_chunk_size,
            chunk_p->mc_size         
        );

        chunk_p = chunk_p->mc_next_free_chunk_p;
    }

    mahndl->_reset();

    auto *tip = mahndl.__get_rtti();
    JW_PANIC_IF(!tip || !tip->name());
    jwstrm::cout->printf("%s\n", tip->name());

    return 0;
}
