/*
 * storageserver_main.c - Storage Server main entry point
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include "storageserver.h"
#include "logging.h"

StorageServerState *g_storageserver;

void signal_handler(int sig) {
    (void)sig;
    printf("\n\nShutting down Storage Server...\n");
    if (g_storageserver) {
        storageserver_cleanup(g_storageserver);
    }
    exit(0);
}

int main(int argc, char *argv[]) {
    char ss_id[64] = "SS_DEFAULT";
    char ip[16] = "127.0.0.1";
    uint16_t nm_port = 9000;
    uint16_t client_port = 9100;
    char data_dir[512] = "data/ss_default";
    char nm_ip[16] = "127.0.0.1";
    
    /* Parse command line arguments: nm_ip nm_port ss_ip ss_port data_dir ss_id */
    if (argc >= 6) {
        strncpy(nm_ip, argv[1], sizeof(nm_ip) - 1);
        nm_port = (uint16_t)atoi(argv[2]);
        strncpy(ip, argv[3], sizeof(ip) - 1);
        client_port = (uint16_t)atoi(argv[4]);
        strncpy(data_dir, argv[5], sizeof(data_dir) - 1);
        if (argc >= 7) {
            strncpy(ss_id, argv[6], sizeof(ss_id) - 1);
        }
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
    printf("Starting Storage Server %s on %s:%d\n", ss_id, ip, client_port);
    
    /* Initialize storage server */
    g_storageserver = storageserver_init(ss_id, ip, nm_port, client_port, data_dir);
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
    
    /* Register with name server */
    if (storageserver_register_with_nameserver(g_storageserver) < 0) {
        printf("ERROR: Failed to register with Name Server\n");
        storageserver_cleanup(g_storageserver);
        return 1;
    }
    
    /* Start client server */
    if (storageserver_start_client_server(g_storageserver) < 0) {
        printf("ERROR: Failed to start client server\n");
        storageserver_cleanup(g_storageserver);
        return 1;
    }
    
    printf("Storage Server is running. Press Ctrl+C to stop.\n");
    
    /* Main loop - keep server running */
    while (1) {
        sleep(1);
        /* TODO: Periodic heartbeat, replication checks, etc. */
    }
    
    return 0;
}
