/*
 * VFS_fat.c — FAT32 filesystem backend implementing filesystem_op vtable.
 *
 * Supports: mount, umount, statfs, flush, open, close, read, write,
 * readat, writeat, getdents, lseek, truncate, stat, fstat, mkdir,
 * unlink, rename, is_dir, chmod (read-only attr), chown (unsupported),
 * utimens, namei.
 *
 * Not supported (FAT32 limitation): link, symlink, readlink, mknod.
 */

#include "types.h"
#include "platform.h"
#include "defs.h"
#include "time.h"
#include "fs/fcntl.h"
#include "fs/stat.h"
#include "lock/lock.h"
#include "fs/vfs/fs.h"
#include "fs/buf.h"
#include "fs/vfs/file.h"
#include "fs/vfs/inode.h"
#include "fs/vfs_fat_blockdev_ext.h"
#include "fs/vfs_fat_ext.h"
#include "errno.h"
#include "kalloc.h"
#include "proc/proc.h"

/* ------------------------------------------------------------------
 *  FAT32 on-disk constants
 * ------------------------------------------------------------------ */

#define FAT32_CLUSTER_FREE  0x00000000
#define FAT32_CLUSTER_BAD   0x0FFFFFF7
#define FAT32_CLUSTER_END   0x0FFFFFF8  // values >= this are end-of-chain

#define FAT_ATTR_READ_ONLY  0x01
#define FAT_ATTR_HIDDEN     0x02
#define FAT_ATTR_SYSTEM     0x04
#define FAT_ATTR_VOLUME_ID  0x08
#define FAT_ATTR_DIRECTORY  0x10
#define FAT_ATTR_ARCHIVE    0x20
#define FAT_ATTR_LFN        0x0F

#define FAT_ENTRY_DELETED   0xE5
#define FAT_ENTRY_END       0x00
#define FAT_END_MARK        0x0FFFFFFF
#define FAT_LFN_LAST        0x40
#define FAT_LFN_CHARS       13
#define FAT_MAX_LFN         255
#define FAT_MAX_LFN_ENTRIES ((FAT_MAX_LFN + FAT_LFN_CHARS - 1) / FAT_LFN_CHARS)

#define FAT_O_DIRECTORY_LINUX 0x10000
#define FAT_MS_RDONLY 1

/* FAT epoch: 1980-01-01 → Unix epoch offset in seconds */
#define FAT_EPOCH_OFFSET    315532800ULL

/* per-FAT-sector cache: BSIZE / 4 = 128 entries */
#define FAT_CACHE_ENTRIES   (BSIZE / 4)

/* ------------------------------------------------------------------
 *  On-disk structures (little-endian; both RV and LA are LE)
 * ------------------------------------------------------------------ */

struct __attribute__((packed)) fat32_bpb {
    uint8  jmp[3];
    char   oem[8];
    uint16 bytes_per_sector;
    uint8  sectors_per_cluster;
    uint16 reserved_sectors;
    uint8  num_fats;
    uint16 root_entries;
    uint16 total_sectors_16;
    uint8  media;
    uint16 sectors_per_fat_16;
    uint16 sectors_per_track;
    uint16 num_heads;
    uint32 hidden_sectors;
    uint32 total_sectors_32;
    /* FAT32 extended */
    uint32 sectors_per_fat;
    uint16 flags;
    uint16 version;
    uint32 root_cluster;
    uint16 fsinfo_sector;
    uint16 backup_boot_sector;
    uint8  reserved[12];
    uint8  drive_number;
    uint8  nt_flags;
    uint8  signature;
    uint32 serial_number;
    char   label[11];
    char   system_id[8];
};

struct __attribute__((packed)) fat32_dirent {
    char   name[8];
    char   ext[3];
    uint8  attr;
    uint8  reserved_nt;
    uint8  create_time_tenth;
    uint16 create_time;
    uint16 create_date;
    uint16 access_date;
    uint16 cluster_high;
    uint16 modify_time;
    uint16 modify_date;
    uint16 cluster_low;
    uint32 file_size;
};

struct __attribute__((packed)) fat32_lfnent {
    uint8  order;
    uint16 name1[5];
    uint8  attr;
    uint8  type;
    uint8  checksum;
    uint16 name2[6];
    uint16 first_cluster_low;
    uint16 name3[2];
};

struct __attribute__((packed)) mbr_partition {
    uint8  status;
    uint8  chs_start[3];
    uint8  type;
    uint8  chs_end[3];
    uint32 lba_start;
    uint32 sectors;
};

/* ------------------------------------------------------------------
 *  Runtime state structures
 * ------------------------------------------------------------------ */

struct fat_fs {
    struct vfs_fat_blockdev *bdev;
    int    own_bdev;            // 1 if we created bdev in mount
    uint32 bytes_per_sector;
    uint8  sectors_per_cluster;
    uint32 cluster_size;
    uint16 reserved_sectors;
    uint8  num_fats;
    uint32 sectors_per_fat;
    uint32 fat_start_sector;
    uint32 first_data_sector;
    uint32 root_cluster;
    uint32 total_clusters;
    uint32 free_clusters;
    int readonly;
    /* FAT sector cache */
    uint32 fat_cache_sector;
    uint32 fat_cache[FAT_CACHE_ENTRIES];
    struct sleeplock lock;
};

struct fat_file {
    uint32 start_cluster;
    uint32 current_cluster;     // cluster we last accessed
    uint32 current_cluster_pos; // file offset at start of current_cluster
    uint32 file_size;
    uint8  attr;
    struct fat_fs *fs;
};

/* inode-private data stored in i_info (must fit in 512 bytes) */
struct fat_inode_data {
    struct fat_fs *fs;
    uint32 start_cluster;
    uint32 file_size;
    uint8  attr;
};

struct fat_lookup_result {
    uint32 parent_cluster;
    uint32 entry_offset;
    uint32 lfn_start_offset;
    uint32 lfn_count;
    struct fat32_dirent entry;
    char name[FAT_MAX_LFN + 1];
};

static struct buf *fat_bread(struct fat_fs *fs, uint32 sector)
{
    return bread(fs->bdev->dev, fs->bdev->part_start + sector);
}

static struct buf *fat_bget(struct fat_fs *fs, uint32 sector)
{
    return bget(fs->bdev->dev, fs->bdev->part_start + sector);
}

/* ------------------------------------------------------------------
 *  FAT date/time helpers
 * ------------------------------------------------------------------ */

static int is_leap_year(int y)
{
    return (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
}

static int days_in_month(int m, int y)
{
    static const int days[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
    if (m == 2 && is_leap_year(y)) return 29;
    return days[m - 1];
}

static uint64 fat_time_to_unix(uint16 date, uint16 time, uint8 tenth)
{
    int year  = ((date >> 9) & 0x7F) + 1980;
    int month = (date >> 5) & 0x0F;
    int day   = date & 0x1F;
    int hour  = (time >> 11) & 0x1F;
    int min   = (time >> 5) & 0x3F;
    int sec   = (time & 0x1F) * 2 + (tenth >= 100 ? 1 : 0);

    if (date == 0 || month < 1 || month > 12 || day < 1 || day > days_in_month(month, year))
        return 0;

    uint64 days = 0;
    for (int y = 1970; y < year; y++)
        days += is_leap_year(y) ? 366 : 365;
    for (int m = 1; m < month; m++)
        days += days_in_month(m, year);
    days += day - 1;

    return days * 86400 + hour * 3600 + min * 60 + sec;
}

static void unix_to_fat_time(uint64 unix_secs, uint16 *date, uint16 *time, uint8 *tenth)
{
    uint64 secs = unix_secs;
    int year = 1970;
    while (1) {
        uint64 year_secs = (is_leap_year(year) ? 366 : 365) * 86400ULL;
        if (secs < year_secs) break;
        secs -= year_secs;
        year++;
    }
    int month = 1;
    while (1) {
        uint64 month_secs = days_in_month(month, year) * 86400ULL;
        if (secs < month_secs) break;
        secs -= month_secs;
        month++;
    }
    int day = (int)(secs / 86400) + 1;
    secs %= 86400;
    int hour = (int)(secs / 3600);
    secs %= 3600;
    int min  = (int)(secs / 60);
    int sec  = (int)(secs % 60);

    if (year < 1980) {
        year = 1980;
        month = 1;
        day = 1;
        hour = 0;
        min = 0;
        sec = 0;
    }

    *date = (uint16)(((year - 1980) << 9) | (month << 5) | day);
    *time = (uint16)((hour << 11) | (min << 5) | (sec / 2));
    *tenth = (uint8)((sec % 2) * 100);
}

/* ------------------------------------------------------------------
 *  Core FAT cluster operations
 * ------------------------------------------------------------------ */

static uint32 fat_cluster_to_sector(struct fat_fs *fs, uint32 cluster)
{
    return fs->first_data_sector + (cluster - 2) * fs->sectors_per_cluster;
}

static uint32 fat_get_next_cluster(struct fat_fs *fs, uint32 cluster)
{
    if (cluster < 2) return FAT32_CLUSTER_END;

    uint32 fat_offset = cluster * 4;
    uint32 fat_sector = fs->fat_start_sector + fat_offset / fs->bytes_per_sector;
    uint32 entry_index = (fat_offset / 4) % FAT_CACHE_ENTRIES;

    if (fat_sector != fs->fat_cache_sector) {
        struct buf *b = fat_bread(fs, fat_sector);
        if (!b) return FAT32_CLUSTER_BAD;
        memmove(fs->fat_cache, b->data, BSIZE);
        brelse(b);
        fs->fat_cache_sector = fat_sector;
    }

    return fs->fat_cache[entry_index] & 0x0FFFFFFF;
}

static int fat_set_next_cluster(struct fat_fs *fs, uint32 cluster, uint32 value)
{
    if (cluster < 2) return -1;

    uint32 fat_offset = cluster * 4;
    uint32 fat_sector_rel = fat_offset / fs->bytes_per_sector;
    uint32 fat_sector = fs->fat_start_sector + fat_sector_rel;
    uint32 entry_index = (fat_offset / 4) % FAT_CACHE_ENTRIES;

    if (fat_sector != fs->fat_cache_sector) {
        struct buf *b = fat_bread(fs, fat_sector);
        if (!b) return -1;
        memmove(fs->fat_cache, b->data, BSIZE);
        brelse(b);
        fs->fat_cache_sector = fat_sector;
    }

    fs->fat_cache[entry_index] = (fs->fat_cache[entry_index] & 0xF0000000) | (value & 0x0FFFFFFF);

    for (uint8 i = 0; i < fs->num_fats; i++) {
        uint32 sector = fs->fat_start_sector + i * fs->sectors_per_fat + fat_sector_rel;
        struct buf *b = fat_bget(fs, sector);
        if (!b) return -1;
        memmove(b->data, fs->fat_cache, BSIZE);
        bwrite(b);
        brelse(b);
    }
    return 0;
}

static uint32 fat_alloc_cluster(struct fat_fs *fs)
{
    /* Simple linear scan from cluster 2 */
    for (uint32 c = 2; c < fs->total_clusters + 2; c++) {
        uint32 val = fat_get_next_cluster(fs, c);
        if (val == FAT32_CLUSTER_FREE) {
            fat_set_next_cluster(fs, c, FAT_END_MARK);
            fs->free_clusters--;
            uint32 sec = fat_cluster_to_sector(fs, c);
            for (uint8 i = 0; i < fs->sectors_per_cluster; i++) {
                struct buf *b = fat_bget(fs, sec + i);
                if (!b) {
                    fat_set_next_cluster(fs, c, FAT32_CLUSTER_FREE);
                    fs->free_clusters++;
                    return 0;
                }
                memset(b->data, 0, BSIZE);
                bwrite(b);
                brelse(b);
            }
            return c;
        }
    }
    return 0;
}

static int fat_free_cluster_chain(struct fat_fs *fs, uint32 start)
{
    uint32 cluster = start;
    int safety = 0;

    while (cluster >= 2 && cluster < FAT32_CLUSTER_END && safety < 0x100000) {
        uint32 next = fat_get_next_cluster(fs, cluster);
        fat_set_next_cluster(fs, cluster, FAT32_CLUSTER_FREE);
        fs->free_clusters++;
        if (next >= FAT32_CLUSTER_END) break;
        cluster = next;
        safety++;
    }
    return 0;
}

/* ------------------------------------------------------------------
 *  Name formatting / comparison
 * ------------------------------------------------------------------ */

static int fat_format_name(const char *path, char name[8], char ext[3]);
static int fat_cmp_name(const char n1[8], const char e1[3],
                        const char n2[8], const char e2[3]);
static int fat_read_dir_entry(struct fat_fs *fs, uint32 dir_cluster,
                              uint32 offset, struct fat32_dirent *entry);

static int fat_name_char_ok(char c)
{
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c >= 'A' && c <= 'Z') return 1;
    if (c >= '0' && c <= '9') return 1;
    if (c == '_' || c == '-' || c == '!' || c == '#' || c == '$' ||
        c == '%' || c == '&' || c == '\'' || c == '(' || c == ')' ||
        c == '@' || c == '^' || c == '`' || c == '{' || c == '}' ||
        c == '~' || c == '+' || c == ',' || c == ';' || c == '=' ||
        c == '[' || c == ']' || c == ' ')
        return 1;
    return 0;
}

static char fat_upper_char(char c)
{
    if (c >= 'a' && c <= 'z') return c - 32;
    return c;
}

static int fat_stricmp(const char *a, const char *b)
{
    while (*a && *b) {
        if (fat_upper_char(*a) != fat_upper_char(*b))
            return fat_upper_char(*a) - fat_upper_char(*b);
        a++;
        b++;
    }
    return fat_upper_char(*a) - fat_upper_char(*b);
}

static int fat_name_is_83(const char *name)
{
    char n[8], e[3];
    return fat_format_name(name, n, e) == 0;
}

static uint8 fat_shortname_checksum(const char name[8], const char ext[3])
{
    uint8 sum = 0;
    for (int i = 0; i < 11; i++) {
        uint8 c = (i < 8) ? name[i] : ext[i - 8];
        sum = ((sum & 1) ? 0x80 : 0) + (sum >> 1) + c;
    }
    return sum;
}

static void fat_83_to_string(const struct fat32_dirent *entry, char *out, int outsz)
{
    int ni = 0;
    if (!out || outsz <= 0) return;
    for (int i = 0; i < 8 && entry->name[i] != ' ' && ni < outsz - 1; i++)
        out[ni++] = entry->name[i];
    if (entry->ext[0] != ' ' && ni < outsz - 1) {
        out[ni++] = '.';
        for (int i = 0; i < 3 && entry->ext[i] != ' ' && ni < outsz - 1; i++)
            out[ni++] = entry->ext[i];
    }
    out[ni] = '\0';
}

static void fat_append_name(char *dst, int dstsz, const char *src)
{
    int d = strlen(dst);
    int s = 0;
    while (src[s] && d < dstsz - 1)
        dst[d++] = src[s++];
    dst[d] = '\0';
}

static int fat_utf8_decode(const char **pp, uint16 *out)
{
    const unsigned char *p = (const unsigned char *)*pp;
    uint32 cp;

    if (p[0] == '\0') return 0;
    if (p[0] < 0x80) {
        cp = p[0];
        *pp += 1;
    } else if ((p[0] & 0xE0) == 0xC0 &&
               (p[1] & 0xC0) == 0x80) {
        cp = ((uint32)(p[0] & 0x1F) << 6) | (p[1] & 0x3F);
        if (cp < 0x80) return -EINVAL;
        *pp += 2;
    } else if ((p[0] & 0xF0) == 0xE0 &&
               (p[1] & 0xC0) == 0x80 &&
               (p[2] & 0xC0) == 0x80) {
        cp = ((uint32)(p[0] & 0x0F) << 12) |
             ((uint32)(p[1] & 0x3F) << 6) |
             (p[2] & 0x3F);
        if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF)) return -EINVAL;
        *pp += 3;
    } else {
        /*
         * FAT LFN stores UTF-16. This backend deliberately rejects 4-byte
         * UTF-8 for now because surrogate pairs are not implemented.
         */
        return -EINVAL;
    }

    *out = (uint16)cp;
    return 1;
}

