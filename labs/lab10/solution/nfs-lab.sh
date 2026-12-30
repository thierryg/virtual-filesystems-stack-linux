#!/bin/sh
# nfs-lab.sh - one NFS server and two NFS clients in three network namespaces.
#
# Teaches which state is per network namespace: nfsd, its exports, the NFSv4
# client identity, and every RPC connection.
#
#        c1 10.9.0.11 --- veth ---+
#                                 +--- srv 10.9.0.1: nfsd, /srv/export on ext4
#        c2 10.9.0.12 --- veth ---+
#
#   nfs-lab.sh up                 create the namespaces and start the server
#   nfs-lab.sh mount C [OPTIONS]  mount on /mnt/C from namespace C (c1 or c2)
#   nfs-lab.sh on C CMD...        run a command in namespace C (srv, c1, c2)
#   nfs-lab.sh cut | join         take the server off the network, or bring it back
#   nfs-lab.sh down               undo everything
#
# Lab VM only. SPDX-License-Identifier: GPL-2.0-only
set -eu
disk=${DISK:-/dev/vda}

# Not "ip netns exec": it also gives the command a private mount namespace, and
# the NFS mounts would disappear with it.
on() { ns=$1; shift; nsenter --net="/run/netns/$ns" "$@"; }

up() {
	modprobe -a nfsd nfs nfsv3 nfsv4
	ip netns add srv
	on srv ip link set lo up
	i=11
	for c in c1 c2; do
		ip netns add $c
		ip link add eth0 netns $c type veth peer name to-$c netns srv
		on srv ip addr add 10.9.0.1 peer 10.9.0.$i dev to-$c
		on srv ip link set to-$c up
		on $c ip link set lo up
		on $c ip addr add 10.9.0.$i peer 10.9.0.1 dev eth0
		on $c ip link set eth0 up
		# Both clients have the same host name. Without a distinct identifier, the
		# server takes c2 for c1 after a reboot and drops the state of c1.
		ip netns exec $c sh -c "echo $c-lab > /sys/fs/nfs/net/nfs_client/identifier"
		mkdir -p /mnt/$c
		i=$((i + 1))
	done
	mkfs.ext4 -q -F "$disk"
	mkdir -p /srv/export /run/rpcbind /var/lib/nfs/sm /var/lib/nfs/sm.bak
	mount "$disk" /srv/export
	chmod 1777 /srv/export
	touch /var/lib/nfs/etab /var/lib/nfs/rmtab

	on srv rpcbind -w
	# The nfsd files act on the network namespace that mounted them.
	on srv mount -t nfsd nfsd /proc/fs/nfsd
	echo 10 > /proc/fs/nfsd/nfsv4leasetime
	echo 10 > /proc/fs/nfsd/nfsv4gracetime
	on srv exportfs -o rw,sync,no_subtree_check,no_root_squash,fsid=0 10.9.0.0/24:/srv/export
	on srv rpc.mountd
	on srv rpc.nfsd 4
	cat /proc/fs/nfsd/versions
}

do_mount() {
	c=$1; shift
	on "$c" mount -t nfs -o "${1:-vers=4.2}" 10.9.0.1:"${EXPORT:-/}" "/mnt/$c"
}

# The server ends of the cables go down: the clients keep their address and route,
# and hear nothing, as with a crashed server.
cable() { for c in c1 c2; do on srv ip link set to-$c "$1"; done; }
cut() { cable down; }
join() { cable up; }

down() {
	join 2>/dev/null || true
	for c in c1 c2; do
		! mountpoint -q /mnt/$c || umount -f /mnt/$c || umount -l /mnt/$c
	done
	on srv rpc.nfsd 0 || true
	on srv exportfs -ua || true
	killall -q rpc.mountd rpcbind || true
	sleep 1
	! mountpoint -q /proc/fs/nfsd || umount /proc/fs/nfsd
	! mountpoint -q /srv/export || umount /srv/export
	for n in c1 c2 srv; do ip netns del $n; done
}

cmd=${1:?usage: nfs-lab.sh up|mount|on|cut|join|down}
shift
case $cmd in
mount) do_mount "$@" ;;
up | on | cut | join | down) "$cmd" "$@" ;;
*) echo "unknown command: $cmd" >&2; exit 2 ;;
esac
