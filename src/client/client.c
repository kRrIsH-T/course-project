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
    LOG_INFO("CLIENT", "Handling VIEW command with flags: 0x%02x", flags);
    
    /* Build request */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_VIEW;
    req.flags = flags;
    
    /* Send request to name server */
    if (send_message(client->nm_socket, &req, sizeof(req)) < 0) {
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
    LOG_INFO("CLIENT", "Handling READ command for file: %s", filename);
    
    /* Request storage server location from name server */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_READ;
    strncpy(req.filename, filename, sizeof(req.filename) - 1);
    
    if (send_message(client->nm_socket, &req, sizeof(req)) < 0) {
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
    
    LOG_INFO("CLIENT", "Connecting to Storage Server %s at %s:%d", ss_id, ss_ip, ss_port);
    
    /* Connect to storage server */
    int ss_socket = create_client_socket(ss_ip, ss_port);
    if (ss_socket < 0) {
        LOG_ERROR("CLIENT", "Failed to connect to storage server");
        return -1;
    }
    
    /* Send READ request to storage server */
    char ss_request[1024];
    snprintf(ss_request, sizeof(ss_request), "READ|%s|%s\n", filename, client->username);
    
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
    LOG_INFO("CLIENT", "Handling CREATE command for file: %s", filename);
    
    /* Request file creation from name server */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_CREATE;
    strncpy(req.filename, filename, sizeof(req.filename) - 1);
    
    if (send_message(client->nm_socket, &req, sizeof(req)) < 0) {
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
    snprintf(ss_request, sizeof(ss_request), "CREATE|%s|%s\n", filename, client->username);
    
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
        printf("%s\n", ss_response);
    }
    
    close(ss_socket);
    
    if (bytes > 0 && strncmp(ss_response, "OK", 2) == 0) {
        LOG_INFO("CLIENT", "File created successfully: %s", filename);
        return 0;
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
    
    if (send_message(client->nm_socket, &req, sizeof(req)) < 0) {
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
    
    /* Lock sentence */
    char lock_request[1024];
    snprintf(lock_request, sizeof(lock_request), "LOCK_SENTENCE|%s|%d|%s\n", 
             filename, sentence_num, client->username);
    
    if (send_message(ss_socket, lock_request, strlen(lock_request)) < 0) {
        LOG_ERROR("CLIENT", "Failed to send LOCK request");
        close(ss_socket);
        return -1;
    }
    
    /* Receive lock response */
    char lock_response[512];
    bytes = recv_message(ss_socket, lock_response, sizeof(lock_response));
    if (bytes <= 0 || strncmp(lock_response, "OK", 2) != 0) {
        printf("Failed to lock sentence %d\n", sentence_num);
        close(ss_socket);
        return -1;
    }
    
    LOG_INFO("CLIENT", "Sentence %d locked successfully", sentence_num);
    
    /* Send word updates */
    if (updates && strlen(updates) > 0) {
        /* Updates format: "REPLACE 0 Hello\nINSERT 2 world\n..." */
        char write_request[MAX_BUFFER_SIZE];
        snprintf(write_request, sizeof(write_request), "WRITE_WORDS|%s|%d|%s|%s\n",
                filename, sentence_num, client->username, updates);
        
        if (send_message(ss_socket, write_request, strlen(write_request)) < 0) {
            LOG_ERROR("CLIENT", "Failed to send WRITE_WORDS request");
            close(ss_socket);
            return -1;
        }
        
        /* Receive write response */
        char write_response[512];
        bytes = recv_message(ss_socket, write_response, sizeof(write_response));
        if (bytes > 0) {
            write_response[bytes] = '\0';
            if (strncmp(write_response, "OK", 2) == 0) {
                LOG_INFO("CLIENT", "Write completed successfully");
            } else {
                printf("%s\n", write_response);
            }
        }
    }
    
    /* Unlock sentence */
    char unlock_request[1024];
    snprintf(unlock_request, sizeof(unlock_request), "UNLOCK_SENTENCE|%s|%d\n", 
             filename, sentence_num);
    
    send_message(ss_socket, unlock_request, strlen(unlock_request));
    
    close(ss_socket);
    printf("Write operation completed\n");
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
    
    if (send_message(client->nm_socket, &req, sizeof(req)) < 0) {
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
    snprintf(ss_request, sizeof(ss_request), "UNDO|%s|%s\n", filename, client->username);
    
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
    
    if (send_message(client->nm_socket, &req, sizeof(req)) < 0) {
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
    snprintf(ss_request, sizeof(ss_request), "INFO|%s|%s\n", filename, client->username);
    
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
        printf("%s", metadata);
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
    
    if (send_message(client->nm_socket, &req, sizeof(req)) < 0) {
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
    snprintf(ss_request, sizeof(ss_request), "DELETE|%s|%s\n", filename, client->username);
    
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
    
    if (send_message(client->nm_socket, &req, sizeof(req)) < 0) {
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
    snprintf(ss_request, sizeof(ss_request), "STREAM|%s|%s\n", filename, client->username);
    
    if (send_message(ss_socket, ss_request, strlen(ss_request)) < 0) {
        LOG_ERROR("CLIENT", "Failed to send STREAM request to storage server");
        close(ss_socket);
        return -1;
    }
    
    /* Receive streamed words with delay */
    printf("Streaming file: %s\n", filename);
    printf("---\n");
    
    while (1) {
        char word[256];
        bytes = recv_message(ss_socket, word, sizeof(word) - 1);
        
        if (bytes <= 0) {
            /* Connection closed or error */
            break;
        }
        
        word[bytes] = '\0';
        
        /* Check for end of stream marker */
        if (strcmp(word, "END_STREAM") == 0) {
            break;
        }
        
        /* Print word */
        printf("%s ", word);
        fflush(stdout);
    }
    
    printf("\n---\nStream complete\n");
    
    close(ss_socket);
    return 0;
}

int handle_list_users(ClientState *client) {
    LOG_INFO("CLIENT", "Handling LIST_USERS command");
    
    /* Build request */
    ClientRequest req;
    memset(&req, 0, sizeof(req));
    strncpy(req.username, client->username, sizeof(req.username) - 1);
    req.cmd_type = CMD_LIST_USERS;
    
    /* Send request to name server */
    if (send_message(client->nm_socket, &req, sizeof(req)) < 0) {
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
    printf("Connected Users:\n%s", response);
    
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
    if (send_message(client->nm_socket, &req, sizeof(req)) < 0) {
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
    if (send_message(client->nm_socket, &req, sizeof(req)) < 0) {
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
    
    if (send_message(client->nm_socket, &req, sizeof(req)) < 0) {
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
    snprintf(ss_request, sizeof(ss_request), "EXEC|%s|%s\n", filename, client->username);
    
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

/* Internal helpers */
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
    
    return send_message(client->nm_socket, &req, sizeof(req));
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
    
    if (send_message(client->nm_socket, &reg_req, sizeof(reg_req)) < 0) {
        LOG_ERROR("CLIENT", "Failed to register with name server");
        close(client->nm_socket);
        client->nm_socket = -1;
        return -1;
    }
    
    /* Receive acknowledgment */
    char ack[512];
    int bytes = recv_message(client->nm_socket, ack, sizeof(ack));
    if (bytes > 0) {
        ack[bytes] = '\0';
        LOG_INFO("CLIENT", "Registration response: %s", ack);
    }
    
    LOG_INFO("CLIENT", "Successfully connected to Name Server");
    return 0;
}
