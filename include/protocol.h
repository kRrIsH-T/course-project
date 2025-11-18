#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdint.h>
#include <time.h>

/* ============================================
   MESSAGE TYPES AND OPCODES
   ============================================ */

/* Command types from client */
typedef enum {
    CMD_VIEW = 1,
    CMD_READ,
    CMD_CREATE,
    CMD_WRITE,
    CMD_UNDO,
    CMD_INFO,
    CMD_DELETE,
    CMD_STREAM,
    CMD_LIST_USERS,
    CMD_ADD_ACCESS,
    CMD_REM_ACCESS,
    CMD_EXEC,
    CMD_CREATEFOLDER,
    CMD_MOVE,
    CMD_VIEWFOLDER,
    CMD_CHECKPOINT,
    CMD_VIEWCHECKPOINT,
    CMD_REVERT,
    CMD_LISTCHECKPOINTS,
    CMD_REQUESTACCESS,
    CMD_VIEWREQUESTS,
    CMD_APPROVEACCESS,
    CMD_DENYACCESS
} CommandType;

/* Response types from servers */
typedef enum {
    RESP_SUCCESS = 200,
    RESP_ERROR = 400,
    RESP_UNAUTHORIZED = 401,
    RESP_NOT_FOUND = 404,
    RESP_CONFLICT = 409,
    RESP_SERVER_ERROR = 500
} ResponseCode;

/* Message types for internal communication */
typedef enum {
    MSG_SS_REGISTER = 1,    /* Storage server registration */
    MSG_CLIENT_REQUEST = 2, /* Client command request */
    MSG_HEARTBEAT = 3,      /* Heartbeat from storage server */
    MSG_ACK = 4,            /* Acknowledgment */
    MSG_FILE_DATA = 5,      /* File data transfer */
    MSG_METADATA = 6        /* File metadata */
} MessageType;

/* Error codes for detailed error handling */
typedef enum {
    ERR_OK = 0,
    ERR_FILE_NOT_FOUND = 1,
    ERR_ACCESS_DENIED = 2,
    ERR_FILE_EXISTS = 3,
    ERR_SENTENCE_LOCKED = 4,
    ERR_INVALID_INDEX = 5,
    ERR_STORAGE_SERVER_DOWN = 6,
    ERR_INVALID_USERNAME = 7,
    ERR_PERMISSION_DENIED = 8,
    ERR_INTERNAL_ERROR = 9,
    ERR_NETWORK_ERROR = 10,
    ERR_INVALID_COMMAND = 11
} ErrorCode;

/* ============================================
   MESSAGE STRUCTURES
   ============================================ */

/* Generic message header */
typedef struct {
    uint32_t msg_id;
    uint32_t msg_len;
    uint8_t msg_type;
    uint8_t msg_version;
} MessageHeader;

/* Command request from client to Name Server */
typedef struct {
    MessageHeader header;
    char username[256];
    CommandType cmd_type;
    uint8_t flags; /* For VIEW -a, -l flags, etc. */
    char filename[512];
    char extra_data[2048]; /* For write content, usernames in access control, etc. */
} ClientRequest;

/* Response from Name Server to Client */
typedef struct {
    MessageHeader header;
    ResponseCode response_code;
    ErrorCode error_code;
    char error_msg[512];
    char response_data[8192]; /* For file content, list of files, etc. */
} NameServerResponse;

/* Storage Server registration message */
typedef struct {
    MessageHeader header;
    char ss_ip[16];
    uint16_t ss_nm_port;
    uint16_t ss_client_port;
    uint32_t num_files;
    char file_list[4096]; /* Comma-separated file list */
} StorageServerRegister;

/* File metadata structure */
typedef struct {
    char filename[512];
    char owner[256];
    char folder_path[1024];  /* Hierarchical folder path */
    time_t created_time;
    time_t last_modified;
    time_t last_accessed;
    uint64_t file_size;
    uint32_t word_count;
    uint32_t char_count;
} FileMetadata;

/* Access Control List entry */
typedef struct {
    char username[256];
    uint8_t read_access;
    uint8_t write_access;
} ACLEntry;

/* Access Request entry */
typedef struct {
    char filename[512];
    char requester[256];
    uint8_t write_access;  /* 0=read, 1=write */
    time_t request_time;
    uint8_t status;  /* 0=pending, 1=approved, 2=denied */
} AccessRequest;

/* ============================================
   CONSTANTS
   ============================================ */

#define MAX_BUFFER_SIZE 16384
#define MAX_FILENAME_LEN 512
#define MAX_USERNAME_LEN 256
#define MAX_FILES 10000
#define MAX_USERS 1000
#define MAX_STORAGE_SERVERS 100
#define DEFAULT_NM_PORT 9000
#define STREAM_DELAY_MS 100

#endif /* PROTOCOL_H */
