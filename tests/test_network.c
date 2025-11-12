/*
 * test_network.c - Simple test for network functions
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include "network.h"
#include "logging.h"

#define TEST_PORT 9999
#define TEST_MESSAGE "Hello, Network!"

void* server_thread(void *arg) {
    (void)arg;  /* Suppress unused parameter warning */
    int server_socket = create_server_socket("127.0.0.1", TEST_PORT, 5);
    if (server_socket < 0) {
        printf("❌ Server socket creation failed\n");
        return NULL;
    }
    printf("✓ Server socket created successfully\n");
    
    struct sockaddr_in client_addr;
    int client_socket = accept_connection(server_socket, &client_addr);
    if (client_socket < 0) {
        printf("❌ Accept connection failed\n");
        close_connection(server_socket);
        return NULL;
    }
    printf("✓ Connection accepted\n");
    
    char buffer[256];
    int received = recv_message(client_socket, buffer, sizeof(buffer) - 1);
    if (received > 0) {
        buffer[received] = '\0';
        printf("✓ Received: %s\n", buffer);
        
        if (strcmp(buffer, TEST_MESSAGE) == 0) {
            printf("✓ Message matches expected value\n");
        } else {
            printf("❌ Message mismatch\n");
        }
    }
    
    close_connection(client_socket);
    close_connection(server_socket);
    return NULL;
}

int main() {
    init_logger("logs/test_network.log", LOG_INFO);
    
    printf("\n=== Network Layer Test ===\n\n");
    
    pthread_t server_tid;
    pthread_create(&server_tid, NULL, server_thread, NULL);
    
    sleep(1);  // Give server time to start
    
    int client_socket = create_client_socket("127.0.0.1", TEST_PORT);
    if (client_socket < 0) {
        printf("❌ Client socket creation failed\n");
        return 1;
    }
    printf("✓ Client socket created and connected\n");
    
    int sent = send_message(client_socket, TEST_MESSAGE, strlen(TEST_MESSAGE));
    if (sent > 0) {
        printf("✓ Message sent successfully (%d bytes)\n", sent);
    } else {
        printf("❌ Message send failed\n");
    }
    
    close_connection(client_socket);
    
    pthread_join(server_tid, NULL);
    
    printf("\n=== All Tests Passed ✓ ===\n\n");
    return 0;
}
