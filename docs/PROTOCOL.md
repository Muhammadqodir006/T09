# Protocol — Team 09 job runner

## 1. General rules
- Transport: TCP for both links (client→server, worker→server).
- Text, one message per line, ending in `\n`. Max line length: 4096 bytes
  (the journal line limit is 4095, so a command may be at most 4000 bytes).
- Fields are separated by one space. The **command is always the last field**
  and takes the rest of the line, so it may contain spaces and quotes.
  A command containing `\n` is rejected.
- `write` ≠ `read`: every side reads into a buffer in a loop until it sees `\n`.
- Binary data (job output) is sent only after a header that carries its
  length in bytes: `... <len>\n` followed by exactly `<len>` bytes.
- Job ids: `T12-<n>`, n = 1, 2, 3, … never reused.
- Output limit: 65536 bytes (64 KiB). Anything beyond it is cut by the worker.

## 2. Client → server
One connection = one request + one reply, then both close.

| Request                              | Reply (success)                 | Other replies                       |
|--------------------------------------|---------------------------------|-------------------------------------|
| `SUBMIT <timeout> <prio> <command>`  | `OK T09-7`                      | `ERR <reason>`                      |
| `STATUS <id>`                        | `OK T09-7 <state>`              | `UNKNOWN T09-7`                     |
| `CANCEL <id>`                        | `OK T09-7 CANCELLED`            | `FINISHED T09-7`, `UNKNOWN T09-7`   |
| `FETCH <id>`                         | `DATA T09-7 <len>\n` + len bytes| `NOTFINISHED T09-7`, `UNKNOWN T09-7`|

`<timeout>` is an integer ≥ 1, `<prio>` is an integer 0–9 (the client sends 0 when
not given). `<state>` is one of:
`QUEUED` · `RUNNING` · `DONE <code>` · `KILLED TIMEOUT` · `KILLED SIGNAL <n>` · `CANCELLED`

`ERR` reasons: `BAD_REQUEST`, `BAD_TIMEOUT`, `BAD_PRIORITY`, `TOO_LONG`.

### What the client prints (contract of Details 1 §5.3)
| Reply              | stdout                     | stderr                  | exit |
|--------------------|----------------------------|-------------------------|------|
| `OK T09-7`         | `T09-7`                    |                         | 0    |
| `OK T09-7 <state>` | `T09-7 <state>`            |                         | 0    |
| `FINISHED T09-7`   | `T09-7 ALREADY FINISHED`   |                         | 1    |
| `DATA T12-7 <len>` | the len bytes, nothing else|                         | 0    |
| `NOTFINISHED T09-7`| (nothing)                  | `T09-7 NOT FINISHED`    | 1    |
| `UNKNOWN T09-7`    | `T09-7 UNKNOWN`            |                         | 2    |
| cannot connect     |                            | `client: cannot connect to <host>:<port>` | 3 |
| `ERR <reason>` / connection lost | | `client: <reason>`   | 4    |

## 3. Worker ↔ server
The worker connects once and keeps the connection open.

| Direction        | Message                                 | Meaning                                  |
|------------------|-----------------------------------------|------------------------------------------|
| worker → server  | `HELLO <K>`                             | first message; K = max parallel jobs     |
| server → worker  | `WELCOME`                               | accepted                                 |
| server → worker  | `RUN <id> <timeout> <command>`          | start this job (server already used a slot) |
| server → worker  | `CANCEL <id>`                           | kill this job's process group            |
| worker → server  | `RESULT <id> <len> <state>\n` + len bytes | job finished; output follows           |

`<state>` in RESULT: `DONE <code>` · `KILLED TIMEOUT` · `KILLED SIGNAL <n>` · `CANCELLED`.
`<len>` comes **before** the state so the server can read it at a fixed position.
Every RESULT frees one slot on that worker.

## 4. Edge cases (decided)
- **Client dies mid-request:** the server's read loop gets 0 or -1 before a full
  line → closes the socket; no job is created, nothing is journalled.
- **Silent client** (`nc`, row 8): each client is served by its own thread,
  so a silent one blocks only itself.
- **CANCEL of a RUNNING job:** the server journals `CANCELLED`, answers the
  client at once, then sends `CANCEL <id>` to the worker. The worker's later
  `RESULT` for that id only frees the slot; its state is ignored.
- **CANCEL vs. finish race:** both go through `set_state()` under the table
  mutex; whichever comes first wins, the other sees a finished job.
- **Worker sends SIGTERM to itself:** it kills and reaps its jobs, sends
  `RESULT <id> <len> KILLED SIGNAL 9` for each (best effort), then closes.
- **Worker connection lost (EOF):** every job still RUNNING on that worker
  goes back to QUEUED.
- **Unknown or malformed message:** the server replies `ERR BAD_REQUEST`
  (to a client) or ignores the line (from a worker).

## 5. Example
```
client → server   SUBMIT 10 0 echo hello
server → client   OK T09-1
server → worker   RUN T09-1 10 echo hello
worker → server   RESULT T09-1 6 DONE 0
                  hello\n
client → server   STATUS T09-1
server → client   OK T09-1 DONE 0
client → server   FETCH T09-1
server → client   DATA T09-1 6
                  hello\n
```