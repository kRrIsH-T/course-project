/*
 * nameserver.c - Name Server implementation
 * Central coordinator for the distributed file system
 *
 * Concurrency model: one detached pthread per connection. All shared state
 * in NameServerState is guarded by ns->state_lock, a RECURSIVE mutex so
 * that public entry points may call each other (e.g. the approve-access
 * handler calls nameserver_add_access) without deadlocking. Pointers into
 * the state arrays (FileACL*, FileLocation*) are only valid while the lock
 * is held, because the arrays are realloc'd as they grow.
 *
 * Lookup model: file locations and ACLs each live in a dynamic array (for
 * iteration, e.g. VIEW) plus a hash map from filename to array index (for
 * O(1) lookup). Deletion swaps the last element into the vacated slot so
 * only one map entry needs re-pointing. A bounded LRU cache sits in front
 * of the location lookup for repeated accesses.
 */

#define _DEFAULT_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <time.h>
#include <dirent.h>
#include <sys/stat.h>
#include "nameserver.h"
#include "network.h"
#include "logging.h"
#include "utils.h"

#define SEARCH_CACHE_CAPACITY 64
#define EXEC_TIMEOUT_SEC 10

/* ============================================================
 * Small internal helpers
 * ============================================================ */

/* Helper to recursively delete directory contents */
static void delete_directory_contents(const char *path) {
    DIR *dir = opendir(path);
    if (!dir) return;

    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }

        char filepath[1024];
        snprintf(filepath, sizeof(filepath), "%s/%s", path, entry->d_name);

        struct stat st;
        if (stat(filepath, &st) == 0) {
            if (S_ISDIR(st.st_mode)) {
                delete_directory_contents(filepath);
                rmdir(filepath);
            } else {
                unlink(filepath);
            }
        }
    }
    closedir(dir);
}

/* Map detailed error codes onto HTTP-style response codes */
static ResponseCode error_to_response_code(ErrorCode code) {
    switch (code) {
        case ERR_OK:                  return RESP_SUCCESS;
        case ERR_FILE_NOT_FOUND:      return RESP_NOT_FOUND;
        case ERR_ACCESS_DENIED:
        case ERR_PERMISSION_DENIED:
        case ERR_INVALID_USERNAME:    return RESP_UNAUTHORIZED;
        case ERR_FILE_EXISTS:
        case ERR_SENTENCE_LOCKED:     return RESP_CONFLICT;
        case ERR_INVALID_INDEX:
        case ERR_INVALID_COMMAND:     return RESP_ERROR;
        case ERR_STORAGE_SERVER_DOWN:
        case ERR_INTERNAL_ERROR:
        case ERR_NETWORK_ERROR:
        default:                      return RESP_SERVER_ERROR;
    }
}

/* Structured error reply: "ERROR <response_code>.<error_code>: <message>"
 * Keeps the leading "ERROR" token so existing clients can classify it. */
int send_error_response(int client_socket, ErrorCode error_code, const char *error_msg) {
    char buf[600];
    snprintf(buf, sizeof(buf), "ERROR %d.%d: %s\n",
             error_to_response_code(error_code), error_code, error_msg);
    return send_message(client_socket, buf, strlen(buf));
}

int send_success_response(int client_socket, const char *data) {
    char buf[600];
    snprintf(buf, sizeof(buf), "OK: %s\n", data);
    return send_message(client_socket, buf, strlen(buf));
}

/* One round-trip to a storage server: connect, send, receive, close.
 * Returns number of bytes received (response NUL-terminated), or -1. */
static int ss_request(const char *ss_ip, uint16_t ss_port, const char *request,
                      char *response, size_t resp_len) {
    int sock = create_client_socket(ss_ip, ss_port);
    if (sock < 0) return -1;

    if (send_message(sock, request, strlen(request)) < 0) {
        close(sock);
        return -1;
    }

    int bytes = recv_message(sock, response, resp_len - 1);
    close(sock);
    if (bytes <= 0) return -1;

    response[bytes] = '\0';
    return bytes;
}

/* ============================================================
 * Index-map maintenance (caller must hold state_lock)
 *
 * The maps store array index + 1 cast through intptr_t, because
 * hashmap_get returns NULL for "not found" and index 0 is valid.
 * ============================================================ */

static int location_index(NameServerState *ns, const char *filename) {
    intptr_t v = (intptr_t)hashmap_get((HashMap *)ns->file_locations_map, filename);
    return v ? (int)(v - 1) : -1;
}

static void location_index_set(NameServerState *ns, const char *filename, int index) {
    hashmap_put((HashMap *)ns->file_locations_map, filename, (void *)(intptr_t)(index + 1));
}

static int acl_index(NameServerState *ns, const char *filename) {
    intptr_t v = (intptr_t)hashmap_get((HashMap *)ns->acl_map, filename);
    return v ? (int)(v - 1) : -1;
}

static void acl_index_set(NameServerState *ns, const char *filename, int index) {
    hashmap_put((HashMap *)ns->acl_map, filename, (void *)(intptr_t)(index + 1));
}

/* Returns a pointer into the ACL array - only valid while state_lock is
 * held and no ACL is added/removed. */
static FileACL* find_acl(NameServerState *ns, const char *filename) {
    int idx = acl_index(ns, filename);
    return (idx >= 0) ? &ns->file_acls[idx] : NULL;
}

static FileLocation* find_location(NameServerState *ns, const char *filename) {
    int idx = location_index(ns, filename);
    return (idx >= 0) ? &ns->file_locations[idx] : NULL;
}

/* Append username to a grown-on-demand user array (fixes the fixed-size-10
 * heap overflow: arrays now carry a capacity and double when full). */
static int user_array_append(char ***users, int *count, int *capacity, const char *username) {
    if (*count >= *capacity) {
        int new_capacity = (*capacity > 0) ? *capacity * 2 : 8;
        char **grown = (char **)realloc(*users, new_capacity * sizeof(char *));
        if (!grown) return -1;
        *users = grown;
        *capacity = new_capacity;
    }
    (*users)[*count] = strdup(username);
    if (!(*users)[*count]) return -1;
    (*count)++;
    return 0;
}

static int user_array_contains(char **users, int count, const char *username) {
    for (int i = 0; i < count; i++) {
        if (strcmp(users[i], username) == 0) return 1;
    }
    return 0;
}

static void user_array_remove(char **users, int *count, const char *username) {
    for (int i = 0; i < *count; i++) {
        if (strcmp(users[i], username) == 0) {
            free(users[i]);
            for (int j = i; j < *count - 1; j++) {
                users[j] = users[j + 1];
            }
            (*count)--;
            return;
        }
    }
}

/* ============================================================
 * Init / cleanup
 * ============================================================ */

NameServerState* nameserver_init(const char *ip, uint16_t port) {
    NameServerState *ns = (NameServerState *)calloc(1, sizeof(NameServerState));
    if (!ns) {
        LOG_ERROR("NAMESERVER", "Memory allocation failed");
        return NULL;
    }

    strncpy(ns->ip, ip, sizeof(ns->ip) - 1);
    ns->port = port;
    ns->ss_capacity = 10;
    ns->file_capacity = 1000;
    ns->user_capacity = 100;
    ns->acl_capacity = 1000;
    ns->request_capacity = 100;

    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&ns->state_lock, &attr);
    pthread_mutexattr_destroy(&attr);

    ns->storage_servers = (StorageServerEntry *)calloc(ns->ss_capacity, sizeof(StorageServerEntry));
    ns->file_locations = (FileLocation *)calloc(ns->file_capacity, sizeof(FileLocation));
    ns->connected_users = (char **)calloc(ns->user_capacity, sizeof(char *));
    ns->file_acls = (FileACL *)calloc(ns->acl_capacity, sizeof(FileACL));
    ns->access_requests = (AccessRequest *)calloc(ns->request_capacity, sizeof(AccessRequest));
    ns->file_locations_map = hashmap_create(1024);
    ns->acl_map = hashmap_create(1024);
    ns->search_cache = lru_create(SEARCH_CACHE_CAPACITY, free);

    if (!ns->storage_servers || !ns->file_locations || !ns->connected_users ||
        !ns->file_acls || !ns->access_requests || !ns->file_locations_map ||
        !ns->acl_map || !ns->search_cache) {
        LOG_ERROR("NAMESERVER", "Failed to allocate Name Server state");
        nameserver_cleanup(ns);
        return NULL;
    }

    ns->server_socket = -1;

    LOG_INFO("NAMESERVER", "Initialized Name Server at %s:%d", ip, port);
    return ns;
}

/* Wipe the storage-server data directories. Safe to call at shutdown while
 * other threads are still live because it only touches the filesystem, not
 * the in-memory state that worker threads read. */
void nameserver_delete_all_files(NameServerState *ns) {
    if (!ns) return;

    LOG_INFO("NAMESERVER", "Cleaning up: deleting all files from storage servers");
    printf("Cleaning up: removing all storage server data...\n");

    pthread_mutex_lock(&ns->state_lock);
    for (int i = 0; i < ns->ss_count; i++) {
        char data_dir[512];
        snprintf(data_dir, sizeof(data_dir), "data/%s", ns->storage_servers[i].ss_id);
        LOG_INFO("NAMESERVER", "Deleting contents of %s", data_dir);
        delete_directory_contents(data_dir);
    }
    pthread_mutex_unlock(&ns->state_lock);

    /* Also clean common data directories */
    delete_directory_contents("data/ss_default");
    delete_directory_contents("data/ss1");
    delete_directory_contents("data/ss2");
    delete_directory_contents("data/test_ss");

    printf("All storage server files deleted.\n");
}

/* Full teardown: wipe data, then free all in-memory state. This must only be
 * called once no other thread can still touch the state (e.g. from a test's
 * single-threaded path, NOT from a signal handler while workers run). */
void nameserver_cleanup(NameServerState *ns) {
    if (!ns) return;

    nameserver_delete_all_files(ns);

    if (ns->server_socket >= 0) close(ns->server_socket);
    free(ns->storage_servers);
    free(ns->file_locations);
    if (ns->connected_users) {
        for (int i = 0; i < ns->user_count; i++) {
            free(ns->connected_users[i]);
        }
        free(ns->connected_users);
    }
    if (ns->file_acls) {
        for (int i = 0; i < ns->acl_count; i++) {
            for (int j = 0; j < ns->file_acls[i].read_count; j++) {
                free(ns->file_acls[i].read_users[j]);
            }
            for (int j = 0; j < ns->file_acls[i].write_count; j++) {
                free(ns->file_acls[i].write_users[j]);
            }
            free(ns->file_acls[i].read_users);
            free(ns->file_acls[i].write_users);
        }
        free(ns->file_acls);
    }
    free(ns->access_requests);
    if (ns->file_locations_map) hashmap_free((HashMap *)ns->file_locations_map);
    if (ns->acl_map) hashmap_free((HashMap *)ns->acl_map);
    if (ns->search_cache) lru_free((LRUCache *)ns->search_cache);
    pthread_mutex_destroy(&ns->state_lock);
    free(ns);
}

