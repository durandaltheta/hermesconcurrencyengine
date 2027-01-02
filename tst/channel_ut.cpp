//SPDX-License-Identifier: Apache-2.0
//Author: Blayne Dennis 
#include <mutex>
#include <thread>
#include <chrono>
#include <atomic>
#include <vector>
#include <string>
#include <functional>

#include "hce/atomic.hpp"
#include "hce/core.hpp"
#include "hce/logging.hpp"
#include "hce/channel.hpp"

#include <gtest/gtest.h>  
#include "test_helpers.hpp"

namespace test {
namespace channel {

template <typename T>
void context_construct_capacity_T() {
    std::string fname = hce::type::templatize<T>("context_construct_capacity_T");

    {
        HCE_INFO_FUNCTION_BODY(fname, "unbuffered spinlock");
        hce::chan<T> ch; 
        ASSERT_FALSE(ch);
        auto ctx = std::make_shared<hce::channel::unbuffered<T,hce::spinlock>>();
        ch.context() = ctx;
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unbuffered<T,hce::spinlock>));
        ASSERT_EQ(ctx, ch.context());

        ch.construct(0);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unbuffered<T,hce::spinlock>));
        ASSERT_NE(ctx, ch.context());
        ASSERT_EQ(0,ch.size());

        auto ctx2 = ch.context();
        ch.template construct<hce::spinlock>(0);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unbuffered<T,hce::spinlock>));
        ASSERT_NE(ctx, ch.context());
        ASSERT_NE(ctx2, ch.context());
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "unbuffered lockfree");
        hce::chan<T> ch; 
        ASSERT_FALSE(ch);
        auto ctx = std::make_shared<hce::channel::unbuffered<T,hce::lockfree>>();
        ch.context() = ctx;
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unbuffered<T,hce::lockfree>));
        ASSERT_EQ(ctx, ch.context());
        ASSERT_EQ(0,ch.size());

        ch.template construct<hce::lockfree>(0);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unbuffered<T,hce::lockfree>));
        ASSERT_NE(ctx, ch.context());
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "unbuffered std::mutex");
        hce::chan<T> ch; 
        ASSERT_FALSE(ch);
        auto ctx = std::make_shared<hce::channel::unbuffered<T,std::mutex>>();
        ch.context() = ctx;
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unbuffered<T,std::mutex>));
        ASSERT_EQ(ctx, ch.context());
        ASSERT_EQ(0,ch.size());

        ch.template construct<std::mutex>(0);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unbuffered<T,std::mutex>));
        ASSERT_NE(ctx, ch.context());
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "buffered spinlock size 1");
        hce::chan<T> ch; 
        ASSERT_FALSE(ch);
        auto ctx = std::make_shared<hce::channel::buffered<T,hce::spinlock>>(1);
        ch.context() = ctx;
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::buffered<T,hce::spinlock>));
        ASSERT_EQ(ctx, ch.context());

        ch.template construct<hce::spinlock>(1);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::buffered<T,hce::spinlock>));
        ASSERT_NE(ctx, ch.context());
        ASSERT_EQ(1,ch.size());

        auto ctx2 = ch.context();
        ch.template construct<hce::spinlock>(1337);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::buffered<T,hce::spinlock>));
        ASSERT_NE(ctx, ch.context());
        ASSERT_NE(ctx2, ch.context());
        ASSERT_EQ(1337,ch.size());
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "buffered lockfree size 1");
        hce::chan<T> ch; 
        ASSERT_FALSE(ch);
        auto ctx = std::make_shared<hce::channel::buffered<T,hce::lockfree>>(1);
        ch.context() = ctx;
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::buffered<T,hce::lockfree>));
        ASSERT_EQ(ctx, ch.context());

        ch.template construct<hce::lockfree>(1);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::buffered<T,hce::lockfree>));
        ASSERT_NE(ctx, ch.context());
        ASSERT_EQ(1,ch.size());

        ch.template construct<hce::lockfree>(1337);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::buffered<T,hce::lockfree>));
        ASSERT_NE(ctx, ch.context());
        ASSERT_EQ(1337,ch.size());
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "buffered std::mutex size 1");
        hce::chan<T> ch; 
        ASSERT_FALSE(ch);
        auto ctx = std::make_shared<hce::channel::buffered<T,std::mutex>>(1);
        ch.context() = ctx;
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::buffered<T,std::mutex>));
        ASSERT_EQ(ctx, ch.context());

        ch.template construct<std::mutex>(1);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::buffered<T,std::mutex>));
        ASSERT_NE(ctx, ch.context());
        ASSERT_EQ(1,ch.size());

        ch.template construct<std::mutex>(1337);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::buffered<T,std::mutex>));
        ASSERT_NE(ctx, ch.context());
        ASSERT_EQ(1337,ch.size());
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "unlimited spinlock size 1");
        hce::chan<T> ch; 
        ASSERT_FALSE(ch);
        auto ctx = std::make_shared<hce::channel::unlimited<T,hce::spinlock>>(-1);
        ch.context() = ctx;
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unlimited<T,hce::spinlock>));
        ASSERT_EQ(ctx, ch.context());

        ch.template construct<hce::spinlock>(-1);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unlimited<T,hce::spinlock>));
        ASSERT_NE(ctx, ch.context());
        ASSERT_EQ(-1,ch.size());

        auto ctx2 = ch.context();
        ch.template construct<hce::spinlock>(-1337);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unlimited<T,hce::spinlock>));
        ASSERT_NE(ctx, ch.context());
        ASSERT_NE(ctx2, ch.context());
        ASSERT_EQ(-1,ch.size());
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "unlimited lockfree size 1");
        hce::chan<T> ch; 
        ASSERT_FALSE(ch);
        auto ctx = std::make_shared<hce::channel::unlimited<T,hce::lockfree>>(-1);
        ch.context() = ctx;
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unlimited<T,hce::lockfree>));
        ASSERT_EQ(ctx, ch.context());

        ch.template construct<hce::lockfree>(-1);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unlimited<T,hce::lockfree>));
        ASSERT_NE(ctx, ch.context());
        ASSERT_EQ(-1,ch.size());

        ch.template construct<hce::lockfree>(-1337);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unlimited<T,hce::lockfree>));
        ASSERT_NE(ctx, ch.context());
        ASSERT_EQ(-1,ch.size());
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "unlimited std::mutex size 1");
        hce::chan<T> ch; 
        ASSERT_FALSE(ch);
        auto ctx = std::make_shared<hce::channel::unlimited<T,std::mutex>>(-1);
        ch.context() = ctx;
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unlimited<T,std::mutex>));
        ASSERT_EQ(ctx, ch.context());

        ch.template construct<std::mutex>(-1);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unlimited<T,std::mutex>));
        ASSERT_NE(ctx, ch.context());
        ASSERT_EQ(-1,ch.size());

        ch.template construct<std::mutex>(-1337);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unlimited<T,std::mutex>));
        ASSERT_NE(ctx, ch.context());
        ASSERT_EQ(-1,ch.size());
    }
}

}
}

