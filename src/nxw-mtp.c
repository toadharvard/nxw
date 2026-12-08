/*
 * nxw-mtp: minimal native libmtp CLI with path-based access and JSON output.
 * Build: clang -O2 -Wall -Wextra -I/opt/homebrew/opt/libmtp/include \
 *        -L/opt/homebrew/opt/libmtp/lib -Wl,-rpath,/opt/homebrew/opt/libmtp/lib -lmtp \
 *        -o ~/.local/libexec/nxw-mtp ~/.local/libexec/nxw-mtp.c
 */
#include <errno.h>
#include <libmtp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static void print_json_str(const char *s) {
    putchar('"');
    if (s) {
        for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
            switch (*p) {
                case '"':  fputs("\\\"", stdout); break;
                case '\\': fputs("\\\\", stdout); break;
                case '\b': fputs("\\b", stdout);  break;
                case '\f': fputs("\\f", stdout);  break;
                case '\n': fputs("\\n", stdout);  break;
                case '\r': fputs("\\r", stdout);  break;
                case '\t': fputs("\\t", stdout);  break;
                default:
                    if (*p < 0x20) printf("\\u%04x", *p);
                    else putchar(*p);
            }
        }
    }
    putchar('"');
}

static bool contains_ci(const char *hay, const char *needle) {
    if (!hay || !needle) return false;
    size_t nlen = strlen(needle);
    if (nlen == 0) return true;
    for (const char *p = hay; *p; p++) {
        if (strncasecmp(p, needle, nlen) == 0) return true;
    }
    return false;
}

static void free_file_list(LIBMTP_file_t *list) {
    while (list) {
        LIBMTP_file_t *next = list->next;
        LIBMTP_destroy_file_t(list);
        list = next;
    }
}

static LIBMTP_mtpdevice_t *open_device(void) {
    LIBMTP_Init();
    LIBMTP_raw_device_t *raw = NULL;
    int count = 0;
    LIBMTP_error_number_t err = LIBMTP_Detect_Raw_Devices(&raw, &count);
    if (err != LIBMTP_ERROR_NONE || count == 0 || !raw) {
        if (raw) free(raw);
        return NULL;
    }
    LIBMTP_mtpdevice_t *dev = LIBMTP_Open_Raw_Device_Uncached(&raw[0]);
    free(raw);
    if (!dev) return NULL;
    LIBMTP_Get_Storage(dev, LIBMTP_STORAGE_SORTBY_NOTSORTED);
    return dev;
}

static LIBMTP_devicestorage_t *pick_storage(LIBMTP_mtpdevice_t *dev, const char *want) {
    LIBMTP_devicestorage_t *s = dev->storage;
    if (!s) return NULL;
    if (want && *want) {
        char *end = NULL;
        unsigned long id = strtoul(want, &end, 0);
        if (end && *end == '\0') {
            for (LIBMTP_devicestorage_t *cur = s; cur; cur = cur->next)
                if (cur->id == (uint32_t)id) return cur;
        }
        for (LIBMTP_devicestorage_t *cur = s; cur; cur = cur->next)
            if (cur->StorageDescription && contains_ci(cur->StorageDescription, want))
                return cur;
        return NULL;
    }
    for (LIBMTP_devicestorage_t *cur = s; cur; cur = cur->next)
        if (cur->StorageDescription && contains_ci(cur->StorageDescription, "External SD"))
            return cur;
    for (LIBMTP_devicestorage_t *cur = s; cur; cur = cur->next)
        if (cur->StorageDescription &&
            contains_ci(cur->StorageDescription, "SD Card") &&
            !contains_ci(cur->StorageDescription, "install"))
            return cur;
    return s;
}

typedef struct {
    bool found;
    bool is_dir;
    uint32_t id;
    uint64_t size;
} EntryInfo;

