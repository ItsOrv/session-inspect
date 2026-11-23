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
