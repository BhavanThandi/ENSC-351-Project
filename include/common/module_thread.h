/*
 * module_thread.h - start/stop helper for a module's worker thread.
 *
 * Every module runs one loop in its own thread. This wraps the pthread
 * boilerplate so each module only writes its loop:
 *
 *     static module_thread_t s_thread;
 *
 *     static void *my_loop(void *arg)
 *     {
 *         while (module_thread_should_run(&s_thread)) {
 *             ...
 *         }
 *         return NULL;
 *     }
 *
 *     module_thread_start(&s_thread, "my_module", my_loop, NULL, 0);
 *     ...
 *     module_thread_stop(&s_thread);   // asks the loop to exit, then joins it
 */
#ifndef COMMON_MODULE_THREAD_H
#define COMMON_MODULE_THREAD_H

#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>

typedef struct {
    pthread_t thread;
    atomic_bool running;
    bool started;
    const char *name; /* for log messages */
} module_thread_t;

/*
 * Spawn fn(arg) in a new thread.
 * rt_priority: 0 for a normal thread, or 1..99 to request SCHED_FIFO real-time
 * scheduling at that priority. If real-time isn't allowed (not root, or on a
 * dev PC), a warning is printed and a normal thread is used instead.
 * Returns 0 on success, -1 on failure.
 */
int module_thread_start(module_thread_t *t, const char *name, void *(*fn)(void *), void *arg,
                        int rt_priority);

/* True until module_thread_stop() is called. Check it every loop iteration. */
bool module_thread_should_run(module_thread_t *t);

/* Ask the loop to exit and wait for it. Safe to call if the thread never started. */
void module_thread_stop(module_thread_t *t);

#endif /* COMMON_MODULE_THREAD_H */
