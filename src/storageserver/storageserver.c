/*
 * storageserver.c - Storage Server implementation
 * Handles file storage, retrieval, and locking
 */

#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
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

/* Locate an existing file that may have been MOVEd into a subfolder.
 * Files live at <data_dir>/<name> until MOVE relocates them to
 * <data_dir>/<folder>/<name>; every operation addresses a file by bare
 * name, so resolution has to look one level down as well. Writes the
 * containing directory into dir_out and returns 1 when found, else 0. */
static int find_file_dir(const char *data_dir, const char *filename,
                         char *dir_out, size_t len) {
    char candidate[1024];
    struct stat st;

    snprintf(candidate, sizeof(candidate), "%s/%s", data_dir, filename);
    if (stat(candidate, &st) == 0) {
        snprintf(dir_out, len, "%s", data_dir);
        return 1;
    }

    DIR *dir = opendir(data_dir);
    if (!dir) return 0;

    struct dirent *entry;
    int found = 0;
    while ((entry = readdir(dir)) != NULL) {
        if (entry->d_name[0] == '.') continue;

        snprintf(candidate, sizeof(candidate), "%s/%s", data_dir, entry->d_name);
        if (stat(candidate, &st) != 0 || !S_ISDIR(st.st_mode)) continue;

        snprintf(candidate, sizeof(candidate), "%s/%s/%s", data_dir, entry->d_name, filename);
        if (stat(candidate, &st) == 0) {
            snprintf(dir_out, len, "%s/%s", data_dir, entry->d_name);
            found = 1;
            break;
        }
    }
    closedir(dir);
    return found;
}

/* Helper function to get metadata file path */
static void get_metadata_path(const char *data_dir, const char *filename, char *meta_path, size_t len) {
    char dir[1024];
    if (find_file_dir(data_dir, filename, dir, sizeof(dir))) {
        snprintf(meta_path, len, "%s/%s.meta", dir, filename);
    } else {
        snprintf(meta_path, len, "%s/%s.meta", data_dir, filename);
    }
}

