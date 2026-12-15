# Codelab: keep a robot fleet running when a robot process crashes (QNX 8.0)

In Verra every mobile robot is its own QNX process. If one crashes, the floor must not stop: the brain has to notice,
keep the other robots away from where the dead one stands, and start a new process for it. QNX gives you everything
for this in a few calls. This codelab walks through them, using Verra's own code.

**What you'll build:** a server that knows the moment a client process dies, and restarts it.
**What you need:** QNX 8.0 (the SDP on a host, a QNX target or a Raspberry Pi running QNX), and this repository.
**Time:** about 30 minutes.

---

## 1. The server: attach a name

The brain publishes a name that robot processes can find. `name_attach()` creates the channel for you, and that channel
is already set up to deliver a **disconnect pulse** when a client goes away. You don't need any extra flags.

```c
/* brain/src/vr_ipc.c - vr_srv_open() */
s->att = name_attach(NULL, "verra/brain", 0);
if (!s->att) { free(s); return NULL; }
```

## 2. The client: find the server and send

Each robot opens the name and sends its status once per cycle. The reply is its next command. Bound every call with
`TimerTimeout()`, so a robot never hangs on a busy server; ours stops itself if the brain stays silent too long.

```c
/* brain/src/vr_ipc.c - vr_cli_open() / vr_cli_call() */
c->coid = name_open("verra/brain", 0);

SIGEV_UNBLOCK_INIT(&sev);
TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_SEND | _NTO_TIMEOUT_REPLY, &sev, &to, NULL);
if (MsgSend(c->coid, msg, n, reply, rn) != -1) return 1;          /* got the command */
if (errno == ETIMEDOUT || errno == EINTR) return 0;                /* no reply in time: caller stops the robot */
name_close(c->coid); c->coid = -1;                                 /* server gone: reopen on the next call */
```

## 3. The server loop: messages and pulses on one channel

`MsgReceive()` returns `rcvid == 0` for a pulse. When a client process dies, for any reason (a crash, `kill -9`, a
power-cut of that process), the kernel sends `_PULSE_CODE_DISCONNECT` with the connection id (`scoid`) of the
client that is gone.

```c
/* brain/src/vr_ipc.c - vr_srv_wait() */
rcvid = MsgReceive(s->att->chid, &msg, sizeof msg, &info);
if (rcvid == 0) {                                       /* a pulse */
    if (msg.pulse.code == _PULSE_CODE_DISCONNECT) {
        ev->kind = VR_EV_GONE;
        ev->conn = msg.pulse.scoid;                     /* which client died */
        ConnectDetach(msg.pulse.scoid);                 /* free the server side of that connection */
        return VR_EV_GONE;
    }
    continue;
}
/* a normal message: remember info.scoid for this robot, so a later pulse can be matched to it */
ev->conn = info.scoid; ev->rcvid = rcvid; ev->pid = info.pid;
```

**Key idea:** remember each robot's `scoid` from its first message. A disconnect pulse then tells you exactly which
robot died. No heartbeats, no polling.

## 4. React: make the area safe, then restart

When `VR_EV_GONE` arrives, the brain marks the robot down, holds the floor cells it stands in so the others route
around it, and schedules a restart. The restart is a plain `posix_spawn()` of the robot program with the same id and
position:

```c
/* brain/src/vr_brain.c - spawn_robot() */
char *argv[] = {cfg.robot_bin, "--id", a_id, "--x", a_x, "--y", a_y, "--h", a_h, "--prio", a_p, ..., NULL};
if (posix_spawn(&pid, cfg.robot_bin, NULL, NULL, argv, environ) != 0) { /* log and retry later */ }
```

The new process opens `verra/brain` again, sends its first status, and the brain releases the held cells.

## 5. Try it

On QNX (or Linux, where the same code uses UNIX sockets instead of message passing):

```sh
cd brain && make qnx          # or: make linux
./build/qnx-x86_64/vr_brain --robots 12 --cells 3 --fake-cells 0.1 --scenario ecommerce \
    --map scenarios/ecommerce.map --stock 6 --motion 0 --cmd-port 9399 &
pidin -F '%a %N' | grep vr_robot          # pick one robot's pid
kill -9 <pid>                             # crash it
```

The brain's log shows `robot_down: robot N` and then the robot coming back. `pidin` lists a new process with the same
robot id. The other robots never stop.

`tests/floor_test.sh` does the same on Linux automatically: it kills robot 3 about 50 seconds into a 120-second floor and
checks that the robot was restarted, with no collisions.

## What you learned

- `name_attach()` / `name_open()` give you a findable server with no configuration.
- A bounded `MsgSend()` keeps clients safe when the server is busy.
- `_PULSE_CODE_DISCONNECT` tells the server which client died, the moment it dies.
- `posix_spawn()` brings it back. Isolation does the rest: one robot's crash never touches another robot's memory.
