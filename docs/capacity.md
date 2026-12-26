# How much the server can take

## Measurements (2026-11-28)

A Release server with the [`rp`](gamemode.md) gamemode, SQLite database, `view_players 64`, `tick_rate 30`. The players are
programs ([`mdmp_load`](../tools/load.cpp)): each makes its own account and character, walks (30 positions per second) and
says something in the chat every 20 s. **Everything on one computer** (Ryzen 7 7800X3D, 15 GB RAM), over the local network
without delays or losses; the player generator ran on the same processor. A measurement lasts 60 s after everyone has
joined.

**Everyone in one place** (each sees as many as `view_players` allows):

| Players | Processor (% of one core) | Longest loop pass | Position gap p99 | Chat p50 / p99 | Server sends | Per player | Memory |
|---|---|---|---|---|---|---|---|
| 25 | 2% | 1.5 ms | 35 ms | 3 / 3 ms | 0.7 MB/s | 27 KB/s | 12 MB |
| 50 | 6% | 2.4 ms | 35 ms | 3 / 4 ms | 2.7 MB/s | 55 KB/s | 14 MB |
| 100 | 15% | 6 ms | 34 ms | 4 / 8 ms | 7.3 MB/s | 73 KB/s | 18 MB |
| 200 | 30% | 19 ms | 37 ms | 9 / 19 ms | 15.2 MB/s | 76 KB/s | 27 MB |
| 400 | 71% | **59 ms** | **59 ms** | **32 / 74 ms** | 33.2 MB/s | 83 KB/s | 45 MB |

**Scattered** (every 80 m; each sees a dozen or so, movement checking off so they can be placed there):

| Players | Processor | Longest pass | Position gap p99 | Chat p50 / p99 | Server sends | Per player | Memory |
|---|---|---|---|---|---|---|---|
| 25 | 3% | 2 ms | 35 ms | 3 / 4 ms | 0.3 MB/s | 13 KB/s | 12 MB |
| 50 | 4% | 2 ms | 35 ms | 3 / 4 ms | 0.8 MB/s | 15 KB/s | 14 MB |
| 100 | 8% | 3 ms | 35 ms | 3 / 4 ms | 1.7 MB/s | 17 KB/s | 17 MB |
| 200 | 16% | 4 ms | 35 ms | 3 / 6 ms | 3.7 MB/s | 19 KB/s | 24 MB |
| 400 | 34% | 9 ms | 35 ms | 3 / 10 ms | 7.8 MB/s | 20 KB/s | 37 MB |

"Longest loop pass" is the reading of the `status` command over 10 seconds near the end of the measurement. At 30 snapshots
per second positions should arrive every 33 ms. Each player sends the server about 1.7 KB/s. In no run did anyone drop, and
there were no errors in the server's logs.

**Many joining at once:** with 100 connecting per second, 200 players made accounts and joined in 14 s, that is about 15 new
accounts per second. Passwords are computed by one separate thread (Argon2id, deliberately slow); whoever meets a full queue
tries again. The game itself goes on.

The traffic figures are ENet data. On a network encryption and UDP/IP headers add to it, by estimate about 5–10% more.

## Measurement on a VPS (2026-12-08)

The alpha server from 0.19.0 (Linux, 4 virtual AMD EPYC cores, 8 GB RAM), a separate trial server with the `rp` gamemode on
127.0.0.1, everyone in one place, 60 s. The bots (`mdmp_load`, Linux) ran **on the same VPS**.

| Players | Processor (% of one core) | Longest loop pass | Position gap p50 / p99 / max | Chat p50 / p99 | Server sends |
|---|---|---|---|---|---|
| 25 | 15–25% | 40–200 ms | 33 / 128 / 406 ms | 4 / 69 ms | 0.7 MB/s |
| 50 | 34–38% | 108–116 ms | 32 / 99 / 329 ms | 6 / 141 ms | 2.8 MB/s |
| 100 | 58–59% | 187–260 ms | 30 / 132 / 523 ms | 11 / 201 ms | 6.8 MB/s |
| 200 | 84–92% | 114–201 ms | 28 / 132 / 573 ms | 25 / 173 ms | 14.1 MB/s |

Nobody dropped, there were no errors in the logs, joining 200 players took 25 s. The processor per player is about 6 times
more expensive than on the computer of the measurement above, so **200 players in one place is this VPS's limit**, and the
default 100 fits.

**Long loop passes** (tens and hundreds of milliseconds) are **stalls of the VPS's virtual machine**, not the server's code.
Checked on 2026-12-08:

- they happen also with **0 players** (up to 577 ms) and fall entirely on ENet waiting for packets (`enet_host_service` with
  a 1 ms limit); scripts, message handling, world, snapshots, files and sending take 0 ms then (`status` now shows each of
  these parts separately);
- a plain Python loop that only waits 1 ms on a UDP socket (`poll`) has the same gaps on the same VPS: in a minute p99
  4.6 ms, 45 gaps longer than 33 ms, the longest **275 ms**; the alpha server in the same minute had longest passes of
  59–168 ms;
- the process group is not throttled (`nr_throttled 0`), and "steal" in `vmstat` shows 0, so the stalls are not seen in the
  system's ordinary counters.

20 bots from a Windows computer **over the internet** (UDP 7783) entered the world without errors; position gap p50 / p99 /
max: 33 / 88 / 495 ms, the same as with bots on the VPS itself.

Conclusion: on this VPS (shared virtual cores) players will now and then see others' characters jerk, regardless of the
number of players. Code will not fix this; a server with **dedicated cores** will help. Before changing provider, run the
same `poll(1 ms)` loop on the new machine for a minute and check the longest gap.

## What follows from this

- **The link runs out before the processor.** 100 players in one place is about **58 Mbit/s of upload** (more with the
  overhead added), and 100 scattered about 14 Mbit/s. Before raising `max_players` check your link's **upload** speed.
- The default `max_players 100` fits with a margin in this computer's processor.
- On this processor the limit of smoothness is **somewhere between 200 and 400 players in one place**. The main loop runs on
  one core, so a weaker processor runs out sooner.
- In a crowd a smaller `view_players` helps (a player gets the positions of fewer others), and rarer snapshots (`tick_rate`)
  reduce traffic at the cost of smoothness. **The effect of neither change was measured.**

## What the measurement does not cover

- the internet: delays, losses and a real link;
- real games (drawing many characters by the client is a separate matter, **not checked**);
- much trade, inventory and work at once (the bots only walk and talk), so the database load was small;
- [MariaDB](database.md) under load;
- hours of continuous work.

## Check at your place

In a running server the `status` command shows the processor, the longest loop pass (and how much of it scripts, ENet
waiting, message handling, world, snapshots, files and sending took), the number of passes longer than 33 ms and the traffic
of the last 10 seconds. When passes constantly exceed about 33 ms, the server does not keep up with snapshots. A measurement
on your own computer (from source, after `tools\build.bat`):

```
python tools\load_run.py --players 50 100 --seconds 60
```
