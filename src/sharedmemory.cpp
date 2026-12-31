//SPDX-License-Identifier: MIT
//Author: Blayne Dennis

#include "hce/sharedmemory.hpp"

#include "hce/atomic.hpp"
#include "hce/service.hpp"
#include "hce/blocking.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <climits>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>

#include <fcntl.h>
#include <linux/futex.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace { // anonymous

constexpr uint32_t k_magic = 0x48434553u; // 'HCES'
constexpr uint16_t k_version = 1;
constexpr uint16_t k_offer = 1;
constexpr uint16_t k_ack = 2;
constexpr uint16_t k_reject = 3;
constexpr size_t k_frame = 88;
constexpr size_t k_name_max = 63;
constexpr size_t k_ring_min = 4096;
constexpr size_t k_ring_max = size_t{1} << 30;
constexpr int k_spin = 128;

struct map_header {
    uint32_t magic;
    uint16_t version;
    uint16_t flags;
    uint64_t ring_bytes;

    alignas(64) uint64_t c2s_head;
    alignas(64) uint64_t c2s_tail;
    alignas(64) uint64_t s2c_head;
    alignas(64) uint64_t s2c_tail;

    alignas(64) uint32_t c2s_data_wait;
    uint32_t c2s_data_seq;
    uint32_t c2s_space_wait;
    uint32_t c2s_space_seq;

    alignas(64) uint32_t s2c_data_wait;
    uint32_t s2c_data_seq;
    uint32_t s2c_space_wait;
    uint32_t s2c_space_seq;

    alignas(64) uint32_t host_write_closed;
    uint32_t join_write_closed;
    uint32_t host_read_closed;
    uint32_t join_read_closed;
};

static_assert(std::atomic_ref<uint64_t>::is_always_lock_free);
static_assert(std::atomic_ref<uint32_t>::is_always_lock_free);
static_assert(std::is_trivially_copyable_v<map_header>);

struct frame {
    uint32_t magic = 0;
    uint16_t version = 0;
    uint16_t kind = 0;
    uint64_t ring_bytes = 0;
    uint32_t status = 0;
    uint32_t name_len = 0;
    char name[k_name_max + 1] = {};
};

struct endpt {
    uint64_t* head = nullptr;
    uint64_t* tail = nullptr;
    uint32_t* data_wait = nullptr;
    uint32_t* data_seq = nullptr;
    uint32_t* space_wait = nullptr;
    uint32_t* space_seq = nullptr;
    std::byte* bytes = nullptr;
};

long futex_wait(uint32_t* addr, uint32_t expect) {
    // Short timeout so a lost wake (publisher poked before we parked)
    // is recovered by the caller's recheck loop instead of hanging.
    struct timespec ts;
    ts.tv_sec = 0;
    ts.tv_nsec = 1000 * 1000; // 1 ms
    return ::syscall(SYS_futex,
                     addr,
                     FUTEX_WAIT,
                     expect,
                     &ts,
                     nullptr,
                     0);
}

void futex_wake(uint32_t* addr) {
    ::syscall(SYS_futex,
              addr,
              FUTEX_WAKE,
              INT_MAX,
              nullptr,
              nullptr,
              0);
}

void poke(uint32_t* seq) {
    std::atomic_ref<uint32_t>(*seq).fetch_add(
        1,
        std::memory_order_release);
    futex_wake(seq);
}

void poke_if_waiting(uint32_t* wait, uint32_t* seq) {
    // Always wake. Checking the wait flag first races with a consumer
    // that is between its empty check and its futex_wait; a missed poke
    // there leaves the consumer parked forever. The wake is cheap.
    (void)wait;
    poke(seq);
}

void store_flag(uint32_t* word) {
    std::atomic_ref<uint32_t>(*word).store(
        1,
        std::memory_order_release);
}

bool load_flag(uint32_t* word) {
    return std::atomic_ref<uint32_t>(*word).load(
               std::memory_order_acquire) != 0;
}

size_t page_size() {
    long page = ::sysconf(_SC_PAGESIZE);

    if(page < 1) {
        return 4096;
    }

    return static_cast<size_t>(page);
}

size_t header_bytes() {
    size_t page = page_size();
    size_t n = sizeof(map_header);
    return (n + page - 1) & ~(page - 1);
}

size_t mask_of(size_t cap) {
    return cap - 1;
}

void copy_in(std::byte* ring,
             size_t cap,
             uint64_t index,
             const std::byte* src,
             size_t n)
{
    size_t off = static_cast<size_t>(index) & mask_of(cap);
    size_t first = std::min(n, cap - off);
    std::memcpy(ring + off, src, first);

    if(n > first) {
        std::memcpy(ring, src + first, n - first);
    }
}

