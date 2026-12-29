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

/// a hook inside the node
template <std::size_t HOOK_COUNT>
struct hook {
    using self_type = hook<HOOK_COUNT>;
    using parent_type = base_node<HOOK_COUNT>;

    hook() = default;
    explicit hook(parent_type* p) : parent_(p) { }

    hook(const self_type& other) = delete;
    hook(self_type&& other) = delete;

    virtual ~hook() { erase(); }

    self_type& operator=(const self_type& other) = delete;
    self_type& operator=(self_type&& other) = delete;

    static std::string info_name() { 
        struct initializer {
            initializer() {
                std::stringstream ss;
                ss << "hce::intrusive::hook<" << std::to_string(HOOK_COUNT) << ">"; 
                s = ss.str();
            }

            std::string s;
        };

        static initializer i;
        return i.s;
    }

    std::string name() const { return info_name(); }
    parent_type* parent() const { return parent_; }
    std::size_t index() const { return index_; }
    self_type* prev() const { return prev_; }
    self_type* next() const { return next_; }

    /// return true if embedded in a list, else false
    bool embedded() const { return prev_ || next_; }

    /**
     @brief insert the chain starting at other after this hook.

     Steals the chain from any list it may currently be in.
     This operation is O(n) in the length of the inserted chain.
     */
    void insert(self_type* other) {
        if(!other || other == this) {
            return;
        }

        // Caller is responsible for ensuring other is not currently embedded
        // in a list (call erase() first if moving). Inserts the chain
        // starting at other after this hook.
        self_type* tail = other;

        while(tail->next_) {
            tail = tail->next_;
        }

        other->prev_ = this;
        tail->next_ = next_;

        if(next_) {
            next_->prev_ = tail;
        }

        next_ = other;
    }

    /**
     @brief erase from any intrusive::list it is embedded in.

     This operation is O(1).
     */
    void erase() {
        if(prev_) {
            prev_->next_ = next_;
        }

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

    template <std::size_t HC>
    friend struct base_node;
    template <typename T, std::size_t HC>
    friend struct node;
};

template <typename T, std::size_t HOOK_COUNT>
struct node;

/// forward declaration of the node
template <std::size_t HOOK_COUNT>
struct base_node : printable {
    using self_type = base_node<HOOK_COUNT>;

    base_node() = default;
    base_node(const self_type& other) = delete;
    base_node(self_type&& other) = delete;

    virtual ~base_node() { clear(); }

    self_type& operator=(const self_type& other) = delete;
    self_type& operator=(self_type&& other) = delete;

    virtual const std::type_info& type_info() { 
        return typeid(base_node<HOOK_COUNT>); 
    }

    virtual const std::type_info& type_info() const { 
        return typeid(base_node<HOOK_COUNT>); 
    }

    void clear() {
        for(auto& h : hooks) {
            h.erase();
        }
    }

    /// array of hooks to insert/erase from intrusive::lists
    std::array<hook<HOOK_COUNT>,HOOK_COUNT> hooks;
};

/**
 @brief an intrusive node 

 This node can be inserted into HOOK_COUNT distinct 
 intrusive::list<HOOK_COUNT,HOOK_INDEX>s.

 Outside code must provide these objects (allocated or otherwise).
 */
template <typename T, std::size_t HOOK_COUNT=1>
struct node : base_node<HOOK_COUNT> {
    using self_type = node<T,HOOK_COUNT>;

    node() {
        for(std::size_t i = 0; i < this->hooks.size(); ++i) {
            this->hooks[i].parent_ = this;
            this->hooks[i].index_ = i;
        }
    }

    explicit node(const T& v) : value(v) {
        for(std::size_t i = 0; i < this->hooks.size(); ++i) {
            this->hooks[i].parent_ = this;
            this->hooks[i].index_ = i;
        }
    }

    node(const self_type& other) = delete;
    node(self_type&& other) = delete;

    virtual ~node() { }

