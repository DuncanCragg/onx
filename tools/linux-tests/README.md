# Linux host test runners

Run the ONR rule and paragraph-intent regression suite from the repository root:

```sh
./tools/linux-tests/run.sh
```

Run the core list, property, value and ONN regression suite separately:

```sh
bash tools/linux-tests/run-core.sh
```

Run either runner with AddressSanitizer and UndefinedBehaviourSanitizer:

```sh
SANITIZE=1 ASAN_OPTIONS=detect_leaks=0 ./tools/linux-tests/run.sh
SANITIZE=1 ASAN_OPTIONS=detect_leaks=0 bash tools/linux-tests/run-core.sh
```

Both runners compile the production implementations. The host support file replaces hardware-facing services (radio, timing, logging, random UID generation and critical sections) and supplies an in-memory flash backend for ONN persistence. The core runner is deliberately separate because the ONN suite exercises global cache, evaluator, notification and persistence state.

These are focused Linux regression harnesses, not replacements for ESP-IDF or Nordic firmware builds. Host stubs do not test radio or device behaviour.
