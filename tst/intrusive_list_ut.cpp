#include <gtest/gtest.h>
#include "hce/intrusive_list.hpp"
#include <vector>
#include <string>

using namespace hce::intrusive;

// Simple test node with a single hook and a value.
// The hook's parent points back at the node so we can recover the value
// from an iterator.
struct int_node {
    int value = 0;
    hook h;

    int_node() { h.set_parent(this); }
    explicit int_node(int v) : value(v) { h.set_parent(this); }
};

// Node with two independent hooks (for multi-list tests).
struct multi_node {
    int value = 0;
    hook h0;
    hook h1;

    multi_node() {
        h0.set_parent(this);
        h1.set_parent(this);
    }
    explicit multi_node(int v) : value(v) {
        h0.set_parent(this);
        h1.set_parent(this);
    }
};

// Helper to recover the node from a hook during iteration.
template <typename Node>
Node& node_from(const hook& h) {
    return *static_cast<Node*>(h.parent());
}

TEST(intrusive_list, EmptyList) {
    list l;
    EXPECT_TRUE(l.empty());
    EXPECT_EQ(l.size(), 0u);
    EXPECT_EQ(l.length(), 0u);
    EXPECT_EQ(l.begin(), l.end());
    EXPECT_EQ(l.rbegin(), l.rend());
}

TEST(intrusive_list, PushBackFiveElements) {
    int_node nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list l;
    for (int i = 0; i < 5; ++i) {
        l.push_back(nodes[i].h);
    }

    EXPECT_FALSE(l.empty());
    EXPECT_EQ(l.size(), 5u);

    std::vector<int> got;
    for (auto& h : l) got.push_back(node_from<int_node>(h).value);
    EXPECT_EQ(got, (std::vector<int>{1, 2, 3, 4, 5}));
}

TEST(intrusive_list, PushFrontFiveElements) {
    int_node nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list l;
    for (int i = 4; i >= 0; --i) {
        l.push_front(nodes[i].h);
    }

    EXPECT_EQ(l.size(), 5u);
    std::vector<int> got;
    for (auto& h : l) got.push_back(node_from<int_node>(h).value);
    EXPECT_EQ(got, (std::vector<int>{1, 2, 3, 4, 5}));
}

TEST(intrusive_list, ReverseIterationFiveElements) {
    int_node nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list l;
    for (int i = 0; i < 5; ++i) l.push_back(nodes[i].h);

    std::vector<int> got;
    for (auto it = l.rbegin(); it != l.rend(); ++it) {
        got.push_back(node_from<int_node>(*it).value);
    }
    EXPECT_EQ(got, (std::vector<int>{5, 4, 3, 2, 1}));
}

TEST(intrusive_list, PopFrontAndPopBack) {
    int_node nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list l;
    for (int i = 0; i < 5; ++i) l.push_back(nodes[i].h);

    l.pop_front();
    EXPECT_EQ(l.size(), 4u);
    EXPECT_EQ(node_from<int_node>(*l.begin()).value, 2);

    l.pop_back();
    EXPECT_EQ(l.size(), 3u);
    EXPECT_EQ(node_from<int_node>(*l.rbegin()).value, 4);

    l.pop_front();
    l.pop_back();
    EXPECT_EQ(l.size(), 1u);
    EXPECT_EQ(node_from<int_node>(*l.begin()).value, 3);

    l.pop_front();
    EXPECT_TRUE(l.empty());
}

TEST(intrusive_list, InsertInMiddle) {
    int_node nodes[4];
    for (int i = 0; i < 4; ++i) nodes[i].value = i + 1;
    int_node extra(99);

    list l;
    for (int i = 0; i < 4; ++i) l.push_back(nodes[i].h);

    auto it = l.begin();
    ++it; // before 2
    ++it; // before 3
    l.insert(it, extra.h);

    EXPECT_EQ(l.size(), 5u);
    std::vector<int> got;
    for (auto& h : l) got.push_back(node_from<int_node>(h).value);
    EXPECT_EQ(got, (std::vector<int>{1, 2, 99, 3, 4}));
}

