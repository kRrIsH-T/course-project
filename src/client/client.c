/*
 * client.c - Client implementation
 * Handles all user-facing operations and communication with Name Server
 */

#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include "client.h"
#include "network.h"
#include "logging.h"

/* Forward declarations */
static int send_client_request(ClientState *client, const ClientRequest *req);

/* Client initialization */
ClientState* client_init(const char *username, const char *nm_ip, uint16_t nm_port) {
    ClientState *client = (ClientState *)malloc(sizeof(ClientState));
    if (!client) {
        LOG_ERROR("CLIENT", "Memory allocation failed");
        return NULL;
    }
    
    strncpy(client->username, username, sizeof(client->username) - 1);
    client->username[sizeof(client->username) - 1] = '\0';
    strncpy(client->nm_ip, nm_ip, sizeof(client->nm_ip) - 1);
    client->nm_ip[sizeof(client->nm_ip) - 1] = '\0';
    client->nm_port = nm_port;
    client->nm_socket = -1;
    
    /* Connect to name server */
    if (connect_to_nameserver(client) != 0) {
        LOG_ERROR("CLIENT", "Failed to connect to name server");
        free(client);
        return NULL;
    }
    
    LOG_INFO("CLIENT", "Client initialized for user: %s", username);
    return client;
}

void client_cleanup(ClientState *client) {
    if (client) {
        if (client->nm_socket >= 0) {
            close(client->nm_socket);
        }
        free(client);
    }
}

/* Command handlers */
int handle_view(ClientState *client, uint8_t flags) {
    /* Build request */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_VIEW;
    req.flags = flags;
    
    /* Send request to name server */
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send VIEW request");
        return -1;
    }
    
    /* Receive response */
    char response[MAX_BUFFER_SIZE];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive VIEW response");
        return -1;
    }
    
    response[bytes] = '\0';
    printf("%s", response);
    
    return 0;
}

int handle_read(ClientState *client, const char *filename) {
    LOG_DEBUG("CLIENT", "Handling READ command for file: %s", filename);
    
    /* Request storage server location from name server */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_READ;
    strncpy(req.filename, filename, sizeof(req.filename) - 1);
    
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send READ request to name server");
        return -1;
    }
    
    /* Receive response with SS location */
    char response[1024];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive response from name server");
        return -1;
    }
    
    response[bytes] = '\0';
    
    /* Parse response: "OK:IP:PORT:SS_ID" or "ERROR:..." */
    if (strncmp(response, "ERROR", 5) == 0) {
        printf("%s\n", response);
        return -1;
    }
    
    /* Parse SS location */
    char ss_ip[16];
    int ss_port;
    char ss_id[64];
    
    if (sscanf(response, "OK:%15[^:]:%d:%63s", ss_ip, &ss_port, ss_id) != 3) {
        LOG_ERROR("CLIENT", "Failed to parse SS location from response");
        return -1;
    }
    
    LOG_DEBUG("CLIENT", "Connecting to Storage Server %s at %s:%d", ss_id, ss_ip, ss_port);
    
    /* Connect to storage server */
    int ss_socket = create_client_socket(ss_ip, ss_port);
    if (ss_socket < 0) {
        LOG_ERROR("CLIENT", "Failed to connect to storage server");
        return -1;
    }
    
    /* Send READ request to storage server */
    char ss_request[1024];
    snprintf(ss_request, sizeof(ss_request), "READ|%s|%s", client->username, filename);
    
    if (send_message(ss_socket, ss_request, strlen(ss_request)) < 0) {
        LOG_ERROR("CLIENT", "Failed to send READ request to storage server");
        close(ss_socket);
        return -1;
    }
    
    /* Receive file content */
    char content[MAX_BUFFER_SIZE];
    bytes = recv_message(ss_socket, content, sizeof(content) - 1);
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive file content");
        close(ss_socket);
        return -1;
    }
    
    content[bytes] = '\0';
    
    /* Check for error response */
    if (strncmp(content, "ERROR", 5) == 0) {
        printf("%s\n", content);
    } else if (strncmp(content, "OK|", 3) == 0) {
        /* Extract content after "OK|" */
        printf("%s", content + 3);
    } else {
        printf("%s", content);
    }
    
    close(ss_socket);
    return 0;
}

