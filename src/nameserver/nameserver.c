/*
 * nameserver.c - Name Server implementation
 * Central coordinator for the distributed file system
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include "nameserver.h"
#include "network.h"
#include "logging.h"
#include "utils.h"

/* Name Server initialization */
NameServerState* nameserver_init(const char *ip, uint16_t port) {
    NameServerState *ns = (NameServerState *)malloc(sizeof(NameServerState));
    if (!ns) {
        LOG_ERROR("NAMESERVER", "Memory allocation failed");
        return NULL;
    }
    
    strncpy(ns->ip, ip, sizeof(ns->ip) - 1);
    ns->port = port;
    ns->ss_count = 0;
    ns->ss_capacity = 10;
    ns->file_count = 0;
    ns->file_capacity = 1000;
    ns->user_count = 0;
    
    /* Allocate storage server array */
    ns->storage_servers = (StorageServerEntry *)calloc(ns->ss_capacity, sizeof(StorageServerEntry));
    if (!ns->storage_servers) {
        LOG_ERROR("NAMESERVER", "Failed to allocate storage server array");
        free(ns);
        return NULL;
    }
    
    /* Allocate file location array */
    ns->file_locations = (FileLocation *)calloc(ns->file_capacity, sizeof(FileLocation));
    if (!ns->file_locations) {
        LOG_ERROR("NAMESERVER", "Failed to allocate file location array");
        free(ns->storage_servers);
        free(ns);
        return NULL;
    }
    
    /* Allocate connected users array */
    ns->connected_users = (char **)calloc(100, sizeof(char *));
    if (!ns->connected_users) {
        LOG_ERROR("NAMESERVER", "Failed to allocate users array");
        free(ns->storage_servers);
        free(ns->file_locations);
        free(ns);
        return NULL;
    }
    
    /* Allocate ACL array */
    ns->acl_capacity = 1000;
    ns->acl_count = 0;
    ns->file_acls = (FileACL *)calloc(ns->acl_capacity, sizeof(FileACL));
    if (!ns->file_acls) {
        LOG_ERROR("NAMESERVER", "Failed to allocate ACL array");
        free(ns->connected_users);
        free(ns->storage_servers);
        free(ns->file_locations);
        free(ns);
        return NULL;
    }
    
    /* Initialize search cache (using HashMap for simplicity) */
    ns->search_cache = hashmap_create(100);
    
    ns->server_socket = -1;
    
    LOG_INFO("NAMESERVER", "Initialized Name Server at %s:%d", ip, port);
    return ns;
}

void nameserver_cleanup(NameServerState *ns) {
    if (ns) {
        if (ns->server_socket >= 0) close(ns->server_socket);
        if (ns->storage_servers) free(ns->storage_servers);
        if (ns->file_locations) free(ns->file_locations);
        if (ns->connected_users) {
            for (int i = 0; i < ns->user_count; i++) {
                if (ns->connected_users[i]) free(ns->connected_users[i]);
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
                if (ns->file_acls[i].read_users) free(ns->file_acls[i].read_users);
                if (ns->file_acls[i].write_users) free(ns->file_acls[i].write_users);
            }
            free(ns->file_acls);
        }
        if (ns->search_cache) hashmap_free((HashMap *)ns->search_cache);
        free(ns);
    }
}

/* Storage Server management */
int nameserver_register_storage_server(NameServerState *ns, const char *ss_id,
                                       const char *ss_ip,
                                       uint16_t nm_port, uint16_t client_port,
                                       const char *file_list) {
    if (ns->ss_count >= ns->ss_capacity) {
        /* Resize storage servers array */
        ns->ss_capacity *= 2;
        StorageServerEntry *temp = (StorageServerEntry *)realloc(
            ns->storage_servers,
            ns->ss_capacity * sizeof(StorageServerEntry)
        );
        if (!temp) {
            LOG_ERROR("NAMESERVER", "Failed to resize storage server array");
            return -1;
        }
        ns->storage_servers = temp;
    }
    
    StorageServerEntry *ss = &ns->storage_servers[ns->ss_count];
    strncpy(ss->ss_id, ss_id, sizeof(ss->ss_id) - 1);
    ss->ss_id[sizeof(ss->ss_id) - 1] = '\0';
    strncpy(ss->ip, ss_ip, sizeof(ss->ip) - 1);
    ss->nm_port = nm_port;
    ss->client_port = client_port;
    ss->is_active = 1;
    ss->last_heartbeat = time(NULL);
    ss->file_count = 0;
    
    /* Parse file list and add to file locations */
    if (file_list && strlen(file_list) > 0) {
        char *file_list_copy = (char *)malloc(strlen(file_list) + 1);
        strcpy(file_list_copy, file_list);
        char *token = strtok(file_list_copy, ",");
        
        while (token) {
            /* Trim whitespace */
            while (*token == ' ') token++;
            
            /* Add file location */
            if (ns->file_count >= ns->file_capacity) {
                ns->file_capacity *= 2;
                FileLocation *temp_files = (FileLocation *)realloc(
                    ns->file_locations,
                    ns->file_capacity * sizeof(FileLocation)
                );
                if (!temp_files) {
                    LOG_ERROR("NAMESERVER", "Failed to resize file locations");
                    free(file_list_copy);
                    return -1;
                }
                ns->file_locations = temp_files;
            }
            
            FileLocation *loc = &ns->file_locations[ns->file_count];
            strncpy(loc->filename, token, sizeof(loc->filename) - 1);
            strncpy(loc->ss_id, ss->ss_id, sizeof(loc->ss_id) - 1);
            strncpy(loc->ss_ip, ss_ip, sizeof(loc->ss_ip) - 1);
            loc->ss_port = client_port;
            
            ns->file_count++;
            ss->file_count++;
            
            /* Query metadata from Storage Server to create/restore ACL */
            int ss_socket = create_client_socket(ss_ip, client_port);
            if (ss_socket >= 0) {
                char info_request[1024];
                snprintf(info_request, sizeof(info_request), "INFO|system|%s", token);
                
                if (send_message(ss_socket, info_request, strlen(info_request)) >= 0) {
                    char metadata_response[2048];
                    int bytes = recv_message(ss_socket, metadata_response, sizeof(metadata_response) - 1);
                    if (bytes > 0) {
                        metadata_response[bytes] = '\0';
                        
                        /* Parse owner from metadata: "OK|Size:X|Words:Y|Chars:Z|Owner:abc|..." */
                        if (strncmp(metadata_response, "OK|", 3) == 0) {
                            char *owner_ptr = strstr(metadata_response, "Owner:");
                            if (owner_ptr) {
                                char owner[256];
                                if (sscanf(owner_ptr, "Owner:%255[^|]", owner) == 1) {
                                    /* Create ACL for this file with the owner from metadata */
                                    nameserver_create_acl(ns, token, owner);
                                    LOG_INFO("NAMESERVER", "Created ACL for file %s (owner: %s) during registration", token, owner);
                                }
                            }
                        }
                    }
                }
                close(ss_socket);
            }
            
            token = strtok(NULL, ",");
        }
        
        free(file_list_copy);
    }
    
    ns->ss_count++;
    LOG_INFO("NAMESERVER", "Registered Storage Server %s at %s:%d with %d files", 
             ss->ss_id, ss_ip, client_port, ss->file_count);
    return 0;
}

