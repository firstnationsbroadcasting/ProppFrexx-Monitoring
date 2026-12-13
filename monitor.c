#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define SUBNET_PREFIX "192.168.95."
#define HOMECAST_PORT 8000
#define TCP_PORT 8052
#define STREAM_NAME "HOMEcast"
#define PASSWORD_ENV "PROPPFREXX_TCP_PASSWORD"
#define CHECK_INTERVAL_SECONDS 30
#define SOCKET_TIMEOUT_SECONDS 5
#define RESPONSE_SIZE 4096

typedef struct { const char *name; int last_octet; } Studio;
static const Studio STUDIOS[] = {
    {"studio1", 61}, {"studio2", 62}, {"studio3", 63},
    {"studio4", 64}, {"studio5", 65}
};
static volatile sig_atomic_t running = 1;
static bool silent_unless_restart = false;

static void handle_signal(int sig) { (void)sig; running = 0; }

static void log_message(const char *message, bool force) {
    if (silent_unless_restart && !force) return;
    time_t now = time(NULL);
    struct tm local;
    char stamp[32];
    localtime_r(&now, &local);
    strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", &local);
    printf("[%s] %s\n", stamp, message);
    fflush(stdout);
}

static int connect_with_timeout(const char *ip, int port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd); return -1;
    }
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1) { close(fd); errno = EINVAL; return -1; }
    int rc = connect(fd, (struct sockaddr *)&addr, sizeof addr);
    if (rc < 0 && errno != EINPROGRESS) { close(fd); return -1; }
    if (rc < 0) {
        fd_set wfds; FD_ZERO(&wfds); FD_SET(fd, &wfds);
        struct timeval tv = {.tv_sec = SOCKET_TIMEOUT_SECONDS, .tv_usec = 0};
        rc = select(fd + 1, NULL, &wfds, NULL, &tv);
        if (rc <= 0) { if (rc == 0) errno = ETIMEDOUT; close(fd); return -1; }
        int error = 0; socklen_t len = sizeof error;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &len) < 0 || error) {
            if (error) errno = error;
            close(fd);
            return -1;
        }
    }
    if (fcntl(fd, F_SETFL, flags) < 0) { close(fd); return -1; }
    struct timeval timeout = {.tv_sec = SOCKET_TIMEOUT_SECONDS, .tv_usec = 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
    return fd;
}

static int send_all(int fd, const char *data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, data + sent, len - sent, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        sent += (size_t)n;
    }
    return 0;
}

static void trim_response(char *s) {
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\r' || s[n - 1] == '\n' || s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = '\0';
    size_t start = 0;
    while (s[start] == '\r' || s[start] == '\n' || s[start] == ' ' || s[start] == '\t') start++;
    if (start) memmove(s, s + start, strlen(s + start) + 1);
}

static int send_command(int fd, const char *command, char *response, size_t cap) {
    char payload[2048];
    int n = snprintf(payload, sizeof payload, "%s\r\n\r\n", command);
    if (n < 0 || (size_t)n >= sizeof payload || send_all(fd, payload, (size_t)n) < 0) return -1;
    ssize_t got;
    do { got = recv(fd, response, cap - 1, 0); } while (got < 0 && errno == EINTR);
    if (got < 0) return -1;
    response[got] = '\0';
    trim_response(response);
    return 0;
}

static bool contains_error(const char *s) {
    for (; *s; s++) if (strncasecmp(s, "ERROR", 5) == 0) return true;
    return false;
}