int handle_create(ClientState *client, const char *filename) {
    LOG_DEBUG("CLIENT", "Handling CREATE command for file: %s", filename);
    
    /* Request file creation from name server */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_CREATE;
    strncpy(req.filename, filename, sizeof(req.filename) - 1);
    
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send CREATE request");
        return -1;
    }
    
    /* Receive response with SS location */
    char response[1024];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive CREATE response");
        return -1;
    }
    
    response[bytes] = '\0';
    
    /* Parse response */
    if (strncmp(response, "ERROR", 5) == 0) {
        printf("%s\n", response);
        return -1;
    }
    
    /* Parse SS location */
    char ss_ip[16];
    int ss_port;
    char ss_id[64];
    
    if (sscanf(response, "OK:%15[^:]:%d:%63s", ss_ip, &ss_port, ss_id) != 3) {
        LOG_ERROR("CLIENT", "Failed to parse SS location");
        return -1;
    }
    
    /* Connect to storage server */
    int ss_socket = create_client_socket(ss_ip, ss_port);
    if (ss_socket < 0) {
        LOG_ERROR("CLIENT", "Failed to connect to storage server");
        return -1;
    }
    
    /* Send CREATE request to storage server */
    char ss_request[1024];
    snprintf(ss_request, sizeof(ss_request), "CREATE|%s|%s", client->username, filename);
    
    if (send_message(ss_socket, ss_request, strlen(ss_request)) < 0) {
        LOG_ERROR("CLIENT", "Failed to send CREATE request to storage server");
        close(ss_socket);
        return -1;
    }
    
    /* Receive response */
    char ss_response[512];
    bytes = recv_message(ss_socket, ss_response, sizeof(ss_response));
    if (bytes > 0) {
        ss_response[bytes] = '\0';
    }
    
    close(ss_socket);
    
    if (bytes > 0 && strncmp(ss_response, "OK", 2) == 0) {
        printf("File Created Successfully!\n");
        LOG_DEBUG("CLIENT", "File created successfully: %s", filename);
        return 0;
    } else {
        printf("ERROR: Failed to create file\n");
    }
    
    return -1;
}

int handle_write(ClientState *client, const char *filename, int sentence_num, const char *updates) {
    LOG_INFO("CLIENT", "Handling WRITE command for file: %s, sentence: %d", filename, sentence_num);
    
    /* Get storage server location from name server */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_WRITE;
    strncpy(req.filename, filename, sizeof(req.filename) - 1);
    
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send WRITE request to name server");
        return -1;
    }
    
    /* Receive response with SS location */
    char response[1024];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive response from name server");
        return -1;
    }
    
    response[bytes] = '\0';
    
    if (strncmp(response, "ERROR", 5) == 0) {
        printf("%s\n", response);
        return -1;
    }
    
    /* Parse SS location */
    char ss_ip[16];
    int ss_port;
    char ss_id[64];
    
    if (sscanf(response, "OK:%15[^:]:%d:%63s", ss_ip, &ss_port, ss_id) != 3) {
        LOG_ERROR("CLIENT", "Failed to parse SS location");
        return -1;
    }
    
    /* Connect to storage server */
    int ss_socket = create_client_socket(ss_ip, ss_port);
    if (ss_socket < 0) {
        LOG_ERROR("CLIENT", "Failed to connect to storage server");
        return -1;
    }
    
    /* Send BATCH_WRITE request with updates */
    /* Format: BATCH_WRITE|username|filename|sentence_num:update1;update2;update3 */
    if (updates && strlen(updates) > 0) {
        /* Convert updates format from "REPLACE 0 Hello\nREPLACE 1 world" 
         * to "sentence_num:0 R Hello;1 R world" */
        char temp_updates[MAX_BUFFER_SIZE];
        strncpy(temp_updates, updates, sizeof(temp_updates) - 1);
        
        char batch_data[MAX_BUFFER_SIZE];
        snprintf(batch_data, sizeof(batch_data), "%d:", sentence_num);
        
        char *line = strtok(temp_updates, "\n");
        int first = 1;
        while (line) {
            /* Parse: "REPLACE word_idx content" */
            char op_str[32];
            int word_idx;
            char content[1024];
            
            if (sscanf(line, "%s %d %[^\n]", op_str, &word_idx, content) == 3) {
                char op_char = 'R';  /* REPLACE */
                if (strcmp(op_str, "INSERT") == 0) op_char = 'I';
                else if (strcmp(op_str, "DELETE") == 0) op_char = 'D';
                
                if (!first) strcat(batch_data, ";");
                
                char update_item[1024];
                snprintf(update_item, sizeof(update_item), "%d %c %s", word_idx, op_char, content);
                strcat(batch_data, update_item);
                first = 0;
            }
            
            line = strtok(NULL, "\n");
        }
        
        /* Send BATCH_WRITE request */
        char write_request[MAX_BUFFER_SIZE];
        snprintf(write_request, sizeof(write_request), "BATCH_WRITE|%s|%s|%s",
                client->username, filename, batch_data);
        
        if (send_message(ss_socket, write_request, strlen(write_request)) < 0) {
            LOG_ERROR("CLIENT", "Failed to send BATCH_WRITE request");
            close(ss_socket);
            return -1;
        }
        
        /* Receive write response */
        char write_response[512];
        bytes = recv_message(ss_socket, write_response, sizeof(write_response));
        if (bytes > 0) {
            write_response[bytes] = '\0';
            if (strncmp(write_response, "OK", 2) == 0) {
                printf("Write operation completed successfully\n");
            } else {
                printf("%s\n", write_response);
            }
        }
    } else {
        printf("No updates to write\n");
    }
    
    close(ss_socket);
    return 0;
}

