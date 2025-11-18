/*
 * storageserver.c - Storage Server implementation
 * Handles file storage, retrieval, and locking
 */

#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/stat.h>
#include <dirent.h>
#include <time.h>
#include <errno.h>
#include "storageserver.h"
#include "logging.h"
#include "network.h"
#include "protocol.h"
#include "utils.h"

/* Helper function to get metadata file path */
static void get_metadata_path(const char *data_dir, const char *filename, char *meta_path, size_t len) {
    snprintf(meta_path, len, "%s/%s.meta", data_dir, filename);
}

/* Helper function to get actual file path */
static void get_file_path(const char *data_dir, const char *filename, char *file_path, size_t len) {
    snprintf(file_path, len, "%s/%s", data_dir, filename);
}

/* Helper functions for sentence and word parsing */
static int parse_sentences(const char *content, char ***sentences_out) {
    if (!content || !sentences_out) return 0;
    
    int count = 0;
    int capacity = 10;
    char **sentences = (char **)malloc(capacity * sizeof(char *));
    
    const char *start = content;
    const char *p = content;
    
    while (*p) {
        /* Treat both newlines AND punctuation (.!?) as sentence boundaries */
        if (*p == '\n' || *p == '.' || *p == '!' || *p == '?') {
            /* Found sentence boundary */
            int len;
            if (*p == '\n') {
                /* Newline - don't include it in the sentence */
                len = p - start;
            } else {
                /* Punctuation - include it in the sentence */
                len = p - start + 1;
            }
            
            if (len > 0) {
                if (count >= capacity) {
                    capacity *= 2;
                    sentences = (char **)realloc(sentences, capacity * sizeof(char *));
                }
                sentences[count] = (char *)malloc(len + 1);
                strncpy(sentences[count], start, len);
                sentences[count][len] = '\0';
                count++;
            }
            start = p + 1;  /* Move past the delimiter */
            
            /* Skip whitespace after delimiter */
            if (*p != '\n') {
                while (*(start) == ' ' || *(start) == '\t') {
                    start++;
                }
            }
        }
        p++;
    }
    
    /* Add remaining text as last sentence if any */
    if (start < p && *start != '\0') {
        int len = p - start;
        if (count >= capacity) {
            sentences = (char **)realloc(sentences, (capacity + 1) * sizeof(char *));
        }
        sentences[count] = (char *)malloc(len + 1);
        strncpy(sentences[count], start, len);
        sentences[count][len] = '\0';
        count++;
    }
    
    *sentences_out = sentences;
    return count;
}

static int parse_words(const char *sentence, char ***words_out) {
    if (!sentence || !words_out) return 0;
    
    int count = 0;
    int capacity = 10;
    char **words = (char **)malloc(capacity * sizeof(char *));
    
    char *sentence_copy = strdup(sentence);
    char *token = strtok(sentence_copy, " \t\n\r");
    
    while (token) {
        if (count >= capacity) {
            capacity *= 2;
            words = (char **)realloc(words, capacity * sizeof(char *));
        }
        words[count++] = strdup(token);
        token = strtok(NULL, " \t\n\r");
    }
    
    free(sentence_copy);
    *words_out = words;
    return count;
}

static void reconstruct_sentence(char **words, int word_count, char *output, size_t output_len) {
    output[0] = '\0';
    int first = 1;  /* Track if this is the first non-empty word */
    for (int i = 0; i < word_count; i++) {
        /* Skip empty words (gaps in the array) */
        if (words[i] && strlen(words[i]) > 0) {
            if (!first) strncat(output, " ", output_len - strlen(output) - 1);
            strncat(output, words[i], output_len - strlen(output) - 1);
            first = 0;
        }
    }
}

static void reconstruct_content(char **sentences, int sentence_count, char *output, size_t output_len) {
    output[0] = '\0';
    int first = 1;  /* Track if this is the first non-empty sentence */
    for (int i = 0; i < sentence_count; i++) {
        /* Skip empty sentences */
        if (sentences[i] && strlen(sentences[i]) > 0) {
            if (!first) {
                strncat(output, " ", output_len - strlen(output) - 1);
            }
            strncat(output, sentences[i], output_len - strlen(output) - 1);
            first = 0;
        }
    }
}

static void free_sentence_array(char **sentences, int count) {
    if (!sentences) return;
    for (int i = 0; i < count; i++) {
        free(sentences[i]);
    }
    free(sentences);
}

static void free_word_array(char **words, int count) {
    if (!words) return;
    for (int i = 0; i < count; i++) {
        free(words[i]);
    }
    free(words);
}

/* Storage Server initialization */
StorageServerState* storageserver_init(const char *ss_id, const char *ip,
                                       uint16_t nm_port, uint16_t client_port,
                                       const char *data_dir) {
    StorageServerState *ss = (StorageServerState *)malloc(sizeof(StorageServerState));
    if (!ss) {
        LOG_ERROR("STORAGESERVER", "Memory allocation failed");
        return NULL;
    }
    
    strncpy(ss->ss_id, ss_id, sizeof(ss->ss_id) - 1);
    strncpy(ss->ip, ip, sizeof(ss->ip) - 1);
    ss->nm_port = nm_port;
    ss->client_port = client_port;
    strncpy(ss->data_dir, data_dir, sizeof(ss->data_dir) - 1);
    
    ss->nm_socket = -1;
    ss->server_socket = -1;
    
    /* Create data directory if it doesn't exist */
    mkdir(data_dir, 0755);
    
    /* Initialize file cache and locks */
    ss->file_cache = NULL;  /* TODO: Implement cache */
    ss->file_locks = hashmap_create(50);
    
    /* Initialize undo history */
    ss->undo_history = hashmap_create(50);
    
    LOG_INFO("STORAGESERVER", "Initialized Storage Server %s at %s:%d (data: %s)",
             ss_id, ip, client_port, data_dir);
    
    return ss;
}

void storageserver_cleanup(StorageServerState *ss) {
    if (ss) {
        if (ss->nm_socket >= 0) close(ss->nm_socket);
        if (ss->server_socket >= 0) close(ss->server_socket);
        if (ss->file_locks) hashmap_free(ss->file_locks);
        if (ss->undo_history) hashmap_free(ss->undo_history);
        free(ss);
    }
}

/* Helper function to save metadata to file */
static int save_metadata(const char *meta_path, const FileMetadata *metadata) {
    FILE *f = fopen(meta_path, "w");
    if (!f) {
        return -1;
    }
    
    fprintf(f, "filename=%s\n", metadata->filename);
    fprintf(f, "owner=%s\n", metadata->owner);
    fprintf(f, "created_time=%ld\n", metadata->created_time);
    fprintf(f, "last_modified=%ld\n", metadata->last_modified);
    fprintf(f, "last_accessed=%ld\n", metadata->last_accessed);
    fprintf(f, "file_size=%llu\n", metadata->file_size);
    fprintf(f, "word_count=%u\n", metadata->word_count);
    fprintf(f, "char_count=%u\n", metadata->char_count);
    
    fclose(f);
    return 0;
}

