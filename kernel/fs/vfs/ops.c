#include "fs/vfs/ops.h"

#include <fs/fcntl.h>

#include "fs/vfs/file.h"
#include "fs/vfs/fs.h"
#include "fs/vfs/vfs.h"
#include "types.h"
#include "platform.h"
#include "defs.h"

/*
 * get_absolute_path — resolve `path` relative to `cwd` into `absolute_path`.
 *
 * Handles ./, ../, //, trailing /.  In-place compaction: writes component
 * separators BEFORE each component to avoid double slashes.
 */
void get_absolute_path(const char *path, const char *cwd, char *absolute_path)
{
    char *dst;
    int len;

    /* 1. build concatenated absolute string in output buffer */
    if (!path || path[0] == '\0') {
        strncpy(absolute_path, cwd, MAXPATH - 1);
    } else if (path[0] == '/') {
        strncpy(absolute_path, path, MAXPATH - 1);
    } else {
        dst = absolute_path;
        const char *const end = absolute_path + MAXPATH - 2;
        for (const char *s = cwd; *s && dst < end; s++) *dst++ = *s;
        if (dst < end) *dst++ = '/';
        for (const char *s = path; *s && dst < end; s++) *dst++ = *s;
        *dst = '\0';
    }
    absolute_path[MAXPATH - 1] = '\0';

    /* 2. in-place normalisation: dst trails, i reads */
    dst = absolute_path;
    for (int i = 0; absolute_path[i]; ) {
        /* skip slashes */
        if (absolute_path[i] == '/') {
            while (absolute_path[i] == '/') i++;
            continue;
        }
        /* extract component */
        int start = i;
        while (absolute_path[i] && absolute_path[i] != '/') i++;
        len = i - start;

        /* "." — skip */
        if (len == 1 && absolute_path[start] == '.')
            continue;

        /* ".." — pop: remove last component (if any) */
        if (len == 2 && absolute_path[start] == '.' && absolute_path[start + 1] == '.') {
            if (dst > absolute_path) {
                while (dst > absolute_path && dst[-1] != '/') dst--;
                if (dst > absolute_path) dst--;  // remove the '/' too
            }
            continue;
        }

        /* emit '/' separator then copy component */
        *dst++ = '/';
        for (int j = 0; j < len; j++) *dst++ = absolute_path[start + j];
    }

    /* 3. finalise: ensure leading '/', no trailing garbage */
    if (dst == absolute_path) *dst++ = '/';
    *dst = '\0';
}

// Paths

// Copy the next path element from path into name.
// Return a pointer to the element following the copied one.
// The returned path has no leading slashes,
// so the caller can check *path=='\0' to see if the name is the last one.
// If no name to remove, return 0.
//
// Examples:
//   skipelem("a/bb/c", name) = "bb/c", setting name = "a"
//   skipelem("///a//bb", name) = "bb", setting name = "a"
//   skipelem("a", name) = "", setting name = "a"
//   skipelem("", name) = skipelem("////", name) = 0
//
// static char*
// skipelem(char *path, char *name)
// {
//     char *s;
//     int len;

//     while(*path == '/')
//         path++;
//     if(*path == 0)
//         return 0;
//     s = path;
//     while(*path != '/' && *path != 0)
//         path++;
//     len = path - s;
//     if(len >= DIRSIZ)
//         memmove(name, s, DIRSIZ);
//     else {
//         memmove(name, s, len);
//         name[len] = 0;
//     }
//     while(*path == '/')
//         path++;
//     return path;
// }

// Look up and return the inode for a path name.
// If parent != 0, return the inode for the parent and copy the final
// path element into name, which must have room for DIRSIZ bytes.
// Must be called inside a transaction since it calls iput().
static struct inode *namex(char *path, int nameiparent, char *name) {
    char abs[MAXPATH];
    char parent[MAXPATH];
    char *slash = NULL;

    get_absolute_path(path, myproc()->cwd.path, abs);
    if (!nameiparent)
        return vfs_namei(abs);
    if (!strcmp(abs, "/"))
        return NULL;

    for (char *p = abs; *p; p++) {
        if (*p == '/') slash = p;
    }
    if (!slash)
        return NULL;

    strncpy(name, slash + 1, DIRSIZ);
    name[DIRSIZ - 1] = '\0';

    if (slash == abs) {
        strcpy(parent, "/");
    } else {
        int len = slash - abs;
        memmove(parent, abs, len);
        parent[len] = '\0';
    }
    return vfs_namei(parent);
}

struct inode *namei(char *path) {
    char name[MAXPATH];
    get_absolute_path(path, myproc()->cwd.path, name);
    return vfs_namei(name);
}

struct inode *nameiparent(char *path, char *name) { return namex(path, 1, name); }