int nameserver_deregister_storage_server(NameServerState *ns, const char *ss_id) {
    for (int i = 0; i < ns->ss_count; i++) {
        if (strcmp(ns->storage_servers[i].ss_id, ss_id) == 0) {
            ns->storage_servers[i].is_active = 0;
            LOG_INFO("NAMESERVER", "Deregistered Storage Server %s", ss_id);
            return 0;
        }
    }
    LOG_ERROR("NAMESERVER", "Storage Server %s not found", ss_id);
    return -1;
}

int nameserver_detect_ss_failure(NameServerState *ns, const char *ss_id) {
    for (int i = 0; i < ns->ss_count; i++) {
        if (strcmp(ns->storage_servers[i].ss_id, ss_id) == 0) {
            time_t now = time(NULL);
            /* If no heartbeat in last 30 seconds, consider failed */
            if (now - ns->storage_servers[i].last_heartbeat > 30) {
                ns->storage_servers[i].is_active = 0;
                LOG_WARNING("NAMESERVER", "Storage Server %s detected as failed", ss_id);
                return 1;
            }
            return 0;
        }
    }
    return -1;
}

/* File operations */
int nameserver_file_lookup(NameServerState *ns, const char *filename,
                          char *ss_ip, uint16_t *ss_port) {
    /* Check cache first */
    HashMap *cache = (HashMap *)ns->search_cache;
    FileLocation *cached = (FileLocation *)hashmap_get(cache, filename);
    if (cached) {
        strcpy(ss_ip, cached->ss_ip);
        *ss_port = cached->ss_port;
        LOG_INFO("NAMESERVER", "Cache hit for file: %s", filename);
        return 0;
    }
    
    /* Search in file locations */
    for (int i = 0; i < ns->file_count; i++) {
        if (strcmp(ns->file_locations[i].filename, filename) == 0) {
            strcpy(ss_ip, ns->file_locations[i].ss_ip);
            *ss_port = ns->file_locations[i].ss_port;
            
            /* Add to cache */
            FileLocation *cache_entry = (FileLocation *)malloc(sizeof(FileLocation));
            if (cache_entry) {
                memcpy(cache_entry, &ns->file_locations[i], sizeof(FileLocation));
                hashmap_put(cache, filename, cache_entry);
            }
            
            LOG_INFO("NAMESERVER", "File found: %s at %s:%d", filename, ss_ip, *ss_port);
            return 0;
        }
    }
    
    LOG_WARNING("NAMESERVER", "File not found: %s", filename);
    return -1;
}

int nameserver_create_file(NameServerState *ns, const char *filename,
                          const char *owner, const char *ss_id) {
    /* Check if file already exists */
    for (int i = 0; i < ns->file_count; i++) {
        if (strcmp(ns->file_locations[i].filename, filename) == 0) {
            LOG_ERROR("NAMESERVER", "File already exists: %s", filename);
            return -1;
        }
    }
    
    /* Find the storage server */
    StorageServerEntry *ss = NULL;
    for (int i = 0; i < ns->ss_count; i++) {
        if (strcmp(ns->storage_servers[i].ss_id, ss_id) == 0 && 
            ns->storage_servers[i].is_active) {
            ss = &ns->storage_servers[i];
            break;
        }
    }
    
    if (!ss) {
        LOG_ERROR("NAMESERVER", "Storage server not found or inactive: %s", ss_id);
        return -1;
    }
    
    /* Resize file locations if needed */
    if (ns->file_count >= ns->file_capacity) {
        ns->file_capacity *= 2;
        FileLocation *temp = (FileLocation *)realloc(
            ns->file_locations,
            ns->file_capacity * sizeof(FileLocation)
        );
        if (!temp) {
            LOG_ERROR("NAMESERVER", "Failed to resize file locations");
            return -1;
        }
        ns->file_locations = temp;
    }
    
    /* Add file location */
    FileLocation *loc = &ns->file_locations[ns->file_count];
    strncpy(loc->filename, filename, sizeof(loc->filename) - 1);
    strncpy(loc->ss_id, ss_id, sizeof(loc->ss_id) - 1);
    strncpy(loc->ss_ip, ss->ip, sizeof(loc->ss_ip) - 1);
    loc->ss_port = ss->client_port;
    
    ns->file_count++;
    ss->file_count++;
    
    /* Create ACL for the new file */
    nameserver_create_acl(ns, filename, owner);
    
    LOG_INFO("NAMESERVER", "File created: %s on %s (owner: %s)", filename, ss_id, owner);
    return 0;
}

