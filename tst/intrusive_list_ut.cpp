#include <gtest/gtest.h>
#include "hce/intrusive_list.hpp"
#include <vector>
#include <algorithm>
#include <string>

using namespace hce::intrusive;

TEST(intrusive_list, EmptyList) {
    list<> l;
    EXPECT_TRUE(l.empty());
    EXPECT_EQ(l.size(), 0u);
    EXPECT_EQ(l.length(), 0u);
    EXPECT_EQ(l.begin(), l.end());
    EXPECT_EQ(l.rbegin(), l.rend());
}

TEST(intrusive_list, PushBackFiveElements) {
    node<int> nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list<> l;
    for (int i = 0; i < 5; ++i) {
        l.push_back(nodes[i]);
    }

    EXPECT_FALSE(l.empty());
    EXPECT_EQ(l.size(), 5u);

    std::vector<int> got;
    for (auto& v : l) got.push_back(node<int>::to(v).value);
    EXPECT_EQ(got, (std::vector<int>{1, 2, 3, 4, 5}));
}

TEST(intrusive_list, PushFrontFiveElements) {
    node<int> nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list<> l;
    for (int i = 4; i >= 0; --i) {
        l.push_front(nodes[i]);
    }

    EXPECT_EQ(l.size(), 5u);
    std::vector<int> got;
    for (auto& v : l) got.push_back(node<int>::to(v).value);
    EXPECT_EQ(got, (std::vector<int>{1, 2, 3, 4, 5}));
}

TEST(intrusive_list, ReverseIterationFiveElements) {
    node<int> nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list<> l;
    for (int i = 0; i < 5; ++i) l.push_back(nodes[i]);

    std::vector<int> got;
    for (auto it = l.rbegin(); it != l.rend(); ++it) {
        got.push_back(node<int>::to(*it).value);
    }
    EXPECT_EQ(got, (std::vector<int>{5, 4, 3, 2, 1}));
}

TEST(intrusive_list, PopFrontAndPopBack) {
    node<int> nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list<> l;
    for (int i = 0; i < 5; ++i) l.push_back(nodes[i]);

    l.pop_front();
    EXPECT_EQ(l.size(), 4u);
    EXPECT_EQ(node<int>::to(*l.begin()).value, 2);

    l.pop_back();
    EXPECT_EQ(l.size(), 3u);
    EXPECT_EQ(node<int>::to(*l.rbegin()).value, 4);

    l.pop_front();
    l.pop_back();
    EXPECT_EQ(l.size(), 1u);
    EXPECT_EQ(node<int>::to(*l.begin()).value, 3);

    l.pop_front();
    EXPECT_TRUE(l.empty());
}

TEST(intrusive_list, InsertInMiddle) {
    node<int> nodes[4];
    for (int i = 0; i < 4; ++i) nodes[i].value = i + 1;
    node<int> extra;
    extra.value = 99;

    list<> l;
    for (int i = 0; i < 4; ++i) l.push_back(nodes[i]);

    auto it = l.begin();
    ++it; // before 2
    ++it; // before 3
    l.insert(it, extra);

    EXPECT_EQ(l.size(), 5u);
    std::vector<int> got;
    for (auto& v : l) got.push_back(node<int>::to(v).value);
    EXPECT_EQ(got, (std::vector<int>{1, 2, 99, 3, 4}));
}

TEST(intrusive_list, EraseMiddleAndEnds) {
    node<int> nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list<> l;
    for (int i = 0; i < 5; ++i) l.push_back(nodes[i]);

    // Erase middle (3)
    auto it = l.begin();
    ++it; ++it;
    it = l.erase(it);
    EXPECT_EQ(node<int>::to(*it).value, 4);
    EXPECT_EQ(l.size(), 4u);

    // Erase front
    it = l.erase(l.begin());
    EXPECT_EQ(node<int>::to(*it).value, 2);
    EXPECT_EQ(l.size(), 3u);

    // Erase back via reverse
    auto rit = l.rbegin();
    l.erase(rit);
    EXPECT_EQ(l.size(), 2u);

    std::vector<int> got;
    for (auto& v : l) got.push_back(node<int>::to(v).value);
    EXPECT_EQ(got, (std::vector<int>{2, 4}));
}

