<<<<<<< HEAD
/*
 * network.c - Network utility functions
 * TCP socket creation, connection, and data transfer
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include "network.h"
#include "logging.h"

/* Create a server socket that listens on specified IP and port */
int create_server_socket(const char *ip, uint16_t port, int backlog) {
    int server_socket;
    struct sockaddr_in server_addr;
    int opt = 1;
    
    /* Create socket */
    server_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (server_socket < 0) {
        LOG_ERROR("NETWORK", "Socket creation failed: %s", strerror(errno));
        return -1;
    }
    
    /* Set socket options to reuse address */
    if (setsockopt(server_socket, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        LOG_ERROR("NETWORK", "Setsockopt failed: %s", strerror(errno));
        close(server_socket);
        return -1;
    }
    
    /* Bind socket */
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(port);
    
    if (strcmp(ip, "0.0.0.0") == 0 || strcmp(ip, "") == 0) {
        server_addr.sin_addr.s_addr = INADDR_ANY;
    } else {
        if (inet_pton(AF_INET, ip, &server_addr.sin_addr) <= 0) {
            LOG_ERROR("NETWORK", "Invalid IP address: %s", ip);
            close(server_socket);
            return -1;
        }
    }
    
    if (bind(server_socket, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        LOG_ERROR("NETWORK", "Bind failed on %s:%d: %s", ip, port, strerror(errno));
        close(server_socket);
        return -1;
    }
    
    /* Listen for connections */
    if (listen(server_socket, backlog) < 0) {
        LOG_ERROR("NETWORK", "Listen failed: %s", strerror(errno));
        close(server_socket);
        return -1;
    }
    
    LOG_INFO("NETWORK", "Server socket created on %s:%d", ip, port);
    return server_socket;
}

/* Create a client socket and connect to server */
int create_client_socket(const char *server_ip, uint16_t server_port) {
    int client_socket;
    struct sockaddr_in server_addr;
    
    /* Create socket */
    client_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (client_socket < 0) {
        LOG_ERROR("NETWORK", "Socket creation failed: %s", strerror(errno));
        return -1;
    }
    
    /* Setup server address */
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(server_port);
    
    if (inet_pton(AF_INET, server_ip, &server_addr.sin_addr) <= 0) {
        LOG_ERROR("NETWORK", "Invalid server IP: %s", server_ip);
        close(client_socket);
        return -1;
    }
    
    /* Connect to server */
    if (connect(client_socket, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        LOG_ERROR("NETWORK", "Connection to %s:%d failed: %s", 
                  server_ip, server_port, strerror(errno));
        close(client_socket);
        return -1;
    }
    
    LOG_INFO("NETWORK", "Connected to %s:%d", server_ip, server_port);
    return client_socket;
}

/* Accept incoming connection */
int accept_connection(int server_socket, struct sockaddr_in *client_addr) {
    socklen_t addr_len = sizeof(struct sockaddr_in);
    int client_socket;
    
    client_socket = accept(server_socket, (struct sockaddr *)client_addr, &addr_len);
    if (client_socket < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
            LOG_ERROR("NETWORK", "Accept failed: %s", strerror(errno));
        }
        return -1;
    }
    
    char ip_str[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &client_addr->sin_addr, ip_str, INET_ADDRSTRLEN);
    LOG_INFO("NETWORK", "Accepted connection from %s:%d", 
             ip_str, ntohs(client_addr->sin_port));
    
    return client_socket;
}

/* Send message through socket */
int send_message(int socket, const void *buffer, size_t len) {
    size_t total_sent = 0;
    ssize_t sent;
    
    while (total_sent < len) {
        sent = send(socket, (char *)buffer + total_sent, len - total_sent, 0);
        if (sent < 0) {
            if (errno == EINTR) continue;  /* Interrupted, try again */
            LOG_ERROR("NETWORK", "Send failed: %s", strerror(errno));
            return -1;
        }
        if (sent == 0) {
            LOG_ERROR("NETWORK", "Connection closed by peer");
            return -1;
        }
        total_sent += sent;
    }
    
    return total_sent;
}

/* Receive message from socket */
int recv_message(int socket, void *buffer, size_t max_len) {
    ssize_t received = recv(socket, buffer, max_len, 0);
    
    if (received < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
            LOG_ERROR("NETWORK", "Receive failed: %s", strerror(errno));
        }
        return -1;
    }
    
    if (received == 0) {
        LOG_INFO("NETWORK", "Connection closed by peer");
        return 0;
    }
    
    return received;
}

/* Close connection */
void close_connection(int socket) {
    if (socket >= 0) {
        close(socket);
        LOG_INFO("NETWORK", "Connection closed");
    }
}

/* Set socket timeout */
int set_socket_timeout(int socket, int timeout_sec) {
    struct timeval tv;
    tv.tv_sec = timeout_sec;
    tv.tv_usec = 0;
    
    if (setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) < 0) {
        LOG_ERROR("NETWORK", "Failed to set receive timeout: %s", strerror(errno));
        return -1;
    }
    
    if (setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) < 0) {
        LOG_ERROR("NETWORK", "Failed to set send timeout: %s", strerror(errno));
        return -1;
    }
    
    return 0;
}

