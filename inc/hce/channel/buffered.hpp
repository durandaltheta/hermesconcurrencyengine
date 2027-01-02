#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 
// c++
#include <typeinfo>
#include <mutex>
#include <functional>
#include <utility>
#include <vector>
#include <atomic>

// local
#include "hce/utility.hpp"
#include "hce/printable.hpp"
#include "hce/atomic.hpp"
#include "hce/alloc.hpp"
#include "hce/list.hpp"
#include "hce/circular_buffer.hpp"
#include "hce/coroutine.hpp"
#include "hce/channel/base.hpp"

namespace hce {
namespace channel {

/// buffered interface implementation
template <typename T, typename LOCK=hce::spinlock, typename ALLOCATOR=hce::pool_allocator<T>>
struct buffered : public interface<T> {
    typedef T value_type;

    using lock_f = typename channel::lock_f;
    using unlock_f = typename channel::unlock_f;
    using cancellable_t = typename interface<T>::cancellable_t;

    buffered(int sz) : 
        buf_(sz ? (size_t)sz : (size_t)1),
        parked_send_(),
        parked_recv_()
    { }

    buffered(int sz, const ALLOCATOR& allocator) : 
        buf_(sz ? (size_t)sz : (size_t)1),
        parked_send_(allocator),
        parked_recv_(allocator)
    { }

    buffered(const buffered<T,LOCK,ALLOCATOR>&) = delete;
    buffered(buffered<T,LOCK,ALLOCATOR>&&) = delete;

    inline virtual ~buffered(){ }

    buffered<T,LOCK,ALLOCATOR>& operator=(const buffered<T,LOCK,ALLOCATOR>&) = delete;
    buffered<T,LOCK,ALLOCATOR>& operator=(buffered<T,LOCK,ALLOCATOR>&&) = delete;

    static inline std::string info_name() { return "hce::channel::buffered"; }

    inline std::string name() const { 
        return buffered<T,LOCK,ALLOCATOR>::info_name(); 
    }

    inline const std::type_info& type_info() const {
        return typeid(buffered<T,LOCK,ALLOCATOR>); 
    }

    inline int size() const {
        std::lock_guard<LOCK> lk(lk_);
        return (int)buf_.size();
    }

    inline int used() const {
        std::lock_guard<LOCK> lk(lk_);
        return (int)buf_.used();
    }

    inline bool closed() const {
        std::lock_guard<LOCK> lk(lk_);
        return closed_flag_;
    }

    inline void close() {
        std::lock_guard<LOCK> lk(lk_);

        if(!closed_flag_) [[unlikely]] {
            closed_flag_ = true;

            parked_send_.drain([](hce::awaitable::interface* awt) {
                awt->resume(nullptr);
            });
            parked_recv_.drain([](hce::awaitable::interface* awt) {
                awt->resume(nullptr);
            });
        }
    }

    inline awt<bool> send(const T& s) {
        return hce::awt<bool>(new send_interface(
            *this, detail::transfer(detail::circular_buffer_send<const T&>,(void*)&s)));
    }

    inline awt<bool> send(T&& s) {
        return hce::awt<bool>(new send_interface(
            *this, detail::transfer(detail::circular_buffer_send<T&&>,(void*)&s)));
    }

    inline awt<bool> recv(T& r) {
        return hce::awt<bool>(new recv_interface(*this, (void*)&r));
    }

    inline hce::yield<result> try_send(const T& t) {
        return try_send_(t);
    }

    inline hce::yield<result> try_send(T&& t) {
        return try_send_(std::move(t));
    }

    /**
     Buffered receives will succeed, even if the channel is closed, as long 
     as values are available for retrieval from the internal buffer.
     */
    inline hce::yield<result> try_recv(T& r) {
        std::unique_lock<LOCK> lk(lk_);

        if(buf_.empty()) [[unlikely]] {
            if(closed_flag_) [[unlikely]] { 
                return { result::closed }; 
            } else [[likely]] { 
                return { result::failure }; 
            }
        } else [[likely]] {
            r = std::move(buf_.front());
            buf_.pop();

            wake_parked_sender(lk_);

            // return an awaitable which immediately returns true
            return { result::success }; 
        }
    }

