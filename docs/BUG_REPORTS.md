# Bug reports

The launcher's **Bug Report** page sends one report with one game log to the Stonekeep
Recompiled report service. It is the only way the port sends anything: no telemetry runs,
no connection is opened while playing, and the game starts and runs normally when the
service is unreachable.

## Sending a report

1. Open the launcher and choose **Bug Report**.
2. Describe what happened. The description is required and holds up to 500 characters.
3. Choose one log. The newest gameplay session is selected first; a session that wrote a
   crash dump is marked **Crash detected**.
4. Optionally open the preview. It shows the exact fields and the filtered log that will
   be sent.
5. Press **Send report**. The launcher sends the report in a background thread and the
   page stays responsive.
6. The answer carries a report ID such as `SK-7K4M2Q`. **Copy report ID** copies it; send
   it to the developer if you want the report looked at directly.

**My reports** lists the reports sent from this PC (kept in `user\bug_reports.json`),
their status, any developer message and the player's answer to "Awaiting player test".
The list never leaves the PC.

A normal exit removes the previous session's failure mark. After a crash, the Play page
offers **Report this problem**, which opens the Bug Report page with the crashed session
selected. Nothing is sent automatically.

## Logs and crash reports

The game and the launcher share one numbered log per run:

- `logs\stonekeep_001.log`, `stonekeep_002.log`, ... in a distribution;
- `build\logs\stonekeep_NNN.log` in a development build.

A fatal fault also writes, beside that session's log:

- `stonekeep_NNN.crash.txt`: the crash header and the host context (paths, settings,
  guest registers, routine and combat state);
- `stonekeep_NNN.dmp`: a Windows minidump (Windows only; on Linux the report is the text
  file alone, and Attach crash report is not offered).

Only the log chosen on the page is sent. The report keeps the end of the log (64 KiB,
whole lines), and marks it as clipped when older lines were left out. A log that belongs
to a crash carries the crash block at its end; the page also sends a short crash summary
in its own field.

The crash dump is sent separately, in 64 KiB frames, only when **Attach crash report** was
ticked, the dump belongs to that log by name and time, is a regular file of 32 bytes to
8 MiB that starts with the minidump signature. A dump of another run, a path with folders
in it, a link and a foreign file are never sent. The service refuses a dump whose name is
not the selected log's own and keeps at most the newest 100 dumps.

## What the report contains

The player sees the values in the preview. The schema is:

- problem description;
- project, port version and build;
- game build, version and edition, original language, text language and voice language;
- `SK.EXE` SHA-256;
- operating system, CPU, GPU, graphics driver, RAM, display resolution and display scale;
- renderer, render resolution and filter;
- audio configuration, gameplay options, cheats, navigation options, video subtitles and
  Skip Dialogue;
- controller and the connected controller name;
- session name (`stonekeep_NNN`);
- crash summary, when the session crashed;
- the selected log's name, whether it was clipped, and the filtered log;
- the crash dump, only when attached.

No account, name, address, token, save, game data, executable, `VOICES`, movie or disc
image is part of a report.

## Privacy and consent

The launcher applies the privacy filter before the preview and before the request. It
replaces known install and profile folders, user and computer names, passwords, tokens,
cookies, e-mail addresses and public IPv4/IPv6 addresses in the selected log. It keeps
diagnostic values such as frame counts, guest addresses, file hashes, GPU names and driver
versions.

Automatic filtering cannot promise to catch everything, so the preview is available and
the player can read the exact text before sending. Nothing is sent without pressing
**Send report**, and the crash dump needs its own tick.

The service stores only the fields above. The connection address and the launcher's
random client id are used only for rate limits, as salted hashes with a time, and deleted
after a day. A report's receipt is stored as a salted hash; the raw receipt stays in the
player's `bug_reports.json` and is the only proof that lets them read or update their own
report. The service keeps no accounts, no list of players and no telemetry.

## Service and administration

The Worker is in `server/stonekeep-bug-reports`; it is a separate Cloudflare Worker with
its own SQLite-backed Durable Object and its own admin secret. See its
[README](../server/stonekeep-bug-reports/README.md) for the endpoints, limits, statuses,
privacy, tests and the manual deployment commands. The launcher's default address is
`https://stonekeep-bug-report.saulobenigno.workers.dev`; `SK_BUG_REPORT_URL` overrides it
for one run.

The dashboard at `/admin` lists the newest reports, filters by port version, game build,
date, status and player feedback, opens a report with all its fields, shows the stored
filtered log, downloads the log or minidump, sets a status with an optional message and
deletes a report after a confirmation. The admin token is a Cloudflare secret
(`SK_BUG_REPORT_ADMIN_TOKEN`); it is never part of the executable or the repository. The
worker script only validates and deploys: it never sets a secret, creates a binding or
touches production storage.

## Tests

```powershell
.\tools\test.ps1 -BugReportOnly
```

runs the headless launcher and report checks, validates `wrangler.toml` with
`tools\worker.ps1 -Check`, and runs the Worker tests against an in-memory database. The
`.\tools\test.ps1 -Full` runs the same Worker tests when Node.js is installed. Nothing in
the tests opens a window, deploys a Worker or uses a real report.
