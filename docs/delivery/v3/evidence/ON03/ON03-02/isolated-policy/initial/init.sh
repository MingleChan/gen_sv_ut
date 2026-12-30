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
ctest --verbose --output-junit /tmp/tests.xml --no-tests=error -R '^(formal_authority_provider_namespace|regress_policy_mapped_authority)$'
rc=$?
echo CTEST_GUEST_EXIT=$rc
echo SVUT_JUNIT_START
base64 /tmp/tests.xml
echo SVUT_JUNIT_END
echo SVUT_FINISHED
sync
poweroff -f
