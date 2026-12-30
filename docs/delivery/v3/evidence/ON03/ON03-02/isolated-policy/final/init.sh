#!/bin/sh
export HOME=/root PATH=/usr/bin:/bin:/sbin LANG=C.UTF-8 LC_ALL=C.UTF-8 TMPDIR=/tmp
/bin/busybox mount -t proc proc /proc
/bin/busybox mount -t sysfs sysfs /sys
/bin/busybox mount -t devtmpfs devtmpfs /dev
exec </dev/console >/dev/console 2>&1
echo SVUT_BEGIN
uname -a
cat /etc/os-release
python3 --version
ctest --version
cd /workspace/build/cli
sha256sum CTestTestfile.cmake svut formal_authority_provider_test /workspace/gen_sv_ut/native/tests/*.py
/bin/busybox mkdir -p /tmp/user /tmp/user-home Testing
/bin/busybox chown -R 1000:1000 /tmp/user /tmp/user-home Testing
stat -c "%u %g %a %n" / /tmp /tmp/user Testing /bin/true
/usr/bin/setpriv --reuid=1000 --regid=1000 --clear-groups env HOME=/tmp/user-home TMPDIR=/tmp/user ctest --verbose --output-junit /tmp/user/nonroot.xml --no-tests=error -R '^formal_authority_provider_namespace$'
first=$?
echo CTEST_UID1000_EXIT=$first
echo SVUT_UID1000_START
base64 /tmp/user/nonroot.xml
echo SVUT_UID1000_END
ctest --verbose --output-junit /tmp/tests.xml --no-tests=error -R '^regress_policy_mapped_authority$'
rc=$?
echo CTEST_GUEST_EXIT=$rc
echo SVUT_JUNIT_START
base64 /tmp/tests.xml
echo SVUT_JUNIT_END
echo SVUT_FINISHED
sync
poweroff -f
