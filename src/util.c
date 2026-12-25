#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700

#include "util.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <limits.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#ifdef __APPLE__
#include <sys/clonefile.h>
#endif
#include <unistd.h>

/* --- strlist --- */

void strlist_init(struct strlist *list) {
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

void strlist_free(struct strlist *list) {
    size_t i;
    if (list == NULL) {
        return;
    }
    for (i = 0; i < list->count; i++) {
        free(list->items[i]);
    }
    free(list->items);
    strlist_init(list);
}

int strlist_push(struct strlist *list, const char *value) {
    char *copy;

    if (list == NULL || value == NULL) {
        return -1;
    }

    if (list->count == list->capacity) {
        size_t next_cap = list->capacity == 0 ? 8 : list->capacity * 2;
        char **next_items = realloc(list->items, sizeof(char *) * next_cap);
        if (next_items == NULL) {
            return -1;
        }
        list->items = next_items;
        list->capacity = next_cap;
    }

    copy = xstrdup(value);
    if (copy == NULL) {
        return -1;
    }

    list->items[list->count++] = copy;
    return 0;
}

int strlist_contains(const struct strlist *list, const char *needle) {
    size_t i;

    if (list == NULL || needle == NULL) {
        return 0;
    }

    for (i = 0; i < list->count; i++) {
        if (list->items[i] != NULL && strcmp(list->items[i], needle) == 0) {
            return 1;
        }
    }
    return 0;
}

static int compare_str_ptrs(const void *a, const void *b) {
    const char *sa = *(const char *const *) a;
    const char *sb = *(const char *const *) b;
    return strcmp(sa, sb);
}

void strlist_sort(struct strlist *list) {
    if (list == NULL || list->count < 2) {
        return;
    }
    qsort(list->items, list->count, sizeof(char *), compare_str_ptrs);
}

/* --- process execution --- */

int run_command_capture(const char *cwd,
                        const struct env_pair *envs,
                        size_t env_count,
                        char *const argv[],
                        struct command_result *result) {
    int pipefd[2];
    pid_t pid;
    char buffer[4096];
    char *output = NULL;
    size_t capacity = 0;
    size_t used = 0;
    int wait_status = 0;
    pid_t waited;

    if (result == NULL) {
        return -1;
    }

    result->exit_code = -1;
    result->output = NULL;
    result->length = 0;

    if (pipe(pipefd) != 0) {
        return -1;
    }

    pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return -1;
    }

    if (pid == 0) {
        if (cwd != NULL && chdir(cwd) != 0) {
            dprintf(STDERR_FILENO, "failed to chdir to %s: %s\n", cwd, strerror(errno));
            _exit(127);
        }

        for (size_t i = 0; i < env_count; i++) {
            if (setenv(envs[i].name, envs[i].value, 1) != 0) {
                dprintf(STDERR_FILENO, "failed to set %s: %s\n", envs[i].name, strerror(errno));
                _exit(127);
            }
        }

        close(pipefd[0]);
        if (dup2(pipefd[1], STDOUT_FILENO) < 0 || dup2(pipefd[1], STDERR_FILENO) < 0) {
            dprintf(STDERR_FILENO, "failed to redirect output: %s\n", strerror(errno));
            _exit(127);
        }
        close(pipefd[1]);
        execvp(argv[0], argv);
        dprintf(STDERR_FILENO, "failed to exec %s: %s\n", argv[0], strerror(errno));
        _exit(127);
    }

    close(pipefd[1]);
    for (;;) {
        ssize_t bytes = read(pipefd[0], buffer, sizeof(buffer));
        if (bytes < 0) {
            if (errno == EINTR) {
                continue;
            }
            free(output);
            close(pipefd[0]);
            while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {
            }
            return -1;
        }
        if (bytes == 0) {
            break;
        }
        {
            size_t needed = used + (size_t) bytes + 1;
            if (needed > capacity) {
                size_t next_capacity = capacity == 0 ? 4096 : capacity;
                char *next_output;
                while (next_capacity < needed) {
                    if (next_capacity > (size_t) -1 / 2) {
                        next_capacity = needed;
                        break;
                    }
                    next_capacity *= 2;
                }
                next_output = realloc(output, next_capacity);
                if (next_output == NULL) {
                    free(output);
                    close(pipefd[0]);
                    while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {
                    }
                    return -1;
                }
                output = next_output;
                capacity = next_capacity;
            }
            memcpy(output + used, buffer, (size_t) bytes);
            used += (size_t) bytes;
            output[used] = '\0';
        }
    }
    close(pipefd[0]);

    do {
        waited = waitpid(pid, &wait_status, 0);
    } while (waited < 0 && errno == EINTR);

    if (waited < 0) {
        free(output);
        return -1;
    }

    if (output == NULL) {
        output = xstrdup("");
        if (output == NULL) {
            return -1;
        }
    }

    result->exit_code = WIFEXITED(wait_status) ? WEXITSTATUS(wait_status) :
                        (WIFSIGNALED(wait_status) ? 128 + WTERMSIG(wait_status) : 128);
    result->output = output;
    result->length = used;
    return 0;
}

