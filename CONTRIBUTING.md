# Contributing

- Read [docs/decisions.md](docs/decisions.md) first. To change a decision, open
  an issue that names its ID.
- A protocol change must update all three of: `docs/protocol.md`,
  `server/core/openpawtrack/protocol.py`, and the test vectors
  (`python3 server/core/tools/gen_test_vectors.py`).
- Run the tests: `cd server/core && python3 -m pytest`.
- Put an SPDX header that matches the folder's license in every new source file.
