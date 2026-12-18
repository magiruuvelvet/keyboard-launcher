# Code conventions

Conventions that the build system or compiler does not enforce.

## General

- Run `clang-format` on changed files before committing.
- Run clang sanitizers on non-trivial changes.

## Qt and QML

- Qt is used only in `src/ui`. Code outside this module must not include Qt headers or link against Qt.
- QML is purely declarative. ECMAScript/JavaScript is banned in QML files: no functions, no imperative signal handlers, no logic in property bindings beyond plain property references. All logic lives in C++. The test suite only covers some of these violations.
- `QtQuick.Controls` is not used.
- Implicit `var` is banned. Data crossing from C++ to QML is an explicit `Q_GADGET` struct with typed properties, never `var`, `QVariant`, `QVariantMap` or `QVariantList`.
- Text metrics are measured on QML `Text` items and read back by C++, which does the arithmetic. Text layout in C++ only approximates what a `Text` renders. Sizes go back to QML as integers rounded up.
- AOT compilation is mandatory. Every QML file is part of the `qt_add_qml_module` and must compile to C++. Loading external QML files at runtime is out of scope.

## Tests

A test is a permanent guard against regressions. It has to trace to a specified contract, including its boundary cases, or to a bug that actually happened. Tests that check what the compiler or an existing test already guarantees, that read back trivial values, or that only show the code runs are not accepted.

Existing tests that violate these guidelines are to be ignored and should be removed/fixed instead over time.
