/*
 * test_phase6.c - Phase 6 Integration Test
 * Tests Name Server command routing and access control
 */

#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#define _POSIX_C_SOURCE 200809L
#include "nameserver.h"
#include "storageserver.h"
#include "protocol.h"
#include "network.h"
#include "logging.h"

#define NS_PORT 8080
#define SS_NM_PORT 9000
#define SS_CLIENT_PORT 9001

/* Test state */
typedef struct {
    NameServerState *ns;
    StorageServerState *ss;
    int ns_ready;
    int ss_ready;
} TestState;

/* Mock client socket communication */
int mock_client_request(const char *ns_ip, uint16_t ns_port, 
                        ClientRequest *req, char *response, size_t max_len) {
    int sock = create_client_socket(ns_ip, ns_port);
    if (sock < 0) {
        printf("❌ Failed to connect to Name Server\n");
        return -1;
    }
    
    /* Send request */
    if (send_message(sock, (char *)req, sizeof(ClientRequest)) < 0) {
        printf("❌ Failed to send request\n");
        close(sock);
        return -1;
    }
    
    /* Receive response */
    int bytes = recv(sock, response, max_len - 1, 0);
    if (bytes < 0) {
        printf("❌ Failed to receive response\n");
        close(sock);
        return -1;
    }
    response[bytes] = '\0';
    
    close(sock);
    return bytes;
}

/* Name Server thread */
void* nameserver_thread(void *arg) {
    TestState *state = (TestState *)arg;
    NameServerState *ns = state->ns;
    
    /* Create server socket */
    ns->server_socket = create_server_socket(ns->ip, ns->port, 10);
    if (ns->server_socket < 0) {
        LOG_ERROR("TEST", "Failed to create NS server socket");
        return NULL;
    }
    
    LOG_INFO("TEST", "Name Server listening on port %d", ns->port);
    state->ns_ready = 1;
    
    /* Accept and handle client connections (simplified for testing) */
    while (1) {
        int client_sock = accept(ns->server_socket, NULL, NULL);
        if (client_sock < 0) break;
        
        /* Receive client request */
        ClientRequest req;
        int bytes = recv(client_sock, &req, sizeof(ClientRequest), 0);
        if (bytes > 0) {
            nameserver_handle_client_request(ns, client_sock, &req);
        }
        close(client_sock);
    }
    
    return NULL;
}

