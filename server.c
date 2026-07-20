#include <arpa/inet.h>
#include <asm-generic/errno-base.h>
#include <asm-generic/errno.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define BACKLOG 10

int open_socket(const char *port)
{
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
		sockfd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
		if (sockfd == -1) {
			perror("socket");
			continue;
		}

		if (bind(sockfd, p->ai_addr, p->ai_addrlen) == -1) {
			close(sockfd);
			perror("bind");
			continue;
		}

		break;
	}

	freeaddrinfo(servinfo);

	if (p == NULL) {
		fprintf(stderr, "Could not bind\n");
		exit(EXIT_FAILURE);
	}

	return sockfd;
}

#define USERNAME_SIZE 0x40

struct user {
	int sockfd;
	char username[USERNAME_SIZE];
	bool is_active;
};

int gc_accept_user(int sockfd, struct user *res)
{
	struct sockaddr_in their_addr;
	socklen_t addr_len = sizeof(their_addr);
	int status = 0;
	int bytes_read, bytes_sent;
	struct user user;

	memset(&user, 0, sizeof(user));
	user.is_active = false;

	user.sockfd = accept(sockfd, (struct sockaddr *)&their_addr, &addr_len);
	if (user.sockfd == -1) {
		if (errno == EAGAIN) {
			return EAGAIN;
		} else if (errno == EWOULDBLOCK) {
			return EWOULDBLOCK;
		} else {
			perror("accept user");
		}
		return -1;
	}

	bytes_read = recv(user.sockfd, user.username, USERNAME_SIZE - 1, 0);
	if (bytes_read == -1) {
		perror("recv username");
		status = -1;
	}
	if (bytes_read == 0) { // client shutdown
		return -1;
	}

	user.username[bytes_read] = '\0';

	bytes_sent = send(user.sockfd, &status, sizeof(int), 0);
	if (bytes_sent != sizeof(int)) {
		fprintf(stderr, "failed to send status code: %d\n", status);
		return -1;
	}

	fcntl(user.sockfd, F_SETFL, O_NONBLOCK);
	user.is_active = true;
	*res = user;
	return 0;
}

#define EDISCONNECTED 1

int gc_get_message(int userfd, char *res, int max_bytes)
{
	int bytes_read;

	bytes_read = read(userfd, res, max_bytes - 1);
	if (bytes_read == -1) {
		if (errno == EAGAIN) {
			return EAGAIN;
		} else if (errno == EWOULDBLOCK) {
			return EWOULDBLOCK;
		}

		return -1;
	}
	if (bytes_read == 0) { // user disconnected
		return EDISCONNECTED;
	}

	res[bytes_read] = '\0';
	return 0;
}

#define BUFFER_SIZE 256

int gc_send_message(struct user *from_user, struct user *to_user,
		    const char *msg, size_t len)
{
	char buf[1024];
	int written;

	written = snprintf(buf, sizeof(buf), "%s: %.*s", from_user->username, (int)len,
		 msg);

	if (written < 0)
		return -1;

	if ((size_t)written >= sizeof(buf))
		written = sizeof(buf) - 1;

	return send(to_user->sockfd, buf, written, 0);
}

int main(int argc, char *argv[])
{
	int sockfd;
	const char *port;

	if (argc != 2) {
		fprintf(stderr, "usage: hostgc port\n");
		exit(EXIT_FAILURE);
	}

	port = argv[1];
	sockfd = open_socket(port);
	fcntl(sockfd, F_SETFL, O_NONBLOCK);

	if (listen(sockfd, BACKLOG) == -1) {
		perror("listen");
		close(sockfd);
		exit(EXIT_FAILURE);
	}

	struct user users[BACKLOG];
	int user_count = 0;
	int status;
	char msg_buffer[BUFFER_SIZE];

	while (true) {
		if (user_count < BACKLOG) {
			status = gc_accept_user(sockfd, &users[user_count]);
			if (status == 0) {
				printf("user %s connected!\n",
				       users[user_count].username);
				user_count++;
			} else if (status == -1) {
				fprintf(stderr, "accept user failed\n");
				continue;
			}
		}

		for (int i = 0; i < user_count; ++i) {
			struct user *user = &users[i];
			if (!user->is_active)
				continue;

			status = gc_get_message(user->sockfd, msg_buffer,
						BUFFER_SIZE);
			if (status == 0) {
				printf("%s: %s\n", user->username, msg_buffer);

				// write send to all other users

				for (int j = 0; j < user_count; ++j) {
					if (j == i)
						continue;

					gc_send_message(user, &users[j], msg_buffer, BUFFER_SIZE);
				}
			} else if (status == EDISCONNECTED) {
				user->is_active = false;
				printf("user %s disconnected!\n",
				       user->username);
			} else if (status == -1) {
				fprintf(stderr, "get message failed\n");
			}
		}
	}

	close(sockfd);
	return 0;
}