/* Helper function to load metadata from file */
static int load_metadata(const char *meta_path, FileMetadata *metadata) {
    FILE *f = fopen(meta_path, "r");
    if (!f) {
        return -1;
    }
    
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        char key[128], value[384];
        if (sscanf(line, "%127[^=]=%383[^\n]", key, value) == 2) {
            if (strcmp(key, "filename") == 0) {
                strncpy(metadata->filename, value, sizeof(metadata->filename) - 1);
            } else if (strcmp(key, "owner") == 0) {
                strncpy(metadata->owner, value, sizeof(metadata->owner) - 1);
            } else if (strcmp(key, "created_time") == 0) {
                metadata->created_time = atol(value);
            } else if (strcmp(key, "last_modified") == 0) {
                metadata->last_modified = atol(value);
            } else if (strcmp(key, "last_accessed") == 0) {
                metadata->last_accessed = atol(value);
            } else if (strcmp(key, "file_size") == 0) {
                metadata->file_size = atol(value);
            } else if (strcmp(key, "word_count") == 0) {
                metadata->word_count = atoi(value);
            } else if (strcmp(key, "char_count") == 0) {
                metadata->char_count = atoi(value);
            }
        }
    }
    
    fclose(f);
    return 0;
}

/* Helper function to scan directory for files */
static int scan_directory_for_files(const char *data_dir, char *file_list, size_t max_len) {
    DIR *dir = opendir(data_dir);
    if (!dir) {
        LOG_ERROR("STORAGESERVER", "Failed to open data directory: %s", data_dir);
        return -1;
    }
    
    struct dirent *entry;
    size_t offset = 0;
    int file_count = 0;
    
    while ((entry = readdir(dir)) != NULL) {
        /* Skip . and .. and .meta files */
        if (entry->d_name[0] == '.' || strstr(entry->d_name, ".meta")) {
            continue;
        }
        
        /* Add to file list */
        if (offset > 0 && offset < max_len - 1) {
            file_list[offset++] = ',';
        }
        
        size_t name_len = strlen(entry->d_name);
        if (offset + name_len < max_len - 1) {
            strcpy(file_list + offset, entry->d_name);
            offset += name_len;
            file_count++;
        }
    }
    
    file_list[offset] = '\0';
    closedir(dir);
    
    LOG_INFO("STORAGESERVER", "Found %d files in directory", file_count);
    return file_count;
}

/* Connection management */
int storageserver_connect_nameserver(StorageServerState *ss, const char *nm_ip, uint16_t nm_port) {
    LOG_INFO("STORAGESERVER", "Connecting to Name Server at %s:%d", nm_ip, nm_port);
    
    ss->nm_socket = create_client_socket(nm_ip, nm_port);
    if (ss->nm_socket < 0) {
        LOG_ERROR("STORAGESERVER", "Failed to connect to Name Server");
        return -1;
    }
    
    LOG_INFO("STORAGESERVER", "Successfully connected to Name Server");
    return 0;
}

int storageserver_register_with_nameserver(StorageServerState *ss) {
    LOG_INFO("STORAGESERVER", "Registering with Name Server");
    
    /* Scan directory for files */
    char file_list[4096] = {0};
    int file_count = scan_directory_for_files(ss->data_dir, file_list, sizeof(file_list));
    
    /* Prepare registration payload: "ss_id,client_port,file1,file2,..." */
    char payload[4096];
    snprintf(payload, sizeof(payload), "%s,%d,%s", ss->ss_id, ss->client_port, file_list);
    
    /* Create Message struct for send_msg() */
    Message msg;
    msg.header.msg_type = MSG_SS_REGISTER;  /* = 1 */
    msg.header.length = strlen(payload) + 1;
    msg.payload = (uint8_t *)payload;
    
    /* Send registration using send_msg() */
    if (send_msg(ss->nm_socket, &msg) < 0) {
        LOG_ERROR("STORAGESERVER", "Failed to send registration message");
        return -1;
    }
    
    LOG_INFO("STORAGESERVER", "Registration sent: %d files", file_count);
    
    /* Wait for acknowledgment */
    Message resp;
    int recv_ret = recv_msg(ss->nm_socket, &resp);
    if (recv_ret > 0) {
        if (resp.header.msg_type == MSG_ACK) {
            LOG_INFO("STORAGESERVER", "Registration acknowledged: %s", (char *)resp.payload);
            free(resp.payload);
            return 0;
        } else {
            LOG_ERROR("STORAGESERVER", "Unexpected response type: %d", resp.header.msg_type);
            free(resp.payload);
            return -1;
        }
    } else {
        LOG_ERROR("STORAGESERVER", "Failed to receive registration acknowledgment");
        return -1;
    }
}

/* Thread argument structure for client handler */
typedef struct {
    StorageServerState *ss;
    int client_socket;
} ClientHandlerArgs;

/* Thread function to handle individual client */
void* client_handler_thread(void *arg) {
    ClientHandlerArgs *args = (ClientHandlerArgs *)arg;
    StorageServerState *ss = args->ss;
    int client_socket = args->client_socket;
    free(args);
    
    LOG_INFO("STORAGESERVER", "Client handler thread started for socket %d", client_socket);
    
    /* Handle client requests in a loop until client disconnects */
    while (1) {
        int result = storageserver_handle_client_request(ss, client_socket);
        if (result < 0) {
            LOG_INFO("STORAGESERVER", "Client disconnected or error occurred");
            break;
        }
    }
    
    close_connection(client_socket);
    LOG_INFO("STORAGESERVER", "Client handler thread finished");
    return NULL;
}

/* Thread to accept client connections */
void* accept_clients_thread(void *arg) {
    StorageServerState *ss = (StorageServerState *)arg;
    
    LOG_INFO("STORAGESERVER", "Accept thread started");
    
    while (1) {
        struct sockaddr_in client_addr;
        int client_socket = accept_connection(ss->server_socket, &client_addr);
        
        if (client_socket < 0) {
            LOG_ERROR("STORAGESERVER", "Failed to accept client connection");
            continue;
        }
        
        char client_ip[16];
        get_ip_string(&client_addr, client_ip, sizeof(client_ip));
        uint16_t client_port = get_port(&client_addr);
        LOG_INFO("STORAGESERVER", "Accepted client connection from %s:%d", client_ip, client_port);
        
        /* Create thread to handle this client */
        ClientHandlerArgs *args = malloc(sizeof(ClientHandlerArgs));
        args->ss = ss;
        args->client_socket = client_socket;
        
        pthread_t client_thread;
        pthread_create(&client_thread, NULL, client_handler_thread, args);
        pthread_detach(client_thread);
    }
    
    return NULL;
}

