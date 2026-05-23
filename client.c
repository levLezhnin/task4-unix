#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <signal.h>
#include <limits.h>
#include <errno.h>
#include <getopt.h>
#include <unistd.h>
#include <string.h>
#include <fcntl.h>
#include <time.h>

#include <sys/socket.h>
#include <sys/un.h>

char* config_path = NULL;
char* socket_path = NULL;
char* delay_stat_file_path = NULL;
pid_t pid;
int client_fd = -1;
double max_delay_seconds = 0.0;
int bytes_until_delay = 0;
unsigned long long client_total_delay_us = 0;
volatile sig_atomic_t running = 1;

void exit_with_perror(const char* message) {
    char prefix[256];
    snprintf(prefix, sizeof(prefix), "Клиент (pid=%d): %s", pid, message);
	perror(prefix);
	exit(1);
}

void exit_with_error(const char* format, ...) {
	va_list args;
	va_start(args, format);
    fprintf(stderr, "Клиент (pid=%d): ", pid);
	vfprintf(stderr, format, args);
	va_end(args);
	exit(1);
}

void ensure_valid_path_provided(const char* path) {
	if (path == NULL || path[0] != '/') {
		exit_with_error("Пути к файлам должны быть полными");
	}
}

void parse_args(int argc, char** argv) {
    
    int opt;

	while ((opt = getopt(argc, argv, "c:s:d:h")) != -1) {
		switch (opt)
		{
            case 'c':
                config_path = optarg;
                break;

            case 'd':
                max_delay_seconds = atof(optarg);
                if (max_delay_seconds < 0 || max_delay_seconds > 1) {
                    exit_with_error("Задержка клиента должны быть в диапазоне [0,1]: %s", optarg);
                }
                break;

            case 's':
                delay_stat_file_path = optarg;
                break;

            case 'h':
                printf("Поддерживаемые флаги: %s {-c /tmp/config/file/path} [-d float max delay in seconds]\n", argv[0]);
                exit(EXIT_SUCCESS);

            default:
                exit_with_error("Неизвестный флаг: -%c", optopt);
		}
	}
	
	if (!config_path) {
		exit_with_error("Не указан путь до конфигурационного файла (-c)");
	}

    ensure_valid_path_provided(config_path);

    if (delay_stat_file_path) {
        ensure_valid_path_provided(delay_stat_file_path);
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
	
	printf("Клиент (pid=%d) прочитал конфиг. Путь до сокета: %s\n", pid, socket_path);
}

void connect_to_server() {
    client_fd = socket(AF_UNIX, SOCK_STREAM, 0);

    if (client_fd < 0) {
        exit_with_perror("Ошибка выполнения socket()");
    }

    struct sockaddr_un addr = {0};
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, socket_path, sizeof(addr.sun_path) - 1);

    if (connect(client_fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        exit_with_perror("Ошибка выполнения connect()");
    }

    printf("Клиент (pid=%d) успешно подключен к серверу\n", pid);
}

void try_sleep() {
    if (max_delay_seconds <= 0) {
        return;
    }

    if (bytes_until_delay <= 0) {
        bytes_until_delay = (rand() % 255) + 1;

        int max_delay_us = max_delay_seconds * 1000000 + 1;
        useconds_t delay_us = (rand() % (max_delay_us));
        usleep(delay_us);
        client_total_delay_us += delay_us;
    }
    
    --bytes_until_delay;
}

long try_read_number(const char* str) {
    if (!str || !*str) {
        return 0;
    }
    if (strlen(str) > 10) {
        return 0;
    }
    return atol(str);
}

long send_number_and_get_response(long number) {
    
    char num_str[12]; //sign + null + 10
    sprintf(num_str, "%ld", number);

    size_t len = strlen(num_str);

    if (write(client_fd, num_str, len) < 0) {
        perror("Ошибка выполнения write");
        return -1;
    }

    if (write(client_fd, "\n", 1) < 0) {
        perror("Ошибка write для \\n");
        return -1;
    }

    char response[64] = {0};
    size_t resp_len = 0;
    
    while (resp_len < sizeof(response) - 1) {
        ssize_t n = read(client_fd, response + resp_len, sizeof(response) - 1 - resp_len);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                usleep(1000);
                continue;
            }
            perror("Ошибка чтения ответа");
            return -1;
        }
        if (n == 0) return -1;
        
        resp_len += n;
        
        for (size_t i = 0; i < resp_len; i++) {
            if (response[i] == '\n') {
                response[i] = '\0';
                return strtol(response, NULL, 10);
            }
        }
    }
    return -1;
}

void run() {
    
    int ch;
    char line[64];
    size_t line_len = 0;

    srand(pid ^ (unsigned) time(NULL));

    while (running && (ch = getchar()) != EOF) {
        try_sleep();

        if (ch == '\n') {
            line[line_len] = '\0';

            if (line_len > 0) {
                long number = try_read_number(line);
                if (send_number_and_get_response(number) < 0) {
                    fprintf(stderr, "Ошибка обмена с сервером: '%s'\n", line);
                }
                printf("Клиент (pid=%d) успешно отправил серверу число: %ld\n", pid, number);
            }

            line_len = 0;
            memset(line, 0, sizeof(line));
        } else if (line_len < sizeof(line) - 1) {
            line[line_len++] = (char) ch;
        }
    }
}

void shutdown_handler(int sig) {
    (void) sig;
}

void shutdown_client() {
    if (client_fd > 0) {
        close(client_fd);
        client_fd = -1;
    }

    if (socket_path) {
        free(socket_path);
        socket_path = NULL;
    }

    if (delay_stat_file_path) {
        FILE* f = fopen(delay_stat_file_path, "w");

        if (f) {
            fprintf(f, "CLIENT_TOTAL_DELAY_US=%llu\n", client_total_delay_us);
            fflush(f);
            fclose(f);
        }
    }

    printf("Клиент (pid=%d) завершился\n", pid);
}

int main(int argc, char** argv) {
    
    signal(SIGINT, shutdown_handler);
    signal(SIGTERM, shutdown_handler);

    pid = getpid();
    
    parse_args(argc, argv);
    read_config();

    setvbuf(stdout, NULL, _IOLBF, 0);

    connect_to_server();

    run();

    shutdown_client();
    
    return 0;
}