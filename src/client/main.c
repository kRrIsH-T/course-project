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
/* Default Name Server address. Overridable via argv (-ip / -port) or the
 * NM_IP / NM_PORT environment variables so the same binary works against
 * the production port (9000) and the test harness port (8080). */
#define DEFAULT_NM_IP "127.0.0.1"
#define DEFAULT_NM_PORT 9000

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
    printf("  CREATEFOLDER <foldername>     - Create new folder\n");
    printf("  MOVE <filename> <foldername>  - Move file to folder\n");
    printf("  VIEWFOLDER <foldername>       - List files in folder\n");
    printf("  CHECKPOINT <file> <tag>       - Create checkpoint with tag\n");
    printf("  VIEWCHECKPOINT <file> <tag>   - View checkpoint content\n");
    printf("  REVERT <file> <tag>           - Revert file to checkpoint\n");
    printf("  LISTCHECKPOINTS <file>        - List all checkpoints\n");
    printf("  REQUESTACCESS <file> -R/-W    - Request read/write access\n");
    printf("  VIEWREQUESTS                  - View pending access requests\n");
    printf("  APPROVEACCESS <file> <user>   - Approve access request\n");
    printf("  DENYACCESS <file> <user>      - Deny access request\n");
    printf("  HELP                          - Show this help\n");
    printf("  QUIT                          - Exit client\n");
    printf("====================================\n");
}

