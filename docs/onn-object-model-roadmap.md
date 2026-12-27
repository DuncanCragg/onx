# ONN object-model migration roadmap

**Baseline:** `main` at `eabc5b11f2f2b7d80f4e978abd91b21715e480c2` (26 December 2026).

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

The `object` structure in `src/onn/onn.c` now has a local-only constructing/live state alongside its wire properties, local metadata (including evaluator, cache, persist and timer), and borrowed transaction context. Newly created local objects start constructing; activation is explicit, while persisted local objects are activated during restoration.

Creation and loading currently publish objects immediately:

- `object_new()` builds a local object through `object_new_with_uid()`, which calls `add_to_cache_and_persist()`.
- `object_new_from()` parses text, checks for a duplicate UID, then also calls `add_to_cache_and_persist()`.
- `onn_get_from_cache()` first checks the in-memory cache; on a miss it loads persisted text, parses it and inserts the object into the cache. A restored local object is then activated through the normal API, which queues its evaluator; a remote replica is already live from its `Devices` metadata and is not evaluated locally.
- `find_object()`, used by linked property traversal, creates and caches/persists a remote shell when a referenced UID is not yet known locally.
- The ONP receive path parses network text with `object_from_text()` and passes the result to `onn_recv_object()`. A first-seen incoming object is inserted into the cache; later versions are merged into the existing replica.

Consequently, lifecycle activation cannot simply be added as a flag to `object_new()`: construction and publication are currently coupled. Staging a newly created helper until its owner's outer transaction commits will require separating those operations.

### Linked reads and unrestricted cache access

Nested property traversal is already the ONN observation mechanism. A linked path can resolve a UID through `find_object()`; ordinary traversal establishes a Notify subscription and, for remote objects, requests observation through ONP. The explicit `object_property_peek()` path suppresses those observations.

The existing ONN tests cover ordinary linked-read observation, `peek` not observing its target, and a linked observation surviving a failed nested savepoint (`src/tests/test-onn.c`, around the linked-read tests near lines 1561–1625).

The production application-level uses still requiring individual treatment are:

- `src/ont/responses.c`: resolves response helpers through the registry. The current branch assigns these evaluator-less objects to the user evaluator via `Sub-Of`, which is the ownership declaration used for transaction authority.
- `src/ont/user-2d-para-edit.c`: paragraph targets are now resolved through caller-supplied linked paths; its response-intent lookup is part of the response/helper registry work above.

PR #32 removes the two UI message call sites. Both use the ONN semantic query `object_path_is_local()` rather than inspecting the `Devices` representation. The API resolves and observes the referenced object internally. `user-2d-editor.c` also reads message text through the `viewing:text` linked path. The ONN regression test verifies that the locality query identifies both local and remote linked objects and observes each target.

PR #33 removes the paragraph evaluator's intent-object cache lookup. The evaluator now reads the intent's merge base, desired text and base version through the ONN-provided `Alerted` path. The paragraph already subscribes to that intent through its `Notifying` relationship, which delivers the alert; the evaluator no longer needs a separate object pointer. The version-age helper also supports linked paths, with a test confirming ordinary linked-path observation.

PR #34 removes the generic edit helper's target cache lookup. Generic edit APIs now take a root object and linked target path, read UID and `Ver` through ONN, and therefore establish the target observation before building the same compare-and-set edit rule. UI operations pass `viewing`, `inventory`, or a nested linked/list path. The test driver exercises the API through its own linked target.

All six ONN path-pair wrappers now validate the complete combined path and return a neutral failure result rather than silently reading a truncated path; regression tests cover each wrapper, including null inputs. PR #33 reads the `Alerted` intent fields through ordinary linked property paths. PR #34 reads target `UID`/`Ver` and nested `is` metadata through path-pair calls. PR #35 resolves paragraph UI target UIDs from the root link value without creating a UID-only observation; subsequent text and version reads traverse the linked target and establish the required Notify subscription. It retains explicit length checks where an absent property must remain distinct from an invalid overlong path. The remaining application-level cache lookup is response-object resolution, whose returned helper object is also mutated and therefore belongs with the helper-ownership work.

There are also uses that belong to ONN internals or explicit startup/restore paths, including UID existence checks during creation, linked-path resolution, locality/shell helpers, evaluator dispatch, network receive/merge, and initial restoration in `src/ont/onx-u.c` and board-specific `onx.c` files. Those should be classified explicitly rather than mechanically replaced.

This is a source-level call-site map, not yet a final allow-list. In particular, `onn_get_from_cache()` is more than a memory lookup: it can load an object from persistence and cache it.

### Mutation and transaction authority

The property mutation API family funnels through `object_property_edit()` or related guarded helpers. Live objects now reject direct property mutation regardless of their Notify list; only constructing objects and transaction shadows accept the direct property mutation APIs.

`object_transaction()` authorises a live target only when it is the active evaluator's own object or an evaluator-less helper whose local `Sub-Of` metadata names that evaluator. `Sub-Of` is the explicit ownership declaration; ONN does not traverse the owner's property graph to validate its links. The caller is responsible for linking the helper where the evaluator needs to find or observe it. Evaluator identity is compared by UID so transaction shadows and nested savepoints retain the same authority. Unowned and cross-owner targets are rejected.

The evaluator stack records the live object currently being evaluated, while callbacks receive a transaction shadow. Mutation authority is bound to the top active evaluator's target UID, so the original object and its transaction shadows share identity without allowing an outer evaluator frame to retain authority during a nested evaluator run. An active-transaction stack also rejects a second outer transaction on the same UID while its current callback is still running; nested savepoints on the transaction shadow remain valid.