static bool verify_tcp(const char *ip, const char *password, char *details, size_t cap) {
    int fd = connect_with_timeout(ip, TCP_PORT);
    if (fd < 0) { snprintf(details, cap, "TCP Unreachable (%s)", strerror(errno)); return false; }
    char command[1024], response[RESPONSE_SIZE];
    snprintf(command, sizeof command, "AUTHORIZATION %s", password);
    if (send_command(fd, command, response, sizeof response) < 0) {
        snprintf(details, cap, "TCP Unreachable (%s)", strerror(errno)); close(fd); return false;
    }
    if (contains_error(response)) {
        snprintf(details, cap, "TCP Auth failed! Check '%s'.", PASSWORD_ENV); close(fd); return false;
    }
    const char *query = "PING Listeners=${streamingtotallisteners} | Song=${streaminglastsongtitle}";
    if (send_command(fd, query, response, sizeof response) < 0) {
        snprintf(details, cap, "TCP Unreachable (%s)", strerror(errno)); close(fd); return false;
    }
    snprintf(details, cap, "%s", response);
    close(fd);
    return true;
}

static bool verify_stream(const char *ip, char *details, size_t cap) {
    int fd = connect_with_timeout(ip, HOMECAST_PORT);
    if (fd < 0) { snprintf(details, cap, "Unreachable (%s)", strerror(errno)); return false; }
    char request[256], response[1024];
    snprintf(request, sizeof request, "GET / HTTP/1.0\r\nHost: %s:%d\r\nUser-Agent: CMonitor/1.0\r\n\r\n", ip, HOMECAST_PORT);
    if (send_all(fd, request, strlen(request)) < 0) {
        snprintf(details, cap, "Unreachable (%s)", strerror(errno)); close(fd); return false;
    }
    ssize_t n;
    do { n = recv(fd, response, sizeof response - 1, 0); } while (n < 0 && errno == EINTR);
    if (n < 0) { snprintf(details, cap, "Unreachable (%s)", strerror(errno)); close(fd); return false; }
    close(fd);
    response[n] = '\0';
    char *line_end = strpbrk(response, "\r\n");
    if (line_end) *line_end = '\0';
    const char *line = n ? response : "Empty response";
    if (strstr(line, "ICY 200 OK") || strstr(line, "200 OK")) {
        snprintf(details, cap, "Active (%.1000s)", line); return true;
    }
    snprintf(details, cap, "Unexpected header: %.1000s", line);
    return false;
}

static void restart_stream(const char *studio, const char *ip, const char *password) {
    int fd = connect_with_timeout(ip, TCP_PORT);
    if (fd < 0) {
        char msg[512]; snprintf(msg, sizeof msg, "❌ %s (%s) | Failed to send TCP restart commands: %s", studio, ip, strerror(errno)); log_message(msg, true); return;
    }
    char command[1024], response[RESPONSE_SIZE], msg[1024];
    snprintf(command, sizeof command, "AUTHORIZATION %s", password);
    if (send_command(fd, command, response, sizeof response) < 0 || contains_error(response)) {
        snprintf(msg, sizeof msg, "❌ %s (%s) | TCP Auth failed! Check '%s'.", studio, ip, PASSWORD_ENV); log_message(msg, true); close(fd); return;
    }
    snprintf(command, sizeof command, "STREAMING_STOPSERVER %s", STREAM_NAME);
    if (send_command(fd, command, response, sizeof response) < 0) {
        snprintf(msg, sizeof msg, "❌ %s (%s) | Failed to send TCP restart commands: %s", studio, ip, strerror(errno)); log_message(msg, true); close(fd); return;
    }
    snprintf(msg, sizeof msg, "   %s (%s) | Stop command sent (%.900s)", studio, ip, response); log_message(msg, true);
    struct timespec pause = {.tv_sec = 2, .tv_nsec = 0};
    while (nanosleep(&pause, &pause) < 0 && errno == EINTR) {}
    snprintf(command, sizeof command, "STREAMING_STARTSERVER %s", STREAM_NAME);
    if (send_command(fd, command, response, sizeof response) < 0) {
        snprintf(msg, sizeof msg, "❌ %s (%s) | Failed to send TCP restart commands: %s", studio, ip, strerror(errno)); log_message(msg, true); close(fd); return;
    }
    snprintf(msg, sizeof msg, "✅ %s (%s) | Start command sent (%.900s)", studio, ip, response); log_message(msg, true);
    close(fd);
}