TEST(intrusive_list, ClearAndReuse) {
    node<int> nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list<> l;
    for (int i = 0; i < 5; ++i) l.push_back(nodes[i]);
    EXPECT_EQ(l.size(), 5u);

    l.clear();
    EXPECT_TRUE(l.empty());
    EXPECT_EQ(l.size(), 0u);

    // Reuse nodes
    for (int i = 0; i < 5; ++i) l.push_back(nodes[i]);
    EXPECT_EQ(l.size(), 5u);
}

TEST(intrusive_list, MultipleHooksIndependentLists) {
    node<int, 2> nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list<2> list0(0);
    list<2> list1(1);

    for (int i = 0; i < 5; ++i) {
        list0.push_back(nodes[i]);
        list1.push_front(nodes[i]);
    }

    EXPECT_EQ(list0.size(), 5u);
    EXPECT_EQ(list1.size(), 5u);

    std::vector<int> got0, got1;
    for (auto& v : list0) got0.push_back(node<int, 2>::to(v).value);
    for (auto& v : list1) got1.push_back(node<int, 2>::to(v).value);

    EXPECT_EQ(got0, (std::vector<int>{1, 2, 3, 4, 5}));
    EXPECT_EQ(got1, (std::vector<int>{5, 4, 3, 2, 1}));

    // Erasing from one does not affect the other
    list0.pop_front();
    EXPECT_EQ(list0.size(), 4u);
    EXPECT_EQ(list1.size(), 5u);
    EXPECT_EQ((node<int, 2>::to(*list1.begin()).value), 5);
}

TEST(intrusive_list, IteratorEraseAll) {
    node<int> nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list<> l;
    for (int i = 0; i < 5; ++i) l.push_back(nodes[i]);

    auto it = l.begin();
    while (it != l.end()) {
        it = l.erase(it);
    }
    EXPECT_TRUE(l.empty());
    EXPECT_EQ(l.size(), 0u);
}

TEST(intrusive_list, NodeDestructorErasesHooks) {
    // Destroying a node properly unlinks its hooks from any lists
    // (updating head/tail and size via the coupled erase path).
    list<> l;
    {
        node<int> n;
        n.value = 42;
        l.push_back(n);
        EXPECT_EQ(l.size(), 1u);
        EXPECT_EQ(node<int>::to(*l.begin()).value, 42);
        // n goes out of scope here; dtor must clean the list
    }
    EXPECT_TRUE(l.empty());
    EXPECT_EQ(l.size(), 0u);
    EXPECT_EQ(l.begin(), l.end());
}

TEST(intrusive_list, InsertAtBeginAndEnd) {
    node<int> nodes[3];
    for (int i = 0; i < 3; ++i) nodes[i].value = i + 1;
    node<int> front_extra, back_extra;
    front_extra.value = 0;
    back_extra.value = 4;

    list<> l;
    for (int i = 0; i < 3; ++i) l.push_back(nodes[i]);

    l.insert(l.begin(), front_extra);
    l.insert(l.end(), back_extra);

    EXPECT_EQ(l.size(), 5u);
    std::vector<int> got;
    for (auto& v : l) got.push_back(node<int>::to(v).value);
    EXPECT_EQ(got, (std::vector<int>{0, 1, 2, 3, 4}));
}

TEST(intrusive_list, EmptyPopIsSafe) {
    list<> l;
    l.pop_front();
    l.pop_back();
    EXPECT_TRUE(l.empty());
}

TEST(intrusive_list, NewAPI_TypedAccessAndIs) {
    node<int> nint;
    nint.value = 7;
    node<std::string> nstr;
    nstr.value = "hello";

    list<> l;
    l.push_back(nint);
    l.push_back(nstr);

    EXPECT_EQ(l.size(), 2u);

    auto it = l.begin();
    EXPECT_TRUE(node<int>::is(*it));
    EXPECT_FALSE(node<std::string>::is(*it));
    EXPECT_EQ(node<int>::to(*it).value, 7);

    ++it;
    EXPECT_TRUE(node<std::string>::is(*it));
    EXPECT_EQ(node<std::string>::to(*it).value, "hello");
}