/* Set socket to non-blocking mode */
int set_socket_non_blocking(int socket) {
    int flags = fcntl(socket, F_GETFL, 0);
    if (flags < 0) {
        LOG_ERROR("NETWORK", "Failed to get socket flags: %s", strerror(errno));
        return -1;
    }
    
    if (fcntl(socket, F_SETFL, flags | O_NONBLOCK) < 0) {
        LOG_ERROR("NETWORK", "Failed to set non-blocking: %s", strerror(errno));
        return -1;
    }
    
    return 0;
}

/* Get IP string from sockaddr_in */
char* get_ip_string(struct sockaddr_in *addr, char *buffer, size_t len) {
    inet_ntop(AF_INET, &addr->sin_addr, buffer, len);
    return buffer;
}

/* Get port from sockaddr_in */
uint16_t get_port(struct sockaddr_in *addr) {
    return ntohs(addr->sin_port);
}

/* Send a Message struct (header + payload) */
int send_msg(int socket, const Message *msg) {
    /* Send header first */
    ssize_t sent = send(socket, &msg->header, sizeof(MsgHeader), 0);
    if (sent < 0) {
        LOG_ERROR("NETWORK", "Failed to send message header: %s", strerror(errno));
        return -1;
    }
    
    /* Send payload if present */
    if (msg->header.length > 0 && msg->payload != NULL) {
        sent = send(socket, msg->payload, msg->header.length, 0);
        if (sent < 0) {
            LOG_ERROR("NETWORK", "Failed to send message payload: %s", strerror(errno));
            return -1;
        }
    }
    
    return (int)(sizeof(MsgHeader) + msg->header.length);
}

