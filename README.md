# SOC 3010 Term Project: Job Runner (Team 09)

Team leader: Muhammadqodir

## Team and ownership

| Component | Files | Owner |
|---|---|---|
| Protocol and line I/O | src/proto.c, src/proto.h, docs/PROTOCOL.md | Muhammadqodir |
| Server (connections, requests) | src/server.c | Ikrom |
| Scheduler (priority with aging) | src/sched.c | Shoma'ruf |
| Job table and journal (Part 2) | src/jobs.c | Abdulloh |
| Worker (fork/exec, timeout, cancel) | src/worker.c | Shoma'ruf |
| Client | src/client.c | Muhammadqodir |
| Tests and report | tests/, report.pdf | Sharofiddin Akmal |

## Build

    make          # builds ./server ./worker ./client in the repo root
    make clean

Needs only `build-essential` (gcc, make). Tested on Ubuntu.

## Run

Machine A (server):

    ./server 5000

Machine B (worker, K = max parallel jobs):

    ./worker <server-ip> 5000 2

Client (any machine):

    ./client <server-ip> 5000 submit "echo hello" 10 [prio]
    ./client <server-ip> 5000 status T09-1
    ./client <server-ip> 5000 fetch T09-1
    ./client <server-ip> 5000 cancel T09-1

Client exit codes: 0 ok, 1 not finished / already finished, 2 unknown id, 3 cannot connect, 4 other error.

## Design notes

- Scheduling: priority with aging, score = prio + waited_seconds / 5; higher first, ties go to the oldest job.
- Part 2: every state change is written to `jobs.log` (fsync) before it is applied. On restart the server replays the log, RUNNING jobs go back to QUEUED, outputs are kept in `out/`.
- Protocol: see docs/PROTOCOL.md. Failures we hit: notes/failures.md. Report: report.pdf.