/* ============================================================
 * Storage Server management
 * ============================================================ */

/* Replication helpers defined further down; registration needs them. */
static void push_replica_config_for(NameServerState *ns, const char *ss_id);

/* Register file location (caller must hold state_lock) */
static FileLocation* add_file_location(NameServerState *ns, const char *filename,
                                       const char *ss_id, const char *ss_ip,
                                       uint16_t ss_port) {
    if (ns->file_count >= ns->file_capacity) {
        int new_capacity = ns->file_capacity * 2;
        FileLocation *grown = (FileLocation *)realloc(
            ns->file_locations, new_capacity * sizeof(FileLocation));
        if (!grown) {
            LOG_ERROR("NAMESERVER", "Failed to resize file locations");
            return NULL;
        }
        ns->file_locations = grown;
        ns->file_capacity = new_capacity;
    }

    FileLocation *loc = &ns->file_locations[ns->file_count];
    memset(loc, 0, sizeof(*loc));
    strncpy(loc->filename, filename, sizeof(loc->filename) - 1);
    strncpy(loc->ss_id, ss_id, sizeof(loc->ss_id) - 1);
    strncpy(loc->ss_ip, ss_ip, sizeof(loc->ss_ip) - 1);
    loc->ss_port = ss_port;

    /* Inherit the owning server's replica partner so this file can be
     * served from the backup if its primary goes down. */
    for (int i = 0; i < ns->ss_count; i++) {
        if (strcmp(ns->storage_servers[i].ss_id, ss_id) != 0) continue;
        const char *peer_id = ns->storage_servers[i].replica_ss_id;
        if (peer_id[0] == '\0') break;
        for (int j = 0; j < ns->ss_count; j++) {
            if (strcmp(ns->storage_servers[j].ss_id, peer_id) == 0) {
                strncpy(loc->replica_ss_id, peer_id, sizeof(loc->replica_ss_id) - 1);
                strncpy(loc->replica_ip, ns->storage_servers[j].ip, sizeof(loc->replica_ip) - 1);
                loc->replica_port = ns->storage_servers[j].client_port;
                break;
            }
        }
        break;
    }

    location_index_set(ns, filename, ns->file_count);
    ns->file_count++;
    return loc;
}

int nameserver_register_storage_server(NameServerState *ns, const char *ss_id,
                                       const char *ss_ip,
                                       uint16_t nm_port, uint16_t client_port,
                                       const char *file_list) {
    pthread_mutex_lock(&ns->state_lock);

    /* A server we already know about is reconnecting after a failure:
     * revive its existing entry rather than adding a duplicate, so its
     * replica pairing (and the files pointing at it) stay intact. */
    int is_recovery = 0;
    StorageServerEntry *ss = NULL;
    for (int i = 0; i < ns->ss_count; i++) {
        if (strcmp(ns->storage_servers[i].ss_id, ss_id) == 0) {
            ss = &ns->storage_servers[i];
            is_recovery = 1;
            break;
        }
    }

    if (!ss) {
        if (ns->ss_count >= ns->ss_capacity) {
            int new_capacity = ns->ss_capacity * 2;
            StorageServerEntry *grown = (StorageServerEntry *)realloc(
                ns->storage_servers, new_capacity * sizeof(StorageServerEntry));
            if (!grown) {
                LOG_ERROR("NAMESERVER", "Failed to resize storage server array");
                pthread_mutex_unlock(&ns->state_lock);
                return -1;
            }
            ns->storage_servers = grown;
            ns->ss_capacity = new_capacity;
        }

        ss = &ns->storage_servers[ns->ss_count];
        memset(ss, 0, sizeof(*ss));
        strncpy(ss->ss_id, ss_id, sizeof(ss->ss_id) - 1);
        ns->ss_count++;
    }

    strncpy(ss->ip, ss_ip, sizeof(ss->ip) - 1);
    ss->nm_port = nm_port;
    ss->client_port = client_port;
    ss->is_active = 1;
    ss->last_heartbeat = time(NULL);
    ss->file_count = 0;

    /* Parse file list and add each to the registry */
    if (file_list && strlen(file_list) > 0) {
        char *file_list_copy = strdup(file_list);
        if (file_list_copy) {
            char *saveptr;
            char *token = strtok_r(file_list_copy, ",", &saveptr);
            while (token) {
                while (*token == ' ') token++;

                if (is_valid_name_component(token) &&
                    location_index(ns, token) < 0 &&
                    add_file_location(ns, token, ss_id, ss_ip, client_port)) {
                    ss->file_count++;

                    /* Restore the ACL by asking the SS for the stored owner */
                    char info_request[1024];
                    char metadata_response[2048];
                    snprintf(info_request, sizeof(info_request), "INFO|system|%s", token);
                    if (ss_request(ss_ip, client_port, info_request,
                                   metadata_response, sizeof(metadata_response)) > 0 &&
                        strncmp(metadata_response, "OK|", 3) == 0) {
                        char *owner_ptr = strstr(metadata_response, "Owner:");
                        char owner[256];
                        if (owner_ptr && sscanf(owner_ptr, "Owner:%255[^|]", owner) == 1) {
                            nameserver_create_acl(ns, token, owner);
                            LOG_INFO("NAMESERVER", "Restored ACL for %s (owner: %s)", token, owner);
                        }
                    }
                }

                token = strtok_r(NULL, ",", &saveptr);
            }
            free(file_list_copy);
        }
    }

    LOG_INFO("NAMESERVER", "%s Storage Server %s at %s:%d with %d files",
             is_recovery ? "Recovered" : "Registered",
             ss->ss_id, ss_ip, client_port, ss->file_count);

    int had_partner = (ss->replica_ss_id[0] != '\0');
    pthread_mutex_unlock(&ns->state_lock);

    /* Fault tolerance. A brand-new server (or one that never got a partner)
     * gets paired now - that call also mirrors existing content both ways.
     * A server coming back from a failure keeps its old partner, so we go
     * straight to pulling back whatever it missed while it was down. */
    if (had_partner) {
        push_replica_config_for(ns, ss_id);
        nameserver_resync_storage_server(ns, ss_id);
    } else {
        nameserver_assign_replica_partner(ns, ss_id);
    }
    return 0;
}

/* ============================================================
 * Fault tolerance: replica pairing, failover and recovery
 * ============================================================ */

/* Tell a storage server which peer mirrors its data. peer_ip == NULL clears
 * the pairing. Best-effort: a failure here only means writes go unduplicated
 * until the next registration, never that the operation fails. */
static void push_replica_config(const char *ss_ip, uint16_t ss_port,
                                const char *peer_ip, uint16_t peer_port) {
    char cmd[256];
    char resp[256];
    if (peer_ip && peer_port > 0) {
        snprintf(cmd, sizeof(cmd), "SET_REPLICA|system|-|%s:%d", peer_ip, peer_port);
    } else {
        snprintf(cmd, sizeof(cmd), "SET_REPLICA|system|-|none");
    }
    if (ss_request(ss_ip, ss_port, cmd, resp, sizeof(resp)) < 0) {
        LOG_WARNING("NAMESERVER", "Could not push replica config to %s:%d", ss_ip, ss_port);
    }
}

/* Re-push an already-recorded pairing to both sides. A restarted SS comes up
 * with no replica configured, so it must be told again who its partner is. */
static void push_replica_config_for(NameServerState *ns, const char *ss_id) {
    char self_ip[16] = {0}, peer_ip[16] = {0};
    uint16_t self_port = 0, peer_port = 0;
    char peer_id[64] = {0};

    pthread_mutex_lock(&ns->state_lock);
    for (int i = 0; i < ns->ss_count; i++) {
        if (strcmp(ns->storage_servers[i].ss_id, ss_id) == 0) {
            strncpy(self_ip, ns->storage_servers[i].ip, sizeof(self_ip) - 1);
            self_port = ns->storage_servers[i].client_port;
            strncpy(peer_id, ns->storage_servers[i].replica_ss_id, sizeof(peer_id) - 1);
            break;
        }
    }
    if (peer_id[0]) {
        for (int i = 0; i < ns->ss_count; i++) {
            if (strcmp(ns->storage_servers[i].ss_id, peer_id) == 0 &&
                ns->storage_servers[i].is_active) {
                strncpy(peer_ip, ns->storage_servers[i].ip, sizeof(peer_ip) - 1);
                peer_port = ns->storage_servers[i].client_port;
                break;
            }
        }
    }
    pthread_mutex_unlock(&ns->state_lock);

    if (self_port > 0 && peer_port > 0) {
        push_replica_config(self_ip, self_port, peer_ip, peer_port);
        push_replica_config(peer_ip, peer_port, self_ip, self_port);
    }
}

/* Copy one file from src SS to dst SS by reading it and pushing a RESTORE. */
static int mirror_file(const char *filename, const char *owner,
                       const char *src_ip, uint16_t src_port,
                       const char *dst_ip, uint16_t dst_port) {
    char cmd[1024];
    char *content = (char *)malloc(MAX_BUFFER_SIZE);
    if (!content) return -1;

    snprintf(cmd, sizeof(cmd), "READ|system|%s", filename);
    if (ss_request(src_ip, src_port, cmd, content, MAX_BUFFER_SIZE) < 0 ||
        strncmp(content, "OK|", 3) != 0) {
        free(content);
        return -1;
    }

    /* Skip the "OK|" prefix to get at the payload. */
    char *body = content + 3;
    char *restore = (char *)malloc(MAX_BUFFER_SIZE);
    if (!restore) {
        free(content);
        return -1;
    }
    snprintf(restore, MAX_BUFFER_SIZE, "RESTORE|%s|%s|%s",
             (owner && owner[0]) ? owner : "system", filename, body);

    char resp[512];
    int ok = (ss_request(dst_ip, dst_port, restore, resp, sizeof(resp)) >= 0 &&
              strncmp(resp, "OK", 2) == 0);

    free(restore);
    free(content);
    return ok ? 0 : -1;
}

