# ONN object-model migration roadmap

**Baseline:** `main` at `14f67d57fea3039420fe3903dabe80720d15dcb4` (29 December 2026).

## Goal

Move ONN towards an explicit object lifecycle and clear read/write authority. Make changes in small, reviewable steps, keeping the repository working throughout.

## Working approach

- Work in small PR-sized increments.
- Keep the Linux, Dongle and Tab5 test suites passing as behaviour changes.
- Add regression tests before or alongside changes.
- Preserve existing behaviour until a replacement policy is understood and ready.
- Do not merge without explicit instruction. Prefer squash merges.
- Treat this roadmap as a working plan, not an immutable specification; inspect current code before finalising design details.

## Current implementation

### Object lifecycle and publication

Each object has local-only constructing/live and published state, separate from its wire properties. Newly created local objects begin in the constructing state. They become live through explicit activation; local objects restored from persistence and remote replicas are live.

The construction API separates creating an object from making it visible to ONN:

- `object_new_unpublished()` creates a local object without putting it in the cache or persistence.
- `object_publish()` publishes an unpublished, still-constructing object.
- `object_new()` is the convenience operation that constructs and publishes immediately.
- `object_activate()` makes a published object live and requests its evaluator to run. Repeated identical pending requests are coalesced.
- Restored local objects are activated during restoration. Remote replicas are live but are not evaluated locally.

The ONP receive path parses incoming objects and passes them to ONN. A first-seen object is added to the cache; later versions are merged into the existing replica. A missing UID reached through a linked property path can be represented initially by a remote shell.

### Linked reads and cache access

Linked property traversal is the normal application-level way to reach another object. It follows UID-valued properties and establishes Notify relationships along the path. For remote objects, this also drives the ONP observation exchange. The explicit `object_property_peek()` family reads without creating those observations.

The known production application lookups that formerly used the cache directly have been migrated to linked paths. This includes UI message data, paragraph intent data, generic edit targets and response helpers. `object_transaction_linked()` resolves a linked target, establishes the normal observations and applies the transaction there. Path-pair APIs validate the complete combined path and fail closed for invalid or overlong paths.

The unrestricted `onn_get_from_cache()` function is now private to `src/onn/onn.c`. It is not an application API: besides checking the in-memory cache, it can load an object from persistence. Tests use the explicitly test-only `onn_test_get_object()` interface, and the Linux test runner checks that this test interface is not used by production code. ONN still uses its private lookup for internal work such as UID existence checks, linked-path resolution, evaluator dispatch and persistence/network handling. Startup and restore code also use dedicated ONN accessors where appropriate, including `onn_local_root()`.

### Mutation and transaction authority

Direct property edits are allowed while an object is constructing. Once it is live, ordinary edits must go through `object_transaction()`.

For a live target, a transaction is authorised when the target is the active evaluator's own object, or when it is an evaluator-less local helper whose `Sub-Of` metadata names that evaluator. Evaluator identity is compared by UID, so the canonical object and its transaction shadows share authority. Nested transactions are savepoints; a nested evaluator does not inherit the outer evaluator's authority. Unowned and cross-owner live targets are rejected.

`Sub-Of` is a persisted, local-only declaration of the helper's direct evaluator-owner. It does not prove that the helper is reachable through the owner's property graph; the caller is responsible for linking it where it needs to be found or observed. The ownership check compares the declaration with the active evaluator's UID. Restored `Sub-Of` metadata is treated as local metadata and is not validated by loading the complete owner graph.

The local metadata setters `object_set_evaluator()`, `object_set_cache()` and `object_set_persist()` are privileged ONN control-plane operations. They work on canonical object pointers, not transaction shadows, apply immediately rather than participating in evaluator commit/rollback, and persist changes to published objects.

### Helper lifecycle

Response helpers follow a deliberately simple, non-atomic lifecycle: construct unpublished, seed `Sub-Of` and initial `Notifying` metadata, publish the helper, then update the owner's registry through `object_transaction_linked()`.

Helper publication and registry mutation are separate operations. A published helper and a completed registry mapping survive a later owner-evaluator abort and can be reused. A failure between publication and registry insertion can leave an unmapped helper. Generic transaction staging, helper cloning and atomic publication/registry updates are not planned.

### Application evaluator context

The global `responses` object pointer has been removed. Startup keeps a local construction reference; subsequent application access follows the user's `responses` link.

The global `user` object pointer has also been removed. The UI evaluator keeps its current transaction shadow in a file-local context, exposed to its helper functions through `user()`. That accessor returns the evaluator's shadow while the user evaluator is running, rather than requiring helpers to perform a UID lookup that would lose transaction-shadow mutation authority.

### Local-root network boundary

The local root has the reserved UID `uid-0`, exposed through `onn_local_root()`. ONP rejects incoming observation/object traffic directed at that UID and prevents the local root being sent as an ordinary remote object. Linux tests exercise the local-root ingress/egress boundary.