TEST(channel, context_construct_capacity) {
    test::channel::context_construct_capacity_T<int>();
    test::channel::context_construct_capacity_T<unsigned int>();
    test::channel::context_construct_capacity_T<size_t>();
    test::channel::context_construct_capacity_T<float>();
    test::channel::context_construct_capacity_T<double>();
    test::channel::context_construct_capacity_T<char>();
    test::channel::context_construct_capacity_T<void*>();
    test::channel::context_construct_capacity_T<std::string>();
    test::channel::context_construct_capacity_T<test::CustomObject>();
}

namespace test {
namespace channel {

template <typename T>
void make_capacity_T() {
    std::string fname = hce::type::templatize<T>("make_capacity_T");

    {
        HCE_INFO_FUNCTION_BODY(fname, "unbuffered spinlock");
        hce::chan<T> ch; 
        ASSERT_FALSE(ch);
        ch = hce::chan<T>::make();
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unbuffered<T,hce::spinlock>));

        ch = hce::chan<T>::template make<hce::spinlock>();
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unbuffered<T,hce::spinlock>));
        ASSERT_EQ(ch.size(),0);

        ch = hce::chan<T>::template make<hce::spinlock>(0);
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unbuffered<T,hce::spinlock>));
        ASSERT_EQ(ch.size(),0);
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "unbuffered lockfree");
        hce::chan<T> ch; 
        ASSERT_FALSE(ch);
        ch = hce::chan<T>::template make<hce::lockfree>();
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unbuffered<T,hce::lockfree>));

        ch = hce::chan<T>::template make<hce::lockfree>(0);
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unbuffered<T,hce::lockfree>));
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "unbuffered std::mutex");
        hce::chan<T> ch; 
        ASSERT_FALSE(ch);
        ch = hce::chan<T>::template make<std::mutex>();
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unbuffered<T,std::mutex>));
        ASSERT_EQ(ch.size(),0);
        
        ch = hce::chan<T>::template make<std::mutex>(0);
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unbuffered<T,std::mutex>));
        ASSERT_EQ(ch.size(),0);
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "buffered spinlock size 1");
        hce::chan<T> ch; 
        ASSERT_FALSE(ch);
        ch = hce::chan<T>::template make<hce::spinlock>(1);
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::buffered<T,hce::spinlock>));
        ASSERT_EQ(ch.size(),1);

        ch = hce::chan<T>::template make<hce::spinlock>(1337);
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::buffered<T,hce::spinlock>));
        ASSERT_EQ(ch.size(),1337);
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "buffered lockfree size 1");
        hce::chan<T> ch; 
        ASSERT_FALSE(ch);
        ch = hce::chan<T>::template make<hce::lockfree>(1);
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::buffered<T,hce::lockfree>));
        ASSERT_EQ(ch.size(),1);

        ch = hce::chan<T>::template make<hce::lockfree>(1337);
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::buffered<T,hce::lockfree>));
        ASSERT_EQ(ch.size(),1337);
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "buffered std::mutex size 1");
        hce::chan<T> ch; 
        ASSERT_FALSE(ch);
        ch = hce::chan<T>::template make<std::mutex>(1);
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::buffered<T,std::mutex>));
        ASSERT_EQ(ch.size(),1);

        ch = hce::chan<T>::template make<std::mutex>(1337);
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::buffered<T,std::mutex>));
        ASSERT_EQ(ch.size(),1337);
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "unlimited spinlock size 1");
        hce::chan<T> ch; 
        ASSERT_FALSE(ch);
        ch = hce::chan<T>::template make<hce::spinlock>(-1);
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unlimited<T,hce::spinlock>));
        ASSERT_EQ(ch.size(),-1);

        ch = hce::chan<T>::template make<hce::spinlock>(-1337);
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unlimited<T,hce::spinlock>));
        ASSERT_EQ(ch.size(),-1);
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "unlimited lockfree size 1");
        hce::chan<T> ch; 
        ASSERT_FALSE(ch);
        ch = hce::chan<T>::template make<hce::lockfree>(-1);
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unlimited<T,hce::lockfree>));
        ASSERT_EQ(ch.size(),-1);

        ch = hce::chan<T>::template make<hce::lockfree>(-1337);
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unlimited<T,hce::lockfree>));
        ASSERT_EQ(ch.size(),-1);
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "unlimited std::mutex size 1");
        hce::chan<T> ch; 
        ASSERT_FALSE(ch);
        ch = hce::chan<T>::template make<std::mutex>(-1);
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unlimited<T,std::mutex>));
        ASSERT_EQ(ch.size(),-1);

        ch = hce::chan<T>::template make<std::mutex>(-1337);
        ASSERT_TRUE(ch);
        ASSERT_EQ(ch.type_info(), typeid(hce::channel::unlimited<T,std::mutex>));
        ASSERT_EQ(ch.size(),-1);
    }
}

}
}

