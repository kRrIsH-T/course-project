#ifndef LOGGING_H
#define LOGGING_H

#include <time.h>

/* Logging levels */
typedef enum {
    LOG_DEBUG = 0,
    LOG_INFO = 1,
    LOG_WARNING = 2,
    LOG_ERROR = 3,
    LOG_FATAL = 4
} LogLevel;

/* Initialize logging system */
void init_logger(const char *log_file, LogLevel level);

/* Core logging function */
void log_message(LogLevel level, const char *component, const char *format, ...);

/* Convenience macros */
#define LOG_DEBUG(comp, fmt, ...) log_message(LOG_DEBUG, comp, fmt, ##__VA_ARGS__)
#define LOG_INFO(comp, fmt, ...) log_message(LOG_INFO, comp, fmt, ##__VA_ARGS__)
#define LOG_WARNING(comp, fmt, ...) log_message(LOG_WARNING, comp, fmt, ##__VA_ARGS__)
#define LOG_WARN(comp, fmt, ...) log_message(LOG_WARNING, comp, fmt, ##__VA_ARGS__)
#define LOG_ERROR(comp, fmt, ...) log_message(LOG_ERROR, comp, fmt, ##__VA_ARGS__)
#define LOG_FATAL(comp, fmt, ...) log_message(LOG_FATAL, comp, fmt, ##__VA_ARGS__)

/* Log specific events */
void log_request(const char *component, const char *username, const char *operation, 
                 const char *filename, const char *ip, int port);
void log_response(const char *component, const char *username, const char *operation, 
                  int response_code, const char *error_msg);
void log_server_status(const char *component, const char *status_msg);

#endif /* LOGGING_H */