static void check_studios(bool allow_restart, const char *password) {
    for (size_t i = 0; i < sizeof STUDIOS / sizeof STUDIOS[0]; i++) {
        char ip[32], tcp[RESPONSE_SIZE], stream[1024], msg[2048];
        snprintf(ip, sizeof ip, "%s%d", SUBNET_PREFIX, STUDIOS[i].last_octet);
        bool tcp_ok = verify_tcp(ip, password, tcp, sizeof tcp);
        bool stream_ok = verify_stream(ip, stream, sizeof stream);
        if (stream_ok) {
            if (!silent_unless_restart && tcp_ok) {
                snprintf(msg, sizeof msg, "✅ %s (%s) | HOMEcast: %s | TCP: %.700s", STUDIOS[i].name, ip, stream, tcp);
                log_message(msg, false);
            } else if (!silent_unless_restart) {
                snprintf(msg, sizeof msg, "❌ %s (%s) | HOMEcast: %s | TCP: %.700s", STUDIOS[i].name, ip, stream, tcp);
                log_message(msg, false);
            }
            continue;
        }
        snprintf(msg, sizeof msg, "❌ %s (%s) | HOMEcast: %s | TCP: %.700s", STUDIOS[i].name, ip, stream, tcp);
        log_message(msg, true);
        if (!stream_ok) {
            if (!tcp_ok) {
                snprintf(msg, sizeof msg, "   %s (%s) | Skipping restart (TCP control unavailable).", STUDIOS[i].name, ip); log_message(msg, true);
            } else if (allow_restart) {
                snprintf(msg, sizeof msg, "   %s (%s) | Restarting '%s'...", STUDIOS[i].name, ip, STREAM_NAME); log_message(msg, true);
                restart_stream(STUDIOS[i].name, ip, password);
            } else {
                snprintf(msg, sizeof msg, "   %s (%s) | DRY RUN: Skipping restart (use --restart to enable).", STUDIOS[i].name, ip); log_message(msg, true);
            }
        }
    }
}

static void usage(const char *program) {
    printf("Usage: %s [--dry-run | --restart] [--run-once] [--silent-unless-restart]\n", program);
    puts("Monitor ProppFrexx HOMEcast servers. Default mode is read-only.");
}

int main(int argc, char **argv) {
    bool allow_restart = false, run_once = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--restart")) allow_restart = true;
        else if (!strcmp(argv[i], "--dry-run")) allow_restart = false;
        else if (!strcmp(argv[i], "--run-once")) run_once = true;
        else if (!strcmp(argv[i], "--silent-unless-restart")) silent_unless_restart = true;
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) { usage(argv[0]); return 0; }
        else { fprintf(stderr, "Unknown option: %s\n", argv[i]); usage(argv[0]); return 2; }
    }
    const char *password = getenv(PASSWORD_ENV);
    if (!password || !*password) {
        log_message("❌ Error: Environment variable 'PROPPFREXX_TCP_PASSWORD' is not set.", true);
        return 1;
    }
    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);
    char msg[256];
    snprintf(msg, sizeof msg, "Starting HOMEcast monitor | %s | %s", allow_restart ? "LIVE RESTART ENABLED" : "DRY-RUN MODE (read-only)", run_once ? "Single Pass (--run-once)" : "Continuous (30s interval)");
    log_message(msg, false);
    while (running) {
        check_studios(allow_restart, password);
        if (run_once || !running) break;
        if (!silent_unless_restart) { puts("-------------------------------------------------------------------------------------"); fflush(stdout); }
        for (int i = 0; i < CHECK_INTERVAL_SECONDS && running; i++) sleep(1);
    }
    if (!silent_unless_restart) log_message("Monitor stopped by user.", false);
    return 0;
}