static int fat_utf8_code_units(const char *s)
{
    int units = 0;
    const char *p = s;

    while (*p) {
        uint16 ch = 0xFFFF;
        int r = fat_utf8_decode(&p, &ch);
        if (r <= 0) return r < 0 ? r : units;
        units++;
        (void)ch;
    }
    return units;
}

static int fat_utf8_nth_unit(const char *s, int n, uint16 *out)
{
    const char *p = s;

    while (*p) {
        uint16 ch = 0xFFFF;
        int r = fat_utf8_decode(&p, &ch);
        if (r <= 0) return r < 0 ? r : -EINVAL;
        if (n-- == 0) {
            *out = ch;
            return 0;
        }
    }
    return -EINVAL;
}

static int fat_lfn_store_char(char *lfn, int *len, uint16 ch)
{
    if (ch == 0x0000 || ch == 0xFFFF) return 0;
    if (ch < 0x80) {
        if (*len + 1 > FAT_MAX_LFN) return -ENAMETOOLONG;
        lfn[(*len)++] = (char)ch;
    } else if (ch < 0x800) {
        if (*len + 2 > FAT_MAX_LFN) return -ENAMETOOLONG;
        lfn[(*len)++] = (char)(0xC0 | (ch >> 6));
        lfn[(*len)++] = (char)(0x80 | (ch & 0x3F));
    } else {
        if (*len + 3 > FAT_MAX_LFN) return -ENAMETOOLONG;
        lfn[(*len)++] = (char)(0xE0 | (ch >> 12));
        lfn[(*len)++] = (char)(0x80 | ((ch >> 6) & 0x3F));
        lfn[(*len)++] = (char)(0x80 | (ch & 0x3F));
    }
    lfn[*len] = '\0';
    return 0;
}

static int fat_lfn_append_part(char *lfn, int *len, const struct fat32_lfnent *le)
{
    for (int i = 0; i < 5; i++)
        if (fat_lfn_store_char(lfn, len, le->name1[i]) < 0) return -ENAMETOOLONG;
    for (int i = 0; i < 6; i++)
        if (fat_lfn_store_char(lfn, len, le->name2[i]) < 0) return -ENAMETOOLONG;
    for (int i = 0; i < 2; i++)
        if (fat_lfn_store_char(lfn, len, le->name3[i]) < 0) return -ENAMETOOLONG;
    return 0;
}

static void fat_lfn_part_to_string(const struct fat32_lfnent *le, char *out)
{
    int len = 0;
    out[0] = '\0';
    (void)fat_lfn_append_part(out, &len, le);
}

static void fat_lfn_set_char(struct fat32_lfnent *le, int idx, uint16 ch)
{
    if (idx < 5)
        le->name1[idx] = ch;
    else if (idx < 11)
        le->name2[idx - 5] = ch;
    else
        le->name3[idx - 11] = ch;
}

static void fat_build_lfn_entry(struct fat32_lfnent *le, const char *name,
                                int part, int total, uint8 checksum)
{
    memset(le, 0, sizeof(*le));
    le->order = (uint8)(part + 1);
    if (part == total - 1) le->order |= FAT_LFN_LAST;
    le->attr = FAT_ATTR_LFN;
    le->type = 0;
    le->checksum = checksum;
    le->first_cluster_low = 0;

    int len = fat_utf8_code_units(name);
    int start = part * FAT_LFN_CHARS;
    for (int i = 0; i < FAT_LFN_CHARS; i++) {
        int pos = start + i;
        uint16 ch = 0xFFFF;
        if (pos < len) {
            if (fat_utf8_nth_unit(name, pos, &ch) < 0)
                ch = '_';
        } else if (pos == len) {
            ch = 0x0000;
        } else {
            ch = 0xFFFF;
        }
        fat_lfn_set_char(le, i, ch);
    }
}

static int fat_generate_short_name(struct fat_fs *fs, uint32 dir_cluster, const char *long_name,
                                   char name[8], char ext[3])
{
    const char *last = long_name;
    for (const char *p = long_name; *p; p++)
        if (*p == '/') last = p + 1;
    if (*last == '\0' || !strcmp(last, ".") || !strcmp(last, ".."))
        return -EINVAL;

    memset(name, ' ', 8);
    memset(ext, ' ', 3);

    const char *dot = NULL;
    for (const char *p = last; *p; p++)
        if (*p == '.') dot = p;

    const char *base_end = dot ? dot : last + strlen(last);
    char clean_base[8];
    int clean_len = 0;
    for (const char *p = last; p < base_end && clean_len < 6; p++) {
        char c = fat_upper_char(*p);
        if (c == ' ' || c == '.') continue;
        clean_base[clean_len++] = fat_name_char_ok(c) ? c : '_';
    }
    if (clean_len == 0) clean_base[clean_len++] = '_';

    int ext_i = 0;
    if (dot && dot[1]) {
        for (const char *p = dot + 1; *p && ext_i < 3; p++) {
            char c = fat_upper_char(*p);
            if (c == ' ' || c == '.') continue;
            ext[ext_i++] = fat_name_char_ok(c) ? c : '_';
        }
    }

    for (int n = 1; n < 100000; n++) {
        char candidate[8];
        memset(candidate, ' ', 8);
        int num = n;
        int digits = 1;
        for (int tmp = n; tmp >= 10; tmp /= 10) digits++;
        if (digits > 5) return -ENOSPC;
        int prefix_len = 8 - digits - 1;
        if (prefix_len > clean_len) prefix_len = clean_len;
        if (prefix_len < 1) prefix_len = 1;
        memmove(candidate, clean_base, prefix_len);
        int pos = prefix_len;
        candidate[pos++] = '~';
        for (int d = digits - 1; d >= 0; d--) {
            candidate[pos + d] = '0' + (num % 10);
            num /= 10;
        }
        struct fat32_dirent e;
        uint32 off = 0;
        int exists = 0;
        while (fat_read_dir_entry(fs, dir_cluster, off, &e) == 0) {
            if ((uint8)e.name[0] == FAT_ENTRY_END) break;
            if ((uint8)e.name[0] != FAT_ENTRY_DELETED && e.attr != FAT_ATTR_LFN &&
                !fat_cmp_name(e.name, e.ext, candidate, ext)) {
                exists = 1;
                break;
            }
            off += sizeof(struct fat32_dirent);
        }
        if (!exists) {
            memmove(name, candidate, 8);
            return 0;
        }
    }
    return -ENOSPC;
}

static int fat_format_name(const char *path, char name[8], char ext[3])
{
    /* extract the last path component */
    const char *last = path;
    for (const char *p = path; *p; p++) {
        if (*p == '/') last = p + 1;
    }

    int i;
    const char *dot = NULL;
    const char *second_dot = NULL;
    for (const char *p = last; *p; p++) {
        if (*p == '.') {
            if (!dot)
                dot = p;
            else
                second_dot = p;
        }
    }
    if (!last || *last == '\0' || !strcmp(last, ".") || !strcmp(last, ".."))
        return -1;
    if (second_dot)
        return -1;
    const char *base = last;
    int base_len = dot ? (int)(dot - last) : strlen(last);
    int ext_len = dot ? strlen(dot + 1) : 0;
    if (last[0] == '.' && dot == last && dot[1] != '\0') {
        base = last + 1;
        base_len = strlen(base);
        ext_len = 0;
        dot = NULL;
    }
    if (base_len <= 0 || base_len > 8 || ext_len > 3)
        return -1;

    memset(name, ' ', 8);
    memset(ext, ' ', 3);

    /* name part */
    for (i = 0; i < 8; i++) {
        char c = 0;
        if (dot) {
            if (base + i < dot) c = base[i];
        } else {
            if (base[i]) c = base[i];
        }
        if (c >= 'a' && c <= 'z') c -= 32;
        if (c == 0)
            break;
        else if (fat_name_char_ok(c))
            name[i] = c;
        else
            return -1;
    }

    /* extension part */
    for (i = 0; i < 3; i++) {
        char c = 0;
        if (dot && dot[1 + i]) c = dot[1 + i];
        if (c >= 'a' && c <= 'z') c -= 32;
        if (c == 0)
            break;
        else if (fat_name_char_ok(c))
            ext[i] = c;
        else
            return -1;
    }
    return 0;
}

