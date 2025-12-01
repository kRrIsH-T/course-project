/*
 * utils.c - Utility functions
 */

#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include "utils.h"

/* String utilities */
char** split_string(const char *str, const char *delimiter, int *count) {
    if (!str || !delimiter || !count) return NULL;

    char *str_copy = strdup(str);
    if (!str_copy) return NULL;

    int capacity = 10;
    char **result = (char **)malloc(capacity * sizeof(char *));
    *count = 0;

    char *token = strtok(str_copy, delimiter);
    while (token) {
        if (*count >= capacity) {
            capacity *= 2;
            result = (char **)realloc(result, capacity * sizeof(char *));
        }
        result[*count] = strdup(token);
        (*count)++;
        token = strtok(NULL, delimiter);
    }

    free(str_copy);
    return result;
}

void free_split_string(char **strings, int count) {
    if (strings) {
        for (int i = 0; i < count; i++) {
            if (strings[i]) free(strings[i]);
        }
        free(strings);
    }
}

char* trim_string(char *str) {
    if (!str) return str;

    while (isspace((unsigned char)*str)) str++;

    if (*str == '\0') return str;

    char *end = str + strlen(str) - 1;
    while (end > str && isspace((unsigned char)*end)) end--;
    *(end + 1) = '\0';

    return str;
}

int string_equals(const char *a, const char *b) {
    if (!a || !b) return 0;
    return strcmp(a, b) == 0;
}

/* Validate that a name is a single, safe path component. */
int is_valid_name_component(const char *name) {
    if (!name || name[0] == '\0') return 0;

    size_t len = strlen(name);
    if (len > 255) return 0;

    /* Reject relative path components outright */
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) return 0;

    /* Reject hidden names (protects internal .checkpoints directory) */
    if (name[0] == '.') return 0;

    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)name[i];
        /* Printable ASCII only - excludes NUL, control chars, and bytes
         * that could smuggle path separators past later parsing */
        if (c < 33 || c > 126) return 0;
        /* Path separators would escape the data directory */
        if (c == '/' || c == '\\') return 0;
        /* Protocol / lock-key delimiters */
        if (c == '|' || c == ':') return 0;
    }

    /* ".." anywhere inside is fine ("a..b") since '/' is banned, but
     * reserved suffixes would collide with internal bookkeeping files */
    if (len > 5 && strcmp(name + len - 5, ".meta") == 0) return 0;
    if (len > 4 && strcmp(name + len - 4, ".tmp") == 0) return 0;

    return 1;
}

/* File utilities */
char* read_entire_file(const char *filename) {
    FILE *f = fopen(filename, "r");
    if (!f) return NULL;

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (size < 0) {
        fclose(f);
        return NULL;
    }

    char *content = (char *)malloc((size_t)size + 1);
    if (!content) {
        fclose(f);
        return NULL;
    }
    size_t read_bytes = fread(content, 1, (size_t)size, f);
    content[read_bytes] = '\0';

    fclose(f);
    return content;
}

int write_file(const char *filename, const char *content) {
    FILE *f = fopen(filename, "w");
    if (!f) return -1;

    fputs(content, f);
    fclose(f);
    return 0;
}

int file_exists(const char *filename) {
    FILE *f = fopen(filename, "r");
    if (f) {
        fclose(f);
        return 1;
    }
    return 0;
}

long get_file_size(const char *filename) {
    FILE *f = fopen(filename, "r");
    if (!f) return -1;

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fclose(f);

    return size;
}

/* Sentence and word parsing */
Sentence* parse_sentence(const char *text) {
    if (!text) return NULL;

    Sentence *s = (Sentence *)malloc(sizeof(Sentence));
    int capacity = 10;
    s->words = (char **)malloc(capacity * sizeof(char *));
    s->word_count = 0;

    char *text_copy = strdup(text);

    char *word = strtok(text_copy, " ");
    while (word) {
        if (s->word_count >= capacity) {
            capacity *= 2;
            s->words = (char **)realloc(s->words, capacity * sizeof(char *));
        }
        s->words[s->word_count] = strdup(word);
        s->word_count++;
        word = strtok(NULL, " ");
    }

    free(text_copy);
    return s;
}

void free_sentence(Sentence *s) {
    if (s) {
        for (int i = 0; i < s->word_count; i++) {
            if (s->words[i]) free(s->words[i]);
        }
        if (s->words) free(s->words);
        free(s);
    }
}