int handle_undo(ClientState *client, const char *filename) {
    LOG_INFO("CLIENT", "Handling UNDO command for file: %s", filename);
    
    /* Get storage server location from name server */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_UNDO;
    strncpy(req.filename, filename, sizeof(req.filename) - 1);
    
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send UNDO request to name server");
        return -1;
    }
    
    /* Receive response with SS location */
    char response[1024];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive response from name server");
        return -1;
    }
    
    response[bytes] = '\0';
    
    if (strncmp(response, "ERROR", 5) == 0) {
        printf("%s\n", response);
        return -1;
    }
    
    /* Parse SS location */
    char ss_ip[16];
    int ss_port;
    char ss_id[64];
    
    if (sscanf(response, "OK:%15[^:]:%d:%63s", ss_ip, &ss_port, ss_id) != 3) {
        LOG_ERROR("CLIENT", "Failed to parse SS location");
        return -1;
    }
    
    /* Connect to storage server */
    int ss_socket = create_client_socket(ss_ip, ss_port);
    if (ss_socket < 0) {
        LOG_ERROR("CLIENT", "Failed to connect to storage server");
        return -1;
    }
    
    /* Send UNDO request to storage server */
    char ss_request[1024];
    snprintf(ss_request, sizeof(ss_request), "UNDO|%s|%s", client->username, filename);
    
    if (send_message(ss_socket, ss_request, strlen(ss_request)) < 0) {
        LOG_ERROR("CLIENT", "Failed to send UNDO request to storage server");
        close(ss_socket);
        return -1;
    }
    
    /* Receive response */
    char ss_response[512];
    bytes = recv_message(ss_socket, ss_response, sizeof(ss_response));
    if (bytes > 0) {
        ss_response[bytes] = '\0';
        printf("%s\n", ss_response);
    }
    
    close(ss_socket);
    return 0;
}

