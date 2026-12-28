#ifdef __EMSCRIPTEN__
#include <pthread.h>
extern "C" int pthread_getname_np(pthread_t, char*, size_t) { return 0; }
extern "C" int pthread_setname_np(pthread_t, const char*) { return 0; }
#endif
