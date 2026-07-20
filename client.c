#include <asm-generic/errno-base.h>
#include <asm-generic/errno.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

int open_socket(const char *port)
{
	// check if group chat exists
	struct addrinfo hints, *servinfo, *p;
	int status;
	int sockfd;

	memset(&hints, 0, sizeof hints);
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_flags = AI_PASSIVE;

	if ((status = getaddrinfo(NULL, port, &hints, &servinfo)) != 0) {
		fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(status));
		exit(EXIT_FAILURE);
	}

	for (p = servinfo; p != NULL; p = p->ai_next) {
		if ((sockfd = socket(p->ai_family, p->ai_socktype,
				     p->ai_protocol)) == -1) {
			perror("socket");
			continue;
		}

		if (connect(sockfd, p->ai_addr, p->ai_addrlen) == -1) {
			close(sockfd);
			perror("connect");
			continue;
		}

		break;
	}

	freeaddrinfo(servinfo);

	if (p == NULL) {
		fprintf(stderr, "Failed to connect to %s\n", port);
		exit(EXIT_FAILURE);
	}

	return sockfd;
}

int gc_connect_user(int sockfd, const char *username)
{
	int username_len, bytes_sent;

	username_len = strlen(username);
	bytes_sent = send(sockfd, username, username_len, 0);

	// receive confirmation
	int connect_status, bytes_read;
	bytes_read = recv(sockfd, &connect_status, sizeof(int), 0);

	if (bytes_read != sizeof(int) || connect_status == -1)
		return -1;

	return 0;
}

int gc_send_message(int sockfd, const char *message, size_t len)
{
	int bytes_sent, bytes_remaining;
	const char *msg_buf = message;

	bytes_remaining = len;
	do {
		bytes_sent = send(sockfd, msg_buf, bytes_remaining, 0);
		if (bytes_sent == -1)
			return -1;

		bytes_remaining = len - bytes_sent;
		msg_buf += bytes_sent;
	} while (bytes_remaining != 0);
	return 0;
}

#define SERVER_CLOSED 1

int gc_get_message(int sockfd, char *message, size_t max_len)
{
	int bytes_read;

	bytes_read = recv(sockfd, message, max_len - 1, 0);
	if (bytes_read == 0) { // server closed
		return SERVER_CLOSED;
	}
	if (bytes_read == -1) {
		if (errno == EAGAIN) {
			return EAGAIN;
		}
		if (errno == EWOULDBLOCK) {
			return EWOULDBLOCK;
		}
		perror("recv message");
		return -1;
	}

	message[bytes_read] = '\0';
	return 0;
}

int main(int argc, char *argv[])
{
	int sockfd;
	const char *port, *username;

	if (argc != 3) {
		fprintf(stderr, "usage: gc port username\n");
		exit(EXIT_FAILURE);
	}

	port = argv[1];
	sockfd = open_socket(port);
	// fcntl(sockfd, F_SETFL, O_NONBLOCK);

	username = argv[2];
	if (gc_connect_user(sockfd, username) == -1) {
		fprintf(stderr, "failed to connect to group!");
		close(sockfd);
		exit(EXIT_FAILURE);
	}
	printf("connected with username: %s\n", username);

	char *line = NULL;
	size_t len = 0;
	ssize_t read;

	struct pollfd fds[2];

	fds[0].fd = STDIN_FILENO;
	fds[0].events = POLLIN;

	fds[1].fd = sockfd;
	fds[1].events = POLLIN;

	int status;
	char msg_buf[1024];

	while (true) {
		poll(fds, 2, -1);

		printf("> ");
		if (fds[0].revents & POLLIN) {
			read = getline(&line, &len, stdin);
			if (read == -1) {
				fprintf(stderr, "getline failed\n");
				break;
			}

			printf("%s\n", line);
			gc_send_message(sockfd, line, len);
		}

		if (fds[1].revents & POLLIN) {
			status = gc_get_message(sockfd, msg_buf, sizeof(msg_buf));
			if (status == 0) {
				printf("%s\n", msg_buf);
			} else if (status == -1) {
				fprintf(stderr, "failed to get message\n");
			}
		}
	}

	free(line);
	close(sockfd);
	return 0;
}
