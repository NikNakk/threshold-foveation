// Copyright 2026 Nick Kennedy. SPDX-License-Identifier: MIT
// API level 6: the process profile shared with other processes of one application.
//
// With TF_PROCESS_PROFILE_SHARE=<name> in the environment, a process that publishes its
// profile (tf_set_process_profile) also writes it into a small POSIX shared-memory
// object named for the user and <name>, and a process with no profile of its own reads
// the newest one from there (tf_copy_process_profile). This serves applications whose
// OpenXR session lives in another process than the renderer, such as a VR mod whose
// game renders the eyes and whose helper process submits them.
//
// One object holds one profile, guarded by a sequence counter: odd while a writer
// changes it. Readers retry on a change and never block writers. A profile is used only
// while the process that wrote it is alive and has published within the last two
// seconds, so a crashed or exited publisher is ignored without any cleanup.
#include "process_share.h"
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define TF_SHARE_MAGIC 0x53504654u // "TFPS"
#define TF_SHARE_LAYOUT 1u
#define TF_SHARE_MAX_AGE_NS 2000000000ull

struct tf_share_block {
    uint32_t magic;
    uint32_t layout;
    _Atomic uint32_t sequence;
    uint32_t present;
    int32_t pid;
    uint32_t reserved;
    uint64_t published_ns;
    struct tf_image_profile profile;
};

static pthread_mutex_t share_lock = PTHREAD_MUTEX_INITIALIZER;
static int share_state = -1; // -1 unknown, 0 off, 1 on
static char share_path[32];
static struct tf_share_block *writer_block;
static const struct tf_share_block *reader_block;
static uint64_t reader_next_try_ns;

static uint64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}

// Called with share_lock held. macOS limits shared-memory names to 31 bytes, so the
// object is named for the user and a hash of the share's name.
static int share_enabled_locked(void) {
    if (share_state >= 0) return share_state;
    share_state = 0;
    const char *name = getenv("TF_PROCESS_PROFILE_SHARE");
    if (!name || !*name || !strcmp(name, "0")) return 0;
    size_t length = strlen(name);
    if (length > 64) goto invalid;
    uint64_t hash = 1469598103934665603ull;
    for (size_t i = 0; i < length; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
              c == '_' || c == '-'))
            goto invalid;
        hash = (hash ^ (unsigned char)c) * 1099511628211ull;
    }
    snprintf(share_path, sizeof(share_path), "/tf.%x.%016llx", (unsigned)getuid(), (unsigned long long)hash);
    share_state = 1;
    // Once per copy of the library: which file, so a stale copy loaded instead is visible.
    Dl_info info;
    const char *file = dladdr((const void *)share_enabled_locked, &info) && info.dli_fname ? info.dli_fname : "?";
    fprintf(stderr, "threshold-foveation: process profile share \"%s\" (%s) in pid %d, %s\n", name, share_path,
            (int)getpid(), file);
    return 1;
invalid:
    fprintf(stderr, "threshold-foveation: TF_PROCESS_PROFILE_SHARE must be 1-64 of [A-Za-z0-9._-]; not shared\n");
    return 0;
}

// The object must be ours and large enough; another user's object of the same name is
// never trusted.
static int share_check(int fd) {
    struct stat st;
    return !fstat(fd, &st) && st.st_uid == getuid() && (size_t)st.st_size >= sizeof(struct tf_share_block);
}

static int writer_failed;

