#pragma once
// In-memory config host for CPU-only settings tests. No disk or display access.
#include <stdio.h>
#include <string.h>
#include "../../sdk/runtime/port_config.c"

static char ini[CONFIG_TEXT_MAX];
static int writes;
static const char *launch_name, *launch_value;

const char *port_config_host_getenv(const char *name)
{
    return launch_name && strcmp(name, launch_name) == 0 ? launch_value : 0;
}
int port_config_host_setenv(const char *name, const char *value) { (void)name; (void)value; return 1; }
int port_config_host_config_directory(char *path, unsigned long size) { copy_string(path, size, "test"); return 1; }
int port_config_host_current_directory(char *path, unsigned long size) { (void)path; (void)size; return 0; }
int port_config_host_display(void) { return 1; }
void port_config_host_display_mode(port_display_mode *mode) { memset(mode, 0, sizeof(*mode)); }
int port_config_host_file_exists(const char *path) { (void)path; return 0; }
int port_config_host_absolute(const char *path) { (void)path; return 0; }
int port_host_executable_directory(char *path, unsigned long size) { (void)path; (void)size; return 0; }
int port_host_user_data_directory(char *path, unsigned long size) { (void)path; (void)size; return 0; }
int port_host_directory_exists(const char *path) { (void)path; return 0; }
void PORT_MS_ABI port_write_error(const char *text) { fputs(text, stderr); }
unsigned long port_host_make_directories(const char *path) { (void)path; return 0; }
unsigned long port_host_read_file(const char *path, void *buffer, unsigned long capacity, unsigned int *size)
{
    (void)path;
    if (strlen(ini) >= capacity)
        return CONFIG_ERROR_INSUFFICIENT_BUFFER;
    *size = (unsigned)strlen(ini);
    memcpy(buffer, ini, *size);
    return 0;
}
unsigned long port_host_create_file_atomic(const char *path, const void *data, unsigned long size)
{
    (void)path; (void)data; (void)size;
    return CONFIG_ERROR_ALREADY_EXISTS;
}
unsigned long port_host_write_file_atomic(const char *path, const void *data, unsigned long size)
{
    (void)path;
    if (size >= sizeof(ini))
        return CONFIG_ERROR_INSUFFICIENT_BUFFER;
    memcpy(ini, data, size);
    ini[size] = 0;
    ++writes;
    return 0;
}

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (0)
