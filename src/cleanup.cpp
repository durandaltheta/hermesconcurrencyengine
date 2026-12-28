#include <new>
#include "hce/cleanup.hpp"

hce::cleanup::cleanup() = default;
hce::cleanup::~cleanup(){}

hce::cleanup::key hce::cleanup::install(operation op, void* arg) {
    node* n;

    if (!embedded_.op) {
        // common case: reuse the embedded node (no allocation)
        n = &embedded_;
        n->next = list_;
    } else {
        // additional nodes still go through the virtual allocator
        n = static_cast<node*>(cleanup_alloc(sizeof(node)));
        n->next = list_;
    }

    n->op = op;
    n->install = arg;
    list_ = n;
    return n;
}

void hce::cleanup::uninstall(hce::cleanup::key k) {
    if (!k || !list_) return;

    node* target = static_cast<node*>(k);
    node* prev = nullptr;
    node* cur = list_;

    while (cur) {
        if (cur == target) {
            if (prev)
                prev->next = cur->next;
            else
                list_ = cur->next;

            if (cur != &embedded_)
                cleanup_dealloc(cur);
            else
                cur->op = nullptr;   // mark embedded free for reuse

            return;
        }
        prev = cur;
        cur = cur->next;
    }
}

void hce::cleanup::clean() {
    while (list_) {
        data d{list_->install, this};
        list_->op(d);

        node* old = list_;
        list_ = list_->next;

        if (old != &embedded_)
            cleanup_dealloc(old);
        else
            old->op = nullptr;       // clear so it can be reused if needed
    }
}