/* Start client server */
int storageserver_start_client_server(StorageServerState *ss) {
    LOG_INFO("STORAGESERVER", "Starting client server on port %d", ss->client_port);
    
    /* Create server socket */
    ss->server_socket = create_server_socket(ss->ip, ss->client_port, 10);
    if (ss->server_socket < 0) {
        LOG_ERROR("STORAGESERVER", "Failed to create server socket");
        return -1;
    }
    
    LOG_INFO("STORAGESERVER", "Client server listening on %s:%d", ss->ip, ss->client_port);
    
    /* Create thread to accept clients */
    pthread_t accept_thread;
    pthread_create(&accept_thread, NULL, accept_clients_thread, ss);
    pthread_detach(accept_thread);
    
    return 0;
}

/* File operations */
int storageserver_create_file(StorageServerState *ss, const char *filename, const char *owner) {
    LOG_INFO("STORAGESERVER", "Creating file: %s (owner: %s)", filename, owner);
    
    char file_path[1024], meta_path[1024];
    get_file_path(ss->data_dir, filename, file_path, sizeof(file_path));
    get_metadata_path(ss->data_dir, filename, meta_path, sizeof(meta_path));
    
    /* Check if file already exists */
    if (file_exists(file_path)) {
        LOG_ERROR("STORAGESERVER", "File already exists: %s", filename);
        return -1;
    }
    
    /* Create empty file */
    FILE *f = fopen(file_path, "w");
    if (!f) {
        LOG_ERROR("STORAGESERVER", "Failed to create file: %s", filename);
        return -1;
    }
    fclose(f);
    
    /* Create metadata */
    FileMetadata metadata;
    memset(&metadata, 0, sizeof(metadata));
    strncpy(metadata.filename, filename, sizeof(metadata.filename) - 1);
    strncpy(metadata.owner, owner, sizeof(metadata.owner) - 1);
    metadata.created_time = time(NULL);
    metadata.last_modified = metadata.created_time;
    metadata.last_accessed = metadata.created_time;
    metadata.file_size = 0;
    metadata.word_count = 0;
    metadata.char_count = 0;
    
    if (save_metadata(meta_path, &metadata) < 0) {
        LOG_ERROR("STORAGESERVER", "Failed to save metadata for: %s", filename);
        unlink(file_path);  /* Remove the file if metadata save failed */
        return -1;
    }
    
    LOG_INFO("STORAGESERVER", "File created successfully: %s", filename);
    return 0;
}

int storageserver_delete_file(StorageServerState *ss, const char *filename) {
    LOG_INFO("STORAGESERVER", "Deleting file: %s", filename);
    
    char file_path[1024], meta_path[1024];
    get_file_path(ss->data_dir, filename, file_path, sizeof(file_path));
    get_metadata_path(ss->data_dir, filename, meta_path, sizeof(meta_path));
    
    /* Remove file */
    if (unlink(file_path) < 0) {
        LOG_ERROR("STORAGESERVER", "Failed to delete file: %s", filename);
        return -1;
    }
    
    /* Remove metadata */
    unlink(meta_path);
    
    /* Clean up undo history if exists */
    UndoEntry *undo = (UndoEntry *)hashmap_get(ss->undo_history, filename);
    if (undo) {
        LOG_INFO("STORAGESERVER", "Cleaning up undo history for deleted file: %s", filename);
        if (undo->previous_content) free(undo->previous_content);
        free(undo);
        hashmap_remove(ss->undo_history, filename);
    }
    
    /* Clean up any locks for this file */
    /* Note: In production, should iterate through all locks and remove those for this file */
    
    LOG_INFO("STORAGESERVER", "File deleted successfully: %s", filename);
    return 0;
}

int storageserver_read_file(StorageServerState *ss, const char *filename, char *content, size_t max_len) {
    LOG_INFO("STORAGESERVER", "Reading file: %s", filename);
    
    char file_path[1024], meta_path[1024];
    get_file_path(ss->data_dir, filename, file_path, sizeof(file_path));
    get_metadata_path(ss->data_dir, filename, meta_path, sizeof(meta_path));
    
    /* Read file content */
    char *file_content = read_entire_file(file_path);
    if (!file_content) {
        LOG_ERROR("STORAGESERVER", "Failed to read file: %s", filename);
        return -1;
    }
    
    /* Copy to output buffer */
    strncpy(content, file_content, max_len - 1);
    content[max_len - 1] = '\0';
    free(file_content);
    
    /* Update last accessed time in metadata */
    FileMetadata metadata;
    if (load_metadata(meta_path, &metadata) == 0) {
        metadata.last_accessed = time(NULL);
        save_metadata(meta_path, &metadata);
    }
    
    LOG_INFO("STORAGESERVER", "File read successfully: %s", filename);
    return 0;
}

int storageserver_write_file(StorageServerState *ss, const char *filename, const char *content) {
    LOG_INFO("STORAGESERVER", "Writing to file: %s", filename);
    
    char file_path[1024], meta_path[1024];
    get_file_path(ss->data_dir, filename, file_path, sizeof(file_path));
    get_metadata_path(ss->data_dir, filename, meta_path, sizeof(meta_path));
    
    /* Save current content for undo before writing */
    storageserver_save_undo_point(ss, filename, "system");
    
    /* Write content to file */
    if (write_file(file_path, content) < 0) {
        LOG_ERROR("STORAGESERVER", "Failed to write file: %s", filename);
        return -1;
    }
    
    /* Update metadata */
    FileMetadata metadata;
    if (load_metadata(meta_path, &metadata) == 0) {
        metadata.last_modified = time(NULL);
        metadata.last_accessed = metadata.last_modified;
        metadata.file_size = get_file_size(file_path);
        metadata.word_count = count_words(content);
        metadata.char_count = count_chars(content);
        save_metadata(meta_path, &metadata);
    }
    
    LOG_INFO("STORAGESERVER", "File written successfully: %s", filename);
    return 0;
}

/* Helper function to create lock key */
static void create_lock_key(const char *filename, int sentence_num, char *key, size_t key_len) {
    snprintf(key, key_len, "%s:%d", filename, sentence_num);
}

/* Sentence and word level operations */
int storageserver_lock_sentence(StorageServerState *ss, const char *filename,
                               int sentence_num, const char *username) {
    if (!ss || !filename || !username) {
        return -1;
    }
    
    LOG_INFO("STORAGESERVER", "Locking sentence %d in file %s by user %s",
             sentence_num, filename, username);
    
    /* Create lock key */
    char lock_key[768];
    create_lock_key(filename, sentence_num, lock_key, sizeof(lock_key));
    
    /* Check if already locked */
    FileLock *existing_lock = (FileLock *)hashmap_get(ss->file_locks, lock_key);
    if (existing_lock) {
        time_t current_time = time(NULL);
        double time_diff = difftime(current_time, existing_lock->lock_time);
        
        /* Check for stale lock (timeout: 300 seconds = 5 minutes) */
        if (time_diff > 300) {
            LOG_WARNING("STORAGESERVER", "Stale lock detected for %s:%d, removing",
                       filename, sentence_num);
            free(existing_lock);
            hashmap_remove(ss->file_locks, lock_key);
        } else {
            LOG_WARNING("STORAGESERVER", "Sentence %d in file %s already locked by %s",
                       sentence_num, filename, existing_lock->locked_by_user);
            return -1;
        }
    }
    
    /* Create new lock */
    FileLock *new_lock = (FileLock *)malloc(sizeof(FileLock));
    if (!new_lock) {
        LOG_ERROR("STORAGESERVER", "Failed to allocate memory for lock");
        return -1;
    }
    
    strncpy(new_lock->filename, filename, sizeof(new_lock->filename) - 1);
    new_lock->filename[sizeof(new_lock->filename) - 1] = '\0';
    new_lock->sentence_num = sentence_num;
    strncpy(new_lock->locked_by_user, username, sizeof(new_lock->locked_by_user) - 1);
    new_lock->locked_by_user[sizeof(new_lock->locked_by_user) - 1] = '\0';
    new_lock->lock_time = time(NULL);
    
    /* Store lock */
    hashmap_put(ss->file_locks, lock_key, new_lock);
    
    LOG_INFO("STORAGESERVER", "Sentence lock acquired: %s:%d by %s",
             filename, sentence_num, username);
    return 0;
}

