# Lab 03: answers

`lookup.c` in this directory is the complete program. The numbers of one run are in module 3; yours will differ.

1. Most cold lookups find the directory block and the inode table block already in memory, because an earlier lookup of the same run has read them. Only a few wait for the device. An average would hide this.
2. The directory blocks are cached at that point, so ext4 searches them in memory. The cost is the call to the filesystem, the allocation of a dentry, and a search in the hash tree of the directory.
3. 3. With 2 only, the dentries and inodes are gone but the directory and inode table blocks stay in the page cache of the block device: there is no device access. With 1 only, the dentries stay and every lookup is warm.
4. A warm lookup grows with the number of components, but remains one RCU walk with references taken only at the end. A cold one can need two device reads per component.
