# Проверки порта

## Быстрые проверки на хосте

На Linux или в WSL с CMake, GCC или Clang, Python 3.11+ и Zlib:

```sh
python3 tools/test.py --suite fast
python3 tools/test.py --suite fast --sanitizers
```

Этот набор проверяет выбор актуального исходника при инкрементальной сборке, правила переноса данных, путь сохранений, транзакцию быстрого сохранения и жизненный цикл потоков Rangers. Второй запуск включает ASan и UBSan для C++. CI использует те же команды и сохраняет журналы.

## Расширенные проверки

Команда `full` запускает оба хостовых профиля, проверки MatrixGame с ASan и UBSan, повтор HAL-трассы на x86-64 и ARM64/QEMU и проверку эталонов D3D9 и OpenGL. Хостовая кампания собирается по карте исходников Switch и проверяет вылет со станции, запись и загрузку быстрого сохранения, запуск аркады и штатный выход через главное меню.

Перед запуском подготовьте актуальную ARM64-сборку и папку с исходными ресурсами игры. Для HAL нужны `draw-states-*.bin`, `draw-order-*.csv`, GCC, `aarch64-linux-gnu-g++`, QEMU и заголовки libnx. Хостовая кампания использует SDL2, PNG, JPEG, Vorbis и Zlib.

```sh
python3 tools/test.py --suite full \
  --hal-capture /path/to/hal-capture --sdk /path/to/devkitpro \
  --source-build build/switch/release/source-build.json \
  --game-root "/path/to/original/game" \
  --windows-python /mnt/c/path/to/python.exe
```

В WSL параметр `--windows-python` запускает независимую проверку Windows на машине с установленным MSVC и D3D9/OpenGL. На Linux можно передать `--windows-reference /path/to/result.json` от той же ревизии исходников. Чтобы получить этот отчёт, выполните на Windows `python tools/matrixgame_stencil_checks.py windows --output build/checks/stencil-reference` и перенесите содержимое каталога целиком. Команда `full` проверяет хеши исходников и эталонных файлов.

Каждый запуск сохраняет журналы в новом каталоге `build/checks/runs/`. Команда завершится с ошибкой при отсутствии обязательных входов, сбое проверки или отсутствии ожидаемой игровой контрольной точки. Полное прохождение аркады, текстовый квест и планетарный бой входят в сценарий аппаратной проверки. [Задания CI](../.github/workflows/package-host.yml) · [Производительность](PERFORMANCE.md)

Чтобы проверить RGB565-вывод кампании, владение текстурами, состояние рендера, прицел, апплеты, окна профилирования, навигацию и жизненный цикл буферов MatrixGame, запустите `python3 tools/test.py --suite matrixgame`. Для этого набора требуются закреплённый подмодуль MatrixGame и хостовые библиотеки PNG, JPEG и Zlib. CI запускает тот же набор на штатных исходниках.

При наличии заголовков libnx в SDK тот же набор дополнительно запускает штатный код передачи кадра с подменённым API deko3d. Передайте путь к SDK через `--sdk`, если он установлен за пределами `/opt/devkitpro`. Проверка охватывает содержимое буфера и его срок жизни при ошибках очереди.

Сборочная регрессия включает чистый ARM64 ELF, проверку вызова оригинальной игры и проверки структуры NRO, иконки и NACP. [Сборка](BUILDING.md)

Чтобы найти исторические обозначения в текущей сборке, запустите `python tools/audit_switch_sources.py --build build/switch/release/source-build.json`. Если Ninja недоступен через PATH, укажите путь через `--ninja`. Аудит проверяет хеши карты Rangers и базы команд, затем берёт единицы компиляции из графа линковки приложения и состава архива Rangers. Заголовки проекта определяются по файлам зависимостей GCC и базе Ninja. Сводка содержит определения компилятора и текстовые совпадения в исходниках и заголовках.

Для хостовой проверки оригинальной кампании Linux-сборщик принимает карту исходников непосредственно из отчёта Switch. Он заново компилирует указанные единицы и запускает оригинальный `Rangers::ProgramMain` с хостовыми адаптерами.

```sh
python3 tools/build.py --target host --source-build build/switch/release/source-build.json \
  --profile release --build-dir build/checks/host-game
python3 tools/e2e5_host_game_probe.py --binary build/checks/host-game/original-game-host \
  --library-dir build/checks/host-game/okgf --game-root "/path/to/original/game" \
  --auto-takeoff --timeout 180
```

Сценарий использует отдельный пользовательский каталог и локальное управление через SDL. Он проверяет кампанию на хосте. Производительность и вывод на Nintendo Switch требуют аппаратного прогона.

## Два планетарных боя в одной кампании на Windows

Набор `battle` собирает Windows-варианты Rangers, MatrixGame, MatrixLib Core и OKGF из закреплённых исходников, затем запускает сценарий из `tests/e2e/`. Он проверяет естественное завершение двух боёв, передачу статистики в кампанию, повторный вход и освобождение владельцев окна и устройства. Нужны MSVC x64, D3D9 и локальные зависимости Windows-эталона SDL2, D3DX, PNG, JPEG, Zlib, Vorbis и Ogg.

```powershell
python tools/test.py --suite battle --host-report build/host/release/report.json `
  --game-root "path/to/original/game"
```

Для карты стенд копирует `CFG/robots/data.txt` и `CFG/robots/iface.txt` из подмодуля MatrixGame, а `DATA/robots.pkg` из локальных ресурсов игры. Для повтора с готовой папкой добавьте `--battle-fixture "path/to/native-input"`. Стенд пишет результаты в новый каталог `build/checks/runs/` и проверяет хеши входов до и после двух боёв. Прогон использует Windows D3D9 и ускоренные такты оригинальной симуляции. [Результаты интеграции](../reports/switch-consolidation.ru.md)

## Аппаратная приёмка

Для итогового пакета предусмотрен один прогон на Switch в режиме приложения. [Сценарий аппаратной проверки](../tests/hardware/README.md)

Текущий статус аппаратной приёмки итогового пакета — HARDWARE PENDING. [Состояние консолидации](../reports/switch-consolidation.ru.md)
