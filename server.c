#define _GNU_SOURCE

#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdlib.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <signal.h>
#include <getopt.h>

#include <sys/socket.h>
#include <sys/select.h>
#include <sys/un.h>

void exit_with_perror(const char* message) {
	char prefix[256];
    snprintf(prefix, sizeof(prefix), "Сервер (pid=%d): %s", getpid(), message);
	perror(prefix);
	exit(1);
}

void exit_with_error(const char* format, ...) {
	va_list args;
	va_start(args, format);
	fprintf(stderr, "Сервер (pid=%d): ", getpid());
	vfprintf(stderr, format, args);
	va_end(args);
	exit(1);
}

char* log_file_path = NULL;
int log_fd;

void init_log() {
	log_fd = open(log_file_path, O_CREAT | O_TRUNC | O_WRONLY, 0600);
	if (log_fd < 0) {
		exit_with_perror("Не получилось создать лог-файл");
	}
}

void log_message(const char* format, ...) {
	va_list args;
	va_start(args, format);
	if (log_fd >= 0) {
		dprintf(log_fd, "Сервер (pid=%d): ", getpid());
		vdprintf(log_fd, format, args);
	}
	va_end(args);
}

void ensure_valid_path_provided(const char* path) {
	if (path == NULL || path[0] != '/') {
		exit_with_error("Пути к файлам должны быть полными\n");
	}
}

#define MAX_CLIENTS 256
#define BUF_SIZE 128

typedef struct {
	int fd;
	char buf[BUF_SIZE];
	size_t len;
	int active;
} Client;

char* config_path = NULL;

char* socket_path = NULL;
int server_fd = -1;

Client clients[MAX_CLIENTS];
long server_state = 0;
volatile sig_atomic_t running = 1;

void update_server_state(long delta) {
	server_state += delta;
}

long get_server_state() {
	return server_state;
}

void parse_args(int argc, char** argv) {
	
	int opt;

	while ((opt = getopt(argc, argv, "c:l:h")) != -1) {
		switch (opt)
		{
			case 'c':
				config_path = optarg;
				break;
			
			case 'l':
				log_file_path = optarg;
				break;

			case 'h':
				printf("Поддерживаемые флаги: %s {-c /tmp/config/file/path} [-l /log/file/path]\n", argv[0]);
				exit(EXIT_SUCCESS);

			default:
				exit_with_error("Неизвестный флаг: -%c", optopt);
		}
	}
	
	if (!config_path) {
		exit_with_error("Не указан путь до конфигурационного файла (-c)");
	}
		
	ensure_valid_path_provided(config_path);

	if (!log_file_path) {
		log_file_path = "/tmp/brown_server.log";
	} else {
		ensure_valid_path_provided(log_file_path);
	}

}

void read_config() {
	FILE* config_file = fopen(config_path, "r");

	if (!config_file) {
		exit_with_perror("Не удалось открыть конфиг");
	}

	char line[PATH_MAX];
	if (!fgets(line, sizeof(line), config_file)) {
		fclose(config_file);
		exit_with_error("Конфиг пуст, либо произошла ошибка во время чтения конфига");
	}
	fclose(config_file);
	
	line[strcspn(line, "\r\n")] = '\0';

	ensure_valid_path_provided(line);
	
	socket_path = strdup(line);
	if (!socket_path) {
		exit_with_perror("Ошибка выполнения strdup");
	}

	if (strncmp(socket_path, "/tmp/", 5) != 0) {
        exit_with_error("Сокет должен находиться в папке /tmp");
    }
	
	log_message("Конфиг прочитан. Путь до сокета: %s\n", socket_path);
}

void init_socket() {
	unlink(socket_path);

	server_fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (server_fd < 0) {
		exit_with_perror("Ошибка выполнения socket()");
	}

	int flags = fcntl(server_fd, F_GETFL, 0);
	if (flags < 0 || fcntl(server_fd, F_SETFL, flags | O_NONBLOCK) < 0) {
		exit_with_perror("Ошибка выполнения fcntl(O_NONBLOCK)");
	}

	struct sockaddr_un addr = {0};
	addr.sun_family = AF_UNIX;
	strncpy(addr.sun_path, socket_path, sizeof(addr.sun_path) - 1);

	if (bind(server_fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
		exit_with_perror("Ошибка выполнения bind()");
	}

	if (listen(server_fd, MAX_CLIENTS) < 0) {
		exit_with_perror("Ошибка выполнения listen()");
	}

	log_message("Инициализирован серверный сокет: %s (fd = %d)\n", socket_path, server_fd);
}

int find_free_client_index() {
	for (int i = 0; i < MAX_CLIENTS; ++i) {
		if (!clients[i].active) {
			return i;
		}
	}
	return -1;
}

void accept_client() {
	struct sockaddr_un client_addr;
	socklen_t client_len = sizeof(client_addr);

	int client_fd = accept(server_fd, (struct sockaddr*) &client_addr, &client_len);
	if (client_fd < 0) {
		if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
			return;
		}
		log_message("Ошибка accept(): %s\n", strerror(errno));
		return;
	}

	int flags = fcntl(client_fd, F_GETFL, 0);
	if (flags >= 0) {
		fcntl(client_fd, F_SETFL, flags | O_NONBLOCK);
	}

	int new_client_id = find_free_client_index();
	if (new_client_id < 0) {
		log_message("Нет свободного места для нового клиента. fd = %d\n", client_fd);
		close(client_fd);
		return;
	}

	log_message("Успешно подключен новый клиент: fd = %d, id = %d\n", client_fd, new_client_id);
	clients[new_client_id].fd = client_fd;
	clients[new_client_id].len = 0;
	clients[new_client_id].active = 1;
	memset(clients[new_client_id].buf, 0, BUF_SIZE);
}