void copy_out(std::byte* ring,
              size_t cap,
              uint64_t index,
              std::byte* dst,
              size_t n)
{
    size_t off = static_cast<size_t>(index) & mask_of(cap);
    size_t first = std::min(n, cap - off);
    std::memcpy(dst, ring + off, first);

    if(n > first) {
        std::memcpy(dst + first, ring, n - first);
    }
}

void store_u16(std::byte* p, uint16_t v) {
    p[0] = static_cast<std::byte>(v & 0xff);
    p[1] = static_cast<std::byte>((v >> 8) & 0xff);
}

void store_u32(std::byte* p, uint32_t v) {
    store_u16(p, static_cast<uint16_t>(v));
    store_u16(p + 2, static_cast<uint16_t>(v >> 16));
}

void store_u64(std::byte* p, uint64_t v) {
    store_u32(p, static_cast<uint32_t>(v));
    store_u32(p + 4, static_cast<uint32_t>(v >> 32));
}

uint16_t load_u16(const std::byte* p) {
    return static_cast<uint16_t>(std::to_integer<unsigned>(p[0])) |
           static_cast<uint16_t>(
               std::to_integer<unsigned>(p[1]) << 8);
}

uint32_t load_u32(const std::byte* p) {
    return static_cast<uint32_t>(load_u16(p)) |
           (static_cast<uint32_t>(load_u16(p + 2)) << 16);
}

uint64_t load_u64(const std::byte* p) {
    return static_cast<uint64_t>(load_u32(p)) |
           (static_cast<uint64_t>(load_u32(p + 4)) << 32);
}

std::array<std::byte, k_frame> encode(const frame& fr) {
    std::array<std::byte, k_frame> out{};
    store_u32(out.data() + 0, fr.magic);
    store_u16(out.data() + 4, fr.version);
    store_u16(out.data() + 6, fr.kind);
    store_u64(out.data() + 8, fr.ring_bytes);
    store_u32(out.data() + 16, fr.status);
    store_u32(out.data() + 20, fr.name_len);
    std::memcpy(out.data() + 24, fr.name, k_name_max);
    return out;
}

frame decode(const std::array<std::byte, k_frame>& in) {
    frame fr;
    fr.magic = load_u32(in.data() + 0);
    fr.version = load_u16(in.data() + 4);
    fr.kind = load_u16(in.data() + 6);
    fr.ring_bytes = load_u64(in.data() + 8);
    fr.status = load_u32(in.data() + 16);
    fr.name_len = load_u32(in.data() + 20);
    std::memcpy(fr.name, in.data() + 24, k_name_max);
    fr.name[k_name_max] = '\0';
    return fr;
}

bool name_ok(const frame& fr) {
    if(fr.name_len == 0 || fr.name_len > k_name_max) {
        return false;
    }

    // C string must be exactly name_len. decode forces a NUL at the end.
    if(fr.name[fr.name_len] != '\0') {
        return false;
    }

    if(fr.name[0] != '/') {
        return false;
    }

    for(uint32_t i = 1; i < fr.name_len; ++i) {
        if(fr.name[i] == '/' || fr.name[i] == '\0') {
            return false;
        }
    }

    return true;
}

bool is_pow2(uint64_t n) {
    return n != 0 && (n & (n - 1)) == 0;
}

std::error_code normalize_ring(size_t& n) {
    if(n == 0) {
        n = size_t{1} << 20;
    }

    if(n > k_ring_max) {
        return std::make_error_code(std::errc::value_too_large);
    }

    if(n < k_ring_min) {
        n = k_ring_min;
    }

    if(is_pow2(n)) {
        return {};
    }

    size_t p = k_ring_min;

    while(p < n) {
        if(p > (k_ring_max >> 1)) {
            return std::make_error_code(std::errc::value_too_large);
        }

        p <<= 1;
    }

    n = p;
    return {};
}

std::error_code check_ring(uint64_t n) {
    if(n < k_ring_min || n > k_ring_max || !is_pow2(n)) {
        return std::make_error_code(std::errc::message_size);
    }

    return {};
}

std::string make_name() {
    static std::atomic<uint32_t> seq{0};
    uint32_t n = seq.fetch_add(1, std::memory_order_relaxed);
    return "/hce." + std::to_string(::getpid()) + "." +
           std::to_string(n);
}

struct segment {
    int fd = -1;
    void* addr = nullptr;
    size_t length = 0;
    std::string name;
    bool unlink = false;

    segment() = default;
    segment(const segment&) = delete;
    segment& operator=(const segment&) = delete;

    segment(segment&& o) noexcept {
        *this = std::move(o);
    }

    segment& operator=(segment&& o) noexcept {
        if(this == &o) {
            return *this;
        }

        reset();
        fd = o.fd;
        addr = o.addr;
        length = o.length;
        name = std::move(o.name);
        unlink = o.unlink;
        o.fd = -1;
        o.addr = nullptr;
        o.length = 0;
        o.unlink = false;
        return *this;
    }