int nameserver_assign_replica_partner(NameServerState *ns, const char *ss_id) {
    if (!ns || !ss_id) return -1;

    char self_ip[16] = {0}, peer_ip[16] = {0}, peer_id[64] = {0};
    uint16_t self_port = 0, peer_port = 0;

    pthread_mutex_lock(&ns->state_lock);

    int self_idx = -1;
    for (int i = 0; i < ns->ss_count; i++) {
        if (strcmp(ns->storage_servers[i].ss_id, ss_id) == 0) {
            self_idx = i;
            break;
        }
    }
    if (self_idx < 0) {
        pthread_mutex_unlock(&ns->state_lock);
        return -1;
    }

    /* Prefer an active peer that has no partner yet, so servers pair up
     * 1:1; otherwise fall back to any other active server. */
    int peer_idx = -1;
    for (int i = 0; i < ns->ss_count; i++) {
        if (i == self_idx || !ns->storage_servers[i].is_active) continue;
        if (ns->storage_servers[i].replica_ss_id[0] == '\0') { peer_idx = i; break; }
        if (peer_idx < 0) peer_idx = i;
    }

    if (peer_idx < 0) {
        /* Only server in the system - nothing to replicate to yet. */
        pthread_mutex_unlock(&ns->state_lock);
        LOG_INFO("NAMESERVER", "No replica partner available for %s yet", ss_id);
        return 0;
    }

    StorageServerEntry *self = &ns->storage_servers[self_idx];
    StorageServerEntry *peer = &ns->storage_servers[peer_idx];

    /* Pair both directions so each one mirrors the other. */
    strncpy(self->replica_ss_id, peer->ss_id, sizeof(self->replica_ss_id) - 1);
    strncpy(peer->replica_ss_id, self->ss_id, sizeof(peer->replica_ss_id) - 1);

    strncpy(self_ip, self->ip, sizeof(self_ip) - 1);
    self_port = self->client_port;
    strncpy(peer_ip, peer->ip, sizeof(peer_ip) - 1);
    peer_port = peer->client_port;
    strncpy(peer_id, peer->ss_id, sizeof(peer_id) - 1);

    /* Every file already registered on either server now has a backup on
     * the other, so record that in the location table for failover. */
    for (int i = 0; i < ns->file_count; i++) {
        FileLocation *loc = &ns->file_locations[i];
        if (strcmp(loc->ss_id, ss_id) == 0) {
            strncpy(loc->replica_ss_id, peer_id, sizeof(loc->replica_ss_id) - 1);
            strncpy(loc->replica_ip, peer_ip, sizeof(loc->replica_ip) - 1);
            loc->replica_port = peer_port;
        } else if (strcmp(loc->ss_id, peer_id) == 0) {
            strncpy(loc->replica_ss_id, ss_id, sizeof(loc->replica_ss_id) - 1);
            strncpy(loc->replica_ip, self_ip, sizeof(loc->replica_ip) - 1);
            loc->replica_port = self_port;
        }
    }

    pthread_mutex_unlock(&ns->state_lock);

    LOG_INFO("NAMESERVER", "Paired storage servers %s <-> %s for replication", ss_id, peer_id);

    push_replica_config(self_ip, self_port, peer_ip, peer_port);
    push_replica_config(peer_ip, peer_port, self_ip, self_port);

    /* Bring both sides into sync with each other's existing content. */
    nameserver_resync_storage_server(ns, ss_id);
    nameserver_resync_storage_server(ns, peer_id);
    return 0;
}

/* Recovery: after an SS reconnects it may have missed writes (or lost its
 * disk entirely). Ask its replica peer what it holds, and push back every
 * file the recovered server is missing. Files it already has are left alone
 * - the peer's copy is not necessarily newer. */
int nameserver_resync_storage_server(NameServerState *ns, const char *ss_id) {
    if (!ns || !ss_id) return -1;

    char target_ip[16] = {0}, peer_ip[16] = {0}, peer_id[64] = {0};
    uint16_t target_port = 0, peer_port = 0;

    pthread_mutex_lock(&ns->state_lock);
    for (int i = 0; i < ns->ss_count; i++) {
        if (strcmp(ns->storage_servers[i].ss_id, ss_id) == 0) {
            strncpy(target_ip, ns->storage_servers[i].ip, sizeof(target_ip) - 1);
            target_port = ns->storage_servers[i].client_port;
            strncpy(peer_id, ns->storage_servers[i].replica_ss_id, sizeof(peer_id) - 1);
            break;
        }
    }
    if (peer_id[0] != '\0') {
        for (int i = 0; i < ns->ss_count; i++) {
            if (strcmp(ns->storage_servers[i].ss_id, peer_id) == 0 &&
                ns->storage_servers[i].is_active) {
                strncpy(peer_ip, ns->storage_servers[i].ip, sizeof(peer_ip) - 1);
                peer_port = ns->storage_servers[i].client_port;
                break;
            }
        }
    }
    pthread_mutex_unlock(&ns->state_lock);

    if (target_port == 0 || peer_port == 0) return 0; /* nothing to sync from */

    /* What does each side hold? */
    char peer_files[MAX_BUFFER_SIZE];
    char target_files[MAX_BUFFER_SIZE];
    const char *list_cmd = "LISTFILES|system|-";
    if (ss_request(peer_ip, peer_port, list_cmd, peer_files, sizeof(peer_files)) < 0 ||
        strncmp(peer_files, "OK|", 3) != 0) {
        return -1;
    }
    if (ss_request(target_ip, target_port, list_cmd, target_files, sizeof(target_files)) < 0 ||
        strncmp(target_files, "OK|", 3) != 0) {
        return -1;
    }

    int restored = 0;
    char *saveptr;
    char *name = strtok_r(peer_files + 3, ",", &saveptr);
    while (name) {
        while (*name == ' ') name++;
        if (*name && !strstr(target_files + 3, name)) {
            /* Look up the owner so the restored copy keeps correct metadata. */
            char owner[256] = "system";
            pthread_mutex_lock(&ns->state_lock);
            FileACL *acl = find_acl(ns, name);
            if (acl) {
                strncpy(owner, acl->owner, sizeof(owner) - 1);
                owner[sizeof(owner) - 1] = '\0';
            }
            pthread_mutex_unlock(&ns->state_lock);

            if (mirror_file(name, owner, peer_ip, peer_port, target_ip, target_port) == 0) {
                restored++;
                LOG_INFO("NAMESERVER", "Resynced '%s' from %s to %s", name, peer_id, ss_id);
            }
        }
        name = strtok_r(NULL, ",", &saveptr);
    }

    if (restored > 0) {
        LOG_INFO("NAMESERVER", "Recovery complete: restored %d file(s) to %s", restored, ss_id);
    }
    return restored;
}

int nameserver_deregister_storage_server(NameServerState *ns, const char *ss_id) {
    pthread_mutex_lock(&ns->state_lock);
    for (int i = 0; i < ns->ss_count; i++) {
        if (strcmp(ns->storage_servers[i].ss_id, ss_id) == 0) {
            ns->storage_servers[i].is_active = 0;
            LOG_INFO("NAMESERVER", "Deregistered Storage Server %s", ss_id);
            pthread_mutex_unlock(&ns->state_lock);
            return 0;
        }
    }
    pthread_mutex_unlock(&ns->state_lock);
    LOG_ERROR("NAMESERVER", "Storage Server %s not found", ss_id);
    return -1;
}

int nameserver_detect_ss_failure(NameServerState *ns, const char *ss_id) {
    pthread_mutex_lock(&ns->state_lock);
    for (int i = 0; i < ns->ss_count; i++) {
        if (strcmp(ns->storage_servers[i].ss_id, ss_id) == 0) {
            time_t now = time(NULL);
            if (now - ns->storage_servers[i].last_heartbeat > 30) {
                ns->storage_servers[i].is_active = 0;
                LOG_WARNING("NAMESERVER", "Storage Server %s detected as failed", ss_id);
                pthread_mutex_unlock(&ns->state_lock);
                return 1;
            }
            pthread_mutex_unlock(&ns->state_lock);
            return 0;
        }
    }
    pthread_mutex_unlock(&ns->state_lock);
    return -1;
}

void nameserver_heartbeat(NameServerState *ns, const char *ss_id) {
    pthread_mutex_lock(&ns->state_lock);
    for (int i = 0; i < ns->ss_count; i++) {
        if (strcmp(ns->storage_servers[i].ss_id, ss_id) == 0) {
            ns->storage_servers[i].last_heartbeat = time(NULL);
            ns->storage_servers[i].is_active = 1;
            break;
        }
    }
    pthread_mutex_unlock(&ns->state_lock);
}

/* ============================================================
 * File lookup (LRU cache in front of hash map)
 * ============================================================ */

/* Is this storage server currently believed to be up? Caller holds the lock. */
static int ss_is_active(NameServerState *ns, const char *ss_id) {
    if (!ss_id || ss_id[0] == '\0') return 0;
    for (int i = 0; i < ns->ss_count; i++) {
        if (strcmp(ns->storage_servers[i].ss_id, ss_id) == 0) {
            return ns->storage_servers[i].is_active;
        }
    }
    return 0;
}

/* Fault tolerance: resolve a file to a storage server that is actually up,
 * preferring the primary and falling back to the replica that holds its
 * duplicate. Returns -1 when neither is available. Caller holds the lock. */
static int resolve_live_location(NameServerState *ns, const FileLocation *loc,
                                 char *ss_ip, uint16_t *ss_port) {
    if (ss_is_active(ns, loc->ss_id)) {
        strncpy(ss_ip, loc->ss_ip, 15);
        ss_ip[15] = '\0';
        *ss_port = loc->ss_port;
        return 0;
    }

    if (loc->replica_port > 0 && ss_is_active(ns, loc->replica_ss_id)) {
        strncpy(ss_ip, loc->replica_ip, 15);
        ss_ip[15] = '\0';
        *ss_port = loc->replica_port;
        LOG_WARNING("NAMESERVER",
                    "Primary SS %s is down for '%s'; serving from replica %s",
                    loc->ss_id, loc->filename, loc->replica_ss_id);
        return 0;
    }

    return -1;
}

int nameserver_file_lookup(NameServerState *ns, const char *filename,
                          char *ss_ip, uint16_t *ss_port) {
    pthread_mutex_lock(&ns->state_lock);
    LRUCache *cache = (LRUCache *)ns->search_cache;

    ns->lookup_count++;
    if (ns->lookup_count % 1000 == 0) {
        LOG_INFO("NAMESERVER", "Search cache stats: %lu hits, %lu misses, %lu evictions (%.1f%% hit rate)",
                 cache->hits, cache->misses, cache->evictions,
                 (cache->hits + cache->misses) > 0
                     ? 100.0 * (double)cache->hits / (double)(cache->hits + cache->misses)
                     : 0.0);
    }

    FileLocation *cached = (FileLocation *)lru_get(cache, filename);
    if (cached) {
        /* Even on a cache hit, honour failover: the primary may have died
         * since this entry was cached. */
        if (resolve_live_location(ns, cached, ss_ip, ss_port) == 0) {
            pthread_mutex_unlock(&ns->state_lock);
            LOG_INFO("NAMESERVER", "Cache hit for file: %s", filename);
            return 0;
        }
    }

    FileLocation *loc = find_location(ns, filename);
    if (loc) {
        if (resolve_live_location(ns, loc, ss_ip, ss_port) != 0) {
            pthread_mutex_unlock(&ns->state_lock);
            LOG_ERROR("NAMESERVER", "No live storage server holds file: %s", filename);
            return -1;
        }

        FileLocation *cache_entry = (FileLocation *)malloc(sizeof(FileLocation));
        if (cache_entry) {
            memcpy(cache_entry, loc, sizeof(FileLocation));
            lru_put(cache, filename, cache_entry);
        }

        pthread_mutex_unlock(&ns->state_lock);
        LOG_INFO("NAMESERVER", "File found: %s at %s:%d", filename, ss_ip, *ss_port);
        return 0;
    }

    pthread_mutex_unlock(&ns->state_lock);
    LOG_WARNING("NAMESERVER", "File not found: %s", filename);
    return -1;
}

