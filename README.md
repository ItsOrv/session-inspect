# session-inspect

Report what a Telethon `.session` file contains, without connecting to Telegram
and without printing the key.

```
$ session-inspect 989121234567.session
989121234567.session
  dc            4 (149.154.167.91:443)
  auth key      256 bytes, fingerprint 328c2a60b55f898d
  entities      4454 cached
```

I wrote this after finding session files in the history of a public repository
of mine. Working out what had leaked meant answering three questions for each
file — is there a real key in it, are any two files the same key, and how much
of the account's chat list is cached alongside it — and the fastest thing to
hand was a throwaway Python loop. This is that, done properly.

## Why it parses SQLite itself

There is no `libsqlite3` dependency. It reads the file format directly: header,
schema on page 1, then the table b-tree, decoding varints and the record serial
types by hand.

That is not for the fun of it. `sqlite3_open` refuses a database that a running
client holds a lock on, and gives up on one that was truncated mid-write. Those
are exactly the files you want to inspect — the session belonging to the client
that is misbehaving right now, or the half-copied one you pulled out of a
backup. Reading the bytes works on both.

It also means the tool never writes to the file, so inspecting a session cannot
be what corrupts it.

## The fingerprint

FNV-1a over the key, printed as 16 hex digits. It is not a cryptographic hash
and is not presented as one; it exists so that

```bash
session-inspect --json *.session | jq -r .auth_key_fingerprint | sort | uniq -d
```

finds the files that carry the same key. Deduplicating 17 session files that
way is what this was written for. The key itself is never printed.

## Building

```bash
make            # session-inspect
make test       # 28 checks
make asan       # the same tests under AddressSanitizer and UBSan
```

C11, no dependencies beyond libc. Builds clean under
`-Wall -Wextra -Wpedantic -Wshadow -Wconversion`.

## On reading untrusted files

A session file can be malformed, truncated, or hostile, and every offset in it
is attacker-controlled. Page offsets, cell pointers, payload lengths, and
varints are bounds-checked against the mapped region before use; b-tree descent
is depth-limited; payloads that spill onto overflow pages are refused rather
than reassembled on a guess.

The tests exercise this rather than assert it: the fixture is truncated at every
512-byte boundary and corrupted at 1,600 random offsets, and the reader has to
return a status for each without crashing. That suite runs under ASan and UBSan
in CI.

## Verification

Checked against 12 real session files and one 188 KB file with 4,454 cached
entities — large enough that the entity table spans interior b-tree pages, not
just leaves. Every field matched Python's `sqlite3` output: dc, server, port,
key length, entity count, and fingerprint.

## Licence

MIT.
