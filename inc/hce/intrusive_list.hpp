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
    list_type* owning_list() const { return list_; }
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
            if(h.list_ != nullptr) {
                h.list_->erase_(&h);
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
        this->set_type_info(typeid(self_type));
    }

    explicit node(const T& v) : value(v) { 
        this->set_type_info(typeid(self_type));
    }

    explicit node(T&& v) : value(std::move(v)) { 
        this->set_type_info(typeid(self_type));
    }

    node(const self_type& other) = delete;
    node(self_type&& other) = delete;

    ~node() { }

    /// static type check: true if the base_node is actually a node<T>
    static bool is(const base_node<HOOK_COUNT>& n) {
        return typeid(node<T,HOOK_COUNT>) == n.type_info();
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
    explicit list(std::size_t index = 0) : index_(index) { 
        if(index_ >= HOOK_COUNT) {
            // invalid; leave as 0 for safety in debug, or could abort
            index_ = 0;
        }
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
    iterator push_front(node_type& n) {
        auto h = get_hook_(n);
        if(h->embedded()) { return iterator(nullptr); }

        if(head_) {
            h->next_ = head_;
            h->prev_ = nullptr;
            head_->prev_ = h;
            head_ = h;
        } else {
            head_ = tail_ = h;
            h->prev_ = nullptr;
            h->next_ = nullptr;
        }

        h->list_ = this;
        ++size_;
        return iterator(h);
    }

    /// push on the tail of the list
    iterator push_back(node_type& n) {
        auto h = get_hook_(n);
        if(h->embedded()) { return iterator(nullptr); }

        if(tail_) {
            h->prev_ = tail_;
            h->next_ = nullptr;
            tail_->next_ = h;
            tail_ = h;
        } else {
            head_ = tail_ = h;
            h->prev_ = nullptr;
            h->next_ = nullptr;
        }

        h->list_ = this;
        ++size_;
        return iterator(h);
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
     @brief Insert the node before the iterator

     If the node is already embedded in a list (same hook index), does nothing
     and returns end().

     Return iterator to the inserted node, or end() on failure.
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

        // Insert before it (after its prev)
        auto target = it.hook();
        auto prev = target ? target->prev() : nullptr;

        if(prev) {
            // link h after prev, before target
            h->prev_ = prev;
            h->next_ = target;
            prev->next_ = h;
            if(target) { target->prev_ = h; }
            h->list_ = this;
            ++size_;
        } else {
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
                that uses the same hook index.
     @return    Reverse iterator pointing at the newly inserted node.
     */
    reverse_iterator insert(const reverse_iterator& it, node_type& n) {
        auto h = get_hook_(n);

        if(h->embedded()) { return reverse_iterator(nullptr); }

        if(it == rend()) {
            push_front(n);
            return reverse_iterator(h);
        }

        if(it == rbegin()) {
            push_back(n);
            return reverse_iterator(h);
        }

        // Middle: insert after the pointed-to hook in forward list
        auto target = it.hook();
        if(target) {
            auto next = target->next();
            h->prev_ = target;
            h->next_ = next;
            target->next_ = h;

            if(next) { next->prev_ = h; }

            if(tail_ == target) {
                tail_ = h;
            }

            h->list_ = this;
            ++size_;
        } else {
            push_front(n);
        }

        return reverse_iterator(h);
    }

    /// return a valid iterator if the node is in this list, else end()
    iterator find(node_type& n) {
        auto h = get_hook_(n);
        if(h->owning_list() == this) {
            return iterator(h);
        } else {
            return iterator(nullptr);
        }
    }

    /// return a valid reverse_iterator if the node is in this list, else rend()
    reverse_iterator rfind(node_type& n) {
        auto h = get_hook_(n);
        if(h->owning_list() == this) {
            return reverse_iterator(h);
        } else {
            return reverse_iterator(nullptr);
        }
    }

    /**
     @brief erases the iterator from this list 

     Returns the next iterator in forward order, or end().
     */
    iterator erase(const iterator& it) {
        auto h = it.hook();
        if(!h || h->owning_list() != this) { return iterator(nullptr); }

        return iterator(erase_(h));
    }
    
    /**
     @brief erases the reverse iterator from this list

     The returned reverse iterator points at the element that follows the
     erased one in reverse order (i.e. the previous node in forward order).
     */
    reverse_iterator erase(const reverse_iterator& it) {
        auto h = it.hook();
        if(!h || h->owning_list() != this) { return reverse_iterator(nullptr); }

        // Next in reverse order is the previous hook in forward order
        hook_type* next_rev = h->prev();

        erase_(h);
        return reverse_iterator(next_rev);
    }

    /// O(1) erase of a node from this list (must be embedded via the correct hook index)
    void erase(node_type& n) {
        erase_(get_hook_(n));
    }

private:
    hook_type* get_hook_(node_type& n) {
        return &n.hooks[index_];
    }

    hook_type* erase_(hook_type* h) {
        if(!h || h->list_ != this) { return nullptr; }

        hook_type* ret = h->next_;

        if(head_ == h) {
            head_ = h->next_;
        }

        if(tail_ == h) {
            tail_ = h->prev_;
        }

        if(h->prev_) {
            h->prev_->next_ = h->next_;
        }

        if(h->next_) {
            h->next_->prev_ = h->prev_;
        }

        h->prev_ = nullptr;
        h->next_ = nullptr;
        h->list_ = nullptr;

        --size_;
        return ret;
    }

    std::size_t index_ = 0;
    std::size_t size_ = 0;
    hook_type* head_ = nullptr;
    hook_type* tail_ = nullptr;

    template <std::size_t HC>
    friend struct base_node;
    friend struct base_iterator;
    friend struct iterator;
    friend struct reverse_iterator;
};

} // intrusive 
} // hce
