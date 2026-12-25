#include "hce/mutex.hpp"

hce::detail::mutex::done::done() :
    hce::awaitable::lockable<
        hce::lockfree,
        hce::awt_interface<void>>(
            lf_,
            hce::awaitable::await::policy::defer,
            hce::awaitable::resume::policy::lock)
{ }

bool hce::detail::mutex::done::on_ready() { return true; }
void hce::detail::mutex::done::on_resume(void* m) { }
