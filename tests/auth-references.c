#define _POSIX_C_SOURCE 200809L
#include "auth_internal.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

enum { THREADS = 4, ITERATIONS = 100000 };

struct reference_race {
    pthread_mutex_t lock;
    pthread_cond_t ready;
    unsigned int pending;
    knurl_auth *policy;
    knurl_auth_json *store;
    int retain;
};

static void *update(void *data)
{
    struct reference_race *race = data;
    size_t i;

    assert(pthread_mutex_lock(&race->lock) == 0);
    if (--race->pending == 0)
        assert(pthread_cond_broadcast(&race->ready) == 0);
    while (race->pending != 0)
        assert(pthread_cond_wait(&race->ready, &race->lock) == 0);
    assert(pthread_mutex_unlock(&race->lock) == 0);

    if (race->retain) {
        for (i = 0; i < ITERATIONS; ++i) {
            knurl_auth_retain(race->policy);
            knurl_auth_json_retain(race->store);
        }
    } else {
        for (i = 0; i < ITERATIONS; ++i) {
            race->policy->close(race->policy);
            race->store->close(race->store);
        }
    }
    return NULL;
}

static void concurrent_updates(knurl_auth *policy, knurl_auth_json *store,
                               int retain)
{
    struct reference_race race;
    pthread_t threads[THREADS];
    size_t i;

    race.policy = policy;
    race.store = store;
    race.retain = retain;
    race.pending = THREADS;
    assert(pthread_mutex_init(&race.lock, NULL) == 0);
    assert(pthread_cond_init(&race.ready, NULL) == 0);
    for (i = 0; i < THREADS; ++i)
        assert(pthread_create(&threads[i], NULL, update, &race) == 0);
    for (i = 0; i < THREADS; ++i)
        assert(pthread_join(threads[i], NULL) == 0);
    assert(pthread_cond_destroy(&race.ready) == 0);
    assert(pthread_mutex_destroy(&race.lock) == 0);
}

int main(int argc, char **argv)
{
    static const char *const files[] = {"accounts.json", "key", "lock"};
    char directory[1024], path[1050];
    knurl_auth_config config;
    knurl_auth_json *store;
    knurl_auth *policy;
    size_t i;
    int length;

    assert(argc == 2);
    length = snprintf(directory, sizeof(directory), "%s/auth-references.XXXXXX",
                      argv[1]);
    assert(length > 0 && (size_t)length < sizeof(directory));
    assert(mkdtemp(directory) != NULL);
    assert(knurl_auth_json_init(directory, NULL) == KNURL_OK);
    assert(knurl_auth_json_open(directory, &store, NULL) == KNURL_OK);
    knurl_auth_config_init(&config);
    config.name = "references";
    config.json = store;
    assert(knurl_auth_new(&config, &policy, NULL) == KNURL_OK);

    /* The original policy and store references keep both handles alive. */
    concurrent_updates(policy, store, 1);
    assert(policy->impl->references == 1 + THREADS * ITERATIONS);
    assert(store->impl->references == 2 + THREADS * ITERATIONS);
    concurrent_updates(policy, store, 0);
    assert(policy->impl->references == 1);
    assert(store->impl->references == 2);
    policy->close(policy);
    assert(store->impl->references == 1);
    store->close(store);

    for (i = 0; i < sizeof(files) / sizeof(files[0]); ++i) {
        length = snprintf(path, sizeof(path), "%s/%s", directory, files[i]);
        assert(length > 0 && (size_t)length < sizeof(path));
        assert(unlink(path) == 0);
    }
    assert(rmdir(directory) == 0);
    return 0;
}
