#pragma once
//SPDX-License-Identifier: MIT
//Author: Blayne Dennis 
#include <stddef.h>

namespace hce {

/// low-level interface for implementing cleanup handlers
struct cleanup {
    struct data {
        void* install; // pointer passed to install()
        void* self; // `this` pointer of implementation
    };

    /// cleanup operation 
    using operation = void (*)(data&);
    using key = void*;

    cleanup();
    virtual ~cleanup();
    virtual void* cleanup_alloc(size_t) = 0; 
    virtual void cleanup_dealloc(void*) = 0; 

    /**
     @brief install a cleanup operation 

     Cleanup handlers are installed as a list. Installed handlers are 
     executed FILO (first in, last out).

     The first installed handler uses an embedded node (no allocation).
     Subsequent handlers are allocated via cleanup_alloc().

     @param op a cleanup operation function pointer 
     @param arg some arbitrary data to be passed to the operation
     @return the key to uninstall the operation
     */
    key install(operation op, void* arg);

    /**
     @brief uninstall an installed operation 
     @param k the install key
     */
    void uninstall(key k);

    /**
     @brief execute any installed callback operations

     Cleanup often needs to happen at a topmost destructor while all members are 
     valid, so it must be explicitly called.
     */
    void clean();

private:
    struct node {
        node* next = nullptr;
        operation op = nullptr;
        void* install = nullptr;
    };

    node embedded_;          // first node lives here (never directly allocated)
    node* list_ = nullptr;   // head of the chain (most recently installed)
};

}