/* ============================================================
 * File registry
 * ============================================================ */

int nameserver_create_file(NameServerState *ns, const char *filename,
                          const char *owner, const char *ss_id) {
    pthread_mutex_lock(&ns->state_lock);

    if (location_index(ns, filename) >= 0) {
        pthread_mutex_unlock(&ns->state_lock);
        LOG_ERROR("NAMESERVER", "File already exists: %s", filename);
        return -1;
    }

    StorageServerEntry *ss = NULL;
    for (int i = 0; i < ns->ss_count; i++) {
        if (strcmp(ns->storage_servers[i].ss_id, ss_id) == 0 &&
            ns->storage_servers[i].is_active) {
            ss = &ns->storage_servers[i];
            break;
        }
    }

    if (!ss) {
        pthread_mutex_unlock(&ns->state_lock);
        LOG_ERROR("NAMESERVER", "Storage server not found or inactive: %s", ss_id);
        return -1;
    }

    if (!add_file_location(ns, filename, ss_id, ss->ip, ss->client_port)) {
        pthread_mutex_unlock(&ns->state_lock);
        return -1;
    }
    ss->file_count++;

    nameserver_create_acl(ns, filename, owner);

    pthread_mutex_unlock(&ns->state_lock);
    LOG_INFO("NAMESERVER", "File created: %s on %s (owner: %s)", filename, ss_id, owner);
    return 0;
}

int nameserver_delete_file(NameServerState *ns, const char *filename) {
    pthread_mutex_lock(&ns->state_lock);

    int idx = location_index(ns, filename);
    if (idx < 0) {
        pthread_mutex_unlock(&ns->state_lock);
        LOG_ERROR("NAMESERVER", "File not found in registry: %s", filename);
        return -1;
    }

    /* Update corresponding SS file count */
    for (int j = 0; j < ns->ss_count; j++) {
        if (strcmp(ns->storage_servers[j].ss_id, ns->file_locations[idx].ss_id) == 0) {
            ns->storage_servers[j].file_count--;
            break;
        }
    }

    /* Drop from LRU cache */
    lru_remove((LRUCache *)ns->search_cache, filename);

    /* Clean up ACL for this file (swap-with-last, then fix the moved index) */
    int aidx = acl_index(ns, filename);
    if (aidx >= 0) {
        FileACL *acl = &ns->file_acls[aidx];
        for (int k = 0; k < acl->read_count; k++) free(acl->read_users[k]);
        for (int k = 0; k < acl->write_count; k++) free(acl->write_users[k]);
        free(acl->read_users);
        free(acl->write_users);

        hashmap_remove((HashMap *)ns->acl_map, filename);
        int last = ns->acl_count - 1;
        if (aidx != last) {
            ns->file_acls[aidx] = ns->file_acls[last];
            acl_index_set(ns, ns->file_acls[aidx].filename, aidx);
        }
        ns->acl_count--;
        LOG_INFO("NAMESERVER", "ACL cleaned up for deleted file: %s", filename);
    }

    /* Remove location (swap-with-last, then fix the moved index) */
    hashmap_remove((HashMap *)ns->file_locations_map, filename);
    int last = ns->file_count - 1;
    if (idx != last) {
        ns->file_locations[idx] = ns->file_locations[last];
        location_index_set(ns, ns->file_locations[idx].filename, idx);
    }
    ns->file_count--;

    pthread_mutex_unlock(&ns->state_lock);
    LOG_INFO("NAMESERVER", "File deleted from registry: %s", filename);
    return 0;
}

int nameserver_list_files(NameServerState *ns, const char *username, uint8_t flags,
                         char *output_buffer, size_t max_len) {
    /* flags: 0x01 = -a (all files), 0x02 = -l (detailed) */
    size_t offset = 0;
    int file_printed = 0;

    pthread_mutex_lock(&ns->state_lock);

    if (flags & 0x02) {
        offset += snprintf(output_buffer + offset, max_len - offset,
                         "---------------------------------------------------------\n");
        offset += snprintf(output_buffer + offset, max_len - offset,
                         "|  Filename  | Words | Chars | Last Access Time | Owner |\n");
        offset += snprintf(output_buffer + offset, max_len - offset,
                         "|------------|-------|-------|------------------|-------|\n");
    }

    for (int i = 0; i < ns->file_count; i++) {
        if (!(flags & 0x01)) {
            if (nameserver_check_access(ns, ns->file_locations[i].filename, username, 0) != 0) {
                continue;
            }
        }

        if (offset >= max_len - 512) break;

        if (flags & 0x02) {
            char owner[256] = "unknown";

            FileACL *acl = find_acl(ns, ns->file_locations[i].filename);
            if (acl) {
                strncpy(owner, acl->owner, sizeof(owner) - 1);
                owner[sizeof(owner) - 1] = '\0';
            }

            char info_request[1024];
            char metadata_response[2048];
            snprintf(info_request, sizeof(info_request), "INFO|%s|%s",
                     username, ns->file_locations[i].filename);

            int got_meta = 0;
            if (ss_request(ns->file_locations[i].ss_ip, ns->file_locations[i].ss_port,
                           info_request, metadata_response, sizeof(metadata_response)) > 0 &&
                strncmp(metadata_response, "OK|", 3) == 0) {
                char *meta_str = metadata_response + 3;
                int word_count = 0, char_count = 0;
                char accessed_time[32] = "N/A";

                char *words_ptr = strstr(meta_str, "Words:");
                char *chars_ptr = strstr(meta_str, "Chars:");
                char *owner_ptr = strstr(meta_str, "Owner:");
                char *accessed_ptr = strstr(meta_str, "Accessed:");

                if (words_ptr) sscanf(words_ptr, "Words:%d", &word_count);
                if (chars_ptr) sscanf(chars_ptr, "Chars:%d", &char_count);
                if (owner_ptr) {
                    char temp_owner[256];
                    if (sscanf(owner_ptr, "Owner:%255[^|]", temp_owner) == 1) {
                        strncpy(owner, temp_owner, sizeof(owner) - 1);
                        owner[sizeof(owner) - 1] = '\0';
                    }
                }
                if (accessed_ptr) {
                    long accessed_ts = 0;
                    sscanf(accessed_ptr, "Accessed:%ld", &accessed_ts);
                    time_t acc_time = (time_t)accessed_ts;
                    struct tm *tm_info = localtime(&acc_time);
                    strftime(accessed_time, sizeof(accessed_time), "%Y-%m-%d %H:%M", tm_info);
                }

                offset += snprintf(output_buffer + offset, max_len - offset,
                                 "| %-10s | %5d | %5d | %16s | %-5s |\n",
                                 ns->file_locations[i].filename,
                                 word_count, char_count, accessed_time, owner);
                got_meta = 1;
            }

            if (!got_meta) {
                offset += snprintf(output_buffer + offset, max_len - offset,
                                 "| %-10s | %5s | %5s | %16s | %-5s |\n",
                                 ns->file_locations[i].filename,
                                 "N/A", "N/A", "N/A", owner);
            }
        } else {
            offset += snprintf(output_buffer + offset, max_len - offset,
                             "--> %s\n", ns->file_locations[i].filename);
        }
        file_printed++;
    }

    if (flags & 0x02) {
        offset += snprintf(output_buffer + offset, max_len - offset,
                         "---------------------------------------------------------\n");
    }

    if (file_printed == 0) {
        snprintf(output_buffer, max_len, "No files found\n");
    }

    pthread_mutex_unlock(&ns->state_lock);
    LOG_INFO("NAMESERVER", "Listed %d files for user %s (flags: 0x%02x)",
             file_printed, username, flags);
    return file_printed;
}

/* ============================================================
 * Client registry
 * ============================================================ */

int nameserver_register_client(NameServerState *ns, const char *username) {
    pthread_mutex_lock(&ns->state_lock);

    for (int i = 0; i < ns->user_count; i++) {
        if (strcmp(ns->connected_users[i], username) == 0) {
            pthread_mutex_unlock(&ns->state_lock);
            LOG_INFO("NAMESERVER", "User already registered: %s", username);
            return 0;
        }
    }

    if (ns->user_count >= ns->user_capacity) {
        int new_capacity = ns->user_capacity * 2;
        char **grown = (char **)realloc(ns->connected_users, new_capacity * sizeof(char *));
        if (!grown) {
            pthread_mutex_unlock(&ns->state_lock);
            LOG_ERROR("NAMESERVER", "Failed to grow user array");
            return -1;
        }
        ns->connected_users = grown;
        ns->user_capacity = new_capacity;
    }

    ns->connected_users[ns->user_count] = strdup(username);
    if (!ns->connected_users[ns->user_count]) {
        pthread_mutex_unlock(&ns->state_lock);
        return -1;
    }
    ns->user_count++;

    LOG_INFO("NAMESERVER", "Registered client user: %s (total: %d)", username, ns->user_count);
    pthread_mutex_unlock(&ns->state_lock);
    return 0;
}

int nameserver_deregister_client(NameServerState *ns, const char *username) {
    pthread_mutex_lock(&ns->state_lock);
    for (int i = 0; i < ns->user_count; i++) {
        if (strcmp(ns->connected_users[i], username) == 0) {
            free(ns->connected_users[i]);
            for (int j = i; j < ns->user_count - 1; j++) {
                ns->connected_users[j] = ns->connected_users[j + 1];
            }
            ns->user_count--;
            pthread_mutex_unlock(&ns->state_lock);
            LOG_INFO("NAMESERVER", "Deregistered client user: %s", username);
            return 0;
        }
    }
    pthread_mutex_unlock(&ns->state_lock);
    return -1;
}

/* ============================================================
 * Access control
 * ============================================================ */

int nameserver_create_acl(NameServerState *ns, const char *filename, const char *owner) {
    pthread_mutex_lock(&ns->state_lock);

    if (acl_index(ns, filename) >= 0) {
        pthread_mutex_unlock(&ns->state_lock);
        return 0; /* ACL already exists */
    }

    if (ns->acl_count >= ns->acl_capacity) {
        int new_capacity = ns->acl_capacity * 2;
        FileACL *grown = (FileACL *)realloc(ns->file_acls, new_capacity * sizeof(FileACL));
        if (!grown) {
            pthread_mutex_unlock(&ns->state_lock);
            LOG_ERROR("NAMESERVER", "Failed to grow ACL array");
            return -1;
        }
        ns->file_acls = grown;
        ns->acl_capacity = new_capacity;
    }

    FileACL *acl = &ns->file_acls[ns->acl_count];
    memset(acl, 0, sizeof(*acl));
    strncpy(acl->filename, filename, sizeof(acl->filename) - 1);
    strncpy(acl->owner, owner, sizeof(acl->owner) - 1);

    /* Owner gets full access by default */
    user_array_append(&acl->read_users, &acl->read_count, &acl->read_capacity, owner);
    user_array_append(&acl->write_users, &acl->write_count, &acl->write_capacity, owner);

    acl_index_set(ns, filename, ns->acl_count);
    ns->acl_count++;

    pthread_mutex_unlock(&ns->state_lock);
    LOG_INFO("NAMESERVER", "Created ACL for file %s (owner: %s)", filename, owner);
    return 0;
}