int storageserver_unlock_sentence(StorageServerState *ss, const char *filename, int sentence_num) {
    if (!ss || !filename) {
        return -1;
    }
    
    LOG_INFO("STORAGESERVER", "Unlocking sentence %d in file %s", sentence_num, filename);
    
    /* Create lock key */
    char lock_key[768];
    create_lock_key(filename, sentence_num, lock_key, sizeof(lock_key));
    
    /* Get and remove lock */
    FileLock *lock = (FileLock *)hashmap_get(ss->file_locks, lock_key);
    if (!lock) {
        LOG_WARNING("STORAGESERVER", "No lock found for sentence %d in file %s",
                   sentence_num, filename);
        return -1;
    }
    
    free(lock);
    hashmap_remove(ss->file_locks, lock_key);
    
    LOG_INFO("STORAGESERVER", "Sentence lock released: %s:%d", filename, sentence_num);
    return 0;
}

int storageserver_update_sentence(StorageServerState *ss, const char *filename,
                                 int sentence_num, int word_index, const char *new_content) {
    if (!ss || !filename || !new_content) {
        return -1;
    }
    
    LOG_INFO("STORAGESERVER", "Updating word %d in sentence %d of file %s",
             word_index, sentence_num, filename);
    
    /* Verify lock exists */
    char lock_key[768];
    create_lock_key(filename, sentence_num, lock_key, sizeof(lock_key));
    
    FileLock *lock = (FileLock *)hashmap_get(ss->file_locks, lock_key);
    if (!lock) {
        LOG_ERROR("STORAGESERVER", "Sentence %d in file %s is not locked",
                 sentence_num, filename);
        return -1;
    }
    
    /* Read file content */
    char file_path[1024];
    get_file_path(ss->data_dir, filename, file_path, sizeof(file_path));
    
    char *content = read_entire_file(file_path);
    if (!content) {
        LOG_ERROR("STORAGESERVER", "Failed to read file: %s", filename);
        return -1;
    }
    
    /* Parse into sentences */
    char **sentences = NULL;
    int sentence_count = parse_sentences(content, &sentences);
    
    if (sentence_num < 0 || sentence_num >= sentence_count) {
        LOG_ERROR("STORAGESERVER", "Invalid sentence number: %d (total: %d)",
                 sentence_num, sentence_count);
        free(content);
        free_sentence_array(sentences, sentence_count);
        return -1;
    }
    
    /* Parse sentence into words */
    char **words = NULL;
    int word_count = parse_words(sentences[sentence_num], &words);
    
    if (word_index < 0 || word_index >= word_count) {
        LOG_ERROR("STORAGESERVER", "Invalid word index: %d (total: %d)",
                 word_index, word_count);
        free(content);
        free_sentence_array(sentences, sentence_count);
        free_word_array(words, word_count);
        return -1;
    }
    
    /* Replace word */
    free(words[word_index]);
    words[word_index] = strdup(new_content);
    
    /* Reconstruct sentence */
    char new_sentence[4096];
    reconstruct_sentence(words, word_count, new_sentence, sizeof(new_sentence));
    
    /* Replace in sentences array */
    free(sentences[sentence_num]);
    sentences[sentence_num] = strdup(new_sentence);
    
    /* Reconstruct full content */
    char new_full_content[MAX_FILE_SIZE];
    reconstruct_content(sentences, sentence_count, new_full_content, sizeof(new_full_content));
    
    /* Write back to file */
    int result = write_file(file_path, new_full_content);
    
    /* Cleanup */
    free(content);
    free_sentence_array(sentences, sentence_count);
    free_word_array(words, word_count);
    
    if (result < 0) {
        LOG_ERROR("STORAGESERVER", "Failed to write updated file: %s", filename);
        return -1;
    }
    
    LOG_INFO("STORAGESERVER", "Successfully updated word in file: %s", filename);
    return 0;
}