static int fat_cmp_name(const char n1[8], const char e1[3],
                        const char n2[8], const char e2[3])
{
    return memcmp(n1, n2, 8) || memcmp(e1, e2, 3);
}

static int __attribute__((unused)) fat_dirent_is_free(const struct fat32_dirent *e)
{
    return (uint8)e->name[0] == FAT_ENTRY_END || (uint8)e->name[0] == FAT_ENTRY_DELETED;
}

/* ------------------------------------------------------------------
 *  Directory entry read/write
 * ------------------------------------------------------------------ */

static uint32 fat_walk_cluster_chain(struct fat_fs *fs, uint32 start, uint32 offset)
{
    if (start < 2) return FAT32_CLUSTER_BAD;
    uint32 cluster = start;
    uint32 bytes_per_cluster = fs->cluster_size;
    uint32 steps = 0;

    while (offset >= bytes_per_cluster) {
        offset -= bytes_per_cluster;
        uint32 next = fat_get_next_cluster(fs, cluster);
        if (next >= FAT32_CLUSTER_END) return FAT32_CLUSTER_BAD;
        if (++steps > fs->total_clusters) return FAT32_CLUSTER_BAD;
        cluster = next;
    }
    return cluster;
}

static int fat_read_dir_entry(struct fat_fs *fs, uint32 dir_cluster,
                              uint32 offset, struct fat32_dirent *entry)
{
    uint32 cl = fat_walk_cluster_chain(fs, dir_cluster, offset);
    if (cl >= FAT32_CLUSTER_END) return -1;

    uint32 sec = fat_cluster_to_sector(fs, cl) + (offset % fs->cluster_size) / BSIZE;
    uint32 off = (offset % fs->cluster_size) % BSIZE;

    struct buf *b = fat_bread(fs, sec);
    if (!b) return -1;
    memmove(entry, b->data + off, sizeof(struct fat32_dirent));
    brelse(b);
    return 0;
}

static int fat_write_dir_entry(struct fat_fs *fs, uint32 dir_cluster,
                               uint32 offset, const struct fat32_dirent *entry)
{
    uint32 cl = fat_walk_cluster_chain(fs, dir_cluster, offset);
    if (cl >= FAT32_CLUSTER_END) return -1;

    uint32 sec = fat_cluster_to_sector(fs, cl) + (offset % fs->cluster_size) / BSIZE;
    uint32 off = (offset % fs->cluster_size) % BSIZE;

    struct buf *b = fat_bread(fs, sec);
    if (!b) return -1;
    memmove(b->data + off, entry, sizeof(struct fat32_dirent));
    bwrite(b);
    brelse(b);
    return 0;
}

static int fat_extend_dir(struct fat_fs *fs, uint32 dir_cluster)
{
    uint32 new_cluster = fat_alloc_cluster(fs);
    if (!new_cluster) return -ENOSPC;

    uint32 last = dir_cluster;
    while (1) {
        uint32 n = fat_get_next_cluster(fs, last);
        if (n >= FAT32_CLUSTER_END) break;
        last = n;
    }
    if (fat_set_next_cluster(fs, last, new_cluster) < 0) {
        fat_free_cluster_chain(fs, new_cluster);
        return -EIO;
    }
    return 0;
}

static int fat_alloc_dir_entries(struct fat_fs *fs, uint32 dir_cluster,
                                 int count, uint32 *start_offset)
{
    uint32 offset = 0;
    int run = 0;
    uint32 run_start = 0;

    if (!start_offset || count <= 0) return -EINVAL;

    for (;;) {
        struct fat32_dirent e;
        int r = fat_read_dir_entry(fs, dir_cluster, offset, &e);
        if (r < 0) {
            r = fat_extend_dir(fs, dir_cluster);
            if (r < 0) return r;
            continue;
        }

        if ((uint8)e.name[0] == FAT_ENTRY_END || (uint8)e.name[0] == FAT_ENTRY_DELETED) {
            if (run == 0) run_start = offset;
            run++;
            if (run >= count) {
                *start_offset = run_start;
                return 0;
            }
        } else {
            run = 0;
        }
        offset += sizeof(struct fat32_dirent);
    }
}

static int fat_create_dir_entries(struct fat_fs *fs, uint32 dir_cluster,
                                  const char *display_name,
                                  struct fat32_dirent *entry,
                                  uint32 *entry_offset)
{
    int need_lfn = !fat_name_is_83(display_name);
    int lfn_count = 0;
    uint32 start_offset;

    if (need_lfn) {
        int len = fat_utf8_code_units(display_name);
        if (len < 0) return len;
        if (len <= 0 || len > FAT_MAX_LFN) return -ENAMETOOLONG;
        lfn_count = (len + FAT_LFN_CHARS - 1) / FAT_LFN_CHARS;
        int r = fat_generate_short_name(fs, dir_cluster, display_name, entry->name, entry->ext);
        if (r < 0) return r;
    }

    int r = fat_alloc_dir_entries(fs, dir_cluster, lfn_count + 1, &start_offset);
    if (r < 0) return r;

    if (need_lfn) {
        uint8 checksum = fat_shortname_checksum(entry->name, entry->ext);
        for (int slot = 0; slot < lfn_count; slot++) {
            int part = lfn_count - 1 - slot;
            struct fat32_lfnent le;
            fat_build_lfn_entry(&le, display_name, part, lfn_count, checksum);
            if (fat_write_dir_entry(fs, dir_cluster,
                                    start_offset + slot * sizeof(struct fat32_dirent),
                                    (const struct fat32_dirent *)&le) < 0) {
                return -EIO;
            }
        }
    }

    *entry_offset = start_offset + lfn_count * sizeof(struct fat32_dirent);
    if (fat_write_dir_entry(fs, dir_cluster, *entry_offset, entry) < 0)
        return -EIO;
    return 0;
}

static int fat_find_entry_ex(struct fat_fs *fs, const char *path,
                             struct fat_lookup_result *res)
{
    char component[256];
    const char *p = path;
    uint32 dir_cluster = fs->root_cluster;

    if (!fs || !path || !res) return -EINVAL;
    memset(res, 0, sizeof(*res));

    if (*p == '/') p++;
    if (*p == '\0') {
        /* root directory — return a synthetic entry */
        res->entry.attr = FAT_ATTR_DIRECTORY;
        res->entry.cluster_low  = (uint16)(dir_cluster & 0xFFFF);
        res->entry.cluster_high = (uint16)((dir_cluster >> 16) & 0xFFFF);
        res->parent_cluster = dir_cluster;
        res->entry_offset = 0;
        res->lfn_start_offset = 0;
        strcpy(res->name, "/");
        return 0;
    }

    while (*p) {
        /* extract next path component */
        int ci = 0;
        while (*p && *p != '/' && ci < 255)
            component[ci++] = *p++;
        component[ci] = '\0';
        if (*p == '/') p++;

        /* format to 8.3 for comparison */
        char tname[8], text[3];
        int has_83 = (fat_format_name(component, tname, text) == 0);

        /* search the current directory */
        uint32 offset = 0;
        int found_entry = 0;
        char lfn_parts[FAT_MAX_LFN_ENTRIES][FAT_LFN_CHARS + 1];
        int lfn_total = 0;
        uint8 lfn_checksum = 0;
        uint32 lfn_start = 0;

        for (;;) {
            struct fat32_dirent entry;
            if (fat_read_dir_entry(fs, dir_cluster, offset, &entry) < 0)
                return -EIO;

            if ((uint8)entry.name[0] == FAT_ENTRY_END)
                break;  // end of directory

            if ((uint8)entry.name[0] == FAT_ENTRY_DELETED) {
                lfn_total = 0;
                offset += sizeof(struct fat32_dirent);
                continue;
            }

            if (entry.attr == FAT_ATTR_LFN) {
                const struct fat32_lfnent *le = (const struct fat32_lfnent *)&entry;
                int ord = le->order & 0x1F;
                if ((le->order & FAT_LFN_LAST) || lfn_total == 0) {
                    lfn_total = ord;
                    if (lfn_total > FAT_MAX_LFN_ENTRIES) lfn_total = 0;
                    lfn_checksum = le->checksum;
                    lfn_start = offset;
                    memset(lfn_parts, 0, sizeof(lfn_parts));
                }
                if (lfn_total > 0 && ord >= 1 && ord <= lfn_total && le->checksum == lfn_checksum) {
                    fat_lfn_part_to_string(le, lfn_parts[ord - 1]);
                } else {
                    lfn_total = 0;
                }
                offset += sizeof(struct fat32_dirent);
                continue;
            }

            char disk_name[FAT_MAX_LFN + 1];
            disk_name[0] = '\0';
            if (lfn_total > 0 &&
                fat_shortname_checksum(entry.name, entry.ext) == lfn_checksum) {
                for (int i = 0; i < lfn_total; i++)
                    fat_append_name(disk_name, sizeof(disk_name), lfn_parts[i]);
            }
            if (disk_name[0] == '\0')
                fat_83_to_string(&entry, disk_name, sizeof(disk_name));

            int match = 0;
            if (disk_name[0] && fat_stricmp(disk_name, component) == 0)
                match = 1;
            if (!match && has_83 && !fat_cmp_name(entry.name, entry.ext, tname, text))
                match = 1;

            if (match) {
                if (*p == '\0') {
                    /* this is the final component */
                    memmove(&res->entry, &entry, sizeof(entry));
                    res->parent_cluster = dir_cluster;
                    res->entry_offset = offset;
                    res->lfn_start_offset = (lfn_total > 0) ? lfn_start : offset;
                    res->lfn_count = lfn_total;
                    strncpy(res->name, disk_name, sizeof(res->name) - 1);
                    res->name[sizeof(res->name) - 1] = '\0';
                    return 0;
                }

                /* must be a directory to recurse into */
                if (!(entry.attr & FAT_ATTR_DIRECTORY))
                    return -ENOTDIR;

                dir_cluster = ((uint32)entry.cluster_high << 16) | entry.cluster_low;
                found_entry = 1;
                break;
            }
            lfn_total = 0;
            offset += sizeof(struct fat32_dirent);
        }
        if (!found_entry && *p == '\0') return -ENOENT;  // not found
        if (!found_entry) return -ENOENT;  // intermediate component not found
    }

    return -ENOENT;
}

static int fat_find_entry(struct fat_fs *fs, const char *path,
                          uint32 *parent_cluster, uint32 *entry_offset,
                          struct fat32_dirent *found)
{
    struct fat_lookup_result res;
    int r = fat_find_entry_ex(fs, path, &res);
    if (r < 0) return r;
    if (parent_cluster) *parent_cluster = res.parent_cluster;
    if (entry_offset) *entry_offset = res.entry_offset;
    if (found) memmove(found, &res.entry, sizeof(res.entry));
    return 0;
}

static int fat_alloc_dir_entry(struct fat_fs *fs, uint32 dir_cluster,
                               const struct fat32_dirent *entry, uint32 *entry_offset)
{
    uint32 offset;
    int r = fat_alloc_dir_entries(fs, dir_cluster, 1, &offset);
    if (r < 0) return r;
    if (fat_write_dir_entry(fs, dir_cluster, offset, entry) < 0)
        return -EIO;
    *entry_offset = offset;
    return 0;
}

/* ------------------------------------------------------------------
 *  filesystem_op: mount / umount / statfs / flush
 * ------------------------------------------------------------------ */

static int fat_validate_bpb(struct fat32_bpb *bpb, const uint8 *sector)
{
    if (bpb->bytes_per_sector != 512) {
        printf("fat_mount: unsupported sector size %d\n", bpb->bytes_per_sector);
        return -1;
    }
    if (bpb->sectors_per_cluster == 0 || bpb->num_fats == 0 ||
        bpb->sectors_per_fat == 0 || bpb->root_cluster < 2) {
        printf("fat_mount: invalid FAT32 BPB\n");
        return -1;
    }
    if ((bpb->signature != 0x28 && bpb->signature != 0x29) ||
        sector[510] != 0x55 || sector[511] != 0xAA) {
        printf("fat_mount: bad signature 0x%x\n", bpb->signature);
        return -1;
    }
    return 0;
}

/*
 * fat_try_mbr — scan the MBR at sector 0 for a FAT32 partition.
 * Returns the partition start LBA, or 0 if no FAT32 partition found.
 */