void close_client(int client_id) {
	if (!clients[client_id].active) {
		return;
	}

	log_message("Клиент отключен от сервера. fd = %d\n", clients[client_id].fd);
	close(clients[client_id].fd);
	clients[client_id].active = 0;
	clients[client_id].len = 0;
	clients[client_id].fd = -1;
}

void process_client_data(int client_id) {
	Client* c = &clients[client_id];
    
    // Читаем данные в буфер
    ssize_t n = read(c->fd, c->buf + c->len, BUF_SIZE - 1 - c->len);
    if (n <= 0) {
        if (n == 0 || errno == ECONNRESET) {
            close_client(client_id);
        } else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            log_message("Read error fd=%d: %s\n", c->fd, strerror(errno));
            close_client(client_id);
        }
        return;
    }
    
    c->len += n;
    c->buf[c->len] = '\0';
    
    // Обрабатываем полные строки
    char* start = c->buf;
    char* newline;
    
    while ((newline = strchr(start, '\n')) != NULL) {
        *newline = '\0';
        
        if (strlen(start) > 0) {
            char* endptr;
            long value = strtol(start, &endptr, 10);
            
            if (*endptr != '\0') {
                log_message("Получено невалидное число от fd=%d: '%s'\n", c->fd, start);
            } else {
                update_server_state(value);
                long new_state = get_server_state();
                
                log_message("Получено '%s' от fd=%d, состояние сервера=%ld\n", 
                           start, c->fd, new_state);
                
                // Формируем ответ
                char response[64];
                int resp_len = snprintf(response, sizeof(response), "%ld\n", new_state);
                
                if (write(c->fd, response, resp_len) < 0) {
                    if (errno != EAGAIN && errno != EWOULDBLOCK) {
                        log_message("Ошибка ответа fd=%d: %s\n", c->fd, strerror(errno));
                        close_client(client_id);
                        return;
                    }
                }
                log_message("Отправлено '%s' в fd=%d\n", response, c->fd);
            }
        }
        
        start = newline + 1;
    }
    
    // Сдвигаем необработанную часть в начало буфера
    size_t remaining = c->len - (start - c->buf);
    if (remaining > 0 && start != c->buf) {
        memmove(c->buf, start, remaining);
    }
    c->len = remaining;
    c->buf[c->len] = '\0';
}

void serve() {
	while (running) {
		fd_set readFds;
		FD_ZERO(&readFds);
		FD_SET(server_fd, &readFds);
		int max_fd = server_fd;

		for (int i = 0; i < MAX_CLIENTS; ++i) {
			if (clients[i].active) {
				FD_SET(clients[i].fd, &readFds);
				if (clients[i].fd > max_fd) {
					max_fd = clients[i].fd;
				}
			}
		}

		int ready = select(max_fd + 1, &readFds, NULL, NULL, NULL);
		if (ready < 0) {
			if (errno == EINTR) {
				continue;
			}
			log_message("Ошибка select(): %s\n", strerror(errno));
			break;
		}

		if (FD_ISSET(server_fd, &readFds)) {
			accept_client();
		}

		for (int i = 0; i < MAX_CLIENTS; ++i) {
			if (clients[i].active && FD_ISSET(clients[i].fd, &readFds)) {
				process_client_data(i);
			}
		}
	}
}

void shutdown_server() {
	log_message("Вызван shutdown сервера\n");

	for (int i = 0; i < MAX_CLIENTS; ++i) {
		if (clients[i].active) {
			close_client(i);
		}
	}

	if (server_fd >= 0) {
		close(server_fd);
		server_fd = -1;
	}

	if (socket_path) {
		unlink(socket_path);
		free(socket_path);
		socket_path = NULL;
	}

	log_message("Сервер завершён. Состояние сервера: %lld\n", server_state);

	if (log_fd >= 0) {
		fsync(log_fd);
		close(log_fd);
		log_fd = -1;
	}
}

void shutdown_handler(int sig) {
	(void) sig;
	running = 0;
}

int main(int argc, char** argv) {
	
	signal(SIGINT, shutdown_handler);
	signal(SIGTERM, shutdown_handler);
	signal(SIGPIPE, SIG_IGN);

	parse_args(argc, argv);
	
	init_log();
	log_message("Сервер запускается (pid=%d)\n", getpid());

	read_config();
	init_socket();
	serve();
	shutdown_server();

	return 0;
}