/* --- string helpers --- */

char *trim_output(char *text) {
    size_t length;

    if (text == NULL) {
        return NULL;
    }

    while (*text != '\0' && isspace((unsigned char) *text)) {
        text++;
    }

    length = strlen(text);
    while (length > 0 && isspace((unsigned char) text[length - 1])) {
        text[--length] = '\0';
    }

    return text;
}

char *xstrdup(const char *value) {
    size_t length;
    char *copy;

    if (value == NULL) {
        return NULL;
    }

    length = strlen(value);
    copy = malloc(length + 1);
    if (copy == NULL) {
        return NULL;
    }

    memcpy(copy, value, length + 1);
    return copy;
}

int xasprintf(char **out, const char *format, ...) {
    va_list args;
    va_list copy;
    int length;
    int written;

    if (out == NULL) {
        return -1;
    }
    *out = NULL;

    va_start(args, format);
    va_copy(copy, args);
    length = vsnprintf(NULL, 0, format, copy);
    va_end(copy);
    if (length < 0) {
        va_end(args);
        return -1;
    }

    *out = malloc((size_t) length + 1);
    if (*out == NULL) {
        va_end(args);
        return -1;
    }

    written = vsnprintf(*out, (size_t) length + 1, format, args);
    va_end(args);
    if (written < 0) {
        free(*out);
        *out = NULL;
        return -1;
    }
    return 0;
}

int parse_git_bool_strict(const char *value, int *out) {
    char lowered[16];
    size_t i;

    if (value == NULL || out == NULL) {
        return -1;
    }

    for (i = 0; i < sizeof(lowered) - 1 && value[i] != '\0'; i++) {
        lowered[i] = (char) tolower((unsigned char) value[i]);
    }
    lowered[i] = '\0';

    if (value[i] != '\0') {
        return -1;
    }

    if (strcmp(lowered, "true") == 0 ||
        strcmp(lowered, "1") == 0 ||
        strcmp(lowered, "yes") == 0 ||
        strcmp(lowered, "on") == 0) {
        *out = 1;
        return 0;
    }
    if (strcmp(lowered, "false") == 0 ||
        strcmp(lowered, "0") == 0 ||
        strcmp(lowered, "no") == 0 ||
        strcmp(lowered, "off") == 0) {
        *out = 0;
        return 0;
    }
    return -1;
}

int parse_git_bool(const char *value) {
    int parsed = 0;
    if (parse_git_bool_strict(value, &parsed) != 0) {
        return 0;
    }
    return parsed;
}

/* --- path helpers --- */

char *join_path(const char *left, const char *right) {
    size_t left_length;
    size_t right_length;
    int needs_slash;
    char *path;

    if (left == NULL || right == NULL) {
        return NULL;
    }

    left_length = strlen(left);
    right_length = strlen(right);
    needs_slash = left_length > 0 && left[left_length - 1] != '/';
    path = malloc(left_length + right_length + (size_t) needs_slash + 1);
    if (path == NULL) {
        return NULL;
    }

    memcpy(path, left, left_length);
    if (needs_slash) {
        path[left_length] = '/';
        memcpy(path + left_length + 1, right, right_length + 1);
    } else {
        memcpy(path + left_length, right, right_length + 1);
    }

    return path;
}