static uint32 fat_try_mbr(const uint8 *sector)
{
    if (sector[510] != 0x55 || sector[511] != 0xAA)
        return 0;

    /* check if sector 0 looks like a BPB (superfloppy format, no MBR) */
    if (sector[0] == 0xEB || sector[0] == 0xE9)  /* x86 jmp */
        return 0;

    struct mbr_partition *part = (struct mbr_partition *)(sector + 446);
    for (int i = 0; i < 4; i++, part++) {
        /* FAT32 partition types: 0x0B (CHS), 0x0C (LBA) */
        if (part->type == 0x0B || part->type == 0x0C) {
            printf("fat_mount: found FAT32 partition at LBA %u, %u sectors\n",
                   part->lba_start, part->sectors);
            return part->lba_start;
        }
    }
    return 0;
}

static int fat_mount(struct filesystem *fs, unsigned long rwflag, void *data)
{
    uint8 boot_sector[BSIZE];
    struct fat32_bpb *bpb;
    struct vfs_fat_blockdev *bdev;
    struct fat_fs *fat_fs;
    int own_bdev = 0;
    uint32 part_start = 0;

    if (!fs) return -1;

    if (!fs->fs_dev) {
        bdev = vfs_fat_blockdev_create(fs->dev, 0);
        if (!bdev) return -1;
        fs->fs_dev = bdev;
        own_bdev = 1;
    }
    bdev = (struct vfs_fat_blockdev *)fs->fs_dev;

    /* read sector 0; may be MBR or BPB */
    if (fat_block_read(bdev, boot_sector, 0, 1) < 0) {
        if (own_bdev) { vfs_fat_blockdev_destroy(bdev); fs->fs_dev = NULL; }
        return -1;
    }

    /* try MBR first; if it found a partition, re-read BPB from that offset */
    part_start = fat_try_mbr(boot_sector);
    if (part_start > 0) {
        if (fat_block_read(bdev, boot_sector, part_start, 1) < 0) {
            if (own_bdev) { vfs_fat_blockdev_destroy(bdev); fs->fs_dev = NULL; }
            return -1;
        }
        /* update bdev with the partition offset so subsequent sector
         * numbers are relative to the partition start */
        bdev->part_start = part_start;
    }

    bpb = (struct fat32_bpb *)boot_sector;
    if (fat_validate_bpb(bpb, boot_sector) < 0) {
        if (own_bdev) { vfs_fat_blockdev_destroy(bdev); fs->fs_dev = NULL; }
        return -1;
    }

    /* allocate per-fs state */
    fat_fs = kmalloc(sizeof(struct fat_fs));
    if (!fat_fs) {
        if (own_bdev) { vfs_fat_blockdev_destroy(bdev); fs->fs_dev = NULL; }
        return -1;
    }
    memset(fat_fs, 0, sizeof(*fat_fs));

    fat_fs->bdev = bdev;
    fat_fs->own_bdev = own_bdev;
    fat_fs->bytes_per_sector   = bpb->bytes_per_sector;
    fat_fs->sectors_per_cluster = bpb->sectors_per_cluster;
    fat_fs->cluster_size        = bpb->bytes_per_sector * bpb->sectors_per_cluster;
    fat_fs->reserved_sectors    = bpb->reserved_sectors;
    fat_fs->num_fats            = bpb->num_fats;
    fat_fs->sectors_per_fat     = bpb->sectors_per_fat;
    fat_fs->fat_start_sector    = bpb->reserved_sectors;
    fat_fs->root_cluster        = bpb->root_cluster;
    fat_fs->first_data_sector   = bpb->reserved_sectors + bpb->num_fats * bpb->sectors_per_fat;
    fat_fs->readonly            = (rwflag & FAT_MS_RDONLY) ? 1 : 0;

    /* compute total clusters */
    uint32 data_sectors;
    if (bpb->total_sectors_16 != 0)
        data_sectors = bpb->total_sectors_16;
    else
        data_sectors = bpb->total_sectors_32;

    if (data_sectors <= fat_fs->first_data_sector) {
        if (own_bdev) {
            vfs_fat_blockdev_destroy(bdev);
            fs->fs_dev = NULL;
        }
        kfree(fat_fs);
        return -1;
    }
    uint32 data_region_sectors = data_sectors - fat_fs->first_data_sector;
    fat_fs->total_clusters = data_region_sectors / bpb->sectors_per_cluster;

    /* must invalidate cache BEFORE first fat_get_next_cluster() call */
    fat_fs->fat_cache_sector = 0xFFFFFFFF;

    /* count free clusters during mount */
    fat_fs->free_clusters = 0;
    for (uint32 c = 2; c < fat_fs->total_clusters + 2; c++) {
        if (fat_get_next_cluster(fat_fs, c) == FAT32_CLUSTER_FREE)
            fat_fs->free_clusters++;
    }

    initsleeplock(&fat_fs->lock, "fat_fs_lock");

    fs->fs_data = fat_fs;

    printf("fat_mount: %u clusters, %u free, cluster_size=%u, root_cluster=%u\n",
           fat_fs->total_clusters, fat_fs->free_clusters, fat_fs->cluster_size, fat_fs->root_cluster);
    return 0;
}

static int fat_umount(struct filesystem *fs)
{
    struct fat_fs *fat_fs;
    if (!fs || !fs->fs_data) return 0;
    fat_fs = (struct fat_fs *)fs->fs_data;

    /* flush FAT cache if dirty */
    if (fat_fs->fat_cache_sector != 0xFFFFFFFF) {
        struct buf *b = fat_bget(fat_fs, fat_fs->fat_cache_sector);
        if (b) {
            memmove(b->data, fat_fs->fat_cache, BSIZE);
            bwrite(b);
            brelse(b);
        }
    }

    if (fat_fs->own_bdev && fs->fs_dev) {
        vfs_fat_blockdev_destroy((struct vfs_fat_blockdev *)fs->fs_dev);
        fs->fs_dev = NULL;
    }

    kfree(fat_fs);
    fs->fs_data = NULL;
    return 0;
}

static int fat_statfs(struct filesystem *fs, struct statfs *buf)
{
    struct fat_fs *fat_fs;
    if (!fs || !fs->fs_data || !buf) return -1;
    fat_fs = (struct fat_fs *)fs->fs_data;

    memset(buf, 0, sizeof(*buf));
    buf->f_bsize  = fat_fs->cluster_size;
    buf->f_blocks = fat_fs->total_clusters;
    buf->f_bfree  = fat_fs->free_clusters;
    buf->f_bavail = fat_fs->free_clusters;
    buf->f_type   = 0x4d44;  // "MSDOS" backwards — FAT32 magic
    buf->f_namelen = 12;     // 8.3

    return 0;
}

static int fat_flush(struct filesystem *fs)
{
    struct fat_fs *fat_fs;
    if (!fs || !fs->fs_data) return -1;
    fat_fs = (struct fat_fs *)fs->fs_data;

    if (fat_fs->fat_cache_sector != 0xFFFFFFFF) {
        struct buf *b = fat_bget(fat_fs, fat_fs->fat_cache_sector);
        if (b) {
            memmove(b->data, fat_fs->fat_cache, BSIZE);
            bwrite(b);
            brelse(b);
        }
    }
    return 0;
}

/* ------------------------------------------------------------------
 *  filesystem_op: open / close
 * ------------------------------------------------------------------ */

static int fat_open(struct filesystem *fs, struct file *f)
{
    struct fat_fs *fat_fs;
    struct fat_file *ff;
    struct fat32_dirent entry;
    uint32 parent_cluster, entry_offset;

    if (!fs || !fs->fs_data || !f) return -EINVAL;
    fat_fs = (struct fat_fs *)fs->fs_data;
    if (fat_fs->readonly &&
        ((f->f_flags & (O_WRONLY | O_RDWR | O_CREAT | O_TRUNC)) != 0))
        return -EROFS;

    acquiresleep(&fat_fs->lock);

    int found = fat_find_entry(fat_fs, f->vnode.path, &parent_cluster, &entry_offset, &entry);

    if (found < 0) {
        /* file not found — try to create if O_CREAT */
        if (!(f->f_flags & O_CREAT)) {
            releasesleep(&fat_fs->lock);
            return found;
        }

        /* find parent directory */
        char parent_path[MAXPATH];
        strncpy(parent_path, f->vnode.path, MAXPATH - 1);
        parent_path[MAXPATH - 1] = '\0';
        char *last_slash = NULL;
        for (char *p = parent_path; *p; p++)
            if (*p == '/') last_slash = p;
        if (!last_slash) {
            releasesleep(&fat_fs->lock);
            return -EINVAL;
        }
        *last_slash = '\0';
        const char *child_name = last_slash + 1;
        if (*child_name == '\0') {
            releasesleep(&fat_fs->lock);
            return -EINVAL;
        }

        uint32 parent_dir;
        struct fat32_dirent dummy;
        uint32 dummy_offset;
        if (strcmp(parent_path, "") == 0 || strcmp(parent_path, "/") == 0) {
            parent_dir = fat_fs->root_cluster;
        } else {
            int pr = fat_find_entry(fat_fs, parent_path, &parent_dir, &dummy_offset, &dummy);
            if (pr < 0) {
                releasesleep(&fat_fs->lock);
                return pr;
            }
            if (!(dummy.attr & FAT_ATTR_DIRECTORY)) {
                releasesleep(&fat_fs->lock);
                return -ENOTDIR;
            }
            parent_dir = ((uint32)dummy.cluster_high << 16) | dummy.cluster_low;
        }

        /* create directory entry */
        memset(&entry, 0, sizeof(entry));
        int use_lfn = !fat_name_is_83(child_name);
        if (!use_lfn && fat_format_name(child_name, entry.name, entry.ext) < 0) {
            releasesleep(&fat_fs->lock);
            return -EINVAL;
        }
        entry.attr = FAT_ATTR_ARCHIVE;
        entry.file_size = 0;
        entry.cluster_low  = 0;
        entry.cluster_high = 0;

        /* set timestamps */
        uint64 now = TIME2NS(rdtime()) / 1000000000ULL;
        uint16 date, time;
        uint8 tenth;
        unix_to_fat_time(now, &date, &time, &tenth);
        entry.create_date = date;
        entry.create_time = time;
        entry.create_time_tenth = tenth;
        entry.modify_date = date;
        entry.modify_time = time;

        int cr = use_lfn ? fat_create_dir_entries(fat_fs, parent_dir, child_name, &entry,
                                                  &entry_offset)
                         : fat_alloc_dir_entry(fat_fs, parent_dir, &entry, &entry_offset);
        if (cr < 0) {
            releasesleep(&fat_fs->lock);
            return cr;
        }
        parent_cluster = parent_dir;
    }

    if ((f->f_flags & (O_DIRECTORY | FAT_O_DIRECTORY_LINUX)) &&
        !(entry.attr & FAT_ATTR_DIRECTORY)) {
        releasesleep(&fat_fs->lock);
        return -ENOTDIR;
    }
    if ((entry.attr & FAT_ATTR_DIRECTORY) && (f->writable || (f->f_flags & O_TRUNC))) {
        releasesleep(&fat_fs->lock);
        return -EISDIR;
    }

    /* allocate per-file state */
    ff = kmalloc(sizeof(struct fat_file));
    if (!ff) {
        releasesleep(&fat_fs->lock);
        return -ENOMEM;
    }
    memset(ff, 0, sizeof(*ff));

    ff->fs = fat_fs;
    ff->attr = entry.attr;
    ff->start_cluster = ((uint32)entry.cluster_high << 16) | entry.cluster_low;
    ff->current_cluster = ff->start_cluster;
    ff->current_cluster_pos = 0;
    ff->file_size = entry.file_size;

    f->vnode.data = ff;
    f->f_pos = 0;

    /* handle O_TRUNC */
    if ((f->f_flags & O_TRUNC) && !(ff->attr & FAT_ATTR_DIRECTORY)) {
        fat_free_cluster_chain(fat_fs, ff->start_cluster);
        ff->start_cluster = 0;
        ff->current_cluster = ff->start_cluster;
        ff->file_size = 0;
        {
            uint64 now = TIME2NS(rdtime()) / 1000000000ULL;
            uint16 date, time;
            uint8 tenth;
            unix_to_fat_time(now, &date, &time, &tenth);
            entry.file_size = 0;
            entry.modify_date = date;
            entry.modify_time = time;
            entry.cluster_low  = (uint16)(ff->start_cluster & 0xFFFF);
            entry.cluster_high = (uint16)((ff->start_cluster >> 16) & 0xFFFF);
            fat_write_dir_entry(fat_fs, parent_cluster, entry_offset, &entry);
        }
    }

    releasesleep(&fat_fs->lock);
    return 0;
}

