# app

## Reading the log

| Action | What it answers |
|---|---|
| `log_census` | How many lines carry each subsystem marker, each other bracketed prefix and each `ClassName:` prefix, and how many carry none. `registeredMarkerCatalog` names every marker and what it covers. **Start here** when you do not know which subsystem you need |
| `log_sessions` | Every run of the app in the log: its number, start line, start time and line count |
| `log` | The lines, of one run with `session` or of the whole log |

Runs are listed oldest first. `session: -1` is the one happening now and `-2` the one before.

A null `startedAt` means the start time is unknown, not "just now"; the run's lines are intact, and
`startedAtNote` says why. The log is trimmed from the front, so the oldest run often has none.

## Searching

`filter` is a substring, or a regular expression with `regex: true`; it ignores case and applies
before paging. Lines begin with a bracketed marker, then optionally their source:
`[Scale][BLE AcaiaScale] tare sent`. **Pass a marker without `regex`**: as a regular expression,
`[Scale]` matches any line with an S, c, a, l or e in it.

`minLevel: "INFO"` with a marker is that subsystem's story as the user sees it on the app's own
connection pages. DEBUG adds developer detail; WARN and above are problems.

Before concluding there was no problem, read the whole unfiltered stretch: DEBUG-only evidence is
missing at INFO, and older lines may have no marker. The log spans runs and app versions, so a prefix
in an unscoped census may come from an older build; pass `session` to count one run.

## open_files

Open files and sockets, for chasing a leak: compare counts over time, grouped by `target`, address
and `state`. Only Linux and Android can report them; elsewhere `supported` is false. A socket the
system no longer lists has `family: "unmapped"`. Small differences between snapshots are normal.