/* Receive a Message struct (header + payload) */
int recv_msg(int socket, Message *msg) {
    /* Receive header first */
    ssize_t received = recv(socket, &msg->header, sizeof(MsgHeader), MSG_WAITALL);
    if (received <= 0) {
        if (received == 0) {
            LOG_DEBUG("NETWORK", "Connection closed by peer");
        } else {
            LOG_ERROR("NETWORK", "Failed to receive message header: %s", strerror(errno));
        }
        return received;
    }
    
    /* Allocate and receive payload */
    if (msg->header.length > 0) {
        msg->payload = (uint8_t *)malloc(msg->header.length + 1);
        if (msg->payload == NULL) {
            LOG_ERROR("NETWORK", "Failed to allocate memory for payload");
            return -1;
        }
        
        received = recv(socket, msg->payload, msg->header.length, MSG_WAITALL);
        if (received <= 0) {
            free(msg->payload);
            msg->payload = NULL;
            if (received == 0) {
                LOG_DEBUG("NETWORK", "Connection closed while receiving payload");
            } else {
                LOG_ERROR("NETWORK", "Failed to receive payload: %s", strerror(errno));
            }
            return received;
        }
        
        msg->payload[msg->header.length] = '\0';  /* Null-terminate for safety */
    } else {
        msg->payload = NULL;
    }
    
    return (int)(sizeof(MsgHeader) + msg->header.length);
}
=======
/*
 * network.c - Network utility functions
 * TCP socket creation, connection, and data transfer
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netdb.h>
#include "network.h"
#include "logging.h"

/* Create a server socket that listens on specified IP and port */
int create_server_socket(const char *ip, uint16_t port, int backlog) {
    int server_socket;
    struct sockaddr_in server_addr;
    int opt = 1;
    
    /* Create socket */
    server_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (server_socket < 0) {
        LOG_ERROR("NETWORK", "Socket creation failed: %s", strerror(errno));
        return -1;
    }
    
    /* Set socket options to reuse address */
    if (setsockopt(server_socket, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        LOG_ERROR("NETWORK", "Setsockopt failed: %s", strerror(errno));
        close(server_socket);
        return -1;
    }
    
    /* Bind socket */
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(port);
    
    if (strcmp(ip, "0.0.0.0") == 0 || strcmp(ip, "") == 0) {
        server_addr.sin_addr.s_addr = INADDR_ANY;
    } else {
        if (inet_pton(AF_INET, ip, &server_addr.sin_addr) <= 0) {
            LOG_ERROR("NETWORK", "Invalid IP address: %s", ip);
            close(server_socket);
            return -1;
        }
    }
    
    if (bind(server_socket, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        LOG_ERROR("NETWORK", "Bind failed on %s:%d: %s", ip, port, strerror(errno));
        close(server_socket);
        return -1;
    }
    
    /* Listen for connections */
    if (listen(server_socket, backlog) < 0) {
        LOG_ERROR("NETWORK", "Listen failed: %s", strerror(errno));
        close(server_socket);
        return -1;
    }
    
    LOG_INFO("NETWORK", "Server socket created on %s:%d", ip, port);
    return server_socket;
}

/* Create a client socket and connect to server */
int create_client_socket(const char *server_ip, uint16_t server_port) {
    int client_socket;
    struct sockaddr_in server_addr;
    
    /* Create socket */
    client_socket = socket(AF_INET, SOCK_STREAM, 0);
    if (client_socket < 0) {
        LOG_ERROR("NETWORK", "Socket creation failed: %s", strerror(errno));
        return -1;
    }
    
    /* Setup server address */
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(server_port);
    
    /* Try direct IP conversion first */
    if (inet_pton(AF_INET, server_ip, &server_addr.sin_addr) <= 0) {
        /* If direct conversion fails, try hostname resolution */
        struct addrinfo hints, *result;
        memset(&hints, 0, sizeof(hints));
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        
        int status = getaddrinfo(server_ip, NULL, &hints, &result);
        if (status != 0) {
            LOG_ERROR("NETWORK", "Failed to resolve hostname %s: %s", server_ip, gai_strerror(status));
            close(client_socket);
            return -1;
        }
        
        /* Copy the resolved address */
        struct sockaddr_in *resolved_addr = (struct sockaddr_in *)result->ai_addr;
        server_addr.sin_addr = resolved_addr->sin_addr;
        freeaddrinfo(result);
        
        LOG_DEBUG("NETWORK", "Resolved hostname %s to IP", server_ip);
    }
    
    /* Connect to server */
    if (connect(client_socket, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        LOG_ERROR("NETWORK", "Connection to %s:%d failed: %s", 
                  server_ip, server_port, strerror(errno));
        close(client_socket);
        return -1;
    }
    
    LOG_INFO("NETWORK", "Connected to %s:%d", server_ip, server_port);
    return client_socket;
}

/* Accept incoming connection */
int accept_connection(int server_socket, struct sockaddr_in *client_addr) {
    socklen_t addr_len = sizeof(struct sockaddr_in);
    int client_socket;
    
    client_socket = accept(server_socket, (struct sockaddr *)client_addr, &addr_len);
    if (client_socket < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
            LOG_ERROR("NETWORK", "Accept failed: %s", strerror(errno));
        }
        return -1;
    }
    
    char ip_str[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &client_addr->sin_addr, ip_str, INET_ADDRSTRLEN);
    LOG_INFO("NETWORK", "Accepted connection from %s:%d", 
             ip_str, ntohs(client_addr->sin_port));
    
    return client_socket;
}

/* Send message through socket */
int send_message(int socket, const void *buffer, size_t len) {
    size_t total_sent = 0;
    ssize_t sent;
    
    while (total_sent < len) {
        sent = send(socket, (char *)buffer + total_sent, len - total_sent, 0);
        if (sent < 0) {
            if (errno == EINTR) continue;  /* Interrupted, try again */
            LOG_ERROR("NETWORK", "Send failed: %s", strerror(errno));
            return -1;
        }
        if (sent == 0) {
            LOG_ERROR("NETWORK", "Connection closed by peer");
            return -1;
        }
        total_sent += sent;
    }
    
    return total_sent;
}

/* Receive message from socket */
int recv_message(int socket, void *buffer, size_t max_len) {
    ssize_t received = recv(socket, buffer, max_len, 0);
    
    if (received < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
            LOG_ERROR("NETWORK", "Receive failed: %s", strerror(errno));
        }
        return -1;
    }
    
    if (received == 0) {
        LOG_INFO("NETWORK", "Connection closed by peer");
        return 0;
    }
    
    return received;
}

/* Close connection */
void close_connection(int socket) {
    if (socket >= 0) {
        close(socket);
        LOG_INFO("NETWORK", "Connection closed");
    }
}

/* Set socket timeout */
int set_socket_timeout(int socket, int timeout_sec) {
    struct timeval tv;
    tv.tv_sec = timeout_sec;
    tv.tv_usec = 0;
    
    if (setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) < 0) {
        LOG_ERROR("NETWORK", "Failed to set receive timeout: %s", strerror(errno));
        return -1;
    }
    
    if (setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) < 0) {
        LOG_ERROR("NETWORK", "Failed to set send timeout: %s", strerror(errno));
        return -1;
    }
    
    return 0;
}