static void fat_close(struct filesystem *fs, struct file *f)
{
    if (f && f->vnode.data) {
        kfree(f->vnode.data);
        f->vnode.data = NULL;
    }
}

/* ------------------------------------------------------------------
 *  filesystem_op: read / write
 * ------------------------------------------------------------------ */

/* ------------------------------------------------------------------
 *  Common cluster-chain read helper.
 *  Used by both the file-descriptor path (fat_read) and the inode
 *  path (fat_i_read) to avoid duplicating the walk logic.
 * ------------------------------------------------------------------ */

struct fat_read_state {
    uint32 cluster;
    uint32 cluster_start;
    uint64 pos;
};

static int fat_do_read(struct fat_fs *fat_fs, uint32 start_cluster, uint32 file_size,
                       int user_dst, uint64 dst, uint64 off, int n,
                       struct fat_read_state *state)
{
    int total = 0, remaining = n;
    uint64 pos = off;
    uint32 cluster, cluster_start;

    if (off >= (uint64)file_size) return 0;
    if (off + remaining > (uint64)file_size)
        remaining = file_size - off;

    /* use caller-supplied tracking state if valid, otherwise walk from start */
    if (state && state->cluster >= 2 && pos >= state->cluster_start &&
        pos < state->cluster_start + fat_fs->cluster_size) {
        cluster = state->cluster;
        cluster_start = state->cluster_start;
    } else {
        cluster = start_cluster;
        cluster_start = 0;
        if (cluster >= 2) {
            uint32 target = pos / fat_fs->cluster_size;
            for (uint32 i = 0; i < target && cluster >= 2 && cluster < FAT32_CLUSTER_END; i++) {
                cluster = fat_get_next_cluster(fat_fs, cluster);
                cluster_start += fat_fs->cluster_size;
            }
        }
    }

    while (remaining > 0) {
        /* advance cluster chain */
        while (pos >= cluster_start + fat_fs->cluster_size) {
            uint32 next = fat_get_next_cluster(fat_fs, cluster);
            if (next >= FAT32_CLUSTER_END) goto zero_fill;
            cluster = next;
            cluster_start += fat_fs->cluster_size;
        }

        if (cluster < 2 || cluster >= FAT32_CLUSTER_END) goto zero_fill;

        {
        uint32 sec = fat_cluster_to_sector(fat_fs, cluster);
        uint32 cluster_off = pos - cluster_start;
        sec += cluster_off / BSIZE;
        uint32 byte_off = cluster_off % BSIZE;

        struct buf *b = fat_bread(fat_fs, sec);
        if (!b) break;

        int chunk = remaining;
        if (chunk > (int)(BSIZE - byte_off))
            chunk = BSIZE - byte_off;
        if (chunk > (int)(file_size - pos))
            chunk = file_size - pos;

        if (either_copyout(user_dst, dst, b->data + byte_off, chunk) < 0) {
            brelse(b);
            break;
        }
        brelse(b);

        dst += chunk;
        pos += chunk;
        remaining -= chunk;
        total += chunk;
        continue;
        }

    zero_fill:
        {
        int chunk = remaining;
        if (chunk > (int)((uint64)file_size - pos))
            chunk = file_size - pos;
        if (chunk <= 0) break;
        char *zbuf = kmalloc(chunk);
        if (!zbuf) break;
        memset(zbuf, 0, chunk);
        if (either_copyout(user_dst, dst, zbuf, chunk) < 0) {
            kfree(zbuf);
            break;
        }
        kfree(zbuf);
        dst += chunk;
        pos += chunk;
        remaining -= chunk;
        total += chunk;
        }
    }

    if (state) {
        state->pos = pos;
        state->cluster = cluster;
        state->cluster_start = cluster_start;
    }
    return total;
}

static int fat_read(struct filesystem *fs, struct file *f,
                    int user_dst, uint64 dst, int n)
{
    struct fat_fs *fat_fs;
    struct fat_file *ff;
    int total;

    if (!fs || !f || !f->vnode.data) return -1;
    fat_fs = (struct fat_fs *)fs->fs_data;
    ff = (struct fat_file *)f->vnode.data;

    if (f->f_pos >= ff->file_size) return 0;

    acquiresleep(&fat_fs->lock);

    struct fat_read_state state = {
        .cluster = ff->current_cluster,
        .cluster_start = ff->current_cluster_pos,
    };
    total = fat_do_read(fat_fs, ff->start_cluster, ff->file_size,
                        user_dst, dst, f->f_pos, n, &state);

    f->f_pos = state.pos;
    ff->current_cluster = state.cluster;
    ff->current_cluster_pos = state.cluster_start;

    releasesleep(&fat_fs->lock);
    return total;
}

static int fat_emit_dirent(struct linux_dirent64 **dirp, int *totlen, int count,
                           const char *name, uint64 ino, int64 off, unsigned char type)
{
    struct linux_dirent64 *d = *dirp;
    int namelen = strlen(name);
    int reclen = sizeof(d->d_ino) + sizeof(d->d_off) + sizeof(d->d_reclen) +
                 sizeof(d->d_type) + namelen + 1;
    if (reclen < (int)sizeof(struct linux_dirent64))
        reclen = sizeof(struct linux_dirent64);
    int aligned = (reclen + 7) & ~7;

    if (*totlen + aligned > count)
        return 0;

    d->d_ino = ino;
    d->d_off = off;
    d->d_reclen = aligned;
    d->d_type = type;
    memcpy(d->d_name, name, namelen);
    d->d_name[namelen] = '\0';

    *totlen += aligned;
    *dirp = (struct linux_dirent64 *)((char *)d + aligned);
    return 1;
}

static int fat_write(struct filesystem *fs, struct file *f,
                     int user_src, uint64 src, int n)
{
    struct fat_fs *fat_fs;
    struct fat_file *ff;
    int total = 0;

    if (!fs || !f || !f->vnode.data) return -1;
    fat_fs = (struct fat_fs *)fs->fs_data;
    ff = (struct fat_file *)f->vnode.data;

    if (ff->attr & FAT_ATTR_READ_ONLY) return -1;
    if (fat_fs->readonly) return -1;

    acquiresleep(&fat_fs->lock);

    if (f->f_flags & O_APPEND)
        f->f_pos = ff->file_size;

    uint64 pos = f->f_pos;
    int remaining = n;
    uint32 cluster = ff->current_cluster;
    uint32 cluster_start = ff->current_cluster_pos;

    /* handle empty file — allocate first cluster */
    if (ff->start_cluster < 2) {
        cluster = fat_alloc_cluster(fat_fs);
        if (!cluster) { releasesleep(&fat_fs->lock); return -1; }
        ff->start_cluster = cluster;
        cluster_start = 0;
    }

    /* seek to starting cluster if tracking state is stale */
    if (pos < cluster_start || pos >= cluster_start + fat_fs->cluster_size) {
        cluster = ff->start_cluster;
        cluster_start = 0;
        uint32 target = pos / fat_fs->cluster_size;
        for (uint32 i = 0; i < target && cluster >= 2 && cluster < FAT32_CLUSTER_END; i++) {
            uint32 next = fat_get_next_cluster(fat_fs, cluster);
            if (next >= FAT32_CLUSTER_END) {
                /* extend chain */
                next = fat_alloc_cluster(fat_fs);
                if (!next) { releasesleep(&fat_fs->lock); return total; }
                fat_set_next_cluster(fat_fs, cluster, next);
            }
            cluster = next;
            cluster_start += fat_fs->cluster_size;
        }
    }

    while (remaining > 0) {
        /* advance cluster chain, extending if needed */
        while (pos >= cluster_start + fat_fs->cluster_size) {
            uint32 next = fat_get_next_cluster(fat_fs, cluster);
            if (next >= FAT32_CLUSTER_END) {
                next = fat_alloc_cluster(fat_fs);
                if (!next) goto write_out;
                fat_set_next_cluster(fat_fs, cluster, next);
            }
            cluster = next;
            cluster_start += fat_fs->cluster_size;
        }

        if (cluster < 2 || cluster >= FAT32_CLUSTER_END) break;

        uint32 sec = fat_cluster_to_sector(fat_fs, cluster);
        uint32 cluster_off = pos - cluster_start;
        sec += cluster_off / BSIZE;
        uint32 byte_off = cluster_off % BSIZE;

        struct buf *b = fat_bread(fat_fs, sec);
        if (!b) break;

        int chunk = remaining;
        if (chunk > (int)(BSIZE - byte_off))
            chunk = BSIZE - byte_off;

        if (either_copyin(b->data + byte_off, user_src, src, chunk) < 0) {
            brelse(b);
            break;
        }
        bwrite(b);
        brelse(b);

        src += chunk;
        pos += chunk;
        remaining -= chunk;
        total += chunk;
    }

write_out:
    f->f_pos = pos;
    if (f->f_pos > ff->file_size)
        ff->file_size = f->f_pos;
    ff->current_cluster = cluster;
    ff->current_cluster_pos = cluster_start;

    /* update directory entry with new size and timestamp */
    {
        struct fat32_dirent entry;
        uint32 parent_cluster, entry_offset;
        if (fat_find_entry(fat_fs, f->vnode.path, &parent_cluster, &entry_offset, &entry) == 0) {
            uint64 now = TIME2NS(rdtime()) / 1000000000ULL;
            uint16 date, time;
            uint8 tenth;
            unix_to_fat_time(now, &date, &time, &tenth);
            entry.file_size = ff->file_size;
            entry.modify_date = date;
            entry.modify_time = time;
            entry.cluster_low  = (uint16)(ff->start_cluster & 0xFFFF);
            entry.cluster_high = (uint16)((ff->start_cluster >> 16) & 0xFFFF);
            fat_write_dir_entry(fat_fs, parent_cluster, entry_offset, &entry);
        }
    }

    releasesleep(&fat_fs->lock);
    return total;
}

static int fat_readat(struct filesystem *fs, struct file *f,
                      int user_dst, uint64 dst, int n, uint64 off)
{
    if (!f) return -1;
    uint64 saved = f->f_pos;
    struct fat_file *ff = (struct fat_file *)f->vnode.data;
    uint32 saved_cluster = ff ? ff->current_cluster : 0;
    uint32 saved_cluster_pos = ff ? ff->current_cluster_pos : 0;
    f->f_pos = off;
    int r = fat_read(fs, f, user_dst, dst, n);
    f->f_pos = saved;
    if (ff) {
        ff->current_cluster = saved_cluster;
        ff->current_cluster_pos = saved_cluster_pos;
    }
    return r;
}

static int fat_writeat(struct filesystem *fs, struct file *f,
                       int user_src, uint64 src, int n, uint64 off)
{
    if (!f) return -1;
    uint64 saved = f->f_pos;
    struct fat_file *ff = (struct fat_file *)f->vnode.data;
    uint32 saved_cluster = ff ? ff->current_cluster : 0;
    uint32 saved_cluster_pos = ff ? ff->current_cluster_pos : 0;
    f->f_pos = off;
    int r = fat_write(fs, f, user_src, src, n);
    f->f_pos = saved;
    if (ff) {
        ff->current_cluster = saved_cluster;
        ff->current_cluster_pos = saved_cluster_pos;
    }
    return r;
}

/* ------------------------------------------------------------------
 *  filesystem_op: getdents
 * ------------------------------------------------------------------ */

static int fat_getdents(struct filesystem *fs, struct file *f,
                        struct linux_dirent64 *dirp, int count)
{
    struct fat_fs *fat_fs;
    struct fat_file *ff;

    if (!fs || !f || !f->vnode.data || !dirp || count <= 0) return -1;
    fat_fs = (struct fat_fs *)fs->fs_data;
    ff = (struct fat_file *)f->vnode.data;

    if (!(ff->attr & FAT_ATTR_DIRECTORY)) return -1;