TEST(channel, make_capacity) {
    test::channel::make_capacity_T<int>();
    test::channel::make_capacity_T<unsigned int>();
    test::channel::make_capacity_T<size_t>();
    test::channel::make_capacity_T<float>();
    test::channel::make_capacity_T<double>();
    test::channel::make_capacity_T<char>();
    test::channel::make_capacity_T<void*>();
    test::channel::make_capacity_T<std::string>();
    test::channel::make_capacity_T<test::CustomObject>();
}

namespace test {
namespace channel {

template <typename T>
hce::co<void> co_store_recv_till_close_return_void(hce::chan<T> ch, test::queue<T>& q) {
    T t;

    while(co_await ch.recv(t)) { 
        q.push(std::move(t)); 
    }
}

template <typename T>
hce::co<void> co_send_count_and_close_return_void(hce::chan<T> ch, size_t count) {
    for(; count>0; --count) {
        co_await ch.send((T)test::init<T>(count));
    }

    ch.close();
}

template <typename T>
size_t send_recv_close_T(const size_t count) {
    std::string fname = hce::type::templatize<T>("send_recv_close_T");
    size_t success_count=0;

    {
        HCE_INFO_FUNCTION_BODY(fname, "thread to thread");
        auto test = [&](hce::chan<T> ch) {
            test::queue<T> q;

            std::thread thd([](hce::chan<T> ch, test::queue<T>& q){
                T t;
                while(ch.recv(t)) { 
                    q.push(std::move(t)); 
                }
            },ch,std::ref(q));

            for(size_t i=count; i>0; --i) {
                ch.send((T)test::init<T>(i));
            }

            for(size_t i=count; i>0; --i) {
                ASSERT_EQ((T)test::init<T>(i), q.pop());
            }

            ch.close();
            thd.join();

            ++success_count;
        };

        test(hce::chan<T>::make());
        test(hce::chan<T>::make(1));
        test(hce::chan<T>::make(count));
        test(hce::chan<T>::make(-1));

        // std::mutex
        test(hce::chan<T>::template make<std::mutex>());
        test(hce::chan<T>::template make<std::mutex>(1));
        test(hce::chan<T>::template make<std::mutex>(count));
        test(hce::chan<T>::template make<std::mutex>(-1));
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "thread to coroutine");
        auto test = [&](hce::chan<T> ch) {
            test::queue<T> q;
            auto lf = hce::scheduler::make();
            std::shared_ptr<hce::scheduler> sch = lf->get_scheduler();
            auto awt = sch->schedule(test::channel::co_store_recv_till_close_return_void(ch,q));

            for(size_t i=count; i>0; --i) {
                ch.send((T)test::init<T>(i));
            }

            for(size_t i=count; i>0; --i) {
                ASSERT_EQ((T)test::init<T>(i), q.pop());
            }

            ch.close();

            ++success_count;
        };

        test(hce::chan<T>::make());
        test(hce::chan<T>::make(1));
        test(hce::chan<T>::make(count));
        test(hce::chan<T>::make(-1));

        // std::mutex
        test(hce::chan<T>::template make<std::mutex>());
        test(hce::chan<T>::template make<std::mutex>(1));
        test(hce::chan<T>::template make<std::mutex>(count));
        test(hce::chan<T>::template make<std::mutex>(-1));
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "coroutine to thread");
        auto test = [&](hce::chan<T> ch){
            auto lf = hce::scheduler::make();
            std::shared_ptr<hce::scheduler> sch = lf->get_scheduler();
            auto awt = sch->schedule(test::channel::co_send_count_and_close_return_void(ch,count));

            T t;

            for(size_t i=count; i>0; --i) {
                ASSERT_TRUE((bool)ch.recv(t));
                ASSERT_EQ((T)test::init<T>(i), t);
            }

            ++success_count;
        };

        test(hce::chan<T>::make());
        test(hce::chan<T>::make(1));
        test(hce::chan<T>::make(count));
        test(hce::chan<T>::make(-1));

        // std::mutex
        test(hce::chan<T>::template make<std::mutex>());
        test(hce::chan<T>::template make<std::mutex>(1));
        test(hce::chan<T>::template make<std::mutex>(count));
        test(hce::chan<T>::template make<std::mutex>(-1));
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "coroutine to coroutine");
        auto test = [&](hce::chan<T> ch){
            test::queue<T> q;
            auto lf = hce::scheduler::make();
            std::shared_ptr<hce::scheduler> sch = lf->get_scheduler();
            auto awt = sch->schedule(test::channel::co_send_count_and_close_return_void(ch,count));
            auto awt2 = sch->schedule(test::channel::co_store_recv_till_close_return_void(ch,q));

            for(size_t i=count; i>0; --i) {
                ASSERT_EQ((T)test::init<T>(i), q.pop());
            }

            ++success_count;
        };

        test(hce::chan<T>::make());
        test(hce::chan<T>::make(1));
        test(hce::chan<T>::make(count));
        test(hce::chan<T>::make(-1));