The Linux ONP harness also compiles the real ONP implementation against a fake serial transport. Tests cover basic OBS/UID exchange, malformed packets, object version updates and the resulting outbound notification path.

### Read-authority diagnostics

PR #49 added a central, compile-time opt-in diagnostic for direct property reads. It checks ordinary property reads and the `Ver`, `Timer` and `Devices` fast paths. It allows reads of the active evaluator's own object, its declared helpers, objects reached during linked-path traversal, objects still being constructed, the local root, and UID values. Evaluator shadows are matched to their canonical object by UID.

The former global internal-access switch was removed. Public device-classification helpers use the checked property API; ONN's own receive and restoration code uses a private raw property accessor for its internal classification work. The diagnostic reports suspicious reads but does not block them. It is disabled by default, so device logs can be gathered with it enabled before deciding which cases represent genuine application-level violations.

## Completed stages

**1. Inventory and baseline review — complete.** Production cache access, direct mutation, object creation/restoration, evaluator transactions and publication paths have been reviewed. The relevant baseline behaviours have regression coverage.

**2. Explicit object lifecycle — complete.** Per-object constructing/live state, publication and activation are implemented. Restored local objects and remote replicas enter the live phase; remote replicas are not evaluated locally.

**3. Linked read discipline and cache boundary — complete.** Known production application cache lookups have been migrated to linked paths or explicit peek APIs. The cache lookup implementation is private to ONN, with test-only access separated and checked by the Linux test runner. Linked-path observation behaviour and path-pair validation have regression tests.

**4. Live-object mutation authority — complete.** Live mutation is routed through evaluator transactions. The active evaluator can mutate its own object, while unrelated live objects are rejected. Nested savepoints, re-entrancy and the separate privileged metadata setters are covered by tests.

**5. Helper ownership and mutation — complete.** Persisted `Sub-Of` ownership and `object_transaction_linked()` support owner-bound helper transactions. The intentionally non-atomic helper publication/registry lifecycle is documented and tested, including reuse after an owner-evaluator abort.

**6. Remove global application object pointers — complete.** The global `responses` pointer and global `user` pointer have been removed. The user evaluator's transaction shadow is available through the scoped `user()` accessor.

**7. Local-root ONP boundary and protocol tests — complete.** The reserved local-root UID is protected at the ONP boundary, with Linux tests for root traffic and basic OBS/UID exchange.

**8. Read-authority diagnostic — implemented; audit remains open.** The opt-in diagnostic is in place. The remaining task is to examine real device logs and decide which direct reads should be replaced with linked reads, treated as legitimate internal access, or eventually rejected.

## Design agreements

- No device-wide bootstrap permission mode is planned. The relevant lifecycle distinction is per object: constructing versus live.
- Restored local objects and remote replicas are live.
- `Sub-Of` names the direct evaluator-owner, even when a helper is linked through another helper. It declares ownership; it does not validate graph reachability.
- The existing `object_transaction(target, callback, context)` API remains the mutation entry point.
- Response helpers use the simple eager, non-atomic lifecycle described above. Do not add generic ONN staging or cloning machinery for this case.
- The local metadata setters are privileged control-plane operations on canonical object pointers, outside evaluator transaction commit/rollback.
- Restored `Sub-Of` metadata is not validated by loading owner graphs. An orphan declaration does not by itself authorise a transaction; the active evaluator UID must still match it.

## Outstanding issues

### 1. Read authority: decide what direct reads should be allowed

Application evaluators should normally read their own object, their declared helpers, or other objects by following links in the object graph. A direct pointer-based read of an unrelated object bypasses that model and may also bypass the expected observation relationship.

The new diagnostic identifies these direct reads but deliberately does not stop them. The next step is to review logs from real devices, distinguish genuine application reads from legitimate ONN control-plane work, and then decide which cases should be migrated to linked paths and whether any remaining cases should be blocked.

### 2. Construction-time mutation: define who may edit objects before they go live

A newly created object must be seeded with its initial properties and metadata before it is activated. The current constructing state permits direct property edits, and transaction access to constructing objects is broader than the owner-restricted rule used for live objects. This supports startup and test-fixture setup, but it also means construction is currently a privileged phase with few restrictions.

The policy decision is whether that broad construction privilege is acceptable, or whether construction should be restricted to the code that creates and initialises the object. Any tighter rule must still support legitimate startup graph creation and test setup.

### 3. Local-root integrity: check what happens when the saved root is wrong

The network boundary prevents another device from introducing or observing an object using the reserved local-root UID. That protects normal ONP traffic, but it does not prove that an object loaded from local persistence under that UID is actually a valid local root.

A damaged, stale or otherwise incorrect persisted entry could still be returned by `onn_local_root()`. The remaining work is to decide what integrity checks belong on local-root restoration, and whether an invalid entry should be rejected, repaired or replaced.