TEST(intrusive_list, EraseMiddleAndEnds) {
    int_node nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list l;
    for (int i = 0; i < 5; ++i) l.push_back(nodes[i].h);

    // Erase middle (3)
    auto it = l.begin();
    ++it; ++it;
    it = l.erase(it);
    EXPECT_EQ(node_from<int_node>(*it).value, 4);
    EXPECT_EQ(l.size(), 4u);

    // Erase front
    it = l.erase(l.begin());
    EXPECT_EQ(node_from<int_node>(*it).value, 2);
    EXPECT_EQ(l.size(), 3u);

    // Erase back via reverse
    auto rit = l.rbegin();
    l.erase(rit);
    EXPECT_EQ(l.size(), 2u);

    std::vector<int> got;
    for (auto& h : l) got.push_back(node_from<int_node>(h).value);
    EXPECT_EQ(got, (std::vector<int>{2, 4}));
}

TEST(intrusive_list, ClearAndReuse) {
    int_node nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list l;
    for (int i = 0; i < 5; ++i) l.push_back(nodes[i].h);
    EXPECT_EQ(l.size(), 5u);

    l.clear();
    EXPECT_TRUE(l.empty());
    EXPECT_EQ(l.size(), 0u);

    // Reuse nodes
    for (int i = 0; i < 5; ++i) l.push_back(nodes[i].h);
    EXPECT_EQ(l.size(), 5u);
}

TEST(intrusive_list, MultipleHooksIndependentLists) {
    multi_node nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list list0;
    list list1;

    for (int i = 0; i < 5; ++i) {
        list0.push_back(nodes[i].h0);
        list1.push_front(nodes[i].h1);
    }

    EXPECT_EQ(list0.size(), 5u);
    EXPECT_EQ(list1.size(), 5u);

    std::vector<int> got0, got1;
    for (auto& h : list0) got0.push_back(node_from<multi_node>(h).value);
    for (auto& h : list1) got1.push_back(node_from<multi_node>(h).value);

    EXPECT_EQ(got0, (std::vector<int>{1, 2, 3, 4, 5}));
    EXPECT_EQ(got1, (std::vector<int>{5, 4, 3, 2, 1}));

    // Erasing from one does not affect the other
    list0.pop_front();
    EXPECT_EQ(list0.size(), 4u);
    EXPECT_EQ(list1.size(), 5u);
    EXPECT_EQ(node_from<multi_node>(*list1.begin()).value, 5);
}

TEST(intrusive_list, IteratorEraseAll) {
    int_node nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list l;
    for (int i = 0; i < 5; ++i) l.push_back(nodes[i].h);

    auto it = l.begin();
    while (it != l.end()) {
        it = l.erase(it);
    }
    EXPECT_TRUE(l.empty());
    EXPECT_EQ(l.size(), 0u);
}

TEST(intrusive_list, HookDestructorUnlinks) {
    // Destroying a hook (via its containing node) properly unlinks it
    // from any list, updating head/tail and size.
    list l;
    {
        int_node n(42);
        l.push_back(n.h);
        EXPECT_EQ(l.size(), 1u);
        EXPECT_EQ(node_from<int_node>(*l.begin()).value, 42);
    }
    EXPECT_TRUE(l.empty());
    EXPECT_EQ(l.size(), 0u);
    EXPECT_EQ(l.begin(), l.end());
}

TEST(intrusive_list, EraseByHookReference) {
    int_node n1(1), n2(2);

    list l;
    l.push_back(n1.h);
    l.push_back(n2.h);

    l.erase(n1.h);  // O(1) erase by hook ref
    EXPECT_EQ(l.size(), 1u);
    EXPECT_EQ(node_from<int_node>(*l.begin()).value, 2);
}

TEST(intrusive_list, FindAndRFind) {
    int_node n1(1), n2(2), n3(3);
    list l;
    l.push_back(n1.h);
    l.push_back(n2.h);

    auto it = l.find(n2.h);
    EXPECT_NE(it, l.end());
    EXPECT_EQ(node_from<int_node>(*it).value, 2);

    auto rit = l.rfind(n1.h);
    EXPECT_NE(rit, l.rend());
    EXPECT_EQ(node_from<int_node>(*rit).value, 1);

    // Not in list
    EXPECT_EQ(l.find(n3.h), l.end());
    EXPECT_EQ(l.rfind(n3.h), l.rend());
}