        // lockfree 
        test(hce::chan<T>::template make<hce::lockfree>());
        test(hce::chan<T>::template make<hce::lockfree>(1));
        test(hce::chan<T>::template make<hce::lockfree>(count));
        test(hce::chan<T>::template make<hce::lockfree>(-1));

        // std::mutex
        test(hce::chan<T>::template make<std::mutex>());
        test(hce::chan<T>::template make<std::mutex>(1));
        test(hce::chan<T>::template make<std::mutex>(count));
        test(hce::chan<T>::template make<std::mutex>(-1));
    }
            
    return success_count;
}

template <typename T>
hce::co<void> co_store_recv_interrupt_with_close_return_void(hce::chan<T> ch, test::queue<T>& q) {
    q.push((T)test::init<T>(0));

    T t;
    while(co_await ch.recv(t)) { 
        q.push((T)test::init<T>(1));
    }

    q.push((T)test::init<T>(2));
}

template <typename T>
hce::co<void> co_send_count_interrupt_with_close_return_void(hce::chan<T> ch) {
    ch.close();
    co_return;
}

template <typename T>
size_t send_recv_interrupt_with_close_T(const size_t count) {
    std::string fname = hce::type::templatize<T>("send_recv_interrupt_with_close_T");
    size_t success_count=0;

    {
        HCE_INFO_FUNCTION_BODY(fname, "thread to thread");
        auto test = [&](hce::chan<T> ch) {
            test::queue<T> q;

            std::thread thd([](hce::chan<T> ch, test::queue<T>& q){
                T t;
                q.push((T)test::init<T>(0));

                while(ch.recv(t)) {
                    q.push((T)test::init<T>(1)); 
                }

                q.push((T)test::init<T>(2));
            },ch,std::ref(q));

            ch.close();

            ASSERT_EQ((T)test::init<T>(0), q.pop());
            ASSERT_EQ((T)test::init<T>(2), q.pop());

            ch.close();
            thd.join();
        };

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::make());
        }

        ++success_count;

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::make(1));
        }

        ++success_count;

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::make(count));
        }

        ++success_count;

        // std::mutex
        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::template make<std::mutex>());
        }

        ++success_count;

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::template make<std::mutex>(1));
        }

        ++success_count;

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::template make<std::mutex>(count));
        }

        ++success_count;
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "thread to coroutine");
        auto test = [&](hce::chan<T> ch) {
            test::queue<T> q;
            auto lf = hce::scheduler::make();
            std::shared_ptr<hce::scheduler> sch = lf->get_scheduler();
            auto awt = sch->schedule(test::channel::co_store_recv_interrupt_with_close_return_void(ch,q));

            ch.close();

            ASSERT_EQ((T)test::init<T>(0), q.pop());
            ASSERT_EQ((T)test::init<T>(2), q.pop());
        };

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::make());
        }

        ++success_count;

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::make(1));
        }

        ++success_count;

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::make(count));
        }

        ++success_count;

        // std::mutex
        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::template make<std::mutex>());
        }

        ++success_count;

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::template make<std::mutex>(1));
        }

        ++success_count;

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::template make<std::mutex>(count));
        }

        ++success_count;
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "coroutine to thread");
        auto test = [&](hce::chan<T> ch){
            auto lf = hce::scheduler::make();
            std::shared_ptr<hce::scheduler> sch = lf->get_scheduler();
            auto awt = sch->schedule(test::channel::co_send_count_interrupt_with_close_return_void(ch));

            T t;
            ASSERT_FALSE((bool)ch.recv(t));
        };

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::make());
        }

        ++success_count;

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::make(1));
        }

        ++success_count;

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::make(count));
        }

        ++success_count;

        // std::mutex
        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::template make<std::mutex>());
        }

        ++success_count;

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::template make<std::mutex>(1));
        }

        ++success_count;

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::template make<std::mutex>(count));
        }

        ++success_count;
    }

    {
        HCE_INFO_FUNCTION_BODY(fname, "coroutine to coroutine");
        auto test = [&](hce::chan<T> ch){
            test::queue<T> q;
            auto lf = hce::scheduler::make();
            std::shared_ptr<hce::scheduler> sch = lf->get_scheduler();
            auto awt = sch->schedule(test::channel::co_store_recv_interrupt_with_close_return_void(ch,q));
            auto awt2 = sch->schedule(test::channel::co_send_count_interrupt_with_close_return_void(ch));

            ASSERT_EQ((T)test::init<T>(0), q.pop());
            ASSERT_EQ((T)test::init<T>(2), q.pop());
        };

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::make());
        }

        ++success_count;

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::make(1));
        }

        ++success_count;

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::make(count));
        }

        ++success_count;

        // lockfree 
        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::template make<hce::lockfree>());
        }

        ++success_count;

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::template make<hce::lockfree>(1));
        }

        ++success_count;

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::template make<hce::lockfree>(count));
        }

        ++success_count;

        // std::mutex
        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::template make<std::mutex>());
        }

        ++success_count;

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::template make<std::mutex>(1));
        }

        ++success_count;

        for(size_t i=count; i>0; --i) {
            test(hce::chan<T>::template make<std::mutex>(count));
        }

        ++success_count;
    }

    return success_count;
}

}
}