int nameserver_check_access(NameServerState *ns, const char *filename,
                           const char *username, uint8_t write_access) {
    pthread_mutex_lock(&ns->state_lock);

    FileACL *acl = find_acl(ns, filename);

    if (!acl) {
        /* No ACL - try to restore one from the file's stored metadata */
        LOG_INFO("NAMESERVER", "No ACL found for file: %s, attempting to create from metadata", filename);

        FileLocation *loc = find_location(ns, filename);
        if (loc) {
            char ss_ip[16];
            uint16_t ss_port = loc->ss_port;
            strncpy(ss_ip, loc->ss_ip, sizeof(ss_ip) - 1);
            ss_ip[sizeof(ss_ip) - 1] = '\0';

            char info_request[1024];
            char metadata_response[2048];
            snprintf(info_request, sizeof(info_request), "INFO|system|%s", filename);
            if (ss_request(ss_ip, ss_port, info_request,
                           metadata_response, sizeof(metadata_response)) > 0 &&
                strncmp(metadata_response, "OK|", 3) == 0) {
                char *owner_ptr = strstr(metadata_response, "Owner:");
                char owner[256];
                if (owner_ptr && sscanf(owner_ptr, "Owner:%255[^|]", owner) == 1) {
                    nameserver_create_acl(ns, filename, owner);
                    acl = find_acl(ns, filename);
                    LOG_INFO("NAMESERVER", "Created ACL for file %s (owner: %s) on first access",
                             filename, owner);
                }
            }
        }

        if (!acl) {
            pthread_mutex_unlock(&ns->state_lock);
            LOG_WARNING("NAMESERVER", "Could not create ACL for file: %s, denying access to %s",
                        filename, username);
            return -1;
        }
    }

    /* Owner has full access */
    if (strcmp(acl->owner, username) == 0) {
        pthread_mutex_unlock(&ns->state_lock);
        return 0;
    }

    int allowed;
    if (write_access) {
        allowed = user_array_contains(acl->write_users, acl->write_count, username);
    } else {
        allowed = user_array_contains(acl->read_users, acl->read_count, username);
    }

    pthread_mutex_unlock(&ns->state_lock);

    if (!allowed) {
        LOG_WARNING("NAMESERVER", "%s access denied for %s to file %s",
                    write_access ? "Write" : "Read", username, filename);
        return -1;
    }
    return 0;
}

int nameserver_add_access(NameServerState *ns, const char *filename,
                         const char *username, uint8_t write_access) {
    pthread_mutex_lock(&ns->state_lock);

    FileACL *acl = find_acl(ns, filename);
    if (!acl) {
        pthread_mutex_unlock(&ns->state_lock);
        LOG_ERROR("NAMESERVER", "No ACL found for file: %s", filename);
        return -1;
    }

    if (write_access) {
        if (!user_array_contains(acl->write_users, acl->write_count, username)) {
            user_array_append(&acl->write_users, &acl->write_count, &acl->write_capacity, username);
        }
        /* Write implies read */
        if (!user_array_contains(acl->read_users, acl->read_count, username)) {
            user_array_append(&acl->read_users, &acl->read_count, &acl->read_capacity, username);
        }
        LOG_INFO("NAMESERVER", "Added write access for %s to file %s", username, filename);
    } else {
        if (!user_array_contains(acl->read_users, acl->read_count, username)) {
            user_array_append(&acl->read_users, &acl->read_count, &acl->read_capacity, username);
        }
        LOG_INFO("NAMESERVER", "Added read-only access for %s to file %s", username, filename);
    }

    pthread_mutex_unlock(&ns->state_lock);
    return 0;
}

int nameserver_remove_access(NameServerState *ns, const char *filename,
                            const char *username) {
    pthread_mutex_lock(&ns->state_lock);

    FileACL *acl = find_acl(ns, filename);
    if (!acl) {
        pthread_mutex_unlock(&ns->state_lock);
        LOG_ERROR("NAMESERVER", "No ACL found for file: %s", filename);
        return -1;
    }

    if (strcmp(acl->owner, username) == 0) {
        pthread_mutex_unlock(&ns->state_lock);
        LOG_ERROR("NAMESERVER", "Cannot remove owner's access");
        return -1;
    }

    user_array_remove(acl->read_users, &acl->read_count, username);
    user_array_remove(acl->write_users, &acl->write_count, username);

    pthread_mutex_unlock(&ns->state_lock);
    LOG_INFO("NAMESERVER", "Removed access for %s from file %s", username, filename);
    return 0;
}

/* ============================================================
 * Shared command-processing helpers
 * ============================================================ */

/* Authorize the user for the file and copy out its storage server
 * coordinates. Consolidates the check-access -> lookup -> copy-SS-info
 * sequence that used to be duplicated across every command handler.
 * On failure, fills *err/errmsg for the caller to report. */
static int authorize_and_locate(NameServerState *ns, const char *filename,
                                const char *username, uint8_t write_access,
                                char *ss_ip, uint16_t *ss_port, char *ss_id,
                                ErrorCode *err, const char **errmsg) {
    if (nameserver_check_access(ns, filename, username, write_access) != 0) {
        *err = ERR_ACCESS_DENIED;
        *errmsg = "Access denied";
        return -1;
    }

    pthread_mutex_lock(&ns->state_lock);
    FileLocation *loc = find_location(ns, filename);
    if (!loc) {
        pthread_mutex_unlock(&ns->state_lock);
        *err = ERR_FILE_NOT_FOUND;
        *errmsg = "File not found";
        return -1;
    }
    /* Fault tolerance: fall back to the replica when the primary is down,
     * and report the SS id the client is actually being sent to. */
    if (resolve_live_location(ns, loc, ss_ip, ss_port) != 0) {
        pthread_mutex_unlock(&ns->state_lock);
        *err = ERR_STORAGE_SERVER_DOWN;
        *errmsg = "No live storage server holds this file";
        return -1;
    }
    if (ss_id) {
        const char *serving_id = (*ss_port == loc->ss_port &&
                                  strcmp(ss_ip, loc->ss_ip) == 0)
                                     ? loc->ss_id : loc->replica_ss_id;
        strncpy(ss_id, serving_id, 63);
        ss_id[63] = '\0';
    }
    pthread_mutex_unlock(&ns->state_lock);

    /* Warm the LRU cache through the normal lookup path */
    char tmp_ip[16];
    uint16_t tmp_port;
    nameserver_file_lookup(ns, filename, tmp_ip, &tmp_port);

    return 0;
}

/* Authorize + locate + reply with the "OK:ip:port:ss_id" redirect that
 * tells the client which storage server to contact directly. */
static int authorize_and_redirect(NameServerState *ns, int client_socket,
                                  const ClientRequest *req, uint8_t write_access,
                                  const char *purpose) {
    char ss_ip[16], ss_id[64];
    uint16_t ss_port;
    ErrorCode err;
    const char *errmsg;

    if (authorize_and_locate(ns, req->filename, req->username, write_access,
                             ss_ip, &ss_port, ss_id, &err, &errmsg) != 0) {
        LOG_ERROR("NAMESERVER", "%s failed for user %s, file %s: %s",
                  purpose, req->username, req->filename, errmsg);
        send_error_response(client_socket, err, errmsg);
        return -1;
    }

    char response[256];
    snprintf(response, sizeof(response), "OK:%s:%d:%s\n", ss_ip, ss_port, ss_id);
    LOG_INFO("NAMESERVER", "Directing client to SS %s at %s:%d for %s",
             ss_id, ss_ip, ss_port, purpose);
    send_message(client_socket, response, strlen(response));
    return 0;
}

/* Authorize + locate + relay a pipe-delimited command to the storage
 * server on the client's behalf, forwarding the SS response verbatim.
 * Used for operations where the NM acts as the middleman. */
static int authorize_and_relay(NameServerState *ns, int client_socket,
                               const ClientRequest *req, uint8_t write_access,
                               const char *ss_command, const char *purpose,
                               char *ss_response, size_t ss_response_len) {
    char ss_ip[16];
    uint16_t ss_port;
    ErrorCode err;
    const char *errmsg;

    if (authorize_and_locate(ns, req->filename, req->username, write_access,
                             ss_ip, &ss_port, NULL, &err, &errmsg) != 0) {
        LOG_ERROR("NAMESERVER", "%s failed for user %s, file %s: %s",
                  purpose, req->username, req->filename, errmsg);
        send_error_response(client_socket, err, errmsg);
        return -1;
    }

    if (ss_request(ss_ip, ss_port, ss_command, ss_response, ss_response_len) < 0) {
        LOG_ERROR("NAMESERVER", "Storage server unreachable for %s", purpose);
        send_error_response(client_socket, ERR_STORAGE_SERVER_DOWN, "Storage server unavailable");
        return -1;
    }

    send_message(client_socket, ss_response, strlen(ss_response));
    return (strncmp(ss_response, "OK", 2) == 0) ? 0 : -1;
}

/* ============================================================
 * Command handlers
 * ============================================================ */

int process_view_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing VIEW command for user %s (flags: 0x%02x)",
             req->username, req->flags);

    char output[8192];
    int file_count = nameserver_list_files(ns, req->username, req->flags, output, sizeof(output));

    if (file_count < 0) {
        LOG_ERROR("NAMESERVER", "Failed to list files for user %s", req->username);
        send_error_response(client_socket, ERR_INTERNAL_ERROR, "Failed to list files");
        return -1;
    }

    LOG_INFO("NAMESERVER", "Sending %d files to user %s", file_count, req->username);
    send_message(client_socket, output, strlen(output));
    return 0;
}

int process_read_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing READ command for user %s, file: %s", req->username, req->filename);
    return authorize_and_redirect(ns, client_socket, req, 0, "READ");
}

int process_write_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing WRITE command for user %s, file: %s", req->username, req->filename);
    return authorize_and_redirect(ns, client_socket, req, 1, "WRITE");
}

int process_undo_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing UNDO command for user %s, file: %s", req->username, req->filename);
    return authorize_and_redirect(ns, client_socket, req, 1, "UNDO");
}

int process_stream_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing STREAM command for user %s, file: %s", req->username, req->filename);
    return authorize_and_redirect(ns, client_socket, req, 0, "STREAM");
}

