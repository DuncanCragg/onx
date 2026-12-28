# ONN object-model migration roadmap

**Baseline:** `main` at `a85c7195fbe571e3e2ab462f76c21244145f1868` (27 December 2026).

## Goal

Move ONN towards an explicit object lifecycle and enforceable read/write authority in small, reviewable steps. Keep the repository working after each step; do not attempt a big-bang rewrite.

## Working approach

- Work in small PR-sized increments.
- Keep the Linux, Dongle and Tab5 test suites passing at each stage before proceeding.
- Add regression tests before or alongside behaviour changes.
- Preserve existing behaviour where possible until the relevant restriction is ready to be enforced.
- Do not merge without explicit instruction. Prefer squash merges.
- Treat this roadmap as a working plan, not an immutable specification; inspect current code before finalising design details.

## Current implementation inventory

### Object lifecycle and publication

The `object` structure in `src/onn/onn.c` now has local-only constructing/live and published state alongside its wire properties, local metadata (including evaluator, cache, persist and timer), and borrowed transaction context. Newly created local objects start constructing; activation is explicit, while persisted local objects are activated during restoration.

Existing convenience and loading paths still publish objects immediately, but local construction can now be separated from publication:

- `object_new_unpublished()` builds a local object in memory without inserting it into the cache or persistence.
- `object_publish()` inserts a locally constructed object into the cache and persistence. It requires the object to remain unpublished and constructing.
- `object_new()` is the convenience wrapper that constructs and immediately publishes.
- `object_new_from()` parses text, checks for a duplicate UID, then publishes through `add_to_cache_and_persist()`.
- `onn_get_from_cache()` first checks the in-memory cache; on a miss it loads persisted text, parses it and inserts the object into the cache. A restored local object is then activated through the normal API, which queues its evaluator; a remote replica is already live from its `Devices` metadata and is not evaluated locally.
- `find_object()`, used by linked property traversal, creates and caches/persists a remote shell when a referenced UID is not yet known locally.
- The ONP receive path parses network text with `object_from_text()` and passes the result to `onn_recv_object()`. A first-seen incoming object is inserted into the cache; later versions are merged into the existing replica.

Local construction and publication are now separate ONN operations, and response helpers are seeded with their owner metadata and initial Notify link before publication. This separation does not yet make publication part of the owner's transaction: helper publication and registry-link mutation can still succeed or fail independently. Staging both until the owner's outer transaction commits remains outstanding.

### Linked reads and unrestricted cache access

Nested property traversal is already the ONN observation mechanism. A linked path can resolve a UID through `find_object()`; ordinary traversal establishes a Notify subscription and, for remote objects, requests observation through ONP. The explicit `object_property_peek()` path suppresses those observations.

The existing ONN tests cover ordinary linked-read observation, `peek` not observing its target, and a linked observation surviving a failed nested savepoint (`src/tests/test-onn.c`, around the linked-read tests near lines 1561–1625).

The remaining application-level cache lookups identified in this area were response-helper resolution in `src/ont/responses.c` and the associated paragraph-intent access in `src/ont/user-2d-para-edit.c`. PR #37 migrates both to linked paths and ONN transactions.

PR #32 removes the two UI message call sites. Both use the ONN semantic query `object_path_is_local()` rather than inspecting the `Devices` representation. The API resolves and observes the referenced object internally. `user-2d-editor.c` also reads message text through the `viewing:text` linked path. The ONN regression test verifies that the locality query identifies both local and remote linked objects and observes each target.

PR #33 removes the paragraph evaluator's intent-object cache lookup. The evaluator now reads the intent's merge base, desired text and base version through the ONN-provided `Alerted` path. The paragraph already subscribes to that intent through its `Notifying` relationship, which delivers the alert; the evaluator no longer needs a separate object pointer. The version-age helper also supports linked paths, with a test confirming ordinary linked-path observation.

PR #34 removes the generic edit helper's target cache lookup. Generic edit APIs now take a root object and linked target path, read UID and `Ver` through ONN, and therefore establish the target observation before building the same compare-and-set edit rule. UI operations pass `viewing`, `inventory`, or a nested linked/list path. The test driver exercises the API through its own linked target.

All six ONN path-pair wrappers now validate the complete combined path and return a neutral failure result rather than silently reading a truncated path; regression tests cover each wrapper, including null inputs. PR #33 reads the `Alerted` intent fields through ordinary linked property paths. PR #34 reads target `UID`/`Ver` and nested `is` metadata through path-pair calls. PR #35 resolves paragraph UI target UIDs from the root link value without creating a UID-only observation; subsequent text and version reads traverse the linked target and establish the required Notify subscription. PR #37 completes the response-helper read migration: response lookups produce a `responses:<key>` path, property reads traverse that path, and `object_transaction_linked()` resolves and observes the target before applying its transaction. Test-only cache lookups remain permitted.