static EntryInfo find_child(LIBMTP_mtpdevice_t *dev, uint32_t storage_id,
                            uint32_t parent_id, const char *name) {
    EntryInfo res = {0};
    LIBMTP_file_t *files = LIBMTP_Get_Files_And_Folders(dev, storage_id, parent_id);
    LIBMTP_file_t *ci_match = NULL;
    for (LIBMTP_file_t *f = files; f; f = f->next) {
        if (!f->filename) continue;
        if (strcmp(f->filename, name) == 0) {
            res.found = true;
            res.is_dir = (f->filetype == LIBMTP_FILETYPE_FOLDER);
            res.id = f->item_id;
            res.size = f->filesize;
            free_file_list(files);
            return res;
        }
        if (!ci_match && strcasecmp(f->filename, name) == 0) ci_match = f;
    }
    if (ci_match) {
        res.found = true;
        res.is_dir = (ci_match->filetype == LIBMTP_FILETYPE_FOLDER);
        res.id = ci_match->item_id;
        res.size = ci_match->filesize;
    }
    free_file_list(files);
    return res;
}

static EntryInfo resolve_path(LIBMTP_mtpdevice_t *dev, uint32_t storage_id,
                              const char *path, bool create_dirs) {
    EntryInfo cur = {
        .found = true,
        .is_dir = true,
        .id = LIBMTP_FILES_AND_FOLDERS_ROOT,
        .size = 0,
    };
    if (!path || !*path || strcmp(path, "/") == 0) return cur;

    char *copy = strdup(path);
    if (!copy) { cur.found = false; return cur; }
    char *save = NULL;
    for (char *tok = strtok_r(copy, "/", &save); tok; tok = strtok_r(NULL, "/", &save)) {
        if (!*tok || strcmp(tok, ".") == 0) continue;
        if (!cur.is_dir) { cur.found = false; break; }
        EntryInfo next = find_child(dev, storage_id, cur.id, tok);
        if (!next.found) {
            if (!create_dirs) { cur.found = false; break; }
            char *dup_name = strdup(tok);
            uint32_t new_id = LIBMTP_Create_Folder(dev, dup_name, cur.id, storage_id);
            free(dup_name);
            if (new_id == 0) { cur.found = false; break; }
            next.found = true;
            next.is_dir = true;
            next.id = new_id;
            next.size = 0;
        }
        cur = next;
    }
    free(copy);
    return cur;
}

static const char *path_basename(const char *p) {
    const char *slash = strrchr(p, '/');
    return slash ? slash + 1 : p;
}

static int cmd_status(LIBMTP_mtpdevice_t *dev) {
    char *model = LIBMTP_Get_Modelname(dev);
    char *friendly = LIBMTP_Get_Friendlyname(dev);
    fputs("{\"model\":", stdout);
    print_json_str(model ? model : "");
    fputs(",\"friendly\":", stdout);
    print_json_str(friendly ? friendly : "");
    fputs(",\"storages\":[", stdout);
    bool first = true;
    for (LIBMTP_devicestorage_t *s = dev->storage; s; s = s->next) {
        if (!first) putchar(',');
        first = false;
        printf("{\"id\":\"0x%x\",\"name\":", s->id);
        print_json_str(s->StorageDescription ? s->StorageDescription : "");
        printf(",\"free_bytes\":%llu,\"max_bytes\":%llu}",
               (unsigned long long)s->FreeSpaceInBytes,
               (unsigned long long)s->MaxCapacity);
    }
    fputs("]}\n", stdout);
    free(model);
    free(friendly);
    return 0;
}

