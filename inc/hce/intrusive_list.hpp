#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis <durandal@cs.ucla.edu>

#include <iterator>
#include <cstddef>
#include <utility>

namespace hce {
namespace intrusive {

struct list;

/**
 @brief a linkage hook for intrusive lists

 Hooks are embedded by user types. A single object may contain any number of
 independent hooks, allowing it to participate in any number of lists
 simultaneously. The list itself has no knowledge of the containing type or
 how many hooks that type has.

 The destructor automatically unlinks the hook from any list it currently
 belongs to.
 */
struct hook {
    using self_type = hook;
    using list_type = list;

    hook() = default;
    explicit hook(void* parent) : parent_(parent) {}

    hook(const self_type&) = delete;
    hook(self_type&&) = delete;

    ~hook();

    self_type& operator=(const self_type&) = delete;
    self_type& operator=(self_type&&) = delete;

    /// optional user-managed parent pointer (e.g. the containing object)
    void* parent() const { return parent_; }
    void set_parent(void* p) { parent_ = p; }

    list_type* owning_list() const { return list_; }
    self_type* prev() const { return prev_; }
    self_type* next() const { return next_; }

    /// true if currently linked into a list
    bool embedded() const { return list_ != nullptr; }

private:
    void* parent_ = nullptr;
    list_type* list_ = nullptr;
    self_type* prev_ = nullptr;
    self_type* next_ = nullptr;

    friend struct list;
};

/**
 @brief an intrusive doubly-linked list that operates exclusively on hooks

 The list has no knowledge of any node type or of how many hooks a user
 type may contain. Users embed one or more `hook` members in their own
 types and pass specific hook instances to the list operations.

 Provides no allocation. The user is responsible for the lifetime of the
 objects that contain the hooks. Destroying a hook while it is still linked
 automatically unlinks it. Destroying the list unlinks all remaining hooks.

 Iterators yield `hook&` / `hook*`.
 */
struct list {
    using hook_type = hook;

    struct base_iterator {
        using iterator_category = std::bidirectional_iterator_tag;
        using value_type = hook_type;
        using difference_type = std::ptrdiff_t;
        using pointer = hook_type*;
        using reference = hook_type&;

        reference operator*() const { return *h_; }
        pointer operator->() const { return h_; }

        bool operator==(const base_iterator& o) const { return h_ == o.h_; }
        bool operator!=(const base_iterator& o) const { return h_ != o.h_; }

        hook_type* hook() const { return h_; }

    protected:
        hook_type* h_ = nullptr;
        friend struct list;
        explicit base_iterator(hook_type* h) : h_(h) {}
    };

    struct iterator : base_iterator {
        using typename base_iterator::iterator_category;
        using typename base_iterator::value_type;
        using typename base_iterator::difference_type;
        using typename base_iterator::pointer;
        using typename base_iterator::reference;

        iterator() = default;

        iterator& operator++() {
            h_ = h_->next();
            return *this;
        }

        iterator operator++(int) {
            auto tmp = *this;
            ++*this;
            return tmp;
        }

