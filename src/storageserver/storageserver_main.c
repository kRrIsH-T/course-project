/*
 * storageserver_main.c - Storage Server main entry point
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <signal.h>
#include "storageserver.h"
#include "logging.h"
#include "network.h"

StorageServerState *g_storageserver;

/* Heartbeat thread - sends periodic heartbeats to Name Server */
void* heartbeat_thread(void *arg) {
    StorageServerState *ss = (StorageServerState *)arg;
    
    LOG_INFO("STORAGESERVER", "Heartbeat thread started");
    
    while (1) {
        sleep(10); /* Send heartbeat every 10 seconds */
        
        /* Create heartbeat message */
        Message msg;
        msg.header.msg_type = MSG_HEARTBEAT;
        msg.header.length = strlen(ss->ss_id) + 1;
        msg.payload = (uint8_t *)malloc(msg.header.length);
        if (!msg.payload) {
            LOG_ERROR("STORAGESERVER", "Failed to allocate heartbeat payload");
            continue;
        }
        strcpy((char *)msg.payload, ss->ss_id);
        
        /* Send to Name Server */
        int ret = send_msg(ss->nm_socket, &msg);
        if (ret < 0) {
            LOG_WARNING("STORAGESERVER", "Failed to send heartbeat");
            free(msg.payload);
            continue;
        }
        
        free(msg.payload);
        
        /* Receive ACK (optional - non-blocking would be better) */
        Message ack;
        ret = recv_msg(ss->nm_socket, &ack);
        if (ret > 0) {
            LOG_DEBUG("STORAGESERVER", "Heartbeat acknowledged");
            free(ack.payload);
        }
    }
    
    return NULL;
}

/* Async-signal-safe shutdown: the accept/handler threads are detached and
 * still touch g_storageserver, so we must not free it or destroy its mutex
 * from signal context. Just exit; the OS reclaims everything. */
void signal_handler(int sig) {
    (void)sig;
    const char *msg = "\nShutting down Storage Server...\n";
    ssize_t r = write(STDOUT_FILENO, msg, strlen(msg));
    (void)r;
    _exit(0);
}

int main(int argc, char *argv[]) {
    char ss_id[64] = "SS_DEFAULT";
    char ip[16] = "127.0.0.1";
    uint16_t nm_port = 9000;
    uint16_t client_port = 9100;
    char data_dir[512] = "data/ss_default";
    char nm_ip[16] = "127.0.0.1";
    
    /* Parse command line arguments: ss_id nm_ip nm_port client_port data_dir */
    if (argc >= 6) {
        strncpy(ss_id, argv[1], sizeof(ss_id) - 1);
        strncpy(nm_ip, argv[2], sizeof(nm_ip) - 1);
        nm_port = (uint16_t)atoi(argv[3]);
        client_port = (uint16_t)atoi(argv[4]);
        strncpy(data_dir, argv[5], sizeof(data_dir) - 1);
    } else {
        /* Also support flag-based arguments */
        for (int i = 1; i < argc; i++) {
            if (strcmp(argv[i], "-id") == 0 && i + 1 < argc) {
                strncpy(ss_id, argv[i + 1], sizeof(ss_id) - 1);
            } else if (strcmp(argv[i], "-ip") == 0 && i + 1 < argc) {
                strncpy(ip, argv[i + 1], sizeof(ip) - 1);
            } else if (strcmp(argv[i], "-nm_port") == 0 && i + 1 < argc) {
                nm_port = (uint16_t)atoi(argv[i + 1]);
            } else if (strcmp(argv[i], "-client_port") == 0 && i + 1 < argc) {
                client_port = (uint16_t)atoi(argv[i + 1]);
            } else if (strcmp(argv[i], "-data_dir") == 0 && i + 1 < argc) {
                strncpy(data_dir, argv[i + 1], sizeof(data_dir) - 1);
            } else if (strcmp(argv[i], "-nm_ip") == 0 && i + 1 < argc) {
                strncpy(nm_ip, argv[i + 1], sizeof(nm_ip) - 1);
            }
        }
    }
    
    /* Initialize logger */
    char log_file[256];
    snprintf(log_file, sizeof(log_file), "logs/storageserver_%s.log", ss_id);
    init_logger(log_file, LOG_INFO);
    
    LOG_INFO("STORAGESERVER", "Starting Storage Server %s", ss_id);
    printf("Starting Storage Server %s on %s:%d\n", ss_id, nm_ip, client_port);

    /* Clean shutdown on Ctrl+C / SIGTERM */
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);

    /* Initialize storage server - use "127.0.0.1" as the SS's own listening IP */
    g_storageserver = storageserver_init(ss_id, "127.0.0.1", nm_port, client_port, data_dir);
    if (!g_storageserver) {
        printf("ERROR: Failed to initialize Storage Server\n");
        return 1;
    }
    
    /* Connect to name server */
    if (storageserver_connect_nameserver(g_storageserver, nm_ip, nm_port) < 0) {
        printf("ERROR: Failed to connect to Name Server\n");
        storageserver_cleanup(g_storageserver);
        return 1;
    }
    
    /* Start the client-facing listener BEFORE registering. Registration makes
     * the NM immediately call back into us (SET_REPLICA, and the RESTORE/READ
     * traffic that mirrors existing data), so the port has to be accepting
     * connections by then or that first push is refused. */
    if (storageserver_start_client_server(g_storageserver) < 0) {
        printf("ERROR: Failed to start client server\n");
        storageserver_cleanup(g_storageserver);
        return 1;
    }

    /* Register with name server */
    if (storageserver_register_with_nameserver(g_storageserver) < 0) {
        printf("ERROR: Failed to register with Name Server\n");
        storageserver_cleanup(g_storageserver);
        return 1;
    }
    
    /* Start heartbeat thread */
    pthread_t hb_thread;
    if (pthread_create(&hb_thread, NULL, heartbeat_thread, g_storageserver) != 0) {
        LOG_ERROR("STORAGESERVER", "Failed to create heartbeat thread");
        storageserver_cleanup(g_storageserver);
        return 1;
    }
    pthread_detach(hb_thread);
    LOG_INFO("STORAGESERVER", "Heartbeat thread started");
    
    printf("Storage Server is running. Press Ctrl+C to stop.\n");
    
    /* Main loop - keep server running */
    while (1) {
        sleep(1);
    }
    
    return 0;
}
