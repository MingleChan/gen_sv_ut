# V2 validation fixtures

These are synthetic and may be generated and edited in a temporary directory. Do
not use a production or company project as a fixture. See
`docs/design/svut-studio-gui-v2/SVUT-Studio-v2-Sol.md`, §7, for F1–F6 and
T01–T16. Existing tests remain required in addition to targeted tests.

- F1: `ports.sv`, including look-alike signal names, a signed wide input,
  a long name, an output, and an inout. Candidate-only controls must put the four
  recognized valid inputs first without including clock/reset/output/inout.
- F2: generate an isolated v4 project from `examples/demo_alu.sv` or
  `examples/increment.sv`; use the external-test patterns in
  `native/tests/workbench.py` for manually maintained SV. Record before/after
  byte digests, membership and modification time for read-only and cancel tests.
- F3 (grouped) and F5 (evidence) are opt-in laboratory fixtures. Their artifacts
  are not proof of real UVS/UVD compatibility.
- F4: the simulation tests use isolated stand-in tools. Never count them as site
  EDA validation.
- F6: inspect actual rendered Qt windows separately from the static mockups.
