# V2 grouped testcase/RM format: preview and isolated trial

This slice implements a native read-only graph over the current v4 source,
including explicit uncertainty when differently owned models happen to use
the same instruction. It also previews and reads back the proposed
`instruction-files-v1` (v5) format. It does **not** enable v5 in the production
GUI, make v5 a default, or replace the v4 editor/generator.

- `read_instruction_graph(root)` does not edit source or settings.
- `preview_instruction_grouping(root)` groups only cases whose exact bytes
  reconstruct with the v4 emitter and whose package includes are wholly
  inside its generated include region. Separate RM definitions must match;
  a marker alone is never ownership. Conflicts return no applicable changes.
- `prepare_grouping_review` binds the known generated filelist, verified
  group changes, original file snapshots and a copied standalone RTL file
  to a review digest. Its explicit experimental copy method requires that
  digest and a new, isolated target directory. Source files are not touched.
  Legacy testcase originals are stored with a non-SV suffix outside the
  compile input tree. Hand-written paths, log/build artifacts, arbitrary
  filelists, custom driver scripts and unknown RTL dependencies are **not**
  auto-imported. Trial conflicts must be resolved by leaving the root in v4
  or by preparing a controlled independent fixture, never by removing checks.
- The stock Python editor/generator and native v4 writers reject a v5 root
  before using legacy sync, patch, regenerate, force, or migrate rules. An
  older binary without these guards cannot safely write a v5 root.
- The test fixture's `group_graph_probe` is not part of the installed
  preview. Users cannot activate production migration from this slice.

## Evidence and rollout boundaries

`grouped_workbench` exercises one standalone ALU, 3 registered test cases
in 2 files with 2 RM definitions, 2 distinct package includes, stable IDs and
file-key collision extension, exact readback, graph conflict rejection,
a wrong digest, source modification between review and apply, stage failures,
and legacy write refusal. Use an isolated fixture, not a work project.

Not included here: arbitrary hand-written project migration, v5 in-place
edits or rename/rebind/delete, production recovery of an interrupted
non-atomic multi-file write, or real simulator results. An isolated copy may
be abandoned after interruption; reopening the unchanged original root
is the recovery route. A copy is not accepted unless the published manifest
and expected files exist and graph readback passes. Actual UVS and UVD
compilation, 2-cases/1-RM behavior, empty groups, SCB checks and waveforms
are activation gates. Keeping an experiment disabled is not a claim that
those checks have passed.
