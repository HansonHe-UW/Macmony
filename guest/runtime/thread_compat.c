#include <pthread.h>
#include <errno.h>
// OHOS omits cancellation-type selection. The off-screen worker is
// always deferred. Never claim we can deliver asynchronous cancellation.
int pthread_setcanceltype(int desired, int *previous) {
    if (previous) *previous=PTHREAD_CANCEL_DEFERRED;
    return desired==PTHREAD_CANCEL_DEFERRED ? 0 : ENOTSUP;
}
