# V3 independent evidence helpers

These helpers never set a progress row, alter plan criteria, or confer signoff.

## UX00-03: check actual execution rather than registration

In each clean GUI and CLI build directory capture:

```sh
ctest --show-only=json-v1 > discovery.json
ctest --no-tests=error --output-on-failure --output-junit results.xml
python3 /path/to/tools/v3_qa/reconcile_ctest.py svut-test-inventory.txt discovery.json results.xml
```

Use the CLI and GUI independently. A skipped, disabled, or unexecuted test is not a pass, even with a zero CTest exit code. Preserve failures and omissions with reasons. The helper rejects alien or duplicate JUnit entries or inconsistent registration. A report describes *only its own JUnit run*; a partial regex run is not a full suite. Preserve the original test log too. Run `python3 -B tools/v3_qa/test_reconcile_ctest.py` to self-test the accounting, not the product.

## UX01-02: product checker versus four independent mutations

When the production action registry is integrated, export its actual entries to a temporary file. Feed the read-only adapter's normalized rows into the checker that uses the **production validator and separately captured handler/GUI target bindings**. The adapter must not silently repair broken paths, relabel surfaces, or deduplicate rows. The happy-path required keys and negative cases are documented by `mutate_actions.py -h`. Run the checker first on unmodified, then on four separately modified copies, then on the identical unmodified bytes:

```sh
python3 -B tools/v3_qa/mutate_actions.py registry.json -- /path/to/real-validator '{registry}'
```

Four required cases: unset required primary route; repeat an action ID; point to a nonexisting actual binding target; replace a GUI task's sole visible surface with CLI while retaining its GUI obligation. Reject by diagnosable affected ID, not merely a nonzero exit. Do not substitute the frozen `routes.psv` proposal as proof of a live registry.

Structural rejection alone leaves UX01-02 **open**. In an unprivileged temporary project drive the visible UI and dispatch a disabled action through its *actual* QAction and palette alias; keep the project tree and history digest unchanged and count launched child processes. For script, restore, external-send and write paths test the original review/authorization cancellation. Avoid real network endpoints or untrusted payloads. Confirm the enabled counterpart reaches the intended handler in a separately allowed context so a dead handler cannot pass a denied test.