TEST(channel, send_recv_close) {
    size_t success_count = 0;
    const size_t expected = 36;

    // count of sends and receives
    auto test = [&](const size_t count) {
        ASSERT_EQ(expected, test::channel::send_recv_close_T<int>(count));
        ASSERT_EQ(expected, test::channel::send_recv_close_T<unsigned int>(count));
        ASSERT_EQ(expected, test::channel::send_recv_close_T<size_t>(count));
        ASSERT_EQ(expected, test::channel::send_recv_close_T<float>(count));
        ASSERT_EQ(expected, test::channel::send_recv_close_T<double>(count));
        ASSERT_EQ(expected, test::channel::send_recv_close_T<char>(count));
        ASSERT_EQ(expected, test::channel::send_recv_close_T<void*>(count));
        ASSERT_EQ(expected, test::channel::send_recv_close_T<std::string>(count));
        ASSERT_EQ(expected, test::channel::send_recv_close_T<test::CustomObject>(count));
        ++success_count;
    };

    test(0);
    test(1);
    test(10);
    test(100);
    test(1000);
    ASSERT_EQ(5,success_count);
}

TEST(channel, send_recv_interrupt_close) {
    size_t success_count = 0;
    const size_t expected = 27;

    // count of sends and receives
    auto test = [&](const size_t count) {
        ASSERT_EQ(expected, test::channel::send_recv_interrupt_with_close_T<int>(count));
        ASSERT_EQ(expected, test::channel::send_recv_interrupt_with_close_T<unsigned int>(count));
        ASSERT_EQ(expected, test::channel::send_recv_interrupt_with_close_T<size_t>(count));
        ASSERT_EQ(expected, test::channel::send_recv_interrupt_with_close_T<float>(count));
        ASSERT_EQ(expected, test::channel::send_recv_interrupt_with_close_T<double>(count));
        ASSERT_EQ(expected, test::channel::send_recv_interrupt_with_close_T<char>(count));
        ASSERT_EQ(expected, test::channel::send_recv_interrupt_with_close_T<void*>(count));
        ASSERT_EQ(expected, test::channel::send_recv_interrupt_with_close_T<std::string>(count));
        ASSERT_EQ(expected, test::channel::send_recv_interrupt_with_close_T<test::CustomObject>(count));
        ++success_count;
    };

    test(0);
    test(1);
    test(5);
    test(10);
    test(15);
    ASSERT_EQ(5,success_count);
}


// ---------------------------------------------------------------------------
// Cancellable channel operation tests (including timeouts)
// ---------------------------------------------------------------------------

namespace test {
namespace channel {

template <typename T>
hce::co<void> co_cancellable_recv_timeout(
        hce::chan<T> ch, 
        T& out, 
        hce::chrono::duration dur,
        hce::channel::result& result_out)
{
    result_out = co_await ch.cancellable().recv(out, dur);
    co_return;
}

template <typename T>
hce::co<void> co_cancellable_send_timeout(
        hce::chan<T> ch, 
        T value, 
        hce::chrono::duration dur,
        hce::channel::result& result_out)
{
    result_out = co_await ch.cancellable().send(std::move(value), dur);
    co_return;
}

} // channel
} // test

TEST(channel, cancellable_zero_timeout_success) {
    // Zero-duration (default) cancellable ops should behave like normal send/recv.
    // Direct thread-blocking style (matches existing channel tests).
    {
        hce::chan<int> ch = hce::chan<int>::make();
        int val = 0;

        std::thread sender([&]{
            hce::channel::result r = ch.cancellable().send(42);
            EXPECT_EQ(r, hce::channel::result::success);
        });

        hce::channel::result r = ch.cancellable().recv(val);
        EXPECT_EQ(r, hce::channel::result::success);
        EXPECT_EQ(val, 42);
        sender.join();
    }

    {
        hce::chan<int> ch = hce::chan<int>::make(4); // buffered
        int val = 0;
        hce::channel::result sr = ch.cancellable().send(7);
        EXPECT_EQ(sr, hce::channel::result::success);
        hce::channel::result rr = ch.cancellable().recv(val);
        EXPECT_EQ(rr, hce::channel::result::success);
        EXPECT_EQ(val, 7);
    }

    {
        hce::chan<int> ch = hce::chan<int>::make(-1); // unlimited
        int val = 0;
        EXPECT_EQ(static_cast<hce::channel::result>(ch.cancellable().send(99)), hce::channel::result::success);
        EXPECT_EQ(static_cast<hce::channel::result>(ch.cancellable().recv(val)), hce::channel::result::success);
        EXPECT_EQ(val, 99);
    }
}

TEST(channel, cancellable_timeout_recv_failure) {
    auto test_timeout = [](hce::chan<int> ch) {
        int val = -1;
        hce::channel::result r = ch.cancellable().recv(val, hce::chrono::milliseconds(30));
        EXPECT_EQ(r, hce::channel::result::failure);
        EXPECT_EQ(val, -1); // unchanged
    };

    test_timeout(hce::chan<int>::make());          // unbuffered
    test_timeout(hce::chan<int>::make(1));         // buffered
    test_timeout(hce::chan<int>::make(-1));        // unlimited
}

TEST(channel, cancellable_timeout_send_failure) {
    // Unbuffered: send with no receiver should timeout
    {
        hce::chan<int> ch = hce::chan<int>::make();
        hce::channel::result r = ch.cancellable().send(123, hce::chrono::milliseconds(40));
        EXPECT_EQ(r, hce::channel::result::failure);
    }

    // Buffered full: fill then timeout on extra send
    {
        hce::chan<int> ch = hce::chan<int>::make(1);
        EXPECT_EQ(static_cast<hce::channel::result>(ch.cancellable().send(1)), hce::channel::result::success); // fills buffer
        hce::channel::result r = ch.cancellable().send(2, hce::chrono::milliseconds(30));
        EXPECT_EQ(r, hce::channel::result::failure);
    }
}