int nameserver_delete_file(NameServerState *ns, const char *filename) {
    for (int i = 0; i < ns->file_count; i++) {
        if (strcmp(ns->file_locations[i].filename, filename) == 0) {
            /* Update corresponding SS file count */
            for (int j = 0; j < ns->ss_count; j++) {
                if (strcmp(ns->storage_servers[j].ss_id, 
                          ns->file_locations[i].ss_id) == 0) {
                    ns->storage_servers[j].file_count--;
                    break;
                }
            }
            
            /* Remove from cache */
            HashMap *cache = (HashMap *)ns->search_cache;
            FileLocation *cached = (FileLocation *)hashmap_get(cache, filename);
            if (cached) {
                free(cached);
                hashmap_remove(cache, filename);
            }
            
            /* Clean up ACL for this file */
            for (int j = 0; j < ns->acl_count; j++) {
                if (strcmp(ns->file_acls[j].filename, filename) == 0) {
                    /* Free ACL arrays */
                    if (ns->file_acls[j].read_users) {
                        for (int k = 0; k < ns->file_acls[j].read_count; k++) {
                            free(ns->file_acls[j].read_users[k]);
                        }
                        free(ns->file_acls[j].read_users);
                    }
                    if (ns->file_acls[j].write_users) {
                        for (int k = 0; k < ns->file_acls[j].write_count; k++) {
                            free(ns->file_acls[j].write_users[k]);
                        }
                        free(ns->file_acls[j].write_users);
                    }
                    
                    /* Remove ACL by shifting */
                    for (int k = j; k < ns->acl_count - 1; k++) {
                        ns->file_acls[k] = ns->file_acls[k + 1];
                    }
                    ns->acl_count--;
                    LOG_INFO("NAMESERVER", "ACL cleaned up for deleted file: %s", filename);
                    break;
                }
            }
            
            /* Remove from array by shifting */
            for (int j = i; j < ns->file_count - 1; j++) {
                ns->file_locations[j] = ns->file_locations[j + 1];
            }
            ns->file_count--;
            
            LOG_INFO("NAMESERVER", "File deleted from registry: %s", filename);
            return 0;
        }
    }
    
    LOG_ERROR("NAMESERVER", "File not found in registry: %s", filename);
    return -1;
}

int nameserver_list_files(NameServerState *ns, const char *username, uint8_t flags,
                         char *output_buffer, size_t max_len) {
    /* flags: 0x01 = -a (all files), 0x02 = -l (detailed) */
    size_t offset = 0;
    int file_printed = 0;
    
    /* Print table header for detailed view */
    if (flags & 0x02) {
        offset += snprintf(output_buffer + offset, max_len - offset,
                         "---------------------------------------------------------\n");
        offset += snprintf(output_buffer + offset, max_len - offset,
                         "|  Filename  | Words | Chars | Last Access Time | Owner |\n");
        offset += snprintf(output_buffer + offset, max_len - offset,
                         "|------------|-------|-------|------------------|-------|\n");
    }
    
    for (int i = 0; i < ns->file_count; i++) {
        /* Check access control if not -a flag */
        if (!(flags & 0x01)) {
            /* Not showing all files - check if user has access */
            if (nameserver_check_access(ns, ns->file_locations[i].filename, username, 0) != 0) {
                continue;  /* User doesn't have access, skip this file */
            }
        }
        
        if (offset >= max_len - 512) break;  /* Leave space for entry */
        
        if (flags & 0x02) {
            /* Detailed listing - fetch metadata from Storage Server */
            char owner[256] = "unknown";
            
            /* Find owner from ACL */
            for (int j = 0; j < ns->acl_count; j++) {
                if (strcmp(ns->file_acls[j].filename, ns->file_locations[i].filename) == 0) {
                    strncpy(owner, ns->file_acls[j].owner, sizeof(owner) - 1);
                    break;
                }
            }
            
            /* Connect to Storage Server to get metadata */
            int ss_socket = create_client_socket(ns->file_locations[i].ss_ip, ns->file_locations[i].ss_port);
            if (ss_socket >= 0) {
                /* Send INFO request to get metadata */
                char info_request[1024];
                snprintf(info_request, sizeof(info_request), "INFO|%s|%s", 
                         username, ns->file_locations[i].filename);
                
                if (send_message(ss_socket, info_request, strlen(info_request)) >= 0) {
                    char metadata_response[2048];
                    int bytes = recv_message(ss_socket, metadata_response, sizeof(metadata_response) - 1);
                    if (bytes > 0) {
                        metadata_response[bytes] = '\0';
                        
                        /* Parse metadata: "OK|Size:X|Words:Y|Chars:Z|Owner:abc|Created:...|Modified:...|Accessed:..." */
                        if (strncmp(metadata_response, "OK|", 3) == 0) {
                            char *meta_str = metadata_response + 3;
                            int word_count = 0, char_count = 0;
                            char accessed_time[32] = "N/A";
                            
                            /* Parse words, chars, owner, last accessed */
                            char *words_ptr = strstr(meta_str, "Words:");
                            char *chars_ptr = strstr(meta_str, "Chars:");
                            char *owner_ptr = strstr(meta_str, "Owner:");
                            char *accessed_ptr = strstr(meta_str, "Accessed:");
                            
                            if (words_ptr) sscanf(words_ptr, "Words:%d", &word_count);
                            if (chars_ptr) sscanf(chars_ptr, "Chars:%d", &char_count);
                            if (owner_ptr) {
                                /* Parse owner - read until | or end of string */
                                char temp_owner[256];
                                if (sscanf(owner_ptr, "Owner:%255[^|]", temp_owner) == 1) {
                                    strncpy(owner, temp_owner, sizeof(owner) - 1);
                                    owner[sizeof(owner) - 1] = '\0';
                                }
                            }
                            if (accessed_ptr) {
                                /* Parse timestamp and format it */
                                long accessed_ts = 0;
                                sscanf(accessed_ptr, "Accessed:%ld", &accessed_ts);
                                time_t acc_time = (time_t)accessed_ts;
                                struct tm *tm_info = localtime(&acc_time);
                                strftime(accessed_time, sizeof(accessed_time), "%Y-%m-%d %H:%M", tm_info);
                            }
                            
                            /* Format detailed output as table row */
                            offset += snprintf(output_buffer + offset, max_len - offset,
                                             "| %-10s | %5d | %5d | %16s | %-5s |\n",
                                             ns->file_locations[i].filename,
                                             word_count,
                                             char_count,
                                             accessed_time,
                                             owner);
                        } else {
                            /* Metadata unavailable */
                            offset += snprintf(output_buffer + offset, max_len - offset,
                                             "| %-10s | %5s | %5s | %16s | %-5s |\n",
                                             ns->file_locations[i].filename,
                                             "N/A", "N/A", "N/A", owner);
                        }
                    }
                }
                close(ss_socket);
            } else {
                /* Can't connect to SS */
                offset += snprintf(output_buffer + offset, max_len - offset,
                                 "| %-10s | %5s | %5s | %16s | %-5s |\n",
                                 ns->file_locations[i].filename,
                                 "N/A", "N/A", "N/A", owner);
            }
        } else {
            /* Simple listing with arrow prefix */
            offset += snprintf(output_buffer + offset, max_len - offset,
                             "--> %s\n", ns->file_locations[i].filename);
        }
        file_printed++;
    }
    
    /* Close table for detailed view */
    if (flags & 0x02) {
        offset += snprintf(output_buffer + offset, max_len - offset,
                         "---------------------------------------------------------\n");
    }
    
    if (file_printed == 0) {
        snprintf(output_buffer, max_len, "No files found\n");
    }
    
    LOG_INFO("NAMESERVER", "Listed %d files for user %s (flags: 0x%02x)", 
             file_printed, username, flags);
    return file_printed;
}