int handle_info(ClientState *client, const char *filename) {
    LOG_INFO("CLIENT", "Handling INFO command for file: %s", filename);
    
    /* Get storage server location from name server */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_INFO;
    strncpy(req.filename, filename, sizeof(req.filename) - 1);
    
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send INFO request to name server");
        return -1;
    }
    
    /* Receive response with SS location */
    char response[1024];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive response from name server");
        return -1;
    }
    
    response[bytes] = '\0';
    
    if (strncmp(response, "ERROR", 5) == 0) {
        printf("%s\n", response);
        return -1;
    }
    
    /* Parse SS location */
    char ss_ip[16];
    int ss_port;
    char ss_id[64];
    
    if (sscanf(response, "OK:%15[^:]:%d:%63s", ss_ip, &ss_port, ss_id) != 3) {
        LOG_ERROR("CLIENT", "Failed to parse SS location");
        return -1;
    }
    
    /* Connect to storage server */
    int ss_socket = create_client_socket(ss_ip, ss_port);
    if (ss_socket < 0) {
        LOG_ERROR("CLIENT", "Failed to connect to storage server");
        return -1;
    }
    
    /* Send INFO request to storage server */
    char ss_request[1024];
    snprintf(ss_request, sizeof(ss_request), "INFO|%s|%s", client->username, filename);
    
    if (send_message(ss_socket, ss_request, strlen(ss_request)) < 0) {
        LOG_ERROR("CLIENT", "Failed to send INFO request to storage server");
        close(ss_socket);
        return -1;
    }
    
    /* Receive metadata */
    char metadata[2048];
    bytes = recv_message(ss_socket, metadata, sizeof(metadata));
    if (bytes > 0) {
        metadata[bytes] = '\0';
        
        /* Parse and format the metadata nicely */
        if (strncmp(metadata, "OK|", 3) == 0) {
            char *data = metadata + 3;
            
            /* Parse: Size:%lu|Words:%u|Chars:%u|Owner:%s|Created:%ld|Modified:%ld|Accessed:%ld */
            unsigned long size = 0;
            unsigned int words = 0, chars = 0;
            char owner[256] = "unknown";
            long created = 0, modified = 0, accessed = 0;
            
            char *token = strtok(data, "|");
            while (token) {
                if (strncmp(token, "Size:", 5) == 0) {
                    size = strtoul(token + 5, NULL, 10);
                } else if (strncmp(token, "Words:", 6) == 0) {
                    words = (unsigned int)atoi(token + 6);
                } else if (strncmp(token, "Chars:", 6) == 0) {
                    chars = (unsigned int)atoi(token + 6);
                } else if (strncmp(token, "Owner:", 6) == 0) {
                    strncpy(owner, token + 6, sizeof(owner) - 1);
                } else if (strncmp(token, "Created:", 8) == 0) {
                    created = atol(token + 8);
                } else if (strncmp(token, "Modified:", 9) == 0) {
                    modified = atol(token + 9);
                } else if (strncmp(token, "Accessed:", 9) == 0) {
                    accessed = atol(token + 9);
                }
                token = strtok(NULL, "|");
            }
            
            /* Format timestamps */
            char created_str[64] = "N/A", modified_str[64] = "N/A", accessed_str[64] = "N/A";
            if (created > 0) {
                struct tm *tm_info = localtime(&created);
                strftime(created_str, sizeof(created_str), "%Y-%m-%d %H:%M:%S", tm_info);
            }
            if (modified > 0) {
                struct tm *tm_info = localtime(&modified);
                strftime(modified_str, sizeof(modified_str), "%Y-%m-%d %H:%M:%S", tm_info);
            }
            if (accessed > 0) {
                struct tm *tm_info = localtime(&accessed);
                strftime(accessed_str, sizeof(accessed_str), "%Y-%m-%d %H:%M:%S", tm_info);
            }
            
            /* Display formatted information */
            printf("\n=== File Information: %s ===\n", filename);
            printf("Owner:          %s\n", owner);
            printf("File Size:      %lu bytes\n", size);
            printf("Word Count:     %u\n", words);
            printf("Character Count: %u\n", chars);
            printf("Created:        %s\n", created_str);
            printf("Last Modified:  %s\n", modified_str);
            printf("Last Accessed:  %s\n", accessed_str);
            printf("=====================================\n");
        } else {
            printf("%s\n", metadata);
        }
    }
    
    close(ss_socket);
    return 0;
}

int handle_delete(ClientState *client, const char *filename) {
    LOG_INFO("CLIENT", "Handling DELETE command for file: %s", filename);
    
    /* Get storage server location from name server */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_DELETE;
    strncpy(req.filename, filename, sizeof(req.filename) - 1);
    
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send DELETE request to name server");
        return -1;
    }
    
    /* Receive response with SS location */
    char response[1024];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive response from name server");
        return -1;
    }
    
    response[bytes] = '\0';
    
    if (strncmp(response, "ERROR", 5) == 0) {
        printf("%s\n", response);
        return -1;
    }
    
    /* Parse SS location */
    char ss_ip[16];
    int ss_port;
    char ss_id[64];
    
    if (sscanf(response, "OK:%15[^:]:%d:%63s", ss_ip, &ss_port, ss_id) != 3) {
        LOG_ERROR("CLIENT", "Failed to parse SS location");
        return -1;
    }
    
    /* Connect to storage server */
    int ss_socket = create_client_socket(ss_ip, ss_port);
    if (ss_socket < 0) {
        LOG_ERROR("CLIENT", "Failed to connect to storage server");
        return -1;
    }
    
    /* Send DELETE request to storage server */
    char ss_request[1024];
    snprintf(ss_request, sizeof(ss_request), "DELETE|%s|%s", client->username, filename);
    
    if (send_message(ss_socket, ss_request, strlen(ss_request)) < 0) {
        LOG_ERROR("CLIENT", "Failed to send DELETE request to storage server");
        close(ss_socket);
        return -1;
    }
    
    /* Receive response */
    char ss_response[512];
    bytes = recv_message(ss_socket, ss_response, sizeof(ss_response));
    if (bytes > 0) {
        ss_response[bytes] = '\0';
        printf("%s\n", ss_response);
    }
    
    close(ss_socket);
    return 0;
}