/* Enhanced word-level update with operation type (Phase 5.2) */
int storageserver_update_word(StorageServerState *ss, const char *filename,
                             int sentence_num, int word_index, const char *new_content,
                             WordOperation operation) {
    printf("[DEBUG] Entered storageserver_update_word\n");
    fflush(stdout);
    
    printf("[DEBUG] ss=%p, filename=%s, sentence_num=%d, word_index=%d, new_content=%s, operation=%d\n",
           (void*)ss, filename ? filename : "NULL", sentence_num, word_index, 
           new_content ? new_content : "NULL", operation);
    fflush(stdout);
    
    if (!ss || !filename) {
        printf("[DEBUG] NULL check failed\n");
        fflush(stdout);
        return -1;
    }
    
    printf("[DEBUG] About to log\n");
    fflush(stdout);
    
    LOG_INFO("STORAGESERVER", "Word operation %d on sentence %d, word %d of file %s",
             operation, sentence_num, word_index, filename);
    
    /* Verify lock exists */
    char lock_key[768];
    create_lock_key(filename, sentence_num, lock_key, sizeof(lock_key));
    
    FileLock *lock = (FileLock *)hashmap_get(ss->file_locks, lock_key);
    if (!lock) {
        LOG_ERROR("STORAGESERVER", "Sentence %d in file %s is not locked",
                 sentence_num, filename);
        return -1;
    }
    
    /* Read file content */
    char file_path[1024];
    get_file_path(ss->data_dir, filename, file_path, sizeof(file_path));
    
    char *content = read_entire_file(file_path);
    if (!content) {
        LOG_ERROR("STORAGESERVER", "Failed to read file: %s", filename);
        return -1;
    }
    
    /* Parse into sentences */
    char **sentences = NULL;
    int sentence_count = parse_sentences(content, &sentences);
    
    if (sentence_num < 0 || sentence_num >= sentence_count) {
        LOG_ERROR("STORAGESERVER", "Invalid sentence number: %d (total: %d)",
                 sentence_num, sentence_count);
        free(content);
        free_sentence_array(sentences, sentence_count);
        return -1;
    }
    
    /* Parse sentence into words */
    char **words = NULL;
    int word_count = parse_words(sentences[sentence_num], &words);
    
    /* Perform operation */
    char **new_words = NULL;
    int new_word_count = word_count;
    
    switch (operation) {
        case WORD_OP_REPLACE:
            if (word_index < 0 || word_index >= word_count) {
                LOG_ERROR("STORAGESERVER", "Invalid word index for REPLACE: %d", word_index);
                free(content);
                free_sentence_array(sentences, sentence_count);
                free_word_array(words, word_count);
                return -1;
            }
            /* Replace word */
            free(words[word_index]);
            words[word_index] = strdup(new_content);
            new_words = words;
            break;
            
        case WORD_OP_INSERT:
            if (word_index < 0 || word_index > word_count) {
                LOG_ERROR("STORAGESERVER", "Invalid word index for INSERT: %d", word_index);
                free(content);
                free_sentence_array(sentences, sentence_count);
                free_word_array(words, word_count);
                return -1;
            }
            /* Insert word */
            new_word_count = word_count + 1;
            new_words = (char **)malloc(new_word_count * sizeof(char *));
            for (int i = 0, j = 0; i < new_word_count; i++) {
                if (i == word_index) {
                    new_words[i] = strdup(new_content);
                } else {
                    new_words[i] = words[j++];
                }
            }
            free(words);  /* Free array but not strings (transferred to new_words) */
            break;
            
        case WORD_OP_DELETE:
            if (word_index < 0 || word_index >= word_count) {
                LOG_ERROR("STORAGESERVER", "Invalid word index for DELETE: %d", word_index);
                free(content);
                free_sentence_array(sentences, sentence_count);
                free_word_array(words, word_count);
                return -1;
            }
            /* Delete word */
            new_word_count = word_count - 1;
            new_words = (char **)malloc(new_word_count * sizeof(char *));
            for (int i = 0, j = 0; i < word_count; i++) {
                if (i == word_index) {
                    free(words[i]);
                } else {
                    new_words[j++] = words[i];
                }
            }
            free(words);  /* Free array but not strings (transferred to new_words) */
            break;
            
        default:
            LOG_ERROR("STORAGESERVER", "Unknown word operation: %d", operation);
            free(content);
            free_sentence_array(sentences, sentence_count);
            free_word_array(words, word_count);
            return -1;
    }
    
    /* Reconstruct sentence */
    char new_sentence[4096];
    reconstruct_sentence(new_words, new_word_count, new_sentence, sizeof(new_sentence));
    
    /* Replace in sentences array */
    free(sentences[sentence_num]);
    sentences[sentence_num] = strdup(new_sentence);
    
    /* Reconstruct full content */
    char new_full_content[MAX_FILE_SIZE];
    reconstruct_content(sentences, sentence_count, new_full_content, sizeof(new_full_content));
    
    /* Atomic write: write to temp file, then rename */
    char temp_path[1024];
    snprintf(temp_path, sizeof(temp_path), "%s.tmp", file_path);
    
    int result = write_file(temp_path, new_full_content);
    if (result == 0) {
        /* Atomic rename */
        if (rename(temp_path, file_path) != 0) {
            LOG_ERROR("STORAGESERVER", "Failed to rename temp file: %s", temp_path);
            unlink(temp_path);
            result = -1;
        }
    }
    
    /* Cleanup */
    free(content);
    free_sentence_array(sentences, sentence_count);
    free_word_array(new_words, new_word_count);
    
    if (result < 0) {
        LOG_ERROR("STORAGESERVER", "Failed to write updated file: %s", filename);
        return -1;
    }
    
    LOG_INFO("STORAGESERVER", "Successfully performed word operation on file: %s", filename);
    return 0;
}

/* Batch word updates for efficiency (Phase 5.2) */
int storageserver_batch_update_words(StorageServerState *ss, const char *filename,
                                    int sentence_num, const char **updates, int update_count) {
    if (!ss || !filename || !updates || update_count <= 0) {
        return -1;
    }
    
    LOG_INFO("STORAGESERVER", "Batch updating %d words in sentence %d of file %s",
             update_count, sentence_num, filename);
    
    /* Verify lock exists */
    char lock_key[768];
    create_lock_key(filename, sentence_num, lock_key, sizeof(lock_key));
    
    FileLock *lock = (FileLock *)hashmap_get(ss->file_locks, lock_key);
    if (!lock) {
        LOG_ERROR("STORAGESERVER", "Sentence %d in file %s is not locked",
                 sentence_num, filename);
        return -1;
    }
    
    /* Save undo point before modification (with user who locked the sentence) */
    storageserver_save_undo_point(ss, filename, lock->locked_by_user);
    
    /* Read file content */
    char file_path[1024];
    get_file_path(ss->data_dir, filename, file_path, sizeof(file_path));
    
    char *content = read_entire_file(file_path);
    if (!content) {
        LOG_ERROR("STORAGESERVER", "Failed to read file: %s", filename);
        return -1;
    }
    
    /* Parse into sentences */
    char **sentences = NULL;
    int sentence_count = parse_sentences(content, &sentences);
    
    /* If file is empty or sentence doesn't exist, create it */
    if (sentence_count == 0 || sentence_num >= sentence_count) {
        /* Need to create sentences up to sentence_num */
        int target_count = sentence_num + 1;
        sentences = (char **)realloc(sentences, target_count * sizeof(char *));
        
        for (int i = sentence_count; i < target_count; i++) {
            sentences[i] = strdup("");  /* Empty sentence */
        }
        sentence_count = target_count;
    }
    
    /* Parse sentence into words */
    char **words = NULL;
    int word_count = parse_words(sentences[sentence_num], &words);
    
    /* Note: If word_count is 0, words points to a valid but empty array.
     * No need to reallocate - just use it as is. */
    
    /* Apply all updates in order */
    /* Format: "INDEX OPERATION CONTENT" where OPERATION is R(replace), I(insert), D(delete) */
    for (int i = 0; i < update_count; i++) {
        int index;
        char op;
        char content_buf[512];
        
        /* Parse format: "index op content" (e.g., "0 R Hello") */
        if (sscanf(updates[i], "%d %c %511[^\n]", &index, &op, content_buf) != 3) {
            LOG_WARNING("STORAGESERVER", "Invalid update format: %s", updates[i]);
            continue;
        }
        
        if (op == 'R') {
            /* Replace - expand array if needed */
            if (index >= word_count) {
                /* Need to expand array */
                int new_count = index + 1;
                char **new_words = (char **)malloc(new_count * sizeof(char *));
                
                /* Copy existing words */
                for (int j = 0; j < word_count; j++) {
                    new_words[j] = words[j];
                }
                
                /* Fill gaps with empty strings */
                for (int j = word_count; j < index; j++) {
                    new_words[j] = strdup("");
                }
                
                /* Set the new word */
                new_words[index] = strdup(content_buf);
                
                if (words) free(words);
                words = new_words;
                word_count = new_count;
            } else {
                /* Replace existing word */
                free(words[index]);
                words[index] = strdup(content_buf);
            }
        } else if (op == 'I' && index >= 0 && index <= word_count) {
            /* Insert - expand array */
            char **new_words = (char **)malloc((word_count + 1) * sizeof(char *));
            for (int j = 0, k = 0; j < word_count + 1; j++) {
                if (j == index) {
                    new_words[j] = strdup(content_buf);
                } else {
                    new_words[j] = words[k++];
                }
            }
            free(words);
            words = new_words;
            word_count++;
        } else if (op == 'D' && index >= 0 && index < word_count) {
            /* Delete - shrink array */
            free(words[index]);
            for (int j = index; j < word_count - 1; j++) {
                words[j] = words[j + 1];
            }
            word_count--;
        }
    }
    
    /* Reconstruct sentence */
    char new_sentence[4096];
    reconstruct_sentence(words, word_count, new_sentence, sizeof(new_sentence));
    
    /* Replace in sentences array */
    free(sentences[sentence_num]);
    sentences[sentence_num] = strdup(new_sentence);
    
    /* Reconstruct full content - allocate on heap to avoid stack overflow */
    char *new_full_content = (char *)malloc(MAX_FILE_SIZE);
    if (!new_full_content) {
        LOG_ERROR("STORAGESERVER", "Failed to allocate memory for file content");
        free(content);
        free_sentence_array(sentences, sentence_count);
        free_word_array(words, word_count);
        return -1;
    }
    
    reconstruct_content(sentences, sentence_count, new_full_content, MAX_FILE_SIZE);
    
    /* IMPORTANT: Re-parse the content to handle punctuation-based sentence splits */
    /* This ensures that if a word like "AAD." was added, it creates a new sentence */
    free_sentence_array(sentences, sentence_count);
    char **reparsed_sentences = NULL;
    int reparsed_count = parse_sentences(new_full_content, &reparsed_sentences);
    
    /* Reconstruct again with properly split sentences */
    reconstruct_content(reparsed_sentences, reparsed_count, new_full_content, MAX_FILE_SIZE);
    
    /* Atomic write */
    char temp_path[1024];
    snprintf(temp_path, sizeof(temp_path), "%s.tmp", file_path);
    
    int result = write_file(temp_path, new_full_content);
    if (result == 0) {
        if (rename(temp_path, file_path) != 0) {
            LOG_ERROR("STORAGESERVER", "Failed to rename temp file");
            unlink(temp_path);
            result = -1;
        }
    }
    
    /* Update metadata after successful write */
    if (result == 0) {
        char meta_path[1024];
        get_metadata_path(ss->data_dir, filename, meta_path, sizeof(meta_path));
        
        FileMetadata metadata;
        if (load_metadata(meta_path, &metadata) == 0) {
            metadata.last_modified = time(NULL);
            metadata.last_accessed = metadata.last_modified;
            metadata.file_size = get_file_size(file_path);
            metadata.word_count = count_words(new_full_content);
            metadata.char_count = count_chars(new_full_content);
            save_metadata(meta_path, &metadata);
        }
    }
    
    /* Cleanup */
    free(content);
    free(new_full_content);  /* Free heap-allocated buffer */
    free_sentence_array(reparsed_sentences, reparsed_count);
    free_word_array(words, word_count);
    
    if (result < 0) {
        LOG_ERROR("STORAGESERVER", "Failed to write batch updates: %s", filename);
        return -1;
    }
    
    LOG_INFO("STORAGESERVER", "Successfully applied batch updates to file: %s", filename);
    return 0;
}