char *path_basename(const char *path) {
    char *copy;
    size_t len;
    const char *slash;
    char *result;

    if (path == NULL || *path == '\0') {
        return xstrdup("snaptree");
    }

    copy = xstrdup(path);
    if (copy == NULL) {
        return NULL;
    }
    len = strlen(copy);
    while (len > 1 && copy[len - 1] == '/') {
        copy[--len] = '\0';
    }
    slash = strrchr(copy, '/');
    result = xstrdup((slash != NULL && slash[1] != '\0') ? slash + 1 : copy);
    free(copy);
    if (result == NULL || result[0] == '\0' || strcmp(result, "/") == 0) {
        free(result);
        return xstrdup("snaptree");
    }
    return result;
}

char *absolute_path(const char *path) {
    char resolved[PATH_MAX];
    char cwd[PATH_MAX];
    char *copy;
    size_t len;

    if (path == NULL || path[0] == '\0') {
        return NULL;
    }

    copy = xstrdup(path);
    if (copy == NULL) {
        return NULL;
    }
    len = strlen(copy);
    while (len > 1 && copy[len - 1] == '/') {
        copy[--len] = '\0';
    }

    if (realpath(copy, resolved) != NULL) {
        free(copy);
        return xstrdup(resolved);
    }

    {
        char *slash = strrchr(copy, '/');
        if (slash != NULL) {
            const char *base = slash + 1;
            const char *parent;
            *slash = '\0';
            parent = copy[0] != '\0' ? copy : "/";
            if (realpath(parent, resolved) != NULL) {
                char *result = join_path(resolved, base);
                free(copy);
                return result;
            }
            *slash = '/';
        }
    }

    if (copy[0] == '/') {
        return copy;
    }
    if (getcwd(cwd, sizeof(cwd)) == NULL) {
        free(copy);
        return NULL;
    }
    {
        char *result = join_path(cwd, copy);
        free(copy);
        return result;
    }
}

int is_safe_relative_subpath(const char *path) {
    const char *p;

    if (path == NULL || *path == '\0' || path[0] == '/') {
        return 0;
    }

    p = path;
    while (*p != '\0') {
        const char *seg_start = p;
        size_t seg_len;
        while (*p != '\0' && *p != '/') {
            p++;
        }
        seg_len = (size_t) (p - seg_start);
        if (seg_len == 0 ||
            (seg_len == 1 && seg_start[0] == '.') ||
            (seg_len == 2 && seg_start[0] == '.' && seg_start[1] == '.')) {
            return 0;
        }
        if (*p == '/') {
            p++;
            if (*p == '\0') {
                return 0;
            }
        }
    }

    return 1;
}

int is_self_or_ancestor(const char *candidate, const char *target) {
    size_t clen;
    if (candidate == NULL || target == NULL) {
        return 0;
    }
    clen = strlen(candidate);
    if (strcmp(candidate, target) == 0) {
        return 1;
    }
    return clen > 0 && strncmp(candidate, target, clen) == 0 && target[clen] == '/';
}

/* --- filesystem helpers --- */

int ensure_directory(const char *path) {
    char *copy;
    char *cursor;

    if (path == NULL || *path == '\0') {
        errno = EINVAL;
        return -1;
    }
    if (strcmp(path, "/") == 0) {
        return 0;
    }

    copy = xstrdup(path);
    if (copy == NULL) {
        return -1;
    }

    for (cursor = copy + 1; *cursor != '\0'; cursor++) {
        if (*cursor == '/') {
            *cursor = '\0';
            if (mkdir(copy, 0777) != 0 && errno != EEXIST) {
                free(copy);
                return -1;
            }
            *cursor = '/';
        }
    }

    if (mkdir(copy, 0777) != 0 && errno != EEXIST) {
        free(copy);
        return -1;
    }

    free(copy);
    return 0;
}

int ensure_parent_directory(const char *path) {
    char *parent = xstrdup(path);
    char *slash;
    int status = 0;

    if (parent == NULL) {
        errno = ENOMEM;
        return -1;
    }

    slash = strrchr(parent, '/');
    if (slash != NULL && slash != parent) {
        *slash = '\0';
        status = ensure_directory(parent);
    }

    free(parent);
    return status;
}