TEST(channel, cancellable_completes_before_timeout) {
    {
        hce::chan<int> ch = hce::chan<int>::make();
        int val = 0;

        std::thread sender([&]{
            hce::channel::result r = ch.cancellable().send(55);
            EXPECT_EQ(r, hce::channel::result::success);
        });

        hce::channel::result r = ch.cancellable().recv(val, hce::chrono::milliseconds(200));
        EXPECT_EQ(r, hce::channel::result::success);
        EXPECT_EQ(val, 55);
        sender.join();
    }

    {
        hce::chan<int> ch = hce::chan<int>::make(2);
        std::thread receiver([&]{
            int v = 0;
            EXPECT_EQ(static_cast<hce::channel::result>(ch.cancellable().recv(v)), hce::channel::result::success);
            EXPECT_EQ(v, 77);
        });

        hce::channel::result r = ch.cancellable().send(77, hce::chrono::milliseconds(100));
        EXPECT_EQ(r, hce::channel::result::success);
        receiver.join();
    }
}

TEST(channel, cancellable_closed) {
    {
        hce::chan<int> ch = hce::chan<int>::make();
        ch.close();
        int val = 0;
        EXPECT_EQ(static_cast<hce::channel::result>(ch.cancellable().recv(val)), hce::channel::result::closed);
        EXPECT_EQ(static_cast<hce::channel::result>(ch.cancellable().send(1)), hce::channel::result::closed);
        EXPECT_EQ(static_cast<hce::channel::result>(ch.cancellable().recv(val, hce::chrono::milliseconds(10))), hce::channel::result::closed);
    }

    {
        hce::chan<int> ch = hce::chan<int>::make(1);
        ch.close();
        EXPECT_EQ(static_cast<hce::channel::result>(ch.cancellable().send(1, hce::chrono::milliseconds(5))), hce::channel::result::closed);
    }
}

TEST(channel, cancellable_rvalue_and_multiple) {
    hce::chan<std::string> ch = hce::chan<std::string>::make(2);
    EXPECT_EQ(static_cast<hce::channel::result>(ch.cancellable().send(std::string("hello"))), hce::channel::result::success);
    EXPECT_EQ(static_cast<hce::channel::result>(ch.cancellable().send(std::string("world"), hce::chrono::milliseconds(50))), hce::channel::result::success);

    std::string a, b;
    EXPECT_EQ(static_cast<hce::channel::result>(ch.cancellable().recv(a)), hce::channel::result::success);
    EXPECT_EQ(a, "hello");
    EXPECT_EQ(static_cast<hce::channel::result>(ch.cancellable().recv(b, hce::chrono::milliseconds(20))), hce::channel::result::success);
    EXPECT_EQ(b, "world");
}



// ---------------------------------------------------------------------------
// Cancellable waiter acquire rules, exercised on every channel implementation.
//
// A cancellable waiter whose acquire() returns false must be resumed with
// nullptr (it completes with failure) and skipped, and the operation must
// continue with the next parked candidate.
// ---------------------------------------------------------------------------