/* Undo operations */
int storageserver_undo_last_change(StorageServerState *ss, const char *filename) {
    if (!ss || !filename) {
        LOG_ERROR("STORAGESERVER", "Invalid parameters for undo");
        return -1;
    }
    
    LOG_INFO("STORAGESERVER", "Undoing last change to file: %s", filename);
    
    /* Get undo content from history */
    UndoEntry *undo = (UndoEntry *)hashmap_get(ss->undo_history, filename);
    if (!undo) {
        LOG_ERROR("STORAGESERVER", "No undo history available for file: %s", filename);
        return -1;
    }
    
    if (!undo->previous_content) {
        LOG_ERROR("STORAGESERVER", "Undo entry exists but no content stored for: %s", filename);
        return -1;
    }
    
    char file_path[1024];
    get_file_path(ss->data_dir, filename, file_path, sizeof(file_path));
    
    /* Verify file still exists */
    if (!file_exists(file_path)) {
        LOG_ERROR("STORAGESERVER", "Cannot undo: file no longer exists: %s", filename);
        /* Clean up undo history for deleted file */
        free(undo->previous_content);
        free(undo);
        hashmap_remove(ss->undo_history, filename);
        return -1;
    }
    
    LOG_INFO("STORAGESERVER", "Restoring file to previous state (modified by: %s, time: %ld)",
             undo->modified_by, undo->timestamp);
    
    /* Atomic restore: write to temp file first */
    char temp_path[1024];
    snprintf(temp_path, sizeof(temp_path), "%s.undo_tmp", file_path);
    
    if (write_file(temp_path, undo->previous_content) < 0) {
        LOG_ERROR("STORAGESERVER", "Failed to write temporary restore file: %s", filename);
        unlink(temp_path);
        return -1;
    }
    
    /* Atomic rename to replace current file */
    if (rename(temp_path, file_path) != 0) {
        LOG_ERROR("STORAGESERVER", "Failed to replace file with restored version: %s", filename);
        unlink(temp_path);
        return -1;
    }
    
    /* Update metadata */
    char meta_path[1024];
    get_metadata_path(ss->data_dir, filename, meta_path, sizeof(meta_path));
    FileMetadata metadata;
    if (load_metadata(meta_path, &metadata) == 0) {
        metadata.last_modified = time(NULL);
        metadata.last_accessed = metadata.last_modified;
        metadata.file_size = strlen(undo->previous_content);
        metadata.word_count = count_words(undo->previous_content);
        metadata.char_count = count_chars(undo->previous_content);
        
        if (save_metadata(meta_path, &metadata) < 0) {
            LOG_WARNING("STORAGESERVER", "Failed to update metadata after undo: %s", filename);
        }
    }
    
    /* Clear undo history after use (single-level undo as per spec) */
    free(undo->previous_content);
    free(undo);
    hashmap_remove(ss->undo_history, filename);
    
    LOG_INFO("STORAGESERVER", "File restored successfully: %s (undo history cleared)", filename);
    return 0;
}