The local metadata setters `object_set_evaluator()`, `object_set_cache()` and `object_set_persist()` are separate from ordinary property mutation and reject calls on transaction shadows. They will need an explicit policy under the lifecycle model.

Existing ONN tests cover transaction commit/rollback, nested savepoints, linked observations during savepoints, and evaluator abort semantics. The current branch adds tests for live unobserved objects, self-mutation, cross-object rejection at both outer and nested transaction depths, detached-helper authority via `Sub-Of`, and persistence/network treatment of `Sub-Of`.

### Direct mutation call-site classification

The production mutation call-site review found these broad groups:

- Startup/build-time graph seeding: `src/ont/onx-u.c`, the board-specific `onx.c` files for the Moon and i-remote builds, and the Nordic dongle startup hook. These writes populate newly created application/device objects before normal operation.
- Evaluator-owned writes: `src/ont/para-evaluators.c`, `src/ont/logic-evaluators.c`, `src/onp/logic-evaluators.c`, and the board-specific `io-evaluators.c` files predominantly mutate the evaluator's supplied object. The user UI evaluator mutates its own transaction shadow; its helper functions currently obtain that shadow through the temporary global `user` rebinding described below.
- UI helper writes: `src/ont/user-2d-edit.c` and `src/ont/user-2d-para-edit.c` update generic edit-rule and paragraph-intent objects through `object_transaction()`. `src/ont/responses.c` creates response objects and updates the responses registry. These are the principal production cases that need explicit helper ownership under the proposed model.
- Construction-time object seeding: `src/ont/user-2d.c` creates new list items/paragraphs, assigns evaluators and seeds initial properties before scheduling their evaluator.
- Tests: `src/tests/test-onn.c`, `src/tests/test-rules.c` and `src/tests/test-para-editor.c` exercise transaction patterns through test drivers. The rule and paragraph drivers use constructing objects for fixture setup; `test-onn.c` separately exercises the live-object authority restrictions.

No additional production path that writes an unrelated evaluator-bearing object was found in this pass. The current branch enforces the same-object rule centrally and gives evaluator-less local helpers a separate `Sub-Of` ownership check. This remains a source-level call-site classification, not a substitute for the platform test suites.

### Global application object pointers

`src/ont/onx-u.c` defines `object* user` and `object* responses`; `src/ont/onx-u.h` exports them.

The `user` pointer is not merely a convenient cache of the user object. `evaluate_user_2d()` temporarily rebinds it to the evaluator's transaction shadow while the UI evaluator runs, then restores the previous pointer. Several `user-2d*.c` helpers rely on this implicit evaluator context. Removing the global therefore needs a deliberate way to pass or obtain the current user shadow; replacing reads with a UID lookup alone will not preserve write behaviour.

The `responses` pointer is used by `src/ont/responses.c` as a registry mapping keys to response UIDs. Startup also records the responses UID on the user and in the `uid-0` configuration object. The current branch creates the registry without an evaluator and assigns it directly to the user evaluator through `Sub-Of`; restored registries have their legacy `eval_default` evaluator cleared.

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

**Progress:** PR #32 migrates UI message locality and text reads to linked ONN paths. PR #33 migrates paragraph-intent reads through the `Alerted` linked path. PR #34 migrates generic edit target metadata and nested UI `is` reads to path-pair calls. PR #35 migrates paragraph UI target text/version reads for submission, reconciliation and view handling to linked paths, while resolving target UIDs directly from the root link without a redundant UID-only observation. The path-pair wrappers now reject null or overlong combined paths rather than silently truncating them. Response-object resolution still uses an application-level cache lookup. PR #36 adds owner-bound helper mutation for these objects, but migrating the lookup itself to an ONN linked path remains outstanding.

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
- Make helper creation, `Sub-Of` assignment and insertion of the owner's link one logical transaction.
- Ensure a helper created during an evaluator transaction is not published, cached or persisted until the outer transaction commits. Rollback must discard the staged helper and all associated metadata/link changes.
- Test ownership, nested transactions and rollback.

**Progress:** The current branch adds persisted local-only `Sub-Of` metadata and ONN getter/setter APIs. The responses registry is now evaluator-less and owned by the user object; response helpers are assigned to the same owner. `Sub-Of` alone determines helper transaction ownership; callers are responsible for placing helpers in the owner's linked object graph where required. This is the initial ownership-enforcement slice only: helper creation, owner metadata assignment and owner-link publication are still separate operations, so rollback can still leave a published helper or registry entry. Staging these operations until the owner's outer transaction commits remains outstanding.

**Exit condition:** helpers can be created and mutated by their declared owner, while cross-owner mutation is rejected; callers maintain the required object links and rollback leaves no published artefacts.

### 6. Remove global object pointers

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
- Construction/test privileges should be explicit. The empty-Notify mutation exception is not the intended long-term policy.

Questions to resolve against implementation:

- `object_new()` still caches and persists a constructing object immediately; this first lifecycle slice does not defer publication. Decide whether ordinary construction should also be unpublished until activation, or whether deferred publication is needed only for helpers created inside evaluator transactions. A persisted constructing object is intentionally restored as live.
- The policy for local metadata setters such as `object_set_evaluator()`, `object_set_cache()` and `object_set_persist()` once objects are live; these remain separate from property mutation authority.
- How helper creation, Sub-Of assignment and owner-link publication can be staged together until the owner's outer transaction commits.
- How local-only `Sub-Of` metadata should be validated against restored ownership graphs and migration failures.
- Which existing metadata setters should be available during construction and which require a dedicated ONN operation once live.
