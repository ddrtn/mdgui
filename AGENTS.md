# Repository Guidelines

## Project Structure

The application uses C++20 and Qt 6 Widgets without a web engine. Sources are
grouped by responsibility under `src/`: `app/`, `document/`, `editor/`, `preview/`,
`workspace/`, and `export/`. Tests use Qt Test under `tests/`, with sample documents
in `tests/fixtures/`. The development plan is `../DEVELOPMENT_PLAN.md`.

## Build and Test

This host is an old Intel Atom netbook. **All compilation and tests must use one
job.** Keep generated artifacts in `../mdgui-build/`, outside the source tree.
From this directory:

```sh
cmake -S . -B ../mdgui-build -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build ../mdgui-build --parallel 1
ctest --test-dir ../mdgui-build --parallel 1 --output-on-failure
../mdgui-build/mdgui
```

Never use unrestricted parallel builds, `-j` without an explicit `1`, or CPU-based
job counts. Prefer low-overhead widgets and debounce expensive preview updates.

## Implementation Conventions

Use 4-space indentation and the checked-in `.clang-format`. Classes use PascalCase;
methods and variables use camelCase; private fields use the `m_` prefix. Prefer
Qt ownership for GUI objects and RAII for other resources. Keep file operations,
document state, and conversion separate from window actions.

The Markdown source is authoritative. Never save a document by converting its
preview back into Markdown. Switching display modes must preserve text and undo
history. File and layout writes must be atomic; external edits require conflict
handling. Changing sibling order must not move files on disk.

## Verification

Use Qt Test and CTest for data preservation, syntax states, and mode switching.
Run GUI tests with the offscreen Qt platform in environments without a display.
Add regression tests for behavior changes, and record completed plan tasks only
after checking their acceptance criteria. Document limitations and verification
results in the project README.

## Commit Convention

Commit completed, verified changes with concise Russian subjects and Russian
descriptions when needed. Use the past tense in both, describing what was done:
`Добавлена панель превью`, `Исправлено отображение пустого файла`.
Keep commits focused; do not commit unfinished work.
Do not push unless explicitly requested by the user.
