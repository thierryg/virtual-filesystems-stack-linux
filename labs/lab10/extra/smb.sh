#!/bin/sh
# smb.sh - Samba in the server namespace, cifs mount in client 1, and what was negotiated.
# Lab VM only: replaces /etc/samba/smb.conf. SPDX-License-Identifier: GPL-2.0-only
set -eu
lab="sh $(dirname "$0")/../solution/nfs-lab.sh"
trap 'umount -l /mnt/c1 2>/dev/null || true; killall -q smbd || true; $lab down' EXIT
$lab up > /dev/null

mkdir -p /srv/smb /run/samba /var/log/samba /var/lib/samba/private
chmod 1777 /srv/smb
id lab > /dev/null 2>&1 || useradd -M lab
cat > /etc/samba/smb.conf <<EOF
[global]
  server role = standalone server
[data]
  path = /srv/smb
  read only = no
EOF
printf 'pw\npw\n' | smbpasswd -s -a lab
$lab on srv smbd -D
sleep 1

for options in "" ",sign" ",seal"; do
	echo "--- options: username=lab$options"
	$lab on c1 mount -t cifs //10.9.0.1/data /mnt/c1 -o "username=lab,password=pw$options"
	grep ' /mnt/c1 ' /proc/mounts
	grep -E 'Dialect|signed|encrypted' /proc/fs/cifs/DebugData || true
	echo "hello$options" > /mnt/c1/file
	test "$(cat /srv/smb/file)" = "hello$options"
	umount /mnt/c1
done
echo "smb: ok"
