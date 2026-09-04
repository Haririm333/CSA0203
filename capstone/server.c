// server.c - Mini Chat & File Sharing Server
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <errno.h>

#define PORT 8080
#define MAX_CLIENTS 50
#define BUFFER_SIZE 1024
#define USERNAME_LEN 32
#define PASSWORD_LEN 32

typedef struct {
    int sockfd;
    char username[USERNAME_LEN];
    int authenticated;
} client_t;

client_t *clients[MAX_CLIENTS];
pthread_mutex_t clients_mutex = PTHREAD_MUTEX_INITIALIZER;
int client_count = 0;

// ==================== AUTHENTICATION ====================
int register_user(const char *username, const char *password) {
    FILE *fp = fopen("users.db", "a+");
    if (!fp) return 0;

    char line[128];
    while (fgets(line, sizeof(line), fp)) {
        char stored_user[USERNAME_LEN];
        sscanf(line, "%[^:]", stored_user);
        if (strcmp(stored_user, username) == 0) {
            fclose(fp);
            return 0; // already exists
        }
    }

    fprintf(fp, "%s:%s\n", username, password);
    fclose(fp);
    return 1;
}

int authenticate_user(const char *username, const char *password) {
    FILE *fp = fopen("users.db", "r");
    if (!fp) return 0;

    char line[128];
    while (fgets(line, sizeof(line), fp)) {
        char stored_user[USERNAME_LEN], stored_pass[PASSWORD_LEN];
        sscanf(line, "%[^:]:%s", stored_user, stored_pass);
        if (strcmp(stored_user, username) == 0 && strcmp(stored_pass, password) == 0) {
            fclose(fp);
            return 1;
        }
    }
    fclose(fp);
    return 0;
}

// ==================== CLIENT MANAGEMENT ====================
void add_client(client_t *cl) {
    pthread_mutex_lock(&clients_mutex);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (!clients[i]) {
            clients[i] = cl;
            client_count++;
            break;
        }
    }
    pthread_mutex_unlock(&clients_mutex);
}

void remove_client(int sockfd) {
    pthread_mutex_lock(&clients_mutex);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i] && clients[i]->sockfd == sockfd) {
            clients[i] = NULL;
            client_count--;
            break;
        }
    }
    pthread_mutex_unlock(&clients_mutex);
}

void broadcast_message(const char *message, int sender_fd) {
    pthread_mutex_lock(&clients_mutex);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i] && clients[i]->sockfd != sender_fd && clients[i]->authenticated) {
            if (send(clients[i]->sockfd, message, strlen(message), 0) < 0) {
                perror("send failed");
            }
        }
    }
    pthread_mutex_unlock(&clients_mutex);
}

// ==================== FILE RECEIVE ====================
void receive_file(int sockfd, const char *filename) {
    char path[256];
    snprintf(path, sizeof(path), "received_%s", filename);

    FILE *fp = fopen(path, "wb");
    if (!fp) {
        send(sockfd, "ERROR: Cannot create file\n", 26, 0);
        return;
    }

    char buffer[BUFFER_SIZE];
    int bytes;

    // First receive file size
    long filesize = 0;
    recv(sockfd, &filesize, sizeof(filesize), 0);

    long received = 0;
    while (received < filesize) {
        bytes = recv(sockfd, buffer, BUFFER_SIZE, 0);
        if (bytes <= 0) break;
        fwrite(buffer, 1, bytes, fp);
        received += bytes;
    }

    fclose(fp);

    char msg[128];
    snprintf(msg, sizeof(msg), "FILE_RECEIVED:%s\n", filename);
    send(sockfd, msg, strlen(msg), 0);

    // Notify others
    char notify[256];
    snprintf(notify, sizeof(notify), "[SERVER] File '%s' received from a user\n", filename);
    broadcast_message(notify, sockfd);
}

