// Shared by the Windows and Linux folder pickers. This only queues candidate packages.
// content.c checks each STFS hash and identifies the payload before adding it to a profile.
#ifndef HALO3_LAUNCHER_IMPORT_360_H
#define HALO3_LAUNCHER_IMPORT_360_H

typedef struct {
    int added, existing, failed;
} Import360Result;

static int import_360_header(const unsigned char *head) {
    return !memcmp(head, "CON ", 4) && !memcmp(head + 0x344, "\0\0\0\1", 4) &&
           !memcmp(head + 0x360, "\x4d\x53\x07\xe6", 4) && head[0x379] == 0x24;
}

#ifdef _WIN32

static DWORD CALLBACK import_360_progress(LARGE_INTEGER total, LARGE_INTEGER copied, LARGE_INTEGER stream_size,
        LARGE_INTEGER stream_copied, DWORD stream, DWORD reason, HANDLE from, HANDLE to, LPVOID user) {
    (void)total; (void)copied; (void)stream_size; (void)stream_copied;
    (void)stream; (void)reason; (void)from; (void)to; (void)user;
    return setup_cancelled() ? PROGRESS_CANCEL : PROGRESS_CONTINUE;
}

static void import_360_copy(const wchar_t *source, const wchar_t *name, const wchar_t *dest, Import360Result *r) {
    unsigned char head[0x37a];
    DWORD got = 0;
    HANDLE input = CreateFileW(source, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (input == INVALID_HANDLE_VALUE) { ++r->failed; return; }
    BOOL read_ok = ReadFile(input, head, sizeof(head), &got, NULL);
    CloseHandle(input);
    if (!read_ok) { ++r->failed; return; }
    if (got != sizeof(head) || !import_360_header(head)) return;

    wchar_t target[PATH_CAP], tmp[MAX_PATH];
    if (!join_path(target, PATH_CAP, dest, name)) { ++r->failed; return; }
    if (GetFileAttributesW(target) != INVALID_FILE_ATTRIBUTES) { ++r->existing; return; }
    if (wcslen(dest) >= MAX_PATH - 14 || !GetTempFileNameW(dest, L"h3i", 0, tmp)) { ++r->failed; return; }
    // Publish only a complete copy. Never replace a package with the same name.
    if (CopyFileExW(source, tmp, import_360_progress, NULL, NULL, 0) && !setup_cancelled() &&
        MoveFileExW(tmp, target, MOVEFILE_WRITE_THROUGH)) {
        ++r->added;
    } else {
        DWORD error = GetLastError();
        SetFileAttributesW(tmp, FILE_ATTRIBUTE_NORMAL);
        DeleteFileW(tmp);
        if (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS) ++r->existing;
        else if (!setup_cancelled()) ++r->failed;
    }
}

static void import_360_walk(const wchar_t *dir, const wchar_t *dest, int depth, Import360Result *r) {
    wchar_t pattern[PATH_CAP], path[PATH_CAP];
    WIN32_FIND_DATAW entry;
    if (!join_path(pattern, PATH_CAP, dir, L"*")) { ++r->failed; return; }
    HANDLE find = FindFirstFileW(pattern, &entry);
    if (find == INVALID_HANDLE_VALUE) {
        if (GetLastError() != ERROR_FILE_NOT_FOUND) ++r->failed;
        return;
    }
    do {
        if (setup_cancelled()) break;
        if (entry.cFileName[0] == L'.' || (entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        if (!join_path(path, PATH_CAP, dir, entry.cFileName)) { ++r->failed; continue; }
        if (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (depth < 6 && _wcsicmp(path, dest)) import_360_walk(path, dest, depth + 1, r);
        } else if (entry.nFileSizeHigh || entry.nFileSizeLow >= 0x600)
            import_360_copy(path, entry.cFileName, dest, r);
    } while (FindNextFileW(find, &entry));
    if (!setup_cancelled() && GetLastError() != ERROR_NO_MORE_FILES) ++r->failed;
    FindClose(find);
}

static Import360Result import_360_queue(const wchar_t *source, const wchar_t *data) {
    wchar_t dest[PATH_CAP];
    Import360Result r = {0};
    DWORD attr = GetFileAttributesW(source);
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY) ||
        (attr & FILE_ATTRIBUTE_REPARSE_POINT) || !join_path(dest, PATH_CAP, data, L"import")) {
        ++r.failed;
        return r;
    }
    ensure_dir_recursive(dest);
    attr = GetFileAttributesW(dest);
    if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY) || (attr & FILE_ATTRIBUTE_REPARSE_POINT))
        ++r.failed;
    else
        import_360_walk(source, dest, 0, &r);
    return r;
}

