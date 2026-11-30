#ifndef ERRNO_H
#define ERRNO_H

/** Returns pointer to the calling task's errno slot. */
int *errno_location(void);

#define errno (*errno_location())

#define EPERM     1
#define ENOENT    2
#define EIO       5
#define EAGAIN    11
#define ENOMEM    12
#define EACCES    13
#define EBUSY     16
#define EINVAL    22
#define ENOSYS    38
#define ETIMEDOUT 110

#endif /* ERRNO_H */
