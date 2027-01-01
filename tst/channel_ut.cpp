//SPDX-License-Identifier: Apache-2.0
//Author: Blayne Dennis 
#include <mutex>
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
        auto start = hce::chrono::now();
        hce::channel::result r = ch.cancellable().recv(val, hce::chrono::milliseconds(30));
        auto elapsed = hce::chrono::now() - start;
        EXPECT_EQ(r, hce::channel::result::failure);
        EXPECT_EQ(val, -1); // unchanged
        EXPECT_GE(elapsed, hce::chrono::milliseconds(20)); // rough lower bound
    };

    test_timeout(hce::chan<int>::make());          // unbuffered
    test_timeout(hce::chan<int>::make(1));         // buffered
    test_timeout(hce::chan<int>::make(-1));        // unlimited
}

TEST(channel, cancellable_timeout_send_failure) {
    // Unbuffered: send with no receiver should timeout
    {
        hce::chan<int> ch = hce::chan<int>::make();
        auto start = hce::chrono::now();
        hce::channel::result r = ch.cancellable().send(123, hce::chrono::milliseconds(40));
        auto elapsed = hce::chrono::now() - start;
        EXPECT_EQ(r, hce::channel::result::failure);
        EXPECT_GE(elapsed, hce::chrono::milliseconds(25));
    }

    // Buffered full: fill then timeout on extra send
    {
        hce::chan<int> ch = hce::chan<int>::make(1);
        EXPECT_EQ(static_cast<hce::channel::result>(ch.cancellable().send(1)), hce::channel::result::success); // fills buffer
        auto start = hce::chrono::now();
        hce::channel::result r = ch.cancellable().send(2, hce::chrono::milliseconds(30));
        auto elapsed = hce::chrono::now() - start;
        EXPECT_EQ(r, hce::channel::result::failure);
        EXPECT_GE(elapsed, hce::chrono::milliseconds(20));
    }
}

TEST(channel, cancellable_completes_before_timeout) {
    {
        hce::chan<int> ch = hce::chan<int>::make();
        int val = 0;

        std::thread sender([&]{
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            hce::channel::result r = ch.cancellable().send(55);
            EXPECT_EQ(r, hce::channel::result::success);
        });

        auto start = hce::chrono::now();
        hce::channel::result r = ch.cancellable().recv(val, hce::chrono::milliseconds(200));
        auto elapsed = hce::chrono::now() - start;
        EXPECT_EQ(r, hce::channel::result::success);
        EXPECT_EQ(val, 55);
        EXPECT_LT(elapsed, hce::chrono::milliseconds(150)); // finished well before timeout
        sender.join();
    }

    {
        hce::chan<int> ch = hce::chan<int>::make(2);
        int val = 0;
        std::thread receiver([&]{
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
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

TEST(channel, cancellable_explicit_cancel) {
    // Hold the awaitable and cancel it while parked.
    // Creation + immediate cancel (before or during park) should be safe.
    {
        hce::chan<int> ch = hce::chan<int>::make();
        int val = 0;
        auto awt = ch.cancellable().recv(val, hce::chrono::seconds(5));
        // Cancel immediately; may or may not have parked yet, both outcomes acceptable
        // as long as it doesn't crash and subsequent wait returns promptly with failure or success-path handled.
        bool cancelled = ch.cancellable().cancel(std::move(awt));
        // After cancel (or if already completed), a fresh recv should still work with a sender
        std::thread sender([&]{
            EXPECT_EQ(static_cast<hce::channel::result>(ch.cancellable().send(8)), hce::channel::result::success);
        });
        int v2 = 0;
        EXPECT_EQ(static_cast<hce::channel::result>(ch.cancellable().recv(v2, hce::chrono::milliseconds(100))), hce::channel::result::success);
        EXPECT_EQ(v2, 8);
        sender.join();
        (void)cancelled; // result depends on timing; main point is no hang/crash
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


TEST(channel, cancellable_coroutine_timeout) {
    // Coroutine-to-coroutine with timeout that succeeds
    {
        hce::chan<int> ch = hce::chan<int>::make();
        test::queue<int> q;
        auto lf = hce::scheduler::make();
        std::shared_ptr<hce::scheduler> sch = lf->get_scheduler();

        auto sender = sch->schedule([](hce::chan<int> ch) -> hce::co<void> {
            co_await hce::schedule([]() -> hce::co<void> {
                // tiny delay via timer
                hce::sid sid;
                co_await hce::timer::start(sid, hce::chrono::milliseconds(10));
                co_return;
            }());
            auto r = co_await ch.cancellable().send(42, hce::chrono::milliseconds(100));
            EXPECT_EQ(r, hce::channel::result::success);
            co_return;
        }(ch));

        auto receiver = sch->schedule([&](hce::chan<int> ch, test::queue<int>& q) -> hce::co<void> {
            int v = 0;
            auto r = co_await ch.cancellable().recv(v, hce::chrono::milliseconds(200));
            EXPECT_EQ(r, hce::channel::result::success);
            EXPECT_EQ(v, 42);
            q.push(v);
            co_return;
        }(ch, std::ref(q)));

        // Drive by waiting on a blocking recv/send pair or just sleep briefly and check queue
        // Existing tests rely on channel progress; here we poll the queue with timeout.
        auto deadline = hce::chrono::now() + hce::chrono::milliseconds(500);
        while(q.size() == 0 && hce::chrono::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        ASSERT_GT(q.size(), 0u);
        EXPECT_EQ(q.pop(), 42);
    }
}

