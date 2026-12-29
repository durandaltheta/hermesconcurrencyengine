#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 

#include <iterator>
#include <array>
#include <utility>
#include <cstddef>
#include <string>
#include <sstream>
#include <typeinfo>

#include "hce/utility.hpp"
#include "hce/printable.hpp"
#include "hce/type.hpp"
#include "hce/alloc.hpp"

namespace hce {
namespace intrusive {

/// forward declaration of the node
template <std::size_t HOOK_COUNT>
struct base_node;

template <std::size_t HOOK_COUNT>
struct list;

/// a hook inside the node
template <std::size_t HOOK_COUNT>
struct hook {
    using self_type = hook<HOOK_COUNT>;
    using parent_type = base_node<HOOK_COUNT>;
    using list_type = list<HOOK_COUNT>;

    hook() = default;
    explicit hook(parent_type* p) : parent_(p) { }

    hook(const self_type& other) = delete;
    hook(self_type&& other) = delete;

    ~hook() { }

    self_type& operator=(const self_type& other) = delete;
    self_type& operator=(self_type&& other) = delete;

    std::size_t index() const { return index_; }
    parent_type* parent() const { return parent_; }
    list_type* list() const { return list_; }
    self_type* prev() const { return prev_; }
    self_type* next() const { return next_; }

    /// return true if embedded in a list, else false
    bool embedded() const { return list_ != nullptr; }

private:
    parent_type* parent_ = nullptr;
    list_type* list_ = nullptr;
    std::size_t index_ = 0;
    self_type* prev_ = nullptr;
    self_type* next_ = nullptr;

    template <std::size_t HC>
    friend struct base_node;

    template <std::size_t HC>
    friend struct list;

    template <typename T, std::size_t HC>
    friend struct node;
};

template <typename T, std::size_t HOOK_COUNT>
struct node;

/// forward declaration of the node
template <std::size_t HOOK_COUNT>
struct base_node {
    using self_type = base_node<HOOK_COUNT>;

    base_node() {
        for(std::size_t i = 0; i < this->hooks.size(); ++i) {
            this->hooks[i].parent_ = this;
            this->hooks[i].index_ = i;
        }
    }

    base_node(const self_type& other) = delete;
    base_node(self_type&& other) = delete;

    ~base_node() { clear(); }

    self_type& operator=(const self_type& other) = delete;
    self_type& operator=(self_type&& other) = delete;

    const std::type_info& type_info() { return *ti_; }
    const std::type_info& type_info() const { return *ti_; }
    void set_type_info(const std::type_info& ti) { ti_ = &ti; }

    void clear() {
        for(auto& h : hooks) {
            auto l = h.list();

            if(l != nullptr) {
                l->erase(l->find(*this));
            }
        }
    }

    /// array of hooks to insert/erase from intrusive::lists
    std::array<hook<HOOK_COUNT>,HOOK_COUNT> hooks;

private:
    const std::type_info* ti_ = &typeid(self_type);
};

/**
 @brief an intrusive node 

 This node can be inserted into HOOK_COUNT distinct 
 intrusive::list<HOOK_COUNT>s.

 Outside code must provide these objects (allocated or otherwise).
 */
template <typename T, std::size_t HOOK_COUNT=1>
struct node : base_node<HOOK_COUNT> {
    using self_type = node<T,HOOK_COUNT>;

    node() {
        set_type_info(type_id(self_type));
    }

    explicit node(const T& v) : value(v) { 
        set_type_info(type_id(self_type));
    }

    explicit node(T&& v) : value(std::move(v)) { 
        set_type_info(type_id(self_type));
    }

    node(const self_type& other) = delete;
    node(self_type&& other) = delete;

    virtual ~node() { }

    /// static type check: true if the base_node is actually a node<T>
    static bool is(const base_node<HOOK_COUNT>& n) {
        return &typeid(node<T,HOOK_COUNT>) == n.type_info();
    }

    /// static cast to node<T> (unchecked; use is() first if needed)
    static node<T,HOOK_COUNT>& to(base_node<HOOK_COUNT>& n) {
        return static_cast<node<T,HOOK_COUNT>&>(n);
    }

    static const node<T,HOOK_COUNT>& to(const base_node<HOOK_COUNT>& n) {
        return static_cast<const node<T,HOOK_COUNT>&>(n);
    }

    self_type& operator=(const self_type& other) = delete;
    self_type& operator=(self_type&& other) = delete;