        iterator& operator--() {
            h_ = h_->prev();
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
        using typename base_iterator::iterator_category;
        using typename base_iterator::value_type;
        using typename base_iterator::difference_type;
        using typename base_iterator::pointer;
        using typename base_iterator::reference;

        reverse_iterator() = default;

        reverse_iterator& operator++() {
            h_ = h_->prev();
            return *this;
        }

        reverse_iterator operator++(int) {
            auto tmp = *this;
            ++*this;
            return tmp;
        }

        reverse_iterator& operator--() {
            h_ = h_->next();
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

    using const_iterator = iterator;
    using const_reverse_iterator = reverse_iterator;

    list() = default;
    ~list() { clear(); }

    list(const list&) = delete;
    list(list&&) = delete;
    list& operator=(const list&) = delete;
    list& operator=(list&&) = delete;

    iterator begin() { return iterator(head_); }
    iterator end() { return iterator(nullptr); }
    const_iterator begin() const { return const_iterator(head_); }
    const_iterator end() const { return const_iterator(nullptr); }
    const_iterator cbegin() const { return begin(); }
    const_iterator cend() const { return end(); }

    reverse_iterator rbegin() { return reverse_iterator(tail_); }
    reverse_iterator rend() { return reverse_iterator(nullptr); }
    const_reverse_iterator rbegin() const { return const_reverse_iterator(tail_); }
    const_reverse_iterator rend() const { return const_reverse_iterator(nullptr); }
    const_reverse_iterator crbegin() const { return rbegin(); }
    const_reverse_iterator crend() const { return rend(); }

    void clear() {
        auto it = begin();
        auto end_it = end();
        while (it != end_it) {
            it = erase(it);
        }
    }

    std::size_t size() const { return size_; }
    std::size_t length() const { return size(); }
    bool empty() const { return begin() == end(); }

    /// push on the head. Returns iterator to the hook, or end() if already embedded.
    iterator push_front(hook_type& h) {
        if (h.embedded()) { return iterator(nullptr); }

        if (head_) {
            h.next_ = head_;
            h.prev_ = nullptr;
            head_->prev_ = &h;
            head_ = &h;
        } else {
            head_ = tail_ = &h;
            h.prev_ = nullptr;
            h.next_ = nullptr;
        }

        h.list_ = this;
        ++size_;
        return iterator(&h);
    }

    /// push on the tail. Returns iterator to the hook, or end() if already embedded.
    iterator push_back(hook_type& h) {
        if (h.embedded()) { return iterator(nullptr); }

        if (tail_) {
            h.prev_ = tail_;
            h.next_ = nullptr;
            tail_->next_ = &h;
            tail_ = &h;
        } else {
            head_ = tail_ = &h;
            h.prev_ = nullptr;
            h.next_ = nullptr;
        }

        h.list_ = this;
        ++size_;
        return iterator(&h);
    }

    void pop_front() {
        if (empty()) { return; }
        erase(begin());
    }

    void pop_back() {
        if (empty()) { return; }
        erase(rbegin());
    }

    /**
     @brief insert the hook before the iterator

     If the hook is already embedded, returns end().
     If `it == end()`, appends.
     */
    iterator insert(const iterator& it, hook_type& h) {
        if (h.embedded()) { return iterator(nullptr); }

        if (it == end()) {
            return push_back(h);
        }

        if (it == begin()) {
            return push_front(h);
        }

        auto* target = it.hook();
        auto* prev = target ? target->prev_ : nullptr;

        h.prev_ = prev;
        h.next_ = target;
        if (prev) { prev->next_ = &h; }
        if (target) { target->prev_ = &h; }

        h.list_ = this;
        ++size_;
        return iterator(&h);
    }

    /**
     @brief insert before the reverse iterator

     `rend()` inserts at the front; `rbegin()` inserts at the back.
     Returns a reverse iterator to the inserted hook, or rend() on failure.
     */
    reverse_iterator insert(const reverse_iterator& it, hook_type& h) {
        if (h.embedded()) { return reverse_iterator(nullptr); }

        if (it == rend()) {
            push_front(h);
            return reverse_iterator(&h);
        }

        if (it == rbegin()) {
            push_back(h);
            return reverse_iterator(&h);
        }

        auto* target = it.hook();
        if (target) {
            auto* next = target->next_;
            h.prev_ = target;
            h.next_ = next;
            target->next_ = &h;
            if (next) { next->prev_ = &h; }
            if (tail_ == target) { tail_ = &h; }
            h.list_ = this;
            ++size_;
        } else {
            push_front(h);
        }

        return reverse_iterator(&h);
    }

    /// return iterator to the hook if it is in this list, else end()
    iterator find(hook_type& h) {
        if (h.list_ == this) { return iterator(&h); }
        return iterator(nullptr);
    }

    /// return reverse iterator to the hook if it is in this list, else rend()
    reverse_iterator rfind(hook_type& h) {
        if (h.list_ == this) { return reverse_iterator(&h); }
        return reverse_iterator(nullptr);
    }

    /**
     @brief erase the hook pointed to by the iterator

     Returns an iterator to the next hook in forward order, or end().
     */
    iterator erase(const iterator& it) {
        auto* h = it.hook();
        if (!h || h->list_ != this) { return iterator(nullptr); }
        return iterator(erase_(h));
    }

    /**
     @brief erase the hook pointed to by the reverse iterator

     The returned reverse iterator points at the element that follows the
     erased one in reverse order (i.e. the previous hook in forward order).
     */
    reverse_iterator erase(const reverse_iterator& it) {
        auto* h = it.hook();
        if (!h || h->list_ != this) { return reverse_iterator(nullptr); }

        hook_type* next_rev = h->prev_;
        erase_(h);
        return reverse_iterator(next_rev);
    }

    /// O(1) erase of a specific hook (must be in this list)
    void erase(hook_type& h) {
        erase_(&h);
    }

private:
    hook_type* erase_(hook_type* h) {
        if (!h || h->list_ != this) { return nullptr; }

        hook_type* ret = h->next_;

        if (head_ == h) { head_ = h->next_; }
        if (tail_ == h) { tail_ = h->prev_; }

        if (h->prev_) { h->prev_->next_ = h->next_; }
        if (h->next_) { h->next_->prev_ = h->prev_; }

        h->prev_ = nullptr;
        h->next_ = nullptr;
        h->list_ = nullptr;

        --size_;
        return ret;
    }

    std::size_t size_ = 0;
    hook_type* head_ = nullptr;
    hook_type* tail_ = nullptr;

    friend struct hook;
    friend struct base_iterator;
    friend struct iterator;
    friend struct reverse_iterator;
};

inline hook::~hook() {
    if (list_) {
        list_->erase_(this);
    }
}

} // namespace intrusive
} // namespace hce