There are also uses that belong to ONN internals or explicit startup/restore paths, including UID existence checks during creation, linked-path resolution, locality/shell helpers, evaluator dispatch, network receive/merge, and initial restoration in `src/ont/onx-u.c` and board-specific `onx.c` files. Those should be classified explicitly rather than mechanically replaced.

This is a source-level call-site map, not yet a final allow-list. In particular, `onn_get_from_cache()` is more than a memory lookup: it can load an object from persistence and cache it.

### Mutation and transaction authority

The property mutation API family funnels through `object_property_edit()` or related guarded helpers. Live objects now reject direct property mutation regardless of their Notify list; only constructing objects and transaction shadows accept the direct property mutation APIs.

`object_transaction()` authorises a live target only when it is the active evaluator's own object or an evaluator-less helper whose local `Sub-Of` metadata names that evaluator. `Sub-Of` is the explicit ownership declaration; ONN does not traverse the owner's property graph to validate its links. The caller is responsible for linking the helper where the evaluator needs to find or observe it. Evaluator identity is compared by UID so transaction shadows and nested savepoints retain the same authority. Unowned and cross-owner targets are rejected.

The evaluator stack records the live object currently being evaluated, while callbacks receive a transaction shadow. Mutation authority is bound to the top active evaluator's target UID, so the original object and its transaction shadows share identity without allowing an outer evaluator frame to retain authority during a nested evaluator run. An active-transaction stack also rejects a second outer transaction on the same UID while its current callback is still running; nested savepoints on the transaction shadow remain valid.

The local metadata setters `object_set_evaluator()`, `object_set_cache()` and `object_set_persist()` are privileged ONN control-plane operations, not ordinary property mutations. They operate on canonical object pointers in either the constructing or live phase, reject transaction shadows, and apply immediately outside evaluator transaction commit/rollback. Changes to published objects queue persistence of the updated metadata.

Existing ONN tests cover transaction commit/rollback, nested savepoints, linked observations during savepoints, evaluator abort semantics, and local metadata setter behaviour on canonical objects versus transaction shadows. The current branch adds tests for live unobserved objects, self-mutation, cross-object rejection at both outer and nested transaction depths, detached-helper authority via `Sub-Of`, and persistence/network treatment of `Sub-Of`.

### Direct mutation call-site classification

The production mutation call-site review found these broad groups:

- Startup/build-time graph seeding: `src/ont/onx-u.c`, the board-specific `onx.c` files for the Moon and i-remote builds, and the Nordic dongle startup hook. These writes populate newly created application/device objects before normal operation.
- Evaluator-owned writes: `src/ont/para-evaluators.c`, `src/ont/logic-evaluators.c`, `src/onp/logic-evaluators.c`, and the board-specific `io-evaluators.c` files predominantly mutate the evaluator's supplied object. The user UI evaluator mutates its own transaction shadow; its helper functions currently obtain that shadow through the temporary global `user` rebinding described below.
- UI helper writes: `src/ont/user-2d-edit.c` and `src/ont/user-2d-para-edit.c` update generic edit-rule and paragraph-intent objects through `object_transaction()`. `src/ont/responses.c` creates response objects and updates the responses registry. These are the principal production cases that need explicit helper ownership under the proposed model.
- Construction-time object seeding: `src/ont/user-2d.c` creates new list items/paragraphs, assigns evaluators and seeds initial properties before scheduling their evaluator.
- Tests: `src/tests/test-onn.c`, `src/tests/test-rules.c` and `src/tests/test-para-editor.c` exercise transaction patterns through test drivers. The rule and paragraph drivers use constructing objects for fixture setup; `test-onn.c` separately exercises the live-object authority restrictions.

No additional production path that writes an unrelated evaluator-bearing object was found in this pass. The current branch enforces the same-object rule centrally and gives evaluator-less local helpers a separate `Sub-Of` ownership check. This remains a source-level call-site classification, not a substitute for the platform test suites.

### Global application object pointers

`src/ont/onx-u.c` defines the global `object* user`, exported by `src/ont/onx-u.h`.

The `user` pointer is not merely a convenient cache of the user object. `evaluate_user_2d()` temporarily rebinds it to the evaluator's transaction shadow while the UI evaluator runs, then restores the previous pointer. Several `user-2d*.c` helpers rely on this implicit evaluator context. Removing the global therefore needs a deliberate way to pass or obtain the current user shadow; replacing reads with a UID lookup alone will not preserve write behaviour.

