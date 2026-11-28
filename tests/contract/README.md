# Contract tests (not yet implemented)

These tests run the C++ `ApiClient` against a real, pinned Node server started by
`tools/server/run.sh` with a throwaway data directory.

Planned coverage, in order:

1. `GET /health`, setup with the bootstrap token, login, `GET /api/auth/session`.
2. Cookie persistence across client restarts; `401` handling.
3. No `Origin` header is sent (assert against a request-recording proxy).
4. `429` on repeated bad logins; maintenance-mode refusals.
5. Media `Range` behavior: `200`, `206`, `416`, `Content-Range`, cancellation.
6. Replay of recorded fixtures in `docs/api/` to detect shape drift.

CI should run these against the commit in `tools/server/PINNED_COMMIT` on every change, and nightly
against the server's `main`.
