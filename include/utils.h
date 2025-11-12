#ifndef UTILS_H
#define UTILS_H

#include <time.h>

/* String utilities */
char** split_string(const char *str, const char *delimiter, int *count);
void free_split_string(char **strings, int count);
char* trim_string(char *str);
int string_equals(const char *a, const char *b);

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
time_t get_current_time();

/* Data structure utilities */
typedef struct {
    char **keys;
    void **values;
    int capacity;
    int size;
} HashMap;

HashMap* hashmap_create(int initial_capacity);
void hashmap_put(HashMap *map, const char *key, void *value);
void* hashmap_get(HashMap *map, const char *key);
int hashmap_remove(HashMap *map, const char *key);
void hashmap_free(HashMap *map);

#endif /* UTILS_H */
