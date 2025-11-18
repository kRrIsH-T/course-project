#ifndef CLIENT_H
#define CLIENT_H

#include "protocol.h"

/* Client state management */
typedef struct {
    char username[256];
    char nm_ip[16];
    uint16_t nm_port;
    int nm_socket;
    char local_ip[16];
    uint16_t local_nm_port;
    uint16_t local_ss_port;
} ClientState;

/* Client initialization */
ClientState* client_init(const char *username, const char *nm_ip, uint16_t nm_port);
void client_cleanup(ClientState *client);

/* Command handlers */
int handle_view(ClientState *client, uint8_t flags);
int handle_read(ClientState *client, const char *filename);
int handle_create(ClientState *client, const char *filename);
int handle_write(ClientState *client, const char *filename, int sentence_num, const char *updates);
int handle_undo(ClientState *client, const char *filename);
int handle_info(ClientState *client, const char *filename);
int handle_delete(ClientState *client, const char *filename);
int handle_stream(ClientState *client, const char *filename);
int handle_list_users(ClientState *client);
int handle_add_access(ClientState *client, const char *filename, const char *username, uint8_t write_access);
int handle_rem_access(ClientState *client, const char *filename, const char *username);
int handle_exec(ClientState *client, const char *filename);
int handle_createfolder(ClientState *client, const char *foldername);
int handle_move(ClientState *client, const char *filename, const char *foldername);
int handle_viewfolder(ClientState *client, const char *foldername);
int handle_checkpoint(ClientState *client, const char *filename, const char *checkpoint_tag);
int handle_viewcheckpoint(ClientState *client, const char *filename, const char *checkpoint_tag);
int handle_revert(ClientState *client, const char *filename, const char *checkpoint_tag);
int handle_listcheckpoints(ClientState *client, const char *filename);
int handle_requestaccess(ClientState *client, const char *filename, uint8_t write_access);
int handle_viewrequests(ClientState *client);
int handle_approveaccess(ClientState *client, const char *filename, const char *requester);
int handle_denyaccess(ClientState *client, const char *filename, const char *requester);

/* Internal helpers */
int send_command(ClientState *client, const char *cmd, const char *filename, const char *extra_data);
int receive_response(ClientState *client, char *buffer, size_t max_len);
int connect_to_nameserver(ClientState *client);

#endif /* CLIENT_H */
