# Backend-server_Visual

Кроссплатформенное десктопное приложение для мониторинга телеметрии мобильных сетей в реальном времени. Приложение принимает JSON-пакеты с устройства, сохраняет данные в PostgreSQL, агрегирует метрики (RSRP, RSRQ, SINR) и визуализирует геолокацию на интерактивной карте OpenStreetMap с асинхронной подгрузкой и кэшированием тайлов.

## Установка зависимостей

Проект написан на C++17 и использует систему сборки CMake. Все системные зависимости можно установить через стандартный менеджер пакетов (Ubuntu/Debian/WSL):

```bash
sudo apt update
sudo apt install -y build-essential cmake libzmq3-dev libglfw3-dev libgl1-mesa-dev nlohmann-json3-dev libpq-dev libcurl4-openssl-dev
```

**Внешние библиотеки (предоставляются в проекте):**
- `third_party/imgui` — Dear ImGui
- `third_party/implot` — ImPlot
- `third_party/stb` — stb_image.h

## Компиляция

Сборка выполняется через out-of-source конфигурацию:

```bash
mkdir -p build && cd build
cmake ..
make -j$(nproc)
```

Исполняемый файл `tracker_app` будет создан в директории `build/`.

## Запуск ПО

```bash
./build/tracker_app
```

**Требования для запуска:**
1. **PostgreSQL** должен быть запущен и доступен по адресу `127.0.0.1:5433`.
2. **ZeroMQ Publisher**: приложение ожидает входящие соединения на `tcp://0.0.0.0:5559`. Данные должны передаваться в формате JSON (по одному объекту на строку).
3. **Интернет-соединение** требуется для загрузки тайлов карты. Кэш тайлов автоматически создаётся в папке `tiles/`.

## Описание архитектуры ПО

Проект реализован по модульному принципу с чётким разделением ответственности. Каждый функциональный блок вынесен в отдельные исходные файлы, что обеспечивает читаемость, тестируемость и удобство масштабирования.

### Структура модулей

| Модуль | Файлы | Назначение |
|--------|-------|------------|
| `main` | `src/main.cpp` | Точка входа. Инициализация GLFW/OpenGL, запуск потоков, главный цикл рендеринга и корректное завершение работы. |
| `common` | `src/common/types.h`, `utils.cpp/h` | Общие структуры (`TelemetrySession`, `TileTex`), глобальные состояния (`extern`), утилиты: логирование, таймстампы, гео-преобразования координат в тайлы. |
| `curl_wrapper` | `src/curl_wrapper/curl_wrapper.cpp/h` | Обёртка над `libcurl`. Загрузка тайлов OSM, декодирование PNG через `stb_image`, сохранение в дисковый кэш. |
| `database` | `src/database/database.cpp/h` | Работа с PostgreSQL. Проверка подключения, параметризованные запросы (`INSERT`/`SELECT`), импорт данных, управление статусом БД. |
| `zmq_server` | `src/zmq_server/zmq_server.cpp/h` | Асинхронный `ZMQ_PULL` сервер. Приём пакетов, сохранение в `log.json`, передача данных в LIVE-сессию и БД, атомарная статистика. |
| `telemetry` | `src/telemetry/telemetry.cpp/h` | Агрегация телеметрии. Парсинг PCI/RSRP/RSRQ/SINR, привязка к временной шкале, загрузка из файлов, управление пулом сессий. |
| `map_tiles` | `src/map_tiles/map_tiles.cpp/h` | Менеджер карты. Очередь задач, фоновый worker-поток, управление кэшем, загрузка GPS-маршрутов. |
| `ui` | `src/ui/ui.cpp/h` | Графический интерфейс (Dear ImGui + ImPlot). Отрисовка графиков, интерактивная карта OSM с OpenGL-текстурами, вкладки, статус-бар. |

### Поток данных (Data Flow)
```
[Устройство] → (ZeroMQ JSON) → [ZMQ Server Thread]
      ├─→ Сохранение в БД (PostgreSQL)
      ├─→ Запись в log.json
      └─→ Обработка в LIVE Telemetry Session
            ↓
      [UI Thread (ImGui/ImPlot)]
            ├─→ Отрисовка графиков RSRP/RSRQ/SINR
            └─→ Запрос тайлов карты → [Job Queue] → [Worker Thread] → [CURL/Cache/OpenGL]
```

### Многопоточность и безопасность
- `atomic` для флагов состояния (`running`, `db_connected_status`, счётчики пакетов).
- `mutex` + `lock_guard` для защиты общих ресурсов: кэш тайлов (`cMutex`, `qMutex`), массив сессий (`global_sessions_mtx`), статус БД (`db_status_mtx`), данные сессии (`TelemetrySession::mtx`).
- Критические секции минимизированы: тяжёлые операции (сеть, БД, декодирование изображений) выполняются вне блокировок.

## Структура проекта
```
Backend-server_Visual/
├── README.md
├── android-submodule/
└── imgui-app/
    ├── build/
    ├── CMakeLists.txt
    ├── src/
    │   ├── main.cpp
    │   ├── common/
    │   ├── curl_wrapper/
    │   ├── database/
    │   ├── zmq_server/
    │   ├── telemetry/
    │   ├── map_tiles/
    │   └── ui/
    └── third_party/
        ├── imgui/
        ├── implot/
        └── stb/
```