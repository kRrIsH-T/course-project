/*
 * utils.c - Utility functions
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include "utils.h"

/* String utilities */
char** split_string(const char *str, const char *delimiter, int *count) {
    if (!str || !delimiter || !count) return NULL;
    
    char *str_copy = (char *)malloc(strlen(str) + 1);
    strcpy(str_copy, str);
    
    int capacity = 10;
    char **result = (char **)malloc(capacity * sizeof(char *));
    *count = 0;
    
    char *token = strtok(str_copy, delimiter);
    while (token) {
        if (*count >= capacity) {
            capacity *= 2;
            result = (char **)realloc(result, capacity * sizeof(char *));
        }
        result[*count] = (char *)malloc(strlen(token) + 1);
        strcpy(result[*count], token);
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
    
    while (isspace(*str)) str++;
    
    char *end = str + strlen(str) - 1;
    while (end > str && isspace(*end)) end--;
    *(end + 1) = '\0';
    
    return str;
}

int string_equals(const char *a, const char *b) {
    if (!a || !b) return 0;
    return strcmp(a, b) == 0;
}

/* File utilities */
char* read_entire_file(const char *filename) {
    FILE *f = fopen(filename, "r");
    if (!f) return NULL;
    
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    
    char *content = (char *)malloc(size + 1);
    fread(content, 1, size, f);
    content[size] = '\0';
    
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
    
    char *text_copy = (char *)malloc(strlen(text) + 1);
    strcpy(text_copy, text);
    
    char *word = strtok(text_copy, " ");
    while (word) {
        if (s->word_count >= capacity) {
            capacity *= 2;
            s->words = (char **)realloc(s->words, capacity * sizeof(char *));
        }
        s->words[s->word_count] = (char *)malloc(strlen(word) + 1);
        strcpy(s->words[s->word_count], word);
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
    
    char *text_copy = (char *)malloc(strlen(text) + 1);
    strcpy(text_copy, text);
    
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
            strncpy(sentences[*sentence_count], sentence_start, len);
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
        sentences[*sentence_count] = (char *)malloc(strlen(sentence_start) + 1);
        strcpy(sentences[*sentence_count], sentence_start);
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

time_t get_current_time() {
    return time(NULL);
}

/* HashMap implementation */
HashMap* hashmap_create(int initial_capacity) {
    HashMap *map = (HashMap *)malloc(sizeof(HashMap));
    if (!map) return NULL;
    
    map->capacity = initial_capacity;
    map->size = 0;
    map->keys = (char **)malloc(initial_capacity * sizeof(char *));
    map->values = (void **)malloc(initial_capacity * sizeof(void *));
    
    if (!map->keys || !map->values) {
        free(map->keys);
        free(map->values);
        free(map);
        return NULL;
    }
    
    return map;
}

void hashmap_put(HashMap *map, const char *key, void *value) {
    if (!map || !key) return;
    
    /* Check if key already exists */
    for (int i = 0; i < map->size; i++) {
        if (strcmp(map->keys[i], key) == 0) {
            map->values[i] = value;
            return;
        }
    }
    
    /* Resize if needed */
    if (map->size >= map->capacity) {
        int new_capacity = map->capacity * 2;
        char **new_keys = (char **)realloc(map->keys, new_capacity * sizeof(char *));
        void **new_values = (void **)realloc(map->values, new_capacity * sizeof(void *));
        
        if (!new_keys || !new_values) {
            /* Realloc failed - cannot add new entry */
            free(new_keys);  /* Free if one succeeded but not the other */
            return;
        }
        
        map->keys = new_keys;
        map->values = new_values;
        map->capacity = new_capacity;
    }
    
    /* Add new entry */
    map->keys[map->size] = (char *)malloc(strlen(key) + 1);
    if (!map->keys[map->size]) {
        /* Malloc failed */
        return;
    }
    strcpy(map->keys[map->size], key);
    map->values[map->size] = value;
    map->size++;
}

void* hashmap_get(HashMap *map, const char *key) {
    if (!map || !key) return NULL;
    
    for (int i = 0; i < map->size; i++) {
        if (strcmp(map->keys[i], key) == 0) {
            return map->values[i];
        }
    }
    
    return NULL;
}

int hashmap_remove(HashMap *map, const char *key) {
    if (!map || !key) return -1;
    
    for (int i = 0; i < map->size; i++) {
        if (strcmp(map->keys[i], key) == 0) {
            free(map->keys[i]);
            for (int j = i; j < map->size - 1; j++) {
                map->keys[j] = map->keys[j + 1];
                map->values[j] = map->values[j + 1];
            }
            map->size--;
            return 0;
        }
    }
    
    return -1;
}

void hashmap_free(HashMap *map) {
    if (map) {
        for (int i = 0; i < map->size; i++) {
            if (map->keys[i]) free(map->keys[i]);
        }
        if (map->keys) free(map->keys);
        if (map->values) free(map->values);
        free(map);
    }
}
