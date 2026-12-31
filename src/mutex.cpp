#include "hce/mutex.hpp"

hce::detail::mutex::done::done() :
    hce::awaitable::lockable<
        hce::lockfree,
        hce::awt_interface<void>>(
            lf_,
            hce::awaitable::await::policy::defer,
            hce::awaitable::resume::policy::lock)
{
    this->set_on_destroy(*this);
}

// defaults are sufficient for on_ready (true) and on_resume (no-op)
