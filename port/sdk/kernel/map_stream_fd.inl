// Hold the handle table lock across lookup and duplication. A queued native
// read never has to look up a possibly reused game file handle on its worker.
int port_stream_dup_fd(void *handle, unsigned *error)
{
    int fd = -1;
    port_lock();
    port_object *file = port_object_of(handle);
    if (file && file->kind == PORT_FILE) {
        fd = fcntl(file->fd, F_DUPFD_CLOEXEC, 0);
        if (fd < 0) *error = port_error_from_errno(errno);
    } else *error = PORT_ERROR_INVALID_HANDLE;
    port_unlock();
    return fd;
}

unsigned port_stream_pread(int fd, void *buffer, unsigned size, unsigned long long offset, unsigned *done)
{
    ssize_t count;
    do {
        count = pread(fd, buffer, size, (off_t)offset);
    } while (count < 0 && errno == EINTR);
    *done = count > 0 ? (unsigned)count : 0;
    if (count < 0) return port_error_from_errno(errno);
    return count == 0 && size ? PORT_ERROR_HANDLE_EOF : 0;
}