    const std::type_info& type_info() override { 
        return typeid(node<T,HOOK_COUNT>); 
    }

    const std::type_info& type_info() const override { 
        return typeid(node<T,HOOK_COUNT>); 
    }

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

    static std::string info_name() { 
        struct initializer {
            initializer() {
                std::stringstream ss;
                ss << "hce::intrusive::node<" 
                   << type::name<T>()
                   << ","
                   << std::to_string(HOOK_COUNT)
                   << ">"; 
                s = ss.str();
            }

            std::string s;
        };

        static initializer i;
        return i.s;
    }

    std::string name() const { return info_name(); }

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
template <std::size_t HOOK_COUNT=1, std::size_t HOOK_INDEX=0>
struct list : printable {
    using hook_type = hook<HOOK_COUNT>;
    using node_type = base_node<HOOK_COUNT>;

    struct base_iterator {
        using parent_type = list<HOOK_COUNT,HOOK_INDEX>;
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

    virtual ~list() { clear(); }

    static std::string info_name() { 
        struct initializer {
            initializer() {
                std::stringstream ss;
                ss << "hce::intrusive::list<" 
                   << std::to_string(HOOK_COUNT) 
                   << "," 
                   << std::to_string(HOOK_INDEX) << ">"; 
                s = ss.str();
            }

            std::string s;
        };

        static initializer i;
        return i.s;
    }

    std::string name() const { 
        return info_name(); 
    }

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
    std::size_t size() const {
        return static_cast<std::size_t>(std::distance(begin(), end()));
    }

    /// return the length of the list
    std::size_t length() const {
        return size();
    }

    /// return true if the list is empty, else false
    bool empty() const {
        return begin() == end();
    }

    /// push on the head of the list
    void push_front(node_type& n) {
        auto h = get_hook_(n);

        if(head_) {
            h->insert(head_);  // put old head after new hook
            head_ = h;
        } else {
            head_ = tail_ = h;
        }
    }

    /// push on the tail of the list
    void push_back(node_type& n) {
        auto h = get_hook_(n);

        if(tail_) {
            tail_->insert(h);  // put new hook after old tail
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

    /// insert into the list before the given iterator
    iterator insert(const iterator& it, node_type& n) {
        auto h = get_hook_(n);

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
            prev->insert(h);
        } else {
            // Should have been begin() case
            push_front(n);
        }

        return iterator(h);
    }

    /// insert into the list before the given reverse iterator
    ///
    /// reverse_iterator walks toward the front of the list. Inserting before
    /// a reverse iterator therefore places the new node after the pointed-to
    /// node in forward order (or at the corresponding end for rbegin/rend).
    ///
    /// @param it  Reverse iterator before which the node is inserted.
    ///            rend() inserts at the front; rbegin() inserts at the back.
    /// @param n   Node to insert. Must not already be embedded in a list
    ///            that uses the same hook index (call erase() first if moving).
    /// @return    Reverse iterator pointing at the newly inserted node.
    reverse_iterator insert(const reverse_iterator& it, node_type& n) {
        auto h = get_hook_(n);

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
            target->insert(h);
            // If we inserted after the current tail, update tail_
            if(tail_ == target) {
                tail_ = h;
            }
        } else {
            push_front(n);
        }

        return reverse_iterator(h);
    }

    /**
     @brief erases the iterator from this list 

     WARNING: if iterator.hook() is embedded in a different list whose index 
     collides with this one, it will be erased from *THAT* list, not this one.
     */
    iterator erase(const iterator& it) {
        return iterator(erase_(it.hook()));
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
    static hook_type* get_hook_(node_type& n) {
        return &n.hooks[HOOK_INDEX];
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

        h->erase();
        return ret;
    }

    hook_type* head_ = nullptr;
    hook_type* tail_ = nullptr;

    friend struct base_iterator;
    friend struct iterator;
    friend struct reverse_iterator;
};

} // intrusive 
} // hce