    uint32 dir_cluster = ff->start_cluster;
    if (dir_cluster < 2) return 0;
    if (f->f_pos % sizeof(struct fat32_dirent) != 0)
        return -1;

    acquiresleep(&fat_fs->lock);

    struct linux_dirent64 *d = dirp;
    int totlen = 0;
    uint32 offset = f->f_pos;  // use f_pos as directory position
    char lfn_parts[FAT_MAX_LFN_ENTRIES][FAT_LFN_CHARS + 1];
    int lfn_total = 0;
    uint8 lfn_checksum = 0;

    if (dir_cluster == fat_fs->root_cluster && offset == 0) {
        if (!fat_emit_dirent(&d, &totlen, count, ".", dir_cluster,
                             sizeof(struct fat32_dirent), 4))
            goto out;
        offset = sizeof(struct fat32_dirent);
        f->f_pos = offset;
    }
    if (dir_cluster == fat_fs->root_cluster && offset == sizeof(struct fat32_dirent)) {
        if (!fat_emit_dirent(&d, &totlen, count, "..", dir_cluster,
                             2 * sizeof(struct fat32_dirent), 4))
            goto out;
        offset = 2 * sizeof(struct fat32_dirent);
        f->f_pos = offset;
    }

    for (;;) {
        struct fat32_dirent entry;
        uint32 disk_offset = offset;
        if (dir_cluster == fat_fs->root_cluster)
            disk_offset -= 2 * sizeof(struct fat32_dirent);

        if (fat_read_dir_entry(fat_fs, dir_cluster, disk_offset, &entry) < 0)
            break;

        if ((uint8)entry.name[0] == FAT_ENTRY_END)
            break;

        if ((uint8)entry.name[0] == FAT_ENTRY_DELETED) {
            lfn_total = 0;
            offset += sizeof(struct fat32_dirent);
            f->f_pos = offset;
            continue;
        }

        if (entry.attr == FAT_ATTR_LFN) {
            const struct fat32_lfnent *le = (const struct fat32_lfnent *)&entry;
            int ord = le->order & 0x1F;
            if ((le->order & FAT_LFN_LAST) || lfn_total == 0) {
                lfn_total = ord;
                if (lfn_total > FAT_MAX_LFN_ENTRIES) lfn_total = 0;
                lfn_checksum = le->checksum;
                memset(lfn_parts, 0, sizeof(lfn_parts));
            }
            if (lfn_total > 0 && ord >= 1 && ord <= lfn_total && le->checksum == lfn_checksum)
                fat_lfn_part_to_string(le, lfn_parts[ord - 1]);
            else
                lfn_total = 0;
            offset += sizeof(struct fat32_dirent);
            f->f_pos = offset;
            continue;
        }

        char namebuf[FAT_MAX_LFN + 1];
        namebuf[0] = '\0';
        if (lfn_total > 0 &&
            fat_shortname_checksum(entry.name, entry.ext) == lfn_checksum) {
            for (int i = 0; i < lfn_total; i++)
                fat_append_name(namebuf, sizeof(namebuf), lfn_parts[i]);
        }
        if (namebuf[0] == '\0')
            fat_83_to_string(&entry, namebuf, sizeof(namebuf));

        uint32 entry_cluster = ((uint32)entry.cluster_high << 16) | entry.cluster_low;
        if (!fat_emit_dirent(&d, &totlen, count, namebuf, entry_cluster,
                             offset + sizeof(struct fat32_dirent),
                             (entry.attr & FAT_ATTR_DIRECTORY) ? 4 : 8))
            break;

        offset += sizeof(struct fat32_dirent);
        f->f_pos = offset;
        lfn_total = 0;
    }

out:
    releasesleep(&fat_fs->lock);
    return totlen;
}

/* ------------------------------------------------------------------
 *  filesystem_op: lseek / truncate
 * ------------------------------------------------------------------ */

static int64 fat_lseek(struct filesystem *fs, struct file *f, int64 offset, int whence)
{
    struct fat_file *ff;

    if (!f || !f->vnode.data) return -1;
    ff = (struct fat_file *)f->vnode.data;

    switch (whence) {
    case SEEK_SET:
        if (offset < 0) return -1;
        f->f_pos = offset;
        break;
    case SEEK_CUR:
        if (offset < 0 && f->f_pos < (uint64)(-offset)) return -1;
        f->f_pos += offset;
        break;
    case SEEK_END:
        if (offset < 0 && ff->file_size < (uint64)(-offset)) return -1;
        f->f_pos = ff->file_size + offset;
        break;
    default:
        return -1;
    }
    return f->f_pos;
}

static int fat_truncate(struct filesystem *fs, struct file *f, uint64 len)
{
    struct fat_fs *fat_fs;
    struct fat_file *ff;

    if (!fs || !f || !f->vnode.data) return -1;
    fat_fs = (struct fat_fs *)fs->fs_data;
    ff = (struct fat_file *)f->vnode.data;

    if (ff->attr & FAT_ATTR_DIRECTORY) return -1;
    if (fat_fs->readonly) return -1;

    acquiresleep(&fat_fs->lock);

    if (len == 0) {
        fat_free_cluster_chain(fat_fs, ff->start_cluster);
        ff->start_cluster = 0;
        ff->file_size = 0;
        ff->current_cluster = 0;
    } else if (len < ff->file_size) {
        /* walk to cluster containing len, free the rest */
        uint32 cluster = ff->start_cluster;
        uint32 cluster_sz = fat_fs->cluster_size;
        uint32 nclusters = (len + cluster_sz - 1) / cluster_sz;
        if (nclusters == 0) nclusters = 1;

        for (uint32 i = 1; i < nclusters && cluster >= 2 && cluster < FAT32_CLUSTER_END; i++) {
            cluster = fat_get_next_cluster(fat_fs, cluster);
        }
        if (cluster >= 2 && cluster < FAT32_CLUSTER_END) {
            uint32 next = fat_get_next_cluster(fat_fs, cluster);
            fat_set_next_cluster(fat_fs, cluster, FAT_END_MARK);
            if (next >= 2 && next < FAT32_CLUSTER_END)
                fat_free_cluster_chain(fat_fs, next);
        }
        ff->file_size = len;
    } else if (len > ff->file_size) {
        /* extend — allocate and zero-fill new clusters.
         * FAT32 has no sparse-file support; the cluster chain must
         * match the file size to avoid inconsistency. */
        uint32 cluster_sz = fat_fs->cluster_size;
        uint32 need_clusters = (len + cluster_sz - 1) / cluster_sz;
        uint32 have_clusters = 0;
        uint32 last = ff->start_cluster;
        uint32 old_start = ff->start_cluster;
        uint32 old_file_size = ff->file_size;
        uint32 old_last = 0;
        uint32 first_new = 0;

        /* count existing clusters */
        if (last >= 2) {
            have_clusters = 1;
            while (1) {
                uint32 n = fat_get_next_cluster(fat_fs, last);
                if (n >= FAT32_CLUSTER_END) break;
                last = n;
                have_clusters++;
            }
            old_last = last;
        }

        /* allocate additional clusters and zero them */
        while (have_clusters < need_clusters) {
            uint32 nc = fat_alloc_cluster(fat_fs);
            if (!nc) {
                if (old_last >= 2) {
                    uint32 tail = fat_get_next_cluster(fat_fs, old_last);
                    fat_set_next_cluster(fat_fs, old_last, FAT_END_MARK);
                    if (tail >= 2 && tail < FAT32_CLUSTER_END)
                        fat_free_cluster_chain(fat_fs, tail);
                } else if (first_new >= 2) {
                    fat_free_cluster_chain(fat_fs, first_new);
                }
                ff->start_cluster = old_start;
                ff->file_size = old_file_size;
                ff->current_cluster = old_start;
                ff->current_cluster_pos = 0;
                releasesleep(&fat_fs->lock);
                return -1;  // ENOSPC
            }
            if (ff->start_cluster < 2) {
                ff->start_cluster = nc;
                last = nc;
            } else {
                fat_set_next_cluster(fat_fs, last, nc);
                last = nc;
            }
            if (first_new < 2)
                first_new = nc;
            have_clusters++;
        }
        ff->file_size = len;
    }

    if (f->f_pos > ff->file_size)
        f->f_pos = ff->file_size;

    /* invalidate cached cluster position — chain may have changed */
    ff->current_cluster = ff->start_cluster;
    ff->current_cluster_pos = 0;

    /* update directory entry */
    {
        struct fat32_dirent entry;
        uint32 parent_cluster, entry_offset;
        if (fat_find_entry(fat_fs, f->vnode.path, &parent_cluster, &entry_offset, &entry) == 0) {
            uint64 now = TIME2NS(rdtime()) / 1000000000ULL;
            uint16 date, time;
            uint8 tenth;
            unix_to_fat_time(now, &date, &time, &tenth);
            entry.file_size = ff->file_size;
            entry.modify_date = date;
            entry.modify_time = time;
            entry.cluster_low  = (uint16)(ff->start_cluster & 0xFFFF);
            entry.cluster_high = (uint16)((ff->start_cluster >> 16) & 0xFFFF);
            fat_write_dir_entry(fat_fs, parent_cluster, entry_offset, &entry);
        }
    }

    releasesleep(&fat_fs->lock);
    return 0;
}

/* ------------------------------------------------------------------
 *  filesystem_op: stat / fstat
 * ------------------------------------------------------------------ */

static void fat_fill_kstat(struct fat_fs *fat_fs, const struct fat32_dirent *entry,
                           struct kstat *st)
{
    memset(st, 0, sizeof(*st));
    st->st_dev     = 1;
    st->st_ino     = ((uint32)entry->cluster_high << 16) | entry->cluster_low;
    st->st_nlink   = 1;
    st->st_size    = entry->file_size;
    st->st_blksize = fat_fs->cluster_size;
    st->st_blocks  = (entry->file_size + 511) / 512;

    if (entry->attr & FAT_ATTR_DIRECTORY)
        st->st_mode = 0x41ED;  // S_IFDIR | 0755
    else
        st->st_mode = 0100000 | ((entry->attr & FAT_ATTR_READ_ONLY) ? 0444 : 0644);

    uint64 cr = fat_time_to_unix(entry->create_date, entry->create_time,
                                  entry->create_time_tenth);
    uint64 mod = fat_time_to_unix(entry->modify_date, entry->modify_time, 0);

    st->st_atime_sec = cr;
    st->st_atime_nsec = 0;
    st->st_mtime_sec = mod;
    st->st_mtime_nsec = 0;
    st->st_ctime_sec = cr;
    st->st_ctime_nsec = 0;
}

static int fat_stat(struct filesystem *fs, const char *path, struct kstat *st)
{
    struct fat_fs *fat_fs;
    struct fat32_dirent entry;
    uint32 parent_cluster, entry_offset;

    if (!fs || !fs->fs_data || !path || !st) return -EINVAL;
    fat_fs = (struct fat_fs *)fs->fs_data;

    acquiresleep(&fat_fs->lock);
    int r = fat_find_entry(fat_fs, path, &parent_cluster, &entry_offset, &entry);
    if (r < 0) {
        releasesleep(&fat_fs->lock);
        return r;
    }
    fat_fill_kstat(fat_fs, &entry, st);
    releasesleep(&fat_fs->lock);
    return 0;
}

static int fat_fstat(struct filesystem *fs, struct file *f, struct kstat *st)
{
    struct fat_fs *fat_fs;
    struct fat_file *ff;
    struct fat32_dirent entry;
    uint32 parent_cluster, entry_offset;

    if (!fs || !f || !f->vnode.data || !st) return -EINVAL;
    fat_fs = (struct fat_fs *)fs->fs_data;
    ff = (struct fat_file *)f->vnode.data;

    acquiresleep(&fat_fs->lock);
    if (fat_find_entry(fat_fs, f->vnode.path, &parent_cluster, &entry_offset, &entry) == 0) {
        fat_fill_kstat(fat_fs, &entry, st);
    } else {
        memset(st, 0, sizeof(*st));
        st->st_dev     = 1;
        st->st_ino     = ff->start_cluster;
        st->st_nlink   = 1;
        st->st_size    = ff->file_size;
        st->st_blksize = fat_fs->cluster_size;
        st->st_blocks  = (ff->file_size + 511) / 512;
        st->st_mode = (ff->attr & FAT_ATTR_DIRECTORY)
                          ? 0x41ED
                          : (0100000 | ((ff->attr & FAT_ATTR_READ_ONLY) ? 0444 : 0644));
    }
    releasesleep(&fat_fs->lock);

    return 0;
}

