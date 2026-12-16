/*
 * test_threads — what threads share and what they don't:
 *   shared: globals, the heap, file descriptors, the PID;  private: stacks, registers, thread-local storage, the TID.
 * Then a thread built without pthreads: clone() with the same flags pthread_create uses, and a futex-based join.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <linux/futex.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "check.h"

#define T 4
static int shared_global;
static __thread int per_thread = 100;            /* each thread gets its own copy, initialised to 100 */
static pthread_barrier_t barrier;

struct info { int id; uintptr_t stack_addr; uintptr_t tls_addr; int tls_value; pid_t pid, tid; int *heap; };

static void *body(void *arg)
{
    struct info *in = arg;
    int local = in->id;                          /* lives on this thread's own stack */
    in->stack_addr = (uintptr_t)&local;
    per_thread += in->id;                        /* modifies this thread's copy only */
    in->tls_addr = (uintptr_t)&per_thread;
    in->tls_value = per_thread;
    in->pid = getpid();
    in->tid = gettid();
    __atomic_fetch_add(&shared_global, 1, __ATOMIC_SEQ_CST);
    in->heap[in->id] = in->id * 10;              /* the heap is shared */
    pthread_barrier_wait(&barrier);              /* keep all threads alive so /proc can count them */
    pthread_barrier_wait(&barrier);
    return (void *)(intptr_t)(in->id * 2);
}

static int count_tasks(void)
{
    DIR *d = opendir("/proc/self/task");
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d))) if (e->d_name[0] != '.') n++;
    closedir(d);
    return n;
}

/* ---- a thread from scratch ---- */
static atomic_int clone_counter;
static pid_t child_tid = 1;                      /* the kernel clears this and futex-wakes us when the thread exits */

static int clone_body(void *arg)
{
    /* this thread has no pthread structures: touch nothing but plain memory (no errno, no stdio, no TLS) */
    for (int i = 0; i < 1000; i++) atomic_fetch_add(&clone_counter, *(int *)arg);
    return 0;
}

int main(void)
{
    pthread_t th[T];
    struct info in[T];
    int *heap = calloc(T, sizeof *heap);
    pthread_barrier_init(&barrier, NULL, T + 1);
    for (int i = 0; i < T; i++) {
        in[i] = (struct info){ .id = i + 1, .heap = heap };
        pthread_create(&th[i], NULL, body, &in[i]);
    }
    pthread_barrier_wait(&barrier);
    CHECK_EQ_INT(count_tasks(), T + 1);          /* each thread is a task in /proc/<pid>/task */
    pthread_barrier_wait(&barrier);

    for (int i = 0; i < T; i++) {
        void *ret;
        pthread_join(th[i], &ret);
        CHECK_EQ_INT((intptr_t)ret, in[i].id * 2);
    }
    CHECK_EQ_INT(shared_global, T);
    CHECK_EQ_INT(per_thread, 100);               /* main's TLS copy untouched */
    for (int i = 0; i < T; i++) {
        CHECK_EQ_INT(in[i].pid, getpid());       /* one process ... */
        CHECK(in[i].tid != getpid(), "thread %d has its own TID", i);   /* ... many tasks */
        CHECK_EQ_INT(in[i].tls_value, 100 + in[i].id);
        for (int j = 0; j < i; j++) {
            CHECK(in[i].stack_addr != in[j].stack_addr, "separate stacks");
            CHECK(in[i].tls_addr != in[j].tls_addr, "separate TLS");
            CHECK(in[i].tid != in[j].tid, "distinct TIDs");
        }
    }
    CHECK_EQ_INT(heap[1], 10);
    CHECK_EQ_INT(heap[3], 30);

    /* clone(): share memory, files, signal handlers; be in our thread group; clear+wake child_tid on exit */
    size_t stack_size = 64 * 1024;
    char *stack = mmap(NULL, stack_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
    int step = 3;
    int flags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD | CLONE_SYSVSEM |
                CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID;
    int tid = clone(clone_body, stack + stack_size, flags, &step, &child_tid, NULL, &child_tid);
    CHECK(tid > 0, "clone");
    /* "pthread_join" by hand: sleep on the futex until the kernel zeroes child_tid at thread exit */
    while (__atomic_load_n(&child_tid, __ATOMIC_ACQUIRE) != 0)
        syscall(SYS_futex, &child_tid, FUTEX_WAIT, tid, NULL, NULL, 0);
    CHECK_EQ_INT(atomic_load(&clone_counter), 3000);   /* it wrote into OUR memory: CLONE_VM */
    munmap(stack, stack_size);

    free(heap);
    return check_done();
}