int process_create_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing CREATE command for user %s, file: %s", req->username, req->filename);

    if (!is_valid_name_component(req->filename)) {
        send_error_response(client_socket, ERR_INVALID_COMMAND, "Invalid filename");
        return -1;
    }

    pthread_mutex_lock(&ns->state_lock);

    if (location_index(ns, req->filename) >= 0) {
        pthread_mutex_unlock(&ns->state_lock);
        LOG_ERROR("NAMESERVER", "File already exists: %s", req->filename);
        send_error_response(client_socket, ERR_FILE_EXISTS, "File already exists");
        return -1;
    }

    /* Select first active storage server */
    char ss_ip[16] = {0};
    char ss_id[64] = {0};
    uint16_t ss_port = 0;
    for (int i = 0; i < ns->ss_count; i++) {
        if (ns->storage_servers[i].is_active) {
            strncpy(ss_ip, ns->storage_servers[i].ip, sizeof(ss_ip) - 1);
            strncpy(ss_id, ns->storage_servers[i].ss_id, sizeof(ss_id) - 1);
            ss_port = ns->storage_servers[i].client_port;
            break;
        }
    }
    pthread_mutex_unlock(&ns->state_lock);

    if (ss_port == 0) {
        LOG_ERROR("NAMESERVER", "No active storage servers");
        send_error_response(client_socket, ERR_STORAGE_SERVER_DOWN, "No active storage servers");
        return -1;
    }

    /* Forward CREATE to the storage server; only register the file in the
     * NM's tables after the SS confirms the physical create succeeded, so
     * an SS failure cannot leave a phantom registry entry. */
    char ss_cmd[1024];
    char ss_response[1024];
    snprintf(ss_cmd, sizeof(ss_cmd), "CREATE|%s|%s", req->username, req->filename);
    if (ss_request(ss_ip, ss_port, ss_cmd, ss_response, sizeof(ss_response)) < 0) {
        send_error_response(client_socket, ERR_STORAGE_SERVER_DOWN, "Storage server unavailable");
        return -1;
    }

    if (strncmp(ss_response, "OK", 2) != 0) {
        send_error_response(client_socket, ERR_FILE_EXISTS, "File already exists or creation failed");
        return -1;
    }

    if (nameserver_create_file(ns, req->filename, req->username, ss_id) != 0) {
        send_error_response(client_socket, ERR_INTERNAL_ERROR, "Failed to register file");
        return -1;
    }

    send_success_response(client_socket, "File created successfully");
    return 0;
}

int process_delete_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing DELETE command for user %s, file: %s", req->username, req->filename);

    char ss_ip[16] = {0};
    uint16_t ss_port = 0;

    pthread_mutex_lock(&ns->state_lock);

    FileACL *acl = find_acl(ns, req->filename);
    if (!acl || strcmp(acl->owner, req->username) != 0) {
        pthread_mutex_unlock(&ns->state_lock);
        LOG_ERROR("NAMESERVER", "DELETE denied: user %s is not the owner of file %s",
                  req->username, req->filename);
        send_error_response(client_socket, ERR_PERMISSION_DENIED,
                            "Only the file owner can delete the file");
        return -1;
    }

    FileLocation *loc = find_location(ns, req->filename);
    if (!loc) {
        pthread_mutex_unlock(&ns->state_lock);
        send_error_response(client_socket, ERR_FILE_NOT_FOUND, "File not found");
        return -1;
    }
    strncpy(ss_ip, loc->ss_ip, sizeof(ss_ip) - 1);
    ss_port = loc->ss_port;

    pthread_mutex_unlock(&ns->state_lock);

    /* Physically delete on the storage server FIRST; only forget the file
     * in the registry after the SS confirms. If the SS is down or fails,
     * the NM keeps its (correct) view that the file still exists. */
    char ss_cmd[1024];
    char ss_response[1024];
    snprintf(ss_cmd, sizeof(ss_cmd), "DELETE|%s|%s", req->username, req->filename);
    if (ss_request(ss_ip, ss_port, ss_cmd, ss_response, sizeof(ss_response)) < 0) {
        send_error_response(client_socket, ERR_STORAGE_SERVER_DOWN, "Storage server unavailable");
        return -1;
    }

    if (strncmp(ss_response, "OK", 2) != 0) {
        send_error_response(client_socket, ERR_INTERNAL_ERROR, "Failed to delete file on storage server");
        return -1;
    }

    if (nameserver_delete_file(ns, req->filename) != 0) {
        send_error_response(client_socket, ERR_INTERNAL_ERROR, "Failed to remove file from registry");
        return -1;
    }

    send_success_response(client_socket, "File deleted successfully");
    return 0;
}

int process_info_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing INFO command for user %s, file: %s", req->username, req->filename);

    char ss_ip[16];
    uint16_t ss_port;
    ErrorCode err;
    const char *errmsg;

    if (authorize_and_locate(ns, req->filename, req->username, 0,
                             ss_ip, &ss_port, NULL, &err, &errmsg) != 0) {
        send_error_response(client_socket, err, errmsg);
        return -1;
    }

    /* Per the spec, INFO is handled by the NM directly: fetch metadata from
     * the SS, combine with access rights from the ACL, reply with the full
     * report. */
    char ss_cmd[1024];
    char metadata[2048];
    snprintf(ss_cmd, sizeof(ss_cmd), "INFO|%s|%s", req->username, req->filename);
    if (ss_request(ss_ip, ss_port, ss_cmd, metadata, sizeof(metadata)) < 0 ||
        strncmp(metadata, "OK|", 3) != 0) {
        send_error_response(client_socket, ERR_STORAGE_SERVER_DOWN, "Failed to get file metadata");
        return -1;
    }

    /* Parse "OK|Size:X|Words:Y|Chars:Z|Owner:o|Created:c|Modified:m|Accessed:a" */
    unsigned long size = 0;
    unsigned int words = 0, chars = 0;
    char owner[256] = "unknown";
    long created = 0, modified = 0, accessed = 0;

    char *saveptr;
    char *token = strtok_r(metadata + 3, "|", &saveptr);
    while (token) {
        if (strncmp(token, "Size:", 5) == 0) size = strtoul(token + 5, NULL, 10);
        else if (strncmp(token, "Words:", 6) == 0) words = (unsigned int)atoi(token + 6);
        else if (strncmp(token, "Chars:", 6) == 0) chars = (unsigned int)atoi(token + 6);
        else if (strncmp(token, "Owner:", 6) == 0) {
            strncpy(owner, token + 6, sizeof(owner) - 1);
            owner[sizeof(owner) - 1] = '\0';
        }
        else if (strncmp(token, "Created:", 8) == 0) created = atol(token + 8);
        else if (strncmp(token, "Modified:", 9) == 0) modified = atol(token + 9);
        else if (strncmp(token, "Accessed:", 9) == 0) accessed = atol(token + 9);
        token = strtok_r(NULL, "|", &saveptr);
    }

    char created_str[64] = "N/A", modified_str[64] = "N/A", accessed_str[64] = "N/A";
    struct tm tm_buf;
    if (created > 0) {
        time_t t = (time_t)created;
        strftime(created_str, sizeof(created_str), "%Y-%m-%d %H:%M:%S", localtime_r(&t, &tm_buf));
    }
    if (modified > 0) {
        time_t t = (time_t)modified;
        strftime(modified_str, sizeof(modified_str), "%Y-%m-%d %H:%M:%S", localtime_r(&t, &tm_buf));
    }
    if (accessed > 0) {
        time_t t = (time_t)accessed;
        strftime(accessed_str, sizeof(accessed_str), "%Y-%m-%d %H:%M:%S", localtime_r(&t, &tm_buf));
    }

    char output[4096];
    size_t off = 0;
    off += snprintf(output + off, sizeof(output) - off,
                    "\n=== File Information: %s ===\n"
                    "Owner:           %s\n"
                    "File Size:       %lu bytes\n"
                    "Word Count:      %u\n"
                    "Character Count: %u\n"
                    "Created:         %s\n"
                    "Last Modified:   %s\n"
                    "Last Accessed:   %s\n",
                    req->filename, owner, size, words, chars,
                    created_str, modified_str, accessed_str);

    /* Access rights from the ACL */
    pthread_mutex_lock(&ns->state_lock);
    FileACL *acl = find_acl(ns, req->filename);
    if (acl) {
        off += snprintf(output + off, sizeof(output) - off, "Read Access:    ");
        for (int i = 0; i < acl->read_count && off < sizeof(output) - 300; i++) {
            off += snprintf(output + off, sizeof(output) - off, " %s", acl->read_users[i]);
        }
        off += snprintf(output + off, sizeof(output) - off, "\nWrite Access:   ");
        for (int i = 0; i < acl->write_count && off < sizeof(output) - 300; i++) {
            off += snprintf(output + off, sizeof(output) - off, " %s", acl->write_users[i]);
        }
        off += snprintf(output + off, sizeof(output) - off, "\n");
    }
    pthread_mutex_unlock(&ns->state_lock);

    off += snprintf(output + off, sizeof(output) - off, "=====================================\n");

    send_message(client_socket, output, strlen(output));
    return 0;
}

/* Shell-quote content for safe embedding in single quotes: ' -> '\'' */
static char* shell_single_quote(const char *content) {
    size_t len = strlen(content);
    /* Worst case each char becomes 4 chars, plus surrounding quotes + NUL */
    char *quoted = (char *)malloc(len * 4 + 3);
    if (!quoted) return NULL;

    char *out = quoted;
    *out++ = '\'';
    for (size_t i = 0; i < len; i++) {
        if (content[i] == '\'') {
            memcpy(out, "'\\''", 4);
            out += 4;
        } else {
            *out++ = content[i];
        }
    }
    *out++ = '\'';
    *out = '\0';
    return quoted;
}