int main(int argc, char *argv[]) {
    char username[256];
    char command[MAX_COMMAND_LEN];
    ClientState *client;

    char nm_ip[16] = DEFAULT_NM_IP;
    uint16_t nm_port = DEFAULT_NM_PORT;

    /* Environment overrides */
    const char *env_ip = getenv("NM_IP");
    const char *env_port = getenv("NM_PORT");
    if (env_ip) { strncpy(nm_ip, env_ip, sizeof(nm_ip) - 1); nm_ip[sizeof(nm_ip) - 1] = '\0'; }
    if (env_port) nm_port = (uint16_t)atoi(env_port);

    /* Command-line overrides (highest priority) */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-ip") == 0 && i + 1 < argc) {
            strncpy(nm_ip, argv[++i], sizeof(nm_ip) - 1);
            nm_ip[sizeof(nm_ip) - 1] = '\0';
        } else if (strcmp(argv[i], "-port") == 0 && i + 1 < argc) {
            nm_port = (uint16_t)atoi(argv[++i]);
        }
    }

    /* Initialize logger */
    init_logger("logs/client.log", LOG_INFO);

    /* Get username */
    printf("Enter your username: ");
    if (fgets(username, sizeof(username), stdin) == NULL) {
        printf("\nNo username provided. Exiting.\n");
        return 1;
    }

    /* Remove newline if present */
    size_t len = strlen(username);
    if (len > 0 && username[len - 1] == '\n') {
        username[len - 1] = '\0';
    }

    /* Initialize client */
    client = client_init(username, nm_ip, nm_port);
    if (!client) {
        printf("ERROR: Failed to initialize client\n");
        return 1;
    }
    
    printf("Connected to system as user: %s\n", username);
    print_help();
    
    /* Command loop */
    while (1) {
        printf("\nClient: ");
        if (fgets(command, sizeof(command), stdin) == NULL) {
            printf("\nGoodbye!\n");
            break;  /* EOF (e.g. piped input exhausted) */
        }

        /* Remove newline */
        len = strlen(command);
        if (len > 0 && command[len - 1] == '\n') {
            command[len - 1] = '\0';
        }
        
        if (strlen(command) == 0) continue;

        /* Parse and execute command */
        char *cmd = strtok(command, " ");
        if (cmd == NULL) continue;  /* whitespace-only input line */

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
            
            int sentence_num = atoi(sentence_str);
            
            /* Build accumulated updates string */
            char updates[MAX_COMMAND_LEN * 10] = {0};  /* Large buffer for multiple updates */
            int update_count = 0;
            
            printf("Enter word updates (format: <word_index> <word1> <word2> ...), type ETIRW to finish:\n");
            
            while (1) {
                printf("  > ");
                char update_line[MAX_COMMAND_LEN];
                if (fgets(update_line, sizeof(update_line), stdin) == NULL) {
                    break;
                }
                
                /* Remove newline */
                size_t update_len = strlen(update_line);
                if (update_len > 0 && update_line[update_len - 1] == '\n') {
                    update_line[update_len - 1] = '\0';
                }
                
                /* Check for ETIRW terminator */
                if (strcmp(update_line, "ETIRW") == 0) {
                    break;
                }
                
                /* Parse: <word_index> <word1> <word2> ... */
                char *word_idx_str = strtok(update_line, " ");
                if (!word_idx_str) {
                    printf("ERROR: Invalid format. Use: <word_index> <word1> <word2> ...\n");
                    continue;
                }
                
                int start_idx = atoi(word_idx_str);
                int current_idx = start_idx;
                
                /* Split remaining content into individual words and create REPLACE for each */
                char *word = strtok(NULL, " ");
                if (!word) {
                    printf("ERROR: No words provided after index.\n");
                    continue;
                }
                
                while (word) {
                    /* Append update in format: "REPLACE word_idx word\n",
                     * bounded so a long WRITE session cannot overflow the
                     * accumulator buffer. */
                    size_t used = strlen(updates);
                    int written = snprintf(updates + used, sizeof(updates) - used,
                                           "%s%s%d %s",
                                           update_count > 0 ? "\n" : "",
                                           "REPLACE ", current_idx, word);
                    if (written < 0 || (size_t)written >= sizeof(updates) - used) {
                        printf("WARNING: update buffer full, stopping input.\n");
                        break;
                    }
                    update_count++;
                    current_idx++;

                    word = strtok(NULL, " ");
                }
            }
            
            if (update_count == 0) {
                printf("No updates entered.\n");
                continue;
            }
            
            /* Call handle_write with accumulated updates */
            handle_write(client, filename, sentence_num, updates);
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
        
        if (strcmp(cmd, "CREATEFOLDER") == 0) {
            char *foldername = strtok(NULL, " ");
            if (!foldername) {
                printf("ERROR: Folder name required\n");
                continue;
            }
            handle_createfolder(client, foldername);
            continue;
        }
        
        if (strcmp(cmd, "MOVE") == 0) {
            char *filename = strtok(NULL, " ");
            char *foldername = strtok(NULL, " ");
            if (!filename || !foldername) {
                printf("ERROR: Filename and folder name required\n");
                continue;
            }
            handle_move(client, filename, foldername);
            continue;
        }
        
        if (strcmp(cmd, "VIEWFOLDER") == 0) {
            char *foldername = strtok(NULL, " ");
            if (!foldername) {
                printf("ERROR: Folder name required\n");
                continue;
            }
            handle_viewfolder(client, foldername);
            continue;
        }
        
        if (strcmp(cmd, "CHECKPOINT") == 0) {
            char *filename = strtok(NULL, " ");
            char *checkpoint_tag = strtok(NULL, " ");
            if (!filename || !checkpoint_tag) {
                printf("ERROR: Filename and checkpoint tag required\n");
                continue;
            }
            handle_checkpoint(client, filename, checkpoint_tag);
            continue;
        }
        
        if (strcmp(cmd, "VIEWCHECKPOINT") == 0) {
            char *filename = strtok(NULL, " ");
            char *checkpoint_tag = strtok(NULL, " ");
            if (!filename || !checkpoint_tag) {
                printf("ERROR: Filename and checkpoint tag required\n");
                continue;
            }
            handle_viewcheckpoint(client, filename, checkpoint_tag);
            continue;
        }
        
        if (strcmp(cmd, "REVERT") == 0) {
            char *filename = strtok(NULL, " ");
            char *checkpoint_tag = strtok(NULL, " ");
            if (!filename || !checkpoint_tag) {
                printf("ERROR: Filename and checkpoint tag required\n");
                continue;
            }
            handle_revert(client, filename, checkpoint_tag);
            continue;
        }
        
        if (strcmp(cmd, "LISTCHECKPOINTS") == 0) {
            char *filename = strtok(NULL, " ");
            if (!filename) {
                printf("ERROR: Filename required\n");
                continue;
            }
            handle_listcheckpoints(client, filename);
            continue;
        }
        
        if (strcmp(cmd, "REQUESTACCESS") == 0) {
            char *filename = strtok(NULL, " ");
            char *flag = strtok(NULL, " ");
            if (!filename || !flag) {
                printf("ERROR: Filename and flag (-R or -W) required\n");
                continue;
            }
            uint8_t write_access = (strcmp(flag, "-W") == 0) ? 1 : 0;
            handle_requestaccess(client, filename, write_access);
            continue;
        }
        
        if (strcmp(cmd, "VIEWREQUESTS") == 0) {
            handle_viewrequests(client);
            continue;
        }
        
        if (strcmp(cmd, "APPROVEACCESS") == 0) {
            char *filename = strtok(NULL, " ");
            char *user = strtok(NULL, " ");
            if (!filename || !user) {
                printf("ERROR: Filename and username required\n");
                continue;
            }
            handle_approveaccess(client, filename, user);
            continue;
        }
        
        if (strcmp(cmd, "DENYACCESS") == 0) {
            char *filename = strtok(NULL, " ");
            char *user = strtok(NULL, " ");
            if (!filename || !user) {
                printf("ERROR: Filename and username required\n");
                continue;
            }
            handle_denyaccess(client, filename, user);
            continue;
        }
        
        printf("ERROR: Unknown command '%s'\n", cmd);
    }
    
    client_cleanup(client);
    return 0;
}
