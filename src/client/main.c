/*
 * main.c - Client main entry point
 * Provides interactive CLI for user commands
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "client.h"
#include "logging.h"

#define MAX_COMMAND_LEN 4096
#define NM_IP "localhost"
#define NM_PORT 9000

void print_help() {
    printf("\n=== Distributed File System Client ===\n");
    printf("Commands:\n");
    printf("  VIEW                          - List accessible files\n");
    printf("  VIEW -a                       - List all files\n");
    printf("  VIEW -l                       - List files with details\n");
    printf("  VIEW -al                      - List all files with details\n");
    printf("  READ <filename>               - Read file content\n");
    printf("  CREATE <filename>             - Create new file\n");
    printf("  WRITE <filename> <sentence>   - Write to file\n");
    printf("  UNDO <filename>               - Undo last change\n");
    printf("  INFO <filename>               - Get file information\n");
    printf("  DELETE <filename>             - Delete file\n");
    printf("  STREAM <filename>             - Stream file content\n");
    printf("  LIST                          - List all users\n");
    printf("  ADDACCESS -R <file> <user>    - Add read access\n");
    printf("  ADDACCESS -W <file> <user>    - Add write access\n");
    printf("  REMACCESS <file> <user>       - Remove access\n");
    printf("  EXEC <filename>               - Execute file as commands\n");
    printf("  HELP                          - Show this help\n");
    printf("  QUIT                          - Exit client\n");
    printf("====================================\n");
}

int main(int argc, char *argv[]) {
    (void)argc;  /* Unused - may be used for future command-line args */
    (void)argv;  /* Unused - may be used for future command-line args */
    
    char username[256];
    char command[MAX_COMMAND_LEN];
    ClientState *client;
    
    /* Initialize logger */
    init_logger("logs/client.log", LOG_INFO);
    
    /* Get username */
    printf("Enter your username: ");
    fgets(username, sizeof(username), stdin);
    
    /* Remove newline if present */
    size_t len = strlen(username);
    if (len > 0 && username[len - 1] == '\n') {
        username[len - 1] = '\0';
    }
    
    /* Initialize client */
    client = client_init(username, NM_IP, NM_PORT);
    if (!client) {
        printf("ERROR: Failed to initialize client\n");
        return 1;
    }
    
    printf("Connected to system as user: %s\n", username);
    print_help();
    
    /* Command loop */
    while (1) {
        printf("\nClient:  ");
        fgets(command, sizeof(command), stdin);
        
        /* Remove newline */
        len = strlen(command);
        if (len > 0 && command[len - 1] == '\n') {
            command[len - 1] = '\0';
        }
        
        if (strlen(command) == 0) continue;
        
        /* Parse and execute command */
        char *cmd = strtok(command, " ");
        
        if (strcmp(cmd, "QUIT") == 0 || strcmp(cmd, "quit") == 0) {
            printf("Goodbye!\n");
            break;
        }
        
        if (strcmp(cmd, "HELP") == 0) {
            print_help();
            continue;
        }
        
        if (strcmp(cmd, "VIEW") == 0) {
            /* Parse flags: -a (all files), -l (detailed), -al (all + detailed) */
            char *flag_arg = strtok(NULL, " ");
            uint8_t flags = 0;
            
            if (flag_arg != NULL) {
                if (strcmp(flag_arg, "-a") == 0) {
                    flags = 0x01;  /* All files */
                } else if (strcmp(flag_arg, "-l") == 0) {
                    flags = 0x02;  /* Detailed */
                } else if (strcmp(flag_arg, "-al") == 0 || strcmp(flag_arg, "-la") == 0) {
                    flags = 0x03;  /* All files + detailed */
                } else {
                    printf("ERROR: Unknown flag '%s'. Use -a, -l, or -al\n", flag_arg);
                    continue;
                }
            }
            
            handle_view(client, flags);
            continue;
        }
        
        if (strcmp(cmd, "READ") == 0) {
            char *filename = strtok(NULL, " ");
            if (!filename) {
                printf("ERROR: Filename required\n");
                continue;
            }
            handle_read(client, filename);
            continue;
        }
        
        if (strcmp(cmd, "CREATE") == 0) {
            char *filename = strtok(NULL, " ");
            if (!filename) {
                printf("ERROR: Filename required\n");
                continue;
            }
            handle_create(client, filename);
            continue;
        }
        
        if (strcmp(cmd, "WRITE") == 0) {
            char *filename = strtok(NULL, " ");
            char *sentence_str = strtok(NULL, " ");
            if (!filename || !sentence_str) {
                printf("ERROR: Filename and sentence number required\n");
                continue;
            }
            /* TODO: Read write updates until ETIRW */
            printf("WRITE command not yet implemented\n");
            continue;
        }
        
        if (strcmp(cmd, "UNDO") == 0) {
            char *filename = strtok(NULL, " ");
            if (!filename) {
                printf("ERROR: Filename required\n");
                continue;
            }
            handle_undo(client, filename);
            continue;
        }
        
        if (strcmp(cmd, "INFO") == 0) {
            char *filename = strtok(NULL, " ");
            if (!filename) {
                printf("ERROR: Filename required\n");
                continue;
            }
            handle_info(client, filename);
            continue;
        }
        
        if (strcmp(cmd, "DELETE") == 0) {
            char *filename = strtok(NULL, " ");
            if (!filename) {
                printf("ERROR: Filename required\n");
                continue;
            }
            handle_delete(client, filename);
            continue;
        }
        
        if (strcmp(cmd, "STREAM") == 0) {
            char *filename = strtok(NULL, " ");
            if (!filename) {
                printf("ERROR: Filename required\n");
                continue;
            }
            handle_stream(client, filename);
            continue;
        }
        
        if (strcmp(cmd, "LIST") == 0) {
            handle_list_users(client);
            continue;
        }
        
        if (strcmp(cmd, "ADDACCESS") == 0) {
            char *flag = strtok(NULL, " ");
            char *filename = strtok(NULL, " ");
            char *user = strtok(NULL, " ");
            if (!flag || !filename || !user) {
                printf("ERROR: Flag, filename and username required\n");
                continue;
            }
            uint8_t write_access = (strcmp(flag, "-W") == 0) ? 1 : 0;
            handle_add_access(client, filename, user, write_access);
            continue;
        }
        
        if (strcmp(cmd, "REMACCESS") == 0) {
            char *filename = strtok(NULL, " ");
            char *user = strtok(NULL, " ");
            if (!filename || !user) {
                printf("ERROR: Filename and username required\n");
                continue;
            }
            handle_rem_access(client, filename, user);
            continue;
        }
        
        if (strcmp(cmd, "EXEC") == 0) {
            char *filename = strtok(NULL, " ");
            if (!filename) {
                printf("ERROR: Filename required\n");
                continue;
            }
            handle_exec(client, filename);
            continue;
        }
        
        printf("ERROR: Unknown command '%s'\n", cmd);
    }
    
    client_cleanup(client);
    return 0;
}
