# Targeted hot-diagnostic qualification cap

This is the focused supplementary Qt/Icarus test after the UX03 hot-retest
failure. It does not replace the full UX03 or the existing FULL-path E08
regression and does not qualify a commercial simulator.

- Test source: `native/tests/hot_diagnostic_cap.cpp` (adapted from the actual
  Icarus fixture `native/tests/hot_reverify.cpp`, preserving the original
  independent arithmetic comparison and generated project).
- Build basis: 652fcada4804be745db424c1b22df70593d4ccd2; locally compiled
  changed translation units `simulation.cpp` (158971f) and
  `hot_reverify.cpp` (d2b5db2 + f19dd8c). The remaining GUI/core/simulator
  archives were reused from the existing SDK build. This is a targeted
  mixed-artifact check; the fully integrated commit must still run CTest.
- Linux, GCC 14.2.0, Qt 6.8.2 offscreen 1920x1080 (physical toolkit pointer
  hit-testing in the virtual display), Icarus Verilog 12.0 stable.
- Command shape: `hot_diagnostic_cap_test /path/to/sibling/svut /path/to/iverilog /path/to/vvp`.
  The CTest target should link svut_desktop and Qt6::Test, run only where
  local POSIX native Make, Icarus and vvp are available, and be adjacent to
  the svut CLI. The temporary fixture builds an actual independent
  arithmetic comparison through the controlled UVS-shaped adapter; it is
  not a commercial UVS simulator. The test changes a temporary RTL header
  and operates only on its own generated project.
- Exit code 0; raw stdout and stderr retained unchanged.

The single task initially physically fails while LIMITED. The test then
explicitly changes ambient qualification to FULL and repairs the real
external RTL include. Before the positive run it directly invokes the
launcher with inherited smoke, stale reason, unsupported qualification,
and a replaced original log; every rejected request must return no child
ID, retain exactly one historical run, and produce no compile/simulation
trace changes. Restoring the log and invoking the ordinary visible hot
retest yields a real COMPLETE audit with LIMITED child qualification,
formal_pass=false, smoke_pass=false, original testcase/seed/transactions,
unchanged parent log, and exact parent linkage.

SHA-256:
```
81c155c28f42fae4932064d12ea8376ca23eb6b2de0676a90acaddfae29e5a60  native/tests/hot_diagnostic_cap.cpp
d2901f38f76d83c4cbd91c75055f33b3a3a028e352988eb2929f3e119add032c  targeted-stdout.json
0a9dee1cd96900a05086ea9c500b58efcf262802bd7ec39b7844d0edf9c4c5e1  targeted-stderr.log
554525085db4a2e4eded33b8866f4be552b93bd71f97ac0f2b4f173e3d7f595a  simulation.o
e2b81007d0156586348f0b15724ff6d3ba27bbd891dd0fd02392551ed9f1d8f4  hot_reverify.o
f22c2586a0a0cef32afd315a183acef8b248502442160048f0c5c68dcdf28fc8  linked-targeted-test
2d731bff59851a5fe0e950a0d4e6b34514152fe1c405f80ae769d119f0c754a4  fixture-CLI
```
