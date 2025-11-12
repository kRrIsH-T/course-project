/*
 * storageserver.c - Storage Server implementation
 * Handles file storage, retrieval, and locking
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/stat.h>
#include <dirent.h>
#include <time.h>
#include "storageserver.h"
#include "logging.h"
#include "network.h"
#include "utils.h"

/* Helper function to get metadata file path */
static void get_metadata_path(const char *data_dir, const char *filename, char *meta_path, size_t len) {
    snprintf(meta_path, len, "%s/%s.meta", data_dir, filename);
}

/* Helper function to get actual file path */
static void get_file_path(const char *data_dir, const char *filename, char *file_path, size_t len) {
    snprintf(file_path, len, "%s/%s", data_dir, filename);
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
    fprintf(f, "file_size=%lu\n", metadata->file_size);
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
    
    /* Prepare registration message */
    StorageServerRegister reg_msg;
    memset(&reg_msg, 0, sizeof(reg_msg));
    
    reg_msg.header.msg_type = 1;  /* Registration message */
    reg_msg.header.msg_len = sizeof(StorageServerRegister);
    
    strncpy(reg_msg.ss_ip, ss->ip, sizeof(reg_msg.ss_ip) - 1);
    reg_msg.ss_nm_port = ss->nm_port;
    reg_msg.ss_client_port = ss->client_port;
    reg_msg.num_files = file_count;
    strncpy(reg_msg.file_list, file_list, sizeof(reg_msg.file_list) - 1);
    
    /* Send registration */
    if (send_message(ss->nm_socket, &reg_msg, sizeof(reg_msg)) < 0) {
        LOG_ERROR("STORAGESERVER", "Failed to send registration message");
        return -1;
    }
    
    LOG_INFO("STORAGESERVER", "Registration sent: %d files", file_count);
    return 0;
}

int storageserver_start_client_server(StorageServerState *ss) {
    LOG_INFO("STORAGESERVER", "Starting client server on port %d", ss->client_port);
    /* TODO: Start listening for client connections */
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
    
    /* Remove from undo history if exists */
    hashmap_remove(ss->undo_history, filename);
    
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
    storageserver_save_undo_point(ss, filename);
    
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

/* Sentence and word level operations */
int storageserver_lock_sentence(StorageServerState *ss, const char *filename,
                               int sentence_num, const char *username) {
    LOG_INFO("STORAGESERVER", "Locking sentence %d in file %s by user %s",
             sentence_num, filename, username);
    /* TODO: Implement sentence locking */
    return 0;
}

int storageserver_unlock_sentence(StorageServerState *ss, const char *filename, int sentence_num) {
    LOG_INFO("STORAGESERVER", "Unlocking sentence %d in file %s", sentence_num, filename);
    /* TODO: Implement sentence unlocking */
    return 0;
}

int storageserver_update_sentence(StorageServerState *ss, const char *filename,
                                 int sentence_num, int word_index, const char *new_content) {
    LOG_INFO("STORAGESERVER", "Updating word %d in sentence %d of file %s",
             word_index, sentence_num, filename);
    /* TODO: Implement word update within sentence */
    return 0;
}

/* Undo operations */
int storageserver_undo_last_change(StorageServerState *ss, const char *filename) {
    LOG_INFO("STORAGESERVER", "Undoing last change to file: %s", filename);
    
    /* Get undo content from history */
    UndoEntry *undo = (UndoEntry *)hashmap_get(ss->undo_history, filename);
    if (!undo || !undo->previous_content) {
        LOG_ERROR("STORAGESERVER", "No undo history for file: %s", filename);
        return -1;
    }
    
    char file_path[1024];
    get_file_path(ss->data_dir, filename, file_path, sizeof(file_path));
    
    /* Restore previous content */
    if (write_file(file_path, undo->previous_content) < 0) {
        LOG_ERROR("STORAGESERVER", "Failed to restore file: %s", filename);
        return -1;
    }
    
    /* Update metadata */
    char meta_path[1024];
    get_metadata_path(ss->data_dir, filename, meta_path, sizeof(meta_path));
    FileMetadata metadata;
    if (load_metadata(meta_path, &metadata) == 0) {
        metadata.last_modified = time(NULL);
        metadata.file_size = get_file_size(file_path);
        metadata.word_count = count_words(undo->previous_content);
        metadata.char_count = count_chars(undo->previous_content);
        save_metadata(meta_path, &metadata);
    }
    
    /* Clear undo history after use (only one level) */
    free(undo->previous_content);
    free(undo);
    hashmap_remove(ss->undo_history, filename);
    
    LOG_INFO("STORAGESERVER", "File restored successfully: %s", filename);
    return 0;
}

int storageserver_save_undo_point(StorageServerState *ss, const char *filename) {
    LOG_INFO("STORAGESERVER", "Saving undo point for file: %s", filename);
    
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
        free(current_content);
        return -1;
    }
    
    undo->previous_content = current_content;
    undo->timestamp = time(NULL);
    
    /* Remove old undo entry if exists */
    UndoEntry *old_undo = (UndoEntry *)hashmap_get(ss->undo_history, filename);
    if (old_undo) {
        if (old_undo->previous_content) free(old_undo->previous_content);
        free(old_undo);
    }
    
    /* Store new undo entry */
    hashmap_put(ss->undo_history, filename, undo);
    
    LOG_INFO("STORAGESERVER", "Undo point saved for: %s", filename);
    return 0;
}

/* Metadata operations */
int storageserver_get_file_metadata(StorageServerState *ss, const char *filename,
                                   FileMetadata *metadata) {
    LOG_INFO("STORAGESERVER", "Getting metadata for file: %s", filename);
    
    char meta_path[1024];
    get_metadata_path(ss->data_dir, filename, meta_path, sizeof(meta_path));
    
    if (load_metadata(meta_path, metadata) < 0) {
        LOG_ERROR("STORAGESERVER", "Failed to load metadata for: %s", filename);
        return -1;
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
    LOG_INFO("STORAGESERVER", "Handling client request");
    /* TODO: Handle various client requests */
    return 0;
}

/* Replication (for bonus features) */
int storageserver_replicate_file(StorageServerState *ss, const char *filename,
                                const char *replica_ss_ip, uint16_t replica_ss_port) {
    LOG_INFO("STORAGESERVER", "Replicating file %s to %s:%d", filename, replica_ss_ip, replica_ss_port);
    /* TODO: Implement file replication */
    return 0;
}

int storageserver_sync_with_replica(StorageServerState *ss, const char *replica_ss_id) {
    LOG_INFO("STORAGESERVER", "Syncing with replica SS: %s", replica_ss_id);
    /* TODO: Implement replica synchronization */
    return 0;
}