int process_exec_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing EXEC command for user %s, file: %s", req->username, req->filename);

    char ss_ip[16];
    uint16_t ss_port;
    ErrorCode err;
    const char *errmsg;

    if (authorize_and_locate(ns, req->filename, req->username, 0,
                             ss_ip, &ss_port, NULL, &err, &errmsg) != 0) {
        send_error_response(client_socket, err, errmsg);
        return -1;
    }

    /* Fetch the file content from the storage server */
    char ss_cmd[1024];
    snprintf(ss_cmd, sizeof(ss_cmd), "READ|%s|%s", req->username, req->filename);

    char *content = (char *)calloc(1, MAX_BUFFER_SIZE);
    if (!content) {
        send_error_response(client_socket, ERR_INTERNAL_ERROR, "Memory allocation failed");
        return -1;
    }

    if (ss_request(ss_ip, ss_port, ss_cmd, content, MAX_BUFFER_SIZE) < 0 ||
        strncmp(content, "OK|", 3) != 0) {
        free(content);
        send_error_response(client_socket, ERR_STORAGE_SERVER_DOWN, "Failed to fetch file content");
        return -1;
    }

    /* SECURITY NOTE: EXEC deliberately runs user-controlled file content as
     * shell commands - that is the assignment's specification ("executing
     * the file content as shell commands... execution must happen on the
     * name server"). It is inherently dangerous and must never be exposed
     * outside a trusted environment. We at least bound the damage with a
     * hard timeout so a runaway command cannot wedge the Name Server. */
    char *quoted = shell_single_quote(content + 3);
    free(content);
    if (!quoted) {
        send_error_response(client_socket, ERR_INTERNAL_ERROR, "Memory allocation failed");
        return -1;
    }

    size_t wrapped_len = strlen(quoted) + 64;
    char *wrapped = (char *)malloc(wrapped_len);
    if (!wrapped) {
        free(quoted);
        send_error_response(client_socket, ERR_INTERNAL_ERROR, "Memory allocation failed");
        return -1;
    }
    snprintf(wrapped, wrapped_len, "timeout %d sh -c %s 2>&1", EXEC_TIMEOUT_SEC, quoted);
    free(quoted);

    LOG_INFO("NAMESERVER", "Executing file %s on Name Server (timeout %ds) for user %s",
             req->filename, EXEC_TIMEOUT_SEC, req->username);

    FILE *pipe = popen(wrapped, "r");
    free(wrapped);
    if (!pipe) {
        send_error_response(client_socket, ERR_INTERNAL_ERROR, "Failed to execute command");
        return -1;
    }

    char *exec_output = (char *)malloc(MAX_BUFFER_SIZE);
    if (!exec_output) {
        pclose(pipe);
        send_error_response(client_socket, ERR_INTERNAL_ERROR, "Memory allocation failed");
        return -1;
    }
    size_t out_len = fread(exec_output, 1, MAX_BUFFER_SIZE - 1, pipe);
    exec_output[out_len] = '\0';
    int status = pclose(pipe);

    if (out_len == 0) {
        snprintf(exec_output, MAX_BUFFER_SIZE, "(no output, exit status %d)\n", status);
        out_len = strlen(exec_output);
    }

    /* Pipe the output as-is to the client */
    send_message(client_socket, exec_output, out_len);
    free(exec_output);

    LOG_INFO("NAMESERVER", "EXEC completed for file %s (output: %zu bytes)", req->filename, out_len);
    return 0;
}

int process_add_access_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing ADD_ACCESS command for user %s", req->username);

    /* Parse extra_data: "target_username,w" or "target_username,r" */
    char target_user[256];
    uint8_t write_access = 0;

    const char *comma = strchr(req->extra_data, ',');
    if (comma) {
        size_t username_len = comma - req->extra_data;
        if (username_len >= sizeof(target_user)) username_len = sizeof(target_user) - 1;
        memcpy(target_user, req->extra_data, username_len);
        target_user[username_len] = '\0';

        if (comma[1] == 'w' || comma[1] == 'W') {
            write_access = 1;
        }
    } else {
        strncpy(target_user, req->extra_data, sizeof(target_user) - 1);
        target_user[sizeof(target_user) - 1] = '\0';
        write_access = 0;
    }

    pthread_mutex_lock(&ns->state_lock);
    FileACL *acl = find_acl(ns, req->filename);
    int is_owner = acl && strcmp(acl->owner, req->username) == 0;
    pthread_mutex_unlock(&ns->state_lock);

    if (!acl) {
        LOG_ERROR("NAMESERVER", "No ACL found for file: %s", req->filename);
        send_error_response(client_socket, ERR_FILE_NOT_FOUND, "File not found");
        return -1;
    }

    if (!is_owner) {
        LOG_ERROR("NAMESERVER", "Only owner can modify access for file: %s", req->filename);
        send_error_response(client_socket, ERR_PERMISSION_DENIED, "Permission denied");
        return -1;
    }

    if (nameserver_add_access(ns, req->filename, target_user, write_access) != 0) {
        send_error_response(client_socket, ERR_INTERNAL_ERROR, "Failed to add access");
        return -1;
    }

    send_success_response(client_socket, "Access granted");
    return 0;
}

int process_rem_access_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing REM_ACCESS command for user %s", req->username);

    const char *target_user = req->extra_data;

    pthread_mutex_lock(&ns->state_lock);
    FileACL *acl = find_acl(ns, req->filename);
    int is_owner = acl && strcmp(acl->owner, req->username) == 0;
    pthread_mutex_unlock(&ns->state_lock);

    if (!acl) {
        LOG_ERROR("NAMESERVER", "No ACL found for file: %s", req->filename);
        send_error_response(client_socket, ERR_FILE_NOT_FOUND, "File not found");
        return -1;
    }

    if (!is_owner) {
        LOG_ERROR("NAMESERVER", "Only owner can modify access for file: %s", req->filename);
        send_error_response(client_socket, ERR_PERMISSION_DENIED, "Permission denied");
        return -1;
    }

    if (nameserver_remove_access(ns, req->filename, target_user) != 0) {
        send_error_response(client_socket, ERR_INTERNAL_ERROR, "Failed to remove access");
        return -1;
    }

    send_success_response(client_socket, "Access removed");
    return 0;
}

int process_createfolder_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing CREATEFOLDER command for user %s, folder: %s",
             req->username, req->filename);

    const char *foldername = req->filename;

    if (!is_valid_name_component(foldername)) {
        send_error_response(client_socket, ERR_INVALID_COMMAND, "Invalid folder name");
        return -1;
    }

    /* Select first active storage server */
    char ss_ip[16] = {0};
    uint16_t ss_port = 0;
    pthread_mutex_lock(&ns->state_lock);
    for (int i = 0; i < ns->ss_count; i++) {
        if (ns->storage_servers[i].is_active) {
            strncpy(ss_ip, ns->storage_servers[i].ip, sizeof(ss_ip) - 1);
            ss_port = ns->storage_servers[i].client_port;
            break;
        }
    }
    pthread_mutex_unlock(&ns->state_lock);

    if (ss_port == 0) {
        LOG_ERROR("NAMESERVER", "No active storage servers");
        send_error_response(client_socket, ERR_STORAGE_SERVER_DOWN, "No active storage servers");
        return -1;
    }

    char ss_cmd[1024];
    char ss_response[1024];
    snprintf(ss_cmd, sizeof(ss_cmd), "CREATEFOLDER|%s|%s", req->username, foldername);
    if (ss_request(ss_ip, ss_port, ss_cmd, ss_response, sizeof(ss_response)) < 0) {
        send_error_response(client_socket, ERR_STORAGE_SERVER_DOWN, "Storage server unavailable");
        return -1;
    }

    send_message(client_socket, ss_response, strlen(ss_response));
    if (strncmp(ss_response, "OK", 2) == 0) {
        LOG_INFO("NAMESERVER", "Folder %s created successfully", foldername);
        return 0;
    }
    LOG_ERROR("NAMESERVER", "Failed to create folder: %s", foldername);
    return -1;
}

int process_move_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing MOVE command for user %s, file: %s to folder: %s",
             req->username, req->filename, req->extra_data);

    const char *foldername = req->extra_data;

    if (!is_valid_name_component(foldername) && strcmp(foldername, ".") != 0) {
        send_error_response(client_socket, ERR_INVALID_COMMAND, "Invalid folder name");
        return -1;
    }

    char ss_cmd[3072];
    char ss_response[1024];
    snprintf(ss_cmd, sizeof(ss_cmd), "MOVE|%s|%s|%s", req->username, req->filename, foldername);

    if (authorize_and_relay(ns, client_socket, req, 1, ss_cmd, "MOVE",
                            ss_response, sizeof(ss_response)) == 0) {
        /* Track the folder in the registry */
        pthread_mutex_lock(&ns->state_lock);
        FileLocation *loc = find_location(ns, req->filename);
        if (loc) {
            strncpy(loc->folder_path, foldername, sizeof(loc->folder_path) - 1);
            loc->folder_path[sizeof(loc->folder_path) - 1] = '\0';
        }
        pthread_mutex_unlock(&ns->state_lock);
        LOG_INFO("NAMESERVER", "File %s moved to folder %s successfully", req->filename, foldername);
        return 0;
    }
    return -1;
}

int process_viewfolder_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing VIEWFOLDER command for user %s, folder: %s",
             req->username, req->filename);

    const char *foldername = req->filename;

    char output[8192];
    size_t offset = 0;
    int file_count = 0;

    offset += snprintf(output + offset, sizeof(output) - offset,
                      "Files in folder '%s':\n", foldername);

    pthread_mutex_lock(&ns->state_lock);
    for (int i = 0; i < ns->file_count; i++) {
        if (strcmp(ns->file_locations[i].folder_path, foldername) == 0) {
            if (nameserver_check_access(ns, ns->file_locations[i].filename, req->username, 0) == 0) {
                if (offset >= sizeof(output) - 600) break;
                offset += snprintf(output + offset, sizeof(output) - offset,
                                 "--> %s\n", ns->file_locations[i].filename);
                file_count++;
            }
        }
    }
    pthread_mutex_unlock(&ns->state_lock);

    if (file_count == 0) {
        offset += snprintf(output + offset, sizeof(output) - offset,
                          "(No accessible files in this folder)\n");
    }

    send_message(client_socket, output, strlen(output));
    LOG_INFO("NAMESERVER", "Listed %d files in folder %s for user %s",
             file_count, foldername, req->username);
    return 0;
}

int process_checkpoint_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing CHECKPOINT command for user %s, file: %s, tag: %s",
             req->username, req->filename, req->extra_data);

    if (!is_valid_name_component(req->extra_data)) {
        send_error_response(client_socket, ERR_INVALID_COMMAND, "Invalid checkpoint tag");
        return -1;
    }

    char ss_cmd[3072];
    char ss_response[1024];
    snprintf(ss_cmd, sizeof(ss_cmd), "CHECKPOINT|%s|%s|%s",
             req->username, req->filename, req->extra_data);
    return authorize_and_relay(ns, client_socket, req, 1, ss_cmd, "CHECKPOINT",
                               ss_response, sizeof(ss_response));
}

int process_viewcheckpoint_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing VIEWCHECKPOINT command for user %s, file: %s, tag: %s",
             req->username, req->filename, req->extra_data);

    if (!is_valid_name_component(req->extra_data)) {
        send_error_response(client_socket, ERR_INVALID_COMMAND, "Invalid checkpoint tag");
        return -1;
    }

    char ss_cmd[3072];
    char ss_response[MAX_BUFFER_SIZE];
    snprintf(ss_cmd, sizeof(ss_cmd), "VIEWCHECKPOINT|%s|%s|%s",
             req->username, req->filename, req->extra_data);
    authorize_and_relay(ns, client_socket, req, 0, ss_cmd, "VIEWCHECKPOINT",
                        ss_response, sizeof(ss_response));
    return 0;
}

int process_revert_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing REVERT command for user %s, file: %s, tag: %s",
             req->username, req->filename, req->extra_data);

    if (!is_valid_name_component(req->extra_data)) {
        send_error_response(client_socket, ERR_INVALID_COMMAND, "Invalid checkpoint tag");
        return -1;
    }

    char ss_cmd[3072];
    char ss_response[1024];
    snprintf(ss_cmd, sizeof(ss_cmd), "REVERT|%s|%s|%s",
             req->username, req->filename, req->extra_data);
    return authorize_and_relay(ns, client_socket, req, 1, ss_cmd, "REVERT",
                               ss_response, sizeof(ss_response));
}

