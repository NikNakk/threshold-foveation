// Copyright 2026 Nick Kennedy. SPDX-License-Identifier: MIT
// Level 6: a process profile published in one process is found by another.
#include "threshold_foveation.h"
#include <assert.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

static struct tf_image_profile make_profile(uint64_t revision) {
    struct tf_image_profile p = {sizeof(p), 4, 2, 0, revision};
    for (uint32_t v = 0; v < 2; v++) {
        p.views[v].x = (int32_t)(v * 128);
        p.views[v].width = 128;
        p.views[v].height = 96;
        for (uint32_t i = 0; i < 4; i++) p.views[v].horizontal[i] = p.views[v].vertical[i] = i == 1 || i == 2 ? 1.f : .5f;
    }
    return p;
}

// The publisher: a profile, then on request none, then exit, each step acknowledged.
static int child(int in, int out) {
    struct tf_image_profile p = make_profile(42), own = {sizeof(own)};
    char c;
    assert(!tf_set_process_profile(&p));
    // Its own profile, not the shared copy of it.
    assert(tf_copy_process_profile(&own) == 0 && own.revision == 42);
    assert(write(out, "1", 1) == 1 && read(in, &c, 1) == 1);
    assert(!tf_set_process_profile(NULL));
    assert(tf_copy_process_profile(&own) == 1); // never its own shared copy
    assert(!tf_set_process_profile(&p));
    assert(write(out, "2", 1) == 1 && read(in, &c, 1) == 1);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 4 && !strcmp(argv[1], "child")) return child(atoi(argv[2]), atoi(argv[3]));
    assert(tf_api_level() >= 6);
    setenv("TF_PROCESS_PROFILE_SHARE", "threshold-foveation-test", 1);
    struct tf_image_profile out = {sizeof(out)};
    int to_child[2], from_child[2];
    assert(!pipe(to_child) && !pipe(from_child));
    char in[16], outfd[16];
    snprintf(in, sizeof(in), "%d", to_child[0]);
    snprintf(outfd, sizeof(outfd), "%d", from_child[1]);
    char *args[] = {argv[0], "child", in, outfd, NULL};
    pid_t pid;
    assert(!posix_spawn(&pid, argv[0], NULL, NULL, args, environ));
    char c;
    assert(read(from_child[0], &c, 1) == 1 && c == '1');
    assert(tf_copy_process_profile(&out) == 0);
    assert(out.struct_size == sizeof(out) && out.revision == 42 && out.view_count == 2 && out.views[1].x == 128 &&
           out.views[1].horizontal[0] == .5f);
    // A profile of this process's own wins over the shared one.
    struct tf_image_profile mine = make_profile(7);
    assert(!tf_set_process_profile(&mine));
    assert(tf_copy_process_profile(&out) == 0 && out.revision == 7);
    assert(!tf_set_process_profile(NULL));
    assert(write(to_child[1], "x", 1) == 1);
    assert(read(from_child[0], &c, 1) == 1 && c == '2');
    // Our clear above was published too, but the child published again after it.
    assert(tf_copy_process_profile(&out) == 0 && out.revision == 42);
    assert(write(to_child[1], "x", 1) == 1);
    int status;
    assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && !WEXITSTATUS(status));
    // An exited publisher's profile is ignored.
    assert(tf_copy_process_profile(&out) == 1);
    puts("PASS process profile shared between processes, own profile first, exited publisher ignored");
    return 0;
}