/* Helper function to get actual file path */
static void get_file_path(const char *data_dir, const char *filename, char *file_path, size_t len) {
    char dir[1024];
    if (find_file_dir(data_dir, filename, dir, sizeof(dir))) {
        snprintf(file_path, len, "%s/%s", dir, filename);
    } else {
        snprintf(file_path, len, "%s/%s", data_dir, filename);
    }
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

    /* No replica peer until the NM pairs us with one (SET_REPLICA). */
    ss->replica_ip[0] = '\0';
    ss->replica_port = 0;

    pthread_mutex_init(&ss->state_lock, NULL);

    /* Create data directory if it doesn't exist */
    mkdir(data_dir, 0755);

    /* Initialize sentence-lock table and undo history */
    ss->file_locks = hashmap_create(64);
    ss->undo_history = hashmap_create(64);
    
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
        pthread_mutex_destroy(&ss->state_lock);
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
    fprintf(f, "file_size=%llu\n", (unsigned long long)metadata->file_size);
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

/* ============================================================
 * Fault tolerance: asynchronous SS-to-SS replication
 *
 * The NM pairs every storage server with one peer and pushes the peer's
 * address down via SET_REPLICA. After a mutation succeeds locally we
 * forward the very same pipe-delimited command to that peer on a detached
 * thread, so the client is never made to wait for the duplicate write
 * (the spec asks for asynchronous duplication with no ack).
 *
 * Forwarded commands are prefixed with REPL_ so the receiving side applies
 * them without forwarding again - without that marker a mutually paired
 * A<->B would bounce a single write back and forth forever.
 * ============================================================ */

#define REPLICA_PREFIX "REPL_"
#define REPLICA_PREFIX_LEN 5

void storageserver_set_replica(StorageServerState *ss, const char *replica_ip,
                               uint16_t replica_port) {
    if (!ss) return;
    pthread_mutex_lock(&ss->state_lock);
    if (replica_ip && replica_port > 0) {
        strncpy(ss->replica_ip, replica_ip, sizeof(ss->replica_ip) - 1);
        ss->replica_ip[sizeof(ss->replica_ip) - 1] = '\0';
        ss->replica_port = replica_port;
        LOG_INFO("STORAGESERVER", "Replica peer set to %s:%d", ss->replica_ip, ss->replica_port);
    } else {
        ss->replica_ip[0] = '\0';
        ss->replica_port = 0;
        LOG_INFO("STORAGESERVER", "Replica peer cleared");
    }
    pthread_mutex_unlock(&ss->state_lock);
}

typedef struct {
    char ip[16];
    uint16_t port;
    char *command; /* owned by the thread; freed there */
} ReplicaJob;

static void* replica_send_thread(void *arg) {
    ReplicaJob *job = (ReplicaJob *)arg;

    int sock = create_client_socket(job->ip, job->port);
    if (sock < 0) {
        /* A down replica must never surface as a client-visible failure -
         * the NM's health monitor is what notices peers going away. */
        LOG_WARNING("STORAGESERVER", "Replica %s:%d unreachable; skipping duplicate write",
                    job->ip, job->port);
    } else {
        if (send_message(sock, job->command, strlen(job->command)) < 0) {
            LOG_WARNING("STORAGESERVER", "Failed to forward mutation to replica %s:%d",
                        job->ip, job->port);
        } else {
            char response[1024];
            int bytes = recv_message(sock, response, sizeof(response) - 1);
            if (bytes > 0) {
                response[bytes] = '\0';
                LOG_INFO("STORAGESERVER", "Replica %s:%d acknowledged: %s",
                         job->ip, job->port, response);
            }
        }
        close(sock);
    }

    free(job->command);
    free(job);
    return NULL;
}

void storageserver_replicate_mutation(StorageServerState *ss, const char *command) {
    if (!ss || !command) return;

    /* Never replicate a command that was itself replicated to us. */
    if (strncmp(command, REPLICA_PREFIX, REPLICA_PREFIX_LEN) == 0) return;

    pthread_mutex_lock(&ss->state_lock);
    int have_replica = (ss->replica_port > 0 && ss->replica_ip[0] != '\0');
    char ip[16];
    uint16_t port = ss->replica_port;
    if (have_replica) {
        strncpy(ip, ss->replica_ip, sizeof(ip) - 1);
        ip[sizeof(ip) - 1] = '\0';
    }
    pthread_mutex_unlock(&ss->state_lock);

    if (!have_replica) return;

    ReplicaJob *job = (ReplicaJob *)calloc(1, sizeof(ReplicaJob));
    if (!job) return;

    size_t cmd_len = strlen(command);
    job->command = (char *)malloc(cmd_len + REPLICA_PREFIX_LEN + 1);
    if (!job->command) {
        free(job);
        return;
    }
    memcpy(job->command, REPLICA_PREFIX, REPLICA_PREFIX_LEN);
    memcpy(job->command + REPLICA_PREFIX_LEN, command, cmd_len + 1);

    strncpy(job->ip, ip, sizeof(job->ip) - 1);
    job->ip[sizeof(job->ip) - 1] = '\0';
    job->port = port;

    pthread_t tid;
    if (pthread_create(&tid, NULL, replica_send_thread, job) != 0) {
        LOG_ERROR("STORAGESERVER", "Failed to spawn replica thread");
        free(job->command);
        free(job);
        return;
    }
    pthread_detach(tid);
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
    pthread_mutex_lock(&ss->state_lock);
    UndoEntry *undo = (UndoEntry *)hashmap_get(ss->undo_history, filename);
    if (undo) {
        LOG_INFO("STORAGESERVER", "Cleaning up undo history for deleted file: %s", filename);
        hashmap_remove(ss->undo_history, filename);
        if (undo->previous_content) free(undo->previous_content);
        free(undo);
    }
    pthread_mutex_unlock(&ss->state_lock);
    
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

    /* The check ("is it locked?") and the set ("acquire it") must be a
     * single atomic step. Without the mutex two threads could both observe
     * "not locked" and both acquire, silently breaking per-sentence
     * exclusion. We hold state_lock across the whole check-and-set. */
    pthread_mutex_lock(&ss->state_lock);

    FileLock *existing_lock = (FileLock *)hashmap_get(ss->file_locks, lock_key);
    if (existing_lock) {
        double time_diff = difftime(time(NULL), existing_lock->lock_time);

        /* Reclaim a stale lock (holder likely crashed); otherwise refuse */
        if (time_diff > LOCK_TIMEOUT_SEC) {
            LOG_WARNING("STORAGESERVER", "Stale lock detected for %s:%d, removing",
                       filename, sentence_num);
            hashmap_remove(ss->file_locks, lock_key);
            free(existing_lock);
        } else {
            LOG_WARNING("STORAGESERVER", "Sentence %d in file %s already locked by %s",
                       sentence_num, filename, existing_lock->locked_by_user);
            pthread_mutex_unlock(&ss->state_lock);
            return -1;
        }
    }

    FileLock *new_lock = (FileLock *)malloc(sizeof(FileLock));
    if (!new_lock) {
        pthread_mutex_unlock(&ss->state_lock);
        LOG_ERROR("STORAGESERVER", "Failed to allocate memory for lock");
        return -1;
    }

    strncpy(new_lock->filename, filename, sizeof(new_lock->filename) - 1);
    new_lock->filename[sizeof(new_lock->filename) - 1] = '\0';
    new_lock->sentence_num = sentence_num;
    strncpy(new_lock->locked_by_user, username, sizeof(new_lock->locked_by_user) - 1);
    new_lock->locked_by_user[sizeof(new_lock->locked_by_user) - 1] = '\0';
    new_lock->lock_time = time(NULL);

    hashmap_put(ss->file_locks, lock_key, new_lock);

    pthread_mutex_unlock(&ss->state_lock);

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
    
    /* Get and remove lock atomically */
    pthread_mutex_lock(&ss->state_lock);
    FileLock *lock = (FileLock *)hashmap_get(ss->file_locks, lock_key);
    if (!lock) {
        pthread_mutex_unlock(&ss->state_lock);
        LOG_WARNING("STORAGESERVER", "No lock found for sentence %d in file %s",
                   sentence_num, filename);
        return -1;
    }
    hashmap_remove(ss->file_locks, lock_key);
    free(lock);
    pthread_mutex_unlock(&ss->state_lock);

    LOG_INFO("STORAGESERVER", "Sentence lock released: %s:%d", filename, sentence_num);
    return 0;
}

/* Is a sentence currently locked? (holds state_lock only for the check) */
static int sentence_is_locked(StorageServerState *ss, const char *filename, int sentence_num) {
    char lock_key[768];
    create_lock_key(filename, sentence_num, lock_key, sizeof(lock_key));
    pthread_mutex_lock(&ss->state_lock);
    int locked = hashmap_get(ss->file_locks, lock_key) != NULL;
    pthread_mutex_unlock(&ss->state_lock);
    return locked;
}

int storageserver_update_sentence(StorageServerState *ss, const char *filename,
                                 int sentence_num, int word_index, const char *new_content) {
    if (!ss || !filename || !new_content) {
        return -1;
    }
    
    LOG_INFO("STORAGESERVER", "Updating word %d in sentence %d of file %s",
             word_index, sentence_num, filename);
    
    /* Verify the sentence is locked before mutating it */
    if (!sentence_is_locked(ss, filename, sentence_num)) {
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

    /* Reconstruct full content on the heap (MAX_FILE_SIZE is 10 MB - far
     * too large for a thread stack) */
    char *new_full_content = (char *)malloc(MAX_FILE_SIZE);
    if (!new_full_content) {
        free(content);
        free_sentence_array(sentences, sentence_count);
        free_word_array(words, word_count);
        return -1;
    }
    reconstruct_content(sentences, sentence_count, new_full_content, MAX_FILE_SIZE);

    /* Write back to file */
    int result = write_file(file_path, new_full_content);

    /* Cleanup */
    free(new_full_content);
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
    if (!ss || !filename) {
        return -1;
    }

    LOG_INFO("STORAGESERVER", "Word operation %d on sentence %d, word %d of file %s",
             operation, sentence_num, word_index, filename);

    /* Verify the sentence is locked before mutating it */
    if (!sentence_is_locked(ss, filename, sentence_num)) {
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

    /* Reconstruct full content on the heap (MAX_FILE_SIZE is 10 MB) */
    char *new_full_content = (char *)malloc(MAX_FILE_SIZE);
    if (!new_full_content) {
        free(content);
        free_sentence_array(sentences, sentence_count);
        free_word_array(new_words, new_word_count);
        return -1;
    }
    reconstruct_content(sentences, sentence_count, new_full_content, MAX_FILE_SIZE);

    /* Atomic write: write to temp file, then rename */
    char temp_path[1024];
    snprintf(temp_path, sizeof(temp_path), "%s.tmp", file_path);

    int result = write_file(temp_path, new_full_content);
    if (result == 0) {
        if (rename(temp_path, file_path) != 0) {
            LOG_ERROR("STORAGESERVER", "Failed to rename temp file: %s", temp_path);
            unlink(temp_path);
            result = -1;
        }
    }

    /* Cleanup */
    free(new_full_content);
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

    /* Verify the sentence is locked, and copy out who holds it (the lock
     * pointer itself must not be used outside the mutex - a concurrent
     * unlock could free it). */
    char lock_key[768];
    create_lock_key(filename, sentence_num, lock_key, sizeof(lock_key));

    char locked_by[256] = "system";
    pthread_mutex_lock(&ss->state_lock);
    FileLock *lock = (FileLock *)hashmap_get(ss->file_locks, lock_key);
    if (lock) {
        strncpy(locked_by, lock->locked_by_user, sizeof(locked_by) - 1);
        locked_by[sizeof(locked_by) - 1] = '\0';
    }
    pthread_mutex_unlock(&ss->state_lock);

    if (!lock) {
        LOG_ERROR("STORAGESERVER", "Sentence %d in file %s is not locked",
                 sentence_num, filename);
        return -1;
    }

    /* Save undo point before modification (with user who locked the sentence) */
    storageserver_save_undo_point(ss, filename, locked_by);
    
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

    char file_path[1024];
    get_file_path(ss->data_dir, filename, file_path, sizeof(file_path));

    /* Detach the undo entry from the map under the lock, then own it: this
     * both implements the "single level of undo" rule (the entry is
     * consumed) and prevents a concurrent undo/delete from touching the
     * same entry while we do file I/O outside the lock. */
    pthread_mutex_lock(&ss->state_lock);
    UndoEntry *undo = (UndoEntry *)hashmap_get(ss->undo_history, filename);
    if (undo) hashmap_remove(ss->undo_history, filename);
    pthread_mutex_unlock(&ss->state_lock);

    if (!undo) {
        LOG_ERROR("STORAGESERVER", "No undo history available for file: %s", filename);
        return -1;
    }

    if (!undo->previous_content) {
        LOG_ERROR("STORAGESERVER", "Undo entry exists but no content stored for: %s", filename);
        free(undo);
        return -1;
    }

    /* Verify file still exists */
    if (!file_exists(file_path)) {
        LOG_ERROR("STORAGESERVER", "Cannot undo: file no longer exists: %s", filename);
        free(undo->previous_content);
        free(undo);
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
        free(undo->previous_content);
        free(undo);
        return -1;
    }

    if (rename(temp_path, file_path) != 0) {
        LOG_ERROR("STORAGESERVER", "Failed to replace file with restored version: %s", filename);
        unlink(temp_path);
        free(undo->previous_content);
        free(undo);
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

    free(undo->previous_content);
    free(undo);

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
    
    /* Replace any existing undo entry atomically (single-level undo) */
    pthread_mutex_lock(&ss->state_lock);
    UndoEntry *old_undo = (UndoEntry *)hashmap_get(ss->undo_history, filename);
    if (old_undo) {
        LOG_INFO("STORAGESERVER", "Replacing existing undo entry for: %s", filename);
        if (old_undo->previous_content) free(old_undo->previous_content);
        free(old_undo);
    }
    hashmap_put(ss->undo_history, filename, undo);
    pthread_mutex_unlock(&ss->state_lock);
    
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

    /* A REPL_-prefixed request is a duplicate forwarded by our replica peer.
     * Strip the marker, apply it exactly like a normal request, but do not
     * forward it onward - that is what stops paired servers from looping. */
    char *request = buffer;
    int is_replicated = 0;
    if (strncmp(request, REPLICA_PREFIX, REPLICA_PREFIX_LEN) == 0) {
        request += REPLICA_PREFIX_LEN;
        is_replicated = 1;
        LOG_INFO("STORAGESERVER", "Applying replicated mutation: %s", request);
    }

    /* strtok() below chews up the buffer in place, so keep a pristine copy
     * of the request to forward to the replica after it succeeds. */
    char original_request[MAX_BUFFER_SIZE];
    strncpy(original_request, request, sizeof(original_request) - 1);
    original_request[sizeof(original_request) - 1] = '\0';

    /* Parse command: FORMAT = "COMMAND|username|filename|extra_data" */
    char command[64] = {0};
    char username[256] = {0};
    char filename[512] = {0};
    char extra_data[4096] = {0};

    /* Parse with pipe delimiter */
    char *token = strtok(request, "|");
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

    /* Path-traversal guard: every file/folder-bearing command must operate
     * on a single safe path component. Folder-scoped commands (MOVE dest,
     * checkpoints) validate their extra argument in their own branch. This
     * rejects "..", absolute paths, and separator/delimiter injection
     * before any path is built from the name. */
    if (filename[0] != '\0' && !is_valid_name_component(filename)) {
        snprintf(response, sizeof(response), "ERROR|Invalid filename");
        send_message(client_socket, response, strlen(response));
        return 0;
    }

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
            return -1;
        }
        
        int result = storageserver_read_file(ss, filename, content, MAX_FILE_SIZE);
        if (result < 0) {
            snprintf(response, sizeof(response), "ERROR|File not found");
            send_message(client_socket, response, strlen(response));
            free(content);
            return -1;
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
        return 0;  /* Don't send regular response after streaming */
    }
    /* NOTE: EXEC is intentionally NOT handled here. Per the spec the file
     * content must be executed on the Name Server, not the Storage Server.
     * The NM fetches the content with a READ and runs it itself (see
     * process_exec_command in nameserver.c). */
    else if (strcmp(command, "CREATEFOLDER") == 0) {
        /* CREATEFOLDER command - create a new folder */
        int result = storageserver_create_folder(ss, filename);
        if (result < 0) {
            snprintf(response, sizeof(response), "ERROR|Folder already exists or creation failed");
        } else {
            snprintf(response, sizeof(response), "OK|Folder created successfully");
        }
    }
    else if (strcmp(command, "MOVE") == 0) {
        /* MOVE command - move file to folder */
        /* extra_data contains the folder name */
        int result = storageserver_move_file(ss, filename, extra_data);
        if (result < 0) {
            snprintf(response, sizeof(response), "ERROR|Failed to move file");
        } else {
            snprintf(response, sizeof(response), "OK|File moved successfully");
        }
    }
    else if (strcmp(command, "VIEWFOLDER") == 0) {
        /* VIEWFOLDER command - list files in folder */
        char folder_contents[MAX_BUFFER_SIZE - 16];
        int result = storageserver_list_folder(ss, filename, folder_contents, sizeof(folder_contents));
        if (result < 0) {
            snprintf(response, sizeof(response), "ERROR|Failed to list folder contents");
        } else {
            snprintf(response, sizeof(response), "OK|%s", folder_contents);
        }
    }
    else if (strcmp(command, "CHECKPOINT") == 0) {
        /* CHECKPOINT command - create a checkpoint */
        int result = storageserver_create_checkpoint(ss, filename, extra_data);
        if (result < 0) {
            snprintf(response, sizeof(response), "ERROR|Failed to create checkpoint");
        } else {
            snprintf(response, sizeof(response), "OK|Checkpoint created successfully");
        }
    }
    else if (strcmp(command, "VIEWCHECKPOINT") == 0) {
        /* VIEWCHECKPOINT command - view checkpoint content */
        char checkpoint_content[MAX_BUFFER_SIZE - 16];
        int result = storageserver_view_checkpoint(ss, filename, extra_data, checkpoint_content, sizeof(checkpoint_content));
        if (result < 0) {
            snprintf(response, sizeof(response), "ERROR|Checkpoint not found");
        } else {
            snprintf(response, sizeof(response), "OK|%s", checkpoint_content);
        }
    }
    else if (strcmp(command, "REVERT") == 0) {
        /* REVERT command - revert to checkpoint */
        int result = storageserver_revert_checkpoint(ss, filename, extra_data);
        if (result < 0) {
            snprintf(response, sizeof(response), "ERROR|Failed to revert to checkpoint");
        } else {
            snprintf(response, sizeof(response), "OK|File reverted successfully");
        }
    }
    else if (strcmp(command, "LISTCHECKPOINTS") == 0) {
        /* LISTCHECKPOINTS command - list all checkpoints */
        char checkpoint_list[MAX_BUFFER_SIZE - 16];
        int result = storageserver_list_checkpoints(ss, filename, checkpoint_list, sizeof(checkpoint_list));
        if (result < 0) {
            snprintf(response, sizeof(response), "ERROR|Failed to list checkpoints");
        } else {
            snprintf(response, sizeof(response), "OK|%s", checkpoint_list);
        }
    }
    else if (strcmp(command, "SET_REPLICA") == 0) {
        /* SET_REPLICA|-|-|ip:port - the NM telling us who mirrors our data.
         * An empty/zero peer clears replication (e.g. partner went away). */
        char peer_ip[16] = {0};
        int peer_port = 0;
        if (sscanf(extra_data, "%15[^:]:%d", peer_ip, &peer_port) == 2 && peer_port > 0) {
            storageserver_set_replica(ss, peer_ip, (uint16_t)peer_port);
            snprintf(response, sizeof(response), "OK|Replica peer set to %s:%d", peer_ip, peer_port);
        } else {
            storageserver_set_replica(ss, NULL, 0);
            snprintf(response, sizeof(response), "OK|Replica peer cleared");
        }
    }
    else if (strcmp(command, "LISTFILES") == 0) {
        /* LISTFILES - used by the NM to diff a recovered SS against the peer
         * that held its duplicate during the outage. */
        char file_list[MAX_BUFFER_SIZE - 16] = {0};
        int count = scan_directory_for_files(ss->data_dir, file_list, sizeof(file_list));
        if (count < 0) {
            snprintf(response, sizeof(response), "ERROR|Failed to scan data directory");
        } else {
            snprintf(response, sizeof(response), "OK|%s", file_list);
        }
    }
    else if (strcmp(command, "RESTORE") == 0) {
        /* RESTORE|user|filename|content - overwrite (creating if needed) a
         * file from a peer's copy during recovery resync. */
        int result = storageserver_create_file(ss, filename, username);
        (void)result; /* already-exists is fine; we overwrite the content */
        if (storageserver_write_file(ss, filename, extra_data) < 0) {
            snprintf(response, sizeof(response), "ERROR|Failed to restore file");
        } else {
            LOG_INFO("STORAGESERVER", "Restored file '%s' from replica peer", filename);
            snprintf(response, sizeof(response), "OK|File restored successfully");
        }
    }
    else {
        snprintf(response, sizeof(response), "ERROR|Unknown command: %s", command);
    }

    /* Fault tolerance: duplicate successful mutations to our replica peer.
     * Only state-changing commands qualify, and only when the mutation
     * actually succeeded - replicating a failed write would diverge the
     * copies. Commands that arrived already-replicated are skipped inside
     * storageserver_replicate_mutation(). */
    if (!is_replicated && strncmp(response, "OK", 2) == 0) {
        if (strcmp(command, "CREATE") == 0 || strcmp(command, "WRITE") == 0 ||
            strcmp(command, "BATCH_WRITE") == 0 || strcmp(command, "DELETE") == 0 ||
            strcmp(command, "UNDO") == 0 || strcmp(command, "CREATEFOLDER") == 0 ||
            strcmp(command, "MOVE") == 0 || strcmp(command, "CHECKPOINT") == 0 ||
            strcmp(command, "REVERT") == 0) {
            storageserver_replicate_mutation(ss, original_request);
        }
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

/* Folder operations */
int storageserver_create_folder(StorageServerState *ss, const char *foldername) {
    LOG_INFO("STORAGESERVER", "Creating folder: %s", foldername);
    
    /* Build folder path */
    char folder_path[1024];
    snprintf(folder_path, sizeof(folder_path), "%s/%s", ss->data_dir, foldername);
    
    /* Check if folder already exists */
    struct stat st;
    if (stat(folder_path, &st) == 0 && S_ISDIR(st.st_mode)) {
        LOG_WARNING("STORAGESERVER", "Folder already exists: %s", foldername);
        return -1;
    }
    
    /* Create folder with read/write/execute permissions for user */
    if (mkdir(folder_path, 0755) != 0) {
        LOG_ERROR("STORAGESERVER", "Failed to create folder: %s (error: %s)", 
                  foldername, strerror(errno));
        return -1;
    }
    
    LOG_INFO("STORAGESERVER", "Folder created successfully: %s", foldername);
    return 0;
}

int storageserver_move_file(StorageServerState *ss, const char *filename, const char *foldername) {
    LOG_INFO("STORAGESERVER", "Moving file %s to folder %s", filename, foldername);
    
    /* Build source and destination paths */
    char src_file_path[1024];
    char src_meta_path[1024];
    char dest_file_path[1024];
    char dest_meta_path[1024];
    char folder_path[1024];
    
    /* Check if this is moving to root (empty foldername or ".") */
    if (foldername == NULL || strlen(foldername) == 0 || strcmp(foldername, ".") == 0) {
        /* Moving to root directory */
        snprintf(dest_file_path, sizeof(dest_file_path), "%s/%s", ss->data_dir, filename);
        snprintf(dest_meta_path, sizeof(dest_meta_path), "%s/%s.meta", ss->data_dir, filename);
    } else {
        /* Build folder path */
        snprintf(folder_path, sizeof(folder_path), "%s/%s", ss->data_dir, foldername);
        
        /* Check if destination folder exists */
        struct stat st;
        if (stat(folder_path, &st) != 0 || !S_ISDIR(st.st_mode)) {
            LOG_ERROR("STORAGESERVER", "Destination folder does not exist: %s", foldername);
            return -1;
        }
        
        snprintf(dest_file_path, sizeof(dest_file_path), "%s/%s", folder_path, filename);
        snprintf(dest_meta_path, sizeof(dest_meta_path), "%s/%s.meta", folder_path, filename);
    }
    
    /* Check current location - could be in root or another folder */
    /* First check root directory */
    get_file_path(ss->data_dir, filename, src_file_path, sizeof(src_file_path));
    get_metadata_path(ss->data_dir, filename, src_meta_path, sizeof(src_meta_path));
    
    /* Check if file exists in root */
    struct stat st;
    if (stat(src_file_path, &st) != 0) {
        /* File not in root, search in subdirectories */
        DIR *dir = opendir(ss->data_dir);
        if (!dir) {
            LOG_ERROR("STORAGESERVER", "Failed to open data directory");
            return -1;
        }
        
        struct dirent *entry;
        int found = 0;
        while ((entry = readdir(dir)) != NULL) {
            if (entry->d_type == DT_DIR && strcmp(entry->d_name, ".") != 0 && 
                strcmp(entry->d_name, "..") != 0) {
                /* Check if file exists in this subdirectory */
                char check_path[1024];
                snprintf(check_path, sizeof(check_path), "%s/%s/%s", 
                         ss->data_dir, entry->d_name, filename);
                
                if (stat(check_path, &st) == 0) {
                    /* Found the file */
                    snprintf(src_file_path, sizeof(src_file_path), "%s", check_path);
                    snprintf(src_meta_path, sizeof(src_meta_path), "%s.meta", check_path);
                    found = 1;
                    break;
                }
            }
        }
        closedir(dir);
        
        if (!found) {
            LOG_ERROR("STORAGESERVER", "Source file not found: %s", filename);
            return -1;
        }
    }
    
    /* Move file */
    if (rename(src_file_path, dest_file_path) != 0) {
        LOG_ERROR("STORAGESERVER", "Failed to move file: %s (error: %s)", 
                  filename, strerror(errno));
        return -1;
    }
    
    /* Move metadata file if it exists */
    if (stat(src_meta_path, &st) == 0) {
        rename(src_meta_path, dest_meta_path);
    }
    
    LOG_INFO("STORAGESERVER", "File moved successfully: %s -> %s", filename, foldername);
    return 0;
}

int storageserver_list_folder(StorageServerState *ss, const char *foldername, 
                              char *output, size_t max_len) {
    LOG_INFO("STORAGESERVER", "Listing folder: %s", foldername);
    
    /* Build folder path */
    char folder_path[1024];
    
    /* If empty or ".", list root data directory */
    if (foldername == NULL || strlen(foldername) == 0 || strcmp(foldername, ".") == 0) {
        snprintf(folder_path, sizeof(folder_path), "%s", ss->data_dir);
    } else {
        snprintf(folder_path, sizeof(folder_path), "%s/%s", ss->data_dir, foldername);
    }
    
    /* Open directory */
    DIR *dir = opendir(folder_path);
    if (!dir) {
        LOG_ERROR("STORAGESERVER", "Failed to open folder: %s (error: %s)", 
                  foldername, strerror(errno));
        return -1;
    }
    
    /* List all files (not subdirectories) */
    struct dirent *entry;
    int offset = 0;
    int file_count = 0;
    
    while ((entry = readdir(dir)) != NULL) {
        /* Skip directories and metadata files */
        if (entry->d_type == DT_DIR || strstr(entry->d_name, ".meta") != NULL) {
            continue;
        }
        
        /* Skip hidden files */
        if (entry->d_name[0] == '.') {
            continue;
        }
        
        /* Add file to output */
        offset += snprintf(output + offset, max_len - offset, "%s\n", entry->d_name);
        file_count++;
        
        if ((size_t)offset >= max_len - 100) {
            /* Buffer nearly full */
            break;
        }
    }
    
    closedir(dir);
    
    if (file_count == 0) {
        snprintf(output, max_len, "(Empty folder)\n");
    }
    
    LOG_INFO("STORAGESERVER", "Listed %d files in folder: %s", file_count, foldername);
    return 0;
}

/* Checkpoint operations */
int storageserver_create_checkpoint(StorageServerState *ss, const char *filename, const char *checkpoint_tag) {
    LOG_INFO("STORAGESERVER", "Creating checkpoint for file: %s with tag: %s", filename, checkpoint_tag);
    
    /* Build paths */
    char file_path[1024];
    char checkpoint_dir[1024];
    char checkpoint_file[1024];
    
    /* Search for file in root and subdirectories */
    get_file_path(ss->data_dir, filename, file_path, sizeof(file_path));
    
    struct stat st;
    if (stat(file_path, &st) != 0) {
        /* File not in root, search in subdirectories */
        DIR *dir = opendir(ss->data_dir);
        if (!dir) {
            LOG_ERROR("STORAGESERVER", "Failed to open data directory");
            return -1;
        }
        
        struct dirent *entry;
        int found = 0;
        while ((entry = readdir(dir)) != NULL) {
            if (entry->d_type == DT_DIR && strcmp(entry->d_name, ".") != 0 && 
                strcmp(entry->d_name, "..") != 0) {
                char check_path[1024];
                snprintf(check_path, sizeof(check_path), "%s/%s/%s", 
                         ss->data_dir, entry->d_name, filename);
                
                if (stat(check_path, &st) == 0) {
                    strncpy(file_path, check_path, sizeof(file_path) - 1);
                    found = 1;
                    break;
                }
            }
        }
        closedir(dir);
        
        if (!found) {
            LOG_ERROR("STORAGESERVER", "Source file not found: %s", filename);
            return -1;
        }
    }
    
    /* Create checkpoints directory for this file if it doesn't exist */
    snprintf(checkpoint_dir, sizeof(checkpoint_dir), "%s/.checkpoints/%s", 
             ss->data_dir, filename);
    
    /* Create .checkpoints directory */
    char checkpoints_base[1024];
    snprintf(checkpoints_base, sizeof(checkpoints_base), "%s/.checkpoints", ss->data_dir);
    mkdir(checkpoints_base, 0755);
    
    /* Create directory for this file's checkpoints */
    mkdir(checkpoint_dir, 0755);
    
    /* Build checkpoint file path */
    snprintf(checkpoint_file, sizeof(checkpoint_file), "%s/%s", checkpoint_dir, checkpoint_tag);
    
    /* Check if checkpoint already exists */
    if (stat(checkpoint_file, &st) == 0) {
        LOG_WARNING("STORAGESERVER", "Checkpoint already exists: %s", checkpoint_tag);
        return -1;
    }
    
    /* Read current file content */
    char *content = read_entire_file(file_path);
    if (!content) {
        LOG_ERROR("STORAGESERVER", "Failed to read file: %s", filename);
        return -1;
    }
    
    /* Write checkpoint file */
    FILE *cp_file = fopen(checkpoint_file, "w");
    if (!cp_file) {
        LOG_ERROR("STORAGESERVER", "Failed to create checkpoint file: %s", strerror(errno));
        free(content);
        return -1;
    }
    
    fprintf(cp_file, "%s", content);
    fclose(cp_file);
    free(content);
    
    /* Also save metadata about checkpoint */
    char checkpoint_meta[1024];
    snprintf(checkpoint_meta, sizeof(checkpoint_meta), "%s.meta", checkpoint_file);
    FILE *meta_file = fopen(checkpoint_meta, "w");
    if (meta_file) {
        fprintf(meta_file, "tag=%s\n", checkpoint_tag);
        fprintf(meta_file, "filename=%s\n", filename);
        fprintf(meta_file, "timestamp=%ld\n", time(NULL));
        fclose(meta_file);
    }
    
    LOG_INFO("STORAGESERVER", "Checkpoint created successfully: %s for file %s", 
             checkpoint_tag, filename);
    return 0;
}

int storageserver_view_checkpoint(StorageServerState *ss, const char *filename, 
                                   const char *checkpoint_tag, char *output, size_t max_len) {
    LOG_INFO("STORAGESERVER", "Viewing checkpoint: %s for file: %s", checkpoint_tag, filename);
    
    /* Build checkpoint file path */
    char checkpoint_file[1024];
    snprintf(checkpoint_file, sizeof(checkpoint_file), "%s/.checkpoints/%s/%s", 
             ss->data_dir, filename, checkpoint_tag);
    
    /* Check if checkpoint exists */
    struct stat st;
    if (stat(checkpoint_file, &st) != 0) {
        LOG_ERROR("STORAGESERVER", "Checkpoint not found: %s", checkpoint_tag);
        return -1;
    }
    
    /* Read checkpoint content */
    char *content = read_entire_file(checkpoint_file);
    if (!content) {
        LOG_ERROR("STORAGESERVER", "Failed to read checkpoint file");
        return -1;
    }
    
    /* Copy to output buffer */
    strncpy(output, content, max_len - 1);
    output[max_len - 1] = '\0';
    
    free(content);
    
    LOG_INFO("STORAGESERVER", "Checkpoint view completed: %s", checkpoint_tag);
    return 0;
}

int storageserver_revert_checkpoint(StorageServerState *ss, const char *filename, 
                                     const char *checkpoint_tag) {
    LOG_INFO("STORAGESERVER", "Reverting file: %s to checkpoint: %s", filename, checkpoint_tag);
    
    /* Build checkpoint file path */
    char checkpoint_file[1024];
    snprintf(checkpoint_file, sizeof(checkpoint_file), "%s/.checkpoints/%s/%s", 
             ss->data_dir, filename, checkpoint_tag);
    
    /* Check if checkpoint exists */
    struct stat st;
    if (stat(checkpoint_file, &st) != 0) {
        LOG_ERROR("STORAGESERVER", "Checkpoint not found: %s", checkpoint_tag);
        return -1;
    }
    
    /* Read checkpoint content */
    char *checkpoint_content = read_entire_file(checkpoint_file);
    if (!checkpoint_content) {
        LOG_ERROR("STORAGESERVER", "Failed to read checkpoint file");
        return -1;
    }
    
    /* Find the actual file */
    char file_path[1024];
    get_file_path(ss->data_dir, filename, file_path, sizeof(file_path));
    
    if (stat(file_path, &st) != 0) {
        /* File not in root, search in subdirectories */
        DIR *dir = opendir(ss->data_dir);
        if (!dir) {
            LOG_ERROR("STORAGESERVER", "Failed to open data directory");
            free(checkpoint_content);
            return -1;
        }
        
        struct dirent *entry;
        int found = 0;
        while ((entry = readdir(dir)) != NULL) {
            if (entry->d_type == DT_DIR && strcmp(entry->d_name, ".") != 0 && 
                strcmp(entry->d_name, "..") != 0 && strcmp(entry->d_name, ".checkpoints") != 0) {
                char check_path[1024];
                snprintf(check_path, sizeof(check_path), "%s/%s/%s", 
                         ss->data_dir, entry->d_name, filename);
                
                if (stat(check_path, &st) == 0) {
                    strncpy(file_path, check_path, sizeof(file_path) - 1);
                    found = 1;
                    break;
                }
            }
        }
        closedir(dir);
        
        if (!found) {
            LOG_ERROR("STORAGESERVER", "File not found: %s", filename);
            free(checkpoint_content);
            return -1;
        }
    }
    
    /* Save current content to undo before reverting */
    storageserver_save_undo_point(ss, filename, "checkpoint_revert");
    
    /* Write checkpoint content to file */
    FILE *file = fopen(file_path, "w");
    if (!file) {
        LOG_ERROR("STORAGESERVER", "Failed to open file for writing: %s", strerror(errno));
        free(checkpoint_content);
        return -1;
    }
    
    fprintf(file, "%s", checkpoint_content);
    fclose(file);
    free(checkpoint_content);
    
    /* Update metadata */
    FileMetadata metadata;
    char meta_path[1024];
    snprintf(meta_path, sizeof(meta_path), "%s.meta", file_path);
    
    if (load_metadata(meta_path, &metadata) == 0) {
        metadata.last_modified = time(NULL);
        
        /* Recalculate file stats */
        char *updated_content = read_entire_file(file_path);
        if (updated_content) {
            metadata.file_size = get_file_size(file_path);
            metadata.word_count = count_words(updated_content);
            metadata.char_count = count_chars(updated_content);
            free(updated_content);
        }
        
        save_metadata(meta_path, &metadata);
    }
    
    LOG_INFO("STORAGESERVER", "File reverted successfully to checkpoint: %s", checkpoint_tag);
    return 0;
}

int storageserver_list_checkpoints(StorageServerState *ss, const char *filename, 
                                    char *output, size_t max_len) {
    LOG_INFO("STORAGESERVER", "Listing checkpoints for file: %s", filename);
    
    /* Build checkpoint directory path */
    char checkpoint_dir[1024];
    snprintf(checkpoint_dir, sizeof(checkpoint_dir), "%s/.checkpoints/%s", 
             ss->data_dir, filename);
    
    /* Open checkpoint directory */
    DIR *dir = opendir(checkpoint_dir);
    if (!dir) {
        LOG_WARNING("STORAGESERVER", "No checkpoints directory for file: %s", filename);
        snprintf(output, max_len, "No checkpoints found for this file\n");
        return 0;
    }
    
    /* List all checkpoint files */
    struct dirent *entry;
    int offset = 0;
    int checkpoint_count = 0;
    
    offset += snprintf(output + offset, max_len - offset, "Checkpoints for '%s':\n", filename);
    
    while ((entry = readdir(dir)) != NULL) {
        /* Skip directories and metadata files */
        if (entry->d_type == DT_DIR || strstr(entry->d_name, ".meta") != NULL) {
            continue;
        }
        
        /* Skip hidden files */
        if (entry->d_name[0] == '.') {
            continue;
        }
        
        /* Read checkpoint metadata if available */
        char meta_file[1024];
        snprintf(meta_file, sizeof(meta_file), "%s/%s.meta", checkpoint_dir, entry->d_name);
        
        struct stat st;
        char timestamp_str[64] = "Unknown";
        
        if (stat(meta_file, &st) == 0) {
            FILE *mf = fopen(meta_file, "r");
            if (mf) {
                char line[256];
                while (fgets(line, sizeof(line), mf)) {
                    if (strncmp(line, "timestamp=", 10) == 0) {
                        time_t ts = atol(line + 10);
                        struct tm *tm_info = localtime(&ts);
                        strftime(timestamp_str, sizeof(timestamp_str), "%Y-%m-%d %H:%M:%S", tm_info);
                        break;
                    }
                }
                fclose(mf);
            }
        }
        
        /* Add checkpoint to output */
        offset += snprintf(output + offset, max_len - offset, 
                          "--> %s (created: %s)\n", entry->d_name, timestamp_str);
        checkpoint_count++;
        
        if ((size_t)offset >= max_len - 100) {
            break;
        }
    }
    
    closedir(dir);
    
    if (checkpoint_count == 0) {
        snprintf(output, max_len, "No checkpoints found for this file\n");
    }
    
    LOG_INFO("STORAGESERVER", "Listed %d checkpoints for file: %s", checkpoint_count, filename);
    return 0;
}