    // the underlying value
    T value = {};
};

/**
 @brief an intrusive list for O(1) insertion and removal 

 hce::intrusive::lists allow for embedding hce::intrusive::nodes with an 
 arbitrary count of hooks that lists can be built out of. Each 
 hce::intrusive::list is assigned a particular hook index it will use on 
 argument nodes.

 Provides no allocation, user code is completely responsible for providing 
 and maintaining the lifecycle for valid memory.

 The list is untyped with respect to the value; it operates on base_node.
 Use node<T>::is() / node<T>::to() for typed access.
 */
template <std::size_t HOOK_COUNT=1>
struct list {
    using hook_type = hook<HOOK_COUNT>;
    using node_type = base_node<HOOK_COUNT>;

    struct base_iterator {
        using parent_type = list<HOOK_COUNT>;
        using iterator_category = std::bidirectional_iterator_tag;
        using value_type = node_type;
        using difference_type = std::ptrdiff_t;
        using pointer = node_type*;
        using reference = node_type&;

        reference operator*() const { return *(this->h_->parent()); }
        pointer operator->() const { return this->h_->parent(); }

        bool operator==(const base_iterator& o) const { return this->h_ == o.h_; }
        bool operator!=(const base_iterator& o) const { return this->h_ != o.h_; }

        hook_type* hook() const { return this->h_; }

    protected:
        hook_type* h_ = nullptr;
        friend struct list;
        explicit base_iterator(hook_type* h) : h_(h) {}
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
            this->h_ = this->h_->next();
            return *this;
        }

        iterator operator++(int) {
            auto tmp = *this;
            ++*this;
            return tmp;
        }

        iterator& operator--() {
            this->h_ = this->h_->prev();
            return *this;
        }

        iterator operator--(int) {
            auto tmp = *this;
            --*this;
            return tmp;
        }

    private:
        friend struct list;
        explicit iterator(hook_type* h) : base_iterator(h) {}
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
            this->h_ = this->h_->prev();
            return *this;
        }

        reverse_iterator operator++(int) {
            auto tmp = *this;
            ++*this;
            return tmp;
        }

        reverse_iterator& operator--() {
            this->h_ = this->h_->next();
            return *this;
        }

        reverse_iterator operator--(int) {
            auto tmp = *this;
            --*this;
            return tmp;
        }

    private:
        friend struct list;
        explicit reverse_iterator(hook_type* h) : base_iterator(h) {}
    };
    
    // values are typically pointers; no deep const needed
    using const_iterator = iterator; 
    using const_reverse_iterator = reverse_iterator; 

    /// construct the list with the index it will use when operating on hooks 
    /// in a node
    list(std::size_t index = 0) : index_(index) { 
        static_assert(index_ < HOOK_COUNT, "invalid index in hce::intrusive::list");
    }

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
        auto end_it = end();