    lock_f get_lock_impl() override {
        return &buffered::lock_impl;
    }

    unlock_f get_unlock_impl() override {
        return &buffered::unlock_impl;
    }

    cancellable_t& cancellable() override {
        return cancellable_;
    }

private:
    typedef buffered<T,LOCK,ALLOCATOR> PARENT;

    struct send_interface : public detail::base_send_interface<LOCK> {
        send_interface(PARENT& p, detail::transfer tx) :
            detail::base_send_interface<LOCK>(p.lk_, tx),
            parent_(p)
        { 
            this->set_on_destroy(*this);
            this->set_on_ready(&send_interface::on_ready_impl);
        }

        static inline std::string info_name() {
            return buffered<T,LOCK,ALLOCATOR>::info_name() + 
                   "::send_interface";
        };

        inline std::string name() const { return send_interface::info_name(); }

        static bool on_ready_impl(void* v) {
            auto self = (send_interface*)v;
            if(self->parent_.closed_flag_) [[unlikely]] {
                return false;
            } else if(self->parent_.buf_.full()) [[unlikely]] {
                self->parent_.parked_send_.park(self);
                return false;
            } else [[likely]] {
                self->tx.send(&(self->parent_.buf_));
                self->success = true;

                self->parent_.wake_parked_receiver(self->parent_.lk_);

                return true;
            }
        }

    private:
        PARENT& parent_;
    };

    struct recv_interface : public detail::base_recv_interface<LOCK> {
        recv_interface(PARENT& p, void* destination) :
            detail::base_recv_interface<LOCK>(p.lk_, destination),
            parent_(p)
        { 
            this->set_on_destroy(*this);
            this->set_on_ready(&recv_interface::on_ready_impl);
        }

        static inline std::string info_name() {
            return buffered<T,LOCK,ALLOCATOR>::info_name() + 
                   "::recv_interface";
        };

        inline std::string name() const { return recv_interface::info_name(); }

        static bool on_ready_impl(void* v) {
            auto self = (recv_interface*)v;
            if(self->parent_.buf_.empty()) [[unlikely]] {
                if(self->parent_.closed_flag_ ) [[unlikely]] {
                    return true;
                } else [[likely]] {
                    self->parent_.parked_recv_.park(self);
                    return false;
                }
            } else [[likely]] {
                detail::transfer tx(detail::circular_buffer_recv<T>,&(self->parent_.buf_));
                tx.send(self->destination);
                self->success = true;

                self->parent_.wake_parked_sender(self->parent_.lk_);

                return true;
            }
        }

    private:
        PARENT& parent_;
    };

    template <typename U>
    inline hce::yield<result> try_send_(U&& s) {
        std::unique_lock<LOCK> lk(lk_);

        if(closed_flag_) [[unlikely]] { 
            return { result::closed }; 
        } else if(!buf_.full()) [[likely]] {
            buf_.push(std::forward<U>(s));

            wake_parked_receiver(lk_);

            return { result::success }; 
        } else [[unlikely]] { 
            return { result::failure }; 
        }
    }

    /**
     Hand a freed buffer slot to the oldest parked sender, if any.
     A cancellable sender is acquired outside the lock, following the same
     rules as the unbuffered channel: if acquire() fails the sender is resumed
     with nullptr and the next candidate is tried. The lock is held on entry
     and on return.
     */
    void wake_parked_sender(LOCK& lk) {
        bool cancellable = false;

        while(auto* awt = parked_send_.next(cancellable)) {
            if(cancellable) {
                lk.unlock();

                if(!static_cast<typename cancellable_impl::cancellable_base*>(awt)->acquire()) {
                    lk.lock();
                    awt->resume(nullptr);
                    continue;
                }

                lk.lock();

                if(closed_flag_) [[unlikely]] {
                    // closed while unlocked; close() could not see this sender
                    awt->resume(nullptr);
                    return;
                } else if(buf_.full()) [[unlikely]] {
                    // another sender used the freed slot while unlocked
                    repark_front(parked_send_, awt);
                    return;
                }
            }

            awt->resume((void*)&buf_);
            return;
        }
    }

