#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 

#include <iterator>
#include <array>
#include <utility>
#include <cstddef>

#include "hce/utility.hpp"
#include "hce/printable.hpp"
#include "hce/type.hpp"
#include "hce/alloc.hpp"
namespace hce {
namespace intrusive {
namespace detail {

template <typename T, std::size_t N, typename... Args, std::size_t... Is>
constexpr std::array<T, N> make_filled_array_impl(
        std::index_sequence<Is...>, Args&&... args) 
{
    // (void)Is expands the pack N times while forwarding the arguments to T's 
    // constructor
    return {{ ((void)Is, T(std::forward<Args>(args)...))... }};
}

template <typename T, std::size_t N, typename... Args>
constexpr std::array<T, N> make_filled_array(Args&&... args) {
    return make_filled_array_impl<T, N>(
            std::make_index_sequence<N>{}, std::forward<Args>(args)...);
}

} // detail 

/// forward declaration of the node
template <typename T, std::size_t HOOK_COUNT>
struct node;

/// a hook inside the node
template <typename T, std::size_t HOOK_COUNT>
struct hook {
    using parent_type = node<T,HOOK_COUNT>;

    hook(parent_type& p) : parent(p) { }

    /// insert another node<T> after this hook
    inline void insert(parent_type* other) {
        if(other != parent) {
            /// update forwards
            if(next) {
                next->prev = other;
            }

            /// update backwards
            next = other;

            if(other) {
                other->prev = parent;
            }
        }
    }

    /// erase from any intrusive::list<T> it is in
    inline void erase() {
        /// update forwards
        if(prev) {
            prev->next = next;
        }
           
        /// update backwards
        if(next) {
            next->prev = prev;
        } 

        prev = nullptr;
        next = nullptr;
    }

    parent_type& parent;
    parent_type* prev = nullptr;
    parent_type* next = nullptr;
};

/**
 @brief an intrusive node 

 This node can be inserted into HOOK_COUNT distinct 
 intrusive::list<T,HOOK_INDEX>s.

 Outside code must provide these objects (allocated or otherwise).
 */
template <typename T, std::size_t HOOK_COUNT=1>
struct node {
    ~node() { clear(); }

    void clear() {
        for(auto& h : hooks) {
            h.erase();
        }
    }

    /// convenience
    operator T() { return value; }

    /// this pointer can decay to T* for value, because it is the first element
    T value = {};

    /// array of hooks to insert/erase from intrusive::lists
    std::array<hook,HOOK_COUNT> hooks = detail::make_filled_array<hook, HOOK_COUNT>(*this);
};

/**
 @brief an intrusive list for O(1) insertion and removal 

 Access all hooks in a node<T,HOOK_COUNT> by a given compile time index.

 Provides no allocation, user code is completely responsible for providing memory
 */
template <typename T, std::size_t HOOK_COUNT, std::size_t HOOK_INDEX=0>
list {
    using node_type = node<T,HOOK_COUNT>*;

    struct base_iterator {
        using parent_type = list<T,HOOK_COUNT,HOOK_INDEX>;
        using iterator_category = std::bidirectional_iterator_tag;
        using value_type = T;
        using difference_type = std::ptrdiff_t;
        using pointer = T*;
        using reference = T&;

        reference operator*() const { return n_->value; }
        pointer operator->() const { return &n_->value; }

        bool operator==(const iterator& o) const { return n_ == o.n_; }
        bool operator!=(const iterator& o) const { return n_ != o.n_; }

        node_type node() const { return n_; }

    protected:
        node_type n_ = nullptr;
        friend struct list;
        explicit base_iterator(node* n) : n_(n) {}
    };

    // bi-directional iterator (node* under the hood)
    struct iterator : base_iterator {
        using typename base_iterator::parent_type;
        using typename base_iterator::iterator_category;
        using typename base_iterator::value_type;
        using typename base_iterator::difference_type;
        using typename base_iterator::pointer;
        using typename base_iterator::reference;

        iterator() = default;

        iterator& operator++() {
            n_ = parent_type::get_hook_(n_)->next;
            return *this;
        }

        iterator operator++(int) {
            auto tmp = *this;
            ++*this;
            return tmp;
        }

        iterator& operator--() {
            n_ = parent_type::get_hook_(n_)->prev;
            return *this;
        }

        iterator operator--(int) {
            auto tmp = *this;
            --*this;
            return tmp;
        }

    private
        friend struct list;
        explicit iterator(node* n) : base_iterator(n) {}
    };

    struct reverse_iterator : base_iterator {
        using typename base_iterator::parent_type;
        using typename base_iterator::iterator_category;
        using typename base_iterator::value_type;
        using typename base_iterator::difference_type;
        using typename base_iterator::pointer;
        using typename base_iterator::reference;

        reverse_iterator() = default;

        reverse_iterator& operator++() {
            n_ = parent_type::get_hook_(n_)->prev;
            return *this;
        }

        reverse_iterator operator++(int) {
            auto tmp = *this;
            ++*this;
            return tmp;
        }

        reverse_iterator& operator--() {
            n_ = parent_type::get_hook_(n_)->next;
            return *this;
        }

        reverse_iterator operator--(int) {
            auto tmp = *this;
            --*this;
            return tmp;
        }

    private
        friend struct list;
        explicit reverse_iterator(node* n) : base_iterator(n) {}
    };

    ~list() { clear(); }

    iterator begin() { return iterator(head_); }
    iterator end() { return iterator(nullptr); }
    const_iterator begin() const { return iterator(head_); }
    const_iterator end() const { return iterator(nullptr); }
    const_iterator cbegin() const { return begin(); }
    const_iterator cend() const { return end(); }

    reverse_iterator rbegin() { return reverse_iterator(tail_); }
    reverse_iterator rend() { return reverse_iterator(nullptr); }
    const_reverse_iterator begin() const { return reverse_iterator(tail_); }
    const_reverse_iterator end() const { return reverse_iterator(nullptr); }
    const_reverse_iterator cbegin() const { return begin(); }
    const_reverse_iterator cend() const { return end(); }

    void clear() {
        auto cur = head;

        while(cur) {
            auto next = get_hook_(cur)->next;
            erase(cur);
            cur = next;
        }

        head = nullptr;
        tail = nullptr;
    }

    std::size_t size() {
        return std::distance(begin(), end());
    }

    bool empty() {
        return begin() == end();
    }

    void push_front(node_type n) {
        get_hook_(n)->insert(begin().node());
    }

    void push_back(node_type n) {
        get_hook_(rbegin().node())->insert(n);
    }

    void pop_front() {
        get_hook_(begin().node())->erase();
    }

    void pop_back() {
        get_hook_(rbegin().node())->erase();
    }

    void insert(const base_iterator& it, node_type n) {
        get_hook_(it.node())->insert(n);
    }

    /**
     @brief erases the node from its hooked list at given index 

     WARNING: if argument node_type is embedded in a different list whose index 
     collides with this one, it will be erased from *THAT* list, not this one.
     */
    void erase(const base_iterator& it) {
        auto n = it.node();

        if(n) {
            if(head == n) {
                head = n->next;
            }

            if(tail == n) {
                tail = tail->prev;
            }

            get_hook_(n)->erase();
        }
    }

private:
    using hook_type = hook<T,HOOK_COUNT>*;

    static hook_type get_hook_(node_type n) {
        return n->hooks[HOOK_INDEX];
    }

    node_type head = nullptr;
    node_type tail = nullptr;

    friend struct base_iterator;
    friend struct iterator;
    friend struct reverse_iterator;
};

} // intrusive 
} // hce
