/* DLNA losing its network. dmr_mainscheduling calls dmrStopService on the UI thread, and its stopRenderer joins the
 * old receiver, which can outlast the watchdog: the Q2 restarted. Stock clears dmr_serverflag first, so it sends no
 * more notifications, then a worker does the join. The DLNA switch, Standby and power-off still stop it in place.
 * From Q2 Pod (e48e8242). */
#include "navigation.h"

int stock_dmr_poll_trampoline(void);
static struct {
    int pending, busy;
} dlna __attribute__((section(".scratch")));

void dlna_disconnect(void) { dlna.pending = 1; }

static void *dlna_stop(void *unused) {
    dmrStopService();
    __atomic_store_n(&dlna.busy, 0, __ATOMIC_RELEASE);
    return 0;
}

/* A new link can come before the old receiver has stopped: only stock's next poll after the join may start another.
 * A thread that didn't start leaves the stop pending. */
int ringnav_dmr_poll(void) {
    if (__atomic_load_n(&dlna.busy, __ATOMIC_ACQUIRE)) return 0;
    int action = dlna.pending ? 0 : stock_dmr_poll_trampoline();
    if (dlna.pending) {
        unsigned long tid;
        __atomic_store_n(&dlna.busy, 1, __ATOMIC_RELAXED);
        if (pthread_create(&tid, 0, dlna_stop, 0))
            __atomic_store_n(&dlna.busy, 0, __ATOMIC_RELAXED);
        else {
            dlna.pending = 0;
            pthread_detach(tid);
        }
    }
    return action;
}
