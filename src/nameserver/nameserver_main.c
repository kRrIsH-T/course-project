/*
 * nameserver_main.c - Name Server main entry point
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <signal.h>
#include <time.h>
#include "nameserver.h"
#include "network.h"
#include "logging.h"
#include "protocol.h"

#define NM_IP "0.0.0.0"
#define NM_PORT 9000

NameServerState *g_nameserver;
int g_server_socket = -1;

/* Thread argument for client handler */
typedef struct {
    NameServerState *ns;
    int client_socket;
} ClientHandlerArgs;

/* Thread function to handle client/SS connections */
void *client_handler_thread(void *arg) {
    ClientHandlerArgs *args = (ClientHandlerArgs *)arg;
    NameServerState *ns = args->ns;
    int client_socket = args->client_socket;
    free(args);
    
    LOG_INFO("NAMESERVER", "Handler thread started for socket %d", client_socket);
    
    while (1) {
        Message msg;
        int recv_ret = recv_msg(client_socket, &msg);
        
        if (recv_ret <= 0) {
            LOG_INFO("NAMESERVER", "Connection closed (socket %d)", client_socket);
            break;
        }
        
        LOG_INFO("NAMESERVER", "Received message: type=%d, length=%d", 
                 msg.header.msg_type, msg.header.length);
        
        /* Dispatch based on message type */
        if (msg.header.msg_type == MSG_SS_REGISTER) {
            /* Storage server registration */
            const char *payload = (const char *)msg.payload;
            char ss_id[64], file_list[2048];
            int ss_port;
            
            /* Parse: ss_id,port,file1,file2,file3,... */
            const char *comma1 = strchr(payload, ',');
            if (comma1 == NULL) {
                LOG_ERROR("NAMESERVER", "Invalid SS register format");
                free(msg.payload);
                continue;
            }
            
            strncpy(ss_id, payload, comma1 - payload);
            ss_id[comma1 - payload] = '\0';
            
            const char *comma2 = strchr(comma1 + 1, ',');
            if (comma2 == NULL) {
                /* No files, just ID and port */
                ss_port = atoi(comma1 + 1);
                file_list[0] = '\0';
            } else {
                char port_str[16];
                strncpy(port_str, comma1 + 1, comma2 - comma1 - 1);
                port_str[comma2 - comma1 - 1] = '\0';
                ss_port = atoi(port_str);
                strncpy(file_list, comma2 + 1, sizeof(file_list) - 1);
                file_list[sizeof(file_list) - 1] = '\0';
            }
            
            /* Get client IP (simplified - use 127.0.0.1 for local testing) */
            char ss_ip[16] = "127.0.0.1";
            
            /* Parse nm_port and client_port - for now use same port */
            int reg_ret = nameserver_register_storage_server(ns, ss_id, ss_ip, 
                                                             (uint16_t)ss_port, (uint16_t)ss_port, file_list);
            
            /* Send acknowledgment */
            Message resp;
            resp.header.msg_type = MSG_ACK;
            if (reg_ret == 0) {
                const char *ack_msg = "OK";
                resp.header.length = strlen(ack_msg) + 1;
                resp.payload = (uint8_t *)malloc(resp.header.length);
                strcpy((char *)resp.payload, ack_msg);
            } else {
                const char *err_msg = "ERROR";
                resp.header.length = strlen(err_msg) + 1;
                resp.payload = (uint8_t *)malloc(resp.header.length);
                strcpy((char *)resp.payload, err_msg);
            }
            send_msg(client_socket, &resp);
            free(resp.payload);
            
        } else if (msg.header.msg_type == MSG_CLIENT_REQUEST) {
            /* Client command - delegate to nameserver_handle_client_request */
            ClientRequest req;
            memcpy(&req, msg.payload, sizeof(ClientRequest));
            nameserver_handle_client_request(ns, client_socket, &req);
            
        } else if (msg.header.msg_type == MSG_HEARTBEAT) {
            /* Heartbeat from storage server */
            const char *ss_id = (const char *)msg.payload;
            LOG_DEBUG("NAMESERVER", "Heartbeat from SS: %s", ss_id);
            
            /* Update last_heartbeat timestamp */
            for (int i = 0; i < ns->ss_count; i++) {
                if (strcmp(ns->storage_servers[i].ss_id, ss_id) == 0) {
                    ns->storage_servers[i].last_heartbeat = time(NULL);
                    break;
                }
            }
            
            /* Send ACK */
            Message resp;
            resp.header.msg_type = MSG_ACK;
            const char *ack_msg = "OK";
            resp.header.length = strlen(ack_msg) + 1;
            resp.payload = (uint8_t *)malloc(resp.header.length);
            strcpy((char *)resp.payload, ack_msg);
            send_msg(client_socket, &resp);
            free(resp.payload);
            
        } else {
            LOG_WARN("NAMESERVER", "Unknown message type: %d", msg.header.msg_type);
        }
        
        free(msg.payload);
    }
    
    close(client_socket);
    LOG_INFO("NAMESERVER", "Handler thread terminated for socket %d", client_socket);
    return NULL;
}

