# Contributing

Search existing issues and pull requests before starting. For changes that affect the FBX-to-USD mapping, describe the FBX property or feature involved, the proposed USD representation, and how to verify the result. [Design policy](docs/DESIGN_POLICY.md) · [Roadmap](docs/ROADMAP.md)

## Build and test

Use the [build instructions](README.md#build-and-install) for CMake or OpenStrata. Run the workspace tests when changing parsing, authoring, registration, or the build. Test new import behavior through the public USD entry points and include numeric expected values where possible. When adding a fixture, use material you can redistribute and document its origin.

Update the [capability matrix](docs/compatibility/CAPABILITY_MATRIX.md) when the supported behavior or its verification changes.

## Formatting

Use `clang-format` 18.1.8 and the repository [configuration](.clang-format). Format the first-party C and C++ files you change. Keep vendored files under `third_party/` in their upstream form.

```sh
clang-format -i path/to/file.cpp path/to/file.h
git ls-files -z -- '*.c' '*.cc' '*.cpp' '*.h' '*.hpp' ':!third_party/**' \
  | xargs -0 clang-format --dry-run --Werror
```

## Pull requests

Explain the change, how you verified it, and any effect on compatibility, tests, or documentation. Contributions are made under the project's [Apache-2.0 license](LICENSE). Project participation follows the [Code of Conduct](CODE_OF_CONDUCT.md).