    /**
     Hand a buffered value to the oldest parked receiver, if any.
     A cancellable receiver is acquired outside the lock, following the same
     rules as the unbuffered channel: if acquire() fails the receiver is
     resumed with nullptr and the next candidate is tried. The lock is held on
     entry and on return.
     */
    void wake_parked_receiver(LOCK& lk) {
        bool cancellable = false;

        while(auto* awt = parked_recv_.next(cancellable)) {
            if(cancellable) {
                lk.unlock();

                if(!static_cast<typename cancellable_impl::cancellable_base*>(awt)->acquire()) {
                    lk.lock();
                    awt->resume(nullptr);
                    continue;
                }

                lk.lock();

                if(buf_.empty()) [[unlikely]] {
                    // another receiver took the value while unlocked
                    if(closed_flag_) [[unlikely]] {
                        awt->resume(nullptr);
                    } else {
                        repark_front(parked_recv_, awt);
                    }
                    return;
                }
            }

            detail::transfer tx(detail::circular_buffer_recv<T>, &buf_);
            awt->resume((void*)&tx);
            return;
        }
    }

    static void lock_impl(base_interface& i) {
        static_cast<buffered&>(i).lk_.lock();
    }

    static void unlock_impl(base_interface& i) {
        static_cast<buffered&>(i).lk_.unlock();
    }

    // cancellable operations (simplified; parks in intrusive list)
    struct cancellable_impl : public cancellable_t {
        explicit cancellable_impl(buffered& parent) : parent_(parent) {}

        hce::awt<channel::result> send(const T& t, token& tk, const acquire& a) override {
            return hce::awt<channel::result>(new cancellable_send(
                parent_, detail::transfer(detail::circular_buffer_send<const T&>, (void*)&t), a, &tk));
        }

        hce::awt<channel::result> send(T&& t, token& tk, const acquire& a) override {
            return hce::awt<channel::result>(new cancellable_send(
                parent_, detail::transfer(detail::circular_buffer_send<T&&>, (void*)&t), a, &tk));
        }

        hce::awt<channel::result> recv(T& t, token& tk, const acquire& a) override {
            return hce::awt<channel::result>(new cancellable_recv(parent_, &t, a, &tk));
        }

        bool cancel(const token& tk) override {
            if (!tk.value) return false;
            auto* n = reinterpret_cast<detail::parked_cancellable_node*>(tk.value);
            std::lock_guard<LOCK> lk(parent_.lk_);
            if (n->generation != tk.generation || !n->hook.embedded()) {
                return false;
            }
            auto* impl = static_cast<cancellable_base*>(n->awt);
            if (impl->is_send) {
                parent_.parked_send_.intrusive.erase(n->hook);
            } else {
                parent_.parked_recv_.intrusive.erase(n->hook);
            }
            impl->resume(nullptr);
            return true;
        }

    public:
        struct cancellable_base : public acquireable<
            hce::awaitable::lockable<LOCK, hce::awt_interface<channel::result>>> {
            cancellable_base(LOCK& lk, bool send, const acquire& a, token* tk)
                : acquireable<
                    hce::awaitable::lockable<LOCK, hce::awt_interface<channel::result>>>(
                    a,
                    lk,
                    hce::awaitable::await::policy::defer,
                    hce::awaitable::resume::policy::no_lock),
                  is_send(send),
                  tk_(tk)
            {
                this->set_on_resume(&cancellable_base::on_resume_impl);
                this->set_get_result(&cancellable_base::get_result_impl);
                this->set_on_destroy(*this);
            }

            static void on_resume_impl(void* v, void* m) {
                auto self = (cancellable_base*)v;
                self->result_ = m ? channel::result::success : channel::result::failure;
            }

            static channel::result get_result_impl(void* v) {
                return ((cancellable_base*)v)->result_;
            }

            detail::parked_cancellable_node node;
            bool is_send;
            token* tk_ = nullptr;
            channel::result result_ = channel::result::failure;
        };

