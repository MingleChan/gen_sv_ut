# B01　构建测试

Linux x86_64，GCC 14.2，CMake 4.5.1，Ninja 1.13，Qt 6.8.2，Python 3.12.14。准备好上述依赖后在仓库根目录执行。

~~~sh
cmake -S . -B /tmp/build -G Ninja -DSVUT_GUI=ON
cmake --build /tmp/build -j2
QT_QPA_PLATFORM=offscreen ctest --test-dir /tmp/build -j2 --output-on-failure
~~~

负例为未包含 algorithm 时编译失败，报错为 no matching function for call to min<size_t>。正例中两个原生目标成功链接。恢复后在加入新目标前运行全量 41 项，其中 41 项通过，耗时 29.21 秒。原始日志见 ../evidence/baseline.log。