/* ------------------------------------------------------------------
 *  filesystem_op: mkdir / unlink
 * ------------------------------------------------------------------ */

static int fat_mkdir(struct filesystem *fs, const char *path, uint32 mode)
{
    struct fat_fs *fat_fs;
    char parent_path[MAXPATH];
    const char *child_name;
    char *last_slash;

    if (!fs || !fs->fs_data || !path) return -EINVAL;
    fat_fs = (struct fat_fs *)fs->fs_data;
    if (fat_fs->readonly) return -EROFS;

    /* find parent directory */
    strncpy(parent_path, path, MAXPATH - 1);
    parent_path[MAXPATH - 1] = '\0';
    last_slash = NULL;
    for (char *p = parent_path; *p; p++)
        if (*p == '/') last_slash = p;
    if (!last_slash) return -EINVAL;
    *last_slash = '\0';
    child_name = last_slash + 1;
    if (*child_name == '\0') return -EINVAL;

    acquiresleep(&fat_fs->lock);

    /* get or resolve parent directory cluster */
    uint32 parent_dir;
    struct fat32_dirent parent_entry;
    uint32 dummy_offset;
    if (strcmp(parent_path, "/") == 0 || strcmp(parent_path, "") == 0) {
        parent_dir = fat_fs->root_cluster;
    } else {
        int pr = fat_find_entry(fat_fs, parent_path, &parent_dir, &dummy_offset, &parent_entry);
        if (pr < 0) {
            releasesleep(&fat_fs->lock);
            return pr;
        }
        if (!(parent_entry.attr & FAT_ATTR_DIRECTORY)) {
            releasesleep(&fat_fs->lock);
            return -ENOTDIR;
        }
        parent_dir = ((uint32)parent_entry.cluster_high << 16) | parent_entry.cluster_low;
    }

    /* check for duplicate */
    struct fat32_dirent dup;
    uint32 dup_pc, dup_off;
    if (fat_find_entry(fat_fs, path, &dup_pc, &dup_off, &dup) == 0) {
        releasesleep(&fat_fs->lock);
        return -EEXIST;
    }

    /* allocate cluster for the new directory */
    uint32 new_cluster = fat_alloc_cluster(fat_fs);
    if (!new_cluster) {
        releasesleep(&fat_fs->lock);
        return -ENOSPC;
    }

    /* zero the new cluster */
    uint32 sec = fat_cluster_to_sector(fat_fs, new_cluster);
    for (uint8 i = 0; i < fat_fs->sectors_per_cluster; i++) {
        struct buf *b = fat_bget(fat_fs, sec + i);
        if (!b) {
            releasesleep(&fat_fs->lock);
            return -EIO;
        }
        memset(b->data, 0, BSIZE);
        bwrite(b);
        brelse(b);
    }

    /* create "." entry */
    struct fat32_dirent dot;
    uint64 now = TIME2NS(rdtime()) / 1000000000ULL;
    uint16 date, time;
    uint8 tenth;
    unix_to_fat_time(now, &date, &time, &tenth);

    memset(&dot, 0, sizeof(dot));
    memset(dot.name, ' ', 11);
    dot.name[0] = '.';
    dot.attr = FAT_ATTR_DIRECTORY;
    dot.cluster_low  = (uint16)(new_cluster & 0xFFFF);
    dot.cluster_high = (uint16)((new_cluster >> 16) & 0xFFFF);
    dot.create_date = date;
    dot.create_time = time;
    dot.create_time_tenth = tenth;
    dot.modify_date = date;
    dot.modify_time = time;

    struct buf *b = fat_bget(fat_fs, sec);
    if (!b) {
        fat_set_next_cluster(fat_fs, new_cluster, FAT32_CLUSTER_FREE);
        releasesleep(&fat_fs->lock);
        return -EIO;
    }
    memmove(b->data, &dot, sizeof(dot));
    bwrite(b);
    brelse(b);

    /* create ".." entry */
    struct fat32_dirent dotdot;
    memset(&dotdot, 0, sizeof(dotdot));
    memset(dotdot.name, ' ', 11);
    dotdot.name[0] = '.'; dotdot.name[1] = '.';
    dotdot.attr = FAT_ATTR_DIRECTORY;
    dotdot.cluster_low  = (uint16)(parent_dir & 0xFFFF);
    dotdot.cluster_high = (uint16)((parent_dir >> 16) & 0xFFFF);
    dotdot.create_date = date;
    dotdot.create_time = time;
    dotdot.modify_date = date;
    dotdot.modify_time = time;

    b = fat_bget(fat_fs, sec);
    if (!b) {
        fat_set_next_cluster(fat_fs, new_cluster, FAT32_CLUSTER_FREE);
        releasesleep(&fat_fs->lock);
        return -EIO;
    }
    memmove(b->data + sizeof(dot), &dotdot, sizeof(dotdot));
    bwrite(b);
    brelse(b);

    /* create directory entry in parent */
    struct fat32_dirent parent_dirent;
    memset(&parent_dirent, 0, sizeof(parent_dirent));
    int use_lfn = !fat_name_is_83(child_name);
    if (!use_lfn && fat_format_name(child_name, parent_dirent.name, parent_dirent.ext) < 0) {
        fat_free_cluster_chain(fat_fs, new_cluster);
        releasesleep(&fat_fs->lock);
        return -EINVAL;
    }
    parent_dirent.attr = FAT_ATTR_DIRECTORY;
    parent_dirent.cluster_low  = (uint16)(new_cluster & 0xFFFF);
    parent_dirent.cluster_high = (uint16)((new_cluster >> 16) & 0xFFFF);
    parent_dirent.create_date = date;
    parent_dirent.create_time = time;
    parent_dirent.create_time_tenth = tenth;
    parent_dirent.modify_date = date;
    parent_dirent.modify_time = time;

    uint32 entry_offset;
    int ar = use_lfn ? fat_create_dir_entries(fat_fs, parent_dir, child_name, &parent_dirent,
                                              &entry_offset)
                     : fat_alloc_dir_entry(fat_fs, parent_dir, &parent_dirent, &entry_offset);
    if (ar < 0) {
        fat_free_cluster_chain(fat_fs, new_cluster);
        releasesleep(&fat_fs->lock);
        return ar;
    }

    (void)mode;
    releasesleep(&fat_fs->lock);
    return 0;
}

static int fat_unlink(struct filesystem *fs, const char *path)
{
    struct fat_fs *fat_fs;
    struct fat32_dirent entry;
    uint32 parent_cluster, entry_offset;
    struct fat_lookup_result res;

    if (!fs || !fs->fs_data || !path) return -EINVAL;
    fat_fs = (struct fat_fs *)fs->fs_data;
    if (fat_fs->readonly) return -EROFS;

    acquiresleep(&fat_fs->lock);

    int ur = fat_find_entry_ex(fat_fs, path, &res);
    if (ur < 0) {
        releasesleep(&fat_fs->lock);
        return ur;
    }
    parent_cluster = res.parent_cluster;
    entry_offset = res.entry_offset;
    memmove(&entry, &res.entry, sizeof(entry));

    /* if directory, check it's empty (only "." and "..") */
    if (entry.attr & FAT_ATTR_DIRECTORY) {
        uint32 dir_cluster = ((uint32)entry.cluster_high << 16) | entry.cluster_low;
        uint32 off = 2 * sizeof(struct fat32_dirent);  // skip . and ..
        struct fat32_dirent child;
        while (fat_read_dir_entry(fat_fs, dir_cluster, off, &child) == 0) {
            if ((uint8)child.name[0] == FAT_ENTRY_END) {
                break;
            }
            if ((uint8)child.name[0] != FAT_ENTRY_DELETED && child.attr != FAT_ATTR_LFN) {
                releasesleep(&fat_fs->lock);
                return -ENOTEMPTY;
            }
            off += sizeof(struct fat32_dirent);
        }
        fat_free_cluster_chain(fat_fs, dir_cluster);
    } else {
        uint32 file_cluster = ((uint32)entry.cluster_high << 16) | entry.cluster_low;
        fat_free_cluster_chain(fat_fs, file_cluster);
    }

    /* mark entry as deleted */
    entry.name[0] = (char)FAT_ENTRY_DELETED;
    fat_write_dir_entry(fat_fs, parent_cluster, entry_offset, &entry);
    for (uint32 i = 0; i < res.lfn_count; i++) {
        struct fat32_dirent del;
        memset(&del, 0, sizeof(del));
        del.name[0] = (char)FAT_ENTRY_DELETED;
        fat_write_dir_entry(fat_fs, parent_cluster,
                            res.lfn_start_offset + i * sizeof(struct fat32_dirent), &del);
    }

    releasesleep(&fat_fs->lock);
    return 0;
}

/* ------------------------------------------------------------------
 *  filesystem_op: rename
 * ------------------------------------------------------------------ */