TEST(intrusive_list, AlreadyEmbeddedRejected) {
    int_node n(42);
    list l1, l2;
    l1.push_back(n.h);
    // Second insertion of the same hook must be rejected
    auto it = l2.push_back(n.h);
    EXPECT_EQ(it, l2.end());
    EXPECT_EQ(l2.size(), 0u);
    EXPECT_EQ(l1.size(), 1u);
}

TEST(intrusive_list, MixedTypesViaDifferentHooks) {
    // Different types can live in the same list as long as each provides a hook.
    // The list itself is untyped.
    struct str_node {
        std::string value;
        hook h;
        str_node(std::string s) : value(std::move(s)) { h.set_parent(this); }
    };

    int_node ni(42);
    str_node ns("hello");

    list l;
    l.push_back(ni.h);
    l.push_back(ns.h);

    EXPECT_EQ(l.size(), 2u);

    auto it = l.begin();
    EXPECT_EQ(node_from<int_node>(*it).value, 42);
    ++it;
    EXPECT_EQ(node_from<str_node>(*it).value, "hello");
}

TEST(intrusive_list, IndependentListsOnSameObject) {
    multi_node n(42);
    multi_node other(7);

    list l0, l1;
    l0.push_back(n.h0);
    l0.push_back(other.h0);
    l1.push_front(n.h1);
    l1.push_back(other.h1);

    EXPECT_EQ(l0.size(), 2u);
    EXPECT_EQ(l1.size(), 2u);

    // erase from one list doesn't affect the other
    l0.erase(n.h0);
    EXPECT_EQ(l0.size(), 1u);
    EXPECT_EQ(l1.size(), 2u);
    EXPECT_EQ(node_from<multi_node>(*l1.begin()).value, 42);
}

TEST(intrusive_list, ReverseInsertAtEndsAndMiddle) {
    int_node nodes[4];
    for (int i = 0; i < 4; ++i) nodes[i].value = i + 1;

    int_node front_rev(10);
    int_node back_rev(20);
    int_node mid_rev(30);

    list l;
    for (int i = 0; i < 4; ++i) l.push_back(nodes[i].h);
    // forward: 1 2 3 4

    // insert before rend() -> front of list
    l.insert(l.rend(), front_rev.h);
    // forward: 10 1 2 3 4

    // insert before rbegin() -> back of list
    l.insert(l.rbegin(), back_rev.h);
    // forward: 10 1 2 3 4 20

    auto rit = l.rbegin();
    ++rit; // points at 4
    ++rit; // points at 3
    l.insert(rit, mid_rev.h);
    // reverse insert before 3 => after 3 in forward: 10 1 2 3 30 4 20

    std::vector<int> got;
    for (auto& h : l) got.push_back(node_from<int_node>(h).value);
    EXPECT_EQ(got, (std::vector<int>{10, 1, 2, 3, 30, 4, 20}));

    // reverse order should be 20 4 30 3 2 1 10
    std::vector<int> rgot;
    for (auto it = l.rbegin(); it != l.rend(); ++it) {
        rgot.push_back(node_from<int_node>(*it).value);
    }
    EXPECT_EQ(rgot, (std::vector<int>{20, 4, 30, 3, 2, 1, 10}));
}

TEST(intrusive_list, ReverseEraseReturnsNextInReverse) {
    int_node nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list l;
    for (int i = 0; i < 5; ++i) l.push_back(nodes[i].h);
    // forward: 1 2 3 4 5
    // reverse: 5 4 3 2 1

    auto rit = l.rbegin();
    ++rit; // points at 4
    rit = l.erase(rit); // erase 4, next reverse should be 3
    EXPECT_EQ(node_from<int_node>(*rit).value, 3);

    std::vector<int> got;
    for (auto& h : l) got.push_back(node_from<int_node>(h).value);
    EXPECT_EQ(got, (std::vector<int>{1, 2, 3, 5}));
}

TEST(intrusive_list, ListDestructorUnlinks) {
    int_node n1(1), n2(2);
    {
        list l;
        l.push_back(n1.h);
        l.push_back(n2.h);
        EXPECT_TRUE(n1.h.embedded());
        EXPECT_TRUE(n2.h.embedded());
    }
    // After list destruction the hooks must no longer be embedded
    EXPECT_FALSE(n1.h.embedded());
    EXPECT_FALSE(n2.h.embedded());
}
