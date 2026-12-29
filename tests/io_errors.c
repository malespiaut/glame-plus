/* Read and write errors for tests. The linker replaces read() and write() in
 * the engine with these. READ_LIMIT and WRITE_LIMIT in the environment are the
 * size in bytes from which a file cannot be read or written. */

#include <errno.h>
#include <stdlib.h>
#include <unistd.h>

ssize_t __real_read(int fd, void *buf, size_t count);
ssize_t __real_write(int fd, const void *buf, size_t count);

static int over_limit(const char *name, int fd, size_t count)
{
	const char *limit = getenv(name);

	return limit && lseek(fd, 0, SEEK_CUR) + (off_t)count > atol(limit);
}

ssize_t __wrap_read(int fd, void *buf, size_t count)
{
	if (over_limit("READ_LIMIT", fd, count)) {
		errno = EIO;
		return -1;
	}
	return __real_read(fd, buf, count);
}

ssize_t __wrap_write(int fd, const void *buf, size_t count)
{
	if (over_limit("WRITE_LIMIT", fd, count)) {
		errno = ENOSPC;
		return -1;
	}
	return __real_write(fd, buf, count);
}
