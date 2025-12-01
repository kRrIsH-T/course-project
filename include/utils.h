#ifndef UTILS_H
#define UTILS_H

#include <time.h>
#include <stddef.h>

/* String utilities */
char** split_string(const char *str, const char *delimiter, int *count);
void free_split_string(char **strings, int count);
char* trim_string(char *str);
int string_equals(const char *a, const char *b);

/* Name validation: a filename, folder name or checkpoint tag is a single
 * path component. Rejects anything that could escape the storage server's
 * data directory ("..", '/', '\\'), protocol delimiter characters ('|', ':')
 * and reserved suffixes (".meta", ".tmp") used internally. */
int is_valid_name_component(const char *name);

/* File utilities */
char* read_entire_file(const char *filename);
int write_file(const char *filename, const char *content);
int file_exists(const char *filename);
long get_file_size(const char *filename);

/* Sentence and word parsing */
typedef struct {
    char **words;
    int word_count;
} Sentence;

Sentence* parse_sentence(const char *text);
void free_sentence(Sentence *s);

char** split_into_sentences(const char *text, int *sentence_count);
void free_sentences(char **sentences, int count);

int count_words(const char *text);
int count_chars(const char *text);

/* Time utilities */
char* get_current_timestamp(char *buffer, size_t len);
time_t get_current_time(void);

/* Hash table with separate chaining (djb2 string hash).
 * Average O(1) put/get/remove; resizes at load factor 0.75.
 * NOT thread-safe: callers must hold their own lock. */
typedef struct HashMapEntry {
    char *key;
    void *value;
    struct HashMapEntry *next;
} HashMapEntry;

typedef struct {
    HashMapEntry **buckets;
    int bucket_count;
    int size;
} HashMap;

HashMap* hashmap_create(int initial_capacity);
void hashmap_put(HashMap *map, const char *key, void *value);
void* hashmap_get(HashMap *map, const char *key);
int hashmap_remove(HashMap *map, const char *key);
void hashmap_free(HashMap *map);

/* Bounded LRU cache: hash map for O(1) key lookup + doubly-linked list for
 * O(1) recency updates and eviction. Evicts the least recently used entry
 * when capacity is exceeded. NOT thread-safe: callers must hold their own
 * lock. value_free (may be NULL) is called on evicted/removed values. */
typedef struct LRUNode {
    char *key;
    void *value;
    struct LRUNode *prev;
    struct LRUNode *next;
} LRUNode;

typedef struct {
    HashMap *index;      /* key -> LRUNode* */
    LRUNode *head;       /* most recently used */
    LRUNode *tail;       /* least recently used */
    int capacity;
    int size;
    unsigned long hits;
    unsigned long misses;
    unsigned long evictions;
    void (*value_free)(void *value);
} LRUCache;

LRUCache* lru_create(int capacity, void (*value_free)(void *value));
void* lru_get(LRUCache *cache, const char *key);
void lru_put(LRUCache *cache, const char *key, void *value);
int lru_remove(LRUCache *cache, const char *key);
void lru_free(LRUCache *cache);

#endif /* UTILS_H */