        struct cancellable_send : public cancellable_base {
            cancellable_send(buffered& p, detail::transfer tx, const acquire& a, token* tk)
                : cancellable_base(p.lk_, true, a, tk), parent_(p), tx(tx)
            {
                this->set_on_ready(&cancellable_send::on_ready_impl);
                this->set_on_resume(&cancellable_send::on_resume_impl);
            }

            static void on_resume_impl(void* v, void* m) {
                auto self = (cancellable_send*)v;
                if(m) [[likely]] {
                    self->tx.send(static_cast<T*>(m));
                    self->result_ = channel::result::success;
                } else {
                    self->result_ = channel::result::failure;
                }
            }

            static bool on_ready_impl(void* v) {
                auto self = (cancellable_send*)v;
                if(self->parent_.closed_flag_) [[unlikely]] {
                    self->result_ = channel::result::closed;
                    return true;
                } else if(self->parent_.buf_.full()) [[unlikely]] {
                    self->parent_.parked_send_.park_cancellable(self->node, self);
                    if (self->tk_) {
                        self->tk_->generation = self->node.generation;
                        self->tk_->value = reinterpret_cast<std::uintptr_t>(&self->node);
                    }
                    return false;
                } else [[likely]] {
                    self->tx.send(&(self->parent_.buf_));
                    self->result_ = channel::result::success;
                    self->parent_.wake_parked_receiver(self->parent_.lk_);
                    return true;
                }
            }

            buffered& parent_;
            detail::transfer tx;
        };

        struct cancellable_recv : public cancellable_base {
            cancellable_recv(buffered& p, void* dest, const acquire& a, token* tk)
                : cancellable_base(p.lk_, false, a, tk), parent_(p), destination(dest)
            {
                this->set_on_ready(&cancellable_recv::on_ready_impl);
                this->set_on_resume(&cancellable_recv::on_resume_impl);
            }

            static void on_resume_impl(void* v, void* m) {
                auto self = (cancellable_recv*)v;
                if(m) [[likely]] {
                    static_cast<detail::transfer*>(m)->send(self->destination);
                    self->result_ = channel::result::success;
                } else {
                    self->result_ = channel::result::failure;
                }
            }

            static bool on_ready_impl(void* v) {
                auto self = (cancellable_recv*)v;
                if(self->parent_.buf_.empty()) [[unlikely]] {
                    if(self->parent_.closed_flag_) [[unlikely]] {
                        self->result_ = channel::result::closed;
                        return true;
                    } else [[likely]] {
                        self->parent_.parked_recv_.park_cancellable(self->node, self);
                        if (self->tk_) {
                            self->tk_->generation = self->node.generation;
                            self->tk_->value = reinterpret_cast<std::uintptr_t>(&self->node);
                        }
                        return false;
                    }
                } else [[likely]] {
                    detail::transfer tx(detail::circular_buffer_recv<T>, &(self->parent_.buf_));
                    tx.send(self->destination);
                    self->result_ = channel::result::success;
                    self->parent_.wake_parked_sender(self->parent_.lk_);
                    return true;
                }
            }

            buffered& parent_;
            void* destination;
        };

        buffered& parent_;
    };

    /**
     Put a cancellable awaitable, previously taken with next(), back at the
     front of its parked queue, keeping its place in line and its token valid.
     Used when the buffer state changed while the lock was released for
     acquire(), so the awaitable cannot proceed yet.
     */
    template <typename QUEUE>
    static void repark_front(QUEUE& q, hce::awaitable::interface* awt) {
        auto* c = static_cast<typename cancellable_impl::cancellable_base*>(awt);
        c->node.hook.set_parent(&c->node);
        q.intrusive.push_front(c->node.hook);
    }

    mutable LOCK lk_;
    bool closed_flag_ = false;
    hce::circular_buffer<T> buf_;
    detail::dual_queue<ALLOCATOR> parked_send_;
    detail::dual_queue<ALLOCATOR> parked_recv_;
    cancellable_impl cancellable_{*this};
};

} // channel 
} // hce
