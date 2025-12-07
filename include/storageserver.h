#ifndef STORAGESERVER_H
#define STORAGESERVER_H

#include <pthread.h>
#include "protocol.h"

/* Constants */
#define MAX_FILE_SIZE (10 * 1024 * 1024)  /* 10 MB max file size */
#define LOCK_TIMEOUT_SEC 300               /* 5 minutes lock timeout */

/* Word operation types */
typedef enum {
    WORD_OP_REPLACE,  /* Replace word at index */
    WORD_OP_INSERT,   /* Insert word at index */
    WORD_OP_DELETE    /* Delete word at index */
} WordOperation;

/* Storage Server state.
 *
 * Concurrency: each client connection is served by its own detached
 * pthread, so file_locks and undo_history are shared. state_lock must be
 * held around every access to them - in particular the check-then-set
 * sequence when acquiring a sentence lock must be atomic. */
typedef struct {
    char ss_id[64];
    char ip[16];
    uint16_t nm_port;
    uint16_t client_port;
    int nm_socket;
    int server_socket;

    pthread_mutex_t state_lock; /* guards file_locks, undo_history, replica_* */

    /* File storage */
    char data_dir[512];
    void *file_locks; /* HashMap*: "filename:sentence" -> FileLock* */

    /* Undo history per file (single level, per spec) */
    void *undo_history; /* HashMap*: filename -> UndoEntry* */

    /* Fault tolerance: address of the peer holding a duplicate of our data,
     * pushed down by the NM via SET_REPLICA. Successful local mutations are
     * forwarded here asynchronously - we never wait for the peer, so a dead
     * replica slows nothing down. replica_port == 0 means "unreplicated". */
    char replica_ip[16];
    uint16_t replica_port;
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
void* accept_clients_thread(void *arg);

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
int storageserver_update_word(StorageServerState *ss, const char *filename,
                             int sentence_num, int word_index, const char *new_content,
                             WordOperation operation);
int storageserver_batch_update_words(StorageServerState *ss, const char *filename,
                                    int sentence_num, const char **updates, int update_count);

/* Undo operations */
int storageserver_undo_last_change(StorageServerState *ss, const char *filename);
int storageserver_save_undo_point(StorageServerState *ss, const char *filename, const char *username);

/* Metadata operations */
int storageserver_get_file_metadata(StorageServerState *ss, const char *filename,
                                   FileMetadata *metadata);
int storageserver_get_file_size(StorageServerState *ss, const char *filename);

/* Client request handling */
int storageserver_handle_client_request(StorageServerState *ss, int client_socket);

/* Fault tolerance: record the replica peer, and forward one already-applied
 * mutation to it in the background. replicate_mutation copies the command and
 * returns immediately; the caller keeps ownership of nothing. */
void storageserver_set_replica(StorageServerState *ss, const char *replica_ip,
                               uint16_t replica_port);
void storageserver_replicate_mutation(StorageServerState *ss, const char *command);

/* Folder operations */
int storageserver_create_folder(StorageServerState *ss, const char *foldername);
int storageserver_move_file(StorageServerState *ss, const char *filename, const char *foldername);
int storageserver_list_folder(StorageServerState *ss, const char *foldername, char *output, size_t max_len);
int storageserver_create_checkpoint(StorageServerState *ss, const char *filename, const char *checkpoint_tag);
int storageserver_view_checkpoint(StorageServerState *ss, const char *filename, const char *checkpoint_tag, char *output, size_t max_len);
int storageserver_revert_checkpoint(StorageServerState *ss, const char *filename, const char *checkpoint_tag);
int storageserver_list_checkpoints(StorageServerState *ss, const char *filename, char *output, size_t max_len);

#endif /* STORAGESERVER_H */
