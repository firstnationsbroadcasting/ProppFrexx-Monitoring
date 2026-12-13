
import socket

# --- CONFIGURATION ---
HOST = "192.168.95.64"  # IP address of your ProppFrexx PC
TCP_PORT = 8052  # TCP Port set in General Settings > GPIO/Remoting
HOMECAST_PORT = 8000  # HOMEcast server port
PASSWORD = "radio94.5fm"  # Authorization Password set in GPIO/Remoting
# ---------------------


def send_command(sock, command):
    """Sends a UTF-8 command terminated by a double CRLF and reads the response."""
    payload = f"{command}\r\n\r\n".encode("utf-8")
    sock.sendall(payload)
    return sock.recv(4096).decode("utf-8", errors="ignore").strip()


def check_homecast_stream(ip, port):
    """Connects via raw socket to handle HOMEcast's ICY 200 OK stream header."""
    try:
        with socket.create_connection((ip, port), timeout=5) as sock:
            # Send a standard stream GET request
            request = (
                f"GET / HTTP/1.0\r\nHost: {ip}:{port}\r\nUser-Agent:"
                " PythonMonitor/1.0\r\n\r\n"
            )
            sock.sendall(request.encode("utf-8"))

            # Read the response headers
            response = sock.recv(1024).decode("utf-8", errors="ignore")
            first_line = (
                response.splitlines()[0] if response else "Empty response"
            )

            if "ICY 200 OK" in first_line or "200 OK" in first_line:
                return True, f"Active ({first_line})"
            return False, f"Unexpected header: {first_line}"

    except Exception as e:
        return False, f"Unreachable ({e})"


def verify_connection():
    print(f"Checking ProppFrexx at {HOST}...")

    # 1. Verify TCP Remote Control & Global Streaming Macros
    try:
        with socket.create_connection((HOST, TCP_PORT), timeout=5) as sock:
            auth_resp = send_command(sock, f"AUTHORIZATION {PASSWORD}")
            if "ERROR" in auth_resp.upper():
                print(
                    "❌ TCP Auth failed! Check your Authorization Password."
                )
                return

            macro_query = (
                "PING "
                "TotalListeners=${streamingtotallisteners} | "
                "LastSong=${streaminglastsongtitle}"
            )
            tcp_resp = send_command(sock, macro_query)
            print(f"[TCP Remote OK]   : {tcp_resp}")

    except Exception as e:
        print(f"❌ TCP Remote Control failed: {e}")

    # 2. Verify HOMEcast Server on port 8000
    is_running, details = check_homecast_stream(HOST, HOMECAST_PORT)
    if is_running:
        print(f"[HOMEcast OK]     : {details}")
    else:
        print(f"❌ [HOMEcast DOWN] : {details}")


if __name__ == "__main__":
    verify_connection()

