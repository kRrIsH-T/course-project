/*
 * logging.c - Logging implementation
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdarg.h>
#include <pthread.h>
#include "logging.h"

static FILE *log_file = NULL;
static LogLevel min_log_level = LOG_INFO;
static pthread_mutex_t log_mutex = PTHREAD_MUTEX_INITIALIZER;

const char *log_level_strings[] = {
    "DEBUG",
    "INFO",
    "WARNING",
    "ERROR",
    "FATAL"
};

void init_logger(const char *filename, LogLevel level) {
    pthread_mutex_lock(&log_mutex);
    
    if (log_file) {
        fclose(log_file);
    }
    
    log_file = fopen(filename, "a");
    if (!log_file) {
        fprintf(stderr, "ERROR: Cannot open log file %s\n", filename);
    }
    
    min_log_level = level;
    pthread_mutex_unlock(&log_mutex);
}

void log_message(LogLevel level, const char *component, const char *format, ...) {
    if (level < min_log_level) {
        return;
    }
    
    pthread_mutex_lock(&log_mutex);
    
    time_t now = time(NULL);
    struct tm *timeinfo = localtime(&now);
    char timestamp[20];
    strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S", timeinfo);
    
    /* Print to console */
    printf("[%s] %s [%s] ", timestamp, log_level_strings[level], component);
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    printf("\n");
    
    /* Write to log file */
    if (log_file) {
        fprintf(log_file, "[%s] %s [%s] ", timestamp, log_level_strings[level], component);
        va_start(args, format);
        vfprintf(log_file, format, args);
        va_end(args);
        fprintf(log_file, "\n");
        fflush(log_file);
    }
    
    pthread_mutex_unlock(&log_mutex);
}

void log_request(const char *component, const char *username, const char *operation,
                 const char *filename, const char *ip, int port) {
    pthread_mutex_lock(&log_mutex);
    
    time_t now = time(NULL);
    struct tm *timeinfo = localtime(&now);
    char timestamp[20];
    strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S", timeinfo);
    
    printf("[%s] REQUEST [%s] User: %s, Op: %s, File: %s, IP: %s:%d\n",
           timestamp, component, username, operation, filename, ip, port);
    
    if (log_file) {
        fprintf(log_file, "[%s] REQUEST [%s] User: %s, Op: %s, File: %s, IP: %s:%d\n",
                timestamp, component, username, operation, filename, ip, port);
        fflush(log_file);
    }
    
    pthread_mutex_unlock(&log_mutex);
}

void log_response(const char *component, const char *username, const char *operation,
                  int response_code, const char *error_msg) {
    pthread_mutex_lock(&log_mutex);
    
    time_t now = time(NULL);
    struct tm *timeinfo = localtime(&now);
    char timestamp[20];
    strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S", timeinfo);
    
    printf("[%s] RESPONSE [%s] User: %s, Op: %s, Code: %d, Msg: %s\n",
           timestamp, component, username, operation, response_code, error_msg);
    
    if (log_file) {
        fprintf(log_file, "[%s] RESPONSE [%s] User: %s, Op: %s, Code: %d, Msg: %s\n",
                timestamp, component, username, operation, response_code, error_msg);
        fflush(log_file);
    }
    
    pthread_mutex_unlock(&log_mutex);
}

void log_server_status(const char *component, const char *status_msg) {
    pthread_mutex_lock(&log_mutex);
    
    time_t now = time(NULL);
    struct tm *timeinfo = localtime(&now);
    char timestamp[20];
    strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S", timeinfo);
    
    printf("[%s] STATUS [%s] %s\n", timestamp, component, status_msg);
    
    if (log_file) {
        fprintf(log_file, "[%s] STATUS [%s] %s\n", timestamp, component, status_msg);
        fflush(log_file);
    }
    
    pthread_mutex_unlock(&log_mutex);
}
