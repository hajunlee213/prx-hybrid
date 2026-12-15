# PipeWire in a prx guest

A prx guest has no RTKit and no portal, and its `RLIMIT_RTTIME` is 0. When a PipeWire client
(plasmashell, a browser, a media player) raises a thread to real-time priority through PipeWire's
RT module, the kernel kills the whole process with `SIGKILL` once that thread uses its RT time.
A KDE Plasma session shows it as plasmashell dying a few seconds after it starts.

`90-prx-no-rt.conf` turns the RT module off for PipeWire clients. Audio keeps working at normal
priority.

## Install

Copy it into the guest rootfs:

| File | Guest path | Mode |
| --- | --- | --- |
| `90-prx-no-rt.conf` | `/etc/pipewire/client.conf.d/90-prx-no-rt.conf` | 644 |

PipeWire reads `client.conf.d` fragments from `/etc/pipewire` for every user, so one copy covers
both `prx login` and `prx login --no-root-id` sessions. Restart the PipeWire clients (or the desktop)
afterwards. To undo, delete the file.