char** split_into_sentences(const char *text, int *sentence_count) {
    if (!text || !sentence_count) return NULL;

    char *text_copy = strdup(text);

    int capacity = 10;
    char **sentences = (char **)malloc(capacity * sizeof(char *));
    *sentence_count = 0;

    char *current = text_copy;
    char *sentence_start = current;

    while (*current) {
        if (*current == '.' || *current == '!' || *current == '?') {
            if (*sentence_count >= capacity) {
                capacity *= 2;
                sentences = (char **)realloc(sentences, capacity * sizeof(char *));
            }

            int len = current - sentence_start + 1;
            sentences[*sentence_count] = (char *)malloc(len + 1);
            memcpy(sentences[*sentence_count], sentence_start, len);
            sentences[*sentence_count][len] = '\0';
            (*sentence_count)++;

            sentence_start = current + 1;
            if (*sentence_start == ' ') sentence_start++;
        }
        current++;
    }

    /* Handle any remaining text */
    if (sentence_start < current && *sentence_start) {
        if (*sentence_count >= capacity) {
            capacity *= 2;
            sentences = (char **)realloc(sentences, capacity * sizeof(char *));
        }
        sentences[*sentence_count] = strdup(sentence_start);
        (*sentence_count)++;
    }

    free(text_copy);
    return sentences;
}

void free_sentences(char **sentences, int count) {
    if (sentences) {
        for (int i = 0; i < count; i++) {
            if (sentences[i]) free(sentences[i]);
        }
        free(sentences);
    }
}

int count_words(const char *text) {
    if (!text) return 0;

    int count = 0;
    int in_word = 0;

    while (*text) {
        if (*text == ' ' || *text == '\t' || *text == '\n') {
            in_word = 0;
        } else if (!in_word) {
            count++;
            in_word = 1;
        }
        text++;
    }

    return count;
}

int count_chars(const char *text) {
    if (!text) return 0;
    return strlen(text);
}

/* Time utilities */
char* get_current_timestamp(char *buffer, size_t len) {
    time_t now = time(NULL);
    struct tm *timeinfo = localtime(&now);
    strftime(buffer, len, "%Y-%m-%d %H:%M:%S", timeinfo);
    return buffer;
}

time_t get_current_time(void) {
    return time(NULL);
}

/* ============================================================
 * HashMap: separate-chaining hash table.
 *
 * - Hash function: djb2 (Bernstein), a well-known string hash with good
 *   distribution for short ASCII keys and trivially cheap to compute.
 * - Collisions: separate chaining via singly-linked entry lists per bucket.
 * - Resize: when size > 0.75 * bucket_count, bucket count doubles and all
 *   entries are rehashed, keeping expected chain length O(1).
 * ============================================================ */

#define HASHMAP_MIN_BUCKETS 16
#define HASHMAP_MAX_LOAD_NUM 3   /* resize when size > buckets * 3/4 */
#define HASHMAP_MAX_LOAD_DEN 4

static unsigned long djb2_hash(const char *key) {
    unsigned long hash = 5381;
    unsigned char c;
    while ((c = (unsigned char)*key++) != 0) {
        hash = ((hash << 5) + hash) + c; /* hash * 33 + c */
    }
    return hash;
}

HashMap* hashmap_create(int initial_capacity) {
    HashMap *map = (HashMap *)malloc(sizeof(HashMap));
    if (!map) return NULL;

    int buckets = HASHMAP_MIN_BUCKETS;
    while (buckets < initial_capacity) buckets *= 2;

    map->bucket_count = buckets;
    map->size = 0;
    map->buckets = (HashMapEntry **)calloc(buckets, sizeof(HashMapEntry *));
    if (!map->buckets) {
        free(map);
        return NULL;
    }

    return map;
}

static void hashmap_resize(HashMap *map) {
    int new_count = map->bucket_count * 2;
    HashMapEntry **new_buckets = (HashMapEntry **)calloc(new_count, sizeof(HashMapEntry *));
    if (!new_buckets) return; /* keep the old table; chains just get longer */

    for (int i = 0; i < map->bucket_count; i++) {
        HashMapEntry *entry = map->buckets[i];
        while (entry) {
            HashMapEntry *next = entry->next;
            unsigned long idx = djb2_hash(entry->key) & (unsigned long)(new_count - 1);
            entry->next = new_buckets[idx];
            new_buckets[idx] = entry;
            entry = next;
        }
    }

    free(map->buckets);
    map->buckets = new_buckets;
    map->bucket_count = new_count;
}

void hashmap_put(HashMap *map, const char *key, void *value) {
    if (!map || !key) return;

    unsigned long idx = djb2_hash(key) & (unsigned long)(map->bucket_count - 1);

    /* Update in place if key already exists */
    for (HashMapEntry *entry = map->buckets[idx]; entry; entry = entry->next) {
        if (strcmp(entry->key, key) == 0) {
            entry->value = value;
            return;
        }
    }

    HashMapEntry *entry = (HashMapEntry *)malloc(sizeof(HashMapEntry));
    if (!entry) return;
    entry->key = strdup(key);
    if (!entry->key) {
        free(entry);
        return;
    }
    entry->value = value;
    entry->next = map->buckets[idx];
    map->buckets[idx] = entry;
    map->size++;

    if (map->size * HASHMAP_MAX_LOAD_DEN > map->bucket_count * HASHMAP_MAX_LOAD_NUM) {
        hashmap_resize(map);
    }
}