// ==================== CLIENT HANDLER THREAD ====================
void *handle_client(void *arg) {
    client_t *cli = (client_t *)arg;
    char buffer[BUFFER_SIZE];
    int bytes;

    // ===== AUTHENTICATION PHASE =====
    send(cli->sockfd, "WELCOME: Enter REGISTER <user> <pass> or LOGIN <user> <pass>\n", 62, 0);

    while (!cli->authenticated) {
        memset(buffer, 0, BUFFER_SIZE);
        bytes = recv(cli->sockfd, buffer, BUFFER_SIZE - 1, 0);
        if (bytes <= 0) {
            close(cli->sockfd);
            free(cli);
            pthread_exit(NULL);
        }
        buffer[bytes] = '\0';

        char cmd[16], user[USERNAME_LEN], pass[PASSWORD_LEN];
        if (sscanf(buffer, "%s %s %s", cmd, user, pass) == 3) {
            if (strcmp(cmd, "REGISTER") == 0) {
                if (register_user(user, pass)) {
                    send(cli->sockfd, "REGISTER_OK\n", 12, 0);
                } else {
                    send(cli->sockfd, "REGISTER_FAIL: Username exists\n", 32, 0);
                }
            } else if (strcmp(cmd, "LOGIN") == 0) {
                if (authenticate_user(user, pass)) {
                    strcpy(cli->username, user);
                    cli->authenticated = 1;
                    send(cli->sockfd, "LOGIN_OK\n", 9, 0);

                    char join_msg[128];
                    snprintf(join_msg, sizeof(join_msg), "[SERVER] %s joined the chat\n", user);
                    broadcast_message(join_msg, cli->sockfd);
                } else {
                    send(cli->sockfd, "LOGIN_FAIL\n", 11, 0);
                }
            }
        }
    }

    add_client(cli);

    // ===== MAIN CHAT + FILE LOOP =====
    while (1) {
        memset(buffer, 0, BUFFER_SIZE);
        bytes = recv(cli->sockfd, buffer, BUFFER_SIZE - 1, 0);
        if (bytes <= 0) break;

        buffer[bytes] = '\0';

        // File transfer command: SENDFILE <filename>
        if (strncmp(buffer, "SENDFILE ", 9) == 0) {
            char filename[128];
            sscanf(buffer + 9, "%s", filename);
            receive_file(cli->sockfd, filename);
            continue;
        }

        // Exit
        if (strncmp(buffer, "EXIT", 4) == 0) {
            break;
        }

        // Normal chat message
        char msg[BUFFER_SIZE + 64];
        snprintf(msg, sizeof(msg), "%s: %s", cli->username, buffer);
        broadcast_message(msg, cli->sockfd);
    }

    // Cleanup
    char leave_msg[128];
    snprintf(leave_msg, sizeof(leave_msg), "[SERVER] %s left the chat\n", cli->username);
    broadcast_message(leave_msg, cli->sockfd);

    remove_client(cli->sockfd);
    close(cli->sockfd);
    free(cli);
    pthread_exit(NULL);
}

// ==================== MAIN ====================
int main() {
    int server_fd, new_sock;
    struct sockaddr_in address;
    int opt = 1;
    socklen_t addrlen = sizeof(address);

    // Create socket
    if ((server_fd = socket(AF_INET, SOCK_STREAM, 0)) == 0) {
        perror("socket failed");
        exit(EXIT_FAILURE);
    }

    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(PORT);

    if (bind(server_fd, (struct sockaddr *)&address, sizeof(address)) < 0) {
        perror("bind failed");
        exit(EXIT_FAILURE);
    }

    if (listen(server_fd, 10) < 0) {
        perror("listen failed");
        exit(EXIT_FAILURE);
    }

    printf("=== Mini Chat & File Sharing Server ===\n");
    printf("Listening on port %d...\n", PORT);
    printf("Waiting for clients...\n\n");

    while (1) {
        new_sock = accept(server_fd, (struct sockaddr *)&address, &addrlen);
        if (new_sock < 0) {
            perror("accept");
            continue;
        }

        client_t *cli = (client_t *)malloc(sizeof(client_t));
        cli->sockfd = new_sock;
        cli->authenticated = 0;
        memset(cli->username, 0, USERNAME_LEN);

        pthread_t tid;
        pthread_create(&tid, NULL, handle_client, (void *)cli);
        pthread_detach(tid);
    }

    close(server_fd);
    return 0;
}