char *create_unique_subdir(const char *parent_dir, const char *prefix) {
    char rand_hex[9];
    int attempt;

    if (parent_dir == NULL || prefix == NULL) {
        errno = EINVAL;
        return NULL;
    }

    for (attempt = 0; attempt < 32; attempt++) {
        char *candidate = NULL;
        random_hex_suffix(rand_hex, 4);
        if (xasprintf(&candidate, "%s/%s-%d-%s", parent_dir, prefix, (int) getpid(), rand_hex) != 0) {
            errno = ENOMEM;
            return NULL;
        }
        if (mkdir(candidate, 0700) == 0) {
            return candidate;
        }
        if (errno != EEXIST) {
            int saved = errno;
            free(candidate);
            errno = saved;
            return NULL;
        }
        free(candidate);
    }

    errno = EEXIST;
    return NULL;
}

int path_exists(const char *path) {
    struct stat info;
    return path != NULL && lstat(path, &info) == 0;
}

int is_symlink(const char *path) {
    struct stat info;
    return path != NULL && lstat(path, &info) == 0 && S_ISLNK(info.st_mode);
}

int is_real_directory(const char *path) {
    struct stat info;
    return path != NULL && lstat(path, &info) == 0 && S_ISDIR(info.st_mode);
}

int is_empty_directory(const char *path) {
    DIR *dir;
    const struct dirent *entry;

    dir = opendir(path);
    if (dir == NULL) {
        return 0;
    }

    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0) {
            closedir(dir);
            return 0;
        }
    }

    closedir(dir);
    return 1;
}

static int remove_tree_callback(const char *path,
                                const struct stat *info,
                                int typeflag,
                                struct FTW *context) {
    (void) info;
    (void) context;

    if (typeflag == FTW_DP || typeflag == FTW_D) {
        return rmdir(path);
    }
    return unlink(path);
}

int remove_tree(const char *path) {
    if (path == NULL || !path_exists(path)) {
        return 0;
    }
    return nftw(path, remove_tree_callback, 32, FTW_DEPTH | FTW_PHYS);
}

int remove_path(const char *path) {
    struct stat info;

    if (lstat(path, &info) != 0) {
        return errno == ENOENT ? 0 : -1;
    }
    if (S_ISDIR(info.st_mode)) {
        return remove_tree(path);
    }
    return unlink(path);
}

int write_text_file(const char *path, const char *content) {
    char *tmp_path = NULL;
    char rand_hex[9];
    int fd = -1;
    int attempt;
    size_t remaining;
    const char *cursor;
    int status = -1;

    for (attempt = 0; attempt < 16; attempt++) {
        random_hex_suffix(rand_hex, 4);
        free(tmp_path);
        tmp_path = NULL;
        if (xasprintf(&tmp_path, "%s.tmp-%d-%s", path, (int) getpid(), rand_hex) != 0) {
            return -1;
        }
        fd = open(tmp_path, O_CREAT | O_EXCL | O_WRONLY, 0666);
        if (fd >= 0 || errno != EEXIST) {
            break;
        }
    }
    if (fd < 0) {
        free(tmp_path);
        return -1;
    }

    remaining = strlen(content);
    cursor = content;
    while (remaining > 0) {
        ssize_t wrote = write(fd, cursor, remaining);
        if (wrote < 0) {
            if (errno == EINTR) {
                continue;
            }
            goto cleanup;
        }
        cursor += wrote;
        remaining -= (size_t) wrote;
    }

    if (close(fd) != 0) {
        fd = -1;
        goto cleanup;
    }
    fd = -1;

    if (rename(tmp_path, path) != 0) {
        goto cleanup;
    }

    status = 0;

cleanup:
    if (fd >= 0) {
        close(fd);
    }
    if (status != 0 && tmp_path != NULL) {
        unlink(tmp_path);
    }
    free(tmp_path);
    return status;
}

char *read_text_file(const char *path) {
    FILE *file;
    char chunk[4096];
    char *buffer = NULL;
    size_t capacity = 0;
    size_t used = 0;
    size_t n;

    file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }

    while ((n = fread(chunk, 1, sizeof(chunk), file)) > 0) {
        if (used + n + 1 > capacity) {
            size_t next_capacity = capacity == 0 ? 4096 : capacity * 2;
            while (next_capacity < used + n + 1) {
                next_capacity *= 2;
            }
            {
                char *next_buffer = realloc(buffer, next_capacity);
                if (next_buffer == NULL) {
                    free(buffer);
                    fclose(file);
                    return NULL;
                }
                buffer = next_buffer;
                capacity = next_capacity;
            }
        }
        memcpy(buffer + used, chunk, n);
        used += n;
    }

    if (ferror(file)) {
        free(buffer);
        fclose(file);
        return NULL;
    }

    if (buffer == NULL) {
        buffer = xstrdup("");
    } else {
        buffer[used] = '\0';
    }

    fclose(file);
    return buffer;
}

