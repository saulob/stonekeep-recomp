# Stonekeep Recompiled: bug report service

A Cloudflare Worker with one SQLite-backed Durable Object. Players' launchers file reports here; only the developer reads
them, in the private dashboard at `/admin`. It is independent of every other project's service: its own Worker, Durable
Object and database, its own secret, no player identities.

Nothing in the repository deploys it. The steps below are run by hand.

## What it is

| Path | Method | Who | What |
|---|---|---|---|
| `/health` | GET | anyone | name, protocol and status; no counts |
| `/v1/reports` | POST | launcher | file a report; answers its `SK-` ticket and receipt |
| `/v1/reports/dump/start`, `/dump/chunk`, `/dump/end` | POST | launcher | the crash dump of a report, in chunks of 64 KiB, at most 8 MiB |
| `/v1/reports/status` | POST | launcher | up to 50 `{ticket, receipt}` claims; answers the status of those that match |
| `/v1/reports/read` | POST | launcher | `{ticket, receipt}`; answers the stored report to its owner |
| `/v1/reports/feedback` | POST | launcher | the player's answer to "Awaiting player test" (`fixed` or `not_fixed`) |
| `/admin` | GET | you | the dashboard page (static; holds no data) |
| `/admin/api/reports[/<ticket>[/log\|/dump\|/status]]` | GET, POST, DELETE | you | list, read, download the log or dump, set the status, delete; Bearer token |

Requests are JSON over HTTPS (`Content-Type: application/json`). A request that carries an `Origin` header (a web page)
is refused, there are no CORS headers, a report body is cut at 192 KiB while read, and fields are validated before the
Durable Object is touched. Answers: `400 bad_request`, `403 origin_not_allowed`, `404 not_found`, `413 too_large`,
`415 unsupported_media_type`, `429 report_hourly_limit | report_daily_limit | limit` (with `Retry-After`), `502 unavailable`.

Limits (`REPORT` in `src/reports.js`): 2 reports per hour and 10 per day per launcher (its random `client_id`, else its
address), 30 a day per connection address (IPv6 by /64), 300 a day in all, and in-memory bursts (`PROTECTION` in
`src/limits.js`). The newest 500 reports, the newest 100 crash dumps and the statuses of the newest 5000 tickets are kept;
a dump that is not complete after a day is dropped. A report holds only the fields in `READERS`; nothing else is accepted.

Statuses: Open (`new`), Investigating, Awaiting player test, Fixed (with a version), Cannot reproduce, Duplicate, Not a bug,
Closed, and an optional message to the player of up to 500 characters.

The service keeps six tables: `reports`, `report_tracking` (ticket, a salted hash of the receipt, the status, the player's
test result), `report_quota` (salted hashes of the launcher and the address and a time, deleted after a day),
`report_dumps`, `report_dump_chunks` and `service_meta` (the salt). No raw address, no receipt, no token and no identity is
stored or logged.

## Privacy

A report holds only what the player saw and approved in the launcher before sending: the description, the port and game
versions, the edition and languages, the `SK.EXE` SHA-256, the operating system, CPU, GPU and driver, RAM, display,
renderer and settings, one privacy-filtered log and, when the player ticked it, the crash minidump. No account, name,
address, token or other identity is stored or logged. A report's receipt is kept only as a salted hash. The abuse quota
keeps salted hashes of the launcher id and the connection address with a time and deletes them after a day. There is no
telemetry: nothing is sent unless the player presses Send report.

## Tests (headless, no network, nothing deployed)

```powershell
cd server\stonekeep-bug-reports
npm test                               # node --test "test/*.test.js"; Node 22 or newer; an in-memory database
```

The tests need no npm packages. `test/fixtures/request.json` is the canonical request the other tests start from;
`test/config.test.js` checks `wrangler.toml` (own name, own namespace, no other project's values) and the one secret the
code reads.

## Deploy (manual; nothing in this repository deploys)

The Worker is named `stonekeep-bug-report`; the launcher's `kBugReportServiceUrl` points at
`https://stonekeep-bug-report.saulobenigno.workers.dev`. Redeploying is manual.

1. Install Wrangler if you do not have it (`npm install -g wrangler`, or use `npx`), and sign in with
   `npx wrangler login`. Check the account with `npx wrangler whoami`.
2. `wrangler.toml` holds the `REPORT_LIMITER` rate-limit `namespace_id` (`6201`). It must be an integer that no other
   rate-limit binding in your Cloudflare account uses; change it if it is taken.
3. `.\tools\worker.ps1 -Check` from the repository root validates the files, bindings and configuration. Nothing is run.
4. `.\tools\worker.ps1 -DryRun` has Wrangler bundle the Worker. Nothing is uploaded.
5. Make a random token of 24 or more characters and keep it in your password manager:

   ```powershell
   $bytes = New-Object byte[] 32; [System.Security.Cryptography.RandomNumberGenerator]::Create().GetBytes($bytes)
   ($bytes | ForEach-Object { $_.ToString('x2') }) -join ''
   ```

6. In this folder, `npx --no-install wrangler secret put SK_BUG_REPORT_ADMIN_TOKEN` and paste the token. If it says the
   Worker does not exist yet, run step 7 first and then this one; until the secret exists `/admin` answers `503 not_configured`.
7. `.\tools\worker.ps1` deploys (`wrangler deploy`). The script never sets a secret and holds no credential.
8. Check `/health` at the address `wrangler deploy` prints, open `/admin`, sign in with the token, and send one real
   report from the launcher to confirm the whole path.

SQLite-backed Durable Objects are offered on Cloudflare's free and paid Workers plans; check Cloudflare's current limits
for yours. `wrangler.toml` creates the Durable Object class `StonekeepReportDesk` (migration `v1`, SQLite) and the
`REPORT_LIMITER` binding. Do not edit an applied migration.

### Pointing the launcher at it

The launcher's compile-time default (`kBugReportServiceUrl` in `src/launcher/bug_report_client.h`) is the production
Worker, `https://stonekeep-bug-report.saulobenigno.workers.dev`. The environment variable `SK_BUG_REPORT_URL` overrides it
for one run, to try a different deployment.

## Operate

- `.\tools\worker.ps1 -Status` shows the deployment status; `.\tools\worker.ps1 -Logs` streams the Worker's log. It
  records refusals and errors, never report text, receipts, tokens or addresses.
- To rotate the admin token, run `npx --no-install wrangler secret put SK_BUG_REPORT_ADMIN_TOKEN` again; nothing else
  needs deploying.
- Wrong tokens are limited per address (10, then one every 30 seconds, per isolate).
- To delete every report, deploy a migration that lists `StonekeepReportDesk` under `deleted_classes` (and a new class
  name under `new_sqlite_classes`). This is irreversible.
- To remove the service, `npx wrangler delete`. Launchers then show "Cannot reach the report service" and keep working.

## Layout

| File | What |
|---|---|
| `src/worker.js` | the Worker, and the Durable Object class that holds the service |
| `src/api.js` | the public HTTP routes: origin, media type, size, JSON, validation |
| `src/service.js` | the service: random values, limits, the transaction that files a report |
| `src/reports.js` | the request fields, tickets, receipts, statuses, crash dumps, the SQL tables, retention |
| `src/limits.js` | the in-memory rate limiter and address grouping |
| `src/admin.js`, `src/admin_page.js` | the dashboard's API and its static page |
| `src/sha256.js` | a synchronous SHA-256 |
| `local/host.js` | the Node host (node:sqlite) the tests use |
| `test/` | the tests; `test/fixtures/request.json` is the canonical request |
