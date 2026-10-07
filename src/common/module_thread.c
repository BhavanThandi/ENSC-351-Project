#include "common/module_thread.h"

#include <sched.h>
#include <stdio.h>
#include <string.h>

static int create_rt_thread(pthread_t *thread, void *(*fn)(void *), void *arg, int rt_priority)
{
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
    struct sched_param param = { .sched_priority = rt_priority };
    pthread_attr_setschedparam(&attr, &param);

    int rc = pthread_create(thread, &attr, fn, arg);
    pthread_attr_destroy(&attr);
    return rc;
}

int module_thread_start(module_thread_t *t, const char *name, void *(*fn)(void *), void *arg,
                        int rt_priority)
{
    if (t->started) {
        return 0;
    }
    t->name = name;
    atomic_store(&t->running, true);

    int rc;
    if (rt_priority > 0) {
        rc = create_rt_thread(&t->thread, fn, arg, rt_priority);
        if (rc != 0) {
            fprintf(stderr, "[%s] can't use SCHED_FIFO (%s); run as root on the board. "
                            "Falling back to a normal thread.\n",
                    name, strerror(rc));
            rc = pthread_create(&t->thread, NULL, fn, arg);
        }
    } else {
        rc = pthread_create(&t->thread, NULL, fn, arg);
    }

    if (rc != 0) {
        fprintf(stderr, "[%s] pthread_create failed: %s\n", name, strerror(rc));
        atomic_store(&t->running, false);
        return -1;
    }
    t->started = true;
    return 0;
}

bool module_thread_should_run(module_thread_t *t)
{
    return atomic_load(&t->running);
}

void module_thread_stop(module_thread_t *t)
{
    if (!t->started) {
        return;
    }
    atomic_store(&t->running, false);
    pthread_join(t->thread, NULL);
    t->started = false;
}