TEST(intrusive_list, NewAPI_EraseByNodeReference) {
    node<int> n1, n2;
    n1.value = 1;
    n2.value = 2;

    list<> l;
    l.push_back(n1);
    l.push_back(n2);

    l.erase(n1);  // O(1) erase by node ref
    EXPECT_EQ(l.size(), 1u);
    EXPECT_EQ(node<int>::to(*l.begin()).value, 2);

    l.erase(n2);
    EXPECT_TRUE(l.empty());
}

TEST(intrusive_list, NewAPI_MixedTypesIndependentHooks) {
    node<int, 2> ni;
    ni.value = 42;
    node<double, 2> nd;
    nd.value = 3.14;

    list<2> l0(0);
    list<2> l1(1);

    l0.push_back(ni);
    l0.push_back(nd);
    l1.push_front(ni);
    l1.push_back(nd);

    EXPECT_EQ(l0.size(), 2u);
    EXPECT_EQ(l1.size(), 2u);

    // l0: int then double
    auto it0 = l0.begin();
    EXPECT_EQ((node<int, 2>::to(*it0).value), 42);
    ++it0;
    EXPECT_EQ((node<double, 2>::to(*it0).value), 3.14);

    // erase from one list doesn't affect the other
    l0.erase(ni);
    EXPECT_EQ(l0.size(), 1u);
    EXPECT_EQ(l1.size(), 2u);
    EXPECT_EQ((node<int, 2>::to(*l1.begin()).value), 42);
}


TEST(intrusive_list, ReverseInsertAtEndsAndMiddle) {
    // Nodes must outlive the list. Intrusive list stores raw hooks;
    // the list destructor walks them, so nodes cannot be destroyed first.
    node<int> nodes[4];
    for (int i = 0; i < 4; ++i) nodes[i].value = i + 1;

    node<int> front_rev;
    front_rev.value = 10;
    node<int> back_rev;
    back_rev.value = 20;
    node<int> mid_rev;
    mid_rev.value = 30;

    list<> l;
    for (int i = 0; i < 4; ++i) l.push_back(nodes[i]);
    // forward: 1 2 3 4

    // insert before rend() -> front of list
    l.insert(l.rend(), front_rev);
    // forward: 10 1 2 3 4

    // insert before rbegin() -> back of list
    l.insert(l.rbegin(), back_rev);
    // forward: 10 1 2 3 4 20

    auto rit = l.rbegin();
    ++rit; // points at 4
    ++rit; // points at 3
    l.insert(rit, mid_rev);
    // reverse insert before 3 => after 3 in forward: 10 1 2 3 30 4 20

    std::vector<int> got;
    for (auto& v : l) got.push_back(node<int>::to(v).value);
    EXPECT_EQ(got, (std::vector<int>{10, 1, 2, 3, 30, 4, 20}));

    // reverse order should be 20 4 30 3 2 1 10
    std::vector<int> rgot;
    for (auto it = l.rbegin(); it != l.rend(); ++it) {
        rgot.push_back(node<int>::to(*it).value);
    }
    EXPECT_EQ(rgot, (std::vector<int>{20, 4, 30, 3, 2, 1, 10}));
}

TEST(intrusive_list, ReverseEraseReturnsNextInReverse) {
    node<int> nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list<> l;
    for (int i = 0; i < 5; ++i) l.push_back(nodes[i]);
    // forward: 1 2 3 4 5
    // reverse: 5 4 3 2 1

    auto rit = l.rbegin();
    ++rit; // points at 4
    rit = l.erase(rit); // erase 4, next reverse should be 3
    EXPECT_EQ(node<int>::to(*rit).value, 3);

    std::vector<int> got;
    for (auto& v : l) got.push_back(node<int>::to(v).value);
    EXPECT_EQ(got, (std::vector<int>{1, 2, 3, 5}));
}
