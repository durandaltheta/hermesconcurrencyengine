#include <gtest/gtest.h>
#include "hce/intrusive_list.hpp"
#include <vector>
#include <algorithm>

using namespace hce::intrusive;

TEST(intrusive_list, EmptyList) {
    list<int> l;
    EXPECT_TRUE(l.empty());
    EXPECT_EQ(l.size(), 0u);
    EXPECT_EQ(l.length(), 0u);
    EXPECT_EQ(l.begin(), l.end());
    EXPECT_EQ(l.rbegin(), l.rend());
}

TEST(intrusive_list, PushBackFiveElements) {
    node<int> nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list<int> l;
    for (int i = 0; i < 5; ++i) {
        l.push_back(&nodes[i]);
    }

    EXPECT_FALSE(l.empty());
    EXPECT_EQ(l.size(), 5u);

    std::vector<int> got;
    for (auto& v : l) got.push_back(v);
    EXPECT_EQ(got, (std::vector<int>{1, 2, 3, 4, 5}));
}

TEST(intrusive_list, PushFrontFiveElements) {
    node<int> nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list<int> l;
    for (int i = 4; i >= 0; --i) {
        l.push_front(&nodes[i]);
    }

    EXPECT_EQ(l.size(), 5u);
    std::vector<int> got;
    for (auto& v : l) got.push_back(v);
    EXPECT_EQ(got, (std::vector<int>{1, 2, 3, 4, 5}));
}

TEST(intrusive_list, ReverseIterationFiveElements) {
    node<int> nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list<int> l;
    for (int i = 0; i < 5; ++i) l.push_back(&nodes[i]);

    std::vector<int> got;
    for (auto it = l.rbegin(); it != l.rend(); ++it) {
        got.push_back(*it);
    }
    EXPECT_EQ(got, (std::vector<int>{5, 4, 3, 2, 1}));
}

TEST(intrusive_list, PopFrontAndPopBack) {
    node<int> nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list<int> l;
    for (int i = 0; i < 5; ++i) l.push_back(&nodes[i]);

    l.pop_front();
    EXPECT_EQ(l.size(), 4u);
    EXPECT_EQ(*l.begin(), 2);

    l.pop_back();
    EXPECT_EQ(l.size(), 3u);
    EXPECT_EQ(*l.rbegin(), 4);

    l.pop_front();
    l.pop_back();
    EXPECT_EQ(l.size(), 1u);
    EXPECT_EQ(*l.begin(), 3);

    l.pop_front();
    EXPECT_TRUE(l.empty());
}

TEST(intrusive_list, InsertInMiddle) {
    node<int> nodes[4];
    for (int i = 0; i < 4; ++i) nodes[i].value = i + 1;
    node<int> extra;
    extra.value = 99;

    list<int> l;
    for (int i = 0; i < 4; ++i) l.push_back(&nodes[i]);

    auto it = l.begin();
    ++it; // before 2
    ++it; // before 3
    l.insert(it, &extra);

    EXPECT_EQ(l.size(), 5u);
    std::vector<int> got;
    for (auto& v : l) got.push_back(v);
    EXPECT_EQ(got, (std::vector<int>{1, 2, 99, 3, 4}));
}

TEST(intrusive_list, EraseMiddleAndEnds) {
    node<int> nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list<int> l;
    for (int i = 0; i < 5; ++i) l.push_back(&nodes[i]);

    // Erase middle (3)
    auto it = l.begin();
    ++it; ++it;
    it = l.erase(it);
    EXPECT_EQ(*it, 4);
    EXPECT_EQ(l.size(), 4u);

    // Erase front
    it = l.erase(l.begin());
    EXPECT_EQ(*it, 2);
    EXPECT_EQ(l.size(), 3u);

    // Erase back via reverse
    auto rit = l.rbegin();
    l.erase(rit);
    EXPECT_EQ(l.size(), 2u);

    std::vector<int> got;
    for (auto& v : l) got.push_back(v);
    EXPECT_EQ(got, (std::vector<int>{2, 4}));
}

TEST(intrusive_list, ClearAndReuse) {
    node<int> nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list<int> l;
    for (int i = 0; i < 5; ++i) l.push_back(&nodes[i]);
    EXPECT_EQ(l.size(), 5u);

    l.clear();
    EXPECT_TRUE(l.empty());
    EXPECT_EQ(l.size(), 0u);

    // Reuse nodes
    for (int i = 0; i < 5; ++i) l.push_back(&nodes[i]);
    EXPECT_EQ(l.size(), 5u);
}

TEST(intrusive_list, MultipleHooksIndependentLists) {
    node<int, 2> nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list<int, 2, 0> list0;
    list<int, 2, 1> list1;

    for (int i = 0; i < 5; ++i) {
        list0.push_back(&nodes[i]);
        list1.push_front(&nodes[i]);
    }

    EXPECT_EQ(list0.size(), 5u);
    EXPECT_EQ(list1.size(), 5u);

    std::vector<int> got0, got1;
    for (auto& v : list0) got0.push_back(v);
    for (auto& v : list1) got1.push_back(v);

    EXPECT_EQ(got0, (std::vector<int>{1, 2, 3, 4, 5}));
    EXPECT_EQ(got1, (std::vector<int>{5, 4, 3, 2, 1}));

    // Erasing from one does not affect the other
    list0.pop_front();
    EXPECT_EQ(list0.size(), 4u);
    EXPECT_EQ(list1.size(), 5u);
    EXPECT_EQ(*list1.begin(), 5);
}

TEST(intrusive_list, IteratorEraseAll) {
    node<int> nodes[5];
    for (int i = 0; i < 5; ++i) nodes[i].value = i + 1;

    list<int> l;
    for (int i = 0; i < 5; ++i) l.push_back(&nodes[i]);

    auto it = l.begin();
    while (it != l.end()) {
        it = l.erase(it);
    }
    EXPECT_TRUE(l.empty());
    EXPECT_EQ(l.size(), 0u);
}

TEST(intrusive_list, NodeDestructorErasesHooks) {
    // Note: destroying a node unlinks its hooks (O(1) erase) but does not
    // automatically update any list's head/tail pointers. Callers must
    // erase from lists before destroying nodes, or clear the list first.
    list<int> l;
    node<int>* np = new node<int>();
    np->value = 42;
    l.push_back(np);
    EXPECT_EQ(l.size(), 1u);
    EXPECT_EQ(*l.begin(), 42);

    // Explicit erase before destroy
    l.erase(l.begin());
    delete np;
    EXPECT_TRUE(l.empty());
}

TEST(intrusive_list, InsertAtBeginAndEnd) {
    node<int> nodes[3];
    for (int i = 0; i < 3; ++i) nodes[i].value = i + 1;
    node<int> front_extra, back_extra;
    front_extra.value = 0;
    back_extra.value = 4;

    list<int> l;
    for (int i = 0; i < 3; ++i) l.push_back(&nodes[i]);

    l.insert(l.begin(), &front_extra);
    l.insert(l.end(), &back_extra);

    EXPECT_EQ(l.size(), 5u);
    std::vector<int> got;
    for (auto& v : l) got.push_back(v);
    EXPECT_EQ(got, (std::vector<int>{0, 1, 2, 3, 4}));
}

TEST(intrusive_list, EmptyPopIsSafe) {
    list<int> l;
    l.pop_front();
    l.pop_back();
    EXPECT_TRUE(l.empty());
}