static int fat_rename(struct filesystem *fs, const char *oldpath, const char *newpath)
{
    struct fat_fs *fat_fs;
    struct fat32_dirent entry, new_parent_entry, target_entry;
    struct fat_lookup_result old_res, target_res;
    uint32 old_parent_cluster, old_entry_offset;
    uint32 new_parent_cluster, new_entry_offset_c;
    uint32 target_parent_cluster, target_entry_offset;
    char parent_path[MAXPATH];
    const char *child_name;
    char *last_slash;
    int target_exists = 0;

    if (!fs || !fs->fs_data || !oldpath || !newpath) return -EINVAL;
    fat_fs = (struct fat_fs *)fs->fs_data;
    if (fat_fs->readonly) return -EROFS;

    if (oldpath[0] == '\0' || newpath[0] == '\0' || !strcmp(oldpath, "/") ||
        !strcmp(newpath, "/"))
        return -EINVAL;

    acquiresleep(&fat_fs->lock);

    /* 1. find old entry */
    int or = fat_find_entry_ex(fat_fs, oldpath, &old_res);
    if (or < 0) {
        releasesleep(&fat_fs->lock);
        return or;
    }
    old_parent_cluster = old_res.parent_cluster;
    old_entry_offset = old_res.entry_offset;
    memmove(&entry, &old_res.entry, sizeof(entry));

    /* 2. find new parent directory */
    strncpy(parent_path, newpath, MAXPATH - 1);
    parent_path[MAXPATH - 1] = '\0';
    last_slash = NULL;
    for (char *p = parent_path; *p; p++)
        if (*p == '/') last_slash = p;
    if (!last_slash) {
        releasesleep(&fat_fs->lock);
        return -EINVAL;
    }
    *last_slash = '\0';
    child_name = last_slash + 1;
    if (*child_name == '\0') {
        releasesleep(&fat_fs->lock);
        return -EINVAL;
    }

    /* cannot move a directory into its own subtree */
    if ((entry.attr & FAT_ATTR_DIRECTORY) && vfs_path_has_prefix(newpath, oldpath) &&
        strcmp(oldpath, newpath) != 0) {
        releasesleep(&fat_fs->lock);
        return -EINVAL;
    }

    if (strcmp(parent_path, "") == 0 || strcmp(parent_path, "/") == 0) {
        new_parent_cluster = fat_fs->root_cluster;
    } else {
        uint32 dummy_off;
        int pr = fat_find_entry(fat_fs, parent_path, &new_parent_cluster, &dummy_off,
                                &new_parent_entry);
        if (pr < 0) {
            releasesleep(&fat_fs->lock);
            return pr;
        }
        if (!(new_parent_entry.attr & FAT_ATTR_DIRECTORY)) {
            releasesleep(&fat_fs->lock);
            return -ENOTDIR;
        }
        new_parent_cluster = ((uint32)new_parent_entry.cluster_high << 16) |
                             new_parent_entry.cluster_low;
    }

    if (!strcmp(oldpath, newpath)) {
        releasesleep(&fat_fs->lock);
        return 0;
    }

    /* 3. check target existence and verify compatibility (but don't delete yet) */
    if (fat_find_entry_ex(fat_fs, newpath, &target_res) == 0) {
        target_parent_cluster = target_res.parent_cluster;
        target_entry_offset = target_res.entry_offset;
        memmove(&target_entry, &target_res.entry, sizeof(target_entry));
        if ((entry.attr & FAT_ATTR_DIRECTORY) != (target_entry.attr & FAT_ATTR_DIRECTORY)) {
            releasesleep(&fat_fs->lock);
            return (entry.attr & FAT_ATTR_DIRECTORY) ? -ENOTDIR : -EISDIR;
        }
        if (target_entry.attr & FAT_ATTR_DIRECTORY) {
            /* check target dir is empty */
            uint32 dir_cluster = ((uint32)target_entry.cluster_high << 16) |
                                 target_entry.cluster_low;
            uint32 off = 2 * sizeof(struct fat32_dirent);
            struct fat32_dirent child;
            while (fat_read_dir_entry(fat_fs, dir_cluster, off, &child) == 0) {
                if ((uint8)child.name[0] == FAT_ENTRY_END) break;
                if ((uint8)child.name[0] != FAT_ENTRY_DELETED &&
                    child.attr != FAT_ATTR_LFN) {
                    releasesleep(&fat_fs->lock);
                    return -ENOTEMPTY;
                }
                off += sizeof(struct fat32_dirent);
            }
        }
        target_exists = 1;
    }

    /* 4. prepare renamed entry: format name and update timestamps */
    int use_lfn = !fat_name_is_83(child_name);
    if (!use_lfn && fat_format_name(child_name, entry.name, entry.ext) < 0) {
        releasesleep(&fat_fs->lock);
        return -EINVAL;
    }
    {
        uint64 now = TIME2NS(rdtime()) / 1000000000ULL;
        uint16 date, time;
        uint8 tenth;
        unix_to_fat_time(now, &date, &time, &tenth);
        entry.modify_date = date;
        entry.modify_time = time;
    }

    /* 5. allocate new entry FIRST — if this fails, nothing is lost */
    int rr = use_lfn ? fat_create_dir_entries(fat_fs, new_parent_cluster, child_name, &entry,
                                              &new_entry_offset_c)
                     : fat_alloc_dir_entry(fat_fs, new_parent_cluster, &entry, &new_entry_offset_c);
    if (rr < 0) {
        releasesleep(&fat_fs->lock);
        return rr;
    }

    /* 6. now safe to delete the target (new entry is already in place) */
    if (target_exists) {
        if (target_entry.attr & FAT_ATTR_DIRECTORY) {
            uint32 dir_cluster = ((uint32)target_entry.cluster_high << 16) |
                                 target_entry.cluster_low;
            fat_free_cluster_chain(fat_fs, dir_cluster);
        } else {
            uint32 file_cluster = ((uint32)target_entry.cluster_high << 16) |
                                  target_entry.cluster_low;
            fat_free_cluster_chain(fat_fs, file_cluster);
        }
        target_entry.name[0] = (char)FAT_ENTRY_DELETED;
        fat_write_dir_entry(fat_fs, target_parent_cluster, target_entry_offset, &target_entry);
        for (uint32 i = 0; i < target_res.lfn_count; i++) {
            struct fat32_dirent del;
            memset(&del, 0, sizeof(del));
            del.name[0] = (char)FAT_ENTRY_DELETED;
            fat_write_dir_entry(fat_fs, target_parent_cluster,
                                target_res.lfn_start_offset + i * sizeof(struct fat32_dirent),
                                &del);
        }
    }

    /* 7. mark old entry as deleted */
    entry.name[0] = (char)FAT_ENTRY_DELETED;
    fat_write_dir_entry(fat_fs, old_parent_cluster, old_entry_offset, &entry);
    for (uint32 i = 0; i < old_res.lfn_count; i++) {
        struct fat32_dirent del;
        memset(&del, 0, sizeof(del));
        del.name[0] = (char)FAT_ENTRY_DELETED;
        fat_write_dir_entry(fat_fs, old_parent_cluster,
                            old_res.lfn_start_offset + i * sizeof(struct fat32_dirent), &del);
    }

    releasesleep(&fat_fs->lock);
    return 0;
}

/* ------------------------------------------------------------------
 *  filesystem_op: is_dir / chmod / chown / utimens / namei
 * ------------------------------------------------------------------ */

static int fat_is_dir(struct filesystem *fs, const char *path)
{
    struct fat_fs *fat_fs;
    struct fat32_dirent entry;
    uint32 parent_cluster, entry_offset;

    if (!fs || !fs->fs_data || !path) return -EINVAL;
    fat_fs = (struct fat_fs *)fs->fs_data;

    acquiresleep(&fat_fs->lock);
    int r = fat_find_entry(fat_fs, path, &parent_cluster, &entry_offset, &entry);
    releasesleep(&fat_fs->lock);

    if (r < 0) return r;
    return (entry.attr & FAT_ATTR_DIRECTORY) ? 0 : -ENOTDIR;
}

static int fat_chmod(struct filesystem *fs, const char *path, int mode)
{
    struct fat_fs *fat_fs;
    struct fat32_dirent entry;
    uint32 parent_cluster, entry_offset;

    if (!fs || !fs->fs_data || !path) return -EINVAL;
    fat_fs = (struct fat_fs *)fs->fs_data;
    if (fat_fs->readonly) return -EROFS;

    acquiresleep(&fat_fs->lock);
    int r = fat_find_entry(fat_fs, path, &parent_cluster, &entry_offset, &entry);
    if (r < 0) {
        releasesleep(&fat_fs->lock);
        return r;
    }
    if (mode & 0222)
        entry.attr &= ~FAT_ATTR_READ_ONLY;
    else
        entry.attr |= FAT_ATTR_READ_ONLY;
    if (fat_write_dir_entry(fat_fs, parent_cluster, entry_offset, &entry) < 0) {
        releasesleep(&fat_fs->lock);
        return -EIO;
    }
    releasesleep(&fat_fs->lock);
    return 0;
}

static int fat_chown_nop(struct filesystem *fs, const char *path, int owner, int group)
{
    struct fat_fs *fat_fs = fs ? (struct fat_fs *)fs->fs_data : NULL;
    if (fat_fs && fat_fs->readonly) return -EROFS;
    (void)path; (void)owner; (void)group;
    return -ENOTSUP;
}

static int fat_utimens(struct filesystem *fs, const char *path, const struct timespec *ts)
{
    struct fat_fs *fat_fs;
    struct fat32_dirent entry;
    uint32 parent_cluster, entry_offset;

    if (!fs || !fs->fs_data || !path) return -EINVAL;
    fat_fs = (struct fat_fs *)fs->fs_data;
    if (fat_fs->readonly) return -EROFS;

    acquiresleep(&fat_fs->lock);

    int tr = fat_find_entry(fat_fs, path, &parent_cluster, &entry_offset, &entry);
    if (tr < 0) {
        releasesleep(&fat_fs->lock);
        return tr;
    }

    uint64 now;
    uint16 date, time;
    uint8 tenth;

    if (ts && ts[0].tv_nsec != UTIME_OMIT) {
        now = (ts[0].tv_nsec == UTIME_NOW)
            ? TIME2NS(rdtime()) / 1000000000ULL
            : ts[0].tv_sec;
        unix_to_fat_time(now, &date, &time, &tenth);
        entry.access_date = date;
    }

    if (ts && ts[1].tv_nsec != UTIME_OMIT) {
        now = (ts[1].tv_nsec == UTIME_NOW)
            ? TIME2NS(rdtime()) / 1000000000ULL
            : ts[1].tv_sec;
        unix_to_fat_time(now, &date, &time, &tenth);
        entry.modify_date = date;
        entry.modify_time = time;
    } else if (!ts) {
        now = TIME2NS(rdtime()) / 1000000000ULL;
        unix_to_fat_time(now, &date, &time, &tenth);
        entry.access_date = date;
        entry.modify_date = date;
        entry.modify_time = time;
    }

    fat_write_dir_entry(fat_fs, parent_cluster, entry_offset, &entry);

    releasesleep(&fat_fs->lock);
    return 0;
}

/* ------------------------------------------------------------------
 *  inode_operations for FAT32 (used by execve via namei)
 * ------------------------------------------------------------------ */

static void fat_i_lock(struct inode *ip)
{
    struct fat_inode_data *fid;
    if (!ip) return;
    fid = (struct fat_inode_data *)&ip->i_info;
    if (fid->fs)
        acquiresleep(&fid->fs->lock);
}

static void fat_i_unlock(struct inode *ip)
{
    struct fat_inode_data *fid;
    if (!ip) return;
    fid = (struct fat_inode_data *)&ip->i_info;
    if (fid->fs)
        releasesleep(&fid->fs->lock);
}

static void fat_i_unlockput(struct inode *ip)
{
    if (!ip) return;
    fat_i_unlock(ip);
    free_inode(ip);
}

static ssize_t fat_i_read(struct inode *ip, int user_dst, uint64 dst,
                           uint off, uint n)
{
    struct fat_inode_data *fid;
    struct fat_fs *fat_fs;

    if (!ip) return -1;
    fid = (struct fat_inode_data *)&ip->i_info;
    if (!fid->fs) return -1;
    fat_fs = fid->fs;

    return fat_do_read(fat_fs, fid->start_cluster, fid->file_size,
                       user_dst, dst, off, n, NULL);
}

static struct inode_operations fat32_inode_op = {
    .lock      = fat_i_lock,
    .unlock    = fat_i_unlock,
    .unlockput = fat_i_unlockput,
    .read      = fat_i_read,
};

static struct inode *fat_namei(struct filesystem *fs, const char *path)
{
    struct fat_fs *fat_fs;
    struct fat32_dirent entry;
    uint32 parent_cluster, entry_offset;
    struct inode *inode;
    struct fat_inode_data *fid;

    if (!fs || !fs->fs_data || !path) return NULL;
    fat_fs = (struct fat_fs *)fs->fs_data;

    inode = get_inode();
    if (!inode) return NULL;

    acquiresleep(&fat_fs->lock);
    int r = fat_find_entry(fat_fs, path, &parent_cluster, &entry_offset, &entry);
    releasesleep(&fat_fs->lock);

    if (r < 0) {
        free_inode(inode);
        return NULL;
    }

    fid = (struct fat_inode_data *)&inode->i_info;
    fid->fs = fat_fs;
    fid->attr = entry.attr;
    fid->start_cluster = ((uint32)entry.cluster_high << 16) | entry.cluster_low;
    fid->file_size = entry.file_size;

    inode->i_ino = fid->start_cluster;
    inode->i_size = fid->file_size;
    inode->i_mode = (entry.attr & FAT_ATTR_DIRECTORY)
                        ? 0x41ED
                        : (0100000 | ((entry.attr & FAT_ATTR_READ_ONLY) ? 0444 : 0755));
    inode->i_uid = 0;
    inode->i_gid = 0;
    inode->i_nlink = 1;
    inode->i_op = &fat32_inode_op;
    /*
     * vfs_namei() installs inode->i_fs and holds the mount reference.
     * free_inode() releases that reference when unlockput/free paths finish.
     */

    return inode;
}

/* ------------------------------------------------------------------
 *  filesystem_op vtable
 * ------------------------------------------------------------------ */

struct filesystem_op fat32_fs_op = {
    .mount    = fat_mount,
    .umount   = fat_umount,
    .statfs   = fat_statfs,
    .flush    = fat_flush,

    .open     = fat_open,
    .close    = fat_close,
    .read     = fat_read,
    .write    = fat_write,
    .readat   = fat_readat,
    .writeat  = fat_writeat,
    .getdents = fat_getdents,
    .lseek    = fat_lseek,
    .truncate = fat_truncate,

    .stat     = fat_stat,
    .fstat    = fat_fstat,
    .mkdir    = fat_mkdir,
    .unlink   = fat_unlink,
    .link     = NULL,          // FAT32 has no hard links
    .symlink  = NULL,          // FAT32 has no symlinks
    .readlink = NULL,          // FAT32 has no symlinks
    .rename   = fat_rename,
    .chmod    = fat_chmod,
    .chown    = fat_chown_nop,
    .utimens  = fat_utimens,
    .mknod    = NULL,          // FAT32 has no device nodes
    .is_dir   = fat_is_dir,

    .namei    = fat_namei,
};
