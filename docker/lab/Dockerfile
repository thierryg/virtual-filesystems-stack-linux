# Lab image of the Linux VFS course: two Linux 7.4 kernels, QEMU, libfuse 3.18, storage tools.
#   make lab-image      (about 20 minutes on 16 threads)
# SPDX-License-Identifier: GPL-2.0-only
FROM debian:trixie AS src
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        gcc make bc bison flex libelf-dev libssl-dev cpio kmod xz-utils rsync curl ca-certificates \
        python3 dwarves perl \
    && rm -rf /var/lib/apt/lists/*
ARG KERNEL_VERSION=7.4
RUN set -e; v=$KERNEL_VERSION; cd /tmp; base=https://cdn.kernel.org/pub/linux/kernel/v${v%%.*}.x; \
    curl -fsSLO --retry 3 $base/linux-$v.tar.xz; \
    curl -fsSL --retry 3 $base/sha256sums.asc | grep " linux-$v.tar.xz\$" | sha256sum -c -; \
    mkdir /src; tar xf linux-$v.tar.xz -C /src --strip-components=1; rm linux-$v.tar.xz
COPY common.fragment debug.fragment perf.fragment config-check.sh build-kernel.sh /opt/lab/

FROM src AS debug
ARG JOBS=6
RUN sh /opt/lab/build-kernel.sh debug $JOBS

FROM src AS perf
ARG JOBS=6
RUN sh /opt/lab/build-kernel.sh perf $JOBS

FROM debian:trixie AS libfuse
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        gcc g++ libc6-dev meson ninja-build pkg-config liburing-dev libnuma-dev libudev-dev curl ca-certificates \
    && rm -rf /var/lib/apt/lists/*
ARG LIBFUSE_VERSION=3.18.3
ARG LIBFUSE_SHA256=bcd19582c5e30f7fe45dd86a5540e998590aa01903afc7ebcbeea6c8ac5421ee
RUN set -e; cd /tmp; f=fuse-$LIBFUSE_VERSION.tar.gz; \
    curl -fsSLO --retry 3 https://github.com/libfuse/libfuse/releases/download/fuse-$LIBFUSE_VERSION/$f; \
    echo "$LIBFUSE_SHA256  $f" | sha256sum -c -; mkdir /src; tar xf $f -C /src --strip-components=1; \
    cd /src; meson setup build --prefix=/usr/local --libdir=lib -Dexamples=true -Dtests=false \
        -Denable-io-uring=true -Duseroot=false -Dinitscriptdir= >/tmp/meson.log || { cat /tmp/meson.log; exit 1; }; \
    ninja -C build >/dev/null; DESTDIR=/out ninja -C build install >/dev/null; \
    mkdir -p /out/usr/local/libexec/libfuse; \
    find build/example -maxdepth 1 -type f -executable -exec cp {} /out/usr/local/libexec/libfuse/ \;

FROM debian:trixie
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        qemu-system-x86 gcc libc6-dev make dwarves pkg-config libelf1t64 kmod bc procps psmisc iproute2 strace \
        python3 python3-matplotlib attr acl liburing2 liburing-dev libnuma-dev libasan8 libubsan1 \
        fio bpftrace trace-cmd blktrace sysstat ioping util-linux util-linux-extra mount fdisk parted \
        e2fsprogs xfsprogs btrfs-progs f2fs-tools erofs-utils squashfs-tools dosfstools exfatprogs mtd-utils \
        dmsetup lvm2 cryptsetup-bin thin-provisioning-tools nvme-cli sg3-utils \
        nfs-common nfs-kernel-server rpcbind cifs-utils samba keyutils socat shellcheck file \
    && rm -rf /var/lib/apt/lists/*
COPY --from=debug /out/ /
COPY --from=perf /out/ /
COPY --from=libfuse /out/ /
RUN ldconfig
WORKDIR /work