int main() {
    init_logger("logs/test_phase6.log", LOG_INFO);
    
    printf("\n=== Phase 6: Name Server Command Routing Tests ===\n\n");
    
    /* Initialize Name Server */
    NameServerState *ns = nameserver_init("127.0.0.1", NS_PORT);
    if (!ns) {
        printf("❌ Failed to initialize Name Server\n");
        return 1;
    }
    printf("✓ Name Server initialized\n");
    
    /* Initialize Storage Server */
    StorageServerState *ss = storageserver_init("SS1", "127.0.0.1", SS_NM_PORT, SS_CLIENT_PORT, "data/test_ss");
    if (!ss) {
        printf("❌ Failed to initialize Storage Server\n");
        return 1;
    }
    printf("✓ Storage Server initialized\n");
    
    /* Register Storage Server with Name Server */
    if (nameserver_register_storage_server(ns, "SS1", "127.0.0.1", SS_NM_PORT, SS_CLIENT_PORT, "") == 0) {
        printf("✓ Storage Server registered with Name Server\n");
    } else {
        printf("❌ Failed to register Storage Server\n");
        return 1;
    }
    
    /* Start Name Server in background thread */
    TestState state = {ns, ss, 0, 1};
    pthread_t ns_thread;
    pthread_create(&ns_thread, NULL, nameserver_thread, &state);
    
    /* Wait for NS to be ready */
    while (!state.ns_ready) usleep(100000);
    usleep(500000); /* Additional wait for socket to be fully ready */
    
    /* Register test users */
    nameserver_register_client(ns, "alice");
    nameserver_register_client(ns, "bob");
    printf("✓ Test users registered\n");
    
    printf("\n--- Test 1: CREATE command ---\n");
    ClientRequest create_req;
    memset(&create_req, 0, sizeof(ClientRequest));
    create_req.cmd_type = CMD_CREATE;
    strcpy(create_req.username, "alice");
    strcpy(create_req.filename, "test.txt");
    
    char response[1024];
    if (mock_client_request("127.0.0.1", NS_PORT, &create_req, response, sizeof(response)) > 0) {
        printf("✓ CREATE response: %s", response);
        if (strncmp(response, "OK:", 3) == 0) {
            printf("✓ File registered in Name Server\n");
            
            /* Extract SS info and create file on SS */
            char ss_ip[16];
            uint16_t ss_port;
            char ss_id[64];
            if (sscanf(response, "OK:%[^:]:%hu:%s", ss_ip, &ss_port, ss_id) == 3) {
                /* Create file on storage server */
                storageserver_create_file(ss, "test.txt", "alice");
                printf("✓ File created on Storage Server\n");
            }
        }
    } else {
        printf("❌ CREATE command failed\n");
    }
    
    printf("\n--- Test 2: VIEW command ---\n");
    ClientRequest view_req;
    memset(&view_req, 0, sizeof(ClientRequest));
    view_req.cmd_type = CMD_VIEW;
    strcpy(view_req.username, "alice");
    view_req.flags = 0x00; /* Simple listing */
    
    if (mock_client_request("127.0.0.1", NS_PORT, &view_req, response, sizeof(response)) > 0) {
        printf("✓ VIEW response:\n%s", response);
    } else {
        printf("❌ VIEW command failed\n");
    }
    
    printf("\n--- Test 3: READ command (with access check) ---\n");
    ClientRequest read_req;
    memset(&read_req, 0, sizeof(ClientRequest));
    read_req.cmd_type = CMD_READ;
    strcpy(read_req.username, "alice");
    strcpy(read_req.filename, "test.txt");
    
    if (mock_client_request("127.0.0.1", NS_PORT, &read_req, response, sizeof(response)) > 0) {
        printf("✓ READ response (alice - owner): %s", response);
        if (strncmp(response, "OK:", 3) == 0) {
            printf("✓ Alice granted read access (owner)\n");
        }
    } else {
        printf("❌ READ command failed\n");
    }
    
    printf("\n--- Test 4: READ command (access denied) ---\n");
    memset(&read_req, 0, sizeof(ClientRequest));
    read_req.cmd_type = CMD_READ;
    strcpy(read_req.username, "bob");
    strcpy(read_req.filename, "test.txt");
    
    if (mock_client_request("127.0.0.1", NS_PORT, &read_req, response, sizeof(response)) > 0) {
        printf("✓ READ response (bob - no access): %s", response);
        if (strncmp(response, "ERROR:", 6) == 0) {
            printf("✓ Bob correctly denied access\n");
        } else {
            printf("❌ Bob should have been denied access\n");
        }
    } else {
        printf("❌ READ command failed\n");
    }
    
    printf("\n--- Test 5: ADD_ACCESS command ---\n");
    ClientRequest add_access_req;
    memset(&add_access_req, 0, sizeof(ClientRequest));
    add_access_req.cmd_type = CMD_ADD_ACCESS;
    strcpy(add_access_req.username, "alice");
    strcpy(add_access_req.filename, "test.txt");
    strcpy(add_access_req.extra_data, "bob,r"); /* Grant bob read access */
    
    if (mock_client_request("127.0.0.1", NS_PORT, &add_access_req, response, sizeof(response)) > 0) {
        printf("✓ ADD_ACCESS response: %s", response);
        if (strncmp(response, "OK:", 3) == 0) {
            printf("✓ Bob granted read access by alice\n");
        }
    } else {
        printf("❌ ADD_ACCESS command failed\n");
    }
    
    printf("\n--- Test 6: READ command (after access granted) ---\n");
    memset(&read_req, 0, sizeof(ClientRequest));
    read_req.cmd_type = CMD_READ;
    strcpy(read_req.username, "bob");
    strcpy(read_req.filename, "test.txt");
    
    if (mock_client_request("127.0.0.1", NS_PORT, &read_req, response, sizeof(response)) > 0) {
        printf("✓ READ response (bob - after access grant): %s", response);
        if (strncmp(response, "OK:", 3) == 0) {
            printf("✓ Bob can now read file\n");
        } else {
            printf("❌ Bob should have read access now\n");
        }
    } else {
        printf("❌ READ command failed\n");
    }
    
    printf("\n--- Test 7: WRITE command (access denied) ---\n");
    ClientRequest write_req;
    memset(&write_req, 0, sizeof(ClientRequest));
    write_req.cmd_type = CMD_WRITE;
    strcpy(write_req.username, "bob");
    strcpy(write_req.filename, "test.txt");
    
    if (mock_client_request("127.0.0.1", NS_PORT, &write_req, response, sizeof(response)) > 0) {
        printf("✓ WRITE response (bob - read-only): %s", response);
        if (strncmp(response, "ERROR:", 6) == 0) {
            printf("✓ Bob correctly denied write access\n");
        } else {
            printf("❌ Bob should have been denied write access\n");
        }
    } else {
        printf("❌ WRITE command failed\n");
    }
    
    printf("\n--- Test 8: ADD_ACCESS with write permission ---\n");
    memset(&add_access_req, 0, sizeof(ClientRequest));
    add_access_req.cmd_type = CMD_ADD_ACCESS;
    strcpy(add_access_req.username, "alice");
    strcpy(add_access_req.filename, "test.txt");
    strcpy(add_access_req.extra_data, "bob,w"); /* Grant bob write access */
    
    if (mock_client_request("127.0.0.1", NS_PORT, &add_access_req, response, sizeof(response)) > 0) {
        printf("✓ ADD_ACCESS response: %s", response);
        if (strncmp(response, "OK:", 3) == 0) {
            printf("✓ Bob granted write access\n");
        }
    } else {
        printf("❌ ADD_ACCESS command failed\n");
    }
    
    printf("\n--- Test 9: WRITE command (after write access) ---\n");
    memset(&write_req, 0, sizeof(ClientRequest));
    write_req.cmd_type = CMD_WRITE;
    strcpy(write_req.username, "bob");
    strcpy(write_req.filename, "test.txt");
    
    if (mock_client_request("127.0.0.1", NS_PORT, &write_req, response, sizeof(response)) > 0) {
        printf("✓ WRITE response (bob - after write grant): %s", response);
        if (strncmp(response, "OK:", 3) == 0) {
            printf("✓ Bob can now write to file\n");
        } else {
            printf("❌ Bob should have write access now\n");
        }
    } else {
        printf("❌ WRITE command failed\n");
    }
    
    printf("\n--- Test 10: INFO command ---\n");
    ClientRequest info_req;
    memset(&info_req, 0, sizeof(ClientRequest));
    info_req.cmd_type = CMD_INFO;
    strcpy(info_req.username, "alice");
    strcpy(info_req.filename, "test.txt");
    
    if (mock_client_request("127.0.0.1", NS_PORT, &info_req, response, sizeof(response)) > 0) {
        printf("✓ INFO response: %s", response);
        if (strncmp(response, "OK:", 3) == 0) {
            printf("✓ INFO command successful\n");
        }
    } else {
        printf("❌ INFO command failed\n");
    }
    
    printf("\n--- Test 11: REM_ACCESS command ---\n");
    ClientRequest rem_access_req;
    memset(&rem_access_req, 0, sizeof(ClientRequest));
    rem_access_req.cmd_type = CMD_REM_ACCESS;
    strcpy(rem_access_req.username, "alice");
    strcpy(rem_access_req.filename, "test.txt");
    strcpy(rem_access_req.extra_data, "bob"); /* Remove bob's access */
    
    if (mock_client_request("127.0.0.1", NS_PORT, &rem_access_req, response, sizeof(response)) > 0) {
        printf("✓ REM_ACCESS response: %s", response);
        if (strncmp(response, "OK:", 3) == 0) {
            printf("✓ Bob's access removed\n");
        }
    } else {
        printf("❌ REM_ACCESS command failed\n");
    }
    
    printf("\n--- Test 12: READ command (after access removed) ---\n");
    memset(&read_req, 0, sizeof(ClientRequest));
    read_req.cmd_type = CMD_READ;
    strcpy(read_req.username, "bob");
    strcpy(read_req.filename, "test.txt");
    
    if (mock_client_request("127.0.0.1", NS_PORT, &read_req, response, sizeof(response)) > 0) {
        printf("✓ READ response (bob - after removal): %s", response);
        if (strncmp(response, "ERROR:", 6) == 0) {
            printf("✓ Bob correctly denied access after removal\n");
        } else {
            printf("❌ Bob should not have access anymore\n");
        }
    } else {
        printf("❌ READ command failed\n");
    }
    
    printf("\n--- Test 13: DELETE command ---\n");
    ClientRequest delete_req;
    memset(&delete_req, 0, sizeof(ClientRequest));
    delete_req.cmd_type = CMD_DELETE;
    strcpy(delete_req.username, "alice");
    strcpy(delete_req.filename, "test.txt");
    
    if (mock_client_request("127.0.0.1", NS_PORT, &delete_req, response, sizeof(response)) > 0) {
        printf("✓ DELETE response: %s", response);
        if (strncmp(response, "OK:", 3) == 0) {
            printf("✓ File deleted from Name Server registry\n");
        }
    } else {
        printf("❌ DELETE command failed\n");
    }
    
    printf("\n--- Test 14: STREAM command ---\n");
    /* First create another file for streaming test */
    memset(&create_req, 0, sizeof(ClientRequest));
    create_req.cmd_type = CMD_CREATE;
    strcpy(create_req.username, "alice");
    strcpy(create_req.filename, "stream.txt");
    mock_client_request("127.0.0.1", NS_PORT, &create_req, response, sizeof(response));
    
    ClientRequest stream_req;
    memset(&stream_req, 0, sizeof(ClientRequest));
    stream_req.cmd_type = CMD_STREAM;
    strcpy(stream_req.username, "alice");
    strcpy(stream_req.filename, "stream.txt");
    
    if (mock_client_request("127.0.0.1", NS_PORT, &stream_req, response, sizeof(response)) > 0) {
        printf("✓ STREAM response: %s", response);
        if (strncmp(response, "OK:", 3) == 0) {
            printf("✓ STREAM command returns SS address\n");
        }
    } else {
        printf("❌ STREAM command failed\n");
    }
    
    printf("\n--- Test 15: EXEC command ---\n");
    ClientRequest exec_req;
    memset(&exec_req, 0, sizeof(ClientRequest));
    exec_req.cmd_type = CMD_EXEC;
    strcpy(exec_req.username, "alice");
    strcpy(exec_req.filename, "stream.txt");
    
    if (mock_client_request("127.0.0.1", NS_PORT, &exec_req, response, sizeof(response)) > 0) {
        printf("✓ EXEC response: %s", response);
        if (strncmp(response, "OK:", 3) == 0) {
            printf("✓ EXEC command returns SS address\n");
        }
    } else {
        printf("❌ EXEC command failed\n");
    }
    
    printf("\n--- Test 16: UNDO command ---\n");
    ClientRequest undo_req;
    memset(&undo_req, 0, sizeof(ClientRequest));
    undo_req.cmd_type = CMD_UNDO;
    strcpy(undo_req.username, "alice");
    strcpy(undo_req.filename, "stream.txt");
    
    if (mock_client_request("127.0.0.1", NS_PORT, &undo_req, response, sizeof(response)) > 0) {
        printf("✓ UNDO response: %s", response);
        if (strncmp(response, "OK:", 3) == 0) {
            printf("✓ UNDO command returns SS address\n");
        }
    } else {
        printf("❌ UNDO command failed\n");
    }
    
    /* Cleanup */
    printf("\n--- Cleanup ---\n");
    close(ns->server_socket);
    pthread_cancel(ns_thread);
    pthread_join(ns_thread, NULL);
    
    nameserver_cleanup(ns);
    storageserver_cleanup(ss);
    
    printf("✓ Test complete\n");
    printf("\n=== Phase 6 Tests Complete ===\n\n");
    
    return 0;
}
