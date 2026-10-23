# Project development entry

Before generating or changing code, read [Development guide](docs/development-guide.md). Follow its current stage and acceptance criteria.

For module interfaces, concurrency, action confirmation or streaming speech, read [C++ architecture](docs/cpp-architecture.md). For the board protocol, read [Interface research](docs/aiui-interface-research.md) and check assumptions against the current firmware.

After implementation, update the stage status and verification record. Distinguish offline tests, hardware tests and checks awaiting on-site confirmation.

Use simple English throughout project files. Put short function descriptions in headers. In .cpp files, comment only key steps and non-obvious constraints. Use short English docstrings in Python tools and tests.