    ~segment() {
        reset();
    }

    void reset() {
        if(addr != nullptr) {
            ::munmap(addr, length);
            addr = nullptr;
        }

        if(fd >= 0) {
            ::close(fd);
            fd = -1;
        }

        if(unlink && !name.empty()) {
            ::shm_unlink(name.c_str());
        }

        unlink = false;
        name.clear();
        length = 0;
    }

    void unlink_name() {
        if(name.empty()) {
            unlink = false;
            return;
        }

        if(::shm_unlink(name.c_str()) == 0 || errno == ENOENT) {
            unlink = false;
        }
    }
};

size_t map_length(size_t ring, std::error_code& ec) {
    size_t head = header_bytes();

    if(ring > (std::numeric_limits<size_t>::max() / 2) ||
       head > std::numeric_limits<size_t>::max() - ring * 2)
    {
        ec = std::make_error_code(std::errc::value_too_large);
        return 0;
    }

    ec.clear();
    return head + ring * 2;
}

std::error_code map_fd(segment& seg, size_t length) {
    void* addr = ::mmap(nullptr,
                        length,
                        PROT_READ | PROT_WRITE,
                        MAP_SHARED,
                        seg.fd,
                        0);

    if(addr == MAP_FAILED) {
        return std::error_code(errno, std::system_category());
    }

    seg.addr = addr;
    seg.length = length;
    return {};
}

std::error_code create_segment(segment& seg, size_t ring) {
    std::error_code overflow;
    size_t length = map_length(ring, overflow);

    if(overflow) {
        return overflow;
    }

    for(int attempt = 0; attempt < 8; ++attempt) {
        std::string name = make_name();
        int fd = ::shm_open(name.c_str(),
                            O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC,
                            0600);

        if(fd < 0) {
            if(errno == EEXIST) {
                continue;
            }

            return std::error_code(errno, std::system_category());
        }

        if(::ftruncate(fd, static_cast<off_t>(length)) < 0) {
            int err = errno;
            ::close(fd);
            ::shm_unlink(name.c_str());
            return std::error_code(err, std::system_category());
        }

        seg.fd = fd;
        seg.name = std::move(name);
        seg.unlink = true;
        std::error_code ec = map_fd(seg, length);

        if(ec) {
            int err = ec.value();
            seg.reset();
            return std::error_code(err, std::system_category());
        }

        std::memset(seg.addr, 0, length);
        auto* hdr = static_cast<map_header*>(seg.addr);
        hdr->magic = k_magic;
        hdr->version = k_version;
        hdr->ring_bytes = ring;
        std::atomic_thread_fence(std::memory_order_release);
        return {};
    }

    return std::make_error_code(std::errc::file_exists);
}

std::error_code attach_segment(segment& seg,
                               const frame& offer)
{
    std::error_code bounds = check_ring(offer.ring_bytes);

    if(bounds) {
        return bounds;
    }

    std::error_code overflow;
    size_t length = map_length(
        static_cast<size_t>(offer.ring_bytes),
        overflow);

    if(overflow) {
        return overflow;
    }

    int fd = ::shm_open(offer.name, O_RDWR | O_CLOEXEC, 0600);

    if(fd < 0) {
        return std::error_code(errno, std::system_category());
    }

    seg.fd = fd;
    seg.name = offer.name;
    seg.unlink = false;
    std::error_code ec = map_fd(seg, length);

    if(ec) {
        int err = ec.value();
        seg.reset();
        return std::error_code(err, std::system_category());
    }

    std::atomic_thread_fence(std::memory_order_acquire);
    auto* hdr = static_cast<map_header*>(seg.addr);
    bool magic_ok = hdr->magic == k_magic &&
                    hdr->version == k_version &&
                    hdr->ring_bytes == offer.ring_bytes;

    if(!magic_ok) {
        seg.reset();
        return std::make_error_code(std::errc::bad_message);
    }

    return {};
}

std::error_code ensure_stream(hce::network::connection& tcp) {
    if(!tcp.valid()) {
        return std::make_error_code(std::errc::not_connected);
    }

    int kind = 0;
    socklen_t len = sizeof(kind);

    if(::getsockopt(tcp.get_socket().fd(),
                    SOL_SOCKET,
                    SO_TYPE,
                    &kind,
                    &len) < 0)
    {
        return std::error_code(errno, std::system_category());
    }

    if(kind != SOCK_STREAM) {
        return std::make_error_code(std::errc::protocol_not_supported);
    }

    return {};
}

