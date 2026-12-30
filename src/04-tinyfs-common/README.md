# tinyfs: on-disk format and tools

| File | Role |
|---|---|
| `tinyfs_format.h` | The format, shared by the FUSE server, the kernel module, and mkfs |
| `mkfs.tinyfs.c` | `mkfs.tinyfs [-N inodes] [-L label] [-U uuid] [-s size] [-q] TARGET` |
| `tinyfsck.py` | Read-only checker, written from this page and not from the header |

## Disk layout

Blocks have 4096 bytes. All integers are little-endian.

| Area | First block | Size |
|---|---|---|
| Super block | 0 | 1 block |
| Inode bitmap | 1 | 1 bit per inode |
| Block bitmap | after the inode bitmap | 1 bit per block, metadata included |
| Inode table | after the block bitmap | 256 bytes per inode, 16 per block |
| Data | `s_data_start` | the rest |

The number of blocks and the number of inodes determine every position. An implementation
computes the layout and rejects an image whose super block says something else.

| Structure | Size | Content |
|---|---|---|
| `tinyfs_super_block` | 88 | magic `TNFS`, version, state, counts, positions, free counters, UUID, label |
| `tinyfs_inode` | 256 | 64 bytes of attributes, then 16 extents |
| `tinyfs_extent` | 12 | logical block, physical block, length |
| `tinyfs_dirent` | 128 | inode number, name length, type, name of up to 122 bytes |

## Rules

- Inode N uses bit N and slot N. Number 0 is reserved; number 1 is the root directory.
- Bits past the end of a bitmap are set, so a search for a free bit needs no special case.
- A file has at most 2^32 - 1 blocks.
- Extents are sorted, do not overlap, and stay within the size of the file. A gap is a hole.
- The bytes between the end of the file and the end of its last block are zero.
- `.` and `..` are not stored. A directory has 2 + number of subdirectories links.
- The size of a directory is a multiple of 4096. Its slots never move: a removed entry gets
  inode number 0, so the slot number is a stable `readdir()` position.
- A symbolic link stores its target (up to 4095 bytes, no NUL) in one data block.
- Only regular files, directories, and symbolic links exist.
- The free counters are hints. They are exact only when the state is clean.

## Limits, on purpose

16 extents per inode and no indirect block: a fragmented file fails with `EFBIG` before the
disk is full. No journal: after a crash, `tinyfsck.py` tells whether the image is still
consistent. No extended attributes, ACLs, device nodes, sockets, or FIFOs.

The allocation policy is not part of the format: two implementations can place blocks
differently on the same image. Both versions here extend the last extent when they can, and
otherwise start a new extent in a free chunk that grows with the number of extents.
