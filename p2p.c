#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <sys/socket.h>
#include <time.h>

#define MAX 20
#define SIZE 700

typedef struct {
    char name[50], ip[50];
    int port;
} Peer;

typedef enum { RELEASED, WANTED, HELD } State;

Peer peers[MAX], deferred[MAX];
int peer_count = 0, deferred_count = 0;
int my_port, clock_value = 0, request_time = 0;
int expected = 0, received = 0;
char username[50];
State state = RELEASED;

pthread_mutex_t peer_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t clock_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t ra_lock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t ra_cond = PTHREAD_COND_INITIALIZER;
int deferred_time[MAX];

int next_time(void)
{
    pthread_mutex_lock(&clock_lock);
    int t = ++clock_value;
    pthread_mutex_unlock(&clock_lock);
    return t;
}

void update_time(int t)
{
    pthread_mutex_lock(&clock_lock);
    if (clock_value < t) clock_value = t;
    clock_value++;
    pthread_mutex_unlock(&clock_lock);
}

int send_all(int fd, char *msg)
{
    int sent = 0, len = strlen(msg);
    while (sent < len) {
        int n = send(fd, msg + sent, len - sent, MSG_NOSIGNAL);
        if (n <= 0) return -1;
        sent += n;
    }
    return 0;
}

int send_packet(char *ip, int port, char *type, int t, char *data)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr;
    char packet[SIZE];

    if (fd < 0) return -1;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);

    if (inet_pton(AF_INET, ip, &addr.sin_addr) <= 0 ||
        connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }

    snprintf(packet, sizeof(packet), "%s|%s|%d|%d|%s\n",
             type, username, my_port, t, data);
    int result = send_all(fd, packet);
    close(fd);
    return result;
}

void add_peer(char *name, char *ip, int port)
{
    pthread_mutex_lock(&peer_lock);
    for (int i = 0; i < peer_count; i++) {
        if (peers[i].port == port && !strcmp(peers[i].name, name)) {
            strcpy(peers[i].ip, ip);
            pthread_mutex_unlock(&peer_lock);
            return;
        }
    }
    if (peer_count < MAX) {
        strcpy(peers[peer_count].name, name);
        strcpy(peers[peer_count].ip, ip);
        peers[peer_count++].port = port;
    }
    pthread_mutex_unlock(&peer_lock);
}

int earlier(int t1, char *n1, int p1, int t2, char *n2, int p2)
{
    if (t1 != t2) return t1 < t2;
    if (strcmp(n1, n2)) return strcmp(n1, n2) < 0;
    return p1 < p2;
}

void reply_request(char *ip, int port, int request_t)
{
    char data[30];
    sprintf(data, "%d", request_t);
    send_packet(ip, port, "REPLY", next_time(), data);
}

void handle_packet(char *msg, char *ip)
{
    char *type, *name, *p, *ts, *data, *save;
    int port, t;

    type = strtok_r(msg, "|", &save);
    name = strtok_r(NULL, "|", &save);
    p = strtok_r(NULL, "|", &save);
    ts = strtok_r(NULL, "|", &save);
    data = save;
    if (!type || !name || !p || !ts) return;

    port = atoi(p);
    t = atoi(ts);
    update_time(t);
    add_peer(name, ip, port);

    if (!strcmp(type, "PUBLIC")) {
        printf("\n[%s] %s\n> ", name, data);
    }
    else if (!strcmp(type, "PRIVATE")) {
        char *to = data;
        char *message = strchr(data, '|');
        if (message) {
            *message++ = '\0';
            if (!strcmp(to, username))
                printf("\n[%s - PRIVATE] %s\n> ", name, message);
        }
    }
    else if (!strcmp(type, "REQUEST")) {
        int defer = 0;
        pthread_mutex_lock(&ra_lock);
        if (state == HELD ||
            (state == WANTED && earlier(request_time, username, my_port,
                                         t, name, port))) {
            if (deferred_count < MAX) {
                strcpy(deferred[deferred_count].name, name);
                strcpy(deferred[deferred_count].ip, ip);
                deferred[deferred_count].port = port;
                deferred_time[deferred_count++] = t;
            }
            defer = 1;
        }
        pthread_mutex_unlock(&ra_lock);
        if (!defer) reply_request(ip, port, t);
    }
    else if (!strcmp(type, "REPLY")) {
        int reply_for = atoi(data);
        pthread_mutex_lock(&ra_lock);
        if (state == WANTED && reply_for == request_time) {
            received++;
            if (received >= expected) pthread_cond_signal(&ra_cond);
        }
        pthread_mutex_unlock(&ra_lock);
    }
    fflush(stdout);
}