#else

static int import_360_stream(int input, int output) {
    unsigned char block[32768];
    for (;;) {
        if (setup_cancelled()) return 0;
        ssize_t bytes = read(input, block, sizeof(block));
        if (bytes < 0 && errno == EINTR) continue;
        if (bytes < 0) return 0;
        if (!bytes) return fsync(output) == 0;
        for (ssize_t at = 0; at < bytes;) {
            ssize_t n = write(output, block + at, (size_t)(bytes - at));
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return 0;
            at += n;
        }
    }
}

static void import_360_copy(const char *source, const char *name, const char *dest, Import360Result *r) {
    unsigned char head[0x37a];
    int input = open(source, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (input < 0) { ++r->failed; return; }
    ssize_t got = pread(input, head, sizeof(head), 0);
    if (got < 0) ++r->failed;
    if (got == (ssize_t)sizeof(head) && import_360_header(head)) {
        char target[PATH_CAP], tmp[PATH_CAP];
        struct stat st;
        if (!join_path(target, PATH_CAP, dest, name) || !join_path(tmp, PATH_CAP, dest, ".import-XXXXXX")) {
            ++r->failed;
        } else if (!lstat(target, &st)) {
            ++r->existing;
        } else {
            int output = mkstemp(tmp);
            if (output < 0) ++r->failed;
            else {
                int ok = import_360_stream(input, output);
                if (close(output)) ok = 0;
                if (ok && !setup_cancelled()) {
                    if (!renameat2(AT_FDCWD, tmp, AT_FDCWD, target, RENAME_NOREPLACE)) ++r->added;
                    else if (errno == EEXIST) ++r->existing;
                    else ++r->failed;
                } else if (!setup_cancelled()) ++r->failed;
                unlink(tmp);
            }
        }
    }
    close(input);
}

static void import_360_walk(const char *dir, const char *dest, int depth, Import360Result *r) {
    DIR *d = opendir(dir);
    if (!d) { ++r->failed; return; }
    while (!setup_cancelled()) {
        errno = 0;
        struct dirent *e = readdir(d);
        if (!e) { if (errno) ++r->failed; break; }
        if (e->d_name[0] == '.') continue;
        char path[PATH_CAP];
        struct stat st;
        if (!join_path(path, sizeof(path), dir, e->d_name) || lstat(path, &st)) { ++r->failed; continue; }
        if (S_ISDIR(st.st_mode)) {
            if (depth < 6 && strcmp(path, dest)) import_360_walk(path, dest, depth + 1, r);
        } else if (S_ISREG(st.st_mode) && st.st_size >= 0x600)
            import_360_copy(path, e->d_name, dest, r);
    }
    closedir(d);
}

static Import360Result import_360_queue(const char *source, const char *data) {
    char dest[PATH_CAP];
    struct stat st;
    Import360Result r = {0};
    if (lstat(source, &st) || !S_ISDIR(st.st_mode) || !join_path(dest, sizeof(dest), data, "import")) {
        ++r.failed;
        return r;
    }
    ensure_dir_recursive(dest);
    if (lstat(dest, &st) || !S_ISDIR(st.st_mode)) ++r.failed;
    else import_360_walk(source, dest, 0, &r);
    return r;
}

#endif
#endif