int process_listcheckpoints_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing LISTCHECKPOINTS command for user %s, file: %s",
             req->username, req->filename);

    char ss_cmd[3072];
    char ss_response[MAX_BUFFER_SIZE];
    snprintf(ss_cmd, sizeof(ss_cmd), "LISTCHECKPOINTS|%s|%s|", req->username, req->filename);
    authorize_and_relay(ns, client_socket, req, 0, ss_cmd, "LISTCHECKPOINTS",
                        ss_response, sizeof(ss_response));
    return 0;
}

int process_requestaccess_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing REQUESTACCESS command for user %s, file: %s",
             req->username, req->filename);

    const char *filename = req->filename;
    uint8_t write_access = (uint8_t)atoi(req->extra_data);

    pthread_mutex_lock(&ns->state_lock);

    if (location_index(ns, filename) < 0) {
        pthread_mutex_unlock(&ns->state_lock);
        LOG_ERROR("NAMESERVER", "File not found: %s", filename);
        send_error_response(client_socket, ERR_FILE_NOT_FOUND, "File not found");
        return -1;
    }

    if (nameserver_check_access(ns, filename, req->username, write_access) == 0) {
        pthread_mutex_unlock(&ns->state_lock);
        send_error_response(client_socket, ERR_INVALID_COMMAND, "You already have this level of access");
        return -1;
    }

    for (int i = 0; i < ns->request_count; i++) {
        if (strcmp(ns->access_requests[i].filename, filename) == 0 &&
            strcmp(ns->access_requests[i].requester, req->username) == 0 &&
            ns->access_requests[i].status == 0) {
            pthread_mutex_unlock(&ns->state_lock);
            send_error_response(client_socket, ERR_INVALID_COMMAND, "Request already pending");
            return -1;
        }
    }

    if (ns->request_count >= ns->request_capacity) {
        int new_capacity = ns->request_capacity * 2;
        AccessRequest *grown = realloc(ns->access_requests, new_capacity * sizeof(AccessRequest));
        if (!grown) {
            pthread_mutex_unlock(&ns->state_lock);
            LOG_ERROR("NAMESERVER", "Failed to expand access_requests array");
            send_error_response(client_socket, ERR_INTERNAL_ERROR, "Server memory error");
            return -1;
        }
        ns->access_requests = grown;
        ns->request_capacity = new_capacity;
    }

    AccessRequest *new_req = &ns->access_requests[ns->request_count];
    memset(new_req, 0, sizeof(*new_req));
    strncpy(new_req->filename, filename, sizeof(new_req->filename) - 1);
    strncpy(new_req->requester, req->username, sizeof(new_req->requester) - 1);
    new_req->write_access = write_access;
    new_req->request_time = time(NULL);
    new_req->status = 0;
    ns->request_count++;

    pthread_mutex_unlock(&ns->state_lock);

    send_success_response(client_socket, "Access request submitted");
    LOG_INFO("NAMESERVER", "Access request created for file %s by user %s (write: %d)",
             filename, req->username, write_access);
    return 0;
}

int process_viewrequests_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing VIEWREQUESTS command for user %s", req->username);

    char output[8192];
    size_t offset = 0;
    int request_count = 0;

    offset += snprintf(output + offset, sizeof(output) - offset,
                      "Pending access requests for your files:\n");

    pthread_mutex_lock(&ns->state_lock);
    for (int i = 0; i < ns->request_count; i++) {
        if (ns->access_requests[i].status != 0) continue;

        FileACL *acl = find_acl(ns, ns->access_requests[i].filename);
        if (acl && strcmp(acl->owner, req->username) == 0) {
            if (offset >= sizeof(output) - 1024) break;
            offset += snprintf(output + offset, sizeof(output) - offset,
                             "--> File: %s, User: %s, Access: %s, Time: %ld\n",
                             ns->access_requests[i].filename,
                             ns->access_requests[i].requester,
                             ns->access_requests[i].write_access ? "WRITE" : "READ",
                             (long)ns->access_requests[i].request_time);
            request_count++;
        }
    }
    pthread_mutex_unlock(&ns->state_lock);

    if (request_count == 0) {
        offset += snprintf(output + offset, sizeof(output) - offset,
                          "(No pending requests)\n");
    }

    send_message(client_socket, output, strlen(output));
    LOG_INFO("NAMESERVER", "Listed %d pending requests for user %s", request_count, req->username);
    return 0;
}

int process_approveaccess_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing APPROVEACCESS command for user %s, file: %s, requester: %s",
             req->username, req->filename, req->extra_data);

    const char *filename = req->filename;
    const char *requester = req->extra_data;

    pthread_mutex_lock(&ns->state_lock);

    FileACL *acl = find_acl(ns, filename);
    if (!acl) {
        pthread_mutex_unlock(&ns->state_lock);
        send_error_response(client_socket, ERR_FILE_NOT_FOUND, "File not found");
        return -1;
    }

    if (strcmp(acl->owner, req->username) != 0) {
        pthread_mutex_unlock(&ns->state_lock);
        send_error_response(client_socket, ERR_PERMISSION_DENIED,
                            "Only owner can approve access requests");
        return -1;
    }

    AccessRequest *access_req = NULL;
    for (int i = 0; i < ns->request_count; i++) {
        if (strcmp(ns->access_requests[i].filename, filename) == 0 &&
            strcmp(ns->access_requests[i].requester, requester) == 0 &&
            ns->access_requests[i].status == 0) {
            access_req = &ns->access_requests[i];
            break;
        }
    }

    if (!access_req) {
        pthread_mutex_unlock(&ns->state_lock);
        send_error_response(client_socket, ERR_INVALID_COMMAND, "No pending request found");
        return -1;
    }

    uint8_t write_access = access_req->write_access;
    access_req->status = 1;
    pthread_mutex_unlock(&ns->state_lock);

    /* Delegate to the (grow-on-demand) ACL append logic */
    nameserver_add_access(ns, filename, requester, write_access);

    send_success_response(client_socket, "Access approved");
    LOG_INFO("NAMESERVER", "Access approved for file %s to user %s (write: %d)",
             filename, requester, write_access);
    return 0;
}

int process_denyaccess_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing DENYACCESS command for user %s, file: %s, requester: %s",
             req->username, req->filename, req->extra_data);

    const char *filename = req->filename;
    const char *requester = req->extra_data;

    pthread_mutex_lock(&ns->state_lock);

    FileACL *acl = find_acl(ns, filename);
    if (!acl) {
        pthread_mutex_unlock(&ns->state_lock);
        send_error_response(client_socket, ERR_FILE_NOT_FOUND, "File not found");
        return -1;
    }

    if (strcmp(acl->owner, req->username) != 0) {
        pthread_mutex_unlock(&ns->state_lock);
        send_error_response(client_socket, ERR_PERMISSION_DENIED,
                            "Only owner can deny access requests");
        return -1;
    }

    AccessRequest *access_req = NULL;
    for (int i = 0; i < ns->request_count; i++) {
        if (strcmp(ns->access_requests[i].filename, filename) == 0 &&
            strcmp(ns->access_requests[i].requester, requester) == 0 &&
            ns->access_requests[i].status == 0) {
            access_req = &ns->access_requests[i];
            break;
        }
    }

    if (!access_req) {
        pthread_mutex_unlock(&ns->state_lock);
        send_error_response(client_socket, ERR_INVALID_COMMAND, "No pending request found");
        return -1;
    }

    access_req->status = 2;
    pthread_mutex_unlock(&ns->state_lock);

    send_success_response(client_socket, "Access denied");
    LOG_INFO("NAMESERVER", "Access denied for file %s to user %s", filename, requester);
    return 0;
}

/* ============================================================
 * Request dispatch
 * ============================================================ */

int nameserver_handle_client_request(NameServerState *ns, int client_socket,
                                     const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Handling client request from %s: type %d",
             req->username, req->cmd_type);

    switch (req->cmd_type) {
        case CMD_VIEW:
            return process_view_command(ns, client_socket, req);
        case CMD_READ:
            return process_read_command(ns, client_socket, req);
        case CMD_CREATE:
            return process_create_command(ns, client_socket, req);
        case CMD_WRITE:
            return process_write_command(ns, client_socket, req);
        case CMD_UNDO:
            return process_undo_command(ns, client_socket, req);
        case CMD_INFO:
            return process_info_command(ns, client_socket, req);
        case CMD_DELETE:
            return process_delete_command(ns, client_socket, req);
        case CMD_STREAM:
            return process_stream_command(ns, client_socket, req);
        case CMD_EXEC:
            return process_exec_command(ns, client_socket, req);
        case CMD_LIST_USERS: {
            /* Also used as client registration */
            nameserver_register_client(ns, req->username);

            char user_list[8192];
            size_t offset = 0;
            pthread_mutex_lock(&ns->state_lock);
            LOG_INFO("NAMESERVER", "LIST_USERS from %s: %d users connected",
                     req->username, ns->user_count);
            for (int i = 0; i < ns->user_count && offset < sizeof(user_list) - 300; i++) {
                offset += snprintf(user_list + offset, sizeof(user_list) - offset,
                                   "--> %s\n", ns->connected_users[i]);
            }
            int users = ns->user_count;
            pthread_mutex_unlock(&ns->state_lock);

            if (users == 0) {
                snprintf(user_list, sizeof(user_list), "(No users connected)\n");
            }

            send_message(client_socket, user_list, strlen(user_list));
            return 0;
        }
        case CMD_ADD_ACCESS:
            return process_add_access_command(ns, client_socket, req);
        case CMD_REM_ACCESS:
            return process_rem_access_command(ns, client_socket, req);
        case CMD_CREATEFOLDER:
            return process_createfolder_command(ns, client_socket, req);
        case CMD_MOVE:
            return process_move_command(ns, client_socket, req);
        case CMD_VIEWFOLDER:
            return process_viewfolder_command(ns, client_socket, req);
        case CMD_CHECKPOINT:
            return process_checkpoint_command(ns, client_socket, req);
        case CMD_VIEWCHECKPOINT:
            return process_viewcheckpoint_command(ns, client_socket, req);
        case CMD_REVERT:
            return process_revert_command(ns, client_socket, req);
        case CMD_LISTCHECKPOINTS:
            return process_listcheckpoints_command(ns, client_socket, req);
        case CMD_REQUESTACCESS:
            return process_requestaccess_command(ns, client_socket, req);
        case CMD_VIEWREQUESTS:
            return process_viewrequests_command(ns, client_socket, req);
        case CMD_APPROVEACCESS:
            return process_approveaccess_command(ns, client_socket, req);
        case CMD_DENYACCESS:
            return process_denyaccess_command(ns, client_socket, req);
        default:
            LOG_ERROR("NAMESERVER", "Unknown command type: %d", req->cmd_type);
            send_error_response(client_socket, ERR_INVALID_COMMAND, "Unknown command");
            return -1;
    }
}
