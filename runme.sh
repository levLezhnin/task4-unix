#!/bin/bash

export LC_NUMERIC=C

set -e

STATS_FILE_PATH="./stats.txt"
RESULTS_DIR="./results"
CLIENT_DELAYS_DIR="./client_delays"

: > "$STATS_FILE_PATH"
mkdir -p "$RESULTS_DIR" "$CLIENT_DELAYS_DIR"

make clean && make || { echo "!!! Ошибка сборки !!!"; exit 1; }

echo "Запуск серии экспериментов..."
echo "Результаты будут в: $STATS_FILE_PATH"
echo "Логи тестов в: $RESULTS_DIR/"
echo "======================================"

CLIENTS_LIST="1 10 50 100"
DELAYS_LIST="0 0.2 0.4 0.6 0.8 1.0"

TOTAL=0
for c in $CLIENTS_LIST; do
    for d in $DELAYS_LIST; do
        TOTAL=$((TOTAL + 1))
    done
done

CURRENT=0
for num_clients in $CLIENTS_LIST; do
    for max_delay in $DELAYS_LIST; do
        CURRENT=$((CURRENT + 1))
        echo "🔹 [$CURRENT/$TOTAL] clients=$num_clients, delay=$max_delay"
        
        ./test.sh -i "$CURRENT" -n "$num_clients" -d "$max_delay"
        
        sleep 0.3
    done
done

echo ""
echo "Сводка по экспериментам:"
echo "================================================================================"
printf "%-6s | %-6s | %-8s | %-10s | %-12s | %s\n" "Индекс" "Клиенты" "Задержка" "Время(с)" "Эфф. время(с)" "Состояние"
echo "================================================================================"

while IFS= read -r line; do
    
    idx=$(echo "$line" | grep -oP 'Индекс:\s*\K[0-9]+')
    clients=$(echo "$line" | grep -oP 'Клиентов:\s*\K[0-9]+')
    delay=$(echo "$line" | grep -oP 'Максимальная задержка:\s*\K[0-9.]+')
    time_val=$(echo "$line" | grep -oP 'Время выполнения теста:\s*\K[0-9]+')
    state=$(echo "$line" | grep -oP 'Состояние сервера в конце теста:\s*\K.*')
    
    [ -z "$clients" ] && continue
    
    max_delay_us=0
    for f in "$CLIENT_DELAYS_DIR"/delay_test_${idx}_*.log; do
        [ -f "$f" ] || continue
        val=$(grep -oP 'CLIENT_TOTAL_DELAY_US=\K[0-9]+' "$f" 2>/dev/null || echo "0")
        [ "$val" -gt "$max_delay_us" ] 2>/dev/null && max_delay_us=$val
    done
    
    max_delay_sec=$(awk "BEGIN{printf \"%.2f\", $max_delay_us / 1000000}")
    effective_time=$(awk "BEGIN{res=$time_val - $max_delay_sec; if(res<0) res=0; printf \"%.2f\", res}")
    
    printf "%-6s | %-7s | %-8s | %-8s | %-13s | %s\n" \
        "${idx:-N/A}" "${clients:-N/A}" "${delay:-N/A}" "${time_val:-N/A}" "$effective_time" "${state:-N/A}"
        
done < "$STATS_FILE_PATH"

echo "================================================================================"
echo "Все эксперименты завершены."

echo ""
echo "Среднее эффективное время по конфигурациям:"
echo "----------------------------------------------"

for num_clients in $CLIENTS_LIST; do
    for max_delay in $DELAYS_LIST; do
        eff_times=()
        
        while IFS= read -r line; do
            [[ "$line" != *"Клиентов:"* ]] && continue
            
            c=$(echo "$line" | sed -n 's/.*Клиентов: \([0-9]*\).*/\1/p')
            d=$(echo "$line" | sed -n 's/.*Максимальная задержка: \([0-9.]*\).*/\1/p')
            t=$(echo "$line" | sed -n 's/.*Время выполнения теста: \([0-9]*\).*/\1/p')
            idx=$(echo "$line" | sed -n 's/.*Индекс: \([0-9]*\).*/\1/p')
            
            [ "$c" = "$num_clients" ] && [ "$d" = "$max_delay" ] || continue
            
            max_us=0
            for f in "$CLIENT_DELAYS_DIR"/delay_test_${idx}_*.log; do
                [ -f "$f" ] || continue
                val=$(grep 'CLIENT_TOTAL_DELAY_US=' "$f" 2>/dev/null | sed 's/.*=//')
                [ -n "$val" ] && [[ "$val" =~ ^[0-9]+$ ]] && [ "$val" -gt "$max_us" ] 2>/dev/null && max_us=$val
            done
            max_sec=$(awk -v us="$max_us" 'BEGIN{printf "%.2f", us/1000000}')
            eff=$(awk -v total="$t" -v delay="$max_sec" 'BEGIN{res=total-delay; if(res<0)res=0; printf "%.2f",res}')
            
            eff_times+=("$eff")
        done < "$STATS_FILE_PATH"
        
        if [ ${#eff_times[@]} -gt 0 ]; then
            avg=$(printf '%s\n' "${eff_times[@]}" | awk '{sum+=$1; count++} END {if(count>0) printf "%.2f", sum/count; else print "N/A"}')
        else
            avg="N/A"
        fi
        
        printf "  Клиентов: %3s, Задержка: %s -> Ср. эффективное время: %ss\n" "$num_clients" "$max_delay" "$avg"
    done
done