int storageserver_save_undo_point(StorageServerState *ss, const char *filename, const char *username) {
    if (!ss || !filename) {
        LOG_ERROR("STORAGESERVER", "Invalid parameters for save_undo_point");
        return -1;
    }
    
    LOG_INFO("STORAGESERVER", "Saving undo point for file: %s (user: %s)", 
             filename, username ? username : "unknown");
    
    char file_path[1024];
    get_file_path(ss->data_dir, filename, file_path, sizeof(file_path));
    
    /* Read current content */
    char *current_content = read_entire_file(file_path);
    if (!current_content) {
        LOG_WARNING("STORAGESERVER", "Failed to read file for undo: %s", filename);
        return -1;
    }
    
    /* Create undo entry */
    UndoEntry *undo = (UndoEntry *)malloc(sizeof(UndoEntry));
    if (!undo) {
        LOG_ERROR("STORAGESERVER", "Failed to allocate memory for undo entry");
        free(current_content);
        return -1;
    }
    
    undo->previous_content = current_content;
    undo->timestamp = time(NULL);
    
    /* Store username who made the change */
    if (username) {
        strncpy(undo->modified_by, username, sizeof(undo->modified_by) - 1);
        undo->modified_by[sizeof(undo->modified_by) - 1] = '\0';
    } else {
        strncpy(undo->modified_by, "system", sizeof(undo->modified_by) - 1);
    }
    
    /* Remove old undo entry if exists (single-level undo) */
    UndoEntry *old_undo = (UndoEntry *)hashmap_get(ss->undo_history, filename);
    if (old_undo) {
        LOG_INFO("STORAGESERVER", "Replacing existing undo entry for: %s", filename);
        if (old_undo->previous_content) free(old_undo->previous_content);
        free(old_undo);
    }
    
    /* Store new undo entry */
    hashmap_put(ss->undo_history, filename, undo);
    
    LOG_INFO("STORAGESERVER", "Undo point saved for: %s (content size: %zu bytes)", 
             filename, strlen(current_content));
    return 0;
}

/* Metadata operations */
int storageserver_get_file_metadata(StorageServerState *ss, const char *filename,
                                   FileMetadata *metadata) {
    LOG_INFO("STORAGESERVER", "Getting metadata for file: %s", filename);
    
    char meta_path[1024];
    char file_path[1024];
    get_metadata_path(ss->data_dir, filename, meta_path, sizeof(meta_path));
    get_file_path(ss->data_dir, filename, file_path, sizeof(file_path));
    
    if (load_metadata(meta_path, metadata) < 0) {
        LOG_ERROR("STORAGESERVER", "Failed to load metadata for: %s", filename);
        return -1;
    }
    
    /* Recalculate metadata from actual file to ensure accuracy */
    /* This fixes stale metadata from old write operations */
    char *content = read_entire_file(file_path);
    if (content) {
        metadata->file_size = get_file_size(file_path);
        metadata->word_count = count_words(content);
        metadata->char_count = count_chars(content);
        metadata->last_accessed = time(NULL);
        
        /* Save the refreshed metadata */
        save_metadata(meta_path, metadata);
        
        free(content);
        LOG_INFO("STORAGESERVER", "Metadata refreshed for: %s (size=%lu, words=%u, chars=%u)",
                 filename, metadata->file_size, metadata->word_count, metadata->char_count);
    }
    
    return 0;
}

int storageserver_get_file_size(StorageServerState *ss, const char *filename) {
    LOG_INFO("STORAGESERVER", "Getting file size for: %s", filename);
    
    char file_path[1024];
    get_file_path(ss->data_dir, filename, file_path, sizeof(file_path));
    
    return get_file_size(file_path);
}

