#ifndef STORAGESERVER_H
#define STORAGESERVER_H

#include "protocol.h"

/* Storage Server state */
typedef struct {
    char ss_id[64];
    char ip[16];
    uint16_t nm_port;
    uint16_t client_port;
    int nm_socket;
    int server_socket;
    
    /* File storage */
    char data_dir[512];
    void *file_cache; /* For frequently accessed files */
    void *file_locks; /* For sentence-level locking */
    
    /* Undo history per file */
    void *undo_history; /* Map of filename -> undo stack */
} StorageServerState;

/* File lock structure */
typedef struct {
    char filename[512];
    int sentence_num;
    char locked_by_user[256];
    time_t lock_time;
} FileLock;

/* Undo entry */
typedef struct {
    char *previous_content;
    time_t timestamp;
    char modified_by[256];
} UndoEntry;

/* Storage Server initialization */
StorageServerState* storageserver_init(const char *ss_id, const char *ip,
                                       uint16_t nm_port, uint16_t client_port,
                                       const char *data_dir);
void storageserver_cleanup(StorageServerState *ss);

/* Connection management */
int storageserver_connect_nameserver(StorageServerState *ss, const char *nm_ip, uint16_t nm_port);
int storageserver_register_with_nameserver(StorageServerState *ss);
int storageserver_start_client_server(StorageServerState *ss);

/* File operations */
int storageserver_create_file(StorageServerState *ss, const char *filename, const char *owner);
int storageserver_delete_file(StorageServerState *ss, const char *filename);
int storageserver_read_file(StorageServerState *ss, const char *filename, char *content, size_t max_len);
int storageserver_write_file(StorageServerState *ss, const char *filename, const char *content);

/* Sentence and word level operations */
int storageserver_lock_sentence(StorageServerState *ss, const char *filename, 
                               int sentence_num, const char *username);
int storageserver_unlock_sentence(StorageServerState *ss, const char *filename, int sentence_num);
int storageserver_update_sentence(StorageServerState *ss, const char *filename, 
                                 int sentence_num, int word_index, const char *new_content);

/* Undo operations */
int storageserver_undo_last_change(StorageServerState *ss, const char *filename);
int storageserver_save_undo_point(StorageServerState *ss, const char *filename);

/* Metadata operations */
int storageserver_get_file_metadata(StorageServerState *ss, const char *filename,
                                   FileMetadata *metadata);
int storageserver_get_file_size(StorageServerState *ss, const char *filename);

/* Client request handling */
int storageserver_handle_client_request(StorageServerState *ss, int client_socket);

/* Replication (for bonus features) */
int storageserver_replicate_file(StorageServerState *ss, const char *filename,
                                const char *replica_ss_ip, uint16_t replica_ss_port);
int storageserver_sync_with_replica(StorageServerState *ss, const char *replica_ss_id);

#endif /* STORAGESERVER_H */