/* Client operations */
int nameserver_handle_client_request(NameServerState *ns, int client_socket,
                                     const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Handling client request from %s: type %d", 
             req->username, req->cmd_type);
    
    /* Dispatch based on command type */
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
        case CMD_LIST_USERS:
            /* List all connected users - also used for client registration */
            LOG_INFO("NAMESERVER", "LIST_USERS from %s: %d users connected", 
                     req->username, ns->user_count);
            
            /* Register the client if not already registered */
            nameserver_register_client(ns, req->username);
            
            /* Build user list with arrow format */
            char user_list[4096] = {0};
            for (int i = 0; i < ns->user_count; i++) {
                strcat(user_list, "--> ");
                strcat(user_list, ns->connected_users[i]);
                strcat(user_list, "\n");
            }
            
            if (ns->user_count == 0) {
                strcpy(user_list, "(No users connected)\n");
            }
            
            /* Send user list as plain text response */
            send_message(client_socket, user_list, strlen(user_list));
            
            return 0;
        case CMD_ADD_ACCESS:
            return process_add_access_command(ns, client_socket, req);
        case CMD_REM_ACCESS:
            return process_rem_access_command(ns, client_socket, req);
        default:
            LOG_ERROR("NAMESERVER", "Unknown command type: %d", req->cmd_type);
            return -1;
    }
}

int nameserver_register_client(NameServerState *ns, const char *username) {
    if (ns->user_count >= 100) {
        LOG_ERROR("NAMESERVER", "Max users reached");
        return -1;
    }
    
    /* Check if already registered */
    for (int i = 0; i < ns->user_count; i++) {
        if (strcmp(ns->connected_users[i], username) == 0) {
            LOG_INFO("NAMESERVER", "User already registered: %s", username);
            return 0;
        }
    }
    
    ns->connected_users[ns->user_count] = (char *)malloc(strlen(username) + 1);
    strcpy(ns->connected_users[ns->user_count], username);
    ns->user_count++;
    
    LOG_INFO("NAMESERVER", "Registered client user: %s (total: %d)", username, ns->user_count);
    return 0;
}

int nameserver_deregister_client(NameServerState *ns, const char *username) {
    for (int i = 0; i < ns->user_count; i++) {
        if (strcmp(ns->connected_users[i], username) == 0) {
            free(ns->connected_users[i]);
            for (int j = i; j < ns->user_count - 1; j++) {
                ns->connected_users[j] = ns->connected_users[j + 1];
            }
            ns->user_count--;
            LOG_INFO("NAMESERVER", "Deregistered client user: %s", username);
            return 0;
        }
    }
    return -1;
}

/* Access control */
int nameserver_create_acl(NameServerState *ns, const char *filename, const char *owner) {
    if (ns->acl_count >= ns->acl_capacity) {
        LOG_ERROR("NAMESERVER", "ACL capacity reached");
        return -1;
    }
    
    FileACL *acl = &ns->file_acls[ns->acl_count];
    strncpy(acl->filename, filename, sizeof(acl->filename) - 1);
    strncpy(acl->owner, owner, sizeof(acl->owner) - 1);
    
    /* Owner gets full access by default */
    acl->read_users = (char **)calloc(10, sizeof(char *));
    acl->write_users = (char **)calloc(10, sizeof(char *));
    
    acl->read_users[0] = (char *)malloc(strlen(owner) + 1);
    strcpy(acl->read_users[0], owner);
    acl->read_count = 1;
    
    acl->write_users[0] = (char *)malloc(strlen(owner) + 1);
    strcpy(acl->write_users[0], owner);
    acl->write_count = 1;
    
    ns->acl_count++;
    LOG_INFO("NAMESERVER", "Created ACL for file %s (owner: %s)", filename, owner);
    return 0;
}

