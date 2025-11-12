/*
 * test_nameserver.c - Test Name Server registration and file lookup
 */

#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include "network.h"
#include "protocol.h"
#include "logging.h"

#define NS_IP "127.0.0.1"
#define NS_PORT 9000

/* Test storage server registration */
int test_ss_registration() {
    printf("\n=== Testing Storage Server Registration ===\n");
    
    /* Connect to name server */
    int sock = create_client_socket(NS_IP, NS_PORT);
    if (sock < 0) {
        printf("FAIL: Could not connect to Name Server at %s:%d\n", NS_IP, NS_PORT);
        printf("      Make sure Name Server is running first!\n");
        return -1;
    }
    
    printf("Connected to Name Server at %s:%d\n", NS_IP, NS_PORT);
    
    /* Prepare registration message: "ss_id,port,file1,file2,file3" */
    const char *reg_payload = "SS-001,8001,/data/file1.txt,/data/file2.txt,/shared/doc.txt";
    
    Message msg;
    msg.header.msg_type = MSG_SS_REGISTER;
    msg.header.length = strlen(reg_payload) + 1;
    msg.payload = (uint8_t *)strdup(reg_payload);
    
    printf("Sending registration: %s\n", reg_payload);
    
    if (send_msg(sock, &msg) < 0) {
        printf("FAIL: Could not send registration message\n");
        free(msg.payload);
        close(sock);
        return -1;
    }
    free(msg.payload);
    
    /* Wait for acknowledgment */
    Message resp;
    if (recv_msg(sock, &resp) <= 0) {
        printf("FAIL: Did not receive acknowledgment\n");
        close(sock);
        return -1;
    }
    
    if (resp.header.msg_type == MSG_ACK) {
        printf("SUCCESS: Received ACK: %s\n", (char *)resp.payload);
        free(resp.payload);
        close(sock);
        return 0;
    } else {
        printf("FAIL: Unexpected response type: %d\n", resp.header.msg_type);
        free(resp.payload);
        close(sock);
        return -1;
    }
}

/* Test second storage server registration */
int test_second_ss_registration() {
    printf("\n=== Testing Second Storage Server Registration ===\n");
    
    int sock = create_client_socket(NS_IP, NS_PORT);
    if (sock < 0) {
        printf("FAIL: Could not connect to Name Server\n");
        return -1;
    }
    
    const char *reg_payload = "SS-002,8002,/backup/file1.txt,/backup/archive.zip";
    
    Message msg;
    msg.header.msg_type = MSG_SS_REGISTER;
    msg.header.length = strlen(reg_payload) + 1;
    msg.payload = (uint8_t *)strdup(reg_payload);
    
    printf("Sending registration: %s\n", reg_payload);
    send_msg(sock, &msg);
    free(msg.payload);
    
    Message resp;
    if (recv_msg(sock, &resp) > 0) {
        printf("SUCCESS: Second SS registered, ACK: %s\n", (char *)resp.payload);
        free(resp.payload);
        close(sock);
        return 0;
    } else {
        printf("FAIL: No acknowledgment received\n");
        close(sock);
        return -1;
    }
}

/* Test heartbeat mechanism */
int test_heartbeat() {
    printf("\n=== Testing Heartbeat ===\n");
    
    int sock = create_client_socket(NS_IP, NS_PORT);
    if (sock < 0) {
        printf("FAIL: Could not connect to Name Server\n");
        return -1;
    }
    
    const char *ss_id = "SS-001";
    
    Message msg;
    msg.header.msg_type = MSG_HEARTBEAT;
    msg.header.length = strlen(ss_id) + 1;
    msg.payload = (uint8_t *)strdup(ss_id);
    
    printf("Sending heartbeat from %s\n", ss_id);
    send_msg(sock, &msg);
    free(msg.payload);
    
    Message resp;
    if (recv_msg(sock, &resp) > 0) {
        printf("SUCCESS: Heartbeat acknowledged: %s\n", (char *)resp.payload);
        free(resp.payload);
        close(sock);
        return 0;
    } else {
        printf("FAIL: No heartbeat acknowledgment\n");
        close(sock);
        return -1;
    }
}

int main(int argc, char *argv[]) {
    printf("==============================================\n");
    printf("Name Server Test Suite - Phase 3\n");
    printf("==============================================\n");
    printf("NOTE: Make sure Name Server is running before running this test!\n");
    printf("      Run: ./nameserver_main\n");
    
    sleep(1);
    
    /* Run tests */
    int tests_passed = 0;
    int tests_failed = 0;
    
    if (test_ss_registration() == 0) {
        tests_passed++;
    } else {
        tests_failed++;
    }
    
    sleep(1);
    
    if (test_second_ss_registration() == 0) {
        tests_passed++;
    } else {
        tests_failed++;
    }
    
    sleep(1);
    
    if (test_heartbeat() == 0) {
        tests_passed++;
    } else {
        tests_failed++;
    }
    
    /* Summary */
    printf("\n==============================================\n");
    printf("Test Results: %d passed, %d failed\n", tests_passed, tests_failed);
    printf("==============================================\n");
    
    if (tests_failed == 0) {
        printf("✓ All tests passed!\n");
        return 0;
    } else {
        printf("✗ Some tests failed\n");
        return 1;
    }
}
