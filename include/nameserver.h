#ifndef NAMESERVER_H
#define NAMESERVER_H

#include "protocol.h"

/* Storage Server entry in Name Server */
typedef struct {
    char ss_id[64];
    char ip[16];
    uint16_t nm_port;
    uint16_t client_port;
    char files[4096];
    int file_count;
    int is_active;
    time_t last_heartbeat;
} StorageServerEntry;

/* File location mapping */
typedef struct {
    char filename[512];
    char ss_id[64]; /* Storage server ID where file is stored */
    char ss_ip[16];
    uint16_t ss_port;
} FileLocation;

/* Access Control List for files */
typedef struct {
    char filename[512];
    char owner[256];
    char **read_users;  /* Array of usernames with read access */
    int read_count;
    char **write_users; /* Array of usernames with write access */
    int write_count;
} FileACL;

/* Name Server state */
typedef struct {
    char ip[16];
    uint16_t port;
    int server_socket;
    
    /* Storage servers */
    StorageServerEntry *storage_servers;
    int ss_count;
    int ss_capacity;
    
    /* File locations (using hashmap or trie) */
    FileLocation *file_locations;
    int file_count;
    int file_capacity;
    void *file_locations_map; /* Hashmap for O(1) file lookups */
    
    /* Connected clients */
    char **connected_users;
    int user_count;
    
    /* Access Control Lists */
    FileACL *file_acls;
    int acl_count;
    int acl_capacity;
    
    /* Cache for recent searches */
    void *search_cache; /* Implement LRU cache */
} NameServerState;

/* Name Server initialization */
NameServerState* nameserver_init(const char *ip, uint16_t port);
void nameserver_cleanup(NameServerState *ns);

/* Storage Server management */
int nameserver_register_storage_server(NameServerState *ns, const char *ss_id,
                                       const char *ss_ip, 
                                       uint16_t nm_port, uint16_t client_port,
                                       const char *file_list);
int nameserver_deregister_storage_server(NameServerState *ns, const char *ss_id);
int nameserver_detect_ss_failure(NameServerState *ns, const char *ss_id);

/* File operations */
int nameserver_file_lookup(NameServerState *ns, const char *filename, 
                           char *ss_ip, uint16_t *ss_port);
int nameserver_create_file(NameServerState *ns, const char *filename, 
                          const char *owner, const char *ss_id);
int nameserver_delete_file(NameServerState *ns, const char *filename);
int nameserver_list_files(NameServerState *ns, const char *username, uint8_t flags,
                         char *output_buffer, size_t max_len);

/* Client operations */
int nameserver_handle_client_request(NameServerState *ns, int client_socket,
                                     const ClientRequest *req);
int nameserver_register_client(NameServerState *ns, const char *username);
int nameserver_deregister_client(NameServerState *ns, const char *username);

/* Access control */
int nameserver_check_access(NameServerState *ns, const char *filename, 
                           const char *username, uint8_t write_access);
int nameserver_add_access(NameServerState *ns, const char *filename,
                         const char *username, uint8_t write_access);
int nameserver_remove_access(NameServerState *ns, const char *filename,
                            const char *username);
int nameserver_create_acl(NameServerState *ns, const char *filename, const char *owner);

/* Helper functions for structured error responses */
int send_error_response(int client_socket, ErrorCode error_code, const char *error_msg);
int send_success_response(int client_socket, const char *data);

/* Command processing */
int process_view_command(NameServerState *ns, int client_socket, const ClientRequest *req);
int process_read_command(NameServerState *ns, int client_socket, const ClientRequest *req);
int process_create_command(NameServerState *ns, int client_socket, const ClientRequest *req);
int process_info_command(NameServerState *ns, int client_socket, const ClientRequest *req);
int process_delete_command(NameServerState *ns, int client_socket, const ClientRequest *req);
int process_write_command(NameServerState *ns, int client_socket, const ClientRequest *req);
int process_undo_command(NameServerState *ns, int client_socket, const ClientRequest *req);
int process_stream_command(NameServerState *ns, int client_socket, const ClientRequest *req);
int process_exec_command(NameServerState *ns, int client_socket, const ClientRequest *req);
int process_add_access_command(NameServerState *ns, int client_socket, const ClientRequest *req);
int process_rem_access_command(NameServerState *ns, int client_socket, const ClientRequest *req);

#endif /* NAMESERVER_H */
