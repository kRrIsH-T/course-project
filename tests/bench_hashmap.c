/*
 * bench_hashmap.c - Micro-benchmark for the file-lookup data structure.
 *
 * Compares the hash-map lookup (average O(1)) against the linear scan it
 * replaced (O(N)) at growing file counts. The linear scan is reproduced
 * here locally so the two can be measured side by side in one run.
 *
 * Build:  make bench
 * Run:    ./bench_hashmap
 */

#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "utils.h"

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1.0e6;
}

/* The old structure: parallel key array searched with strcmp (this is what
 * the project shipped before the fix). */
typedef struct {
    char **keys;
    int count;
} LinearMap;

static int linear_get(LinearMap *m, const char *key) {
    for (int i = 0; i < m->count; i++) {
        if (strcmp(m->keys[i], key) == 0) return i;
    }
    return -1;
}

int main(void) {
    const int sizes[] = {100, 1000, 10000};
    const int lookups = 100000;

    printf("%-8s | %-18s | %-18s | %-10s\n",
           "N", "linear scan (ms)", "hash map (ms)", "speedup");
    printf("---------+--------------------+--------------------+-----------\n");

    for (int s = 0; s < 3; s++) {
        int n = sizes[s];

        /* Build both structures with identical keys "file_0".."file_{n-1}" */
        LinearMap lin;
        lin.keys = malloc(n * sizeof(char *));
        lin.count = n;
        HashMap *hm = hashmap_create(16);

        char key[32];
        for (int i = 0; i < n; i++) {
            snprintf(key, sizeof(key), "file_%d", i);
            lin.keys[i] = strdup(key);
            hashmap_put(hm, key, (void *)(long)(i + 1));
        }

        /* Query a spread of keys (including the worst case for the linear
         * scan: the last element) `lookups` times each structure. */
        volatile long sink = 0;

        double t0 = now_ms();
        for (int i = 0; i < lookups; i++) {
            snprintf(key, sizeof(key), "file_%d", (i * 7919) % n);
            sink += linear_get(&lin, key);
        }
        double lin_ms = now_ms() - t0;

        t0 = now_ms();
        for (int i = 0; i < lookups; i++) {
            snprintf(key, sizeof(key), "file_%d", (i * 7919) % n);
            sink += (long)hashmap_get(hm, key);
        }
        double hm_ms = now_ms() - t0;

        printf("%-8d | %18.2f | %18.2f | %8.1fx\n",
               n, lin_ms, hm_ms, hm_ms > 0 ? lin_ms / hm_ms : 0.0);

        for (int i = 0; i < n; i++) free(lin.keys[i]);
        free(lin.keys);
        hashmap_free(hm);
        (void)sink;
    }

    printf("\n(%d lookups per structure at each N)\n", lookups);
    return 0;
}