/* Client request handling */
int storageserver_handle_client_request(StorageServerState *ss, int client_socket) {
    char buffer[MAX_BUFFER_SIZE];
    memset(buffer, 0, sizeof(buffer));
    
    /* Receive request from client */
    int bytes_received = recv_message(client_socket, buffer, sizeof(buffer) - 1);
    if (bytes_received <= 0) {
        if (bytes_received == 0) {
            LOG_INFO("STORAGESERVER", "Client closed connection");
        } else {
            LOG_ERROR("STORAGESERVER", "Error receiving from client: %s", strerror(errno));
        }
        return -1;
    }
    
    buffer[bytes_received] = '\0';
    LOG_INFO("STORAGESERVER", "Received request: %s", buffer);
    
    /* Parse command: FORMAT = "COMMAND|username|filename|extra_data" */
    char command[64] = {0};
    char username[256] = {0};
    char filename[512] = {0};
    char extra_data[4096] = {0};
    
    /* Parse with pipe delimiter */
    char *token = strtok(buffer, "|");
    if (token) strncpy(command, token, sizeof(command) - 1);
    
    token = strtok(NULL, "|");
    if (token) strncpy(username, token, sizeof(username) - 1);
    
    token = strtok(NULL, "|");
    if (token) strncpy(filename, token, sizeof(filename) - 1);
    
    token = strtok(NULL, "|");
    if (token) strncpy(extra_data, token, sizeof(extra_data) - 1);
    
    LOG_INFO("STORAGESERVER", "Processing %s command for file '%s' by user '%s'", command, filename, username);
    
    char response[MAX_BUFFER_SIZE];
    memset(response, 0, sizeof(response));
    
    /* Handle different commands */
    if (strcmp(command, "CREATE") == 0) {
        /* CREATE command - create new empty file */
        int result = storageserver_create_file(ss, filename, username);
        if (result < 0) {
            snprintf(response, sizeof(response), "ERROR|File already exists or creation failed");
        } else {
            snprintf(response, sizeof(response), "OK|File created successfully");
        }
    }
    else if (strcmp(command, "READ") == 0) {
        /* READ command - read file content */
        char *content = calloc(1, MAX_FILE_SIZE);
        if (!content) {
            snprintf(response, sizeof(response), "ERROR|Memory allocation failed");
        } else {
            int result = storageserver_read_file(ss, filename, content, MAX_FILE_SIZE);
            if (result < 0) {
                snprintf(response, sizeof(response), "ERROR|File not found or read error");
            } else {
                snprintf(response, sizeof(response), "OK|%s", content);
            }
            free(content);
        }
    }
    else if (strcmp(command, "WRITE") == 0) {
        /* WRITE command - write/update file with sentence locking */
        /* Format of extra_data: "sentence_num:word_index:operation:content" */
        int sentence_num = 0;
        int word_index = 0;
        char operation = 'R';
        char content[2048] = {0};
        
        sscanf(extra_data, "%d:%d:%c:%[^\n]", &sentence_num, &word_index, &operation, content);
        
        /* Try to lock the sentence */
        int lock_result = storageserver_lock_sentence(ss, filename, sentence_num, username);
        if (lock_result < 0) {
            snprintf(response, sizeof(response), "ERROR|Failed to acquire lock on sentence %d", sentence_num);
        } else {
            /* Perform the word operation */
            WordOperation op = WORD_OP_REPLACE;
            if (operation == 'I') op = WORD_OP_INSERT;
            else if (operation == 'D') op = WORD_OP_DELETE;
            
            int result = storageserver_update_word(ss, filename, sentence_num, word_index, content, op);
            
            /* Unlock the sentence */
            storageserver_unlock_sentence(ss, filename, sentence_num);
            
            if (result < 0) {
                snprintf(response, sizeof(response), "ERROR|Failed to update word");
            } else {
                snprintf(response, sizeof(response), "OK|Word updated successfully");
            }
        }
    }
    else if (strcmp(command, "BATCH_WRITE") == 0) {
        /* BATCH_WRITE command - multiple word updates */
        /* Format of extra_data: "sentence_num:update1;update2;update3" */
        int sentence_num = 0;
        char updates_str[4096] = {0};
        
        sscanf(extra_data, "%d:%[^\n]", &sentence_num, updates_str);
        
        /* Try to lock the sentence */
        int lock_result = storageserver_lock_sentence(ss, filename, sentence_num, username);
        if (lock_result < 0) {
            snprintf(response, sizeof(response), "ERROR|Failed to acquire lock on sentence %d", sentence_num);
        } else {
            /* Parse updates into array */
            char *update_tokens[100];
            int update_count = 0;
            
            char *saveptr;
            char *token = strtok_r(updates_str, ";", &saveptr);
            while (token && update_count < 100) {
                update_tokens[update_count++] = token;
                token = strtok_r(NULL, ";", &saveptr);
            }
            
            /* Perform batch update */
            int result = storageserver_batch_update_words(ss, filename, sentence_num, 
                                                         (const char**)update_tokens, update_count);
            
            /* Unlock the sentence */
            storageserver_unlock_sentence(ss, filename, sentence_num);
            
            if (result < 0) {
                snprintf(response, sizeof(response), "ERROR|Failed to perform batch update");
            } else {
                snprintf(response, sizeof(response), "OK|Batch update completed successfully");
            }
        }
    }
    else if (strcmp(command, "DELETE") == 0) {
        /* DELETE command - delete file */
        int result = storageserver_delete_file(ss, filename);
        if (result < 0) {
            snprintf(response, sizeof(response), "ERROR|Failed to delete file");
        } else {
            snprintf(response, sizeof(response), "OK|File deleted successfully");
        }
    }
    else if (strcmp(command, "UNDO") == 0) {
        /* UNDO command - undo last change */
        int result = storageserver_undo_last_change(ss, filename);
        if (result < 0) {
            snprintf(response, sizeof(response), "ERROR|Failed to undo - no previous version available");
        } else {
            snprintf(response, sizeof(response), "OK|Undo successful");
        }
    }
    else if (strcmp(command, "INFO") == 0) {
        /* INFO command - get file metadata */
        FileMetadata metadata;
        int result = storageserver_get_file_metadata(ss, filename, &metadata);
        if (result < 0) {
            snprintf(response, sizeof(response), "ERROR|Failed to get file metadata");
        } else {
            snprintf(response, sizeof(response), 
                    "OK|Size:%lu|Words:%u|Chars:%u|Owner:%s|Created:%ld|Modified:%ld|Accessed:%ld",
                    metadata.file_size, metadata.word_count, metadata.char_count,
                    metadata.owner, metadata.created_time, metadata.last_modified, metadata.last_accessed);
        }
    }
    else if (strcmp(command, "LOCK") == 0) {
        /* LOCK command - lock a sentence */
        int sentence_num = atoi(extra_data);
        int result = storageserver_lock_sentence(ss, filename, sentence_num, username);
        if (result < 0) {
            snprintf(response, sizeof(response), "ERROR|Failed to acquire lock on sentence %d", sentence_num);
        } else {
            snprintf(response, sizeof(response), "OK|Lock acquired");
        }
    }
    else if (strcmp(command, "UNLOCK") == 0) {
        /* UNLOCK command - unlock a sentence */
        int sentence_num = atoi(extra_data);
        int result = storageserver_unlock_sentence(ss, filename, sentence_num);
        if (result < 0) {
            snprintf(response, sizeof(response), "ERROR|Failed to release lock");
        } else {
            snprintf(response, sizeof(response), "OK|Lock released");
        }
    }
    else if (strcmp(command, "STREAM") == 0) {
        /* STREAM command - stream file content word by word with 0.1s delay */
        char *content = calloc(1, MAX_FILE_SIZE);
        if (!content) {
            snprintf(response, sizeof(response), "ERROR|Memory allocation failed");
            send_message(client_socket, response, strlen(response));
            return;
        }
        
        int result = storageserver_read_file(ss, filename, content, MAX_FILE_SIZE);
        if (result < 0) {
            snprintf(response, sizeof(response), "ERROR|File not found");
            send_message(client_socket, response, strlen(response));
            free(content);
            return;
        }
        
        /* Stream words one by one with 0.1 second delay */
        LOG_INFO("STORAGESERVER", "Streaming file: %s", filename);
        
        char *word = strtok(content, " \t\n\r");
        while (word != NULL) {
            /* Send word */
            if (send_message(client_socket, word, strlen(word)) < 0) {
                LOG_ERROR("STORAGESERVER", "Failed to send word during streaming");
                break;
            }
            
            /* 0.1 second delay (100,000 microseconds) */
            usleep(100000);
            
            word = strtok(NULL, " \t\n\r");
        }
        
        /* Send end-of-stream marker */
        send_message(client_socket, "END_STREAM", 10);
        
        free(content);
        LOG_INFO("STORAGESERVER", "Streaming complete for file: %s", filename);
        return;  /* Don't send regular response after streaming */
    }
    else if (strcmp(command, "EXEC") == 0) {
        /* EXEC command - execute file content as shell commands */
        char *content = calloc(1, MAX_FILE_SIZE);
        if (!content) {
            snprintf(response, sizeof(response), "ERROR|Memory allocation failed");
        } else {
            int result = storageserver_read_file(ss, filename, content, MAX_FILE_SIZE);
            if (result < 0) {
                snprintf(response, sizeof(response), "ERROR|File not found");
            } else {
                /* Execute content as shell command and capture output */
                FILE *pipe = popen(content, "r");
                if (!pipe) {
                    snprintf(response, sizeof(response), "ERROR|Failed to execute command");
                } else {
                    char exec_output[MAX_BUFFER_SIZE - 100];
                    size_t bytes_read = fread(exec_output, 1, sizeof(exec_output) - 1, pipe);
                    exec_output[bytes_read] = '\0';
                    pclose(pipe);
                    
                    snprintf(response, sizeof(response), "OK|%s", exec_output);
                }
            }
            free(content);
        }
    }
    else {
        snprintf(response, sizeof(response), "ERROR|Unknown command: %s", command);
    }
    
    /* Send response back to client */
    int bytes_sent = send_message(client_socket, response, strlen(response));
    if (bytes_sent < 0) {
        LOG_ERROR("STORAGESERVER", "Failed to send response to client");
        return -1;
    }
    
    LOG_DEBUG("STORAGESERVER", "Sent response: %s", response);
    return 0;
}

/* Replication (for bonus features) */
int storageserver_replicate_file(StorageServerState *ss, const char *filename,
                                const char *replica_ss_ip, uint16_t replica_ss_port) {
    (void)ss;
    LOG_INFO("STORAGESERVER", "Replicating file %s to %s:%d", filename, replica_ss_ip, replica_ss_port);
    /* TODO: Implement file replication */
    return 0;
}

int storageserver_sync_with_replica(StorageServerState *ss, const char *replica_ss_id) {
    (void)ss;
    LOG_INFO("STORAGESERVER", "Syncing with replica SS: %s", replica_ss_id);
    /* TODO: Implement replica synchronization */
    return 0;
}