int handle_stream(ClientState *client, const char *filename) {
    LOG_INFO("CLIENT", "Handling STREAM command for file: %s", filename);
    
    /* Get storage server location from name server */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_STREAM;
    strncpy(req.filename, filename, sizeof(req.filename) - 1);
    
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send STREAM request to name server");
        return -1;
    }
    
    /* Receive response with SS location */
    char response[1024];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive response from name server");
        return -1;
    }
    
    response[bytes] = '\0';
    
    if (strncmp(response, "ERROR", 5) == 0) {
        printf("%s\n", response);
        return -1;
    }
    
    /* Parse SS location */
    char ss_ip[16];
    int ss_port;
    char ss_id[64];
    
    if (sscanf(response, "OK:%15[^:]:%d:%63s", ss_ip, &ss_port, ss_id) != 3) {
        LOG_ERROR("CLIENT", "Failed to parse SS location");
        return -1;
    }
    
    /* Connect to storage server */
    int ss_socket = create_client_socket(ss_ip, ss_port);
    if (ss_socket < 0) {
        LOG_ERROR("CLIENT", "Failed to connect to storage server");
        return -1;
    }
    
    /* Send STREAM request to storage server */
    char ss_request[1024];
    snprintf(ss_request, sizeof(ss_request), "STREAM|%s|%s", client->username, filename);
    
    if (send_message(ss_socket, ss_request, strlen(ss_request)) < 0) {
        LOG_ERROR("CLIENT", "Failed to send STREAM request to storage server");
        close(ss_socket);
        return -1;
    }
    
    /* Receive streamed words (SS handles 0.1s delay) */
    printf("Streaming file: %s\n", filename);
    printf("---\n");
    
    int word_count = 0;
    while (1) {
        char word[256];
        bytes = recv_message(ss_socket, word, sizeof(word) - 1);
        
        if (bytes <= 0) {
            /* Connection closed or error */
            LOG_DEBUG("CLIENT", "Stream connection closed");
            break;
        }
        
        word[bytes] = '\0';
        
        /* Check for end of stream marker */
        if (strcmp(word, "END_STREAM") == 0) {
            LOG_DEBUG("CLIENT", "Received end of stream marker");
            break;
        }
        
        /* Display word immediately as it arrives (SS handles 0.1s delay) */
        printf("%s ", word);
        fflush(stdout);
        word_count++;
    }
    
    printf("\n---\nStream complete (%d words received)\n", word_count);
    
    close(ss_socket);
    return 0;
}

int handle_list_users(ClientState *client) {
    LOG_DEBUG("CLIENT", "Handling LIST_USERS command");
    
    /* Build request */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_LIST_USERS;
    
    /* Send request to name server */
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send LIST_USERS request");
        return -1;
    }
    
    /* Receive response */
    char response[MAX_BUFFER_SIZE];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive LIST_USERS response");
        return -1;
    }
    
    response[bytes] = '\0';
    printf("%s", response);
    
    return 0;
}

int handle_add_access(ClientState *client, const char *filename, const char *username, uint8_t write_access) {
    LOG_INFO("CLIENT", "Handling ADD_ACCESS command for file: %s, user: %s, write: %d",
             filename, username, write_access);
    
    /* Build request */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_ADD_ACCESS;
    strncpy(req.filename, filename, sizeof(req.filename) - 1);
    
    /* Format extra_data: "username,w" or "username,r" */
    snprintf(req.extra_data, sizeof(req.extra_data), "%s,%c", username, write_access ? 'w' : 'r');
    
    /* Send request to name server */
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send ADD_ACCESS request");
        return -1;
    }
    
    /* Receive response */
    char response[512];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive ADD_ACCESS response");
        return -1;
    }
    
    response[bytes] = '\0';
    printf("%s\n", response);
    
    return (strncmp(response, "OK", 2) == 0) ? 0 : -1;
}

int handle_rem_access(ClientState *client, const char *filename, const char *username) {
    LOG_INFO("CLIENT", "Handling REM_ACCESS command for file: %s, user: %s", filename, username);
    
    /* Build request */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_REM_ACCESS;
    strncpy(req.filename, filename, sizeof(req.filename) - 1);
    strncpy(req.extra_data, username, sizeof(req.extra_data) - 1);
    
    /* Send request to name server */
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send REM_ACCESS request");
        return -1;
    }
    
    /* Receive response */
    char response[512];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive REM_ACCESS response");
        return -1;
    }
    
    response[bytes] = '\0';
    printf("%s\n", response);
    
    return (strncmp(response, "OK", 2) == 0) ? 0 : -1;
}

