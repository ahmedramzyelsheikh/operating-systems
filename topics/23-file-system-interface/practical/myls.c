/* myls — `ls -li` for one directory: inode, mode, links, owner, size, name (-> target for symlinks) */
#define _GNU_SOURCE
#include <dirent.h>
#include <fcntl.h>
#include <grp.h>
#include <limits.h>
#include <pwd.h>
#include <stdio.h>
#include <unistd.h>
#include "mode.h"

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    int dfd = open(dir, O_RDONLY | O_DIRECTORY);
    DIR *d = fdopendir(dfd);
    if (!d) { perror(dir); return 1; }
    struct dirent *e;
    while ((e = readdir(d))) {
        struct stat st;
        if (fstatat(dfd, e->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0) continue;   /* lstat: describe links themselves */
        char mode[11];
        mode_string(st.st_mode, mode);
        struct passwd *pw = getpwuid(st.st_uid);
        struct group *gr = getgrgid(st.st_gid);
        printf("%9lu %s %3lu %-8s %-8s %9lld %s", (unsigned long)st.st_ino, mode, (unsigned long)st.st_nlink,
               pw ? pw->pw_name : "?", gr ? gr->gr_name : "?", (long long)st.st_size, e->d_name);
        if (S_ISLNK(st.st_mode)) {
            char target[PATH_MAX];
            ssize_t n = readlinkat(dfd, e->d_name, target, sizeof target - 1);
            if (n >= 0) { target[n] = '\0'; printf(" -> %s", target); }
        }
        putchar('\n');
    }
    closedir(d);
    return 0;
}