static struct tf_share_block *open_writer_locked(void) {
    if (writer_block || writer_failed) return writer_block;
    int fd = shm_open(share_path, O_RDWR | O_CREAT, 0600);
    if (fd < 0) {
        writer_failed = 1;
        fprintf(stderr, "threshold-foveation: cannot create the process profile share %s: %s\n", share_path,
                strerror(errno));
        return NULL;
    }
    struct stat st;
    if (!fstat(fd, &st) && st.st_size == 0 && ftruncate(fd, sizeof(struct tf_share_block))) {
        close(fd);
        return NULL;
    }
    void *bytes = MAP_FAILED;
    if (share_check(fd))
        bytes = mmap(NULL, sizeof(struct tf_share_block), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (bytes == MAP_FAILED) {
        writer_failed = 1;
        fprintf(stderr, "threshold-foveation: cannot map the process profile share %s for writing\n", share_path);
        return NULL;
    }
    writer_block = bytes;
    fprintf(stderr, "threshold-foveation: publishing the process profile to %s from pid %d\n", share_path,
            (int)getpid());
    return writer_block;
}

void tf_share_publish(const struct tf_image_profile *profile) {
    pthread_mutex_lock(&share_lock);
    struct tf_share_block *block = share_enabled_locked() ? open_writer_locked() : NULL;
    if (!block) {
        pthread_mutex_unlock(&share_lock);
        return;
    }
    // Take the counter to odd. Another process may be writing; a writer that died
    // mid-write leaves it odd, so after a while take it over from odd to odd.
    uint32_t sequence = atomic_load_explicit(&block->sequence, memory_order_relaxed);
    for (int tries = 0;; tries++) {
        if ((sequence & 1u) && tries < 1000) {
            sched_yield();
            sequence = atomic_load_explicit(&block->sequence, memory_order_relaxed);
            continue;
        }
        uint32_t next = (sequence & 1u) ? sequence + 2u : sequence + 1u;
        if (atomic_compare_exchange_weak_explicit(&block->sequence, &sequence, next, memory_order_acquire,
                                                  memory_order_relaxed)) {
            sequence = next;
            break;
        }
    }
    atomic_thread_fence(memory_order_release);
    block->magic = TF_SHARE_MAGIC;
    block->layout = TF_SHARE_LAYOUT;
    block->pid = (int32_t)getpid();
    block->published_ns = now_ns();
    block->present = profile != NULL;
    if (profile) {
        block->profile = *profile;
        block->profile.struct_size = sizeof(block->profile);
    }
    atomic_store_explicit(&block->sequence, sequence + 1u, memory_order_release);
    pthread_mutex_unlock(&share_lock);
}

static const struct tf_share_block *open_reader_locked(void) {
    if (reader_block) return reader_block;
    // Until the publisher has created the object, look again at most twice a second.
    uint64_t now = now_ns();
    if (now < reader_next_try_ns) return NULL;
    reader_next_try_ns = now + 500000000ull;
    int fd = shm_open(share_path, O_RDONLY, 0);
    if (fd < 0) return NULL;
    void *bytes = MAP_FAILED;
    if (share_check(fd)) bytes = mmap(NULL, sizeof(struct tf_share_block), PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (bytes == MAP_FAILED) return NULL;
    reader_block = bytes;
    return reader_block;
}

int tf_share_copy(struct tf_image_profile *out) {
    pthread_mutex_lock(&share_lock);
    const struct tf_share_block *block = share_enabled_locked() ? open_reader_locked() : NULL;
    pthread_mutex_unlock(&share_lock);
    if (!block) return 1;
    struct tf_share_block copy;
    int consistent = 0;
    for (int tries = 0; tries < 16 && !consistent; tries++) {
        uint32_t before = atomic_load_explicit(&((struct tf_share_block *)block)->sequence, memory_order_acquire);
        if (before & 1u) {
            sched_yield();
            continue;
        }
        memcpy(&copy, (const void *)block, sizeof(copy));
        atomic_thread_fence(memory_order_acquire);
        consistent =
            atomic_load_explicit(&((struct tf_share_block *)block)->sequence, memory_order_relaxed) == before;
    }
    static int last_reason = -1;
    int reason = 0;
    uint64_t now = now_ns();
    if (!consistent) reason = 1;
    else if (copy.magic != TF_SHARE_MAGIC || copy.layout != TF_SHARE_LAYOUT) reason = 2;
    else if (!copy.present) reason = 3;
    else if (copy.pid <= 0 || copy.pid == (int32_t)getpid()) reason = 4;
    else if (copy.published_ns > now || now - copy.published_ns > TF_SHARE_MAX_AGE_NS) reason = 5;
    else if (kill(copy.pid, 0) && errno == ESRCH) reason = 6;
    static int lines;
    if (reason != last_reason && lines < 20) {
        ++lines;
        static const char *const why[] = {"using it", "changing", "unknown layout", "cleared", "own",
                                          "stale", "publisher exited"};
        fprintf(stderr, "threshold-foveation: shared process profile from pid %d in pid %d: %s\n", (int)copy.pid,
                (int)getpid(), why[reason]);
        last_reason = reason;
    }
    if (reason) return 1;
    // Validate as tf_set_process_profile does: views within their own bounds.
    uint32_t width = 0, height = 0;
    copy.profile.struct_size = sizeof(copy.profile);
    for (uint32_t v = 0; v < copy.profile.view_count && v < 2; v++) {
        const struct tf_image_profile_view *view = &copy.profile.views[v];
        if (view->x >= 0 && view->y >= 0) {
            if ((uint32_t)view->x + view->width > width) width = (uint32_t)view->x + view->width;
            if ((uint32_t)view->y + view->height > height) height = (uint32_t)view->y + view->height;
        }
    }
    if (tf_image_profile_valid(&copy.profile, width, height)) return 1;
    uint32_t size = out->struct_size;
    *out = copy.profile;
    out->struct_size = size;
    return 0;
}