frame offer_frame(const segment& seg, size_t ring) {
    frame fr;
    fr.magic = k_magic;
    fr.version = k_version;
    fr.kind = k_offer;
    fr.ring_bytes = ring;
    fr.name_len = static_cast<uint32_t>(seg.name.size());
    std::memcpy(fr.name, seg.name.data(), seg.name.size());
    return fr;
}

frame reply_frame(uint16_t kind, std::error_code ec) {
    frame fr;
    fr.magic = k_magic;
    fr.version = k_version;
    fr.kind = kind;
    fr.status = static_cast<uint32_t>(ec.value());
    return fr;
}

bool frame_header_ok(const frame& fr) {
    return fr.magic == k_magic && fr.version == k_version;
}

// recv_all is an awaitable, so the co_await stays in the caller.
// hce::co is not itself awaitable.
std::error_code take_frame(
    const hce::expected<size_t, std::error_code>& n,
    const std::array<std::byte, k_frame>& buf,
    frame& out)
{
    if(!n || n.value() != k_frame) {
        return n
            ? std::make_error_code(std::errc::connection_reset)
            : n.error();
    }

    out = decode(buf);

    if(!frame_header_ok(out)) {
        return std::make_error_code(std::errc::bad_message);
    }

    return {};
}

} // anonymous 

namespace hce {

namespace sharedmemory {

struct connection::state {
    network::connection tcp;
    segment seg;
    map_header* hdr = nullptr;
    std::byte* c2s = nullptr;
    std::byte* s2c = nullptr;
    size_t ring = 0;
    bool host = false;

    std::atomic<bool> local_closed{false};
    std::atomic<bool> peer_dead{false};
    std::atomic<bool> read_shut{false};
    std::atomic<bool> write_shut{false};

    std::mutex life_lk;
    bool stop_life = false;
    hce::interface::network::backend::op_id life_id = 0;

    void bind() {
        hdr = static_cast<map_header*>(seg.addr);
        auto* base = static_cast<std::byte*>(seg.addr);
        ring = static_cast<size_t>(hdr->ring_bytes);
        c2s = base + header_bytes();
        s2c = c2s + ring;
    }

    endpt c2s_end() const {
        endpt e;
        e.head = &hdr->c2s_head;
        e.tail = &hdr->c2s_tail;
        e.data_wait = &hdr->c2s_data_wait;
        e.data_seq = &hdr->c2s_data_seq;
        e.space_wait = &hdr->c2s_space_wait;
        e.space_seq = &hdr->c2s_space_seq;
        e.bytes = c2s;
        return e;
    }

    endpt s2c_end() const {
        endpt e;
        e.head = &hdr->s2c_head;
        e.tail = &hdr->s2c_tail;
        e.data_wait = &hdr->s2c_data_wait;
        e.data_seq = &hdr->s2c_data_seq;
        e.space_wait = &hdr->s2c_space_wait;
        e.space_seq = &hdr->s2c_space_seq;
        e.bytes = s2c;
        return e;
    }

    // Direction this side produces.
    endpt tx() const {
        if(host) {
            return s2c_end();
        }

        return c2s_end();
    }

    // Direction this side consumes.
    endpt rx() const {
        if(host) {
            return c2s_end();
        }

        return s2c_end();
    }

    uint32_t* our_write_closed() const {
        if(host) {
            return &hdr->host_write_closed;
        }

        return &hdr->join_write_closed;
    }

    uint32_t* our_read_closed() const {
        if(host) {
            return &hdr->host_read_closed;
        }

        return &hdr->join_read_closed;
    }

    uint32_t* peer_write_closed() const {
        if(host) {
            return &hdr->join_write_closed;
        }

        return &hdr->host_write_closed;
    }

    uint32_t* peer_read_closed() const {
        if(host) {
            return &hdr->join_read_closed;
        }

        return &hdr->host_read_closed;
    }

    bool mapped() const {
        return hdr != nullptr && ring != 0;
    }

    bool indexes_ok(uint64_t head, uint64_t tail) const {
        return (tail - head) <= ring;
    }

    bool corrupt_tx() const {
        endpt e = tx();
        uint64_t t = std::atomic_ref<uint64_t>(*e.tail).load(
            std::memory_order_relaxed);
        uint64_t h = std::atomic_ref<uint64_t>(*e.head).load(
            std::memory_order_acquire);
        return !indexes_ok(h, t);
    }

    bool corrupt_rx() const {
        endpt e = rx();
        uint64_t h = std::atomic_ref<uint64_t>(*e.head).load(
            std::memory_order_relaxed);
        uint64_t t = std::atomic_ref<uint64_t>(*e.tail).load(
            std::memory_order_acquire);
        return !indexes_ok(h, t);
    }

    // One EPOLLIN registration. Payload bytes never use this fd.
    static bool arm_liveness(const std::shared_ptr<state>& st);
    static void on_control(const std::shared_ptr<state>& st,
                           std::error_code ec);