int handle_exec(ClientState *client, const char *filename) {
    LOG_INFO("CLIENT", "Handling EXEC command for file: %s", filename);
    
    /* Get storage server location from name server */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_EXEC;
    strncpy(req.filename, filename, sizeof(req.filename) - 1);
    
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send EXEC request to name server");
        return -1;
    }
    
    /* Receive response with SS location */
    char response[1024];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive response from name server");
        return -1;
    }
    
    response[bytes] = '\0';
    
    if (strncmp(response, "ERROR", 5) == 0) {
        printf("%s\n", response);
        return -1;
    }
    
    /* Parse SS location */
    char ss_ip[16];
    int ss_port;
    char ss_id[64];
    
    if (sscanf(response, "OK:%15[^:]:%d:%63s", ss_ip, &ss_port, ss_id) != 3) {
        LOG_ERROR("CLIENT", "Failed to parse SS location");
        return -1;
    }
    
    /* Connect to storage server */
    int ss_socket = create_client_socket(ss_ip, ss_port);
    if (ss_socket < 0) {
        LOG_ERROR("CLIENT", "Failed to connect to storage server");
        return -1;
    }
    
    /* Send EXEC request to storage server */
    char ss_request[1024];
    snprintf(ss_request, sizeof(ss_request), "EXEC|%s|%s", client->username, filename);
    
    if (send_message(ss_socket, ss_request, strlen(ss_request)) < 0) {
        LOG_ERROR("CLIENT", "Failed to send EXEC request to storage server");
        close(ss_socket);
        return -1;
    }
    
    /* Receive command output */
    printf("Command output:\n");
    printf("---\n");
    
    char output[MAX_BUFFER_SIZE];
    bytes = recv_message(ss_socket, output, sizeof(output) - 1);
    if (bytes > 0) {
        output[bytes] = '\0';
        printf("%s", output);
    }
    
    printf("---\n");
    
    close(ss_socket);
    return 0;
}

int handle_createfolder(ClientState *client, const char *foldername) {
    LOG_INFO("CLIENT", "Handling CREATEFOLDER command for folder: %s", foldername);
    
    /* Build request */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_CREATEFOLDER;
    strncpy(req.filename, foldername, sizeof(req.filename) - 1); /* Using filename field for folder name */
    
    /* Send request to name server */
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send CREATEFOLDER request");
        return -1;
    }
    
    /* Receive response */
    char response[MAX_BUFFER_SIZE];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive CREATEFOLDER response");
        return -1;
    }
    
    response[bytes] = '\0';
    printf("%s\n", response);
    
    return (strncmp(response, "OK", 2) == 0) ? 0 : -1;
}

int handle_move(ClientState *client, const char *filename, const char *foldername) {
    LOG_INFO("CLIENT", "Handling MOVE command for file: %s to folder: %s", filename, foldername);
    
    /* Build request */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_MOVE;
    strncpy(req.filename, filename, sizeof(req.filename) - 1);
    strncpy(req.extra_data, foldername, sizeof(req.extra_data) - 1); /* folder name in extra_data */
    
    /* Send request to name server */
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send MOVE request");
        return -1;
    }
    
    /* Receive response */
    char response[MAX_BUFFER_SIZE];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive MOVE response");
        return -1;
    }
    
    response[bytes] = '\0';
    printf("%s\n", response);
    
    return (strncmp(response, "OK", 2) == 0) ? 0 : -1;
}

int handle_viewfolder(ClientState *client, const char *foldername) {
    LOG_INFO("CLIENT", "Handling VIEWFOLDER command for folder: %s", foldername);
    
    /* Build request */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_VIEWFOLDER;
    strncpy(req.filename, foldername, sizeof(req.filename) - 1); /* Using filename field for folder name */
    
    /* Send request to name server */
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send VIEWFOLDER request");
        return -1;
    }
    
    /* Receive response */
    char response[MAX_BUFFER_SIZE];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive VIEWFOLDER response");
        return -1;
    }
    
    response[bytes] = '\0';
    printf("%s\n", response);
    
    return 0;
}

int handle_checkpoint(ClientState *client, const char *filename, const char *checkpoint_tag) {
    LOG_INFO("CLIENT", "Handling CHECKPOINT command for file: %s, tag: %s", filename, checkpoint_tag);
    
    /* Build request */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_CHECKPOINT;
    strncpy(req.filename, filename, sizeof(req.filename) - 1);
    strncpy(req.extra_data, checkpoint_tag, sizeof(req.extra_data) - 1);
    
    /* Send request to name server */
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send CHECKPOINT request");
        return -1;
    }
    
    /* Receive response */
    char response[MAX_BUFFER_SIZE];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive CHECKPOINT response");
        return -1;
    }
    
    response[bytes] = '\0';
    printf("%s\n", response);
    
    return (strncmp(response, "OK", 2) == 0) ? 0 : -1;
}

