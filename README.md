# cprot-auto-sdk

Native C++17 project analyzer and integrator for [cprot-sdk](https://github.com/cprot-ae/cprot-sdk).

Scans any C/C++ or C#/.NET project directory, detects critical functions (license checks, authentication, cryptography, validation, key handling), and automatically wires in `CProt Virtual` SDK markers so you can compile your `.exe` or `.dll` and send it for protection right away.

## Build

```bash
clang++ -std=c++17 -O2 sdk.cpp -o sdk
```

Or with CMake:

```bash
cmake -B build && cmake --build build --config Release
```

## Usage

### 1. Preview detected functions (dry-run)

```bash
./sdk /path/to/your/project
```

### 2. Auto-wire `cprot-sdk` into the project

```bash
./sdk /path/to/your/project --apply
```

### 3. Mark all functions/methods (including custom names)

```bash
./sdk /path/to/your/project --all --apply
```

### 4. Add custom function keywords

```bash
./sdk /path/to/your/project --apply --keywords "anti_cheat,premium,billing"
```

## What `--apply` does

- **C / C++ (`.c`, `.cc`, `.cpp`, `.cxx`):**
  - Copies `cprot_sdk/cprot_sdk.hpp` into the project
  - Adds `#include "cprot_sdk/cprot_sdk.hpp"`
  - Marks detected functions with `CPROT_NOINLINE`, `CPROT_VM_BEGIN()`, and `CPROT_VM_END()`
- **C# / .NET (`.cs`):**
  - Copies `cprot_sdk/CProtAttributes.cs` into the project
  - Adds `using CProt.SDK;`
  - Annotates detected methods with `[CProtVirtualize]`

If complex C++ patterns (`template`, `constexpr`, `consteval`) or unparsed code are encountered, `sdk` safely skips them and directs you to our manager at [cprot.ae](https://cprot.ae/) for manual setup.

## License

[MIT License](LICENSE)