/* Thread to monitor storage server health */
void *health_monitor_thread(void *arg) {
    NameServerState *ns = (NameServerState *)arg;
    
    LOG_INFO("NAMESERVER", "Health monitor thread started");
    
    while (1) {
        sleep(10);  /* Check every 10 seconds */
        
        time_t now = time(NULL);
        for (int i = 0; i < ns->ss_count; i++) {
            if (ns->storage_servers[i].is_active &&
                (now - ns->storage_servers[i].last_heartbeat) > 30) {
                LOG_WARN("NAMESERVER", "Storage server %s timeout (>30s)", 
                         ns->storage_servers[i].ss_id);
                nameserver_detect_ss_failure(ns, ns->storage_servers[i].ss_id);
            }
        }
    }
    
    return NULL;
}

void signal_handler(int sig) {
    (void)sig;  /* Suppress unused parameter warning */
    printf("\n\nShutting down Name Server...\n");
    if (g_nameserver) {
        nameserver_cleanup(g_nameserver);
    }
    if (g_server_socket >= 0) {
        close(g_server_socket);
    }
    exit(0);
}

int main(int argc, char *argv[]) {
    char ip[16] = NM_IP;
    uint16_t port = NM_PORT;
    
    /* Parse command line arguments */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-ip") == 0 && i + 1 < argc) {
            strncpy(ip, argv[i + 1], sizeof(ip) - 1);
        } else if (strcmp(argv[i], "-port") == 0 && i + 1 < argc) {
            port = (uint16_t)atoi(argv[i + 1]);
        }
    }
    
    /* Initialize logger */
    init_logger("logs/nameserver.log", LOG_INFO);
    
    LOG_INFO("NAMESERVER", "Starting Name Server...");
    printf("Starting Name Server on %s:%d\n", ip, port);
    
    /* Set up signal handler */
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);
    
    /* Initialize name server */
    g_nameserver = nameserver_init(ip, port);
    if (!g_nameserver) {
        printf("ERROR: Failed to initialize Name Server\n");
        return 1;
    }
    
    /* Create TCP server socket */
    g_server_socket = create_server_socket(ip, port, 20);
    if (g_server_socket < 0) {
        LOG_FATAL("NAMESERVER", "Failed to create server socket");
        nameserver_cleanup(g_nameserver);
        return 1;
    }
    
    LOG_INFO("NAMESERVER", "Name Server listening on port %d", port);
    printf("Name Server is running on port %d. Press Ctrl+C to stop.\n", port);
    
    /* Start health monitor thread */
    pthread_t health_thread;
    if (pthread_create(&health_thread, NULL, health_monitor_thread, g_nameserver) != 0) {
        LOG_ERROR("NAMESERVER", "Failed to create health monitor thread");
    } else {
        pthread_detach(health_thread);
    }
    
    /* Main accept loop */
    while (1) {
        struct sockaddr_in client_addr;
        int client_socket = accept_connection(g_server_socket, &client_addr);
        if (client_socket < 0) {
            LOG_ERROR("NAMESERVER", "Failed to accept connection");
            continue;
        }
        
        LOG_INFO("NAMESERVER", "Accepted new connection (socket %d)", client_socket);
        
        /* Create thread to handle this connection */
        ClientHandlerArgs *args = (ClientHandlerArgs *)malloc(sizeof(ClientHandlerArgs));
        args->ns = g_nameserver;
        args->client_socket = client_socket;
        
        pthread_t thread;
        if (pthread_create(&thread, NULL, client_handler_thread, args) != 0) {
            LOG_ERROR("NAMESERVER", "Failed to create handler thread");
            free(args);
            close(client_socket);
        } else {
            pthread_detach(thread);  /* Let thread clean itself up */
        }
    }
    
    /* Cleanup (unreachable in current design) */
    close(g_server_socket);
    nameserver_cleanup(g_nameserver);
    
    return 0;
}