/* Set socket to non-blocking mode */
int set_socket_non_blocking(int socket) {
    int flags = fcntl(socket, F_GETFL, 0);
    if (flags < 0) {
        LOG_ERROR("NETWORK", "Failed to get socket flags: %s", strerror(errno));
        return -1;
    }
    
    if (fcntl(socket, F_SETFL, flags | O_NONBLOCK) < 0) {
        LOG_ERROR("NETWORK", "Failed to set non-blocking: %s", strerror(errno));
        return -1;
    }
    
    return 0;
}

/* Get IP string from sockaddr_in */
char* get_ip_string(struct sockaddr_in *addr, char *buffer, size_t len) {
    inet_ntop(AF_INET, &addr->sin_addr, buffer, len);
    return buffer;
}

/* Get port from sockaddr_in */
uint16_t get_port(struct sockaddr_in *addr) {
    return ntohs(addr->sin_port);
}

/* Send a Message struct (header + payload) */
int send_msg(int socket, const Message *msg) {
    /* Send header first */
    ssize_t sent = send(socket, &msg->header, sizeof(MsgHeader), 0);
    if (sent < 0) {
        LOG_ERROR("NETWORK", "Failed to send message header: %s", strerror(errno));
        return -1;
    }
    
    /* Send payload if present */
    if (msg->header.length > 0 && msg->payload != NULL) {
        sent = send(socket, msg->payload, msg->header.length, 0);
        if (sent < 0) {
            LOG_ERROR("NETWORK", "Failed to send message payload: %s", strerror(errno));
            return -1;
        }
    }
    
    return (int)(sizeof(MsgHeader) + msg->header.length);
}

/* Receive a Message struct (header + payload) */
int recv_msg(int socket, Message *msg) {
    /* Receive header first */
    ssize_t received = recv(socket, &msg->header, sizeof(MsgHeader), MSG_WAITALL);
    if (received <= 0) {
        if (received == 0) {
            LOG_DEBUG("NETWORK", "Connection closed by peer");
        } else {
            LOG_ERROR("NETWORK", "Failed to receive message header: %s", strerror(errno));
        }
        return received;
    }
    
    /* Allocate and receive payload */
    if (msg->header.length > 0) {
        msg->payload = (uint8_t *)malloc(msg->header.length + 1);
        if (msg->payload == NULL) {
            LOG_ERROR("NETWORK", "Failed to allocate memory for payload");
            return -1;
        }
        
        received = recv(socket, msg->payload, msg->header.length, MSG_WAITALL);
        if (received <= 0) {
            free(msg->payload);
            msg->payload = NULL;
            if (received == 0) {
                LOG_DEBUG("NETWORK", "Connection closed while receiving payload");
            } else {
                LOG_ERROR("NETWORK", "Failed to receive payload: %s", strerror(errno));
            }
            return received;
        }
        
        msg->payload[msg->header.length] = '\0';  /* Null-terminate for safety */
    } else {
        msg->payload = NULL;
    }
    
    return (int)(sizeof(MsgHeader) + msg->header.length);
}
>>>>>>> f63344cb43affe333a96c20cb4e5fca6e5f5d6f8
