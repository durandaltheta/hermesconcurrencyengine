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

/// forward declaration of the node
template <typename T, std::size_t HOOK_COUNT>
struct node;

/// a hook inside the node
template <typename T, std::size_t HOOK_COUNT>
struct hook {
    using self_type = hook<T,HOOK_COUNT>;
    using parent_type = node<T,HOOK_COUNT>;

    hook(parent_type* p) : parent_(p) { }

    hook(const self_type& other) = delete;
    hook(self_type&& other) = delete;

    ~hook() { erase(); }

    self_type& operator=(const self_type& other) = delete;
    self_type& operator=(self_type&& other) = delete;

    parent_type& parent() { return *parent_; }
    std::size_t index() { return index_; }
    self_type* prev() { return prev_; }
    self_type* next() { return next_; }

    /// return true if embedded in a list, else false
    bool embedded() { return prev_ || next_; }

    /**
     @brief insert another list of node<T,HOOK_COUNT>s after this hook 

     This will steal any other nodes at a given hook index that this hook is in 
     a list with. This operation is O(n).

     If this stealing behavior is not desired, first erase() this hook before 
     insert()ing it somewhere.
     */
    inline void insert(parent_type* other) {
        if(other != parent) {
            // update backwards
            {
                // need to find the other's tail 
                auto cur = other;
                auto tail = cur;

                while(cur) {
                    cur = cur->next_;
                    tail = cur;
                }

                if(tail) {
                    // we reached the end, point the other's tail to our next 
                    tail->next_ = next_;
                }

                next_ = other;
            }

            if(other) {
                other->prev_ = parent_;
            }
        }
    }

    /// erase from any intrusive::list<T> it is in
    inline void erase() {
        // update forwards
        if(prev_) {
            prev_->next_ = next_;
        }
           
        // update backwards
        if(next_) {
            next_->prev_ = prev_;
        } 

        prev_ = nullptr;
        next_ = nullptr;
    }

private:
    parent_type* parent_ = nullptr;
    std::size_t index_ = 0;
    self_type* prev_ = nullptr;
    self_type* next_ = nullptr;
};

/**
 @brief an intrusive node 

 This node can be inserted into HOOK_COUNT distinct 
 intrusive::list<T,HOOK_INDEX>s.

 Outside code must provide these objects (allocated or otherwise).
 */
template <typename T, std::size_t HOOK_COUNT=1>
struct node {
    using self_type = node<T,HOOK_COUNT>;

    node() {
        for(std::size_t i=0; i<hooks.size(); ++i) {
            hooks[i].parent_ = this;
            hooks[i].index_ = i;
        }
    }

    node(const self_type& other) = delete;
    node(self_type&& other) = delete;

    ~node() { clear(); }

    self_type& operator=(const self_type& other) = delete;
    self_type& operator=(self_type&& other) = delete;

    void clear() {
        for(auto& h : hooks) {
            h.erase();
        }
    }

    /// this pointer can decay to T* for value, because it is the first element
    T value = {};

    /// array of hooks to insert/erase from intrusive::lists
    std::array<hook<T,HOOK_COUNT>,HOOK_COUNT> hooks;
};

/**
 @brief an intrusive list for O(1) insertion and removal 

 Access all hooks in a node<T,HOOK_COUNT> by a given compile time index.

 Provides no allocation, user code is completely responsible for providing memory
 */
template <typename T, std::size_t HOOK_COUNT=1, std::size_t HOOK_INDEX=0>
struct list {
    using hook_type = hook<T,HOOK_COUNT>*;
    using node_type = node<T,HOOK_COUNT>*;

    struct base_iterator {
        using parent_type = list<T,HOOK_COUNT,HOOK_INDEX>;
        using iterator_category = std::bidirectional_iterator_tag;
        using value_type = T;
        using difference_type = std::ptrdiff_t;
        using pointer = T*;
        using reference = T&;

        reference operator*() const { return n_->parent().value; }
        pointer operator->() const { return &n_->parent().value; }

        bool operator==(const base_iterator& o) const { return n_ == o.n_; }
        bool operator!=(const base_iterator& o) const { return n_ != o.n_; }

