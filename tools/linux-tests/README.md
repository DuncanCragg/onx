# Linux host test runner

Run all shared regression suites from the repository root:

```sh
./tools/linux-tests/run.sh
```

Run the same suite with AddressSanitizer and UndefinedBehaviourSanitizer:

```sh
SANITIZE=1 ASAN_OPTIONS=detect_leaks=0 ./tools/linux-tests/run.sh
```

The runner covers the list, property, value, database, chunk-buffer, ONN, ONR rule and paragraph-editor tests in one process. It compiles the production implementations. The host support file replaces hardware-facing services (radio, timing, logging, random UID generation and critical sections) and supplies an in-memory flash backend for ONN persistence. The database tests use their own in-memory NOR-flash test backend.

This is a focused Linux regression harness, not a replacement for ESP-IDF or Nordic firmware builds. Host stubs do not test radio or device behaviour.
