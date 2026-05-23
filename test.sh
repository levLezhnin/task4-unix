#!/bin/bash

export LC_NUMERIC=C

SECONDS=0

TEST_INDEX=1
NUM_CLIENTS=100
MAX_DELAY="1.0"

# Парсинг аргументов
while getopts "n:d:i:h" opt; do
    case $opt in
        n) NUM_CLIENTS="$OPTARG" ;;
        d) MAX_DELAY="$OPTARG" ;;
        i) TEST_INDEX="$OPTARG" ;;
        h)
            echo "Использование: $0 -i <индекс теста> -n <число_клиентов> -d <макс_задержка_в_сек>"
            exit 0
            ;;
        *) exit 1 ;;
    esac
done

CONFIG_PATH="/tmp/config.txt" # socket path должен лежать здесь
SOCKET_PATH="/tmp/brownian_bot.sock" 
DATA_FILE_PATH="/tmp/data.txt" # сумма всех чисел должна быть = 0

STATS_FILE_PATH="./stats.txt"
TEST_LOG_FILE_PATH="./results/result_$TEST_INDEX.txt"

CLIENTS_LOG_FILE_PATH="/tmp/clients_log_$TEST_INDEX.txt"
SERVER_LOG_FILE_PATH="/tmp/server_log_$TEST_INDEX.txt"

prepare_log() {
    touch "$TEST_LOG_FILE_PATH"
    : > "$TEST_LOG_FILE_PATH"

    touch "$CLIENTS_LOG_FILE_PATH"
    : > "$CLIENTS_LOG_FILE_PATH"
}

log_message() {
    echo "$1" >> "$TEST_LOG_FILE_PATH"
}
log_test_result() { 
    echo "$1" >> "$STATS_FILE_PATH"; 
}

prepare_data() {
    log_message "============= Подготавливаю данные для теста ============="
    touch "$CONFIG_PATH"
    echo "$SOCKET_PATH" > "$CONFIG_PATH"

    touch "$DATA_FILE_PATH"
    : > "$DATA_FILE_PATH"
    for ((i = 1; i <= 500; i++))
    do
        echo $i >> "$DATA_FILE_PATH"
        echo -$i >> "$DATA_FILE_PATH"
    done

    log_message "============= Подготовлены файлы $CONFIG_PATH, $DATA_FILE_PATH ============="
    # echo "Содержимое $CONFIG_PATH:"
    # cat $CONFIG_PATH

    # echo "Содержимое $DATA_FILE_PATH"
    # cat $DATA_FILE_PATH
}

run_server() {
    log_message "============= Запускаю сервер ============="
    
    ./server -c "$CONFIG_PATH" -l "$SERVER_LOG_FILE_PATH" &
    SERVER_PID=$!

    local timeout=30
    while [ ! -S "$SOCKET_PATH" ] && [ $timeout -gt 0 ]; do
        sleep 0.1
        timeout=$((timeout - 1))
    done

    if [ ! -S "$SOCKET_PATH" ]; then
        log_message "============= Сервер не создал сокет за 3 секунды. Логи сервера: ============="
        cat "$SERVER_LOG_FILE_PATH"
        kill "$SERVER_PID" 2>/dev/null
        exit 1
    fi
    log_message "============= Сервер запущен (PID: $SERVER_PID) ============="
}

run_clients() {
    local client_pids=()
    log_message "============= Запускаю 100 клиентов со случайными задержками ============="
    for ((i=0; i < NUM_CLIENTS; i++))
    do
        delay_stat_file_path="$PWD/client_delays/delay_test_${TEST_INDEX}_${i}.log"
        touch "$delay_stat_file_path"
        : > "$delay_stat_file_path"
        
        client_delay=$(awk -v seed="$RANDOM" -v max="$MAX_DELAY" 'BEGIN{srand(seed);print max*rand()}')
        ./client -c "$CONFIG_PATH" -d "$client_delay" -s "$delay_stat_file_path" < "$DATA_FILE_PATH" >> "$CLIENTS_LOG_FILE_PATH" 2>&1 &
        client_pids+=($!)
    done
    wait "${client_pids[@]}"
    log_message "============= Все клиенты завершили работу ============="
}

prepare_log
prepare_data

echo "============= Тест запущен ============="

run_server
run_clients

log_message "============= Останавливаю сервер ============="
kill "$SERVER_PID" 2>/dev/null || true

log_message "============= Результаты тестирования: $TEST_INDEX ============="

log_message "Тест завершён за $SECONDS секунд"

final_state=$(grep 'состояние сервера=' "$SERVER_LOG_FILE_PATH" | tail -1 | grep -oE '[0-9-]+$')
if [ "$final_state" = "0" ]; then
    log_message "Финальное состояние сервера = 0"
else
    log_message "ОШИБКА: ожидали 0, получили: $final_state"
fi

log_test_result "Индекс: $TEST_INDEX, Клиентов: $NUM_CLIENTS, Максимальная задержка: $MAX_DELAY секунд, Время выполнения теста: ${SECONDS} секунд, Состояние сервера в конце теста: $final_state"

echo "Тест завершён: $NUM_CLIENTS клиентов, задержка <= $MAX_DELAY секунд, время выполнения теста: ${SECONDS} секунд, состояние сервера в конце теста: $final_state"