        hook_type hook() const { return n_; }

    protected:
        hook_type n_ = nullptr;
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
            n_ = n_->next();
            return *this;
        }

        iterator operator++(int) {
            auto tmp = *this;
            ++*this;
            return tmp;
        }

        iterator& operator--() {
            n_ = n_->prev();
            return *this;
        }

        iterator operator--(int) {
            auto tmp = *this;
            --*this;
            return tmp;
        }

    private:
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
            n_ = n_->prev();
            return *this;
        }

        reverse_iterator operator++(int) {
            auto tmp = *this;
            ++*this;
            return tmp;
        }

        reverse_iterator& operator--() {
            n_ = n_->next();
            return *this;
        }

        reverse_iterator operator--(int) {
            auto tmp = *this;
            --*this;
            return tmp;
        }

    private:
        friend struct list;
        explicit reverse_iterator(node* n) : base_iterator(n) {}
    };
    
    // values are typically pointers; no deep const needed
    using const_iterator = iterator; 
    using const_reverse_iterator = reverse_iterator; 

    ~list() { clear(); }

    iterator begin() { return iterator(head_); }
    iterator end() { return iterator(nullptr); }
    const_iterator begin() const { return iterator(head_); }
    const_iterator end() const { return iterator(nullptr); }
    const_iterator cbegin() const { return begin(); }
    const_iterator cend() const { return end(); }

    reverse_iterator rbegin() { return reverse_iterator(tail_); }
    reverse_iterator rend() { return reverse_iterator(nullptr); }
    const_reverse_iterator rbegin() const { return reverse_iterator(tail_); }
    const_reverse_iterator rend() const { return reverse_iterator(nullptr); }
    const_reverse_iterator crbegin() const { return rbegin(); }
    const_reverse_iterator crend() const { return rend(); }

    void clear() {
        auto it = begin();
        auto end = end();

        while(it != end) {
            it = erase(it);
        }
    }

    std::size_t size() {
        return std::distance(begin(), end());
    }

    bool empty() {
        return begin() == end();
    }

    void push_front(node_type n) {
        if(n) {
            auto h = get_hook_(n);

            if(head_) {
                h->insert(begin().hook());
            } else {
                head_ = h;
            }

            if(!tail_) {
                tail_ = h;
            }
        }
    }

    void push_back(node_type n) {
        if(n) {
            auto h = get_hook_(n);

            if(tail_) {
                rbegin().hook()->insert(h);
            } else {
                tail_ = h;
            }

            if(!head_) {
                head_ = h;
            }
        }
    }

    void pop_front() {
        begin().hook().erase();
    }

    void pop_back() {
        rbegin().hook().erase();
    }

    void insert(const base_iterator& it, node_type n) {
        it.hook().insert(get_hook_(n));
    }

    /**
     @brief erases the node from its hooked list at given index 

     WARNING: if argument node_type is embedded in a different list whose index 
     collides with this one, it will be erased from *THAT* list, not this one.
     */
    iterator erase(const iterator& it) {
        return { erase_(it.hook()) };
    }
    
    /**
     @brief erases the node from its hooked list at given index 

     WARNING: if argument node_type is embedded in a different list whose index 
     collides with this one, it will be erased from *THAT* list, not this one.
     */
    reverse_iterator erase(const reverse_iterator& it) {
        return { erase_(it.hook()) };
    }

private:
    using hook_type = hook<T,HOOK_COUNT>;

    static hook_type* get_hook_(node_type n) {
        return &n->hooks[HOOK_INDEX];
    }

    hook_type* erase_(hook_type* h) {
        hook_type* ret = nullptr;

        if(h) {
            ret = h->next();

            if(head_ == h) {
                head_ = h->next();
            }

            if(tail_ == h) {
                tail_ = tail_->prev();
            }

            h->erase();
        }

        return ret;
    }

    hook_type head_ = nullptr;
    hook_type tail_ = nullptr;

    friend struct base_iterator;
    friend struct iterator;
    friend struct reverse_iterator;
};

} // intrusive 
} // hce