int handle_viewcheckpoint(ClientState *client, const char *filename, const char *checkpoint_tag) {
    LOG_INFO("CLIENT", "Handling VIEWCHECKPOINT command for file: %s, tag: %s", filename, checkpoint_tag);
    
    /* Build request */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_VIEWCHECKPOINT;
    strncpy(req.filename, filename, sizeof(req.filename) - 1);
    strncpy(req.extra_data, checkpoint_tag, sizeof(req.extra_data) - 1);
    
    /* Send request to name server */
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send VIEWCHECKPOINT request");
        return -1;
    }
    
    /* Receive response */
    char response[MAX_BUFFER_SIZE];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive VIEWCHECKPOINT response");
        return -1;
    }
    
    response[bytes] = '\0';
    printf("%s\n", response);
    
    return 0;
}

int handle_revert(ClientState *client, const char *filename, const char *checkpoint_tag) {
    LOG_INFO("CLIENT", "Handling REVERT command for file: %s, tag: %s", filename, checkpoint_tag);
    
    /* Build request */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_REVERT;
    strncpy(req.filename, filename, sizeof(req.filename) - 1);
    strncpy(req.extra_data, checkpoint_tag, sizeof(req.extra_data) - 1);
    
    /* Send request to name server */
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send REVERT request");
        return -1;
    }
    
    /* Receive response */
    char response[MAX_BUFFER_SIZE];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive REVERT response");
        return -1;
    }
    
    response[bytes] = '\0';
    printf("%s\n", response);
    
    return (strncmp(response, "OK", 2) == 0) ? 0 : -1;
}

int handle_listcheckpoints(ClientState *client, const char *filename) {
    LOG_INFO("CLIENT", "Handling LISTCHECKPOINTS command for file: %s", filename);
    
    /* Build request */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_LISTCHECKPOINTS;
    strncpy(req.filename, filename, sizeof(req.filename) - 1);
    
    /* Send request to name server */
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send LISTCHECKPOINTS request");
        return -1;
    }
    
    /* Receive response */
    char response[MAX_BUFFER_SIZE];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive LISTCHECKPOINTS response");
        return -1;
    }
    
    response[bytes] = '\0';
    printf("%s\n", response);
    
    return 0;
}

int handle_requestaccess(ClientState *client, const char *filename, uint8_t write_access) {
    LOG_INFO("CLIENT", "Handling REQUESTACCESS command for file: %s (write: %d)", filename, write_access);
    
    /* Build request */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_REQUESTACCESS;
    strncpy(req.filename, filename, sizeof(req.filename) - 1);
    snprintf(req.extra_data, sizeof(req.extra_data), "%d", write_access);
    
    /* Send request to name server */
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send REQUESTACCESS request");
        return -1;
    }
    
    /* Receive response */
    char response[MAX_BUFFER_SIZE];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive REQUESTACCESS response");
        return -1;
    }
    
    response[bytes] = '\0';
    printf("%s\n", response);
    
    return (strncmp(response, "OK", 2) == 0) ? 0 : -1;
}

int handle_viewrequests(ClientState *client) {
    LOG_INFO("CLIENT", "Handling VIEWREQUESTS command");
    
    /* Build request */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_VIEWREQUESTS;
    
    /* Send request to name server */
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send VIEWREQUESTS request");
        return -1;
    }
    
    /* Receive response */
    char response[MAX_BUFFER_SIZE];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive VIEWREQUESTS response");
        return -1;
    }
    
    response[bytes] = '\0';
    printf("%s\n", response);
    
    return 0;
}

int handle_approveaccess(ClientState *client, const char *filename, const char *requester) {
    LOG_INFO("CLIENT", "Handling APPROVEACCESS command for file: %s, user: %s", filename, requester);
    
    /* Build request */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_APPROVEACCESS;
    strncpy(req.filename, filename, sizeof(req.filename) - 1);
    strncpy(req.extra_data, requester, sizeof(req.extra_data) - 1);
    
    /* Send request to name server */
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send APPROVEACCESS request");
        return -1;
    }
    
    /* Receive response */
    char response[MAX_BUFFER_SIZE];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive APPROVEACCESS response");
        return -1;
    }
    
    response[bytes] = '\0';
    printf("%s\n", response);
    
    return (strncmp(response, "OK", 2) == 0) ? 0 : -1;
}

int handle_denyaccess(ClientState *client, const char *filename, const char *requester) {
    LOG_INFO("CLIENT", "Handling DENYACCESS command for file: %s, user: %s", filename, requester);
    
    /* Build request */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_DENYACCESS;
    strncpy(req.filename, filename, sizeof(req.filename) - 1);
    strncpy(req.extra_data, requester, sizeof(req.extra_data) - 1);
    
    /* Send request to name server */
    if (send_client_request(client, &req) < 0) {
        LOG_ERROR("CLIENT", "Failed to send DENYACCESS request");
        return -1;
    }
    
    /* Receive response */
    char response[MAX_BUFFER_SIZE];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes < 0) {
        LOG_ERROR("CLIENT", "Failed to receive DENYACCESS response");
        return -1;
    }
    
    response[bytes] = '\0';
    printf("%s\n", response);
    
    return (strncmp(response, "OK", 2) == 0) ? 0 : -1;
}

