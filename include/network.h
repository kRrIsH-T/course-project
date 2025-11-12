#ifndef NETWORK_H
#define NETWORK_H

#include <sys/socket.h>
#include <netinet/in.h>
#include <stdint.h>
#include <stddef.h>

/* Generic message structure for protocol */
typedef struct {
    uint32_t msg_type;
    uint32_t length;
} MsgHeader;

typedef struct {
    MsgHeader header;
    uint8_t *payload;
} Message;

/* Socket creation and connection */
int create_server_socket(const char *ip, uint16_t port, int backlog);
int create_client_socket(const char *server_ip, uint16_t server_port);
int accept_connection(int server_socket, struct sockaddr_in *client_addr);

/* Send and receive data */
int send_message(int socket, const void *buffer, size_t len);
int recv_message(int socket, void *buffer, size_t max_len);

/* Message-based send/receive */
int send_msg(int socket, const Message *msg);
int recv_msg(int socket, Message *msg);

/* Connection management */
void close_connection(int socket);
int set_socket_timeout(int socket, int timeout_sec);
int set_socket_non_blocking(int socket);

/* Helper functions */
char* get_ip_string(struct sockaddr_in *addr, char *buffer, size_t len);
uint16_t get_port(struct sockaddr_in *addr);

#endif /* NETWORK_H */
