#include <new>
#include "hce/cleanup.hpp"

hce::cleanup::cleanup() : list_(nullptr) { }
hce::cleanup::~cleanup(){}

hce::cleanup::key hce::cleanup::install(operation op, void* arg) {
    node* next = (node*)(this->cleanup_alloc(sizeof(node)));
    new(next) node(list_, op, arg);
    list_ = next;
    return (hce::cleanup::key)next;
}

void hce::cleanup::uninstall(hce::cleanup::key k) {
    node* prev = list_;
    node* cur = list_;

    // search the list and remove it when found 
    if(cur) [[likely]] {
        do {
            if(cur == (node*)k) {
                if(prev == list_) {
                    // we're at the head
                    list_ = list_->next;
                } else {
                    // we're somewhere deeper in the list
                    prev = cur->next;
                }
                    
                this->cleanup_dealloc(cur);
                break;
            }

            prev = cur;
            cur = cur->next;
        } while(cur);
    }
}

void hce::cleanup::clean() {
    // trigger the callback if it is set, then unset it
    if(list_) [[likely]] {
        do {
            data d{list_->install, this};
            list_->op(d);
            node* old = list_;
            list_ = list_->next;
            this->cleanup_dealloc(old);
        } while(list_);
    }
}

hce::cleanup::node::node(node* n, operation o, void* i) :
    next(n),
    op(o),
    install(i)
{ }