static int cmd_ls(LIBMTP_mtpdevice_t *dev, uint32_t storage_id, const char *path) {
    EntryInfo target = resolve_path(dev, storage_id, path, false);
    if (!target.found) {
        fprintf(stderr, "not found: %s\n", path);
        return 1;
    }
    if (!target.is_dir) {
        fputs("[{\"name\":", stdout);
        print_json_str(path_basename(path));
        printf(",\"type\":\"file\",\"size\":%llu}]\n", (unsigned long long)target.size);
        return 0;
    }
    LIBMTP_file_t *files = LIBMTP_Get_Files_And_Folders(dev, storage_id, target.id);
    putchar('[');
    bool first = true;
    for (LIBMTP_file_t *f = files; f; f = f->next) {
        if (!f->filename) continue;
        if (!first) putchar(',');
        first = false;
        fputs("{\"name\":", stdout);
        print_json_str(f->filename);
        if (f->filetype == LIBMTP_FILETYPE_FOLDER) {
            fputs(",\"type\":\"dir\",\"size\":0}", stdout);
        } else {
            printf(",\"type\":\"file\",\"size\":%llu}", (unsigned long long)f->filesize);
        }
    }
    fputs("]\n", stdout);
    free_file_list(files);
    return 0;
}

static int cmd_cat(LIBMTP_mtpdevice_t *dev, uint32_t storage_id, const char *path) {
    EntryInfo target = resolve_path(dev, storage_id, path, false);
    if (!target.found || target.is_dir) {
        fprintf(stderr, "file not found: %s\n", path);
        return 1;
    }
    if (LIBMTP_Get_File_To_File_Descriptor(dev, target.id, STDOUT_FILENO, NULL, NULL) != 0) {
        LIBMTP_Dump_Errorstack(dev);
        return 1;
    }
    return 0;
}

static int cmd_get(LIBMTP_mtpdevice_t *dev, uint32_t storage_id,
                   const char *remote, const char *local) {
    EntryInfo target = resolve_path(dev, storage_id, remote, false);
    if (!target.found || target.is_dir) {
        fprintf(stderr, "file not found: %s\n", remote);
        return 1;
    }
    const char *out = (local && *local) ? local : path_basename(remote);
    if (LIBMTP_Get_File_To_File(dev, target.id, out, NULL, NULL) != 0) {
        LIBMTP_Dump_Errorstack(dev);
        return 1;
    }
    fputs("{\"ok\":true,\"transport\":\"mtp\",\"remote\":", stdout);
    print_json_str(remote);
    fputs(",\"local\":", stdout);
    print_json_str(out);
    printf(",\"size\":%llu}\n", (unsigned long long)target.size);
    return 0;
}

static int cmd_put(LIBMTP_mtpdevice_t *dev, uint32_t storage_id,
                   const char *remote, const char *local) {
    struct stat st;
    if (stat(local, &st) != 0 || !S_ISREG(st.st_mode)) {
        fprintf(stderr, "local file error: %s: %s\n", local, strerror(errno));
        return 1;
    }

    char *rcopy = strdup(remote);
    if (!rcopy) return 1;
    size_t rlen = strlen(rcopy);
    while (rlen > 1 && rcopy[rlen - 1] == '/') rcopy[--rlen] = '\0';

    char *slash = strrchr(rcopy, '/');
    const char *dir_path = "/";
    const char *fname = rcopy;
    if (slash) {
        fname = slash + 1;
        if (slash == rcopy) dir_path = "/";
        else { *slash = '\0'; dir_path = rcopy; }
    }
    if (!*fname) fname = path_basename(local);

    EntryInfo parent = resolve_path(dev, storage_id, dir_path, true);
    if (!parent.found || !parent.is_dir) {
        fprintf(stderr, "failed to resolve/create dir: %s\n", dir_path);
        free(rcopy);
        return 1;
    }

    EntryInfo existing = find_child(dev, storage_id, parent.id, fname);
    if (existing.found) {
        if (existing.is_dir) {
            fprintf(stderr, "destination is a directory: %s\n", remote);
            free(rcopy);
            return 1;
        }
        if (LIBMTP_Delete_Object(dev, existing.id) != 0) {
            LIBMTP_Dump_Errorstack(dev);
            free(rcopy);
            return 1;
        }
    }

    LIBMTP_file_t *f = LIBMTP_new_file_t();
    f->filename = strdup(fname);
    f->filesize = (uint64_t)st.st_size;
    f->parent_id = parent.id;
    f->storage_id = storage_id;
    f->filetype = LIBMTP_FILETYPE_UNKNOWN;

    int rc = LIBMTP_Send_File_From_File(dev, local, f, NULL, NULL);
    LIBMTP_destroy_file_t(f);
    free(rcopy);
    if (rc != 0) {
        LIBMTP_Dump_Errorstack(dev);
        return 1;
    }
    fputs("{\"ok\":true,\"transport\":\"mtp\",\"remote\":", stdout);
    print_json_str(remote);
    fputs(",\"local\":", stdout);
    print_json_str(local);
    printf(",\"size\":%llu}\n", (unsigned long long)st.st_size);
    return 0;
}

