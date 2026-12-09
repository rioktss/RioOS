#ifndef RIO_ERRNO_H
#define RIO_ERRNO_H
extern int rio_errno;
#define errno rio_errno
#define ENOENT 2
#define EIO 5
#define EISDIR 21
#define ENOMEM 12
#define EEXIST 17
#define EINVAL 22
#define ENOSPC 28
#endif
