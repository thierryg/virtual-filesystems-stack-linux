/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * mount-uapi.h - the mount system calls of Linux 7.4, for any C library.
 *
 * glibc 2.36 has wrappers for the fsopen() family, but none for listmount() and
 * statmount(), and <linux/mount.h> of a distribution is often older than the
 * running kernel. This header calls the kernel directly and defines what an older
 * header may lack. The structures have names of their own, to avoid a conflict.
 */
#ifndef MOUNT_UAPI_H
#define MOUNT_UAPI_H

#include <fcntl.h>
#include <stdint.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <linux/mount.h>

/* These numbers are the same on every architecture except alpha. */
#ifndef __NR_statmount
#define __NR_statmount 457
#endif
#ifndef __NR_listmount
#define __NR_listmount 458
#endif

#ifndef FSCONFIG_CMD_CREATE_EXCL
#define FSCONFIG_CMD_CREATE_EXCL 8	/* an enumerator in newer headers */
#endif
#ifndef MOVE_MOUNT_BENEATH
#define MOVE_MOUNT_BENEATH 0x00000200
#endif
#ifndef STATMOUNT_SB_BASIC		/* headers older than Linux 6.8 */
#define STATMOUNT_SB_BASIC 0x00000001U
#define STATMOUNT_MNT_BASIC 0x00000002U
#define STATMOUNT_PROPAGATE_FROM 0x00000004U
#define STATMOUNT_MNT_ROOT 0x00000008U
#define STATMOUNT_MNT_POINT 0x00000010U
#define STATMOUNT_FS_TYPE 0x00000020U
#define LSMT_ROOT 0xffffffffffffffffULL
#endif
#ifndef STATMOUNT_MNT_OPTS		/* 6.11 */
#define STATMOUNT_MNT_OPTS 0x00000080U
#endif
#ifndef STATMOUNT_SB_SOURCE		/* 6.13 */
#define STATMOUNT_FS_SUBTYPE 0x00000100U
#define STATMOUNT_SB_SOURCE 0x00000200U
#endif
#ifndef STATMOUNT_SUPPORTED_MASK	/* 6.15 */
#define STATMOUNT_SUPPORTED_MASK 0x00001000U
#endif
#ifndef STATMOUNT_BY_FD			/* 7.0 */
#define STATMOUNT_BY_FD 0x00000001U
#endif

/* struct mnt_id_req, second version (32 bytes, Linux 6.11) */
struct id_req {
	uint32_t size;
	uint32_t fd;		/* mount namespace, or a mount with STATMOUNT_BY_FD */
	uint64_t mnt_id;
	uint64_t param;		/* statmount: request mask; listmount: last ID seen */
	uint64_t mnt_ns_id;
};

/* struct statmount of Linux 7.4; string members are offsets into str[] */
struct mnt_stat {
	uint32_t size, mnt_opts;
	uint64_t mask;
	uint32_t sb_dev_major, sb_dev_minor;
	uint64_t sb_magic;
	uint32_t sb_flags, fs_type;
	uint64_t mnt_id, mnt_parent_id;
	uint32_t mnt_id_old, mnt_parent_id_old;
	uint64_t mnt_attr, mnt_propagation;
	uint64_t mnt_peer_group, mnt_master, propagate_from;
	uint32_t mnt_root, mnt_point;
	uint64_t mnt_ns_id;
	uint32_t fs_subtype, sb_source;
	uint32_t opt_num, opt_array, opt_sec_num, opt_sec_array;
	uint64_t supported_mask;
	uint32_t mnt_uidmap_num, mnt_uidmap, mnt_gidmap_num, mnt_gidmap;
	uint64_t spare[43];
	char str[];
};
_Static_assert(sizeof(struct mnt_stat) == 512, "struct statmount is 512 bytes");

static inline int sys_fsopen(const char *type, unsigned int flags)
{
	return syscall(__NR_fsopen, type, flags);
}

static inline int sys_fsconfig(int fd, unsigned int cmd, const char *key,
			       const void *value, int aux)
{
	return syscall(__NR_fsconfig, fd, cmd, key, value, aux);
}

static inline int sys_fsmount(int fsfd, unsigned int flags, unsigned int attrs)
{
	return syscall(__NR_fsmount, fsfd, flags, attrs);
}

static inline int sys_fspick(int dfd, const char *path, unsigned int flags)
{
	return syscall(__NR_fspick, dfd, path, flags);
}

static inline int sys_move_mount(int from_dfd, const char *from, int to_dfd,
				 const char *to, unsigned int flags)
{
	return syscall(__NR_move_mount, from_dfd, from, to_dfd, to, flags);
}

static inline int sys_statmount(const struct id_req *req, struct mnt_stat *buf,
				size_t size, unsigned int flags)
{
	return syscall(__NR_statmount, req, buf, size, flags);
}

static inline ssize_t sys_listmount(const struct id_req *req, uint64_t *ids,
				    size_t count, unsigned int flags)
{
	return syscall(__NR_listmount, req, ids, count, flags);
}

#endif