/* Internal helpers */

/* Helper to send ClientRequest wrapped in Message format */
static int send_client_request(ClientState *client, const ClientRequest *req) {
    Message msg;
    msg.header.msg_type = MSG_CLIENT_REQUEST;
    msg.header.length = sizeof(ClientRequest);
    msg.payload = (uint8_t *)malloc(msg.header.length);
    memcpy(msg.payload, req, sizeof(ClientRequest));
    
    int ret = send_msg(client->nm_socket, &msg);
    free(msg.payload);
    return ret;
}

int send_command(ClientState *client, const char *cmd, const char *filename, const char *extra_data) {
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    
    if (filename) {
        strncpy(req.filename, filename, sizeof(req.filename) - 1);
    }
    
    if (extra_data) {
        strncpy(req.extra_data, extra_data, sizeof(req.extra_data) - 1);
    }
    
    /* Map command string to CommandType */
    if (strcmp(cmd, "VIEW") == 0) {
        req.cmd_type = CMD_VIEW;
    } else if (strcmp(cmd, "READ") == 0) {
        req.cmd_type = CMD_READ;
    } else if (strcmp(cmd, "CREATE") == 0) {
        req.cmd_type = CMD_CREATE;
    } else if (strcmp(cmd, "WRITE") == 0) {
        req.cmd_type = CMD_WRITE;
    } else if (strcmp(cmd, "DELETE") == 0) {
        req.cmd_type = CMD_DELETE;
    } else if (strcmp(cmd, "UNDO") == 0) {
        req.cmd_type = CMD_UNDO;
    } else if (strcmp(cmd, "INFO") == 0) {
        req.cmd_type = CMD_INFO;
    } else if (strcmp(cmd, "STREAM") == 0) {
        req.cmd_type = CMD_STREAM;
    } else if (strcmp(cmd, "EXEC") == 0) {
        req.cmd_type = CMD_EXEC;
    } else if (strcmp(cmd, "LIST_USERS") == 0) {
        req.cmd_type = CMD_LIST_USERS;
    } else if (strcmp(cmd, "ADD_ACCESS") == 0) {
        req.cmd_type = CMD_ADD_ACCESS;
    } else if (strcmp(cmd, "REM_ACCESS") == 0) {
        req.cmd_type = CMD_REM_ACCESS;
    } else {
        LOG_ERROR("CLIENT", "Unknown command: %s", cmd);
        return -1;
    }
    
    return send_client_request(client, &req);
}

int receive_response(ClientState *client, char *buffer, size_t max_len) {
    int bytes = recv_message(client->nm_socket, buffer, max_len);
    if (bytes > 0 && (size_t)bytes < max_len) {
        buffer[bytes] = '\0';
    }
    return bytes;
}

int connect_to_nameserver(ClientState *client) {
    LOG_INFO("CLIENT", "Connecting to Name Server at %s:%d", client->nm_ip, client->nm_port);
    
    client->nm_socket = create_client_socket(client->nm_ip, client->nm_port);
    if (client->nm_socket < 0) {
        LOG_ERROR("CLIENT", "Failed to connect to name server");
        return -1;
    }
    
    /* Register client with name server */
    ClientRequest reg_req;
    memset(&reg_req, 0, sizeof(reg_req));
    strncpy(reg_req.username, client->username, sizeof(reg_req.username) - 1);
    reg_req.cmd_type = CMD_LIST_USERS; /* Use as registration message */
    
    /* Wrap in Message format */
    Message msg;
    msg.header.msg_type = MSG_CLIENT_REQUEST;
    msg.header.length = sizeof(ClientRequest);
    msg.payload = (uint8_t *)malloc(msg.header.length);
    memcpy(msg.payload, &reg_req, sizeof(ClientRequest));
    
    if (send_msg(client->nm_socket, &msg) < 0) {
        LOG_ERROR("CLIENT", "Failed to register with name server");
        free(msg.payload);
        close(client->nm_socket);
        client->nm_socket = -1;
        return -1;
    }
    free(msg.payload);
    
   /* Receive user list (registration response) */
    char response[4096];
    int bytes = recv_message(client->nm_socket, response, sizeof(response));
    if (bytes > 0) {
        response[bytes] = '\0';
        LOG_INFO("CLIENT", "Registration successful");
        /* Don't print the user list here, it will be shown when LIST is called */
    }
    
    LOG_INFO("CLIENT", "Successfully connected to Name Server");
    return 0;
}