        while(it != end_it) {
            it = erase(it);
        }
    }

    /// return the size of the list
    std::size_t size() const { return size_; }

    /// return the length of the list
    std::size_t length() const { return size(); }

    /// return true if the list is empty, else false
    bool empty() const {
        return begin() == end();
    }

    /// push on the head of the list
    void push_front(node_type& n) {
        auto h = get_hook_(n);

        if(head_) {
            insert_(h, head_);
            head_ = h;
        } else {
            head_ = tail_ = h;
        }
    }

    /// push on the tail of the list
    void push_back(node_type& n) {
        auto h = get_hook_(n);

        if(tail_) {
            insert_(tail_, h);
            tail_ = h;
        } else {
            head_ = tail_ = h;
        }
    }

    /// pop from the front of the list
    void pop_front() {
        if(empty()) { return; }
        erase(begin());
    }

    /// pop from the tail of the list
    void pop_back() {
        if(empty()) { return; }
        erase(rbegin());
    }

    /**
     @brief Insert the chain starting at this node after the iterator

     Steals the chain from any list it may currently be in.
     This operation is O(n) in the length of the inserted chain. 

     This operation is O(1) if the user first calls erase(

     Return the number of inserted nodes
     */
    iterator insert(const iterator& it, node_type& n) {
        auto h = get_hook_(n);

        if(h->embedded()) { return iterator(nullptr); }

        if(it == end()) {
            push_back(n);
            return iterator(h);
        }

        if(it == begin()) {
            push_front(n);
            return iterator(h);
        }

        // Insert before it by inserting after the previous hook
        auto target = it.hook();
        auto prev = target->prev();

        if(prev) {
            insert_(prev, h);
        } else {
            // Should have been begin() case
            push_front(n);
        }

        return iterator(h);
    }

    /**
     @brief insert into the list before the given reverse iterator
    
     reverse_iterator walks toward the front of the list. Inserting before
     a reverse iterator therefore places the new node after the pointed-to
     node in forward order (or at the corresponding end for rbegin/rend).
    
     @param it  Reverse iterator before which the node is inserted.
                rend() inserts at the front; rbegin() inserts at the back.
     @param n   Node to insert. Must not already be embedded in a list
                that uses the same hook index (call erase_() first if moving).
     @return    Reverse iterator pointing at the newly inserted node.
     */
    reverse_iterator insert(const reverse_iterator& it, node_type& n) {
        auto h = get_hook_(n);

        if(h->embedded()) { return reverse_iterator(nullptr); }

        if(it == rend()) {
            // Insert before rend() == insert at front of forward list
            push_front(n);
            return reverse_iterator(h);
        }

        if(it == rbegin()) {
            // Insert before rbegin() == insert at back of forward list
            push_back(n);
            return reverse_iterator(h);
        }

        // Middle case: reverse order is opposite of forward order, so
        // inserting before the reverse iterator is an insert after the
        // pointed-to hook in the forward list.
        auto target = it.hook();
        if(target) {
            insert_(target, h);

            // If we inserted after the current tail, update tail_
            if(tail_ == target) {
                tail_ = h;
            }
        } else {
            push_front(n);
        }

        return reverse_iterator(h);
    }

    /// return a valid iterator if the node is found, else end()
    iterator find(node_type& n) {
        auto h = get_hook_(n);

        if(h->parent() == this) {
            return iterator(get_hook_(n));
        } else {
            return iterator(nullptr);
        }
    }

    /// return a valid reverse_iterator if the node is found, else end()
    reverse_iterator rfind(node_type& n) {
        auto h = get_hook_(n);

        if(h->parent() == this) {
            return reverse_iterator(get_hook_(n));
        } else {
            return reverse_iterator(nullptr);
        }
    }

    /**
     @brief erases the iterator from this list 

     WARNING: if iterator.hook() is embedded in a different list whose index 
     collides with this one, it will be erased from *THAT* list, not this one.
     */
    iterator erase(const iterator& it) {
        auto h = it.hook();
        if(!h) { return iterator(nullptr); }

        if(h->parent() == this) {
            return iterator(erase_(it.hook()));
        } else {
            return iterator(nullptr);
        }
    }
    
    /**
     @brief erases the node from its hooked list at given index 

     WARNING: if iterator.hook() is embedded in a different list whose index 
     collides with this one, it will be erased from *THAT* list, not this one.
     */
    /**
     @brief erases the reverse iterator from this list

     The returned reverse iterator points at the element that follows the
     erased one in reverse order (i.e. the previous node in forward order).

     WARNING: if iterator.hook() is embedded in a different list whose index
     collides with this one, it will be erased from *THAT* list, not this one.
     */
    reverse_iterator erase(const reverse_iterator& it) {
        auto h = it.hook();
        if(!h) { return reverse_iterator(nullptr); }

        if(h->parent() == this) {
            // Next in reverse order is the previous hook in forward order
            hook_type* next_rev = h->prev();

            erase_(h);
            return reverse_iterator(next_rev);
        } else {
            return reverse_iterator(nullptr); 
        }
    }

private:
    static hook_type* get_hook_(node_type& n) {
        return &n.hooks[index_];
    }

    void insert_(hook_type* lhs, hook_type* rhs) {
        if(!rhs || rhs == lhs) {
            return;
        }
            
        ++size_;

        self_type* tail = rhs;

        while(tail->next_) {
            ++size_;
            tail = tail->next_;
        }

        rhs->prev_ = lhs;
        tail->next_ = next_;

        if(next_) {
            next_->prev_ = tail;
        }

        lhs->next_ = rhs;
    }
    
    hook_type* erase_(hook_type* h) {
        if(!h) { return nullptr; }

        hook_type* ret = h->next();

        if(head_ == h) {
            head_ = h->next();
        }

        if(tail_ == h) {
            tail_ = h->prev();
        }

        if(h->prev_) {
            h->prev_->next_ = h->next_;
        }

        if(h->next_) {
            h->next_->prev_ = h->prev_;
        }

        h->prev_ = nullptr;
        h->next_ = nullptr;

        --size_;
        return ret;
    }

    std::size_t index_ = 0;
    std::size_t size_ = 0;
    hook_type* head_ = nullptr;
    hook_type* tail_ = nullptr;

    friend struct base_iterator;
    friend struct iterator;
    friend struct reverse_iterator;
};

} // intrusive 
} // hce
