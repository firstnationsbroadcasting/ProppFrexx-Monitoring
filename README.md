# ProppFrexx HOMEcast Monitor

This project includes equivalent Python (`monitor.py`) and C (`monitor.c`) monitors for configured ProppFrexx studios. They check the ProppFrexx TCP control interface and HOMEcast stream, and can optionally restart HOMEcast when its stream is unavailable.

## Requirements

- Python 3 to run `monitor.py`
- GCC and GNU Make-compatible build tools to compile the C application on Ubuntu
- Network access to each studio on TCP ports `8052` (ProppFrexx control) and `8000` (HOMEcast stream)
- The ProppFrexx TCP password supplied in `PROPPFREXX_TCP_PASSWORD`

Set the password in the environment before starting either version:

```sh
export PROPPFREXX_TCP_PASSWORD='your-password'
```

## Build the C application on Ubuntu

Install the compiler if needed, then compile:

```sh
sudo apt update
sudo apt install build-essential
cc -std=c11 -Wall -Wextra -O2 -o monitor-c monitor.c
```

The resulting `monitor-c` executable is a native Linux application and has no third-party library dependencies.

## Run

Both versions accept the same options. The default is read-only, continuous monitoring at 30-second intervals.

```sh
# One read-only pass
./monitor-c --run-once

# Continuous read-only monitoring
./monitor-c

# Enable automatic stream restarts
./monitor-c --restart

# Suppress routine logs; report inactive streams only
./monitor-c --silent-unless-restart

# Quiet monitoring with automatic restarts
./monitor-c --restart --silent-unless-restart
```

Use `python3 monitor.py` in place of `./monitor-c` to run the Python version. Add `--run-once` to any command to check all studios once and exit. In quiet mode, healthy studios and routine startup, polling, and shutdown messages are silent. Inactive stream diagnostics and restart outcomes remain visible. Ctrl+C or SIGTERM stops continuous monitoring.

## Configuration

Edit the constants near the top of `monitor.c` or `monitor.py` to change:

- `SUBNET_PREFIX` and the `STUDIOS` list: studio IP addresses
- `HOMECAST_PORT`: stream port (default `8000`)
- `TCP_PORT`: ProppFrexx control port (default `8052`)
- `STREAM_NAME`: exact server name configured in ProppFrexx
- `CHECK_INTERVAL_SECONDS`: polling interval (default `30`)

The password must be available in `PROPPFREXX_TCP_PASSWORD`. The application exits with an error if it is missing. Keep credentials out of source files and version control.

## Existing launch script

`run.sh` starts the Python version in its default read-only, continuous mode. Set `PROPPFREXX_TCP_PASSWORD` in the environment before running it. For C operation, compile `monitor.c` and invoke `monitor-c` with the desired options.

## Run as a systemd service on Ubuntu

The following example installs the C application as a system service that starts at boot, restarts after an unexpected exit, and runs in quiet mode with automatic restarts enabled.

Copy the compiled program to a stable location:

```sh
sudo install -m 0755 monitor-c /usr/local/bin/proppfrexx-monitor
```

Configure the password that the service will use. Create the environment file referenced by the unit's `EnvironmentFile` setting:

```sh
sudo install -m 0600 /dev/null /etc/proppfrexx-monitor.env
sudoedit /etc/proppfrexx-monitor.env
```

In `/etc/proppfrexx-monitor.env`, set `PROPPFREXX_TCP_PASSWORD` to the same ProppFrexx TCP control password used by the monitor. Replace the example value:

```ini
PROPPFREXX_TCP_PASSWORD=your-password
```

Save the file and confirm it is restricted to root:

```sh
sudo chown root:root /etc/proppfrexx-monitor.env
sudo chmod 600 /etc/proppfrexx-monitor.env
```

Create the service unit at `/etc/systemd/system/proppfrexx-monitor.service`:

```ini
[Unit]
Description=ProppFrexx HOMEcast Monitor
Wants=network-online.target
After=network-online.target

[Service]
Type=simple
User=root
EnvironmentFile=/etc/proppfrexx-monitor.env
ExecStart=/usr/local/bin/proppfrexx-monitor --restart --silent-unless-restart
Restart=on-failure
RestartSec=5

[Install]
WantedBy=multi-user.target
```

The `EnvironmentFile=/etc/proppfrexx-monitor.env` line loads the password setting into the service process. The variable name must remain exactly `PROPPFREXX_TCP_PASSWORD`, matching what the monitor reads. Do not put the password directly on the `ExecStart` line.

`User=root` is shown for a straightforward setup. You can run it as a dedicated unprivileged account instead; the monitor only needs outbound network access to the studio addresses and ports.

Load the unit and start it now and at boot:

```sh
sudo systemctl daemon-reload
sudo systemctl enable --now proppfrexx-monitor.service
```

Check service status and view output with:

```sh
sudo systemctl status proppfrexx-monitor.service
sudo journalctl -u proppfrexx-monitor.service -f
```

Quiet mode keeps healthy checks out of the journal; inactive streams and restart results are still logged. To disable automatic restarts, remove `--restart` from `ExecStart`. To stop or disable the service:

```sh
sudo systemctl stop proppfrexx-monitor.service
sudo systemctl disable proppfrexx-monitor.service
```
