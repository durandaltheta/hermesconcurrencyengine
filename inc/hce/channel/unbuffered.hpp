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
#include "hce/coroutine.hpp"
#include "hce/channel/base.hpp"

namespace hce {
namespace channel {

/// unbuffered interface implementation
template <typename T, typename LOCK=hce::spinlock, typename ALLOCATOR=hce::pool_allocator<T>>
struct unbuffered : public interface<T> {
    typedef T value_type;

    using lock_f = typename channel::lock_f;
    using unlock_f = typename channel::unlock_f;
    using cancellable_t = typename interface<T>::cancellable_t;

    unbuffered() {
    }

    unbuffered(const ALLOCATOR& allocator) :
        parked_send_(allocator),
        parked_recv_(allocator)
    {
    }

    unbuffered(const unbuffered<T,LOCK,ALLOCATOR>&) = delete;
    unbuffered(unbuffered<T,LOCK,ALLOCATOR>&&) = delete;

    inline virtual ~unbuffered(){ }

    unbuffered<T,LOCK,ALLOCATOR>& operator=(const unbuffered<T,LOCK,ALLOCATOR>&) = delete;
    unbuffered<T,LOCK,ALLOCATOR>& operator=(unbuffered<T,LOCK,ALLOCATOR>&&) = delete;

    static inline std::string info_name() {
        return "hce::channel::unbuffered";
    }

    inline std::string name() const {
        return unbuffered<T,LOCK,ALLOCATOR>::info_name();
    }

    inline const std::type_info& type_info() const {
        return typeid(unbuffered<T,LOCK,ALLOCATOR>);
    }

    inline int size() const {
        return 0;
    }

    inline int used() const {
        return 0;
    }

    inline bool closed() const {

        std::lock_guard<LOCK> lk(lk_);
        return closed_flag_;
    }

    inline void close() {
        std::lock_guard<LOCK> lk(lk_);
        if(!closed_flag_) [[likely]] {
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
            *this, detail::transfer(detail::pointer_send<const T&>,&s)));
    }

    inline awt<bool> send(T&& s) {
        return hce::awt<bool>(new send_interface(
            *this, detail::transfer(detail::pointer_send<T&&>,&s)));
    }

    inline awt<bool> recv(T& r) {
        return hce::awt<bool>(new recv_interface(*this, (void*)&r));
    }

    inline hce::yield<result> try_send(const T& s) {
        return try_send_(s);
    }

    inline hce::yield<result> try_send(T&& s) {
        return try_send_(std::move(s));
    }

    inline hce::yield<result> try_recv(T& r) {
        bool cancellable = false;

        std::unique_lock<LOCK> lk(lk_);

        do {
            if(closed_flag_) [[unlikely]] {
                return { result::closed };
            } else if(auto* awt = parked_send_.next(cancellable)) [[likely]] {
                if(cancellable) {
                    lk.unlock();

                    if(!static_cast<typename cancellable_impl::cancellable_base*>(awt)->acquire()) {
                        lk.lock();
                        awt->resume(nullptr);
                        continue; 
                    }  // yields don't need to relock here
                }

                awt->resume((void*)&r);

                // return an awaitable which immediately returns true
                return { result::success };
            } else [[unlikely]] { return { result::failure }; }
        } while(true);
    }

    lock_f get_lock_impl() override {
        return &unbuffered::lock_impl;
    }

    unlock_f get_unlock_impl() override {
        return &unbuffered::unlock_impl;
    }

    cancellable_t& cancellable() override {
        return cancellable_;
    }

private:
    static void lock_impl(base_interface& i) {
        static_cast<unbuffered&>(i).lk_.lock();
    }

    static void unlock_impl(base_interface& i) {
        static_cast<unbuffered&>(i).lk_.unlock();
    }

    typedef unbuffered<T,LOCK,ALLOCATOR> PARENT;

