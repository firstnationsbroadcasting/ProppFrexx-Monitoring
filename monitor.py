import argparse
from datetime import datetime
import os
import socket
import sys
import time

# --- CONFIGURATION ---
SUBNET_PREFIX = "192.168.95."
STUDIOS = {
    "studio1": 61,
    "studio2": 62,
    "studio3": 63,
    "studio4": 64,
    "studio5": 65,
}
HOMECAST_PORT = 8000
TCP_PORT = 8052
STREAM_NAME = "HOMEcast"  # Exact Server Name in ProppFrexx Streaming Settings
ENV_PASSWORD_VAR = "PROPPFREXX_TCP_PASSWORD"
CHECK_INTERVAL_SECONDS = 30
SILENT_UNLESS_RESTART = False
# ---------------------


def log(message, *, force=False):
    if SILENT_UNLESS_RESTART and not force:
        return
    timestamp = datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    print(f"[{timestamp}] {message}")


def get_tcp_password():
    password = os.environ.get(ENV_PASSWORD_VAR)
    if not password:
        log(f"❌ Error: Environment variable '{ENV_PASSWORD_VAR}' is not set.")
        sys.exit(1)
    return password


def send_tcp_command(sock, command):
    """Sends a UTF-8 command terminated by a double CRLF and reads the response."""
    payload = f"{command}\r\n\r\n".encode("utf-8")
    sock.sendall(payload)
    return sock.recv(4096).decode("utf-8", errors="ignore").strip()


def verify_tcp_status(ip, password):
    """Connects to ProppFrexx TCP control to verify auth and fetch current song/listeners."""
    try:
        with socket.create_connection((ip, TCP_PORT), timeout=5) as sock:
            auth_resp = send_tcp_command(sock, f"AUTHORIZATION {password}")
            if "ERROR" in auth_resp.upper():
                return False, f"TCP Auth failed! Check '{ENV_PASSWORD_VAR}'."

            macro_query = (
                "PING "
                "Listeners=${streamingtotallisteners} | "
                "Song=${streaminglastsongtitle}"
            )
            info_resp = send_tcp_command(sock, macro_query)
            return True, info_resp

    except Exception as e:
        return False, f"TCP Unreachable ({e})"


def verify_homecast_stream(ip, port):
    """Connects via raw socket to verify HOMEcast's ICY 200 OK stream header."""
    try:
        with socket.create_connection((ip, port), timeout=5) as sock:
            request = (
                f"GET / HTTP/1.0\r\nHost: {ip}:{port}\r\nUser-Agent:"
                " PythonMonitor/1.0\r\n\r\n"
            )
            sock.sendall(request.encode("utf-8"))

            response = sock.recv(1024).decode("utf-8", errors="ignore")
            first_line = (
                response.splitlines()[0] if response else "Empty response"
            )

            if "ICY 200 OK" in first_line or "200 OK" in first_line:
                return True, f"Active ({first_line})"
            return False, f"Unexpected header: {first_line}"

    except Exception as e:
        return False, f"Unreachable ({e})"


def restart_homecast(studio_name, ip, password):
    """Connects to ProppFrexx TCP control and restarts the HOMEcast server."""
    try:
        with socket.create_connection((ip, TCP_PORT), timeout=5) as sock:
            auth_resp = send_tcp_command(sock, f"AUTHORIZATION {password}")
            if "ERROR" in auth_resp.upper():
                log(
                    f"❌ {studio_name} ({ip}) | TCP Auth failed! Check"
                    f" '{ENV_PASSWORD_VAR}'."
                )
                return

            stop_resp = send_tcp_command(
                sock, f"STREAMING_STOPSERVER {STREAM_NAME}"
            )
            log(f"   {studio_name} ({ip}) | Stop command sent ({stop_resp})")
            time.sleep(2)  # Give Windows time to release port 8000

            start_resp = send_tcp_command(
                sock, f"STREAMING_STARTSERVER {STREAM_NAME}"
            )
            log(f"✅ {studio_name} ({ip}) | Start command sent ({start_resp})")

    except Exception as e:
        log(
            f"❌ {studio_name} ({ip}) | Failed to send TCP restart"
            f" commands: {e}"
        )


def check_all_studios(allow_restart, password):
    for studio_name, last_octet in STUDIOS.items():
        ip = f"{SUBNET_PREFIX}{last_octet}"

        tcp_ok, tcp_details = verify_tcp_status(ip, password)
        stream_ok, stream_details = verify_homecast_stream(ip, HOMECAST_PORT)

        if tcp_ok and stream_ok:
            if SILENT_UNLESS_RESTART:
                continue
            log(
                f"✅ {studio_name} ({ip}) | "
                f"HOMEcast: {stream_details} | "
                f"TCP: {tcp_details}"
            )
        else:
            log(
                f"❌ {studio_name} ({ip}) | "
                f"HOMEcast: {stream_details} | "
                f"TCP: {tcp_details}"
            )
            if not stream_ok:
                if not tcp_ok:
                    log(
                        f"   {studio_name} ({ip}) | Skipping restart (TCP"
                        " control unavailable)."
                    )
                elif allow_restart:
                    log(
                        f"   {studio_name} ({ip}) | Restarting"
                        f" '{STREAM_NAME}'..."
                    )
                    restart_homecast(studio_name, ip, password)
                else:
                    log(
                        f"   {studio_name} ({ip}) | DRY RUN: Skipping restart"
                        " (use --restart to enable)."
                    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(
        description="Monitor and optionally restart ProppFrexx HOMEcast servers."
    )
    mode_group = parser.add_mutually_exclusive_group()
    mode_group.add_argument(
        "--dry-run",
        action="store_true",
        default=True,
        help="Check status without restarting servers (default).",
    )
    mode_group.add_argument(
        "--restart",
        action="store_true",
        help="Automatically restart any HOMEcast server that is down.",
    )
    parser.add_argument(
        "--run-once",
        action="store_true",
        help="Run a single check across all studios and exit.",
    )
    parser.add_argument(
        "--silent-unless-restart",
        action="store_true",
        help="Suppress routine logs; report studios with an inactive stream.",
    )
    args = parser.parse_args()

    SILENT_UNLESS_RESTART = args.silent_unless_restart
    allow_restart = args.restart
    tcp_password = get_tcp_password()

    mode_label = (
        "LIVE RESTART ENABLED"
        if allow_restart
        else "DRY-RUN MODE (read-only)"
    )
    schedule_label = (
        "Single Pass (--run-once)"
        if args.run_once
        else f"Continuous ({CHECK_INTERVAL_SECONDS}s interval)"
    )
    log(f"Starting HOMEcast monitor | {mode_label} | {schedule_label}")

    try:
        while True:
            check_all_studios(
                allow_restart=allow_restart, password=tcp_password
            )
            if args.run_once:
                break
            if not SILENT_UNLESS_RESTART:
                print("-" * 85)
            time.sleep(CHECK_INTERVAL_SECONDS)
    except KeyboardInterrupt:
        log("Monitor stopped by user.")

