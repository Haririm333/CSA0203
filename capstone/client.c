// client.c - Mini Chat & File Sharing Client
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define PORT 8080
#define BUFFER_SIZE 1024
#define SERVER_IP "127.0.0.1"

int sockfd;
int authenticated = 0;

void *receive_handler(void *arg) {
    char buffer[BUFFER_SIZE];
    int bytes;

    while (1) {
        memset(buffer, 0, BUFFER_SIZE);
        bytes = recv(sockfd, buffer, BUFFER_SIZE - 1, 0);
        if (bytes <= 0) {
            printf("\n[Disconnected from server]\n");
            exit(0);
        }
        buffer[bytes] = '\0';
        printf("%s", buffer);
        fflush(stdout);
    }
    return NULL;
}

void send_file(const char *filename) {
    FILE *fp = fopen(filename, "rb");
    if (!fp) {
        printf("Error: Cannot open file %s\n", filename);
        return;
    }

    // Send command
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "SENDFILE %s", filename);
    send(sockfd, cmd, strlen(cmd), 0);

    // Get file size
    fseek(fp, 0, SEEK_END);
    long filesize = ftell(fp);
    fseek(fp, 0, SEEK_SET);

    // Send file size
    send(sockfd, &filesize, sizeof(filesize), 0);

    // Send file in chunks
    char buffer[BUFFER_SIZE];
    size_t bytes;
    long sent = 0;

    while ((bytes = fread(buffer, 1, BUFFER_SIZE, fp)) > 0) {
        send(sockfd, buffer, bytes, 0);
        sent += bytes;
        printf("\rSending... %.1f%%", (sent * 100.0) / filesize);
        fflush(stdout);
    }
    printf("\nFile sent successfully!\n");

    fclose(fp);
}

int main() {
    struct sockaddr_in server_addr;
    char buffer[BUFFER_SIZE];
    pthread_t recv_thread;

    // Create socket
    sockfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sockfd < 0) {
        perror("socket");
        exit(1);
    }

    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(PORT);
    server_addr.sin_addr.s_addr = inet_addr(SERVER_IP);

    if (connect(sockfd, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        perror("connect");
        exit(1);
    }

    printf("=== Connected to Mini Chat Server ===\n");
    printf("Commands:\n");
    printf("  REGISTER <username> <password>\n");
    printf("  LOGIN <username> <password>\n");
    printf("  SENDFILE <filename>   (after login)\n");
    printf("  EXIT\n");
    printf("------------------------------------\n");

    // Start receive thread
    pthread_create(&recv_thread, NULL, receive_handler, NULL);
    pthread_detach(recv_thread);

    // Main input loop
    while (1) {
        memset(buffer, 0, BUFFER_SIZE);
        if (fgets(buffer, BUFFER_SIZE, stdin) == NULL) break;

        // Remove newline
        buffer[strcspn(buffer, "\n")] = 0;

        if (strlen(buffer) == 0) continue;

        if (strncmp(buffer, "SENDFILE ", 9) == 0) {
            if (!authenticated) {
                printf("Please login first!\n");
                continue;
            }
            char filename[128];
            sscanf(buffer + 9, "%s", filename);
            send_file(filename);
            continue;
        }

        send(sockfd, buffer, strlen(buffer), 0);

        if (strncmp(buffer, "LOGIN ", 6) == 0) {
            // Simple assumption - real check comes from server reply
            authenticated = 1;
        }

        if (strncmp(buffer, "EXIT", 4) == 0) {
            break;
        }
    }

    close(sockfd);
    return 0;
}