    struct send_interface :
        public detail::base_send_interface<LOCK>
    {
        send_interface(PARENT& p, detail::transfer tx) :
            detail::base_send_interface<LOCK>(p.lk_, tx),
            parent_(p)
        { 
            this->set_on_destroy(*this);
            this->set_on_ready(&send_interface::on_ready_impl);
        }

        static inline std::string info_name() {
            return unbuffered<T,LOCK,ALLOCATOR>::info_name() +
                   "::send_interface";
        };

        inline std::string name() const { return send_interface::info_name(); }

        static bool on_ready_impl(void* v) {
            auto self = (send_interface*)v;
            bool cancellable = false;

            do {
                if(self->parent_.closed_flag_) [[unlikely]] {
                    return true;
                } else if(auto* awt = self->parent_.parked_recv_.next(cancellable)) [[likely]] {
                    if(cancellable) {
                        self->parent_.lk_.unlock();

                        if(!static_cast<typename cancellable_impl::cancellable_base*>(awt)->acquire()) {
                            self->parent_.lk_.lock();
                            awt->resume(nullptr);
                            continue; 
                        } else {
                            self->parent_.lk_.lock();
                        }
                    }

                    awt->resume((void*)&(self->tx));
                    self->success = true;
                    return true;
                } else [[unlikely]] {
                    self->parent_.parked_send_.park(self);
                    return false;
                }
            } while(true);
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
            return unbuffered<T,LOCK,ALLOCATOR>::info_name() +
                   "::recv_interface";
        };

        inline std::string name() const { return recv_interface::info_name(); }

        static bool on_ready_impl(void* v) {
            auto self = (recv_interface*)v;
            bool cancellable = false;

            do {
                if(self->parent_.closed_flag_) [[unlikely]] {
                    return true;
                } else if(auto* awt = self->parent_.parked_send_.next(cancellable)) [[likely]] {
                    if(cancellable) {
                        self->parent_.lk_.unlock();

                        if(!static_cast<typename cancellable_impl::cancellable_base*>(awt)->acquire()) {
                            self->parent_.lk_.lock();
                            awt->resume(nullptr);
                            continue; 
                        } else {
                            self->parent_.lk_.lock();
                        }
                    }

                    awt->resume(self->destination);
                    self->success = true;
                    return true;
                } else [[unlikely]] {
                    self->parent_.parked_recv_.park(self);
                    return false;
                }
            } while(true);
        }

    private:
        PARENT& parent_;
    };

    template <typename U>
    inline hce::yield<result> try_send_(U&& s) {
        bool cancellable = false;

        std::unique_lock<LOCK> lk(lk_);

        do {
            if(closed_flag_) [[unlikely]] {
                return { result::closed };
            } else if(auto* awt = parked_recv_.next(cancellable)) [[likely]] {
                if(cancellable) {
                    lk.unlock();

                    if(!static_cast<typename cancellable_impl::cancellable_base*>(awt)->acquire()) {
                        lk.lock();
                        awt->resume(nullptr);
                        continue; 
                    }  // yields don't need to relock here
                }

                detail::transfer tx(detail::pointer_send<U>,&s);
                awt->resume((void*)(&tx));

                return { result::success };
            } else [[unlikely]] { return { result::failure }; }
        } while(true);
    }

    // cancellable operations implementation
    struct cancellable_impl : public cancellable_t {
        explicit cancellable_impl(unbuffered& parent) : parent_(parent) {}

        hce::awt<channel::result> send(const T& t, token& tk, const acquire& a) override {
            return hce::awt<channel::result>(new cancellable_send(
                parent_, detail::transfer(detail::pointer_send<const T&>, (void*)&t), a, &tk));
        }

