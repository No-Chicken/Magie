#ifndef PROBE_IDF61_POSIX_COMPAT_H
#define PROBE_IDF61_POSIX_COMPAT_H

/* 显式声明 struct stat、S_IS* 及文件时间相关 POSIX API。 */
#include <sys/stat.h>

/*
 * IDF 6.1 的 picolibc stdio.h 没有 renameat 声明。
 * WAMR espidf_platform.c 已定义同签名的 ENOSYS stub；此处只补声明。
 */
int renameat(int fromfd, const char *from, int tofd, const char *to);

#endif
