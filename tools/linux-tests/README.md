# Linux host test runner

Run from the repository root:

```sh
./tools/linux-tests/run.sh
```

Run with AddressSanitizer and UndefinedBehaviourSanitizer:

```sh
SANITIZE=1 ASAN_OPTIONS=detect_leaks=0 ./tools/linux-tests/run.sh
```

The runner compiles the real ONN object/evaluator implementation, ONR rule evaluator, property/list/value/database code, and the rule and paragraph-intent regression suites. The host support file replaces hardware-facing services (radio, timing, logging, random UID generation and critical sections) and supplies an in-memory flash backend for the real database implementation.

This is a focused Linux regression harness for ONR rules and paragraph semantic-intent tests. It is not a replacement for the ESP-IDF or Nordic firmware builds, and its hardware service stubs do not test radio or device behaviour.
