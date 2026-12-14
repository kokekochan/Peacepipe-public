# peacepipe_compat

A small, dependency-free (apart from GTest for tests) C++17 compatibility
library for Peace/Equalizer APO/AutoEq configuration files.  It does not use
Qt, access the network, or execute `Include` directives.

## Build

Standalone:

```sh
cmake -S compat -B /tmp/peacepipe-compat-build -DPEACEPIPE_COMPAT_BUILD_TESTS=ON
cmake --build /tmp/peacepipe-compat-build
ctest --test-dir /tmp/peacepipe-compat-build --output-on-failure
```

From a parent CMake project:

```cmake
add_subdirectory(compat)
target_link_libraries(your_target PRIVATE peacepipe::compat)
# Optionally: set(PEACEPIPE_COMPAT_BUILD_TESTS ON) before add_subdirectory.
```

The library target is `peacepipe_compat` (alias `peacepipe::compat`).  Its
public include directory is `compat/include`; include
`<peacepipe/compat.hpp>`.

## Model and parsing

`EqDocument` contains a `SourceFormat`, master `preampDb`, `EqBand` list,
optional `GraphicEqBand` list, Peace channel banks, includes, metadata,
unsupported lines, and diagnostics.  Values are retained without clamping.
Peace speaker banks stay in `EqChannel` objects instead of being flattened
onto the master band list.  Non-EQ and unknown data is preserved in `metadata`
or `unsupported` and generally also produces a diagnostic.

Entry points:

- `parseApo` / `parseEqualizerApo`
- `parseAutoEqParametric`, `parseAutoEqGraphic`, `parseAutoEq`
- `parsePeace`
- `parseAuto` / `detectSourceFormat`
- `parseFile(path)` and `parseFile(path, SourceFormat)`

Malformed preset lines are reported with one-based line numbers in
`EqDocument::diagnostics`; they do not cause exceptions.