The global `responses` pointer has been removed. Startup keeps its construction reference local to `init_onx()`; subsequent application lookups and test helper lookups resolve the registry through the user's `responses` link. Tests retain a function-local registry pointer for direct assertions. Startup still records the registry UID on the user and in the `uid-0` configuration object, and assigns its local ownership through `Sub-Of`.

## Stages

**Stage 1 — inventory and baseline review: complete.** The audit has classified the current cache access, construction, mutation and evaluator-transaction call sites. Existing tests cover direct mutation before observation, transaction commit/rollback, nested savepoints, linked-read observation and `peek`. The current branch adds lifecycle-aware direct-mutation rejection, active-evaluator target checks and initial helper ownership enforcement; platform validation and transactional helper publication remain outstanding.

### 1. Inventory and baseline tests

- Complete the production-use inventory for `onn_get_from_cache()`, direct mutation APIs, object creation, restoration and remote-replica creation.
- Identify all uses of the global `user` and `responses` pointers, including the temporary rebinding to the user evaluator shadow.
- Map transaction, nested-savepoint and object-publication behaviour.
- Confirm which existing tests already protect linked reads, peek semantics, savepoints and direct mutation before observation.
- Add any missing baseline tests that can be expressed against current APIs without prematurely enforcing the new policy.

**Exit condition:** the relevant call sites and existing behaviours are understood, and baseline tests cover the invariants that can be tested before introducing lifecycle state.

### 2. Explicit object lifecycle

- Introduce a per-object constructing/live state and a one-way activation operation.
- Newly created local objects begin in the constructing state.
- Restored persisted objects and remotely received replicas must be live; they must not become permissive merely because they are being loaded.
- Route explicit activation and local persistence restoration through the same evaluator-scheduling path. Identical pending requests are coalesced, so startup may make the request unconditionally.
- Keep remote replicas live without running their evaluators locally.
- Resolve how construction interacts with cache publication, persistence and rollback.

**Progress:** PR #30 introduced the local-only `live` flag and public `object_activate()` / `object_is_live()` API. PR #31 routes production construction boundaries through activation: the common UI graph, Moon and i-remote graphs, dynamically created UI objects and response objects are activated after their initial properties/evaluator metadata are set. The device object is created by ONN in the constructing state unless `Cache: keep-active` persistence restores it during `onn_init()`, in which case `onn_get_from_cache()` activates it immediately. For application graphs keyed by `uid-0`, startup seeds and activates the device only in the fresh-graph branch; the restored-graph branch relies on keep-active restoration. Device-only dongle startup seeds and activates the device only when it is not already live. Persisted local objects, including the local device object, are live immediately when restored; remote replicas remain live without local evaluation. Repeated activation or startup evaluator requests are safe because identical pending notifications are coalesced. `object_activate_with_data()` supports a caller-supplied event payload. This still does not change read or mutation permissions.

**Exit condition:** lifecycle transitions are explicit and tested, including restored and remote objects.

### 3. Read discipline

- Migrate production cache lookups to linked property paths, or to the explicit ONN `peek` API where observation is deliberately unwanted.
- Ensure normal linked reads establish observations for the objects traversed by multi-hop paths.
- Restrict `onn_get_from_cache()` to ONN internals, initialisation and tests, with enforcement and regression tests.
- Check that the migration does not accidentally suppress required Notify subscriptions or introduce unwanted ones.

**Progress:** PR #32 migrates UI message locality and text reads to linked ONN paths. PR #33 migrates paragraph-intent reads through the `Alerted` linked path. PR #34 migrates generic edit target metadata and nested UI `is` reads to path-pair calls. PR #35 migrates paragraph UI target text/version reads for submission, reconciliation and view handling to linked paths, while resolving target UIDs directly from the root link without a redundant UID-only observation. PR #36 adds owner-bound helper mutation through `Sub-Of`. PR #37 adds `object_transaction_linked()` and moves response-helper lookup, reads and mutations onto linked paths. The known application-level `onn_get_from_cache()` response-helper lookups are removed; ONN internals, startup/restore paths and tests still use the cache API.

**Exit condition:** production code no longer uses unrestricted cache lookup outside the declared privileged areas.

### 4. Mutation authority

- Enforce mutation authority centrally through the existing `object_transaction()` path rather than introducing a parallel family of setters.
- In the live phase, an evaluator may mutate its own object, but not an unrelated live object.
- Add direct tests of `object_transaction()` for unauthorised targets, including nested-transaction attempts to bypass the rule.
- Preserve construction/test privileges explicitly rather than relying on the current empty-Notify exception.