void format_utc_timestamp(time_t t, char *buf, size_t buf_size) {
    struct tm tm_info;
    if (buf == NULL || buf_size == 0) {
        return;
    }
    if (gmtime_r(&t, &tm_info) == NULL ||
        strftime(buf, buf_size, "%Y-%m-%dT%H:%M:%SZ", &tm_info) == 0) {
        strncpy(buf, "unknown", buf_size - 1);
        buf[buf_size - 1] = '\0';
    }
}

void random_hex_suffix(char *buf, size_t byte_count) {
    static const char hex[] = "0123456789abcdef";
    unsigned char bytes[16];
    size_t filled = 0;
    int fd;
    size_t i;

    if (byte_count > sizeof(bytes)) {
        byte_count = sizeof(bytes);
    }

    fd = open("/dev/urandom", O_RDONLY);
    if (fd >= 0) {
        while (filled < byte_count) {
            ssize_t n = read(fd, bytes + filled, byte_count - filled);
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                break;
            }
            if (n == 0) {
                break;
            }
            filled += (size_t) n;
        }
        close(fd);
    }

    if (filled < byte_count) {
        static unsigned long fallback_counter = 0;
        unsigned long seed = ((unsigned long) getpid() << 16) ^
                             (unsigned long) time(NULL) ^
                             (++fallback_counter * 2654435761ul);
        for (i = filled; i < byte_count; i++) {
            seed = seed * 1103515245ul + 12345ul;
            bytes[i] = (unsigned char) ((seed >> 16) & 0xffu);
        }
    }

    for (i = 0; i < byte_count; i++) {
        buf[i * 2] = hex[(bytes[i] >> 4) & 0x0fu];
        buf[i * 2 + 1] = hex[bytes[i] & 0x0fu];
    }
    buf[byte_count * 2] = '\0';
}

/* --- CoW cloning --- */

int clone_tree(const char *src, const char *dst, int require_cow, FILE *err) {
#ifdef __APPLE__
    if (clonefile(src, dst, CLONE_NOFOLLOW) == 0) {
        return 0;
    }
    {
        int clone_errno = errno;
        if (require_cow) {
            if (err != NULL) {
                fprintf(err, "CoW clone required (--require-cow) but clonefile failed: %s\n",
                        strerror(clone_errno));
            }
            return 1;
        }
    }
    {
        struct command_result result;
        char *argv[] = { "cp", "-p", "-P", "-cR", (char *) src, (char *) dst, NULL };
        memset(&result, 0, sizeof(result));
        if (run_command_capture(NULL, NULL, 0, argv, &result) == 0 && result.exit_code == 0) {
            free(result.output);
            return 0;
        }
        if (err != NULL) {
            fprintf(err, "clone_tree failed: %s\n",
                    result.output ? result.output : strerror(errno));
        }
        free(result.output);
        return 1;
    }
#else
    {
        struct command_result result;
        int dst_existed = path_exists(dst);
        const char *reflink_arg = require_cow ? "--reflink=always" : "--reflink=auto";
        char *argv[] = { "cp", "-a", (char *) reflink_arg, (char *) src, (char *) dst, NULL };
        memset(&result, 0, sizeof(result));
        if (run_command_capture(NULL, NULL, 0, argv, &result) == 0 && result.exit_code == 0) {
            free(result.output);
            return 0;
        }
        if (!dst_existed && path_exists(dst)) {
            remove_path(dst);
        }
        if (err != NULL) {
            if (require_cow) {
                fprintf(err, "CoW clone required (--require-cow) but reflink failed: %s\n",
                        result.output ? trim_output(result.output) : strerror(errno));
            } else {
                fprintf(err, "clone_tree failed: %s\n",
                        result.output ? result.output : strerror(errno));
            }
        }
        free(result.output);
        return 1;
    }
#endif
}