        hce::awt<channel::result> send(T&& t, token& tk, const acquire& a) override {
            return hce::awt<channel::result>(new cancellable_send(
                parent_, detail::transfer(detail::pointer_send<T&&>, (void*)&t), a, &tk));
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
                if(m) [[likely]] {
                    self->result_ = channel::result::success;
                } else {
                    self->result_ = channel::result::failure;
                }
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
            cancellable_send(unbuffered& p, detail::transfer tx, const acquire& a, token* tk)
                : cancellable_base(p.lk_, true, a, tk), parent_(p), tx(tx)
            {
                this->set_on_ready(&cancellable_send::on_ready_impl);
                this->set_on_resume(&cancellable_send::on_resume_impl);
            }

            static void on_resume_impl(void* v, void* m) {
                auto self = (cancellable_send*)v;
                if(m) [[likely]] {
                    // m is the destination pointer from the matching recv
                    self->tx.send(static_cast<T*>(m));
                    self->result_ = channel::result::success;
                } else {
                    self->result_ = channel::result::failure;
                }
            }

            static bool on_ready_impl(void* v) {
                auto self = (cancellable_send*)v;
                bool cancellable = false;

                do {
                    if(self->parent_.closed_flag_) [[unlikely]] {
                        self->result_ = channel::result::closed;
                        return true;
                    } else if(auto* awt = self->parent_.parked_recv_.next(cancellable)) [[likely]] {
                        if(cancellable) {
                            self->parent_.lk_.unlock();

                            if(!static_cast<typename cancellable_impl::cancellable_base*>(awt)->acquire()) {
                                self->parent_.lk_.lock();
                                awt->resume(nullptr);
                                continue; 
                            } else {
                                self->parent_.lk_.lock();
                            }
                        }

                        awt->resume((void*)&(self->tx));
                        self->result_ = channel::result::success;
                        return true;
                    } else [[unlikely]] {
                        self->parent_.parked_send_.park_cancellable(self->node, self);
                        if (self->tk_) {
                            self->tk_->generation = self->node.generation;
                            self->tk_->value = reinterpret_cast<std::uintptr_t>(&self->node);
                        }
                        return false;
                    }
                } while(true);
            }

            unbuffered& parent_;
            detail::transfer tx;
        };

        struct cancellable_recv : public cancellable_base {
            cancellable_recv(unbuffered& p, void* dest, const acquire& a, token* tk)
                : cancellable_base(p.lk_, false, a, tk), parent_(p), destination(dest)
            {
                this->set_on_ready(&cancellable_recv::on_ready_impl);
                this->set_on_resume(&cancellable_recv::on_resume_impl);
            }

            static void on_resume_impl(void* v, void* m) {
                auto self = (cancellable_recv*)v;
                if(m) [[likely]] {
                    // m is the transfer from the matching send
                    static_cast<detail::transfer*>(m)->send(self->destination);
                    self->result_ = channel::result::success;
                } else {
                    self->result_ = channel::result::failure;
                }
            }

            static bool on_ready_impl(void* v) {
                auto self = (cancellable_recv*)v;
                bool cancellable = false;

                do {
                    if(self->parent_.closed_flag_) [[unlikely]] {
                        self->result_ = channel::result::closed;
                        return true;
                    } else if(auto* awt = self->parent_.parked_send_.next(cancellable)) [[likely]] {
                        if(cancellable) {
                            self->parent_.lk_.unlock();

                            if(!static_cast<typename cancellable_impl::cancellable_base*>(awt)->acquire()) {
                                self->parent_.lk_.lock();
                                awt->resume(nullptr);
                                continue; 
                            } else {
                                self->parent_.lk_.lock();
                            }
                        }

                        awt->resume(self->destination);
                        self->result_ = channel::result::success;
                        return true;
                    } else [[unlikely]] {
                        self->parent_.parked_recv_.park_cancellable(self->node, self);
                        if (self->tk_) {
                            self->tk_->generation = self->node.generation;
                            self->tk_->value = reinterpret_cast<std::uintptr_t>(&self->node);
                        }
                        return false;
                    }
                } while(true);
            }

            unbuffered& parent_;
            void* destination;
        };

        unbuffered& parent_;
    };

    mutable LOCK lk_;
    bool closed_flag_ = false;
    detail::dual_queue<ALLOCATOR> parked_send_;
    detail::dual_queue<ALLOCATOR> parked_recv_;
    cancellable_impl cancellable_{*this};
};

} // channel 
} // hce