int nameserver_check_access(NameServerState *ns, const char *filename,
                           const char *username, uint8_t write_access) {
    /* Find ACL for this file */
    FileACL *acl = NULL;
    for (int i = 0; i < ns->acl_count; i++) {
        if (strcmp(ns->file_acls[i].filename, filename) == 0) {
            acl = &ns->file_acls[i];
            break;
        }
    }
    
    if (!acl) {
        /* No ACL found - try to create one by querying Storage Server for metadata */
        LOG_INFO("NAMESERVER", "No ACL found for file: %s, attempting to create from metadata", filename);
        
        /* Find the file location */
        char ss_ip[16];
        uint16_t ss_port = 0;
        for (int i = 0; i < ns->file_count; i++) {
            if (strcmp(ns->file_locations[i].filename, filename) == 0) {
                strncpy(ss_ip, ns->file_locations[i].ss_ip, sizeof(ss_ip) - 1);
                ss_port = ns->file_locations[i].ss_port;
                break;
            }
        }
        
        if (ss_port > 0) {
            /* Query metadata from Storage Server */
            int ss_socket = create_client_socket(ss_ip, ss_port);
            if (ss_socket >= 0) {
                char info_request[1024];
                snprintf(info_request, sizeof(info_request), "INFO|system|%s", filename);
                
                if (send_message(ss_socket, info_request, strlen(info_request)) >= 0) {
                    char metadata_response[2048];
                    int bytes = recv_message(ss_socket, metadata_response, sizeof(metadata_response) - 1);
                    if (bytes > 0) {
                        metadata_response[bytes] = '\0';
                        
                        /* Parse owner from metadata */
                        if (strncmp(metadata_response, "OK|", 3) == 0) {
                            char *owner_ptr = strstr(metadata_response, "Owner:");
                            if (owner_ptr) {
                                char owner[256];
                                if (sscanf(owner_ptr, "Owner:%255[^|]", owner) == 1) {
                                    /* Create ACL for this file */
                                    nameserver_create_acl(ns, filename, owner);
                                    LOG_INFO("NAMESERVER", "Created ACL for file %s (owner: %s) on first access", filename, owner);
                                    
                                    /* Now find the newly created ACL */
                                    for (int i = 0; i < ns->acl_count; i++) {
                                        if (strcmp(ns->file_acls[i].filename, filename) == 0) {
                                            acl = &ns->file_acls[i];
                                            break;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                close(ss_socket);
            }
        }
        
        /* If still no ACL after attempting to create, deny access */
        if (!acl) {
            LOG_WARNING("NAMESERVER", "Could not create ACL for file: %s, denying access to %s", filename, username);
            return -1;
        }
    }
    
    /* Check if user is owner */
    if (strcmp(acl->owner, username) == 0) {
        return 0; /* Owner has full access */
    }
    
    /* Check write access if requested */
    if (write_access) {
        for (int i = 0; i < acl->write_count; i++) {
            if (strcmp(acl->write_users[i], username) == 0) {
                return 0;
            }
        }
        LOG_WARNING("NAMESERVER", "Write access denied for %s to file %s", username, filename);
        return -1;
    }
    
    /* Check read access */
    for (int i = 0; i < acl->read_count; i++) {
        if (strcmp(acl->read_users[i], username) == 0) {
            return 0;
        }
    }
    
    LOG_WARNING("NAMESERVER", "Read access denied for %s to file %s", username, filename);
    return -1;
}

int nameserver_add_access(NameServerState *ns, const char *filename,
                         const char *username, uint8_t write_access) {
    /* Find ACL for this file */
    FileACL *acl = NULL;
    for (int i = 0; i < ns->acl_count; i++) {
        if (strcmp(ns->file_acls[i].filename, filename) == 0) {
            acl = &ns->file_acls[i];
            break;
        }
    }
    
    if (!acl) {
        LOG_ERROR("NAMESERVER", "No ACL found for file: %s", filename);
        return -1;
    }
    
    if (write_access) {
        /* Add write access (implies read access) */
        /* Check if already has write access */
        for (int i = 0; i < acl->write_count; i++) {
            if (strcmp(acl->write_users[i], username) == 0) {
                LOG_INFO("NAMESERVER", "User %s already has write access to %s", username, filename);
                return 0;
            }
        }
        
        /* Add to write_users */
        acl->write_users[acl->write_count] = (char *)malloc(strlen(username) + 1);
        strcpy(acl->write_users[acl->write_count], username);
        acl->write_count++;
        
        /* Also ensure read access */
        int has_read = 0;
        for (int i = 0; i < acl->read_count; i++) {
            if (strcmp(acl->read_users[i], username) == 0) {
                has_read = 1;
                break;
            }
        }
        if (!has_read) {
            acl->read_users[acl->read_count] = (char *)malloc(strlen(username) + 1);
            strcpy(acl->read_users[acl->read_count], username);
            acl->read_count++;
        }
        
        LOG_INFO("NAMESERVER", "Added write access for %s to file %s", username, filename);
    } else {
        /* Add read-only access */
        /* Check if already has read access */
        for (int i = 0; i < acl->read_count; i++) {
            if (strcmp(acl->read_users[i], username) == 0) {
                LOG_INFO("NAMESERVER", "User %s already has read access to %s", username, filename);
                return 0;
            }
        }
        
        acl->read_users[acl->read_count] = (char *)malloc(strlen(username) + 1);
        strcpy(acl->read_users[acl->read_count], username);
        acl->read_count++;
        
        LOG_INFO("NAMESERVER", "Added read access for %s to file %s", username, filename);
    }
    
    return 0;
}

int nameserver_remove_access(NameServerState *ns, const char *filename,
                            const char *username) {
    /* Find ACL for this file */
    FileACL *acl = NULL;
    for (int i = 0; i < ns->acl_count; i++) {
        if (strcmp(ns->file_acls[i].filename, filename) == 0) {
            acl = &ns->file_acls[i];
            break;
        }
    }
    
    if (!acl) {
        LOG_ERROR("NAMESERVER", "No ACL found for file: %s", filename);
        return -1;
    }
    
    /* Don't allow removing owner's access */
    if (strcmp(acl->owner, username) == 0) {
        LOG_ERROR("NAMESERVER", "Cannot remove owner's access");
        return -1;
    }
    
    /* Remove from read_users */
    for (int i = 0; i < acl->read_count; i++) {
        if (strcmp(acl->read_users[i], username) == 0) {
            free(acl->read_users[i]);
            for (int j = i; j < acl->read_count - 1; j++) {
                acl->read_users[j] = acl->read_users[j + 1];
            }
            acl->read_count--;
            break;
        }
    }
    
    /* Remove from write_users */
    for (int i = 0; i < acl->write_count; i++) {
        if (strcmp(acl->write_users[i], username) == 0) {
            free(acl->write_users[i]);
            for (int j = i; j < acl->write_count - 1; j++) {
                acl->write_users[j] = acl->write_users[j + 1];
            }
            acl->write_count--;
            break;
        }
    }
    
    LOG_INFO("NAMESERVER", "Removed access for %s from file %s", username, filename);
    return 0;
}

/* Command processing */
int process_view_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing VIEW command for user %s (flags: 0x%02x)", 
             req->username, req->flags);
    
    /* Generate file list based on flags */
    char output[8192];
    int file_count = nameserver_list_files(ns, req->username, req->flags, output, sizeof(output));
    
    if (file_count < 0) {
        LOG_ERROR("NAMESERVER", "Failed to list files for user %s", req->username);
        const char *error_msg = "ERROR: Failed to list files\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Send file list to client */
    LOG_INFO("NAMESERVER", "Sending %d files to user %s", file_count, req->username);
    send_message(client_socket, output, strlen(output));
    return 0;
}

int process_read_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing READ command for user %s, file: %s", req->username, req->filename);
    
    /* Check access permissions */
    if (nameserver_check_access(ns, req->filename, req->username, 0) != 0) {
        LOG_ERROR("NAMESERVER", "Access denied for user %s to file %s", req->username, req->filename);
        const char *error_msg = "ERROR: Access denied\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Look up file location */
    char ss_ip[16];
    uint16_t ss_port;
    
    int result = nameserver_file_lookup(ns, req->filename, ss_ip, &ss_port);
    if (result != 0) {
        LOG_ERROR("NAMESERVER", "File not found: %s", req->filename);
        const char *error_msg = "ERROR: File not found\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Get SS ID from file_locations */
    char ss_id[64] = "unknown";
    for (int i = 0; i < ns->file_count; i++) {
        if (strcmp(ns->file_locations[i].filename, req->filename) == 0) {
            strncpy(ss_id, ns->file_locations[i].ss_id, sizeof(ss_id) - 1);
            break;
        }
    }
    
    /* Send storage server location to client */
    char response[256];
    snprintf(response, sizeof(response), "OK:%s:%d:%s\n", ss_ip, ss_port, ss_id);
    LOG_INFO("NAMESERVER", "Directing client to SS %s at %s:%d", ss_id, ss_ip, ss_port);
    send_message(client_socket, response, strlen(response));
    return 0;
}

int process_create_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing CREATE command for user %s, file: %s", req->username, req->filename);
    
    /* Check if file already exists */
    char ss_ip[16];
    uint16_t ss_port;
    
    if (nameserver_file_lookup(ns, req->filename, ss_ip, &ss_port) == 0) {
        LOG_ERROR("NAMESERVER", "File already exists: %s", req->filename);
        const char *error_msg = "ERROR: File already exists\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Select a storage server (for now, use first available) */
    if (ns->ss_count == 0) {
        LOG_ERROR("NAMESERVER", "No storage servers available");
        const char *error_msg = "ERROR: No storage servers available\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Use first active storage server */
    int selected_ss = -1;
    for (int i = 0; i < ns->ss_count; i++) {
        if (ns->storage_servers[i].is_active) {
            selected_ss = i;
            break;
        }
    }
    
    if (selected_ss < 0) {
        LOG_ERROR("NAMESERVER", "No active storage servers");
        const char *error_msg = "ERROR: No active storage servers\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Get storage server details */
    strncpy(ss_ip, ns->storage_servers[selected_ss].ip, sizeof(ss_ip) - 1);
    ss_port = ns->storage_servers[selected_ss].client_port;
    const char *ss_id = ns->storage_servers[selected_ss].ss_id;
    
    /* Register file with name server */
    if (nameserver_create_file(ns, req->filename, req->username, ss_id) != 0) {
        LOG_ERROR("NAMESERVER", "Failed to register file: %s", req->filename);
        const char *error_msg = "ERROR: Failed to register file\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Send storage server location to client */
    char response[256];
    snprintf(response, sizeof(response), "OK:%s:%d:%s\n", ss_ip, ss_port, ss_id);
    LOG_INFO("NAMESERVER", "Directing client to create file on SS %s at %s:%d", ss_id, ss_ip, ss_port);
    send_message(client_socket, response, strlen(response));
    return 0;
}

int process_info_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing INFO command for user %s, file: %s", req->username, req->filename);
    
    /* Check access permissions */
    if (nameserver_check_access(ns, req->filename, req->username, 0) != 0) {
        LOG_ERROR("NAMESERVER", "Access denied for user %s to file %s", req->username, req->filename);
        const char *error_msg = "ERROR: Access denied\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Look up file location */
    char ss_ip[16];
    uint16_t ss_port;
    
    int result = nameserver_file_lookup(ns, req->filename, ss_ip, &ss_port);
    if (result != 0) {
        LOG_ERROR("NAMESERVER", "File not found: %s", req->filename);
        const char *error_msg = "ERROR: File not found\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Get SS ID from file_locations */
    char ss_id[64] = "unknown";
    for (int i = 0; i < ns->file_count; i++) {
        if (strcmp(ns->file_locations[i].filename, req->filename) == 0) {
            strncpy(ss_id, ns->file_locations[i].ss_id, sizeof(ss_id) - 1);
            break;
        }
    }
    
    /* Send storage server location - client will request metadata from SS */
    char response[256];
    snprintf(response, sizeof(response), "OK:%s:%d:%s\n", ss_ip, ss_port, ss_id);
    LOG_INFO("NAMESERVER", "Directing client to SS %s at %s:%d for metadata", ss_id, ss_ip, ss_port);
    send_message(client_socket, response, strlen(response));
    return 0;
}

int process_delete_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing DELETE command for user %s, file: %s", req->username, req->filename);
    
    /* Find ACL for the file */
    FileACL *acl = NULL;
    for (int i = 0; i < ns->acl_count; i++) {
        if (strcmp(ns->file_acls[i].filename, req->filename) == 0) {
            acl = &ns->file_acls[i];
            break;
        }
    }
    
    /* Check if user is the owner (only owner can delete) */
    if (!acl || strcmp(acl->owner, req->username) != 0) {
        LOG_ERROR("NAMESERVER", "DELETE denied: user %s is not the owner of file %s", 
                  req->username, req->filename);
        const char *error_msg = "ERROR: Only the file owner can delete the file\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Look up file location before deletion */
    char ss_ip[16];
    uint16_t ss_port;
    
    int result = nameserver_file_lookup(ns, req->filename, ss_ip, &ss_port);
    if (result != 0) {
        LOG_ERROR("NAMESERVER", "File not found: %s", req->filename);
        const char *error_msg = "ERROR: File not found\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Get SS ID from file_locations */
    char ss_id[64] = "unknown";
    for (int i = 0; i < ns->file_count; i++) {
        if (strcmp(ns->file_locations[i].filename, req->filename) == 0) {
            strncpy(ss_id, ns->file_locations[i].ss_id, sizeof(ss_id) - 1);
            break;
        }
    }
    
    /* Delete file from name server registry */
    if (nameserver_delete_file(ns, req->filename) != 0) {
        LOG_ERROR("NAMESERVER", "Failed to delete file from registry: %s", req->filename);
        const char *error_msg = "ERROR: Failed to delete file\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Send storage server location - client will request actual deletion from SS */
    char response[256];
    snprintf(response, sizeof(response), "OK:%s:%d:%s\n", ss_ip, ss_port, ss_id);
    LOG_INFO("NAMESERVER", "File deleted from registry, directing client to SS %s", ss_id);
    send_message(client_socket, response, strlen(response));
    return 0;
}

int process_write_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing WRITE command for user %s, file: %s", req->username, req->filename);
    
    /* Check write access permissions */
    if (nameserver_check_access(ns, req->filename, req->username, 1) != 0) {
        LOG_ERROR("NAMESERVER", "Write access denied for user %s to file %s", req->username, req->filename);
        const char *error_msg = "ERROR: Access denied\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Look up file location */
    char ss_ip[16];
    uint16_t ss_port;
    
    int result = nameserver_file_lookup(ns, req->filename, ss_ip, &ss_port);
    if (result != 0) {
        LOG_ERROR("NAMESERVER", "File not found: %s", req->filename);
        const char *error_msg = "ERROR: File not found\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Get SS ID from file_locations */
    char ss_id[64] = "unknown";
    for (int i = 0; i < ns->file_count; i++) {
        if (strcmp(ns->file_locations[i].filename, req->filename) == 0) {
            strncpy(ss_id, ns->file_locations[i].ss_id, sizeof(ss_id) - 1);
            break;
        }
    }
    
    /* Send storage server location to client */
    char response[256];
    snprintf(response, sizeof(response), "OK:%s:%d:%s\n", ss_ip, ss_port, ss_id);
    LOG_INFO("NAMESERVER", "Directing client to SS %s at %s:%d for writing", ss_id, ss_ip, ss_port);
    send_message(client_socket, response, strlen(response));
    return 0;
}

int process_undo_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing UNDO command for user %s, file: %s", req->username, req->filename);
    
    /* Check write access permissions (undo requires write permission) */
    if (nameserver_check_access(ns, req->filename, req->username, 1) != 0) {
        LOG_ERROR("NAMESERVER", "Write access denied for user %s to file %s", req->username, req->filename);
        const char *error_msg = "ERROR: Access denied\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Look up file location */
    char ss_ip[16];
    uint16_t ss_port;
    
    int result = nameserver_file_lookup(ns, req->filename, ss_ip, &ss_port);
    if (result != 0) {
        LOG_ERROR("NAMESERVER", "File not found: %s", req->filename);
        const char *error_msg = "ERROR: File not found\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Get SS ID from file_locations */
    char ss_id[64] = "unknown";
    for (int i = 0; i < ns->file_count; i++) {
        if (strcmp(ns->file_locations[i].filename, req->filename) == 0) {
            strncpy(ss_id, ns->file_locations[i].ss_id, sizeof(ss_id) - 1);
            break;
        }
    }
    
    /* Send storage server location to client */
    char response[256];
    snprintf(response, sizeof(response), "OK:%s:%d:%s\n", ss_ip, ss_port, ss_id);
    LOG_INFO("NAMESERVER", "Directing client to SS %s at %s:%d for undo", ss_id, ss_ip, ss_port);
    send_message(client_socket, response, strlen(response));
    return 0;
}

int process_stream_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing STREAM command for user %s, file: %s", req->username, req->filename);
    
    /* Check read access permissions */
    if (nameserver_check_access(ns, req->filename, req->username, 0) != 0) {
        LOG_ERROR("NAMESERVER", "Access denied for user %s to file %s", req->username, req->filename);
        const char *error_msg = "ERROR: Access denied\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Look up file location */
    char ss_ip[16];
    uint16_t ss_port;
    
    int result = nameserver_file_lookup(ns, req->filename, ss_ip, &ss_port);
    if (result != 0) {
        LOG_ERROR("NAMESERVER", "File not found: %s", req->filename);
        const char *error_msg = "ERROR: File not found\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Get SS ID from file_locations */
    char ss_id[64] = "unknown";
    for (int i = 0; i < ns->file_count; i++) {
        if (strcmp(ns->file_locations[i].filename, req->filename) == 0) {
            strncpy(ss_id, ns->file_locations[i].ss_id, sizeof(ss_id) - 1);
            break;
        }
    }
    
    /* Send storage server location to client */
    char response[256];
    snprintf(response, sizeof(response), "OK:%s:%d:%s\n", ss_ip, ss_port, ss_id);
    LOG_INFO("NAMESERVER", "Directing client to SS %s at %s:%d for streaming", ss_id, ss_ip, ss_port);
    send_message(client_socket, response, strlen(response));
    return 0;
}

int process_exec_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing EXEC command for user %s, file: %s", req->username, req->filename);
    
    /* Check read access permissions */
    if (nameserver_check_access(ns, req->filename, req->username, 0) != 0) {
        LOG_ERROR("NAMESERVER", "Access denied for user %s to file %s", req->username, req->filename);
        const char *error_msg = "ERROR: Access denied\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Look up file location */
    char ss_ip[16];
    uint16_t ss_port;
    
    int result = nameserver_file_lookup(ns, req->filename, ss_ip, &ss_port);
    if (result != 0) {
        LOG_ERROR("NAMESERVER", "File not found: %s", req->filename);
        const char *error_msg = "ERROR: File not found\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Get SS ID from file_locations */
    char ss_id[64] = "unknown";
    for (int i = 0; i < ns->file_count; i++) {
        if (strcmp(ns->file_locations[i].filename, req->filename) == 0) {
            strncpy(ss_id, ns->file_locations[i].ss_id, sizeof(ss_id) - 1);
            break;
        }
    }
    
    /* Send storage server location to client */
    char response[256];
    snprintf(response, sizeof(response), "OK:%s:%d:%s\n", ss_ip, ss_port, ss_id);
    LOG_INFO("NAMESERVER", "Directing client to SS %s at %s:%d for execution", ss_id, ss_ip, ss_port);
    send_message(client_socket, response, strlen(response));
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
        strncpy(target_user, req->extra_data, username_len);
        target_user[username_len] = '\0';
        
        if (comma[1] == 'w' || comma[1] == 'W') {
            write_access = 1;
        }
    } else {
        /* Default to read-only if not specified */
        strncpy(target_user, req->extra_data, sizeof(target_user) - 1);
        write_access = 0;
    }
    
    /* Check if requester is the owner */
    FileACL *acl = NULL;
    for (int i = 0; i < ns->acl_count; i++) {
        if (strcmp(ns->file_acls[i].filename, req->filename) == 0) {
            acl = &ns->file_acls[i];
            break;
        }
    }
    
    if (!acl) {
        LOG_ERROR("NAMESERVER", "No ACL found for file: %s", req->filename);
        const char *error_msg = "ERROR: File not found\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    if (strcmp(acl->owner, req->username) != 0) {
        LOG_ERROR("NAMESERVER", "Only owner can modify access for file: %s", req->filename);
        const char *error_msg = "ERROR: Permission denied\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Add access */
    if (nameserver_add_access(ns, req->filename, target_user, write_access) != 0) {
        const char *error_msg = "ERROR: Failed to add access\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    const char *success_msg = "OK: Access granted\n";
    send_message(client_socket, success_msg, strlen(success_msg));
    return 0;
}

int process_rem_access_command(NameServerState *ns, int client_socket, const ClientRequest *req) {
    LOG_INFO("NAMESERVER", "Processing REM_ACCESS command for user %s", req->username);
    
    /* Target username is in extra_data */
    const char *target_user = req->extra_data;
    
    /* Check if requester is the owner */
    FileACL *acl = NULL;
    for (int i = 0; i < ns->acl_count; i++) {
        if (strcmp(ns->file_acls[i].filename, req->filename) == 0) {
            acl = &ns->file_acls[i];
            break;
        }
    }
    
    if (!acl) {
        LOG_ERROR("NAMESERVER", "No ACL found for file: %s", req->filename);
        const char *error_msg = "ERROR: File not found\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    if (strcmp(acl->owner, req->username) != 0) {
        LOG_ERROR("NAMESERVER", "Only owner can modify access for file: %s", req->filename);
        const char *error_msg = "ERROR: Permission denied\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    /* Remove access */
    if (nameserver_remove_access(ns, req->filename, target_user) != 0) {
        const char *error_msg = "ERROR: Failed to remove access\n";
        send_message(client_socket, error_msg, strlen(error_msg));
        return -1;
    }
    
    const char *success_msg = "OK: Access removed\n";
    send_message(client_socket, success_msg, strlen(success_msg));
    return 0;
}