namespace test {
namespace channel {

enum class kind { unbuffered, buffered, unlimited };

inline const char* kind_name(kind k) {
    switch(k) {
        case kind::unbuffered: return "unbuffered";
        case kind::buffered: return "buffered";
        default: return "unlimited";
    }
}

inline hce::chan<int> make_kind(kind k) {
    switch(k) {
        case kind::unbuffered: return hce::chan<int>::make();
        case kind::buffered: return hce::chan<int>::make(2);
        default: return hce::chan<int>::make(-1);
    }
}

inline bool acquire_false(void*) { return false; }

inline hce::channel::acquire rejecting_acquire() {
    hce::channel::acquire a;
    a.f = &acquire_false;
    return a;
}

/// wait until pred() is true or the timeout expires; returns pred()
template <typename Pred>
bool wait_until(Pred pred, std::chrono::milliseconds timeout = std::chrono::milliseconds(5000)) {
    auto deadline = std::chrono::steady_clock::now() + timeout;
    while(!pred()) {
        if(std::chrono::steady_clock::now() > deadline) { return pred(); }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

/// join a thread, closing the channel if it does not finish in time so a
/// broken implementation fails the test instead of hanging it
inline bool join_or_close(std::thread& t, hce::chan<int> ch, std::atomic<bool>& done) {
    bool finished = wait_until([&]{ return done.load(); });
    if(!finished) { ch.close(); }
    t.join();
    return finished;
}

} // channel
} // test

// try_send() must skip a parked cancellable receiver whose acquire() fails and
// deliver the value to the next parked receiver.
TEST(channel, acquire_false_try_send_skips_cancellable_receiver) {
    using namespace test::channel;
    for(kind k : {kind::unbuffered, kind::buffered, kind::unlimited}) {
        SCOPED_TRACE(kind_name(k));
        hce::chan<int> ch = make_kind(k);

        int rejected_value = -1;
        int accepted_value = -1;
        hce::channel::result rejected = hce::channel::result::success;
        hce::channel::result accepted = hce::channel::result::failure;
        std::atomic<bool> rejected_done{false};
        std::atomic<bool> accepted_done{false};

        std::thread first([&]{
            hce::channel::token tk;
            rejected = ch.cancellable().recv(rejected_value, tk, hce::chrono::duration{}, rejecting_acquire());
            rejected_done = true;
        });
        // let the first receiver park before starting the second
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        std::thread second([&]{
            accepted = bool(ch.recv(accepted_value)) ?
                hce::channel::result::success : hce::channel::result::failure;
            accepted_done = true;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        hce::channel::result sent = ch.try_send(42);
        EXPECT_EQ(sent, hce::channel::result::success);

        EXPECT_TRUE(join_or_close(first, ch, rejected_done));
        EXPECT_TRUE(join_or_close(second, ch, accepted_done));
        EXPECT_EQ(rejected, hce::channel::result::failure);
        EXPECT_EQ(rejected_value, -1);
        EXPECT_EQ(accepted, hce::channel::result::success);
        EXPECT_EQ(accepted_value, 42);
    }
}

// A blocking send() must skip a parked cancellable receiver whose acquire()
// fails and deliver the value to the next parked receiver.
TEST(channel, acquire_false_send_skips_cancellable_receiver) {
    using namespace test::channel;
    for(kind k : {kind::unbuffered, kind::buffered, kind::unlimited}) {
        SCOPED_TRACE(kind_name(k));
        hce::chan<int> ch = make_kind(k);

        int rejected_value = -1;
        int accepted_value = -1;
        hce::channel::result rejected = hce::channel::result::success;
        bool accepted = false;
        std::atomic<bool> rejected_done{false};
        std::atomic<bool> accepted_done{false};

        std::thread first([&]{
            hce::channel::token tk;
            rejected = ch.cancellable().recv(rejected_value, tk, hce::chrono::duration{}, rejecting_acquire());
            rejected_done = true;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        std::thread second([&]{
            accepted = bool(ch.recv(accepted_value));
            accepted_done = true;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        bool sent = false;
        std::atomic<bool> sender_done{false};
        std::thread sender([&]{
            sent = bool(ch.send(42));
            sender_done = true;
        });

        EXPECT_TRUE(join_or_close(sender, ch, sender_done));
        EXPECT_TRUE(join_or_close(first, ch, rejected_done));
        EXPECT_TRUE(join_or_close(second, ch, accepted_done));
        EXPECT_TRUE(sent);
        EXPECT_EQ(rejected, hce::channel::result::failure);
        EXPECT_EQ(rejected_value, -1);
        EXPECT_TRUE(accepted);
        EXPECT_EQ(accepted_value, 42);
    }
}

// A cancellable send() must skip a parked cancellable receiver whose acquire()
// fails and deliver the value to the next parked receiver.
TEST(channel, acquire_false_cancellable_send_skips_cancellable_receiver) {
    using namespace test::channel;
    for(kind k : {kind::unbuffered, kind::buffered, kind::unlimited}) {
        SCOPED_TRACE(kind_name(k));
        hce::chan<int> ch = make_kind(k);

        int rejected_value = -1;
        int accepted_value = -1;
        hce::channel::result rejected = hce::channel::result::success;
        hce::channel::result accepted = hce::channel::result::failure;
        std::atomic<bool> rejected_done{false};
        std::atomic<bool> accepted_done{false};

        std::thread first([&]{
            hce::channel::token tk;
            rejected = ch.cancellable().recv(rejected_value, tk, hce::chrono::duration{}, rejecting_acquire());
            rejected_done = true;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        std::thread second([&]{
            hce::channel::token tk;
            accepted = ch.cancellable().recv(accepted_value, tk);
            accepted_done = true;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        hce::channel::result sent = hce::channel::result::failure;
        std::atomic<bool> sender_done{false};
        std::thread sender([&]{
            sent = ch.cancellable().send(42);
            sender_done = true;
        });

        EXPECT_TRUE(join_or_close(sender, ch, sender_done));
        EXPECT_TRUE(join_or_close(first, ch, rejected_done));
        EXPECT_TRUE(join_or_close(second, ch, accepted_done));
        EXPECT_EQ(sent, hce::channel::result::success);
        EXPECT_EQ(rejected, hce::channel::result::failure);
        EXPECT_EQ(rejected_value, -1);
        EXPECT_EQ(accepted, hce::channel::result::success);
        EXPECT_EQ(accepted_value, 42);
    }
}

// try_recv() must skip a parked cancellable sender whose acquire() fails and
// take the value from the next parked sender. Unlimited channels never park
// senders, so only unbuffered and buffered channels apply.
TEST(channel, acquire_false_try_recv_skips_cancellable_sender) {
    using namespace test::channel;
    for(kind k : {kind::unbuffered, kind::buffered}) {
        SCOPED_TRACE(kind_name(k));
        hce::chan<int> ch = make_kind(k);

        if(k == kind::buffered) {
            // fill the buffer so later sends park
            ASSERT_EQ(hce::channel::result(ch.try_send(1)), hce::channel::result::success);
            ASSERT_EQ(hce::channel::result(ch.try_send(2)), hce::channel::result::success);
        }

        int rejected_send = 100;
        int accepted_send = 200;
        hce::channel::result rejected = hce::channel::result::success;
        bool accepted = false;
        std::atomic<bool> rejected_done{false};
        std::atomic<bool> accepted_done{false};

        std::thread first([&]{
            hce::channel::token tk;
            rejected = ch.cancellable().send(rejected_send, tk, hce::chrono::duration{}, rejecting_acquire());
            rejected_done = true;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        std::thread second([&]{
            accepted = bool(ch.send(accepted_send));
            accepted_done = true;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        int value = -1;
        hce::channel::result r = ch.try_recv(value);
        EXPECT_EQ(r, hce::channel::result::success);
        if(k == kind::buffered) {
            EXPECT_EQ(value, 1);
            // drain the second buffered value; this frees the slot for the parked sender
            int value2 = -1;
            EXPECT_EQ(hce::channel::result(ch.try_recv(value2)), hce::channel::result::success);
            EXPECT_EQ(value2, 2);
        } else {
            EXPECT_EQ(value, accepted_send);
        }

        EXPECT_TRUE(join_or_close(first, ch, rejected_done));

        if(k == kind::buffered) {
            // the accepted sender's value is now buffered; receive it
            int value3 = -1;
            EXPECT_TRUE(bool(ch.recv(value3)));
            EXPECT_EQ(value3, accepted_send);
        }
        EXPECT_TRUE(join_or_close(second, ch, accepted_done));
        EXPECT_EQ(rejected, hce::channel::result::failure);
        EXPECT_TRUE(accepted);
    }
}

// A blocking recv() must skip a parked cancellable sender whose acquire()
// fails and take the value from the next parked sender.
TEST(channel, acquire_false_recv_skips_cancellable_sender) {
    using namespace test::channel;
    for(kind k : {kind::unbuffered, kind::buffered}) {
        SCOPED_TRACE(kind_name(k));
        hce::chan<int> ch = make_kind(k);

        if(k == kind::buffered) {
            ASSERT_EQ(hce::channel::result(ch.try_send(1)), hce::channel::result::success);
            ASSERT_EQ(hce::channel::result(ch.try_send(2)), hce::channel::result::success);
        }

        int rejected_send = 100;
        int accepted_send = 200;
        hce::channel::result rejected = hce::channel::result::success;
        bool accepted = false;
        std::atomic<bool> rejected_done{false};
        std::atomic<bool> accepted_done{false};

        std::thread first([&]{
            hce::channel::token tk;
            rejected = ch.cancellable().send(rejected_send, tk, hce::chrono::duration{}, rejecting_acquire());
            rejected_done = true;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        std::thread second([&]{
            accepted = bool(ch.send(accepted_send));
            accepted_done = true;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        std::vector<int> got;
        int receives = (k == kind::buffered) ? 3 : 1;
        for(int i=0; i<receives; ++i) {
            int value = -1;
            EXPECT_TRUE(bool(ch.recv(value)));
            got.push_back(value);
        }

        EXPECT_TRUE(join_or_close(first, ch, rejected_done));
        EXPECT_TRUE(join_or_close(second, ch, accepted_done));
        EXPECT_EQ(rejected, hce::channel::result::failure);
        EXPECT_TRUE(accepted);
        if(k == kind::buffered) {
            EXPECT_EQ(got, (std::vector<int>{1, 2, accepted_send}));
        } else {
            EXPECT_EQ(got, (std::vector<int>{accepted_send}));
        }
    }
}

// A cancellable recv() must skip a parked cancellable sender whose acquire()
// fails and take the value from the next parked sender.
TEST(channel, acquire_false_cancellable_recv_skips_cancellable_sender) {
    using namespace test::channel;
    for(kind k : {kind::unbuffered, kind::buffered}) {
        SCOPED_TRACE(kind_name(k));
        hce::chan<int> ch = make_kind(k);

        if(k == kind::buffered) {
            ASSERT_EQ(hce::channel::result(ch.try_send(1)), hce::channel::result::success);
            ASSERT_EQ(hce::channel::result(ch.try_send(2)), hce::channel::result::success);
        }

        int rejected_send = 100;
        int accepted_send = 200;
        hce::channel::result rejected = hce::channel::result::success;
        hce::channel::result accepted = hce::channel::result::failure;
        std::atomic<bool> rejected_done{false};
        std::atomic<bool> accepted_done{false};

        std::thread first([&]{
            hce::channel::token tk;
            rejected = ch.cancellable().send(rejected_send, tk, hce::chrono::duration{}, rejecting_acquire());
            rejected_done = true;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        std::thread second([&]{
            hce::channel::token tk;
            accepted = ch.cancellable().send(accepted_send, tk);
            accepted_done = true;
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        std::vector<int> got;
        int receives = (k == kind::buffered) ? 3 : 1;
        for(int i=0; i<receives; ++i) {
            int value = -1;
            hce::channel::token tk;
            EXPECT_EQ(static_cast<hce::channel::result>(ch.cancellable().recv(value, tk)), hce::channel::result::success);
            got.push_back(value);
        }

        EXPECT_TRUE(join_or_close(first, ch, rejected_done));
        EXPECT_TRUE(join_or_close(second, ch, accepted_done));
        EXPECT_EQ(rejected, hce::channel::result::failure);
        EXPECT_EQ(accepted, hce::channel::result::success);
        if(k == kind::buffered) {
            EXPECT_EQ(got, (std::vector<int>{1, 2, accepted_send}));
        } else {
            EXPECT_EQ(got, (std::vector<int>{accepted_send}));
        }
    }
}

// try_send() to a single parked receiver (cancellable or not) must deliver the
// value. Regression test: buffered try_send() used to resume the receiver with
// the buffer pointer instead of a transfer object.
TEST(channel, try_send_to_waiting_receiver) {
    using namespace test::channel;
    for(kind k : {kind::unbuffered, kind::buffered, kind::unlimited}) {
        for(bool cancellable : {false, true}) {
            SCOPED_TRACE(std::string(kind_name(k)) + (cancellable ? " cancellable" : " normal"));
            hce::chan<int> ch = make_kind(k);
            int value = -1;
            bool received = false;
            std::atomic<bool> done{false};
            std::thread receiver([&] {
                if(cancellable) {
                    hce::channel::token tk;
                    received = ch.cancellable().recv(value, tk) == hce::channel::result::success;
                } else {
                    received = bool(ch.recv(value));
                }
                done = true;
            });

            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            EXPECT_EQ(hce::channel::result(ch.try_send(42)), hce::channel::result::success);

            EXPECT_TRUE(join_or_close(receiver, ch, done));
            EXPECT_TRUE(received);
            EXPECT_EQ(value, 42);
        }
    }
}