    void wake_all() {
        if(!mapped()) {
            return;
        }

        poke(&hdr->c2s_data_seq);
        poke(&hdr->c2s_space_seq);
        poke(&hdr->s2c_data_seq);
        poke(&hdr->s2c_space_seq);
    }

    size_t write_some(std::span<const std::byte> src) {
        endpt e = tx();
        auto tail = std::atomic_ref<uint64_t>(*e.tail);
        auto head = std::atomic_ref<uint64_t>(*e.head);
        uint64_t t = tail.load(std::memory_order_relaxed);
        uint64_t h = head.load(std::memory_order_acquire);
        uint64_t used = t - h;

        if(!indexes_ok(h, t) || used == ring || src.empty()) {
            return 0;
        }

        uint64_t space = ring - used;
        size_t n = src.size();

        if(space < n) {
            n = static_cast<size_t>(space);
        }

        copy_in(e.bytes, ring, t, src.data(), n);
        tail.store(t + n, std::memory_order_release);
        poke_if_waiting(e.data_wait, e.data_seq);
        return n;
    }

    size_t read_some(std::span<std::byte> dst) {
        endpt e = rx();
        auto head = std::atomic_ref<uint64_t>(*e.head);
        auto tail = std::atomic_ref<uint64_t>(*e.tail);
        uint64_t h = head.load(std::memory_order_relaxed);
        uint64_t t = tail.load(std::memory_order_acquire);
        uint64_t used = t - h;

        if(!indexes_ok(h, t) || used == 0 || dst.empty()) {
            return 0;
        }

        size_t n = dst.size();

        if(used < n) {
            n = static_cast<size_t>(used);
        }

        copy_out(e.bytes, ring, h, dst.data(), n);
        head.store(h + n, std::memory_order_release);
        poke_if_waiting(e.space_wait, e.space_seq);
        return n;
    }
};

bool connection::state::arm_liveness(
    const std::shared_ptr<state>& st)
{
    std::lock_guard<std::mutex> lk(st->life_lk);

    if(st->stop_life ||
       st->local_closed.load(std::memory_order_acquire) ||
       !st->tcp.valid())
    {
        return false;
    }

    auto held = st;
    auto id = hce::service<network>::get().get_backend().register_op(
        st->tcp.get_socket().fd(),
        hce::interface::network::backend::interest::read,
        nullptr,
        [held](int, std::error_code ec, uint32_t, void*) {
            on_control(held, ec);
        });

    if(id == 0) {
        return false;
    }

    st->life_id = id;
    return true;
}

void connection::state::on_control(
    const std::shared_ptr<state>& st,
    std::error_code ec)
{
    if(ec.value() == ECANCELED) {
        return;
    }

    bool dead = static_cast<bool>(ec);

    if(!dead) {
        std::byte buf[256];

        for(;;) {
            std::error_code io;
            ssize_t n = st->tcp.get_socket().recv(buf, io);

            if(n > 0) {
                continue;
            }

            // socket::recv reports EAGAIN as errc, not a raw errno.
            bool again =
                n < 0 &&
                io == std::errc::resource_unavailable_try_again;

            if(again) {
                if(arm_liveness(st) ||
                   st->local_closed.load(std::memory_order_acquire))
                {
                    return;
                }

                dead = true;
                break;
            }

            dead = true;
            break;
        }
    }

    st->peer_dead.store(true, std::memory_order_release);
    st->wake_all();
}

struct connection::write_op :
    hce::awaitable::lockable<
        hce::spinlock,
        hce::awt<std::error_code>::interface>
{
    write_op(std::shared_ptr<state> st,
             std::span<const std::byte> bytes,
             bool all) :
        hce::awaitable::lockable<
            hce::spinlock,
            hce::awt<std::error_code>::interface>(
                slk_,
                hce::awaitable::await::policy::defer,
                hce::awaitable::resume::policy::lock),
        st_(std::move(st)),
        data(bytes),
        fill_all(all)
    {
        this->set_on_destroy(*this);
        this->set_on_suspend(&connection::write_op::on_suspend_impl);
        this->set_on_destroy(*this);
        this->set_on_ready(&connection::write_op::on_ready_impl);
        this->set_on_destroy(*this);
        this->set_on_resume(&connection::write_op::on_resume_impl);
        this->set_on_destroy(*this);
        this->set_get_result(&connection::write_op::get_result_impl);

        if(st_) {
            endpt tx = st_->tx();
            space_wait = tx.space_wait;
            space_seq = tx.space_seq;
        }
    }

    static bool on_ready_impl(void* v) {
        auto self = (connection::write_op*)v;
        for(int i = 0; i < k_spin; ++i) {
            if(self->try_progress()) {
                return true;
            }

            hce::detail::cpu_pause();
        }

        return self->try_progress();
    }

    static void on_suspend_impl(void* v) {
        hce::awaitable::interface::on_suspend_default(v);
        // `held` keeps the mapping alive for the detached wait.
        auto* self = (connection::write_op*)v;
        auto held = self->st_;
        hce::block([held, self]{ self->run_wait(); }).detach();
    }

    static void on_resume_impl(void* v, void*) {
        auto self = (connection::write_op*)v;
        self->ready_ = true;
    }

    static std::error_code get_result_impl(void* v) {
        auto self = (connection::write_op*)v;
        return self->result;
    }

    bool try_progress() {
        if(finished) {
            return true;
        }

        if(!st_ || !st_->mapped() ||
           st_->local_closed.load(std::memory_order_acquire))
        {
            result = std::make_error_code(std::errc::not_connected);
            finished = true;
            ready_ = true;
            return true;
        }

        if(st_->corrupt_tx()) {
            return fail(std::errc::bad_message);
        }

        bool shut = st_->write_shut.load(std::memory_order_acquire) ||
                    load_flag(st_->our_write_closed()) ||
                    load_flag(st_->peer_read_closed());

        if(shut) {
            return fail(std::errc::broken_pipe);
        }

        if(st_->peer_dead.load(std::memory_order_acquire)) {
            return fail(std::errc::connection_reset);
        }

        while(offset < data.size()) {
            size_t n = st_->write_some(data.subspan(offset));

            if(n == 0) {
                if(st_->corrupt_tx()) {
                    return fail(std::errc::bad_message);
                }

                return false;
            }

            offset += n;
        
            if(!fill_all) {
                break; // single attempt
            }
        }

        result = {};
        finished = true;
        ready_ = true;
        return true;
    }

    bool fail(std::errc ec) {
        result = std::make_error_code(ec);
        finished = true;
        ready_ = true;
        return true;
    }

    // Set the wait flag before the last empty check so a producer
    // that publishes in between still sees the flag and pokes seq.
    void run_wait() {
        for(;;) {
            if(try_progress()) {
                clear_wait();
                resume(nullptr);
                return;
            }

            std::atomic_ref<uint32_t>(*space_wait).store(
                1,
                std::memory_order_release);

            if(try_progress()) {
                clear_wait();
                resume(nullptr);
                return;
            }

            uint32_t seen = std::atomic_ref<uint32_t>(*space_seq).load(
                std::memory_order_acquire);

            if(try_progress()) {
                clear_wait();
                resume(nullptr);
                return;
            }

            long rc = futex_wait(space_seq, seen);

            if(rc < 0 && errno != EAGAIN && errno != EINTR) {
                result = std::error_code(errno, std::system_category());
                finished = true;
                ready_ = true;
                clear_wait();
                resume(nullptr);
                return;
            }
        }
    }

    void clear_wait() {
        if(space_wait == nullptr) {
            return;
        }

        std::atomic_ref<uint32_t>(*space_wait).store(
            0,
            std::memory_order_relaxed);
    }

    hce::spinlock slk_;
    std::shared_ptr<state> st_;
    std::span<const std::byte> data;
    uint32_t* space_wait = nullptr;
    uint32_t* space_seq = nullptr;
    size_t offset = 0;
    bool ready_ = false;
    bool finished = false;
    bool fill_all = false;
    std::error_code result;
};

struct connection::read_op :
    hce::awaitable::lockable<
        hce::spinlock,
        hce::awt<hce::expected<size_t, std::error_code>>::interface>
{
    read_op(std::shared_ptr<state> st,
            std::span<std::byte> bytes,
            bool fill) :
        hce::awaitable::lockable<
            hce::spinlock,
            hce::awt<hce::expected<size_t, std::error_code>>::interface>(
                slk_,
                hce::awaitable::await::policy::defer,
                hce::awaitable::resume::policy::lock),
        st_(std::move(st)),
        buf(bytes),
        fill_all(fill)
    {
        this->set_on_destroy(*this);
        this->set_on_suspend(&connection::read_op::on_suspend_impl);
        this->set_on_destroy(*this);
        this->set_on_ready(&connection::read_op::on_ready_impl);
        this->set_on_destroy(*this);
        this->set_on_resume(&connection::read_op::on_resume_impl);
        this->set_on_destroy(*this);
        this->set_get_result(&connection::read_op::get_result_impl);

        if(st_) {
            endpt rx = st_->rx();
            data_wait = rx.data_wait;
            data_seq = rx.data_seq;
        }
    }

    static bool on_ready_impl(void* v) {
        auto self = (connection::read_op*)v;
        for(int i = 0; i < k_spin; ++i) {
            if(self->try_progress()) {
                return true;
            }

            hce::detail::cpu_pause();
        }

        return self->try_progress();
    }

    static void on_suspend_impl(void* v) {
        hce::awaitable::interface::on_suspend_default(v);
        auto* self = (connection::read_op*)v;
        auto held = self->st_;
        hce::block([held, self]{ self->run_wait(); }).detach();
    }

    static void on_resume_impl(void* v, void*) {
        auto self = (connection::read_op*)v;
        self->ready_ = true;
    }

    static hce::expected<size_t, std::error_code> get_result_impl(void* v) {
        auto self = (connection::read_op*)v;
        return self->result;
    }

    bool try_progress() {
        if(finished) {
            return true;
        }

        if(!st_ || !st_->mapped() ||
           st_->local_closed.load(std::memory_order_acquire))
        {
            return fail(std::errc::not_connected);
        }

        if(st_->corrupt_rx()) {
            return fail(std::errc::bad_message);
        }

        if(buf.empty()) {
            result = size_t{0};
            finished = true;
            ready_ = true;
            return true;
        }

        while(got < buf.size()) {
            if(!fill_all && got > 0) {
                break;
            }

            size_t n = st_->read_some(buf.subspan(got));

            if(n == 0) {
                if(st_->corrupt_rx()) {
                    return fail(std::errc::bad_message);
                }

                return stalled();
            }

            got += n;

            if(!fill_all) {
                break;
            }
        }

        result = got;
        finished = true;
        ready_ = true;
        return true;
    }

    bool stalled() {
        bool eof = st_->read_shut.load(std::memory_order_acquire) ||
                   load_flag(st_->peer_write_closed()) ||
                   load_flag(st_->our_read_closed());

        if(eof) {
            result = got;
            finished = true;
            ready_ = true;
            return true;
        }

        if(st_->peer_dead.load(std::memory_order_acquire)) {
            if(got > 0) {
                result = got;
            } else {
                result = hce::unexpected(std::make_error_code(
                    std::errc::connection_reset));
            }

            finished = true;
            ready_ = true;
            return true;
        }

        return false;
    }

    bool fail(std::errc ec) {
        result = hce::unexpected(std::make_error_code(ec));
        finished = true;
        ready_ = true;
        return true;
    }

    void run_wait() {
        for(;;) {
            if(try_progress()) {
                clear_wait();
                resume(nullptr);
                return;
            }

            std::atomic_ref<uint32_t>(*data_wait).store(
                1,
                std::memory_order_release);

            if(try_progress()) {
                clear_wait();
                resume(nullptr);
                return;
            }

            uint32_t seen = std::atomic_ref<uint32_t>(*data_seq).load(
                std::memory_order_acquire);

            if(try_progress()) {
                clear_wait();
                resume(nullptr);
                return;
            }

            long rc = futex_wait(data_seq, seen);

            if(rc < 0 && errno != EAGAIN && errno != EINTR) {
                result = hce::unexpected(
                    std::error_code(errno, std::system_category()));
                finished = true;
                ready_ = true;
                clear_wait();
                resume(nullptr);
                return;
            }
        }
    }

    void clear_wait() {
        if(data_wait == nullptr) {
            return;
        }

        std::atomic_ref<uint32_t>(*data_wait).store(
            0,
            std::memory_order_relaxed);
    }

    hce::spinlock slk_;
    std::shared_ptr<state> st_;
    std::span<std::byte> buf;
    bool fill_all = false;
    uint32_t* data_wait = nullptr;
    uint32_t* data_seq = nullptr;
    size_t got = 0;
    bool ready_ = false;
    bool finished = false;
    hce::expected<size_t, std::error_code> result;
};

connection::connection(std::shared_ptr<state> st) :
    st_(std::move(st))
{ }

connection::connection(connection&& o) noexcept :
    st_(std::move(o.st_))
{ }

connection& connection::operator=(connection&& o) noexcept {
    if(this != &o) {
        close();
        st_ = std::move(o.st_);
    }

    return *this;
}

connection::~connection() {
    close();
}

std::string connection::info_name() {
    return "hce::sharedmemory::connection";
}

std::string connection::name() const {
    return connection::info_name();
}

bool connection::valid() const {
    return st_ &&
           st_->mapped() &&
           !st_->local_closed.load(std::memory_order_acquire);
}

void connection::shutdown_read() {
    if(!st_ || st_->local_closed.load(std::memory_order_acquire)) {
        return;
    }

    st_->read_shut.store(true, std::memory_order_release);

    if(st_->mapped()) {
        store_flag(st_->our_read_closed());
        st_->wake_all();
    }
}

void connection::shutdown_write() {
    if(!st_ || st_->local_closed.load(std::memory_order_acquire)) {
        return;
    }

    st_->write_shut.store(true, std::memory_order_release);

    if(st_->mapped()) {
        store_flag(st_->our_write_closed());
        st_->wake_all();
    }
}

void connection::close() {
    auto st = st_;

    if(!st) {
        return;
    }

    bool already = st->local_closed.exchange(
        true,
        std::memory_order_acq_rel);

    if(already) {
        return;
    }

    st->read_shut.store(true, std::memory_order_release);
    st->write_shut.store(true, std::memory_order_release);

    if(st->mapped()) {
        store_flag(st->our_write_closed());
        store_flag(st->our_read_closed());
        st->wake_all();
    }

    hce::interface::network::backend::op_id id = 0;

    {
        std::lock_guard<std::mutex> lk(st->life_lk);
        st->stop_life = true;
        id = st->life_id;
        st->life_id = 0;
    }

    if(id != 0 && hce::service<network>::ready()) {
        hce::service<network>::get().get_backend().cancel(id);
    }

    st->tcp.close();
}

hce::awt<std::error_code>
connection::send(std::span<const std::byte> data) {
    return hce::awt<std::error_code>(new write_op(st_, data, false));
}

hce::awt<std::error_code>
connection::send_all(std::span<const std::byte> data) {
    return hce::awt<std::error_code>(new write_op(st_, data, true));
}

hce::awt<hce::expected<size_t, std::error_code>>
connection::recv(std::span<std::byte> data) {
    return hce::awt<hce::expected<size_t, std::error_code>>(
        new read_op(st_, data, false));
}

hce::awt<hce::expected<size_t, std::error_code>>
connection::recv_all(std::span<std::byte> data) {
    return hce::awt<hce::expected<size_t, std::error_code>>(
        new read_op(st_, data, true));
}

hce::co<hce::expected<connection, std::error_code>>
host(network::connection tcp, config cfg) {
    if(auto ec = ensure_stream(tcp)) {
        co_return hce::unexpected(ec);
    }

    size_t ring = cfg.ring_bytes;

    if(auto ec = normalize_ring(ring)) {
        co_return hce::unexpected(ec);
    }

    segment seg;

    if(auto ec = create_segment(seg, ring)) {
        co_return hce::unexpected(ec);
    }

    auto offer = encode(offer_frame(seg, ring));

    if(auto ec = co_await tcp.send_all(offer)) {
        co_return hce::unexpected(ec);
    }

    std::array<std::byte, k_frame> raw{};
    auto n = co_await tcp.recv_all(raw);
    frame reply;

    if(auto ec = take_frame(n, raw, reply)) {
        co_return hce::unexpected(ec);
    }

    if(reply.kind == k_reject) {
        if(reply.status == 0) {
            co_return hce::unexpected(
                std::make_error_code(std::errc::connection_reset));
        }

        co_return hce::unexpected(std::error_code(
            static_cast<int>(reply.status),
            std::system_category()));
    }

    if(reply.kind != k_ack) {
        co_return hce::unexpected(
            std::make_error_code(std::errc::bad_message));
    }

    seg.unlink_name();
    auto st = std::make_shared<connection::state>();
    st->tcp = std::move(tcp);
    st->seg = std::move(seg);
    st->host = true;
    st->bind();

    if(!connection::state::arm_liveness(st)) {
        st->seg.reset();
        co_return hce::unexpected(
            std::make_error_code(std::errc::io_error));
    }

    co_return connection(std::move(st));
}

hce::co<hce::expected<connection, std::error_code>>
join(network::connection tcp) {
    if(auto ec = ensure_stream(tcp)) {
        co_return hce::unexpected(ec);
    }

    frame offer;
    std::array<std::byte, k_frame> raw{};
    auto n = co_await tcp.recv_all(raw);

    if(auto ec = take_frame(n, raw, offer)) {
        co_return hce::unexpected(ec);
    }

    std::error_code problem;

    if(offer.kind != k_offer || !name_ok(offer)) {
        problem = std::make_error_code(std::errc::bad_message);
    } else if(auto ec = check_ring(offer.ring_bytes)) {
        problem = ec;
    }

    segment seg;

    if(!problem) {
        problem = attach_segment(seg, offer);
    }

    auto reply = encode(reply_frame(
        problem ? k_reject : k_ack,
        problem));
    auto send_ec = co_await tcp.send_all(reply);

    if(problem) {
        co_return hce::unexpected(problem);
    }

    if(send_ec) {
        co_return hce::unexpected(send_ec);
    }

    auto st = std::make_shared<connection::state>();
    st->tcp = std::move(tcp);
    st->seg = std::move(seg);
    st->host = false;
    st->bind();

    if(!connection::state::arm_liveness(st)) {
        st->seg.reset();
        co_return hce::unexpected(
            std::make_error_code(std::errc::io_error));
    }

    co_return connection(std::move(st));
}

} //sharedmemory
} // hce