static int cmd_rm(LIBMTP_mtpdevice_t *dev, uint32_t storage_id, const char *remote) {
    EntryInfo target = resolve_path(dev, storage_id, remote, false);
    if (!target.found || target.id == LIBMTP_FILES_AND_FOLDERS_ROOT) {
        fprintf(stderr, "not found: %s\n", remote);
        return 1;
    }
    if (LIBMTP_Delete_Object(dev, target.id) != 0) {
        LIBMTP_Dump_Errorstack(dev);
        return 1;
    }
    fputs("{\"ok\":true,\"transport\":\"mtp\",\"remote\":", stdout);
    print_json_str(remote);
    fputs("}\n", stdout);
    return 0;
}

static int cmd_mkdir(LIBMTP_mtpdevice_t *dev, uint32_t storage_id, const char *remote) {
    EntryInfo target = resolve_path(dev, storage_id, remote, true);
    if (!target.found || !target.is_dir) {
        fprintf(stderr, "mkdir failed: %s\n", remote);
        return 1;
    }
    fputs("{\"ok\":true,\"transport\":\"mtp\",\"remote\":", stdout);
    print_json_str(remote);
    fputs("}\n", stdout);
    return 0;
}

int main(int argc, char **argv) {
    const char *storage_want = getenv("NXW_STORAGE");
    int idx = 1;
    while (idx < argc && (strcmp(argv[idx], "-s") == 0 || strcmp(argv[idx], "--storage") == 0)) {
        if (idx + 1 >= argc) { fprintf(stderr, "--storage requires value\n"); return 64; }
        storage_want = argv[idx + 1];
        idx += 2;
    }
    if (idx >= argc) {
        fprintf(stderr, "usage: nxw-mtp [-s STORAGE] status|ls [P]|cat P|get P [L]|put P L|rm P|mkdir P\n");
        return 64;
    }

    const char *cmd = argv[idx++];
    LIBMTP_mtpdevice_t *dev = open_device();
    if (!dev) {
        fprintf(stderr, "no MTP device\n");
        return 2;
    }

    int rc = 0;
    if (strcmp(cmd, "status") == 0) {
        rc = cmd_status(dev);
    } else {
        LIBMTP_devicestorage_t *st = pick_storage(dev, storage_want);
        if (!st) {
            fprintf(stderr, "storage not found\n");
            LIBMTP_Release_Device(dev);
            return 1;
        }
        if (strcmp(cmd, "ls") == 0) rc = cmd_ls(dev, st->id, idx < argc ? argv[idx] : "/");
        else if (strcmp(cmd, "cat") == 0 && idx < argc) rc = cmd_cat(dev, st->id, argv[idx]);
        else if (strcmp(cmd, "get") == 0 && idx < argc) rc = cmd_get(dev, st->id, argv[idx], idx + 1 < argc ? argv[idx + 1] : NULL);
        else if (strcmp(cmd, "put") == 0 && idx + 1 < argc) rc = cmd_put(dev, st->id, argv[idx], argv[idx + 1]);
        else if (strcmp(cmd, "rm") == 0 && idx < argc) rc = cmd_rm(dev, st->id, argv[idx]);
        else if (strcmp(cmd, "mkdir") == 0 && idx < argc) rc = cmd_mkdir(dev, st->id, argv[idx]);
        else { fprintf(stderr, "bad args\n"); rc = 64; }
    }

    LIBMTP_Release_Device(dev);
    return rc;
}