int read_line(int fd, char *msg)
{
    int i = 0, n;
    char c;
    while (i < SIZE - 1 && (n = recv(fd, &c, 1, 0)) > 0) {
        if (c == '\n') break;
        msg[i++] = c;
    }
    msg[i] = '\0';
    return i;
}

void *client_handler(void *arg)
{
    int fd = *(int *)arg;
    char msg[SIZE], ip[50] = "127.0.0.1";
    struct sockaddr_in addr;
    socklen_t len = sizeof(addr);
    free(arg);

    if (getpeername(fd, (struct sockaddr *)&addr, &len) == 0)
        inet_ntop(AF_INET, &addr.sin_addr, ip, sizeof(ip));
    if (read_line(fd, msg) > 0) handle_packet(msg, ip);
    close(fd);
    return NULL;
}

void *server(void *arg)
{
    int s, opt = 1;
    struct sockaddr_in addr;
    (void)arg;

    s = socket(AF_INET, SOCK_STREAM, 0);
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(my_port);

    if (bind(s, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        return NULL;
    }
    listen(s, MAX);
    printf("Receiver started on port %d\n", my_port);

    while (1) {
        int *fd = malloc(sizeof(int));
        pthread_t thread;
        *fd = accept(s, NULL, NULL);
        if (*fd < 0) { free(fd); continue; }
        if (pthread_create(&thread, NULL, client_handler, fd) == 0)
            pthread_detach(thread);
        else { close(*fd); free(fd); }
    }
    return NULL;
}

void connect_peer(char *ip, int port)
{
    char name[50];
    printf("Enter peer username: ");
    scanf("%49s", name);
    add_peer(name, ip, port);
    printf("Peer added.\n");
}

void show_peers(void)
{
    pthread_mutex_lock(&peer_lock);
    printf("\n--- Peers ---\n");
    if (!peer_count) printf("No peers added.\n");
    for (int i = 0; i < peer_count; i++)
        printf("%s  %s:%d\n", peers[i].name, peers[i].ip, peers[i].port);
    pthread_mutex_unlock(&peer_lock);
}

void send_message(char *input)
{
    char name[50], text[500], data[550];
    int is_private = 0, sent = 0, t;
    Peer list[MAX];
    int n = 0;

    if (sscanf(input, "/private %49s %499[^\n]", name, text) == 2)
        is_private = 1;
    else {
        strcpy(text, input);
        text[strcspn(text, "\n")] = '\0';
    }
    if (!text[0]) return;

    pthread_mutex_lock(&peer_lock);
    for (int i = 0; i < peer_count; i++)
        if (!is_private || !strcmp(peers[i].name, name)) list[n++] = peers[i];
    pthread_mutex_unlock(&peer_lock);

    t = next_time();
    for (int i = 0; i < n; i++) {
        if (is_private) {
            snprintf(data, sizeof(data), "%s|%s", name, text);
            if (send_packet(list[i].ip, list[i].port, "PRIVATE", t, data) == 0) sent++;
        } else if (send_packet(list[i].ip, list[i].port, "PUBLIC", t, text) == 0)
            sent++;
    }

    if (is_private)
        printf(sent ? "Private message sent.\n" : "Peer not found or send failed.\n");
    else printf("Public message sent to %d peer(s).\n", sent);
}

void request_resource(void)
{
    Peer list[MAX];
    int n, t;
    char data[30];

    pthread_mutex_lock(&peer_lock);
    n = peer_count;
    for (int i = 0; i < n; i++) list[i] = peers[i];
    pthread_mutex_unlock(&peer_lock);

    t = next_time();
    pthread_mutex_lock(&ra_lock);
    state = WANTED;
    request_time = t;
    expected = n;
    received = 0;
    pthread_mutex_unlock(&ra_lock);

    sprintf(data, "%d", t);
    for (int i = 0; i < n; i++) {
        if (send_packet(list[i].ip, list[i].port, "REQUEST", t, data) < 0) {
            pthread_mutex_lock(&ra_lock);
            expected--;
            if (received >= expected) pthread_cond_signal(&ra_cond);
            pthread_mutex_unlock(&ra_lock);
        }
    }

    pthread_mutex_lock(&ra_lock);
    while (received < expected) pthread_cond_wait(&ra_cond, &ra_lock);
    state = HELD;
    pthread_mutex_unlock(&ra_lock);
    printf("Permission received. Entering critical section.\n");
}

void release_resource(void)
{
    Peer list[MAX];
    int times[MAX], n;

    pthread_mutex_lock(&ra_lock);
    state = RELEASED;
    n = deferred_count;
    for (int i = 0; i < n; i++) {
        list[i] = deferred[i];
        times[i] = deferred_time[i];
    }
    deferred_count = 0;
    pthread_mutex_unlock(&ra_lock);

    for (int i = 0; i < n; i++)
        reply_request(list[i].ip, list[i].port, times[i]);
    printf("Critical section released.\n");
}

void access_resource(void)
{
    char text[500], timestamp[30];
    time_t now;
    struct tm *timeinfo;
    int t;

    request_resource();

    printf("You have permission. Text to write: ");
    if (!fgets(text, sizeof(text), stdin)) {
        release_resource();
        return;
    }
    text[strcspn(text, "\n")] = '\0';

    if (text[0]) {
        time(&now);
        timeinfo = localtime(&now);
        strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S", timeinfo);
        t = next_time();

        FILE *file = fopen("shared_resource.txt", "a");
        if (file) {
            fprintf(file, "[%s] [Lamport: %d] %s: %s\n",timestamp, t, username, text);
            fclose(file);
            printf("Written to shared_resource.txt\n");
        } else perror("File error");
    }
    release_resource();
}

int main(void)
{
    pthread_t t;
    char input[SIZE], ip[50];
    int port;

    printf("Username: ");
    scanf("%49s", username);
    printf("Port: ");
    if (scanf("%d", &my_port) != 1 || my_port < 1 || my_port > 65535)
        return printf("Invalid port.\n"), 1;
    getchar();

    pthread_create(&t, NULL, server, NULL);
    pthread_detach(t);
    sleep(1);

    printf("\nCommands: \n/connect IP PORT \n/peers \n/private NAME MESSAGE\n/resource \n/help \n/quit\nNormal text = public message\n");

    while (1) {
        printf("\n> ");
        if (!fgets(input, sizeof(input), stdin)) break;

        if (!strncmp(input, "/connect ", 9)) {
            if (sscanf(input, "/connect %49s %d", ip, &port) == 2)
                connect_peer(ip, port);
            else printf("Usage: /connect IP PORT\n");
        } else if (!strncmp(input, "/peers", 6)) show_peers();
        else if (!strncmp(input, "/private ", 9)) send_message(input);
        else if (!strncmp(input, "/resource", 9)) access_resource();
        else if (!strncmp(input, "/help", 5))
            printf("/connect IP PORT\n/peers\n/private NAME MESSAGE\n/resource\n/quit\n");
        else if (!strncmp(input, "/quit", 5)) exit(0);
        else send_message(input);
    }
    return 0;
}