void* hashmap_get(HashMap *map, const char *key) {
    if (!map || !key) return NULL;

    unsigned long idx = djb2_hash(key) & (unsigned long)(map->bucket_count - 1);
    for (HashMapEntry *entry = map->buckets[idx]; entry; entry = entry->next) {
        if (strcmp(entry->key, key) == 0) {
            return entry->value;
        }
    }

    return NULL;
}

int hashmap_remove(HashMap *map, const char *key) {
    if (!map || !key) return -1;

    unsigned long idx = djb2_hash(key) & (unsigned long)(map->bucket_count - 1);
    HashMapEntry **link = &map->buckets[idx];
    while (*link) {
        HashMapEntry *entry = *link;
        if (strcmp(entry->key, key) == 0) {
            *link = entry->next;
            free(entry->key);
            free(entry);
            map->size--;
            return 0;
        }
        link = &entry->next;
    }

    return -1;
}

void hashmap_free(HashMap *map) {
    if (map) {
        for (int i = 0; i < map->bucket_count; i++) {
            HashMapEntry *entry = map->buckets[i];
            while (entry) {
                HashMapEntry *next = entry->next;
                free(entry->key);
                free(entry);
                entry = next;
            }
        }
        free(map->buckets);
        free(map);
    }
}

/* ============================================================
 * LRU cache: HashMap (key -> node) + doubly-linked list ordered by
 * recency. get/put/remove are all O(1); when full, put evicts the tail
 * (least recently used) entry.
 * ============================================================ */

static void lru_detach(LRUCache *cache, LRUNode *node) {
    if (node->prev) node->prev->next = node->next;
    else cache->head = node->next;
    if (node->next) node->next->prev = node->prev;
    else cache->tail = node->prev;
    node->prev = node->next = NULL;
}

static void lru_push_front(LRUCache *cache, LRUNode *node) {
    node->prev = NULL;
    node->next = cache->head;
    if (cache->head) cache->head->prev = node;
    cache->head = node;
    if (!cache->tail) cache->tail = node;
}

LRUCache* lru_create(int capacity, void (*value_free)(void *value)) {
    if (capacity <= 0) return NULL;

    LRUCache *cache = (LRUCache *)malloc(sizeof(LRUCache));
    if (!cache) return NULL;

    cache->index = hashmap_create(capacity * 2);
    if (!cache->index) {
        free(cache);
        return NULL;
    }
    cache->head = cache->tail = NULL;
    cache->capacity = capacity;
    cache->size = 0;
    cache->hits = cache->misses = cache->evictions = 0;
    cache->value_free = value_free;
    return cache;
}

void* lru_get(LRUCache *cache, const char *key) {
    if (!cache || !key) return NULL;

    LRUNode *node = (LRUNode *)hashmap_get(cache->index, key);
    if (!node) {
        cache->misses++;
        return NULL;
    }

    cache->hits++;
    if (cache->head != node) {
        lru_detach(cache, node);
        lru_push_front(cache, node);
    }
    return node->value;
}

void lru_put(LRUCache *cache, const char *key, void *value) {
    if (!cache || !key) return;

    LRUNode *node = (LRUNode *)hashmap_get(cache->index, key);
    if (node) {
        /* Replace value, move to front */
        if (cache->value_free && node->value && node->value != value) {
            cache->value_free(node->value);
        }
        node->value = value;
        if (cache->head != node) {
            lru_detach(cache, node);
            lru_push_front(cache, node);
        }
        return;
    }

    /* Evict least recently used if at capacity */
    if (cache->size >= cache->capacity && cache->tail) {
        LRUNode *victim = cache->tail;
        lru_detach(cache, victim);
        hashmap_remove(cache->index, victim->key);
        if (cache->value_free && victim->value) cache->value_free(victim->value);
        free(victim->key);
        free(victim);
        cache->size--;
        cache->evictions++;
    }

    node = (LRUNode *)malloc(sizeof(LRUNode));
    if (!node) return;
    node->key = strdup(key);
    if (!node->key) {
        free(node);
        return;
    }
    node->value = value;
    node->prev = node->next = NULL;

    lru_push_front(cache, node);
    hashmap_put(cache->index, key, node);
    cache->size++;
}

int lru_remove(LRUCache *cache, const char *key) {
    if (!cache || !key) return -1;

    LRUNode *node = (LRUNode *)hashmap_get(cache->index, key);
    if (!node) return -1;

    lru_detach(cache, node);
    hashmap_remove(cache->index, key);
    if (cache->value_free && node->value) cache->value_free(node->value);
    free(node->key);
    free(node);
    cache->size--;
    return 0;
}

void lru_free(LRUCache *cache) {
    if (!cache) return;

    LRUNode *node = cache->head;
    while (node) {
        LRUNode *next = node->next;
        if (cache->value_free && node->value) cache->value_free(node->value);
        free(node->key);
        free(node);
        node = next;
    }
    hashmap_free(cache->index);
    free(cache);
}
