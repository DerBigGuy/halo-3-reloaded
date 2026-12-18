# Diagnostic collection

## Storage and handoff

The operator runs `python -B telemetry_collect.py --archive <existing-private-directory> --host <SSH-destination>`.
Keep telemetry_sender.py beside it. The destination must be pinned in the operator's SSH known hosts.
The collector uses the operator's existing SSH configuration and runs the sender as the service account.
No new HTTP endpoints or keys are installed. The Windows task uses an interactive user token at sign-in
and every 15 minutes. Check collection.log and Task Scheduler's last result for failures.

The sender locks one transfer at a time and rotates active summary logs into a pending directory.
It leaves incomplete pairs alone for an hour. It sends small batches, leaving the source present
until the collector has flushed each file, reread and verified its SHA-256 digest and saved a receipt.
The sender rechecks the source before unlinking. A failed batch can be resent. Conflicting local
content stops the operation. Staged files survive disconnects. A later run also checks pending files.
The first import was verified during transfer and subsequently indexed with a local baseline receipt.

Run `python -B telemetry_audit.py <archive>` with collection idle. The audit streams recordings,
checks gzip, sequence, map and length, verifies local receipts, and counts summaries by build.
Use --baseline only for a known, previously verified import. Preserve the receipts with the data.
The archive is the working copy. User-controlled local backups are advisable. The collector leaves
5 GiB free and never evicts archive files. It rotates its own status log at 1 MiB.
While the PC is offline, server-side recording limits and eviction still apply. It drains only
bot_telemetry uploads, excluding service records, accounts, server logs and any backups.

## Evidence and interpretation

The optional BREC tail reserves 384 KiB for precision fire and 112 KiB for the timeline.
The original 512 KiB buffer and gzip cap still apply. The whole optional chunk can be omitted
if compression exceeds the limit. The combined footer records drops. Records are grouped by
stream, so use tick order for cross-stream analysis. Full Recording is required for remote samples.

- Event 11 covers approximately five seconds of multiplayer simulation updates. Frame intervals
  refer to CPU simulation updates. Poll-to-submit is local input timing. Connection values are
  the largest observed across established peers at the end of the window, with -1 for unknown.
  Loss is in thousandths. Throttles are cumulative channel readings. Audio is an underrun delta.
- Event 12 samples each visible-to-the-recorder bot slot on the authority every 150 ticks while
  the local character is alive. Task destination, current target, velocity and route cursor are
  sampled state. They do not establish all alternatives considered.
- Event 13 captures selected movement, intent, team and pursuit events at most once per slot per
  30 ticks. Use match summary counters for rates. Event arguments retain their producer semantics.

Run `python -B hit_evidence.py match.rec.gz --details` for individual events and counters.
Run `python -B incident_clip.py match.rec.gz 4000 clip.rec.gz --radius 150` to retain a window of
recorded evidence. Store clips outside the collection. A clip keeps match metadata and original
tick numbers but omits earlier state. It cannot independently replay engine physics.
Run `python -B diagnostic_review.py <local-log>` for numeric timing peaks, category counts and line
numbers. Review flags are heuristic. The tool does not transmit log lines, usernames or voice content.
Absence of a trace is unknown coverage. The recorder does not add campaign, startup or crash uploads.