**Progress:** The current branch replaces the empty-Notify exception with a live-phase guard. `object_transaction()` checks the top active evaluator's local target UID, or an evaluator-less local helper's `Sub-Of` owner. The tests cover a live object with no Notify subscribers, owner self-mutation, reentrant outer-transaction rejection, cross-evaluator and cross-helper rejection (including nested savepoint attempts), and a detached helper authorised by its `Sub-Of` declaration.

**Exit condition:** unauthorised direct and nested mutations are rejected, with authorised self-mutation still working and existing Linux, Dongle and Tab5 suites passing.

### 5. Helper ownership and mutation

- Add persisted `Sub-Of` metadata for helper objects, managed through ONN APIs.
- `Sub-Of` always identifies the direct evaluator-owner, not an intermediate helper.
- A helper must not have an evaluator of its own.
- Allow an evaluator to mutate its own helper objects, but no other evaluator's helpers.
- Keep the owner's inverse/reference link as an ordinary lower-case application property (for example, `user:responses`), not ONN metadata.
- Construct helpers unpublished, seed their direct `Sub-Of` owner and initial `Notifying` metadata, publish them, then update the owner's registry through `object_transaction_linked()`.
- Keep helper publication and registry mutation as separate ONN operations. They are not rolled back with a later owner-evaluator abort; a published helper and its mapping remain available for reuse.
- Do not add general transaction staging, object cloning or nested staged-savepoint machinery to make this lifecycle atomic.
- Test owner authority, linked registry updates and reuse after an owner-evaluator abort.

**Progress:** PR #36 adds persisted local-only `Sub-Of` metadata and ONN getter/setter APIs. The responses registry is evaluator-less and owned by the user object; response helpers are assigned to the same owner. `Sub-Of` alone determines helper transaction ownership; callers are responsible for placing helpers in the owner's linked object graph where required. PR #37 lets the active evaluator resolve and transact on owned helpers through linked paths, without application-level cache lookups. PR #38 separates local construction from publication and seeds response-helper ownership/Notify metadata before publishing. The established lifecycle publishes the helper first, then commits its registry mapping through `object_transaction_linked()`. These are separate operations: a completed helper and mapping can survive a later owner-evaluator abort and be reused. A failure between publication and registry insertion can leave an unmapped helper. This non-atomic lifecycle is intentional; generic ONN transaction staging and helper cloning are not planned.

**Exit condition:** helpers can be created and mutated by their declared owner, while cross-owner mutation is rejected; callers maintain the required object links and helper publication/registry effects are explicitly independent of owner-evaluator rollback.

### 6. Remove global object pointers

**Progress:** The global `responses` pointer has been removed from startup and test interfaces. Startup retains a local construction reference, and subsequent lookups traverse the user's `responses` link. The global `user` pointer and its temporary evaluator-shadow rebinding remain outstanding.

- Replace the global `object* user` and `object* responses` with ordinary object links.
- Migrate all consumers and remove the globals and their special handling.
- Preserve access to the active user evaluator shadow without a process-global pointer.
- Verify persistence, replication and startup behaviour after the migration.

**Exit condition:** no production dependency remains on the globals; all three test suites pass.

## Design agreements and open questions

Agreed direction:

- No device-wide/global bootstrap permission mode is proposed. The relevant distinction is per-object constructing versus live.
- Restored and remote objects are live.
- `Sub-Of` points directly to the evaluator-owner, even when the helper is linked through another helper. It declares ownership only; the caller is responsible for linking the helper into the appropriate object graph.
- The existing `object_transaction(target, callback, context)` API remains the mutation entry point; enforce policy centrally rather than adding a second helper-setter family.
- Response helpers use the simple eager lifecycle: construct unpublished, seed `Sub-Of` and `Notifying`, publish, then update the registry through `object_transaction_linked()`. Helper publication and registry mutation are separate commits and are not rolled back with a later owner-evaluator abort. Do not introduce generic ONN staging or cloning machinery for this case.
- Construction/test privileges should be explicit. The empty-Notify mutation exception is not the intended long-term policy.

Questions to resolve against implementation:

- The policy for local metadata setters such as `object_set_evaluator()`, `object_set_cache()` and `object_set_persist()` once objects are live; these remain separate from property mutation authority.
- `object_new()` remains an eager convenience wrapper, while `object_new_unpublished()` and `object_publish()` expose the separate steps. Decide whether deferred publication is needed only for helpers created inside evaluator transactions, and how publication can be coordinated atomically with the owner's registry update. A persisted constructing object is intentionally restored as live.
- How helper creation, Sub-Of assignment and owner-link publication can be staged together until the owner's outer transaction commits.
- How local-only `Sub-Of` metadata should be validated against restored ownership graphs and migration failures.
